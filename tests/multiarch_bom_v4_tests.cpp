// Comprehensive C++23 verification of:
//  - Multi-architecture executable CPU cores (PIC16F84A/877A, MSP430G2553, 8051, 6502,
//    STM32, ARM Cortex-M0..M4, ESP32-C3, RP2040/RP2350, AVR family, Q15 DSP, NVMe/SATA/USB
//    block storage, L1/L2/L3 + TLB/VM permission fault + BHT/gshare branch predictor)
//  - VHDL IEEE 1076/1164 4-state simulator, FPGA/CPLD targets (incl. Digilent Nexys 4 DDR
//    Artix-7 XC7A100T XDC/STA), and TEC BOM digital ICs (74LS384N Booth, CD40192B, 74LS194A, 2181AS)
//  - TEC BOM instruments (MNA-coupled D'Arsonval Galvanometer + Wheatstone bridge,
//    ANENG SZ08 vs SZ02 True-RMS, Wattmeter, Frequency Counter, NI ELVIS)
//  - TEC BOM sensors & Proteus modules (MPX5050DP + ADS1115, HC-05, RC522, DS1307, XBee, flame/flex/vib)
//  - Section 18 advanced materials, Section 8 stimulus, Section 20 workbench tools,
//    BOM parametric deepeners, and Section 25 multi-domain course integration (EL5522/EL5610/ELECTIVAS)

#include "digital/vhdl_fpga.h"
#include "mcu/multi_arch_cpus.h"
#include "mcu/arm_cortex_m.h"
#include "physics/multidomain_engines.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

bool near(double a, double b, double tol) {
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= tol;
}

} // namespace

