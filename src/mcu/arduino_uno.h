#pragma once
// Virtual Arduino Uno (ATmega328P AVR) + Electrical Pin Model + Virtual Sensors/Actuators
// TEC EL-2110 Electronics Lab Emulator — Pure C++23 STL (zero Qt or external dependencies)

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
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
    double servoAngleDeg = 90.0;    // 0..180 deg
    bool buzzerOn = false;
    double buzzerFreqHz = 0.0;
    std::string lcdLine0;           // 16-char LCD row 0
    std::string lcdLine1;           // 16-char LCD row 1
    std::string serialLog;          // Capped cleanly at 8192 bytes
};

// Authentic ATmega328P AVR CPU core, memory map, timers/PWM, 10-bit ADC, UART0 & Intel HEX loader.
class AvrCore {
public:
    static constexpr std::size_t kFlashWords = 16384; // 32 KB Flash (16-bit words)
    static constexpr std::size_t kFlashBytes = 32768;
    static constexpr std::size_t kSramBytes = 2048;   // 2 KB SRAM (0x0100..0x08FF)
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

    static constexpr std::uint16_t REG_TCCR0A = 0x44;
    static constexpr std::uint16_t REG_TCCR0B = 0x45;
    static constexpr std::uint16_t REG_TCNT0  = 0x46;
    static constexpr std::uint16_t REG_OCR0A  = 0x47;
    static constexpr std::uint16_t REG_OCR0B  = 0x48;

    static constexpr std::uint16_t REG_SPL    = 0x5D;
    static constexpr std::uint16_t REG_SPH    = 0x5E;
    static constexpr std::uint16_t REG_SREG   = 0x5F;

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

    static constexpr std::uint16_t REG_UCSR0A = 0xC0;
    static constexpr std::uint16_t REG_UCSR0B = 0xC1;
    static constexpr std::uint16_t REG_UCSR0C = 0xC2;
    static constexpr std::uint16_t REG_UBRR0L = 0xC4;
    static constexpr std::uint16_t REG_UBRR0H = 0xC5;
    static constexpr std::uint16_t REG_UDR0   = 0xC6;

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

private:
    std::array<double, 6> analogInputs_{};
    double arefVolts_ = 5.0;
    std::uint8_t extPinB_ = 0, extPinC_ = 0, extPinD_ = 0;
    std::uint8_t drivenMaskB_ = 0, drivenMaskC_ = 0, drivenMaskD_ = 0;
    std::string uartTx_;
    std::vector<std::uint8_t> uartRx_;
    std::uint32_t timer0PrescaleAcc_ = 0;
    std::uint32_t timer1PrescaleAcc_ = 0;
    std::uint32_t timer2PrescaleAcc_ = 0;

    static bool isTwoWordInstruction(std::uint16_t opcode);
    void pushByte(std::uint8_t v);
    std::uint8_t popByte();
    std::uint16_t getRegPair(int lowReg) const;
    void setRegPair(int lowReg, std::uint16_t value);
    void setFlag(std::uint8_t mask, bool cond);
    bool getFlag(std::uint8_t mask) const;
    void performAdcConversion();
    void advanceTimers(int cycles);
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
    void setLcdLines(const std::string& line0, const std::string& line1);
    double hcsr04EchoPulseUs() const;

    // Sensor physics helpers
    static double ntcResistanceOhms(double tempC, double r25 = 10000.0, double beta = 3950.0);
    static double ntcDividerVoltage(double tempC, double vcc = 5.0, double rFixed = 10000.0,
                                    double r25 = 10000.0, double beta = 3950.0);
    static double ldrResistanceOhms(double lux);

    // AVR Core & simulation control
    AvrCore& avr();
    const AvrCore& avr() const;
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

    void initDefaultPins();
    void updatePinElectricalFromState(int pinIndex);
    void syncPinsFromAvr();
    void syncAvrExternalInputs();
    void runBuiltinSketch(double dtSec);
    double resolvedAnalogVolts(int channel) const;
    static std::string formatLcdLine(const std::string& text);
};

} // namespace lab::mcu
