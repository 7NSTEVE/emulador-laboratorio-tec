// Standalone & CTest unit tests for Virtual Arduino Uno (ATmega328P AVR) & Virtual Sensors
// TEC EL-2110 Electronics Lab Emulator — Pure C++23 STL

#include "mcu/arduino_uno.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace lab::mcu;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(const char* name, bool cond, const std::string& detail = "") {
    if (cond) {
        ++g_pass;
        std::printf("  ok   %s%s%s\n", name, detail.empty() ? "" : " :: ", detail.c_str());
    } else {
        ++g_fail;
        std::printf("  FAIL %s%s%s\n", name, detail.empty() ? "" : " :: ", detail.c_str());
    }
}

bool approx(double a, double b, double tol) {
    return std::fabs(a - b) <= tol;
}

// Strict RFC-8259 JSON validator (verifies syntax, numbers, strings, escapes, nesting, EOF)
class JsonValidator {
public:
    explicit JsonValidator(const std::string& s) : s_(s) {}
    bool validate(std::string& errOut) {
        skipWs();
        if (!parseValue(errOut)) return false;
        skipWs();
        if (pos_ != s_.size()) {
            errOut = "Trailing characters at offset " + std::to_string(pos_);
            return false;
        }
        return true;
    }

private:
    const std::string& s_;
    std::size_t pos_ = 0;

    void skipWs() {
        while (pos_ < s_.size() &&
               (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) {
            ++pos_;
        }
    }

    bool parseValue(std::string& err) {
        skipWs();
        if (pos_ >= s_.size()) { err = "Unexpected EOF"; return false; }
        const char ch = s_[pos_];
        if (ch == '{') return parseObject(err);
        if (ch == '[') return parseArray(err);
        if (ch == '\"') return parseString(err);
        if (ch == '-' || (ch >= '0' && ch <= '9')) return parseNumber(err);
        if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; return true; }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; return true; }
        if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; return true; }
        err = "Unexpected char '" + std::string(1, ch) + "' at " + std::to_string(pos_);
        return false;
    }

    bool parseObject(std::string& err) {
        ++pos_; // '{'
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
        while (true) {
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != '\"') { err = "Expected object key"; return false; }
            if (!parseString(err)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') { err = "Expected ':'"; return false; }
            ++pos_;
            if (!parseValue(err)) return false;
            skipWs();
            if (pos_ >= s_.size()) { err = "Unterminated object"; return false; }
            if (s_[pos_] == '}') { ++pos_; return true; }
            if (s_[pos_] != ',') { err = "Expected ',' or '}'"; return false; }
            ++pos_;
        }
    }

    bool parseArray(std::string& err) {
        ++pos_; // '['
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
        while (true) {
            if (!parseValue(err)) return false;
            skipWs();
            if (pos_ >= s_.size()) { err = "Unterminated array"; return false; }
            if (s_[pos_] == ']') { ++pos_; return true; }
            if (s_[pos_] != ',') { err = "Expected ',' or ']'"; return false; }
            ++pos_;
        }
    }

    bool parseString(std::string& err) {
        ++pos_; // '"'
        while (pos_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '\"') return true;
            if (c < 0x20) { err = "Unescaped control char in string"; return false; }
            if (c == '\\') {
                if (pos_ >= s_.size()) { err = "Truncated escape"; return false; }
                const char esc = s_[pos_++];
                if (esc == '\"' || esc == '\\' || esc == '/' || esc == 'b' ||
                    esc == 'f' || esc == 'n' || esc == 'r' || esc == 't') {
                    continue;
                }
                if (esc == 'u') {
                    if (pos_ + 4 > s_.size()) { err = "Truncated \\u escape"; return false; }
                    for (int k = 0; k < 4; ++k) {
                        const char h = s_[pos_++];
                        const bool isHex = (h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F');
                        if (!isHex) { err = "Invalid hex in \\u escape"; return false; }
                    }
                    continue;
                }
                err = "Invalid escape sequence";
                return false;
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool parseNumber(std::string& err) {
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size()) { err = "Incomplete number"; return false; }
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        } else {
            err = "Invalid number";
            return false;
        }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') { err = "Invalid fraction"; return false; }
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9') { err = "Invalid exponent"; return false; }
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        return true;
    }
};

// Small AVR opcode builders for deep ISA tests
constexpr std::uint16_t opLdi(std::uint8_t r, std::uint8_t k) {
    return static_cast<std::uint16_t>(0xE000u | ((k & 0xF0u) << 4) | ((r & 0x0Fu) << 4) | (k & 0x0Fu));
}
constexpr std::uint16_t opAdd(std::uint8_t d, std::uint8_t r) {
    return static_cast<std::uint16_t>(0x0C00u | ((r & 0x10u) << 5) | ((d & 0x1Fu) << 4) | (r & 0x0Fu));
}
constexpr std::uint16_t opSub(std::uint8_t d, std::uint8_t r) {
    return static_cast<std::uint16_t>(0x1800u | ((r & 0x10u) << 5) | ((d & 0x1Fu) << 4) | (r & 0x0Fu));
}
constexpr std::uint16_t opAnd(std::uint8_t d, std::uint8_t r) {
    return static_cast<std::uint16_t>(0x2000u | ((r & 0x10u) << 5) | ((d & 0x1Fu) << 4) | (r & 0x0Fu));
}
constexpr std::uint16_t opOr(std::uint8_t d, std::uint8_t r) {
    return static_cast<std::uint16_t>(0x2800u | ((r & 0x10u) << 5) | ((d & 0x1Fu) << 4) | (r & 0x0Fu));
}
constexpr std::uint16_t opMov(std::uint8_t d, std::uint8_t r) {
    return static_cast<std::uint16_t>(0x2C00u | ((r & 0x10u) << 5) | ((d & 0x1Fu) << 4) | (r & 0x0Fu));
}
constexpr std::uint16_t opMovw(std::uint8_t dPair, std::uint8_t rPair) {
    return static_cast<std::uint16_t>(0x0100u | (((dPair / 2) & 0x0Fu) << 4) | ((rPair / 2) & 0x0Fu));
}
constexpr std::uint16_t opPush(std::uint8_t r) {
    return static_cast<std::uint16_t>(0x920Fu | ((r & 0x1Fu) << 4));
}
constexpr std::uint16_t opPop(std::uint8_t d) {
    return static_cast<std::uint16_t>(0x900Fu | ((d & 0x1Fu) << 4));
}
constexpr std::uint16_t opCpi(std::uint8_t d, std::uint8_t k) {
    return static_cast<std::uint16_t>(0x3000u | ((k & 0xF0u) << 4) | ((d & 0x0Fu) << 4) | (k & 0x0Fu));
}
constexpr std::uint16_t opBreq(std::int8_t rel) {
    return static_cast<std::uint16_t>(0xF001u | ((static_cast<std::uint16_t>(rel) & 0x7Fu) << 3));
}
constexpr std::uint16_t opAdiw(std::uint8_t pairIdx, std::uint8_t k) {
    return static_cast<std::uint16_t>(0x9600u | ((k & 0x30u) << 2) | ((pairIdx & 0x03u) << 4) | (k & 0x0Fu));
}
constexpr std::uint16_t opStXPlus(std::uint8_t r) {
    return static_cast<std::uint16_t>(0x920Du | ((r & 0x1Fu) << 4));
}
constexpr std::uint16_t opLdMinusX(std::uint8_t d) {
    return static_cast<std::uint16_t>(0x900Eu | ((d & 0x1Fu) << 4));
}
constexpr std::uint16_t opSwap(std::uint8_t d) {
    return static_cast<std::uint16_t>(0x9402u | ((d & 0x1Fu) << 4));
}
constexpr std::uint16_t opLsr(std::uint8_t d) {
    return static_cast<std::uint16_t>(0x9406u | ((d & 0x1Fu) << 4));
}
constexpr std::uint16_t opOut(std::uint8_t ioA, std::uint8_t r) {
    return static_cast<std::uint16_t>(0xB800u | ((ioA & 0x30u) << 5) | ((r & 0x1Fu) << 4) | (ioA & 0x0Fu));
}
constexpr std::uint16_t opSbi(std::uint8_t ioA, std::uint8_t bit) {
    return static_cast<std::uint16_t>(0x9A00u | ((ioA & 0x1Fu) << 3) | (bit & 0x07u));
}

} // namespace

