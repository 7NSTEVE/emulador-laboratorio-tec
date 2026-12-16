#pragma once
// Virtual Arduino Uno (ATmega328P AVR) + Electrical Pin Model + Virtual Sensors/Actuators
// TEC EL-2110 Electronics Lab Emulator — Pure C++23 STL (zero Qt or external dependencies)

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace lab::mcu {

enum class PinMode {
    Input,
    InputPullup,
    Output,
    PwmOutput,
    AnalogInput
};

std::string pinModeToString(PinMode mode);

struct PinElectricalSpec {
    int pinIndex = 0;               // 0..13 = D0..D13, 14..19 = A0..A5
    std::string name;               // "D0".."D13", "A0".."A5"
    PinMode mode = PinMode::Input;
    bool digitalHigh = false;
    double pwmDuty = 0.0;           // 0.0..1.0
    double theveninV = 0.0;         // 5.0V HIGH/pullup, 0.0V LOW, 5.0*pwmDuty effective PWM
    double theveninR = 1e7;         // 25.0 Ohm OUTPUT/PWM, 35000.0 Ohm INPUT_PULLUP, 1e7 Ohm INPUT
    double measuredVoltage = 0.0;   // Fed back from MNA circuit solver
    double measuredCurrentA = 0.0;  // Fed back from MNA circuit solver
    bool overcurrentFault = false;  // |I| > 0.040 A (ATmega328P absolute max rating)
};

struct SensorEnvironment {
    double distanceCm = 35.0;       // HC-SR04 target distance (cm)
    double ambientTempC = 25.0;     // NTC 10k thermistor ambient temperature (°C)
    double lightLux = 500.0;        // LDR illuminance (lux)
    double potA0Volts = -1.0;       // Optional A0 override (< 0.0 = breadboard/sensor driven)
};

struct ActuatorState {
    double servoAngleDeg = 90.0;    // 0..180 deg (primary / last updated servo)
    std::map<int, double> servoAnglesByPin; // Multi-servo map: Arduino pin -> angle (0..180 deg)
    bool buzzerOn = false;
    double buzzerFreqHz = 0.0;
    std::string lcdLine0;           // 16-char LCD row 0
    std::string lcdLine1;           // 16-char LCD row 1
    bool i2cActive = false;         // Bus I2C activo (Wire.h / LiquidCrystal_I2C)
    std::uint8_t lcdI2cAddr = 0x27; // Dirección I2C LCD 16x2 por defecto (0x27)
    bool lcdBacklight = true;       // Retroiluminación LCD I2C
    std::map<std::uint8_t, std::vector<std::uint8_t>> i2cBusLog; // Transacciones Wire por dirección
    bool l298nIn1 = false;          // Puente H L298N IN1
    bool l298nIn2 = false;          // Puente H L298N IN2
    double l298nPwm = 0.0;          // Ciclo de trabajo ENA (0..1)
    std::string l298nDirection = "STOP"; // "STOP" | "CW" | "CCW" | "BRAKE"
    std::string serialLog;          // Capped cleanly at 8192 bytes
};

// Authentic ATmega328P AVR CPU core, memory map, timers/PWM, 10-bit ADC, UART0 & Intel HEX loader.
class AvrCore {
public:
    static constexpr std::size_t kFlashWords = 16384; // 32 KB Flash (16-bit words)
    static constexpr std::size_t kFlashBytes = 32768;
    static constexpr std::size_t kSramBytes = 2048;   // 2 KB SRAM (0x0100..0x08FF)
    static constexpr std::size_t kEepromBytes = 1024; // 1 KB internal persistent EEPROM (ATmega328P)
    static constexpr std::size_t kIoSize = 224;       // 0x0020..0x00FF
    static constexpr std::uint16_t kRamStart = 0x0100;
    static constexpr std::uint16_t kRamEnd = 0x08FF;
    static constexpr std::uint64_t kClockHz = 16000000ULL;

    // SREG bit masks
    static constexpr std::uint8_t SREG_C = 0x01;
    static constexpr std::uint8_t SREG_Z = 0x02;
    static constexpr std::uint8_t SREG_N = 0x04;
    static constexpr std::uint8_t SREG_V = 0x08;
    static constexpr std::uint8_t SREG_S = 0x10;
    static constexpr std::uint8_t SREG_H = 0x20;
    static constexpr std::uint8_t SREG_T = 0x40;
    static constexpr std::uint8_t SREG_I = 0x80;

    // ATmega328P Data-space I/O register addresses (0x20..0xFF)
    static constexpr std::uint16_t REG_PINB   = 0x23;
    static constexpr std::uint16_t REG_DDRB   = 0x24;
    static constexpr std::uint16_t REG_PORTB  = 0x25;
    static constexpr std::uint16_t REG_PINC   = 0x26;
    static constexpr std::uint16_t REG_DDRC   = 0x27;
    static constexpr std::uint16_t REG_PORTC  = 0x28;
    static constexpr std::uint16_t REG_PIND   = 0x29;
    static constexpr std::uint16_t REG_DDRD   = 0x2A;
    static constexpr std::uint16_t REG_PORTD  = 0x2B;

    static constexpr std::uint16_t REG_TIFR0  = 0x35;
    static constexpr std::uint16_t REG_TIFR1  = 0x36;
    static constexpr std::uint16_t REG_TIFR2  = 0x37;

    // Pin-change & External Interrupt registers (ATmega328P)
    static constexpr std::uint16_t REG_PCIFR  = 0x3B;
    static constexpr std::uint16_t REG_EIFR   = 0x3C;
    static constexpr std::uint16_t REG_EIMSK  = 0x3D;

    // Internal EEPROM registers (ATmega328P)
    static constexpr std::uint16_t REG_EECR   = 0x3F;
    static constexpr std::uint16_t REG_EEDR   = 0x40;
    static constexpr std::uint16_t REG_EEARL  = 0x41;
    static constexpr std::uint16_t REG_EEARH  = 0x42;

    static constexpr std::uint16_t REG_TCCR0A = 0x44;
    static constexpr std::uint16_t REG_TCCR0B = 0x45;
    static constexpr std::uint16_t REG_TCNT0  = 0x46;
    static constexpr std::uint16_t REG_OCR0A  = 0x47;
    static constexpr std::uint16_t REG_OCR0B  = 0x48;

    // Hardware SPI registers (ATmega328P)
    static constexpr std::uint16_t REG_SPCR   = 0x4C;
    static constexpr std::uint16_t REG_SPSR   = 0x4D;
    static constexpr std::uint16_t REG_SPDR   = 0x4E;

    // Analog Comparator, Sleep Mode Control, MCU Status & Watchdog Timer (ATmega328P)
    static constexpr std::uint16_t REG_ACSR   = 0x50;
    static constexpr std::uint16_t REG_SMCR   = 0x53;
    static constexpr std::uint16_t REG_MCUSR  = 0x54;
    static constexpr std::uint16_t REG_SPL    = 0x5D;
    static constexpr std::uint16_t REG_SPH    = 0x5E;
    static constexpr std::uint16_t REG_SREG   = 0x5F;
    static constexpr std::uint16_t REG_WDTCSR = 0x60;

    static constexpr std::uint16_t REG_PCICR  = 0x68;
    static constexpr std::uint16_t REG_EICRA  = 0x69;
    static constexpr std::uint16_t REG_PCMSK0 = 0x6B;
    static constexpr std::uint16_t REG_PCMSK1 = 0x6C;
    static constexpr std::uint16_t REG_PCMSK2 = 0x6D;

    static constexpr std::uint16_t REG_TIMSK0 = 0x6E;
    static constexpr std::uint16_t REG_TIMSK1 = 0x6F;
    static constexpr std::uint16_t REG_TIMSK2 = 0x70;

    static constexpr std::uint16_t REG_ADCL   = 0x78;
    static constexpr std::uint16_t REG_ADCH   = 0x79;
    static constexpr std::uint16_t REG_ADCSRA = 0x7A;
    static constexpr std::uint16_t REG_ADCSRB = 0x7B;
    static constexpr std::uint16_t REG_ADMUX  = 0x7C;

    static constexpr std::uint16_t REG_TCCR1A = 0x80;
    static constexpr std::uint16_t REG_TCCR1B = 0x81;
    static constexpr std::uint16_t REG_TCCR1C = 0x82;
    static constexpr std::uint16_t REG_TCNT1L = 0x84;
    static constexpr std::uint16_t REG_TCNT1H = 0x85;
    static constexpr std::uint16_t REG_ICR1L  = 0x86;
    static constexpr std::uint16_t REG_ICR1H  = 0x87;
    static constexpr std::uint16_t REG_OCR1AL = 0x88;
    static constexpr std::uint16_t REG_OCR1AH = 0x89;
    static constexpr std::uint16_t REG_OCR1BL = 0x8A;
    static constexpr std::uint16_t REG_OCR1BH = 0x8B;

    static constexpr std::uint16_t REG_TCCR2A = 0xB0;
    static constexpr std::uint16_t REG_TCCR2B = 0xB1;
    static constexpr std::uint16_t REG_TCNT2  = 0xB2;
    static constexpr std::uint16_t REG_OCR2A  = 0xB3;
    static constexpr std::uint16_t REG_OCR2B  = 0xB4;

    // Hardware TWI (I2C) registers (ATmega328P)
    static constexpr std::uint16_t REG_TWBR   = 0xB8;
    static constexpr std::uint16_t REG_TWSR   = 0xB9;
    static constexpr std::uint16_t REG_TWAR   = 0xBA;
    static constexpr std::uint16_t REG_TWDR   = 0xBB;
    static constexpr std::uint16_t REG_TWCR   = 0xBC;
    static constexpr std::uint16_t REG_TWAMR  = 0xBD;

    static constexpr std::uint16_t REG_UCSR0A = 0xC0;
    static constexpr std::uint16_t REG_UCSR0B = 0xC1;
    static constexpr std::uint16_t REG_UCSR0C = 0xC2;
    static constexpr std::uint16_t REG_UBRR0L = 0xC4;
    static constexpr std::uint16_t REG_UBRR0H = 0xC5;
    static constexpr std::uint16_t REG_UDR0   = 0xC6;

    // ATmega328P interrupt vector word addresses (datasheet Table 12-6)
    static constexpr std::uint16_t VEC_INT0         = 0x0002;
    static constexpr std::uint16_t VEC_INT1         = 0x0004;
    static constexpr std::uint16_t VEC_PCINT0       = 0x0006;
    static constexpr std::uint16_t VEC_PCINT1       = 0x0008;
    static constexpr std::uint16_t VEC_PCINT2       = 0x000A;
    static constexpr std::uint16_t VEC_WDT          = 0x000C;
    static constexpr std::uint16_t VEC_TIMER1_CAPT  = 0x0014;
    static constexpr std::uint16_t VEC_TIMER1_COMPA = 0x0016;
    static constexpr std::uint16_t VEC_TIMER1_COMPB = 0x0018;
    static constexpr std::uint16_t VEC_TIMER1_OVF   = 0x001A;
    static constexpr std::uint16_t VEC_TIMER0_OVF   = 0x0020;
    static constexpr std::uint16_t VEC_SPI_STC      = 0x0022;
    static constexpr std::uint16_t VEC_USART_UDRE   = 0x0026;
    static constexpr std::uint16_t VEC_EE_READY     = 0x002C;
    static constexpr std::uint16_t VEC_ANALOG_COMP  = 0x002E;
    static constexpr std::uint16_t VEC_TWI          = 0x0030;

    // Architectural state
    std::array<std::uint8_t, 32> regs{};
    std::uint8_t sreg = 0;
    std::uint16_t sp = kRamEnd;
    std::uint16_t pc = 0;
    std::array<std::uint16_t, kFlashWords> flash{};
    std::array<std::uint8_t, kSramBytes> sram{};
    std::array<std::uint8_t, kIoSize> io{};
    std::uint64_t totalCycles = 0;
    std::size_t programBytes = 0;
    bool halted = false;

    AvrCore();

    void reset(bool clearFlash = false);

    // Intel HEX parser (:LLAAAATTDD...CC with checksum validation, types 00/01/02/04)
    bool loadIntelHex(const std::string& hexText, std::string& errOut);

    // Encode little-endian AVR 16-bit opcodes to valid Intel HEX
    static std::string encodeIntelHex(const std::vector<std::uint16_t>& words,
                                      std::uint32_t baseByteAddr = 0);

    // Data address space (0x0000..0x08FF) & I/O address space (0x00..0x3F -> 0x20..0x5F)
    std::uint8_t readData(std::uint16_t addr) const;
    void writeData(std::uint16_t addr, std::uint8_t value);
    std::uint8_t readIo(std::uint8_t ioAddr) const;
    void writeIo(std::uint8_t ioAddr, std::uint8_t value);

    // Execute one AVR instruction (returns clock cycles consumed) or up to targetCycles
    int stepInstruction();
    std::uint64_t stepCycles(std::uint64_t targetCycles);

    // Debugger breakpoints (PC word addresses)
    void addBreakpoint(std::uint16_t pcWord) { breakpoints_.insert(pcWord); }
    void removeBreakpoint(std::uint16_t pcWord) { breakpoints_.erase(pcWord); }
    void clearBreakpoints() { breakpoints_.clear(); hitBreakpoint_ = false; }
    const std::set<std::uint16_t>& breakpoints() const { return breakpoints_; }
    bool hitBreakpoint() const { return hitBreakpoint_; }
    std::uint16_t lastBreakpointPc() const { return lastBreakpointPc_; }
    void clearBreakpointHit() { hitBreakpoint_ = false; }

    // External pin/ADC/UART coupling
    void setExternalPortInputs(std::uint8_t extPinB, std::uint8_t extPinC, std::uint8_t extPinD,
                               std::uint8_t drivenMaskB = 0, std::uint8_t drivenMaskC = 0,
                               std::uint8_t drivenMaskD = 0);
    void setAnalogInputVolts(int channel, double volts);
    double analogInputVolts(int channel) const;
    void setArefVolts(double volts);
    double arefVolts() const;

    // Query hardware timer PWM state for Arduino pin index (0..19)
    double pwmDutyForPin(int pinIndex, bool& enabledOut) const;

    // UART0 TX/RX buffers
    std::string takeUartTx();
    const std::string& uartTxBuffer() const;
    void clearUartTx();
    void pushUartRx(std::uint8_t byte);

    // Hardware TWI (I2C) + PCF8574/HD44780 16x2 LCD slave + Servo pulse tracker + ISR telemetry
    void setLcdI2cAddress(std::uint8_t addr7bit) { lcdI2cAddr_ = static_cast<std::uint8_t>(addr7bit & 0x7Fu); }
    std::uint8_t lcdI2cAddress() const { return lcdI2cAddr_; }
    bool twiActive() const { return twiActive_; }
    std::uint64_t twiNackCount() const { return twiNackCount_; }
    const std::map<std::uint8_t, std::vector<std::uint8_t>>& twiBusLog() const { return twiBusLog_; }
    const std::string& lcdLine0() const { return lcdLine0_; }
    const std::string& lcdLine1() const { return lcdLine1_; }
    bool lcdBacklight() const { return lcdBacklight_; }
    // Width telemetry for completed GPIO pulses in the servo-width envelope,
    // irrespective of cadence or connected load. A DDR release clears the pin.
    const std::map<int, double>& servoPulseUsByPin() const { return servoPulseUsByPin_; }
    struct GpioPulseTiming {
        std::uint64_t riseCycle = 0;
        std::uint64_t periodCycles = 0; // Zero until a second complete pulse.
        bool valid = false;
    };
    GpioPulseTiming gpioPulseTiming(int pin) const;
    std::uint64_t interruptCount() const { return interruptCount_; }
    std::uint64_t unknownOpcodeCount() const { return unknownOpcodeCount_; }
    std::uint16_t lastUnknownOpcode() const { return lastUnknownOpcode_; }

    // Hardware SPI (SPCR/SPSR/SPDR) + W25Q128 NOR Flash / Loopback slave API
    void setSpiLoopback(bool enable) { spiLoopback_ = enable; }
    bool spiLoopback() const { return spiLoopback_; }
    std::uint64_t spiTransferCount() const { return spiTransferCount_; }
    const std::vector<std::uint8_t>& spiTxLog() const { return spiTxLog_; }
    std::uint8_t readW25qByte(std::uint32_t addr24) const;

    // Hardware persistent internal EEPROM (1024 B) + file persistence
    const std::array<std::uint8_t, kEepromBytes>& eepromBytes() const { return eeprom_; }
    std::uint8_t readEepromByte(std::uint16_t addr) const { return eeprom_[addr & 0x03FFu]; }
    void writeEepromByte(std::uint16_t addr, std::uint8_t val) { eeprom_[addr & 0x03FFu] = val; }
    void clearEeprom() { eeprom_.fill(0xFFu); }
    bool saveEepromToFile(const std::filesystem::path& path) const;
    bool loadEepromFromFile(const std::filesystem::path& path);
    std::uint64_t eepromWriteCount() const { return eepromWriteCount_; }

    // Hardware PCINT / INT0 / INT1 telemetry
    std::uint64_t pcintTriggerCount() const { return pcintTriggerCount_; }
    std::uint64_t extIntTriggerCount() const { return extIntTriggerCount_; }

    // Hardware Watchdog Timer (WDT), SLEEP modes, Analog Comparator (ACSR) & Input Capture (ICP1)
    std::uint64_t wdtResetCount() const { return wdtResetCount_; }
    std::uint64_t wdtInterruptCount() const { return wdtInterruptCount_; }
    std::uint64_t sleepCycleCount() const { return sleepCycleCount_; }
    bool isSleeping() const { return sleeping_; }
    std::uint8_t sleepMode() const { return static_cast<std::uint8_t>((io[REG_SMCR - 0x20] >> 1) & 0x07u); }
    std::uint64_t icp1CaptureCount() const { return icp1CaptureCount_; }
    std::uint64_t analogCompTriggerCount() const { return analogCompTriggerCount_; }
    void setComparatorVolts(double ain0Volts, double ain1Volts);

    // Additional I2C bus slaves: 24C256 EEPROM (0x50), MPU6050 IMU (0x68), BME280 (0x76), SSD1306 OLED (0x3C)
    std::uint8_t readI2cEeprom24c256(std::uint16_t addr) const { return i2cEeprom24c256_[addr & 0x7FFFu]; }
    const std::array<std::uint8_t, 1024>& oledFramebuffer() const { return oledFramebuffer_; }
    bool oledDisplayOn() const { return oledDisplayOn_; }
    std::uint64_t oledBytesWritten() const { return oledBytesWritten_; }
    void setSensorImuTempC(double tempC) { imuTempC_ = tempC; }

private:
    enum class TwiState { Idle, Started, MasterTxData, MasterRxData, MasterNack };

    std::array<double, 6> analogInputs_{};
    double arefVolts_ = 5.0;
    std::uint8_t extPinB_ = 0, extPinC_ = 0, extPinD_ = 0;
    std::uint8_t drivenMaskB_ = 0, drivenMaskC_ = 0, drivenMaskD_ = 0;
    std::string uartTx_;
    std::vector<std::uint8_t> uartRx_;
    std::uint32_t timer0PrescaleAcc_ = 0;
    std::uint32_t timer1PrescaleAcc_ = 0;
    std::uint32_t timer2PrescaleAcc_ = 0;

    // Hardware TWI + PCF8574/HD44780 LCD state
    TwiState twiState_ = TwiState::Idle;
    int twiPendingCycles_ = 0;
    std::uint8_t twiNextStatus_ = 0xF8;
    std::uint8_t twiTargetAddr_ = 0;
    std::uint8_t lcdI2cAddr_ = 0x27;
    bool twiActive_ = false;
    std::uint64_t twiNackCount_ = 0;
    std::map<std::uint8_t, std::vector<std::uint8_t>> twiBusLog_;
    std::string lcdLine0_ = std::string(16, ' ');
    std::string lcdLine1_ = std::string(16, ' ');
    bool lcdBacklight_ = true;
    bool lcdPrevEn_ = false;
    bool lcdFourBitMode_ = false;
    bool lcdExpectLowNibble_ = false;
    std::uint8_t lcdHighNibble_ = 0;
    int lcdCursorRow_ = 0;
    int lcdCursorCol_ = 0;

    // GPIO servo pulse-width tracker (D0..D13)
    std::array<bool, 20> prevPinOut_{};
    std::array<std::uint64_t, 20> pinRiseCycle_{};
    std::array<GpioPulseTiming, 14> gpioPulseTimings_{};
    std::map<int, double> servoPulseUsByPin_;

    // Interrupt & diagnostics state
    bool seiDelay_ = false;
    std::uint64_t interruptCount_ = 0;
    std::uint64_t unknownOpcodeCount_ = 0;
    std::uint16_t lastUnknownOpcode_ = 0;

    // Hardware SPI + W25Q128 16MB NOR Flash (sparse) slave state
    bool spiLoopback_ = false;
    std::uint8_t spsrClearOnData_ = 0; // SPIF/WCOL actually sampled before SPDR
    int spiPendingCycles_ = 0;
    std::uint8_t spiShiftRx_ = 0xFFu;
    std::uint64_t spiTransferCount_ = 0;
    std::vector<std::uint8_t> spiTxLog_;
    bool w25qCsLow_ = false;
    bool w25qWel_ = false;
    std::uint8_t w25qCmd_ = 0;
    std::uint32_t w25qByteIdx_ = 0;
    std::uint32_t w25qAddr_ = 0;
    std::map<std::uint32_t, std::uint8_t> w25qFlash_;

    // Hardware persistent internal EEPROM (1024 bytes)
    std::array<std::uint8_t, kEepromBytes> eeprom_{};
    int eempeWindowCycles_ = 0;
    int eepeBusyCycles_ = 0;
    std::uint64_t eepromWriteCount_ = 0;

    // Hardware PCINT0..2 & INT0/INT1 edge trackers
    std::uint8_t prevSamplePinB_ = 0;
    std::uint8_t prevSamplePinC_ = 0;
    std::uint8_t prevSamplePinD_ = 0;
    std::uint64_t pcintTriggerCount_ = 0;
    std::uint64_t extIntTriggerCount_ = 0;

    // Hardware Watchdog Timer (WDT), SLEEP, Analog Comparator (ACSR) & Input Capture (ICP1)
    int wdceWindowCycles_ = 0;
    bool wdceJustOpened_ = false;
    std::uint64_t wdtCycleCounter_ = 0;
    std::uint64_t wdtResetCount_ = 0;
    std::uint64_t wdtInterruptCount_ = 0;
    bool sleeping_ = false;
    std::uint64_t sleepCycleCount_ = 0;
    double ain0Volts_ = 0.0;
    double ain1Volts_ = 0.0;
    bool hasExplicitAin_ = false;
    bool prevAco_ = false;
    std::uint64_t analogCompTriggerCount_ = 0;
    bool prevIcp1High_ = false;
    std::uint64_t icp1CaptureCount_ = 0;

    // Additional I2C slaves: 24C256 (0x50), MPU6050 (0x68), BME280 (0x76), SSD1306 (0x3C)
    std::array<std::uint8_t, 32768> i2cEeprom24c256_{};
    std::uint16_t i2cEepromPtr_ = 0;
    int i2cEepromTxPhase_ = 0;
    std::uint8_t mpuRegPtr_ = 0;
    int mpuTxPhase_ = 0;
    std::array<std::uint8_t, 128> mpuRegs_{};
    double imuTempC_ = 25.0;
    std::uint8_t bmeRegPtr_ = 0;
    int bmeTxPhase_ = 0;
    std::array<std::uint8_t, 1024> oledFramebuffer_{};
    bool oledDisplayOn_ = false;
    bool oledInDataStream_ = false;
    bool oledExpectControl_ = true;
    std::uint16_t oledCursor_ = 0;
    std::uint64_t oledBytesWritten_ = 0;
    std::set<std::uint16_t> breakpoints_;
    bool hitBreakpoint_ = false;
    std::uint16_t lastBreakpointPc_ = 0;

    static bool isTwoWordInstruction(std::uint16_t opcode);
    void pushByte(std::uint8_t v);
    std::uint8_t popByte();
    std::uint16_t getRegPair(int lowReg) const;
    void setRegPair(int lowReg, std::uint16_t value);
    void setFlag(std::uint8_t mask, bool cond);
    bool getFlag(std::uint8_t mask) const;
    void performAdcConversion();
    void advanceTimers(int cycles);
    void serviceInterrupts();
    void handleTwcrWrite(std::uint8_t value);
    void handleSpdrWrite(std::uint8_t value);
    void handleEecrWrite(std::uint8_t value);
    void handleWdtcsrWrite(std::uint8_t value);
    void handleAcsrWrite(std::uint8_t value);
    void updateAnalogComparator();
    void latchTimer1InputCapture();
    void advanceWatchdog(int cycles);
    void updatePinInterruptFlags();
    std::uint8_t transferSpiSlave(std::uint8_t txByte);
    void updateW25qCsState();
    bool isKnownI2cSlave(std::uint8_t addr) const;
    void handleI2cSlaveStart(std::uint8_t addr, bool isRead);
    void handleI2cSlaveWrite(std::uint8_t addr, std::uint8_t byte);
    std::uint8_t handleI2cSlaveRead(std::uint8_t addr);
    void feedPcf8574LcdByte(std::uint8_t b);
    void executeHd44780Byte(bool isData, std::uint8_t byte);
    void trackPortOutputPulses(int portIndex);
    std::uint8_t computePinRegister(std::uint16_t ddrAddr, std::uint16_t portAddr,
                                    std::uint8_t extVal, std::uint8_t drivenMask) const;
};

// Virtual Arduino Uno board integrating ATmega328P AvrCore, MNA electrical pin model,
// built-in TEC EL-2110 sketches, Arduino C-like sketch interpreter, and virtual sensors/actuators.
class ArduinoUno {
public:
    static constexpr int kNumPins = 20;                    // D0..D13 (0..13), A0..A5 (14..19)
    static constexpr std::uint64_t kClockHz = 16000000ULL;
    static constexpr double kRail5V = 5.0;
    static constexpr double kRail3V3 = 3.3;
    static constexpr double kRailGnd = 0.0;
    static constexpr double kOutputImpedanceOhm = 25.0;
    static constexpr double kPullupImpedanceOhm = 35000.0;
    static constexpr double kInputImpedanceOhm = 1e7;
    static constexpr double kMaxPinCurrentA = 0.040;
    static constexpr std::size_t kMaxSerialLogBytes = 8192;

    ArduinoUno();
    ~ArduinoUno();
    ArduinoUno(const ArduinoUno& other);
    ArduinoUno& operator=(const ArduinoUno& other);
    ArduinoUno(ArduinoUno&& other) noexcept;
    ArduinoUno& operator=(ArduinoUno&& other) noexcept;

    void reset();
    void step(double dtSec);

    // Built-in TEC sketches & firmware loading
    static std::vector<std::string> builtinSketchIds();
    bool selectSketch(const std::string& sketchId);
    const std::string& activeSketchId() const;

    bool loadIntelHex(const std::string& hexText, std::string& errOut);
    bool loadSketchSource(const std::string& code, std::string& errOut);
    const std::string& sketchSource() const;

    // Generates valid raw AVR machine-code Intel HEX for Blink D13 + UART TX ("OK\n")
    static std::vector<std::uint16_t> assembleBlinkLed13Hex(std::string& outIntelHex);
    static std::vector<std::uint16_t> assembleBlinkLed13Hex(std::string& outIntelHex,
                                                            std::uint16_t delayLoops);

    // Electrical pin interface for MNA / Breadboard coupling
    std::vector<PinElectricalSpec> electricalPins() const;
    PinElectricalSpec pinSpec(int pinIndex) const;
    PinElectricalSpec pinSpec(const std::string& pinName) const;
    static int pinIndexFromName(const std::string& pinName);
    static std::string pinNameFromIndex(int pinIndex);
    double instantaneousPinVoltage(int pinIndex, double tSec) const;

    void applyExternalPinVoltages(const std::map<std::string, double>& pinVoltages,
                                  const std::map<std::string, double>& pinCurrents = {});
    void clearExternalPinDrives();

    // Arduino-style GPIO / ADC / PWM helpers
    void pinMode(int pin, PinMode mode);
    void digitalWrite(int pin, bool high);
    bool digitalRead(int pin) const;
    void analogWrite(int pin, int value0to255);
    int analogRead(int analogPinOrChannel) const;

    // Virtual sensors & actuators
    SensorEnvironment& sensors();
    const SensorEnvironment& sensors() const;
    void setSensors(const SensorEnvironment& env);
    const ActuatorState& actuators() const;
    void clearSerialLog();
    void appendSerial(const std::string& text);
    void sendUartRx(const std::string& data);
    void setArefVolts(double volts);
    void setLcdI2cAddress(std::uint8_t addr7bit);
    void setLcdLines(const std::string& line0, const std::string& line1);
    void setServoAngle(int pin, double angleDeg);
    void setL298nState(bool in1, bool in2, double pwmDuty);
    void bindL298nPins(int in1Pin, int in2Pin, int enaPin);
    double hcsr04EchoPulseUs() const;

    // Sensor physics helpers
    static double ntcResistanceOhms(double tempC, double r25 = 10000.0, double beta = 3950.0);
    static double ntcDividerVoltage(double tempC, double vcc = 5.0, double rFixed = 10000.0,
                                    double r25 = 10000.0, double beta = 3950.0);
    static double ldrResistanceOhms(double lux);

    // AVR Core & simulation control
    AvrCore& avr();
    const AvrCore& avr() const;
    int stepSingleInstruction();
    void addBreakpoint(std::uint16_t pcWord) { avr_.addBreakpoint(pcWord); }
    void removeBreakpoint(std::uint16_t pcWord) { avr_.removeBreakpoint(pcWord); }
    void clearBreakpoints() { avr_.clearBreakpoints(); }
    const std::set<std::uint16_t>& breakpoints() const { return avr_.breakpoints(); }
    std::string debugSnapshotJson() const;
    double simTimeSec() const;
    void setMaxCyclesPerStep(std::uint64_t maxCycles);
    void setBlinkPeriodSec(double periodSec);

    // MCP / QML JSON serialization
    std::string toJson() const;

private:
    struct SketchRuntime;
    std::unique_ptr<SketchRuntime> sketchRt_;

    AvrCore avr_;
    std::array<PinElectricalSpec, kNumPins> pins_{};
    std::array<bool, kNumPins> externalDriven_{};
    SensorEnvironment sensors_{};
    ActuatorState actuators_{};

    std::string activeSketchId_ = "blink_d13";
    std::string customSketchSource_;
    double simTimeSec_ = 0.0;
    double blinkPeriodSec_ = 1.0;
    double lastLogTimeSec_ = -1.0;
    bool sketchSetupDone_ = false;
    bool blinkState_ = false;
    double blinkAccumSec_ = 0.0;
    bool lastAlarmActive_ = false;
    std::uint64_t maxCyclesPerStep_ = 250000ULL;
    int l298nIn1Pin_ = -1;
    int l298nIn2Pin_ = -1;
    int l298nEnaPin_ = -1;

    void initDefaultPins();
    void updatePinElectricalFromState(int pinIndex);
    void syncPinsFromAvr();
    void syncAvrExternalInputs();
    void runBuiltinSketch(double dtSec);
    double resolvedAnalogVolts(int channel) const;
    static std::string formatLcdLine(const std::string& text);
};

} // namespace lab::mcu