int main() {
    using namespace lab::mcu;
    using namespace lab::digital;
    using namespace lab::physics;

    // ------------------------------------------------------------------------
    // 1. PIC16 Mid-Range 14-Bit ISA Core (PIC16F84A & PIC16F877A + Intel HEX)
    // ------------------------------------------------------------------------
    {
        Pic16Core pic("PIC16F84A");
        check(pic.loadWords(Pic16Core::buildSumAndPortBDemo(10)), "PIC16F84A load demo");
        const auto r = pic.run(5000);
        check(r.ok && r.halted && r.sleeping, "PIC16F84A halts cleanly via SLEEP");
        check(r.wReg == 55 && r.portB == 55, "PIC16F84A sum(1..10)=55 on W and PORTB");
        check(r.gprSample.at(0x0C) == 55 && r.gprSample.at(0x0D) == 0, "PIC16F84A GPR state exact");
        check(r.instructionCycles > r.instructionsExecuted, "PIC16F84A 2-cycle branch/skip timing");

        // PIC16F877A Timer0 overflow interrupt -> vector 0x0004 -> RETFIE
        Pic16Core pic877("PIC16F877A");
        check(pic877.loadWords(Pic16Core::buildTmr0InterruptDemo()), "PIC16F877A load TMR0 ISR demo");
        const auto r877 = pic877.run(5000);
        check(r877.ok && r877.halted && r877.interruptsTaken >= 1, "PIC16F877A took real TMR0 interrupt");
        check(r877.wReg == 1 && r877.gprSample.at(0x20) == 1, "PIC16F877A ISR incremented flag and returned");

        // Intel HEX INHX8M positive & negative tests
        // Word 0: MOVLW 0x2A (0x302A -> bytes 2A 30), Word 1: SLEEP (0x0063 -> bytes 63 00)
        // Record: :04000000 2A 30 63 00 -> sum = 04+2A+30+63 = C1 -> csum = 3F
        Pic16Core picHex("PIC16F84A");
        std::string err;
        check(picHex.loadIntelHex(":040000002A3063003F\n:00000001FF\n", err), "PIC16 INHX8M valid load");
        const auto rh = picHex.run(100);
        check(rh.ok && rh.sleeping && rh.wReg == 0x2A, "PIC16 INHX8M executed MOVLW 0x2A + SLEEP");
        check(!picHex.loadIntelHex(":040000002A30630000\n:00000001FF\n", err), "PIC16 rejects bad HEX checksum");
        check(!picHex.loadWords(std::vector<std::uint16_t>(2048, 0), 0), "PIC16F84A rejects >1K Flash overflow");

        // Regression: PIC16 illegal opcode 0x0001 (grp=0, sub=0, d=0) must fault, not execute MOVWF
        {
            Pic16Core picIll("PIC16F84A");
            check(picIll.loadWords({0x3055u, 0x0001u, 0x0063u}), "PIC16 load illegal 0x0001");
            const auto ri = picIll.run(10);
            check(!ri.ok && !ri.error.empty(), "PIC16 rejects illegal opcode 0x0001 instead of executing MOVWF");
        }
        // Regression: PIC16 Bank-1 OPTION_REG write (0x81) must NOT suppress Bank-0 TMR0 tick
        {
            Pic16Core picOpt("PIC16F84A");
            check(picOpt.loadWords({
                0x1683u, // BSF STATUS, RP0 (Bank 1)
                0x3007u, // MOVLW 0x07
                0x0081u, // MOVWF OPTION_REG (Bank 1, addr 0x81, NOT TMR0!)
                0x1283u, // BCF STATUS, RP0 (Bank 0)
                0x0063u  // SLEEP (5 cycles total)
            }), "PIC16 load Bank-1 OPTION_REG test");
            const auto ro = picOpt.run(20);
            check(ro.ok && ro.tmr0 == 5 && picOpt.readRam(0x81) == 0x07,
                  "PIC16 Bank-1 OPTION_REG write keeps TMR0 ticking (tmr0=5, OPTION_REG=7)");
        }
        // Regression: PIC16 INDF indirect access to mirrored SFR STATUS (0x83 -> 0x03)
        {
            Pic16Core picIndf("PIC16F84A");
            check(picIndf.loadWords({
                0x3083u, // MOVLW 0x83 (Bank-1 mirror of STATUS)
                0x0084u, // MOVWF FSR
                0x0800u, // MOVF INDF, W -> must read STATUS (0x18)
                0x0063u  // SLEEP
            }), "PIC16 load INDF mirrored SFR test");
            const auto rf = picIndf.run(20);
            check(rf.ok && rf.wReg == 0x18, "PIC16 INDF reads mirrored STATUS across banks");
        }
        // Regression: PIC16 loadIntelHex handles recType 0x04 extended linear address and rolls back on failure
        {
            Pic16Core picRb("PIC16F84A");
            check(picRb.loadWords({0x302Au, 0x0063u}), "PIC16 seed valid program");
            // Extended linear addr 0x0001_0000 -> wordAddr 0x8000 (out of 1K Flash!)
            // :020000040001F9 (02+04+01=07 -> F9), then data :02000000AA55FF (02+AA+55=101 -> FF)
            const std::string extHi = ":020000040001F9\n:02000000AA55FF\n:00000001FF\n";
            check(!picRb.loadIntelHex(extHi, err), "PIC16 rejects INHX32 extended address beyond Flash");
            // Second record corrupt checksum after valid first record -> original program must survive untouched
            const std::string partialBad = ":020000001130BD\n:02000200223000\n:00000001FF\n";
            check(!picRb.loadIntelHex(partialBad, err), "PIC16 rejects partial bad HEX");
            const auto rKeep = picRb.run(20);
            check(rKeep.ok && rKeep.wReg == 0x2A, "PIC16 loadIntelHex atomic rollback preserves prior Flash");
        }
    }

    // ------------------------------------------------------------------------
    // 2. TI MSP430G2553 16-Bit Von Neumann ISA Core
    // ------------------------------------------------------------------------
    {
        Msp430Core msp;
        check(msp.loadProgramWords(Msp430Core::buildSumAndGpioDemo(15)), "MSP430G2553 load demo");
        const auto r = msp.run(5000);
        check(r.ok && r.halted && r.lowPowerMode, "MSP430G2553 enters LPM0 cleanly");
        check(r.regs[5] == 120 && r.regs[4] == 0, "MSP430G2553 sum(1..15)=120");
        check(r.p1Dir == 0xFF && r.p1Out == 120, "MSP430G2553 P1DIR/P1OUT MMIO exact");
        check(r.cycles > r.instructionsExecuted, "MSP430G2553 multi-cycle addressing timing");
        check(!msp.loadProgramWords({0x4303}, 0xFFFF), "MSP430 rejects out-of-range load address");

        // Regression: MSP430 PC-relative symbolic mode (X(PC)) & Format II PUSH #imm + POP + SWPB
        {
            Msp430Core msp2;
            // Exact byte layout from kFlashBase = 0xC000:
            //   0xC000: 0x4015, 0x000E -> MOV 14(PC), R5 (ext at 0xC002, eff addr = 0xC002 + 14 = 0xC010 -> 0x1234)
            //   0xC004: 0x1230, 0xABCD -> PUSH #0xABCD (as=3, reg=0)
            //   0xC008: 0x4136         -> MOV @SP+, R6 (POP R6 -> 0xABCD)
            //   0xC00A: 0x1085         -> SWPB R5 (0x1234 -> 0x3412)
            //   0xC00C: 0xD032, 0x0010 -> BIS #CPUOFF, SR (LPM0 halt)
            //   0xC010: 0x1234         -> data word
            check(msp2.loadProgramWords({0x4015u, 0x000Eu, 0x1230u, 0xABCDu, 0x4136u, 0x1085u, 0xD032u, 0x0010u, 0x1234u}),
                  "MSP430 load symbolic + PUSH #imm + POP + SWPB test");
            const auto r2 = msp2.run(20);
            check(r2.ok && r2.lowPowerMode && r2.regs[5] == 0x3412u,
                  "MSP430 symbolic PC-relative load + SWPB exact (0x1234 -> 0x3412)");
            check(r2.regs[6] == 0xABCDu && r2.regs[1] == 0x0400u,
                  "MSP430 Format II PUSH #imm + POP restores 0xABCD and SP");
        }
    }

    // ------------------------------------------------------------------------
    // 3. Classical 8-Bit CPUs: Intel 8051 (MCS-51) & MOS 6502
    // ------------------------------------------------------------------------
    {
        const auto r8051 = run8051Program(build8051SumAndMulDemo(10));
        check(r8051.ok && r8051.halted, "8051 halts cleanly");
        check(r8051.port1 == 55 && r8051.acc == 110 && r8051.regBOrX == 0, "8051 sum(1..10)=55 on P1 and MUL AB=110");
        const auto r8051Bad = run8051Program({});
        check(!r8051Bad.ok, "8051 rejects empty ROM");
        // Regression: 8051 MUL AB clears CY (PSW.7) & truncated multi-byte ROM fails cleanly
        {
            // MOV A, #0xFF; ADD A, #0x02 (sets CY=1, A=1); MOV B, #5; MUL AB (clears CY, A=5, B=0); SJMP $
            const auto rCy = run8051Program({0x74, 0xFF, 0x24, 0x02, 0x75, 0xF0, 0x05, 0xA4, 0x80, 0xFE});
            check(rCy.ok && rCy.halted && rCy.acc == 5 && (rCy.flags & 0x80u) == 0u,
                  "8051 MUL AB clears Carry flag PSW.7");
            const auto rTrunc = run8051Program({0x74}); // MOV A, #imm missing operand byte
            check(!rTrunc.ok, "8051 rejects truncated instruction at end of ROM");
        }

        const auto r6502 = run6502Program(build6502SumDemo(10));
        check(r6502.ok && r6502.halted, "6502 halts cleanly via BRK");
        check(r6502.acc == 55 && r6502.regBOrX == 0, "6502 sum(1..10)=55 in A");
        const auto r6502_20 = run6502Program(build6502SumDemo(20));
        check(r6502_20.ok && r6502_20.acc == 210, "6502 sum(1..20)=210");
        check(!run6502Program({}, 0x8000).ok, "6502 rejects empty program");
        // Regression: 6502 BRK accounts for its 7 cycles
        {
            const auto rBrk = run6502Program({0x00});
            check(rBrk.ok && rBrk.halted && rBrk.cycles == 7u, "6502 BRK adds 7 cycles");
        }
    }

    // ------------------------------------------------------------------------
    // 4. Unified Multi-Architecture / DSP / Block Storage / Cache+VM+BHT
    // ------------------------------------------------------------------------
    {
        const std::vector<std::string> archs = {
            "pic16f84a", "pic16f877a", "msp430g2553", "8051", "6502",
            "stm32f103", "stm32f401", "stm32f407", "stm32g0",
            "cortex_m0", "cortex_m0plus", "cortex_m3", "cortex_m4",
            "esp32c3", "esp32", "esp8266", "rp2040", "rp2350", "rpi4",
            "arduino_nano", "arduino_mega2560", "arduino_leonardo", "arduino_uno_r4", "arduino_due",
            "atmega2560", "atmega32u4", "attiny85"
        };
        for (const auto& a : archs) {
            const auto r = runMultiArchProfile(a, 10);
            check(r.ok && !r.referenceParityVerified, "MultiArch profile ok & honest: " + a);
        }
        check(near(runMultiArchProfile("stm32f407", 10).metrics.at("r0Sum"), 55.0, 1e-9), "STM32F407 Thumb sum=55");
        check(near(runMultiArchProfile("esp32c3", 10).metrics.at("a0Sum"), 55.0, 1e-9), "ESP32-C3 RV32IMC sum=55");
        // RP2040 SIO GPIO aliases without loading any external firmware image.
        using Core = ArmCortexMCore;
        constexpr std::uint32_t gpio2=1u<<2, gpio25=1u<<25, both=gpio2|gpio25;
        Core pico(Core::PeripheralProfile::Rp2040SioSubset);
        const auto sio = [&](std::uint32_t latch, std::uint32_t enable) {
            bool outOk=false, oeOk=false;
            const auto out=pico.readWord(Core::REG_SIO_GPIO_OUT,&outOk);
            const auto oe=pico.readWord(Core::REG_SIO_GPIO_OE,&oeOk);
            return outOk && oeOk && out==latch && oe==enable;
        };
        const auto inputIs = [&](std::uint32_t expected) {
            bool ok=false;
            const auto value=pico.readWord(Core::REG_SIO_GPIO_IN,&ok);
            return ok && value==expected;
        };
        check(sio(0,0) && inputIs(0), "RP2040 SIO reset: IN, OUT and OE start zero");
        check(pico.writeWord(Core::REG_SIO_GPIO_OUT,gpio2|0xC0000000u) &&
              pico.writeWord(Core::REG_SIO_GPIO_OUT_SET,gpio25) && sio(both,0),
              "RP2040 SIO SET preserves neighbor; reserved bits masked; OE stays zero");
        check(pico.writeWord(Core::REG_SIO_GPIO_OE,gpio2|0xC0000000u) &&
              pico.writeWord(Core::REG_SIO_GPIO_OE_SET,gpio25) && sio(both,both),
              "RP2040 SIO OE SET enables both latched outputs and masks reserved bits");
        check(pico.writeWord(Core::REG_SIO_GPIO_OUT_XOR,gpio25) && sio(gpio2,both) &&
              pico.writeWord(Core::REG_SIO_GPIO_OUT_XOR,gpio25) && sio(both,both) &&
              pico.writeWord(Core::REG_SIO_GPIO_OUT_CLR,gpio25) && sio(gpio2,both),
              "RP2040 SIO OUT XOR and CLR affect only selected bit");
        check(pico.writeWord(Core::REG_SIO_GPIO_OE_XOR,gpio25) && sio(gpio2,gpio2) &&
              pico.writeWord(Core::REG_SIO_GPIO_OE_SET,gpio25) && sio(gpio2,both) &&
              pico.writeWord(Core::REG_SIO_GPIO_OE_CLR,gpio25) && sio(gpio2,gpio2),
              "RP2040 SIO OE SET/CLR/XOR do not alter OUT");
        bool aliasReadOk=true, foreignReadOk=true, stmReadOk=true;
        (void)pico.readWord(Core::REG_SIO_GPIO_OUT_SET,&aliasReadOk);
        (void)pico.readWord(Core::REG_GPIOA_ODR,&foreignReadOk);
        Core stm;
        (void)stm.readWord(Core::REG_SIO_GPIO_OUT,&stmReadOk);
        check(!aliasReadOk && !foreignReadOk && !stmReadOk &&
              !pico.writeWord(Core::REG_GPIOA_ODR,gpio25) && !pico.writeWord(Core::REG_USART1_DR,65) &&
              !stm.writeWord(Core::REG_SIO_GPIO_OUT_SET,gpio25) &&
              !pico.writeWord(Core::REG_SIO_GPIO_OUT+1,gpio25) && sio(gpio2,gpio2),
              "RP2040 aliases are write-only and unmapped/foreign writes do not mutate MMIO");
        constexpr std::uint32_t gpio29=1u<<29, reservedBits=3u<<30;
        check(inputIs(0) && pico.setRp2040SioInputSample(gpio25|gpio29|reservedBits) &&
              inputIs(gpio25|gpio29) && sio(gpio2,gpio2),
              "RP2040 samples GPIO0..29 independently of driven OUT/OE and masks reserved bits");
        check(!pico.writeWord(Core::REG_SIO_GPIO_IN,gpio2) &&
              !pico.writeWord(Core::REG_SIO_GPIO_IN+1,gpio2) && inputIs(gpio25|gpio29),
              "RP2040 GPIO_IN rejects guest writes and keeps the sampled levels");
        bool stmInputOk=true;
        (void)stm.readWord(Core::REG_SIO_GPIO_IN,&stmInputOk);
        check(!stmInputOk && !stm.writeWord(Core::REG_SIO_GPIO_IN,gpio2) &&
              !stm.setRp2040SioInputSample(gpio25) && stm.writeWord(Core::REG_GPIOA_ODR,gpio2) &&
              stm.readWord(Core::REG_GPIOA_IDR)==gpio2,
              "STM32 rejects RP2040 sample access and keeps its own GPIO behavior");
        check(pico.setRp2040SioInputSample(gpio25) && inputIs(gpio25) && sio(gpio2,gpio2),
              "Replacing an RP2040 input sample clears previously set bits without altering outputs");
        pico.reset();
        check(sio(0,0) && inputIs(0), "RP2040 reset clears SIO latches and input sample without changing profile");
        const auto picoProfile=runMultiArchProfile("rp2040",10);
        const auto metric=[&](const char* name,double expected) {
            const auto it=picoProfile.metrics.find(name);
            return it!=picoProfile.metrics.end() && it->second==expected;
        };
        check(picoProfile.ok && picoProfile.executedRealIsa && !picoProfile.referenceParityVerified &&
              !picoProfile.metrics.contains("gpioA") && !picoProfile.metrics.contains("r0Sum") &&
              metric("sioLatchBeforeEnable",both) && metric("sioEnableBefore",gpio2) &&
              metric("sioEnableAfterSet",both) && metric("sioLatchAfterXor",gpio2) &&
              metric("sioOutputLatch",gpio2) && metric("sioOutputEnable",gpio2) && metric("sioDrivenHigh",gpio2) &&
              metric("sioInputFirstSample",128) && metric("sioInputSecondSample",512) &&
              metric("instructions",18) && metric("cycles",34),
              "RP2040 Thumb reads two SIO samples without changing programmed outputs or using the STM32 demo");
        check(near(runMultiArchProfile("attiny85", 10).metrics.at("r24Sum"), 55.0, 1e-9), "ATtiny85 AVR sum=55");
        check(runMultiArchProfile("attiny85", 10).metrics.at("flashKB") == 8.0, "ATtiny85 Flash 8 KB profile");
        check(runMultiArchProfile("atmega2560", 10).metrics.at("flashKB") == 256.0, "ATmega2560 Flash 256 KB profile");
        check(!runMultiArchProfile("nonexistent_cpu_xyz", 10).ok, "Unknown MCU arch rejected");

        // Fixed-point Q15 DSP MAC FIR (TI C2000 / dsPIC)
        const auto dsp = runMultiArchProfile("dsp_q15", 32);
        check(dsp.ok, "Q15 DSP FIR executed");
        check(dsp.metrics.at("dcOutputQ15") == 16384.0 && near(dsp.metrics.at("dcGain"), 1.0, 1e-12),
              "Q15 FIR true convergent round-half-to-even gives exact 16384 unity DC output");
        check(dsp.metrics.at("nyquistAttenDb") <= -12.0, "Q15 FIR attenuates Nyquist >= 12 dB");
        check(dsp.metrics.at("saturationClampedQ15") == 32767.0 && dsp.metrics.at("saturationEvents") > 0.0,
              "Q15 DSP 40-bit guard accumulator clamps saturation cleanly");

        // Block storage controllers (NVMe / SATA / USB-BOT)
        const auto nvme = runMultiArchProfile("storage_nvme", 7);
        const auto sata = runMultiArchProfile("storage_sata", 7);
        const auto usbb = runMultiArchProfile("storage_usb", 7);
        check(nvme.ok && sata.ok && usbb.ok, "NVMe, SATA, USB-BOT 512B LBA write/readback OK");
        check(nvme.metrics.at("crcMatch") == 1.0 && nvme.metrics.at("wearCount") == 1.0, "NVMe CRC32 + wear count");
        check(nvme.metrics.at("bandwidthMBs") > sata.metrics.at("bandwidthMBs"), "NVMe faster than SATA");
        check(!runMultiArchProfile("storage_nvme", 99).ok, "Block storage rejects out-of-range LBA > 63");
        check(!runMultiArchProfile("storage_nvme", -5).ok, "Block storage rejects negative LBA");

        // L1/L2/L3 + Virtual Memory TLB / Page Fault + BHT/gshare Branch Predictor
        const auto memVm = runMultiArchProfile("mem_l1l2l3_vm", 16);
        check(memVm.ok, "L1/L2/L3 + VM + BHT profile OK");
        check(memVm.metrics.at("l1HitRatePct") > 30.0 && memVm.metrics.at("l2HitRatePct") > 50.0,
              "L1 and L2 cache hit rates genuinely exercised");
        check(memVm.metrics.at("l3Hits") > 0.0 && memVm.metrics.at("l3Misses") > 0.0 && memVm.metrics.at("l3HitRatePct") > 30.0,
              "Real 3-level L3 cache genuinely simulated with hits and misses");
        check(memVm.metrics.at("tlbHits") > memVm.metrics.at("tlbMisses"), "TLB hits dominate misses");
        check(memVm.metrics.at("roWriteFaultCaught") == 1.0 && memVm.metrics.at("pageFaultsDetected") >= 1.0,
              "Read-only virtual page write triggers permission fault via TLB/MMU translation");
        check(memVm.metrics.at("bhtAccuracyPct") > 85.0 && memVm.metrics.at("gshareAccuracyPct") > 80.0,
              "2-bit BHT & gshare branch predictors > 80% accuracy after steady-state warmup");
    }

    // ------------------------------------------------------------------------
    // 5. VHDL IEEE 1076/1164 4-State Simulator, FPGA/CPLD STA & BOM Digital ICs
    // ------------------------------------------------------------------------
    {
        const std::string faVhdl =
            "-- 1-bit Full Adder\n"
            "entity full_adder is\n"
            "  port(a, b, cin : in std_logic; s, cout : out std_logic);\n"
            "end full_adder;\n"
            "architecture rtl of full_adder is\n"
            "begin\n"
            "  s <= a xor b xor cin;\n"
            "  cout <= (a and b) or (cin and (a xor b));\n"
            "end rtl;\n";
        for (int m = 0; m < 8; ++m) {
            const Logic a = (m & 1) ? Logic::One : Logic::Zero;
            const Logic b = (m & 2) ? Logic::One : Logic::Zero;
            const Logic c = (m & 4) ? Logic::One : Logic::Zero;
            const auto sim = runVhdlSource(faVhdl, {{{"a", a}, {"b", b}, {"cin", c}}});
            const int sum = (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1);
            check(sim.ok && sim.finalSignals.at("s") == ((sum & 1) ? Logic::One : Logic::Zero)
                  && sim.finalSignals.at("cout") == ((sum >= 2) ? Logic::One : Logic::Zero),
                  "VHDL full adder truth table row " + std::to_string(m));
        }
        // X propagation in VHDL
        const auto simX = runVhdlSource(faVhdl, {{{"a", Logic::X}, {"b", Logic::One}, {"cin", Logic::Zero}}});
        check(simX.ok && simX.finalSignals.at("s") == Logic::X && simX.finalSignals.at("cout") == Logic::X,
              "VHDL 4-state X propagation");

        // Clocked VHDL rising_edge(clk) D Flip-Flop
        const std::string dffVhdl =
            "entity dff is port(clk, d : in std_logic; q : out std_logic); end dff;\n"
            "architecture rtl of dff is begin\n"
            "  process(clk) begin\n"
            "    if rising_edge(clk) then q <= d; end if;\n"
            "  end process;\n"
            "end rtl;\n";
        const auto simDff = runVhdlSource(dffVhdl, {
            {{"clk", Logic::Zero}, {"d", Logic::One}},  // before rising edge: q stays 0
            {{"clk", Logic::One},  {"d", Logic::One}},  // rising edge: q captures 1
            {{"clk", Logic::One},  {"d", Logic::Zero}}, // high level: q holds 1
        });
        check(simDff.ok && simDff.history[0].at("q") == Logic::Zero
              && simDff.history[1].at("q") == Logic::One
              && simDff.history[2].at("q") == Logic::One,
              "VHDL rising_edge(clk) DFF captures only on 0->1 edge");

        // Negative & parser-edge VHDL checks
        check(!runVhdlSource("", {}).ok, "VHDL rejects empty source");
        check(!runVhdlSource("entity e is port(a : in std_logic); end e;", {}).ok, "VHDL rejects missing architecture");
        check(!runVhdlSource("entity e is port(a : in std_logic; y : out std_logic); end e;\n"
                             "architecture r of e is begin y <= ghost_sig; end r;", {{{"a", Logic::One}}}).ok,
              "VHDL rejects undeclared signal");
        // Regression: signal named 'end_flag' must not prematurely truncate architecture
        {
            const std::string endFlagVhdl =
                "entity e is port(a : in std_logic; end_flag : out std_logic); end e;\n"
                "architecture rtl of e is begin end_flag <= a; end rtl;\n";
            const auto simEf = runVhdlSource(endFlagVhdl, {{{"a", Logic::One}}});
            check(simEf.ok && simEf.finalSignals.at("end_flag") == Logic::One,
                  "VHDL keyword word-boundary allows signal named end_flag");
        }
        // Regression: compound boolean conditions in when..else
        {
            const std::string cmpWhenVhdl =
                "entity e is port(a, b : in std_logic; y : out std_logic); end e;\n"
                "architecture rtl of e is begin y <= '1' when a = '1' and b = '1' else '0'; end rtl;\n";
            const auto s11 = runVhdlSource(cmpWhenVhdl, {{{"a", Logic::One}, {"b", Logic::One}}});
            const auto s10 = runVhdlSource(cmpWhenVhdl, {{{"a", Logic::One}, {"b", Logic::Zero}}});
            check(s11.ok && s11.finalSignals.at("y") == Logic::One && s10.ok && s10.finalSignals.at("y") == Logic::Zero,
                  "VHDL compound when a='1' and b='1' else evaluates accurately");
        }
        // Regression: trailing garbage tokens, missing 'end rtl', missing 'end if', garbage in process, empty stimulus check
        check(!runVhdlSource("entity e is port(a : in std_logic; y : out std_logic); end e;\n"
                             "architecture r of e is begin y <= a garbage tokens; end r;", {{{"a", Logic::One}}}).ok,
              "VHDL rejects trailing garbage tokens in expression");
        check(!runVhdlSource("entity e is port(a : in std_logic; y : out std_logic); end e;\n"
                             "architecture r of e is begin y <= a;", {{{"a", Logic::One}}}).ok,
              "VHDL rejects truncated architecture missing 'end'");
        check(!runVhdlSource("entity e is port(clk, d : in std_logic; q : out std_logic); end e;\n"
                             "architecture r of e is begin process(clk) begin if rising_edge(clk) then q <= d; end process; end r;",
                             {{{"clk", Logic::One}, {"d", Logic::One}}}).ok,
              "VHDL rejects process missing 'end if'");
        check(!runVhdlSource("entity e is port(clk, d : in std_logic; q : out std_logic); end e;\n"
                             "architecture r of e is begin process(clk) begin if rising_edge(clk) then bad_stmt; q <= d; end if; end process; end r;",
                             {{{"clk", Logic::One}, {"d", Logic::One}}}).ok,
              "VHDL rejects invalid statement inside process");
        check(!runVhdlSource("entity e is port(a : in std_logic; y : out std_logic); end e;\n"
                             "architecture r of e is begin y <= ghost_sig; end r;", {}).ok,
              "VHDL validates RHS signals statically even with empty stimulus");

        // FPGA/CPLD targets + Digilent Nexys 4 DDR (Artix-7 XC7A100T)
        const std::vector<std::string> targets = {
            "nexys4ddr", "artix7", "spartan7", "zynq7020",
            "cyclone_iv", "max10", "arria10",
            "ice40_hx8k", "ecp5_85f",
            "cpld_xc9572xl", "cpld_max2", "cpld_atf1504"
        };
        for (const auto& t : targets) {
            const auto r = runVhdlFpgaOrBomIc(t, 24, 4, "");
            check(r.ok && r.metrics.at("fMaxMHz") > 10.0, "FPGA/CPLD target STA OK: " + t);
        }
        const auto nexys = runVhdlFpgaOrBomIc("nexys4ddr", static_cast<double>(0x0503), 5.0, "E3,J15,H17");
        check(nexys.ok && nexys.metrics.at("leds16Sum") == 8.0 && nexys.metrics.at("timingMet") == 1.0,
              "Nexys 4 DDR XDC pins & 16-switch adder OK");
        const auto nexysMaxSw = runVhdlFpgaOrBomIc("nexys4ddr", 65535.0, 5.0, "E3,J15,H17");
        check(nexysMaxSw.ok && nexysMaxSw.metrics.at("switches16") == 65535.0 && nexysMaxSw.metrics.at("leds16Sum") == 510.0,
              "Nexys 4 DDR accepts full 16-bit switches 0xFFFF without false LUT overflow");
        check(!runVhdlFpgaOrBomIc("nexys4ddr", -1.0, 5.0, "").ok, "Nexys 4 DDR rejects negative switches");
        check(!runVhdlFpgaOrBomIc("nexys4ddr", 24, 5, "ZZ99").ok, "Nexys 4 DDR rejects invalid XDC pin");
        check(!runVhdlFpgaOrBomIc("nexys4ddr", 24, 5, "E3,E3").ok, "Nexys 4 DDR rejects duplicate XDC pin");
        check(!runVhdlFpgaOrBomIc("cpld_xc9572xl", 100, 4, "").ok, "CPLD XC9572XL rejects >72 macrocells overflow");

        // BOM Concrete Digital ICs: 74LS384N (Booth 8x1), CD40192B, 74LS194A, 2181AS
        const std::vector<std::pair<int, int>> boothPairs = {
            {12, 7}, {-25, 13}, {-128, -128}, {-128, 127}, {127, -1}, {0, -99}
        };
        for (const auto& [x, y] : boothPairs) {
            const auto b = runVhdlFpgaOrBomIc("74ls384n", static_cast<double>(x), static_cast<double>(y));
            check(b.ok && b.metrics.at("product16") == static_cast<double>(x * y)
                  && b.metrics.at("isBoothMultiplierNotDff") == 1.0,
                  "74LS384N Booth exact signed product " + std::to_string(x) + "*" + std::to_string(y));
        }
        check(!runVhdlFpgaOrBomIc("74ls384n", 128, 2).ok, "74LS384N rejects out-of-range +128");
        check(!runVhdlFpgaOrBomIc("74ls384n", 1e20, 2).ok, "74LS384N rejects 1e20 without UB wrap");

        const auto cUp = runVhdlFpgaOrBomIc("cd40192b", 8, 3);
        check(cUp.ok && cUp.metrics.at("qBcd") == 1.0 && cUp.metrics.at("carryOutPulses") == 1.0,
              "CD40192B BCD count-up wraps 8+3 -> 1 with TCU pulse");
        const auto cDn = runVhdlFpgaOrBomIc("cd40192b", 1, -3);
        check(cDn.ok && cDn.metrics.at("qBcd") == 8.0 && cDn.metrics.at("borrowOutPulses") == 1.0,
              "CD40192B BCD count-down wraps 1-3 -> 8 with TCD pulse");
        const auto cBig = runVhdlFpgaOrBomIc("cd40192b", 0, -100000000.0);
        check(cBig.ok && cBig.metrics.at("qBcd") == 0.0 && cBig.metrics.at("borrowOutPulses") == 10000000.0,
              "CD40192B O(1) modular count-down handles -1e8 steps accurately");
        check(!runVhdlFpgaOrBomIc("cd40192b", 5, -2147483648.0).ok, "CD40192B rejects INT_MIN overflow cleanly");
        check(!runVhdlFpgaOrBomIc("cd40192b", 10, 1).ok, "CD40192B rejects non-BCD preset 10");

        const auto srR = runVhdlFpgaOrBomIc("74ls194a", 0b0110, 1);
        const auto srL = runVhdlFpgaOrBomIc("74ls194a", 0b0110, 2);
        check(srR.ok && srR.metrics.at("qOutNibble") == 0b0011 && srL.ok && srL.metrics.at("qOutNibble") == 0b1100,
              "74LS194A shift right & shift left exact");
        check(!runVhdlFpgaOrBomIc("74ls194a", 20, 1).ok && !runVhdlFpgaOrBomIc("74ls194a", 5, 4).ok,
              "74LS194A rejects out-of-range nibble or mode");

        const auto seg8 = runVhdlFpgaOrBomIc("2181as", 8, 330.0);
        check(seg8.ok && seg8.metrics.at("segmentMask7") == 0x7F && seg8.metrics.at("activeSegments") == 7.0
              && near(seg8.metrics.at("segmentCurrentMa"), (5.0 - 1.85) / 330.0 * 1e3, 1e-6),
              "2181AS 7-seg digit 8 mask & current exact");
        const auto segHot = runVhdlFpgaOrBomIc("2181as", 8, 100.0);
        check(segHot.ok && segHot.metrics.at("overcurrentWarning") == 1.0, "2181AS flags >20 mA segment overcurrent");
        check(!runVhdlFpgaOrBomIc("2181as", 16, 330.0).ok, "2181AS rejects digit > 15");
        check(!runVhdlFpgaOrBomIc("2181as", 1e20, 330.0).ok && !runVhdlFpgaOrBomIc("2181as", 8, -100.0).ok,
              "2181AS rejects 1e20 digit and negative resistance");
    }

    // ------------------------------------------------------------------------
    // 6. TEC BOM P1/P3 Instruments (Galvanometer + MNA Wheatstone, ANENG SZ08/SZ02, Wattmeter, FreqCounter, NI ELVIS)
    // ------------------------------------------------------------------------
    {
        // Galvanometer coupled into real MNA Wheatstone bridge (R1=R2=R3=1000 Ohm, Vexc=5V, Rg=100 Ohm)
        const auto gNull = simulateVirtualInstrument("galvanometer", 1000.0, 100.0, 50.0);
        check(gNull.ok && gNull.measurements.at("nullBalanced") == 1.0
              && std::fabs(gNull.measurements.at("galvCurrentMicroA")) < 1e-9,
              "Galvanometer Wheatstone exact null at Rx=1000 Ohm");

        // Analytical Thevenin check at Rx = 1010 Ohm:
        // Vth = 5*(1000/2000 - 1010/2010) = -0.0124378109 V
        // Rth = 500 + (1000*1010/2010) = 1002.4875622 Ohm; Ig = Vth/(Rth+100) = -11.281588 uA
        const auto gUnbal = simulateVirtualInstrument("galvanometer", 1010.0, 100.0, 50.0);
        check(gUnbal.ok && near(gUnbal.measurements.at("galvCurrentMicroA"), -11.281588, 1e-3),
              "Galvanometer MNA Wheatstone matches exact Thevenin current to 0.001 uA");
        const auto gPos = simulateVirtualInstrument("galvanometer", 990.0, 100.0, 50.0);
        check(gPos.ok && gPos.measurements.at("galvCurrentMicroA") > 10.0, "Galvanometer opposite imbalance reverses polarity");
        const auto gPeg = simulateVirtualInstrument("galvanometer", 5000.0, 100.0, 50.0);
        check(gPeg.ok && gPeg.measurements.at("peggedOverload") == 1.0, "Galvanometer detects pegged overload");
        check(!simulateVirtualInstrument("galvanometer", -100.0, 100.0, 50.0).ok, "Galvanometer rejects negative Rx");

        // ANENG SZ08 (1999 counts, avg-responding AC) vs ANENG SZ02 (9999 counts, True RMS)
        const auto sz08Dc = simulateVirtualInstrument("aneng_sz08", 5.0, 1e6, 0.0);
        const auto sz02Dc = simulateVirtualInstrument("aneng_sz02", 5.0, 1e6, 0.0);
        check(sz08Dc.ok && near(sz08Dc.measurements.at("loadedVoltageV"), 5.0 * 10.0 / 11.0, 1e-6),
              "ANENG SZ08 10 MOhm DC loading exact");
        check(sz02Dc.ok && near(sz02Dc.measurements.at("loadedVoltageV"), 5.0 * 10.0 / 11.0, 1e-6),
              "ANENG SZ02 10 MOhm DC loading exact");
        const auto sz08Sq = simulateVirtualInstrument("aneng_sz08", 10.0, 0.0, 2.0);
        const auto sz02Sq = simulateVirtualInstrument("aneng_sz02", 10.0, 0.0, 2.0);
        check(sz08Sq.ok && near(sz08Sq.measurements.at("waveFormErrorFactor"), 1.1107207, 1e-4),
              "ANENG SZ08 exhibits authentic +11.07% avg-responding AC error on square wave");
        check(sz02Sq.ok && near(sz02Sq.measurements.at("displayedVoltageV"), 10.0, 0.02)
              && sz02Sq.measurements.at("trueRms") == 1.0,
              "ANENG SZ02 True-RMS reads 10.00 V accurately on square wave");
        check(simulateVirtualInstrument("aneng_sz08", 1200.0, 0.0, 0.0).measurements.at("overloadOL") == 1.0,
              "ANENG SZ08 triggers OL above 1000 V DC");

        const auto watt = simulateVirtualInstrument("wattmeter", 120.0, 2.5, 60.0);
        check(watt.ok && near(watt.measurements.at("activePowerW"), 150.0, 1e-6)
              && near(watt.measurements.at("powerFactor"), 0.5, 1e-6)
              && near(watt.measurements.at("indicatedPowerWithCoilLossW"), 150.0 + 120.0 * 120.0 / 50000.0, 1e-6)
              && watt.measurements.at("insertionLossW") > watt.measurements.at("voltageCoilLossW"),
              "Wattmeter P/Q/S/PF, load-side voltage-coil indication & total coil insertion loss exact");

        const auto fc = simulateVirtualInstrument("freq_counter", 10000.0, 1.0, 5.0);
        check(fc.ok && std::fabs(fc.measurements.at("relErrorPpm")) < 6.0, "Reciprocal frequency counter within 6 ppm");

        const auto elvisOk = simulateVirtualInstrument("ni_elvis", 120.0, 15.0, 0.0);
        const auto elvisTrip = simulateVirtualInstrument("ni_elvis", 800.0, 15.0, 0.0);
        check(elvisOk.ok && elvisOk.measurements.at("currentLimitTripped") == 0.0
              && elvisTrip.ok && elvisTrip.measurements.at("currentLimitTripped") == 1.0,
              "NI ELVIS rail current limit trip verified");
    }

    // ------------------------------------------------------------------------
    // 7. TEC BOM Sensors & Proteus Modules
    // ------------------------------------------------------------------------
    {
        const auto mpx = simulateSensorDevice("mpx5050dp", 16.0, 5.0);
        check(mpx.ok && near(mpx.metrics.at("vOutV"), 1.64, 1e-6)
              && near(mpx.metrics.at("pressureMmHg"), 120.01, 0.2)
              && mpx.metrics.at("educationalOnly") == 1.0
              && mpx.metrics.at("clinicallyValidated") == 0.0,
              "MPX5050DP + ADS1115 pressure & educational disclaimer exact");
        check(!simulateSensorDevice("mpx5050dp", 60.0, 5.0).ok, "MPX5050DP rejects >50 kPa overpressure");
        check(!simulateSensorDevice("mpx5050dp", -10.0, 5.0).ok, "MPX5050DP rejects negative pressure");
        check(!simulateSensorDevice("mpx5050dp", 16.0, 10.67).ok, "MPX5050DP rejects out-of-spec Vs=10.67 V");
        // Regression: malformed gps_nmea numeric field must return ok=false cleanly without crashing
        {
            const std::string badBody = "GPGGA,180000.00,BADLAT,N,08430.5100,W,1,08,0.9,650.4,M,0.0,M,,";
            unsigned x = 0;
            for (char c : badBody) x ^= static_cast<unsigned char>(c);
            char buf[8];
            std::snprintf(buf, sizeof(buf), "%02X", x & 0xFFu);
            const auto badGps = simulateSensorDevice("gps_nmea", 0.0, 0.0, "$" + badBody + "*" + buf);
            check(!badGps.ok && !badGps.error.empty(), "GPS NMEA malformed numeric field returns error cleanly without crash");
        }

        check(simulateSensorDevice("hc05_bt", 9600.0, 5.0).metrics.at("linkUp") == 1.0, "HC-05 Bluetooth SPP link up");
        const auto rfid = simulateSensorDevice("rc522_rfid", 0x12345678, 2.0);
        check(rfid.ok && rfid.metrics.at("bccValid") == 1.0 && rfid.metrics.at("cardDetected") == 1.0,
              "MFRC522 13.56 MHz UID + BCC XOR exact");
        const auto rtc = simulateSensorDevice("ds1307_rtc", 14.0, 35.0);
        check(rtc.ok && rtc.metrics.at("hourRegBcd") == 0x14 && rtc.metrics.at("minuteRegBcd") == 0x35,
              "DS1307 I2C BCD register encoding exact");
        const auto xb = simulateSensorDevice("xbee_rf", 0x1234, 25.0);
        check(xb.ok && xb.metrics.at("checksumValid") == 1.0 && xb.metrics.at("delimiter") == 0x7E,
              "XBee IEEE 802.15.4 API frame checksum exact");
        const auto ffv = simulateSensorDevice("flame_flex_vib", 45.0, 0.8);
        check(ffv.ok && near(ffv.metrics.at("flexResistanceOhm"), 62500.0, 1e-6)
              && ffv.metrics.at("flameTriggered") == 1.0,
              "Proteus flame/flex/vibration module suite exact");
    }

    // ------------------------------------------------------------------------
    // 8. Section 18 Materials, Section 8 Stimulus, Section 20 Workbench Tools, BOM Parametric
    // ------------------------------------------------------------------------
    {
        const auto chem = simulateSubsystemModel("materials_advanced", "pcb_chemistry", 25.0, 3.0, 1.0);
        check(chem.ok && chem.metrics.at("ipaVaporPressureMmHg") > 35.0
              && chem.metrics.at("ipcCleanLimitPass") == 1.0,
              "S18 PCB chemistry IPA vapor pressure & IPC cleanliness");

        const auto epox = simulateSubsystemModel("materials_advanced", "adhesives_cure", 0.0, 60.0, 30.0);
        const auto sil = simulateSubsystemModel("materials_advanced", "adhesives_cure", 1.0, 25.0, 30.0);
        const auto ca = simulateSubsystemModel("materials_advanced", "adhesives_cure", 2.0, 25.0, 2.0);
        check(epox.ok && sil.ok && ca.ok && ca.metrics.at("cureFraction") > sil.metrics.at("cureFraction"),
              "S18 Separated Epoxy / Silicone / Cyanoacrylate cure models");

        const auto bk7 = simulateSubsystemModel("materials_advanced", "optical_materials", 0.0, 587.56, 5.0);
        const auto sio2 = simulateSubsystemModel("materials_advanced", "optical_materials", 1.0, 587.56, 5.0);
        check(bk7.ok && near(bk7.metrics.at("refractiveIndex"), 1.5168, 0.0005)
              && near(bk7.metrics.at("abbeNumberVd"), 64.17, 0.2),
              "S18 N-BK7 Sellmeier refractive index & Abbe number exact");
        check(sio2.ok && near(sio2.metrics.at("refractiveIndex"), 1.4585, 0.0005)
              && sio2.metrics.at("fiberNA") > 0.15,
              "S18 Fused Silica Sellmeier dispersion & fiber NA");

        const auto eliqDef = simulateSubsystemModel("materials_advanced", "electrolytes_transport", 0.0, 0.0, 1.0);
        const auto eliq = simulateSubsystemModel("materials_advanced", "electrolytes_transport", 0.0, 25.0, 1.0);
        const auto esol = simulateSubsystemModel("materials_advanced", "electrolytes_transport", 1.0, 25.0, 1.0);
        const auto esolHot = simulateSubsystemModel("materials_advanced", "electrolytes_transport", 1.0, 60.0, 1.0);
        check(eliqDef.ok && near(eliqDef.metrics.at("tempC"), 25.0, 1e-9)
              && near(eliqDef.metrics.at("ionicConductivityMSCm"), 10.5, 1e-6),
              "S18 electrolytes_transport default p2=0 maps to 25 C (10.5 mS/cm)");
        check(eliq.ok && esol.ok && esolHot.ok
              && eliq.metrics.at("ionicConductivityMSCm") > esol.metrics.at("ionicConductivityMSCm")
              && esolHot.metrics.at("ionicConductivityMSCm") > esol.metrics.at("ionicConductivityMSCm")
              && esol.metrics.at("transferenceNumberLiPlus") > 0.95,
              "S18 Liquid LiPF6 vs Solid LLZO Arrhenius ionic transport exact");

        // Section 8 configurable physical stimulus
        const auto stimMid = simulateSubsystemModel("sensor_environment", "configurable_3d_stimulus", 50.0, 0.0, 12.0);
        const auto stimSat = simulateSubsystemModel("sensor_environment", "configurable_3d_stimulus", 120.0, 0.0, 12.0);
        check(stimMid.ok && stimMid.metrics.at("saturated") == 0.0 && stimSat.ok && stimSat.metrics.at("saturated") == 1.0,
              "S08 configurable physical stimulus calibration/quantization/saturation");

        // Section 20 workbench tools (all 13 quantitative models covering all 16 Section 20 rows)
        const std::vector<std::string> toolModels = {
            "soldering_thermal", "hot_air_rework", "desolder_removal", "bga_ir_preheat", "bga_reballing",
            "wire_cut_strip_crimp", "optical_inspection", "mech_metrology", "torque_fasteners",
            "ultrasonic_fume", "programmer_protocol", "bench_diagnostics", "esd_protection"
        };
        for (const auto& tm : toolModels) {
            const auto r = simulateSubsystemModel("workbench_tools", tm);
            check(r.ok && !r.metrics.empty(), "S20 workbench tool physics OK: " + tm);
        }
        check(simulateSubsystemModel("workbench_tools", "bga_reballing", 0.45, 0.80, 0.12).metrics.at("releasePass") == 1.0,
              "S20 BGA reballing IPC-7525 area ratio >= 0.66");
        check(simulateSubsystemModel("workbench_tools", "torque_fasteners", 0.0, 1.5, 0.0).metrics.at("camOutOccurred") == 1.0
              && simulateSubsystemModel("workbench_tools", "torque_fasteners", 1.0, 1.5, 0.0).metrics.at("camOutOccurred") == 0.0,
              "S20 Torx resists cam-out where Phillips cams out");

        // BOM parametric deepeners
        const auto kelv = simulateSubsystemModel("bom_parametric", "kelvin_4wire_shunt", 0.01, 10.0, 0.05);
        check(kelv.ok && near(kelv.metrics.at("vKelvinSenseV"), 0.10, 1e-9)
              && kelv.metrics.at("twoWireErrorPct") > 500.0,
              "BOM 4-wire Kelvin shunt eliminates 2-wire lead error");
        const auto xtal = simulateSubsystemModel("bom_parametric", "pierce_xtal_margin", 16e6, 18.0, 12.0);
        check(xtal.ok && xtal.metrics.at("oscillationStartsPass") == 1.0,
              "BOM Pierce crystal negative-resistance gain margin >= 5x");
        const auto lfLs = simulateSubsystemModel("bom_parametric", "logic_family_profile", 0.0, 5.0);
        const auto lfHc = simulateSubsystemModel("bom_parametric", "logic_family_profile", 1.0, 5.0);
        const auto lfCd = simulateSubsystemModel("bom_parametric", "logic_family_profile", 2.0, 5.0);
        check(lfLs.ok && lfHc.ok && lfCd.ok && lfHc.metrics.at("nmHighV") > lfLs.metrics.at("nmHighV")
              && lfCd.metrics.at("tpdNs") > lfHc.metrics.at("tpdNs"),
              "S05 distinct 74LS / 74HC / CD4000 noise margins & propagation delays");
        const auto hct45 = simulateSubsystemModel("bom_parametric", "logic_family_profile", 5, 4.5);
        const auto hct55 = simulateSubsystemModel("bom_parametric", "logic_family_profile", 5, 5.5);
        const auto hct5 = simulateSubsystemModel("bom_parametric", "logic_family_profile", 5);
        check(hct45.ok && hct55.ok && hct5.ok && !hct5.referenceParityVerified && hct5.educationalOnly
              && hct45.metrics.at("tpdNs") == 11 && hct55.metrics.at("tpdNs") == 10
              && hct45.metrics.at("tpdInterpolated") == 0 && hct5.metrics.at("tpdInterpolated") == 1
              && hct5.metrics.at("tpdNs") == 10.5 && hct5.metrics.at("tpdTestLoadPf") == 50
              && hct5.metrics.at("fanOut") == 10 && hct5.metrics.at("vihV") < lfHc.metrics.at("vihV")
              && near(hct5.metrics.at("nmHighV"), 1.84, 1e-12)
              && near(hct5.metrics.at("nmLowV"), 0.47, 1e-12),
              "S05 TI SN74HCT00: TTL-compatible, explicit load, corner bounds and interpolated delay");
        for (double a : {0.8, 1.4, 2.0}) {
            for (double b : {0.8, 1.4, 2.0}) {
                const auto gate = simulateSubsystemModel("bom_parametric", "sn74hct00_nand", a, b, 5);
                const bool high = a == 0.8 || b == 0.8;
                const bool known = high || (a == 2.0 && b == 2.0);
                check(gate.ok && gate.metrics.at("logicKnown") == (known ? 1 : 0)
                      && gate.metrics.contains("logicY") == known
                      && (!known || gate.metrics.at("logicY") == (high ? 1 : 0)),
                      "S05 NAND 0/1/X includes exact TTL limits; never invent a voltage or bit for X");
            }
        }
        for (double id : {-1.0, 4.9, 6.0, 1e30})
            check(!simulateSubsystemModel("bom_parametric", "logic_family_profile", id, 5).ok,
                  "S05 no selector clamping");
        check(!simulateSubsystemModel("bom_parametric", "logic_family_profile", 5, 3.3).ok
              && !simulateSubsystemModel("bom_parametric", "sn74hct00_nand", 0, 1, 5.51).ok
              && !simulateSubsystemModel("bom_parametric", "sn74hct00_nand", -0.1, 1, 5).ok
              && !simulateSubsystemModel("bom_parametric", "sn74hct00_nand", 1, 5.01, 5).ok,
              "S05 74HCT out-of-contract supply and pins rejected");
    }

    // ------------------------------------------------------------------------
    // 9. Section 25 Multi-Domain Course Integration Checks (EL5522, EL5610, ELECTIVAS)
    // ------------------------------------------------------------------------
    {
        // EL5522 RF Workshop chain: dipole + NanoVNA + SDR IQ + XBee link
        const auto ant = simulateSubsystemModel("rf_telecom", "antenna_dipole_yagi", 2400.0, 1.0);
        const auto vna = simulateVirtualInstrument("nanovna", 1.0, 50.0, 0.0);
        const auto sdr = simulateSubsystemModel("rf_telecom", "sdr_iq_chain", 2.4e6, 12.0);
        const auto xb = simulateSensorDevice("xbee_rf", 0x2200, 15.0);
        check(ant.ok && vna.ok && sdr.ok && xb.ok, "EL5522 multi-tool RF workshop integration chain OK");

        // EL5610 Integrative Capstone chain: STM32 + MPX5050DP + Buck converter + 6-DOF robot
        const auto mcu = runMultiArchProfile("stm32f401", 10);
        const auto sens = simulateSensorDevice("mpx5050dp", 14.0, 5.0);
        PowerConverterParams bp;
        bp.topology = "buck"; bp.vinV = 12.0; bp.duty = 0.42; bp.rLoadOhms = 10.0;
        const auto pwr = simulatePowerConverter(bp);
        const auto rob = solveRobotArm6Dof({15.0, -20.0, 35.0, 0.0, 25.0, 0.0}, true, {240.0, 80.0, 220.0});
        check(mcu.ok && sens.ok && pwr.ok && rob.ok && rob.ikSolved, "EL5610 multi-domain capstone chain OK");

        // ELECTIVAS: VLSI CMOS + Biomedical ECG (educational) + Solar/Power + Robotics
        const auto vlsi = simulateVlsiCmosInverter({});
        const auto ecg = simulateEcgAd8232(72.0, 0.08, 250.0);
        check(vlsi.ok && ecg.ok && ecg.educationalOnly && !ecg.clinicallyValidated,
              "ELECTIVAS VLSI + Biomedical educational chain OK");
    }

    std::cout << "MULTIARCH_BOM_V4_TESTS: " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