int main() {
    std::printf("=== TEC EL-2110 Virtual Arduino Uno (ATmega328P) Test Suite ===\n");

    // ------------------------------------------------------------------------
    // 1. Intel HEX Checksum & Format Validation
    // ------------------------------------------------------------------------
    std::printf("\n[1] Intel HEX parser & checksum validation\n");
    {
        std::string validHex;
        const auto words = ArduinoUno::assembleBlinkLed13Hex(validHex, 500);
        check("assembleBlinkLed13Hex produces non-empty opcodes & HEX", !words.empty() && !validHex.empty());

        AvrCore core;
        std::string err;
        check("Valid Intel HEX accepted", core.loadIntelHex(validHex, err) && err.empty(), err);
        check("Flash loaded exact byte size", core.programBytes == words.size() * 2);
        check("Little-endian opcode 0 matches Flash[0]", core.flash[0] == words[0]);

        // Corrupt the checksum of the first line
        std::string badCsHex = validHex;
        const std::size_t nl = badCsHex.find('\n');
        if (nl != std::string::npos && nl >= 2) {
            badCsHex[nl - 1] = (badCsHex[nl - 1] == '0') ? '1' : '0';
        }
        check("Corrupted checksum rejected", !core.loadIntelHex(badCsHex, err) && err.find("checksum") != std::string::npos, err);

        // Missing EOF record rejected
        const std::string noEof = ":020000000000FE\n";
        check("Missing EOF rejected", !core.loadIntelHex(noEof, err), err);

        // Extended linear address (type 04) + Extended segment address (type 02)
        // Type 04 = 0x0000 (upper=0), Data at 0x0000 = 0xE008, 0xBF0E (cs = 0x47)
        // Type 02 = 0x0010 (upper=0x0100 -> word 0x0080), Data at 0x0000 = 0xE008 (cs = 0x16)
        const std::string extOk =
            ":020000040000FA\n"
            ":0400000008E00EBF47\n"
            ":020000020010EC\n"
            ":0200000008E016\n"
            ":00000001FF\n";
        check("Type 04 & Type 02 extended address records accepted & offset applied",
              core.loadIntelHex(extOk, err) &&
              core.flash[0] == 0xE008u && core.flash[1] == 0xBF0Eu && core.flash[0x80] == 0xE008u, err);

        // Out-of-bounds Flash address (> 32 KB) rejected
        const std::string oobHex =
            ":020000040001F9\n"
            ":020000000000FE\n"
            ":00000001FF\n";
        check("Flash address > 32 KB rejected", !core.loadIntelHex(oobHex, err), err);
    }

    // ------------------------------------------------------------------------
    // 2. Real ATmega328P AVR Execution from Intel HEX (Blink D13 + UART "OK\n")
    // ------------------------------------------------------------------------
    std::printf("\n[2] Real ATmega328P AVR opcode execution from Intel HEX\n");
    {
        ArduinoUno uno;
        std::string hexText;
        (void)ArduinoUno::assembleBlinkLed13Hex(hexText, 2000); // ~8000 cycles per half-period = 0.5 ms @ 16 MHz

        std::string err;
        check("ArduinoUno::loadIntelHex succeeds", uno.loadIntelHex(hexText, err), err);
        check("Active sketch switched to custom_hex", uno.activeSketchId() == "custom_hex");

        // Step 50 us (800 cycles): setup runs SP, DDRB|=1<<5, PORTB|=1<<5, sends "OK\n" to UDR0, enters delay
        uno.step(0.00005);
        const auto d13High = uno.pinSpec("D13");
        check("AVR sets DDRB bit 5 (D13 OUTPUT)",
              (uno.avr().readData(AvrCore::REG_DDRB) & (1u << 5)) != 0 && d13High.mode == PinMode::Output);
        check("AVR drives D13 HIGH (5.0V / 25 Ohm)",
              d13High.digitalHigh && approx(d13High.theveninV, 5.0, 1e-6) && approx(d13High.theveninR, 25.0, 1e-6));
        check("AVR UART TX wrote \"OK\\n\" into serialLog",
              uno.actuators().serialLog.find("OK\n") != std::string::npos, uno.actuators().serialLog);

        // Step another 0.5 ms (8000 cycles): delay finishes, EOR toggles PORTB bit 5 -> LOW!
        uno.step(0.0005);
        const auto d13Low = uno.pinSpec(13);
        check("AVR toggles D13 LOW after delay loop",
              !d13Low.digitalHigh && approx(d13Low.theveninV, 0.0, 1e-6) &&
              (uno.avr().readData(AvrCore::REG_PORTB) & (1u << 5)) == 0);

        // Step another 0.5 ms (8000 cycles): toggles back HIGH!
        uno.step(0.0005);
        const auto d13HighAgain = uno.pinSpec(13);
        check("AVR toggles D13 HIGH again on next half-period",
              d13HighAgain.digitalHigh && approx(d13HighAgain.theveninV, 5.0, 1e-6));

        // Performance check: stepping 10 ms (160,000 cycles) must be fast
        const auto t0 = std::chrono::steady_clock::now();
        uno.step(0.010);
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        check("AVR 10 ms (160k cycles) step completes rapidly (< 50 ms)", elapsedMs < 50.0,
              std::to_string(elapsedMs) + " ms");

        const auto loadedBytes = uno.avr().programBytes;
        const auto resetVector = uno.avr().flash[0];
        uno.reset();
        uno.step(0.1);
        const auto clipped = uno.avr().totalCycles;
        check("HEX: a capped step reports CPU time, not the full request",
              clipped >= 250000 && clipped <= 250008 &&
              approx(uno.simTimeSec(), static_cast<double>(clipped) / ArduinoUno::kClockHz, 1e-12));
        uno.avr().halted = true;
        uno.step(0.1);
        check("HEX: a halted CPU cannot spend the requested time",
              uno.avr().totalCycles == clipped &&
              approx(uno.simTimeSec(), static_cast<double>(clipped) / ArduinoUno::kClockHz, 1e-12));
        uno.reset();
        check("HEX: reset clears CPU clock and keeps the loaded image",
              uno.simTimeSec() == 0.0 && uno.avr().totalCycles == 0 &&
              !uno.avr().halted && uno.activeSketchId() == "custom_hex" && loadedBytes > 0 &&
              uno.avr().programBytes == loadedBytes && uno.avr().flash[0] == resetVector);
        uno.setMaxCyclesPerStep(4096);
        uno.step(.1);
        check("HEX: a smaller caller budget is respected",
              uno.avr().totalCycles >= 4096 && uno.avr().totalCycles <= 4104 &&
              approx(uno.simTimeSec(), static_cast<double>(uno.avr().totalCycles) / ArduinoUno::kClockHz, 1e-12));
        const bool builtin = uno.selectSketch("blink_d13");
        uno.step(.1);
        check("Builtin: its logical clock does not depend on the AVR cycle budget",
              builtin && approx(uno.simTimeSec(), .1, 1e-12) && uno.avr().totalCycles == 0);
    }

    // ------------------------------------------------------------------------
    // 3. Deep AVR ISA, SRAM/Stack, Hardware ADC & Timer PWM Verification
    // ------------------------------------------------------------------------
    std::printf("\n[3] AVR ISA (ALU, Stack, X/Y/Z, Branches, Hardware ADC & PWM)\n");
    {
        // Program exercising: LDI, ADD, SUB, AND, OR, SWAP, LSR, MOVW, ADIW, PUSH, POP, ST X+, LD -X, CPI, BREQ,
        // Hardware ADC read (A0), Hardware Timer0/Timer1 PWM config!
        std::vector<std::uint16_t> prog;
        prog.push_back(opLdi(16, 0x12)); // R16 = 0x12
        prog.push_back(opLdi(17, 0x34)); // R17 = 0x34
        prog.push_back(opAdd(16, 17));   // R16 = 0x46
        prog.push_back(opSub(16, 17));   // R16 = 0x12
        prog.push_back(opSwap(16));      // R16 = 0x21
        prog.push_back(opLsr(16));       // R16 = 0x10, C = 1
        prog.push_back(opOr(16, 17));    // R16 = 0x34
        prog.push_back(opAnd(16, 17));   // R16 = 0x34
        prog.push_back(opPush(16));      // push 0x34
        prog.push_back(opLdi(16, 0x00)); // clear R16
        prog.push_back(opPop(18));       // R18 = 0x34

        // X = 0x0100 (SRAM start), ST X+, R18; LD R19, -X; ADIW R26(X), 5
        prog.push_back(opLdi(26, 0x00));
        prog.push_back(opLdi(27, 0x01));
        prog.push_back(opStXPlus(18));   // SRAM[0x0100] = 0x34, X = 0x0101
        prog.push_back(opLdMinusX(19));  // X = 0x0100, R19 = 0x34
        prog.push_back(opAdiw(1, 5));    // X (R27:R26, pairIdx=1) = 0x0105
        prog.push_back(opMovw(20, 26));  // R21:R20 = 0x0105

        // Conditional branch: CPI R19, 0x34 -> BREQ +1 (skips bad LDI R22, 0xFF)
        prog.push_back(opLdi(22, 0x77));
        prog.push_back(opCpi(19, 0x34));
        prog.push_back(opBreq(1));
        prog.push_back(opLdi(22, 0xFF)); // skipped!

        // Trigger Hardware ADC on channel 0 (ADMUX=0x40 AVcc, ADCSRA=0xC7 ADEN|ADSC)
        prog.push_back(opLdi(23, 0x40));
        prog.push_back(0x9370u); prog.push_back(AvrCore::REG_ADMUX); // STS ADMUX, R23
        prog.push_back(opLdi(23, 0xC7));
        prog.push_back(0x9370u); prog.push_back(AvrCore::REG_ADCSRA); // STS ADCSRA, R23
        prog.push_back(0x9180u); prog.push_back(AvrCore::REG_ADCL);   // LDS R24, ADCL
        prog.push_back(0x9190u); prog.push_back(AvrCore::REG_ADCH);   // LDS R25, ADCH

        // Configure Hardware Timer0 PWM on D6 (PD6 = OC0A): DDRD|=1<<6, TCCR0A=0x83, OCR0A=128
        prog.push_back(opSbi(0x0A, 6)); // DDRD bit 6
        prog.push_back(opLdi(23, 0x83));
        prog.push_back(opOut(0x24, 23)); // TCCR0A (Data 0x44 -> I/O 0x24)
        prog.push_back(opLdi(23, 128));
        prog.push_back(opOut(0x27, 23)); // OCR0A  (Data 0x47 -> I/O 0x27)
        prog.push_back(0xCFFF);          // RJMP -1 (halt spin)

        ArduinoUno uno;
        std::string err;
        const std::string hex = AvrCore::encodeIntelHex(prog);
        check("ISA test HEX loaded", uno.loadIntelHex(hex, err), err);
        uno.applyExternalPinVoltages({{"A0", 2.50}});
        uno.step(0.0001); // 1600 cycles -> finishes program and spins on RJMP -1

        const auto& c = uno.avr();
        check("ALU + PUSH/POP -> R18 == 0x34", c.regs[18] == 0x34);
        check("ST X+ / LD -X SRAM round-trip -> R19 == 0x34", c.regs[19] == 0x34 && c.sram[0] == 0x34);
        check("ADIW + MOVW -> R21:R20 == 0x0105", c.regs[20] == 0x05 && c.regs[21] == 0x01);
        check("CPI + BREQ skipped bad write -> R22 == 0x77", c.regs[22] == 0x77);
        const int hwAdc = c.regs[24] | (static_cast<int>(c.regs[25]) << 8);
        check("Hardware AVR ADC (ADMUX/ADCSRA/ADCL/ADCH @ 2.50V) == 512 +/- 1",
              std::abs(hwAdc - 512) <= 1, "raw=" + std::to_string(hwAdc));
        const auto d6 = uno.pinSpec("D6");
        check("Hardware Timer0 OCR0A=128 drives D6 PWM (~50% duty, 25 Ohm)",
              d6.mode == PinMode::PwmOutput && approx(d6.pwmDuty, 128.0 / 255.0, 1e-3) &&
              approx(d6.theveninV, 5.0 * 128.0 / 255.0, 1e-2) && approx(d6.theveninR, 25.0, 1e-6));

        // Additional AVR ISA coverage: SEC/CLC/SEI/CLI, ADC, SBC, COM, NEG, INC, DEC, ASR, ROR,
        // JMP, CALL, RETI, Y/Z indirect LD/ST, BRLO, BRGE, SBIS, SBIC, SBRC
        AvrCore isa2;
        std::vector<std::uint16_t> p2;
        p2.push_back(0x9408u); // SEC (C=1)
        p2.push_back(0x9478u); // SEI (I=1)
        p2.push_back(opLdi(16, 0x05));
        p2.push_back(opLdi(17, 0x03));
        p2.push_back(0x1F01u); // ADC R16, R17 -> 5 + 3 + 1 = 9
        p2.push_back(0x9488u); // CLC (C=0)
        p2.push_back(0x94F8u); // CLI (I=0)
        p2.push_back(0x9503u); // INC R16 -> 10
        p2.push_back(0x950Au); // DEC R16 -> 9
        p2.push_back(0x9500u); // COM R16 -> ~9 = 0xF6 (sets C=1)
        p2.push_back(0x9501u); // NEG R16 -> 0 - 0xF6 = 0x0A
        p2.push_back(0x9505u); // ASR R16 -> 0x05
        p2.push_back(0x9408u); // SEC (C=1)
        p2.push_back(0x9507u); // ROR R16 -> 0x82, C=1
        // ST Y, R16 (Y=0x0120) then LDD R18, Y+0 and ST Z+, R18 (Z=0x0130)
        p2.push_back(opLdi(28, 0x20));
        p2.push_back(opLdi(29, 0x01));
        p2.push_back(0x8308u); // ST Y, R16
        p2.push_back(0x8128u); // LD R18, Y
        p2.push_back(opLdi(30, 0x30));
        p2.push_back(opLdi(31, 0x01));
        p2.push_back(0x9321u); // ST Z+, R18
        // CALL subroutine at word 26 (32-bit CALL: 0x940E, addr)
        p2.push_back(0x940Eu);
        p2.push_back(26u);
        // JMP to word 28 (32-bit JMP: 0x940C, addr)
        p2.push_back(0x940Cu);
        p2.push_back(28u);
        // word 25: sentinel (should be jumped over)
        p2.push_back(opLdi(19, 0xEE));
        // word 26..27: subroutine sets R19 = 0x42 and RETI (also sets I=1!)
        p2.push_back(opLdi(19, 0x42));
        p2.push_back(0x9518u); // RETI
        // word 28: halt spin
        p2.push_back(0xCFFFu); // RJMP -1

        const std::string hex2 = AvrCore::encodeIntelHex(p2);
        check("Extended ISA program HEX loaded", isa2.loadIntelHex(hex2, err), err);
        isa2.stepCycles(200);
        check("SEC/CLC/ADC/INC/DEC/COM/NEG/ASR/ROR -> R16 == 0x82", isa2.regs[16] == 0x82);
        check("Y/Z indirect LD/ST -> R18 == 0x82 & SRAM[0x30] == 0x82",
              isa2.regs[18] == 0x82 && isa2.sram[0x20] == 0x82 && isa2.sram[0x30] == 0x82);
        check("32-bit CALL + RETI + 32-bit JMP -> R19 == 0x42 & SREG.I == 1",
              isa2.regs[19] == 0x42 && (isa2.sreg & AvrCore::SREG_I) != 0);
    }

    // ------------------------------------------------------------------------
    // 4. Electrical Pin Model & Overcurrent Fault Protection
    // ------------------------------------------------------------------------
    std::printf("\n[4] Electrical pin model (Thevenin V/R & 40 mA overcurrent)\n");
    {
        ArduinoUno uno;
        uno.pinMode(13, PinMode::Output);
        uno.digitalWrite(13, true);
        const auto outHi = uno.pinSpec("D13");
        check("OUTPUT HIGH -> 5.0V / 25 Ohm",
              outHi.mode == PinMode::Output && approx(outHi.theveninV, 5.0, 1e-6) && approx(outHi.theveninR, 25.0, 1e-6));

        uno.digitalWrite(13, false);
        const auto outLo = uno.pinSpec("D13");
        check("OUTPUT LOW -> 0.0V / 25 Ohm",
              outLo.mode == PinMode::Output && approx(outLo.theveninV, 0.0, 1e-6) && approx(outLo.theveninR, 25.0, 1e-6));

        uno.pinMode(2, PinMode::InputPullup);
        const auto pullup = uno.pinSpec("D2");
        check("INPUT_PULLUP -> 5.0V / 35 kOhm",
              pullup.mode == PinMode::InputPullup && approx(pullup.theveninV, 5.0, 1e-6) &&
              approx(pullup.theveninR, 35000.0, 1e-6));

        uno.pinMode(4, PinMode::Input);
        const auto inp = uno.pinSpec("D4");
        check("INPUT -> 0.0V / 10 MOhm",
              inp.mode == PinMode::Input && approx(inp.theveninV, 0.0, 1e-6) &&
              approx(inp.theveninR, 1e7, 1e-3));

        // Safe current (20 mA) vs boundary (40 mA) vs overcurrent (45 mA & -50 mA)
        uno.digitalWrite(13, true);
        uno.applyExternalPinVoltages({{"D13", 4.5}}, {{"D13", 0.020}});
        check("20 mA load -> overcurrentFault == false", !uno.pinSpec("D13").overcurrentFault);

        uno.applyExternalPinVoltages({{"D13", 4.0}}, {{"D13", 0.040}});
        check("40 mA exact boundary -> overcurrentFault == false", !uno.pinSpec("D13").overcurrentFault);

        uno.applyExternalPinVoltages({{"D13", 3.8}}, {{"D13", 0.045}});
        check("+45 mA overload -> overcurrentFault == true", uno.pinSpec("D13").overcurrentFault);

        uno.applyExternalPinVoltages({{"D13", 5.5}}, {{"D13", -0.050}});
        check("-50 mA sink overload -> overcurrentFault == true", uno.pinSpec("D13").overcurrentFault);

        // Instantaneous PWM voltage check
        uno.analogWrite(9, 128);
        const double vStart = uno.instantaneousPinVoltage(9, 0.0001);
        const double vLate = uno.instantaneousPinVoltage(9, 0.0018);
        check("PWM instantaneous voltage switches 5V / 0V",
              approx(vStart, 5.0, 1e-6) && approx(vLate, 0.0, 1e-6));
        check("electricalPins() returns all 20 GPIO pins (D0..D13, A0..A5)",
              uno.electricalPins().size() == 20 && uno.pinSpec(0).name == "D0" && uno.pinSpec(19).name == "A5");
    }

    // ------------------------------------------------------------------------
    // 4b. Servo timing is independent of analogWrite on the same physical pin.
    {
        // Each MCU embeds flash and EEPROM. Keep the 1 MiB Windows test
        // stack available for the nested instruction and peripheral calls.
        auto servoBoard = std::make_unique<ArduinoUno>();
        auto& uno = *servoBoard;
        constexpr int pins[]{3,5,6,9};
        constexpr double angles[]{0.,90.,180.,45.};
        constexpr double widthsUs[]{1000.,1500.,2000.,1250.};
        for (int i=0; i<4; ++i) uno.setServoAngle(pins[i],angles[i]);
        for (int i=0; i<4; ++i) {
            const auto p = uno.pinSpec(pins[i]);
            bool timing = approx(p.pwmDuty, widthsUs[i]/20000., 1e-10) &&
                          approx(p.theveninV, 5.*p.pwmDuty, 1e-10);
            for (double t : {0., .020, .040}) {
                auto v = [&](double us){return uno.instantaneousPinVoltage(pins[i], t+us*1e-6);};
                timing &= v(5.) == 5. && v(widthsUs[i]-5.) == 5. &&
                          v(widthsUs[i]+5.) == 0. && v(6200.) == 0. && v(19995.) == 0.;
            }
            check("Servo 20 ms: pulse width, low interval and DC mean", timing, p.name);
        }
        const auto packet = uno.toJson();
        std::string error;
        check("Servo JSON: frame, pulse and instantaneous command are distinct from DC",
              JsonValidator(packet).validate(error) &&
              packet.find("\"servoFrameUs\":20000") != std::string::npos &&
              packet.find("\"servoPulseUs\":1250") != std::string::npos &&
              packet.find("\"servoCommandV\":5") != std::string::npos);
        uno.analogWrite(3,26);
        uno.analogWrite(5,26);
        uno.pinMode(6,PinMode::Input);
        uno.digitalWrite(9,true);
        check("Low-duty ordinary PWM resumes on D3 and D5; digitalWrite clears D9 servo",
              uno.actuators().servoAnglesByPin.empty() &&
              uno.instantaneousPinVoltage(3,.00103) == 0. &&
              uno.instantaneousPinVoltage(5,.00103) == 5. &&
              uno.instantaneousPinVoltage(9,.005) == 5. &&
              uno.toJson().find("\"servoFrameUs\"") == std::string::npos);
        check("DL P2: select sketch", uno.selectSketch("dl_p2_i2c_servos_l298n"));
        uno.step(.05);
        bool allFour = true;
        for (int pin : pins) allFour &= uno.instantaneousPinVoltage(pin,.0015) == 0.;
        uno.applyExternalPinVoltages({{"ARD:D8",5.},{"ARD:D11",5.},{"ARD:D12",5.},
                                      {"ARD:D13",5.},{"ARD:D4",5.}});
        uno.step(.05);
        for (int pin : pins) allFour &= uno.instantaneousPinVoltage(pin,.0215) == 5. &&
                                        uno.instantaneousPinVoltage(pin,.0221) == 0.;
        check("DL P2: four servo controls change without changing D10 motor PWM",
              allFour && uno.actuators().servoAnglesByPin.size() == 4 &&
              uno.actuators().l298nDirection == "CW" &&
              uno.instantaneousPinVoltage(10,.0018) == 0. &&
              uno.instantaneousPinVoltage(10,.0021) == 5.);
    }

    // 4c. AVR GPIO telemetry and actuator inference, without loading or running HEX.
    {
        auto servoBoard = std::make_unique<ArduinoUno>();
        auto& uno = *servoBoard;
        check("Select AVR mode for synthetic GPIO register writes", uno.selectSketch("custom_hex"));
        auto& avr = uno.avr();
        auto writeAt = [&](std::uint64_t us, std::uint16_t reg, std::uint8_t value) {
            avr.totalCycles = us * 16;
            avr.writeData(reg, value);
        };
        auto pulse = [&](int pin, std::uint64_t start, std::uint64_t width) {
            const auto reg = pin < 8 ? AvrCore::REG_PORTD : AvrCore::REG_PORTB;
            const auto mask = static_cast<std::uint8_t>(1u << (pin < 8 ? pin : pin - 8));
            const auto base = static_cast<std::uint8_t>(avr.readData(reg) & ~mask);
            writeAt(start, reg, static_cast<std::uint8_t>(base | mask));
            writeAt(start + width, reg, base);
            uno.step(0.);
        };
        auto widthIs = [&](int pin, double expected) {
            const auto& widths = avr.servoPulseUsByPin();
            const auto it = widths.find(pin);
            return it != widths.end() && approx(it->second, expected, 1e-9);
        };
        auto angleIs = [&](int pin, double expected) {
            const auto& angles = uno.actuators().servoAnglesByPin;
            const auto it = angles.find(pin);
            return it != angles.end() && approx(it->second, expected, 1e-9);
        };

        avr.writeData(AvrCore::REG_DDRB, 0x04); // D10 = PB2; start at cycle zero.
        pulse(10, 0, 1500);
        check("Isolated D10 pulse at cycle zero has raw width but no inferred servo",
              widthIs(10, 1500.) && uno.actuators().servoAnglesByPin.empty());
        pulse(10, 2000, 1500);
        check("Fast repeated GPIO pulses are not a 20 ms servo train",
              widthIs(10, 1500.) && uno.actuators().servoAnglesByPin.empty());

        // D10 is not blacklisted; a partially configured L298N is not a role.
        uno.bindL298nPins(7, -1, 10);
        pulse(10, 22000, 1000);
        check("Unreserved D10 can carry a valid servo command", angleIs(10, 45.));
        writeAt(42000, AvrCore::REG_PORTB, 0x04);
        writeAt(43500, AvrCore::REG_DDRB, 0);
        uno.step(0.);
        check("DDR release is not a falling edge and clears telemetry and servo state",
              !avr.servoPulseUsByPin().contains(10) && uno.actuators().servoAnglesByPin.empty() &&
              uno.pinSpec(10).mode == PinMode::InputPullup);
        writeAt(60000, AvrCore::REG_PORTB, 0);
        writeAt(60000, AvrCore::REG_DDRB, 0x04);
        pulse(10, 61000, 1500);
        check("An output re-enabled after DDR release still needs two frames",
              widthIs(10, 1500.) && uno.actuators().servoAnglesByPin.empty());

        uno.reset();
        uno.bindL298nPins(7, 2, 10);
        avr.writeData(AvrCore::REG_DDRB, 0x06); // D9 and D10
        avr.writeData(AvrCore::REG_DDRD, 0xec); // D2, D3, D5, D6 and D7
        avr.writeData(AvrCore::REG_PORTD, 0x80); // L298N IN1=1, IN2=0
        constexpr int pins[]{3, 5, 6, 9};
        constexpr std::uint64_t widths[]{500, 1000, 1500, 2500};
        constexpr double angles[]{0., 45., 90., 180.};
        for (std::uint64_t frame : {0u, 20000u}) {
            for (int i = 0; i < 4; ++i) pulse(pins[i], frame + 3000 * i, widths[i]);
            pulse(10, frame + 12000, 1500);
        }
        bool allFour = uno.actuators().servoAnglesByPin.size() == 4;
        for (int i = 0; i < 4; ++i) allFour &= angleIs(pins[i], angles[i]);
        check("Four recurring servo GPIOs map to their own angles while D10 ENA remains raw",
              allFour && widthIs(10, 1500.) && !uno.actuators().servoAnglesByPin.contains(10) &&
              uno.actuators().servoAngleDeg == 180.);
        avr.writeData(AvrCore::REG_TCCR1A, 0x21); // OC1B enabled, 8-bit PWM
        avr.writeData(AvrCore::REG_OCR1BL, 200);
        uno.step(0.);
        check("Excluding ENA from servo inference preserves hardware PWM duty and motor direction",
              uno.pinSpec(10).mode == PinMode::PwmOutput &&
              approx(uno.actuators().l298nPwm, 200. / 255., 1e-9) &&
              uno.actuators().l298nDirection == "CW");
        avr.totalCycles = 57000 * 16;
        uno.step(0.);
        check("Expired inferred servo commands disappear, without dropping raw width or stepping firmware",
              uno.actuators().servoAnglesByPin.empty() && widthIs(9, 2500.) &&
              avr.totalCycles == 57000 * 16 && avr.pc == 0 && avr.programBytes == 0);
    }

    // ------------------------------------------------------------------------
    // 5. Closed-loop ADC Voltmeter (A0 = 2.50 V -> 512, D8..D11, LCD, Serial)
    // ------------------------------------------------------------------------
    std::printf("\n[5] Closed-loop ADC voltmeter sketch (A0 -> bargraph + LCD + Serial)\n");
    {
        ArduinoUno uno;
        check("selectSketch(\"adc_voltmeter_a0\") succeeds", uno.selectSketch("adc_voltmeter_a0"));
        uno.applyExternalPinVoltages({{"A0", 2.50}});
        const int adcMid = uno.analogRead(14);
        check("analogRead(A0 @ 2.50V) == 512 +/- 1", std::abs(adcMid - 512) <= 1, "adc=" + std::to_string(adcMid));

        uno.step(0.05);
        check("Bargraph @ 2.50V: D8=HIGH, D9=HIGH, D10=LOW, D11=LOW",
              uno.pinSpec("D8").digitalHigh && uno.pinSpec("D9").digitalHigh &&
              !uno.pinSpec("D10").digitalHigh && !uno.pinSpec("D11").digitalHigh);
        check("LCD line0 & line1 populated (16 chars each) with 2.50V & 512",
              uno.actuators().lcdLine0.size() == 16 && uno.actuators().lcdLine1.size() == 16 &&
              uno.actuators().lcdLine1.find("2.50") != std::string::npos &&
              uno.actuators().lcdLine1.find("512") != std::string::npos,
              "'" + uno.actuators().lcdLine1 + "'");
        check("Serial output reports calibrated voltage & ADC",
              uno.actuators().serialLog.find("2.50") != std::string::npos &&
              uno.actuators().serialLog.find("512") != std::string::npos);

        // Full scale 4.50 V -> all 4 bargraph LEDs HIGH
        uno.applyExternalPinVoltages({{"A0", 4.50}});
        uno.step(0.30);
        check("Bargraph @ 4.50V: D8..D11 all HIGH",
              uno.pinSpec("D8").digitalHigh && uno.pinSpec("D9").digitalHigh &&
              uno.pinSpec("D10").digitalHigh && uno.pinSpec("D11").digitalHigh);
    }

    // ------------------------------------------------------------------------
    // 6. Built-in Blink D13 & PWM Fade D9 Sketches
    // ------------------------------------------------------------------------
    std::printf("\n[6] Built-in Blink D13 & PWM Fade D9 sketches\n");
    {
        ArduinoUno uno;
        check("selectSketch(\"blink_d13\") succeeds", uno.selectSketch("blink_d13"));
        uno.step(0.01);
        check("blink_d13 starts D13 HIGH", uno.pinSpec("D13").digitalHigh);
        uno.step(0.50);
        check("blink_d13 flips D13 LOW after 0.5 s", !uno.pinSpec("D13").digitalHigh);
        uno.step(0.50);
        check("blink_d13 flips D13 HIGH after 1.0 s", uno.pinSpec("D13").digitalHigh);

        check("selectSketch(\"pwm_fade_d9\") succeeds", uno.selectSketch("pwm_fade_d9"));
        uno.applyExternalPinVoltages({{"A0", 2.50}});
        uno.step(0.05);
        check("pwm_fade_d9 tracks A0=2.50V (~50% PWM duty on D9)",
              uno.pinSpec("D9").mode == PinMode::PwmOutput && approx(uno.pinSpec("D9").pwmDuty, 0.5, 0.02));
    }

    // ------------------------------------------------------------------------
    // 7. NTC Temperature Alarm Sketch (25 C calm vs 55 C alarm)
    // ------------------------------------------------------------------------
    std::printf("\n[7] NTC temperature alarm sketch (25 C calm vs 55 C buzzer + D13)\n");
    {
        ArduinoUno uno;
        check("selectSketch(\"ntc_temp_alarm\") succeeds", uno.selectSketch("ntc_temp_alarm"));
        uno.sensors().ambientTempC = 25.0;
        uno.step(0.05);
        check("25 C: buzzer OFF, D13 LOW, LCD NORMAL",
              !uno.actuators().buzzerOn && approx(uno.actuators().buzzerFreqHz, 0.0, 1e-6) &&
              !uno.pinSpec("D13").digitalHigh &&
              uno.actuators().lcdLine1.find("NORMAL") != std::string::npos,
              uno.actuators().lcdLine0 + " | " + uno.actuators().lcdLine1);

        uno.sensors().ambientTempC = 55.0;
        uno.step(0.05);
        check("55 C: buzzer ON (2000 Hz), D6 PWM active, D13 alarm HIGH, LCD ALARM",
              uno.actuators().buzzerOn && approx(uno.actuators().buzzerFreqHz, 2000.0, 1e-6) &&
              uno.pinSpec("D13").digitalHigh && uno.pinSpec("D6").mode == PinMode::PwmOutput &&
              uno.actuators().lcdLine1.find("ALARM") != std::string::npos,
              uno.actuators().lcdLine0 + " | " + uno.actuators().lcdLine1);
    }

    // ------------------------------------------------------------------------
    // 8. HC-SR04 Ultrasonic Sensor + Servo Radar Sketch
    // ------------------------------------------------------------------------
    std::printf("\n[8] HC-SR04 ultrasonic sensor + Servo radar sketch\n");
    {
        ArduinoUno uno;
        check("selectSketch(\"hcsr04_servo_radar\") succeeds", uno.selectSketch("hcsr04_servo_radar"));

        uno.sensors().distanceCm = 10.0;
        check("HC-SR04 echo pulse @ 10 cm == 580 us", approx(uno.hcsr04EchoPulseUs(), 580.0, 1e-6));
        uno.step(0.05);
        const double angleClose = uno.actuators().servoAngleDeg;
        check("10 cm -> close servo angle (< 20 deg) & warning LED D12 HIGH",
              angleClose >= 0.0 && angleClose < 20.0 && uno.pinSpec("D12").digitalHigh &&
              uno.actuators().lcdLine1.find("WARN") != std::string::npos,
              "angle=" + std::to_string(angleClose));

        uno.sensors().distanceCm = 80.0;
        check("HC-SR04 echo pulse @ 80 cm == 4640 us", approx(uno.hcsr04EchoPulseUs(), 4640.0, 1e-6));
        uno.step(0.30);
        const double angleFar = uno.actuators().servoAngleDeg;
        check("Radar D9: 1.5 ms still high at 80 cm; inactive until the next frame",
              uno.instantaneousPinVoltage(9,.0015) == 5. &&
              uno.instantaneousPinVoltage(9,.0062) == 0. &&
              uno.instantaneousPinVoltage(9,.0215) == 5.);
        check("80 cm -> larger servo angle (> 130 deg) & warning LED D12 LOW",
              angleFar > 130.0 && angleFar <= 180.0 && !uno.pinSpec("D12").digitalHigh &&
              uno.actuators().lcdLine1.find("OK") != std::string::npos,
              "angle=" + std::to_string(angleFar));
    }

    // ------------------------------------------------------------------------
    // 9. Custom Arduino C-like Sketch Interpreter
    // ------------------------------------------------------------------------
    std::printf("\n[9] Custom Arduino C-like sketch interpreter\n");
    {
        ArduinoUno uno;
        std::string err;
        const std::string snippet = R"(pinMode(13, OUTPUT); digitalWrite(13, HIGH); Serial.println("TEC");)";
        check("Bare snippet compiles cleanly", uno.loadSketchSource(snippet, err), err);
        uno.step(0.01);
        check("Interpreter: logical time advances independently of AVR cycles",
              approx(uno.simTimeSec(), .01, 1e-12) && uno.avr().totalCycles == 0);
        check("Bare snippet sets D13 OUTPUT HIGH (5.0V/25 Ohm)",
              uno.pinSpec("D13").mode == PinMode::Output && uno.pinSpec("D13").digitalHigh &&
              approx(uno.pinSpec("D13").theveninV, 5.0, 1e-6));
        check("Bare snippet prints \"TEC\" to Serial",
              uno.actuators().serialLog.find("TEC\n") != std::string::npos, uno.actuators().serialLog);

        // Full setup()/loop() sketch with variables, map(), if/else, for loop, and cooperative delay()
        const std::string fullSketch = R"(
            int led = 13;
            void setup() {
                Serial.begin(9600);
                pinMode(led, OUTPUT);
                pinMode(9, OUTPUT);
                int sum = 0;
                for (int i = 0; i < 4; i++) {
                    sum += i;
                }
                Serial.println(sum);
            }
            void loop() {
                int v = analogRead(A0);
                int pwm = map(v, 0, 1023, 0, 255);
                analogWrite(9, pwm);
                if (v > 500) {
                    digitalWrite(led, HIGH);
                } else {
                    digitalWrite(led, LOW);
                }
                delay(200);
                digitalWrite(led, LOW);
                delay(200);
            }
        )";
        check("Full setup/loop sketch compiles", uno.loadSketchSource(fullSketch, err), err);
        uno.applyExternalPinVoltages({{"A0", 3.5}}); // raw ~716 (> 500), pwm ~178
        uno.step(0.05);
        check("for-loop sum (0+1+2+3=6) printed by setup()",
              uno.actuators().serialLog.find("6\n") != std::string::npos, uno.actuators().serialLog);
        check("if-branch sets D13 HIGH and map() sets D9 PWM (~70%)",
              uno.pinSpec("D13").digitalHigh && uno.pinSpec("D9").mode == PinMode::PwmOutput &&
              approx(uno.pinSpec("D9").pwmDuty, 178.0 / 255.0, 0.02));

        // Advance past first delay(200) -> D13 goes LOW!
        uno.step(0.20);
        check("Cooperative delay(200) resumes and sets D13 LOW", !uno.pinSpec("D13").digitalHigh);

        // Advance past second delay(200) -> loop() restarts, D13 goes HIGH again!
        uno.step(0.20);
        check("Second delay(200) restarts loop() and sets D13 HIGH", uno.pinSpec("D13").digitalHigh);

        // Negative syntax tests
        check("Invalid sketch (unterminated string) rejected",
              !uno.loadSketchSource("Serial.println(\"oops);", err) && !err.empty(), err);
        check("Invalid sketch (missing semicolon) rejected",
              !uno.loadSketchSource("pinMode(13, OUTPUT)", err) && !err.empty(), err);
    }

    // ------------------------------------------------------------------------
    // 10. toJson() Strict RFC-8259 Validation & Escaping
    // ------------------------------------------------------------------------
    std::printf("\n[10] toJson() RFC-8259 validation & schema checks\n");
    {
        ArduinoUno uno;
        uno.selectSketch("adc_voltmeter_a0");
        uno.applyExternalPinVoltages({{"A0", 2.50}});
        uno.step(0.05);
        uno.appendSerial("Quote \"test\" & slash \\ and newline\n");

        const std::string json = uno.toJson();
        std::string jsonErr;
        JsonValidator validator(json);
        check("toJson() passes strict RFC-8259 JSON parser", validator.validate(jsonErr), jsonErr);
        check("toJson() includes required top-level fields",
              json.find("\"board\"") != std::string::npos &&
              json.find("\"powerRails\"") != std::string::npos &&
              json.find("\"avr\"") != std::string::npos &&
              json.find("\"pins\"") != std::string::npos &&
              json.find("\"sensors\"") != std::string::npos &&
              json.find("\"actuators\"") != std::string::npos);
        check("toJson() properly escapes quotes & backslashes in serialLog",
              json.find("\\\"test\\\"") != std::string::npos && json.find("\\\\") != std::string::npos);
    }

    // ------------------------------------------------------------------------
    // 11. Hardware SPI (W25Q128), Persistent EEPROM, PCINT/INT0 & Extra I2C Slaves
    // ------------------------------------------------------------------------
    std::printf("\n[11] Hardware SPI (W25Q128), Persistent EEPROM, PCINT/INT0 & I2C Slaves\n");
    {
        AvrCore core;
        // A. Persistent EEPROM with EEMPE write-protection & reset(false) persistence
        core.writeData(AvrCore::REG_EEARL, 0x10);
        core.writeData(AvrCore::REG_EEARH, 0x00);
        core.writeData(AvrCore::REG_EEDR, 0xA5);
        // Negative test: writing EEPE without EEMPE must NOT write EEPROM
        core.writeData(AvrCore::REG_EECR, 0x02);
        check("EEPROM write without EEMPE is rejected by hardware protection",
              core.readEepromByte(0x10) == 0xFFu && core.eepromWriteCount() == 0);
        // Valid sequence: EEMPE then EEPE
        core.writeData(AvrCore::REG_EECR, 0x04);
        core.writeData(AvrCore::REG_EECR, 0x02);
        core.stepCycles(40);
        // Read back via EERE
        core.writeData(AvrCore::REG_EEDR, 0x00);
        core.writeData(AvrCore::REG_EECR, 0x01);
        check("EEPROM EEMPE->EEPE write and EERE readback == 0xA5",
              core.readData(AvrCore::REG_EEDR) == 0xA5u && core.eepromWriteCount() == 1);
        // Persist across hardware reset(false) and binary file save/load
        core.reset(false);
        check("EEPROM persists across hardware reset(false)", core.readEepromByte(0x10) == 0xA5u);
        const auto eeFile = std::filesystem::temp_directory_path() / "tec_avr_eeprom_test.bin";
        check("EEPROM save/load file round-trip",
              core.saveEepromToFile(eeFile) && [&]() {
                  auto core2 = std::make_unique<AvrCore>();
                  bool ok = core2->loadEepromFromFile(eeFile) && core2->readEepromByte(0x10) == 0xA5u;
                  std::error_code ec; std::filesystem::remove(eeFile, ec);
                  return ok;
              }());

        // B. Hardware SPI master + W25Q128 NOR Flash (CS = PB2 = D10)
        core.writeData(AvrCore::REG_DDRB, 0x2Cu);  // PB2(SS), PB3(MOSI), PB5(SCK) outputs
        core.writeData(AvrCore::REG_PORTB, 0x04u); // CS HIGH
        core.writeData(AvrCore::REG_SPCR, 0x50u);  // SPE | MSTR (fosc/4 = 32 cycles/byte)
        auto spiXfer = [&](std::uint8_t b) -> std::uint8_t {
            core.writeData(AvrCore::REG_SPDR, b);
            core.stepCycles(40);
            return core.readData(AvrCore::REG_SPDR);
        };
        // Read JEDEC ID (0x9F -> EF 40 18)
        core.writeData(AvrCore::REG_PORTB, 0x00u); // CS LOW
        (void)spiXfer(0x9Fu);
        const std::uint8_t jedec0 = spiXfer(0x00u);
        const std::uint8_t jedec1 = spiXfer(0x00u);
        const std::uint8_t jedec2 = spiXfer(0x00u);
        core.writeData(AvrCore::REG_PORTB, 0x04u); // CS HIGH
        check("SPI W25Q128 JEDEC ID == EF 40 18",
              jedec0 == 0xEFu && jedec1 == 0x40u && jedec2 == 0x18u);

        // WREN (0x06) + Page Program (0x02 @ 0x001000) + Read (0x03) + Sector Erase (0x20)
        core.writeData(AvrCore::REG_PORTB, 0x00u); (void)spiXfer(0x06u); core.writeData(AvrCore::REG_PORTB, 0x04u);
        core.writeData(AvrCore::REG_PORTB, 0x00u);
        (void)spiXfer(0x02u); (void)spiXfer(0x00u); (void)spiXfer(0x10u); (void)spiXfer(0x00u);
        (void)spiXfer(0x5Au); (void)spiXfer(0xC3u);
        core.writeData(AvrCore::REG_PORTB, 0x04u);
        core.writeData(AvrCore::REG_PORTB, 0x00u);
        (void)spiXfer(0x03u); (void)spiXfer(0x00u); (void)spiXfer(0x10u); (void)spiXfer(0x00u);
        const std::uint8_t r0 = spiXfer(0x00u);
        const std::uint8_t r1 = spiXfer(0x00u);
        core.writeData(AvrCore::REG_PORTB, 0x04u);
        check("SPI W25Q128 Page Program & Readback == 0x5A, 0xC3", r0 == 0x5Au && r1 == 0xC3u);
        core.writeData(AvrCore::REG_PORTB, 0x00u); (void)spiXfer(0x06u); core.writeData(AvrCore::REG_PORTB, 0x04u);
        core.writeData(AvrCore::REG_PORTB, 0x00u);
        (void)spiXfer(0x20u); (void)spiXfer(0x00u); (void)spiXfer(0x10u); (void)spiXfer(0x00u);
        core.writeData(AvrCore::REG_PORTB, 0x04u);
        check("SPI W25Q128 4KB Sector Erase restores 0xFF", core.readW25qByte(0x001000u) == 0xFFu);

        core.reset(false);
        core.setSpiLoopback(true);
        core.writeData(AvrCore::REG_SPCR, 0x50u);
        core.writeData(AvrCore::REG_SPDR, 0xABu);
        core.stepCycles(4);
        core.writeData(AvrCore::REG_SPDR, 0x19u);
        core.stepCycles(28);
        check("SPI WCOL preserves original byte, transfer count and completion time",
              core.spiTransferCount() == 1 && core.readData(AvrCore::REG_SPDR) == 0xABu &&
              (core.readData(AvrCore::REG_SPSR) & 0xC0u) == 0xC0u);
        core.flash[core.pc] = 0xB50Du; // IN r16, SPSR (I/O 0x2D)
        core.flash[core.pc+1] = 0xB51Eu; // IN r17, SPDR (I/O 0x2E)
        core.stepCycles(2);
        check("SPI SPSR then SPDR instruction reads clear SPIF and WCOL",
              core.regs[16] == 0xC0u && core.regs[17] == 0xABu && !(core.readData(AvrCore::REG_SPSR) & 0xC0u));

        // Exercise actual TWI register sequences, including repeated START, master NACK and STOP.
        core.reset(false);
        auto twi = [&](std::uint8_t control) {
            core.writeData(AvrCore::REG_TWCR, control);
            core.stepCycles(32);
            return core.readData(AvrCore::REG_TWSR) & 0xF8u;
        };
        auto send = [&](std::uint8_t value) {
            core.writeData(AvrCore::REG_TWDR, value);
            return twi(0x84);
        };
        auto beginTx = [&](std::uint8_t addr) {
            return twi(0xA4) == 0x08 && send(static_cast<std::uint8_t>(addr << 1)) == 0x18;
        };
        auto readAt = [&](std::uint8_t addr, std::uint8_t reg, std::uint8_t expected) {
            return beginTx(addr) && send(reg) == 0x28 && twi(0xA4) == 0x10 &&
                   send(static_cast<std::uint8_t>((addr << 1) | 1u)) == 0x40 && twi(0x84) == 0x58 &&
                   core.readData(AvrCore::REG_TWDR) == expected && twi(0x94) == 0xF8;
        };
        check("TWI 0x27 LCD expander receives backlight write",
              beginTx(0x27) && send(0) == 0x28 && !core.lcdBacklight() && twi(0x94) == 0xF8);
        check("TWI 0x50 EEPROM page buffer wraps from 0x007F to 0x0040",
              beginTx(0x50) && send(0) == 0x28 && send(0x7F) == 0x28 && send(0xC5) == 0x28 &&
              send(0x1B) == 0x28 && twi(0x94) == 0xF8 && core.readI2cEeprom24c256(0x7F) == 0xC5 &&
              core.readI2cEeprom24c256(0x40) == 0x1B && core.readI2cEeprom24c256(0x80) == 0xFF);
        check("TWI 0x50 sequential read crosses page boundary without wrapping",
              beginTx(0x50) && send(0) == 0x28 && send(0x7F) == 0x28 && twi(0xA4) == 0x10 &&
              send(0xA1) == 0x40 && twi(0xC4) == 0x50 && core.readData(AvrCore::REG_TWDR) == 0xC5 &&
              twi(0x84) == 0x58 && core.readData(AvrCore::REG_TWDR) == 0xFF && twi(0x94) == 0xF8);
        check("TWI 0x68 MPU6050 WHO_AM_I", readAt(0x68, 0x75, 0x68));
        check("TWI 0x76 BME280 chip ID", readAt(0x76, 0xD0, 0x60));
        check("TWI 0x3C SSD1306 display enable, page select, pixel data",
              beginTx(0x3C) && send(0x00) == 0x28 && send(0xAF) == 0x28 && send(0xB2) == 0x28 &&
              twi(0x94) == 0xF8 && beginTx(0x3C) && send(0x40) == 0x28 && send(0xA5) == 0x28 &&
              twi(0x94) == 0xF8 && core.oledDisplayOn() && core.oledFramebuffer()[256] == 0xA5);
        check("TWI unassigned address returns SLA+W NACK", twi(0xA4) == 8 &&
              send(0x7Cu) == 0x20 && core.twiNackCount() == 1 && twi(0x94) == 0xF8);

        // C. Hardware PCINT2 (PD4) & INT0 (PD2 rising edge) interrupt dispatch
        AvrCore irqCore;
        // Put RJMP to ISR at PCINT2 (0x000A) and INT0 (0x0002), and RETI (0x9518) at ISRs:
        // At 0x0000: RJMP 0x0020 (0xC01F)
        // At 0x0002 (INT0): RJMP +0x2D -> 0x0030 (0xC02D)
        // At 0x000A (PCINT2): RJMP +0x2D -> 0x0038 (0xC02D)
        // At 0x0020: SEI (0x9478), NOP, RJMP -2 (0xCFFE)
        // At 0x0030 (INT0 ISR): INC R16 (0x9503), RETI (0x9518)
        // At 0x0038 (PCINT2 ISR): INC R17 (0x9513), RETI (0x9518)
        irqCore.flash[0x0000] = 0xC01Fu;
        irqCore.flash[0x0002] = 0xC02Du;
        irqCore.flash[0x000A] = 0xC02Du;
        irqCore.flash[0x0020] = 0x9478u; // SEI
        irqCore.flash[0x0021] = 0x0000u; // NOP
        irqCore.flash[0x0022] = 0xCFFEu; // RJMP -2
        irqCore.flash[0x0030] = 0x9503u; // INC R16
        irqCore.flash[0x0031] = 0x9518u; // RETI
        irqCore.flash[0x0038] = 0x9513u; // INC R17
        irqCore.flash[0x0039] = 0x9518u; // RETI
        irqCore.writeData(AvrCore::REG_PCICR, 0x04u);   // Enable PCIE2 (PORTD)
        irqCore.writeData(AvrCore::REG_PCMSK2, 0x10u);  // Mask PD4
        irqCore.writeData(AvrCore::REG_EICRA, 0x03u);   // INT0 rising edge
        irqCore.writeData(AvrCore::REG_EIMSK, 0x01u);   // Enable INT0
        irqCore.setExternalPortInputs(0, 0, 0x00u, 0, 0, 0xFFu);
        irqCore.stepCycles(20);
        irqCore.setExternalPortInputs(0, 0, 0x14u, 0, 0, 0xFFu); // Rising edge on PD2 (INT0) + PD4 (PCINT2)
        irqCore.stepCycles(40);
        check("Hardware INT0 (PD2 rising) & PCINT2 (PD4 change) vectors both dispatched",
              irqCore.regs[16] == 1 && irqCore.regs[17] == 1 &&
              irqCore.extIntTriggerCount() == 1 && irqCore.pcintTriggerCount() == 1);

        irqCore.reset(false);
        irqCore.flash[AvrCore::VEC_INT1] = 0x9523u; // INC R18
        irqCore.flash[AvrCore::VEC_INT1+1] = 0x9518u;
        irqCore.flash[AvrCore::VEC_PCINT0] = 0x9533u; // INC R19
        irqCore.flash[AvrCore::VEC_PCINT0+1] = 0x9518u;
        irqCore.flash[AvrCore::VEC_PCINT1] = 0x9543u; // INC R20
        irqCore.flash[AvrCore::VEC_PCINT1+1] = 0x9518u;
        irqCore.writeData(AvrCore::REG_PCICR, 3);
        irqCore.writeData(AvrCore::REG_PCMSK0, 1);
        irqCore.writeData(AvrCore::REG_PCMSK1, 2);
        irqCore.writeData(AvrCore::REG_EICRA, 0x0Cu);
        irqCore.writeData(AvrCore::REG_EIMSK, 2);
        irqCore.setExternalPortInputs(0, 0, 0, 1, 2, 8);
        irqCore.stepCycles(20);
        irqCore.setExternalPortInputs(1, 2, 8, 1, 2, 8);
        irqCore.stepCycles(80);
        check("INT1, PCINT0 and PCINT1 deliver independent interrupt vectors",
              irqCore.regs[18] == 1 && irqCore.regs[19] == 1 && irqCore.regs[20] == 1 &&
              irqCore.extIntTriggerCount() == 1 && irqCore.pcintTriggerCount() == 2);

        // D. Hardware Watchdog Timer (WDT): WDR prevents reset, Interrupt+Reset mode fires VEC_WDT then resets PC=0 & sets WDRF
        {
            auto wdtPtr = std::make_unique<AvrCore>();
            AvrCore& wdtCore = *wdtPtr;
            wdtCore.flash[0x0000] = 0xC01Fu; // RJMP 0x0020
            wdtCore.flash[0x000C] = 0xC023u; // VEC_WDT (0x000C) -> RJMP 0x0030
            wdtCore.flash[0x0020] = 0x9478u; // SEI
            wdtCore.flash[0x0021] = 0x9503u; // INC R16 (boot marker)
            wdtCore.flash[0x0022] = 0x95A8u; // WDR
            wdtCore.flash[0x0023] = 0xCFFEu; // RJMP 0x0022 (keeps kicking WDT)
            wdtCore.flash[0x0030] = 0x9513u; // INC R17 (WDT ISR counter)
            wdtCore.flash[0x0031] = 0x9518u; // RETI
            // Timed WDCE sequence: enable WDIE | WDE, WDP=0 (16 ms = 256,000 cycles)
            wdtCore.writeData(AvrCore::REG_WDTCSR, 0x18u); // WDCE | WDE
            wdtCore.writeData(AvrCore::REG_WDTCSR, 0x48u); // WDIE | WDE, WDP=0
            wdtCore.stepCycles(300000); // WDR loop prevents timeout
            check("WDR instruction keeps Watchdog from firing or resetting",
                  wdtCore.wdtInterruptCount() == 0 && wdtCore.wdtResetCount() == 0 && wdtCore.regs[16] == 1);

            // Now remove WDR (replace with NOP) so WDT times out: 1st timeout -> VEC_WDT ISR, 2nd timeout -> system reset
            wdtCore.flash[0x0022] = 0x0000u; // NOP
            wdtCore.stepCycles(260000);
            check("WDT Interrupt+Reset mode: 1st timeout dispatches VEC_WDT and auto-clears WDIE",
                  wdtCore.wdtInterruptCount() == 1 && wdtCore.regs[17] == 1 && wdtCore.wdtResetCount() == 0);
            wdtCore.stepCycles(260000);
            check("WDT Interrupt+Reset mode: 2nd timeout resets PC=0 and sets MCUSR.WDRF",
                  wdtCore.wdtResetCount() == 1 && (wdtCore.readData(AvrCore::REG_MCUSR) & 0x08u) != 0 &&
                  wdtCore.regs[16] >= 2);

            // Real AVR opcode 4-cycle WDCE timing verification via 2-cycle STS 0x0060, Rr:
            //   LDI R16, 0x18 (0xE108); LDI R17, 0x0B (WDE|WDP=3 -> 0xE01B);
            //   STS 0x0060, R16 (0x9300, 0x0060); NOP (0x0000); NOP (0x0000); STS 0x0060, R17 (0x9310, 0x0060)
            //   Elapsed cycles after opening STS: 1 + 1 + 2 = 4 cycles -> MUST succeed and program WDP=3!
            auto wdceOkPtr = std::make_unique<AvrCore>();
            AvrCore& wdceOk = *wdceOkPtr;
            wdceOk.flash[0] = 0xE108u; // LDI R16, 0x18 (WDCE|WDE)
            wdceOk.flash[1] = 0xE01Bu; // LDI R17, 0x0B (WDE|WDP1|WDP0)
            wdceOk.flash[2] = 0x9300u; // STS 0x0060, R16 (word 1)
            wdceOk.flash[3] = 0x0060u; // address 0x0060 (WDTCSR)
            wdceOk.flash[4] = 0x0000u; // NOP (cycle 1)
            wdceOk.flash[5] = 0x0000u; // NOP (cycle 2)
            wdceOk.flash[6] = 0x9310u; // STS 0x0060, R17 (cycles 3..4 -> write strobe at cycle 4)
            wdceOk.flash[7] = 0x0060u;
            wdceOk.flash[8] = 0xCFFFu; // RJMP self
            wdceOk.stepCycles(12);
            check("Real AVR STS opcode WDCE 4-cycle window allows 2xNOP + STS prescaler write (WDP=3)",
                  (wdceOk.readData(AvrCore::REG_WDTCSR) & 0x2Fu) == 0x0Bu);

            // Negative timing: 3xNOP + STS completes at cycle 5 (>4) -> prescaler write MUST be rejected
            auto wdceLatePtr = std::make_unique<AvrCore>();
            AvrCore& wdceLate = *wdceLatePtr;
            wdceLate.flash[0] = 0xE108u; // LDI R16, 0x18
            wdceLate.flash[1] = 0xE01Bu; // LDI R17, 0x0B
            wdceLate.flash[2] = 0x9300u; // STS 0x0060, R16
            wdceLate.flash[3] = 0x0060u;
            wdceLate.flash[4] = 0x0000u; // NOP (cycle 1)
            wdceLate.flash[5] = 0x0000u; // NOP (cycle 2)
            wdceLate.flash[6] = 0x0000u; // NOP (cycle 3)
            wdceLate.flash[7] = 0x9310u; // STS 0x0060, R17 (cycles 4..5 -> expired!)
            wdceLate.flash[8] = 0x0060u;
            wdceLate.flash[9] = 0xCFFFu; // RJMP self
            wdceLate.stepCycles(14);
            check("Real AVR STS opcode WDCE window rejects late prescaler write after 3xNOP (cycle 5)",
                  (wdceLate.readData(AvrCore::REG_WDTCSR) & 0x07u) == 0x00u &&
                  (wdceLate.readData(AvrCore::REG_WDTCSR) & 0x08u) != 0);
        }

        // E. Hardware SLEEP (Power-Down halts Timer0, INT0 wakes CPU & executes next instruction)
        {
            auto slpPtr = std::make_unique<AvrCore>();
            AvrCore& slpCore = *slpPtr;
            slpCore.flash[0x0000] = 0xC01Fu; // RJMP 0x0020
            slpCore.flash[0x0002] = 0xC02Du; // INT0 -> 0x0030
            slpCore.flash[0x0020] = 0x9478u; // SEI
            slpCore.flash[0x0021] = 0x9588u; // SLEEP
            slpCore.flash[0x0022] = 0x9523u; // INC R18 (executed only AFTER wake!)
            slpCore.flash[0x0023] = 0xCFFFu; // RJMP self
            slpCore.flash[0x0030] = 0x9533u; // INC R19 (INT0 ISR)
            slpCore.flash[0x0031] = 0x9518u; // RETI
            slpCore.writeData(AvrCore::REG_TCCR0B, 0x01u); // Timer0 clk/1
            slpCore.writeData(AvrCore::REG_SMCR, 0x05u);   // SM=0b010 (Power-Down) | SE=1
            slpCore.writeData(AvrCore::REG_EICRA, 0x03u);  // INT0 rising
            slpCore.writeData(AvrCore::REG_EIMSK, 0x01u);
            slpCore.setExternalPortInputs(0, 0, 0x00u, 0, 0, 0xFFu);
            slpCore.stepCycles(10);
            const std::uint8_t t0DuringSleep = slpCore.readData(AvrCore::REG_TCNT0);
            slpCore.stepCycles(50);
            check("SLEEP Power-Down suspends CPU fetch and halts Timer0 clock",
                  slpCore.isSleeping() && slpCore.sleepCycleCount() >= 50 &&
                  slpCore.regs[18] == 0 && slpCore.readData(AvrCore::REG_TCNT0) == t0DuringSleep);
            slpCore.setExternalPortInputs(0, 0, 0x04u, 0, 0, 0xFFu); // INT0 rising edge wakes CPU
            const auto beforeWake = slpCore.totalCycles;
            const auto wakingCycles = slpCore.stepCycles(1);
            check("SLEEP: wake interrupt entry is charged once to the same cycle budget",
                  wakingCycles == 5 && wakingCycles == slpCore.totalCycles - beforeWake &&
                  slpCore.readData(AvrCore::REG_TCNT0) == t0DuringSleep + 4);
            slpCore.stepCycles(30);
            check("INT0 wakes ATmega328P from SLEEP, runs ISR and resumes after SLEEP",
                  !slpCore.isSleeping() && slpCore.regs[19] == 1 && slpCore.regs[18] == 1);
        }

        // F. Analog Comparator (ACSR) + Timer1 Input Capture (ICP1 on PB0/D8)
        {
            auto acPtr = std::make_unique<AvrCore>();
            AvrCore& acCore = *acPtr;
            acCore.flash[0x0000] = 0xC01Fu; // RJMP 0x0020
            acCore.flash[0x0014] = 0xC01Bu; // VEC_TIMER1_CAPT (0x0014) -> 0x0030
            acCore.flash[0x002E] = 0xC009u; // VEC_ANALOG_COMP (0x002E) -> 0x0038
            acCore.flash[0x0020] = 0x9478u; // SEI
            acCore.flash[0x0021] = 0xCFFFu; // RJMP self
            acCore.flash[0x0030] = 0x9543u; // INC R20 (ICP1 ISR)
            acCore.flash[0x0031] = 0x9518u; // RETI
            acCore.flash[0x0038] = 0x9553u; // INC R21 (ACSR ISR)
            acCore.flash[0x0039] = 0x9518u; // RETI
            acCore.writeData(AvrCore::REG_TCCR1B, 0x41u); // ICES1=1 (rising) + clk/1
            acCore.writeData(AvrCore::REG_TIMSK1, 0x20u); // ICIE1=1
            acCore.writeData(AvrCore::REG_ACSR, 0x0Bu);   // ACIE=1, ACIS=11 (rising edge)
            acCore.setComparatorVolts(0.5, 2.0);          // ACO = 0
            acCore.setExternalPortInputs(0x00u, 0, 0, 0x01u, 0, 0);
            acCore.stepCycles(50);
            acCore.setExternalPortInputs(0x01u, 0, 0, 0x01u, 0, 0); // Rising edge on PB0 (ICP1)
            acCore.setComparatorVolts(3.3, 2.0);                    // ACO 0 -> 1 (rising)
            acCore.stepCycles(30);
            const std::uint16_t icr1 = static_cast<std::uint16_t>(
                acCore.readData(AvrCore::REG_ICR1L) | (static_cast<std::uint16_t>(acCore.readData(AvrCore::REG_ICR1H)) << 8));
            check("Timer1 ICP1 latches TCNT1 into ICR1 and dispatches VEC_TIMER1_CAPT",
                  acCore.icp1CaptureCount() == 1 && icr1 >= 40 && acCore.regs[20] == 1);
            check("Analog Comparator ACSR sets ACO and dispatches VEC_ANALOG_COMP",
                  (acCore.readData(AvrCore::REG_ACSR) & 0x20u) != 0 &&
                  acCore.analogCompTriggerCount() == 1 && acCore.regs[21] == 1);
        }

        // G. ArduinoUno high-level UART RX, AREF & LCD I2C address APIs
        {
            auto unoPtr = std::make_unique<ArduinoUno>();
            unoPtr->setArefVolts(3.3);
            unoPtr->setLcdI2cAddress(0x3Fu);
            unoPtr->sendUartRx("AT\n");
            check("ArduinoUno sendUartRx, setArefVolts(3.3) & setLcdI2cAddress(0x3F)",
                  std::fabs(unoPtr->avr().arefVolts() - 3.3) < 1e-6 &&
                  unoPtr->avr().lcdI2cAddress() == 0x3Fu &&
                  unoPtr->avr().readData(AvrCore::REG_UDR0) == 'A');
        }

        // H. Oleada 5: AVR debugger PC breakpoints, single-step instruction & debugSnapshotJson()
        {
            auto unoDbg = std::make_unique<ArduinoUno>();
            std::string hexText, err;
            ArduinoUno::assembleBlinkLed13Hex(hexText, 2);
            check("Debugger loads blink Intel HEX", unoDbg->loadIntelHex(hexText, err), err);
            unoDbg->addBreakpoint(0x0002u);
            unoDbg->avr().stepCycles(100);
            check("AVR breakpoint halts stepCycles at exact PC=0x0002",
                  unoDbg->avr().hitBreakpoint() && unoDbg->avr().pc == 0x0002u &&
                  unoDbg->avr().lastBreakpointPc() == 0x0002u);
            const int cyc = unoDbg->stepSingleInstruction();
            check("ArduinoUno stepSingleInstruction advances PC past breakpoint",
                  cyc > 0 && unoDbg->avr().pc > 0x0002u && !unoDbg->avr().hitBreakpoint());
            const std::string dbgJs = unoDbg->debugSnapshotJson();
            check("debugSnapshotJson exposes pc, sp, sreg, regs, sramPreview, breakpoints",
                  dbgJs.find("\"pc\":") != std::string::npos &&
                  dbgJs.find("\"regs\":[") != std::string::npos &&
                  dbgJs.find("\"sramPreview\":[") != std::string::npos &&
                  dbgJs.find("\"breakpoints\":[2]") != std::string::npos);
            unoDbg->clearBreakpoints();
            check("clearBreakpoints empties breakpoint list", unoDbg->breakpoints().empty());
        }
    }

    std::printf("\n=== SUMMARY: %d passed, %d failed ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
