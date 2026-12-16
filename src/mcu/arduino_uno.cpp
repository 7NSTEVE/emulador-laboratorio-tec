// Virtual Arduino Uno (ATmega328P AVR) + Electrical Pin Model + Virtual Sensors/Actuators
// TEC EL-2110 Electronics Lab Emulator — Pure C++23 STL

#include "mcu/arduino_uno.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace lab::mcu {

namespace {

// Perfil didáctico ya usado por radar y P2: pulsos de 1..2 ms, trama de
// 20 ms. No modifica el temporizador AVR ni pretende reproducir el rango
// predeterminado de Servo.attach() en una placa física.
constexpr double kServoFrameUs = 20000.;
constexpr double kServoMinUs = 1000.;
constexpr double kServoSpanUs = 1000.;
constexpr char kP2Course[] = "dl_p2_codigo_ino";

std::string toUpperAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string trimAscii(std::string s) {
    auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    return s;
}

int hexNibble(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    return -1;
}

bool parseHexByte(const std::string& s, std::size_t pos, std::uint8_t& out) {
    if (pos + 2 > s.size()) return false;
    const int hi = hexNibble(s[pos]);
    const int lo = hexNibble(s[pos + 1]);
    if (hi < 0 || lo < 0) return false;
    out = static_cast<std::uint8_t>((hi << 4) | lo);
    return true;
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string jsonDouble(double v) {
    if (!std::isfinite(v)) return "0.0";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    std::string s(buf);
    if (s == "-0") return "0";
    return s;
}

// Prescaler table for Timer0 / Timer1 (CSx2:0)
std::uint32_t timer01Prescaler(std::uint8_t cs) {
    switch (cs & 0x07) {
        case 1: return 1;
        case 2: return 8;
        case 3: return 64;
        case 4: return 256;
        case 5: return 1024;
        default: return 0;
    }
}

// Prescaler table for Timer2 (CS22:0)
std::uint32_t timer2Prescaler(std::uint8_t cs) {
    switch (cs & 0x07) {
        case 1: return 1;
        case 2: return 8;
        case 3: return 32;
        case 4: return 64;
        case 5: return 128;
        case 6: return 256;
        case 7: return 1024;
        default: return 0;
    }
}

// Map Arduino pin index (0..19) to ATmega328P Port (0=D, 1=B, 2=C) and bit (0..7)
bool pinToAvrPortBit(int pinIndex, int& portOut, int& bitOut) {
    if (pinIndex >= 0 && pinIndex <= 7) {
        portOut = 0; // PORTD (D0..D7)
        bitOut = pinIndex;
        return true;
    }
    if (pinIndex >= 8 && pinIndex <= 13) {
        portOut = 1; // PORTB (D8..D13 -> PB0..PB5)
        bitOut = pinIndex - 8;
        return true;
    }
    if (pinIndex >= 14 && pinIndex <= 19) {
        portOut = 2; // PORTC (A0..A5 -> PC0..PC5)
        bitOut = pinIndex - 14;
        return true;
    }
    return false;
}

std::uint16_t portDdrAddr(int port) {
    if (port == 0) return AvrCore::REG_DDRD;
    if (port == 1) return AvrCore::REG_DDRB;
    return AvrCore::REG_DDRC;
}

std::uint16_t portOutAddr(int port) {
    if (port == 0) return AvrCore::REG_PORTD;
    if (port == 1) return AvrCore::REG_PORTB;
    return AvrCore::REG_PORTC;
}

// AVR Opcode encoders for built-in verified machine-code generators
constexpr std::uint16_t avrLdi(std::uint8_t rd, std::uint8_t k) {
    return static_cast<std::uint16_t>(0xE000u | ((k & 0xF0u) << 4) | ((rd & 0x0Fu) << 4) | (k & 0x0Fu));
}
constexpr std::uint16_t avrOut(std::uint8_t ioA, std::uint8_t rr) {
    return static_cast<std::uint16_t>(0xB800u | ((ioA & 0x30u) << 5) | ((rr & 0x1Fu) << 4) | (ioA & 0x0Fu));
}
constexpr std::uint16_t avrIn(std::uint8_t rd, std::uint8_t ioA) {
    return static_cast<std::uint16_t>(0xB000u | ((ioA & 0x30u) << 5) | ((rd & 0x1Fu) << 4) | (ioA & 0x0Fu));
}
constexpr std::uint16_t avrSbi(std::uint8_t ioA, std::uint8_t bit) {
    return static_cast<std::uint16_t>(0x9A00u | ((ioA & 0x1Fu) << 3) | (bit & 0x07u));
}
constexpr std::uint16_t avrEor(std::uint8_t rd, std::uint8_t rr) {
    return static_cast<std::uint16_t>(0x2400u | ((rr & 0x10u) << 5) | ((rd & 0x1Fu) << 4) | (rr & 0x0Fu));
}
constexpr std::uint16_t avrSbrs(std::uint8_t rr, std::uint8_t bit) {
    return static_cast<std::uint16_t>(0xFE00u | ((rr & 0x1Fu) << 4) | (bit & 0x07u));
}
constexpr std::uint16_t avrRjmp(std::int16_t rel) {
    return static_cast<std::uint16_t>(0xC000u | (static_cast<std::uint16_t>(rel) & 0x0FFFu));
}
constexpr std::uint16_t avrRcall(std::int16_t rel) {
    return static_cast<std::uint16_t>(0xD000u | (static_cast<std::uint16_t>(rel) & 0x0FFFu));
}
constexpr std::uint16_t avrSbiw(std::uint8_t pairIdx, std::uint8_t k) {
    return static_cast<std::uint16_t>(0x9700u | ((k & 0x30u) << 2) | ((pairIdx & 0x03u) << 4) | (k & 0x0Fu));
}
constexpr std::uint16_t avrBrne(std::int8_t rel) {
    return static_cast<std::uint16_t>(0xF401u | ((static_cast<std::uint16_t>(rel) & 0x7Fu) << 3));
}
constexpr std::uint16_t avrRet() { return 0x9508u; }

void emitLds(std::vector<std::uint16_t>& code, std::uint8_t rd, std::uint16_t dataAddr) {
    code.push_back(static_cast<std::uint16_t>(0x9000u | ((rd & 0x1Fu) << 4)));
    code.push_back(dataAddr);
}

void emitSts(std::vector<std::uint16_t>& code, std::uint16_t dataAddr, std::uint8_t rr) {
    code.push_back(static_cast<std::uint16_t>(0x9200u | ((rr & 0x1Fu) << 4)));
    code.push_back(dataAddr);
}

} // namespace

std::string pinModeToString(PinMode mode) {
    switch (mode) {
        case PinMode::Input:       return "INPUT";
        case PinMode::InputPullup: return "INPUT_PULLUP";
        case PinMode::Output:      return "OUTPUT";
        case PinMode::PwmOutput:   return "PWM_OUTPUT";
        case PinMode::AnalogInput: return "ANALOG_INPUT";
    }
    return "INPUT";
}

// ============================================================================
// AvrCore (ATmega328P)
// ============================================================================

AvrCore::AvrCore() {
    eeprom_.fill(0xFFu);
    i2cEeprom24c256_.fill(0xFFu);
    reset(true);
}

void AvrCore::reset(bool clearFlash) {
    regs.fill(0);
    sreg = 0;
    sp = kRamEnd;
    pc = 0;
    sram.fill(0);
    io.fill(0);
    totalCycles = 0;
    halted = false;
    if (clearFlash) {
        flash.fill(0);
        programBytes = 0;
        eeprom_.fill(0xFFu);
        i2cEeprom24c256_.fill(0xFFu);
        w25qFlash_.clear();
        oledFramebuffer_.fill(0);
        oledDisplayOn_ = false;
        oledBytesWritten_ = 0;
    }
    // Mirror SP & UCSR0A reset state (UDRE0=1 ready to transmit)
    io[REG_SPL - 0x20] = static_cast<std::uint8_t>(sp & 0xFF);
    io[REG_SPH - 0x20] = static_cast<std::uint8_t>((sp >> 8) & 0x0F);
    io[REG_SREG - 0x20] = sreg;
    io[REG_UCSR0A - 0x20] = 0x20; // UDRE0 = 1
    io[REG_TWSR - 0x20] = 0xF8;   // TWI idle status
    uartTx_.clear();
    uartRx_.clear();
    timer0PrescaleAcc_ = 0;
    timer1PrescaleAcc_ = 0;
    timer2PrescaleAcc_ = 0;

    twiState_ = TwiState::Idle;
    twiPendingCycles_ = 0;
    twiNextStatus_ = 0xF8;
    twiTargetAddr_ = 0;
    twiActive_ = false;
    twiNackCount_ = 0;
    twiBusLog_.clear();
    lcdLine0_.assign(16, ' ');
    lcdLine1_.assign(16, ' ');
    lcdBacklight_ = true;
    lcdPrevEn_ = false;
    lcdFourBitMode_ = false;
    lcdExpectLowNibble_ = false;
    lcdHighNibble_ = 0;
    lcdCursorRow_ = 0;
    lcdCursorCol_ = 0;
    prevPinOut_.fill(false);
    pinRiseCycle_.fill(0);
    gpioPulseTimings_.fill({});
    servoPulseUsByPin_.clear();
    seiDelay_ = false;
    interruptCount_ = 0;
    unknownOpcodeCount_ = 0;
    lastUnknownOpcode_ = 0;
    hitBreakpoint_ = false;
    lastBreakpointPc_ = 0;

    spsrClearOnData_ = 0;
    spiPendingCycles_ = 0;
    spiShiftRx_ = 0xFFu;
    spiTransferCount_ = 0;
    spiTxLog_.clear();
    w25qCsLow_ = false;
    w25qWel_ = false;
    w25qCmd_ = 0;
    w25qByteIdx_ = 0;
    w25qAddr_ = 0;

    eempeWindowCycles_ = 0;
    eepeBusyCycles_ = 0;
    eepromWriteCount_ = 0;

    prevSamplePinB_ = computePinRegister(REG_DDRB, REG_PORTB, extPinB_, drivenMaskB_);
    prevSamplePinC_ = computePinRegister(REG_DDRC, REG_PORTC, extPinC_, drivenMaskC_);
    prevSamplePinD_ = computePinRegister(REG_DDRD, REG_PORTD, extPinD_, drivenMaskD_);
    pcintTriggerCount_ = 0;
    extIntTriggerCount_ = 0;

    wdceWindowCycles_ = 0;
    wdceJustOpened_ = false;
    wdtCycleCounter_ = 0;
    wdtResetCount_ = 0;
    wdtInterruptCount_ = 0;
    sleeping_ = false;
    sleepCycleCount_ = 0;
    hasExplicitAin_ = false;
    prevAco_ = false;
    analogCompTriggerCount_ = 0;
    prevIcp1High_ = (prevSamplePinB_ & 0x01u) != 0;
    icp1CaptureCount_ = 0;

    i2cEepromPtr_ = 0;
    i2cEepromTxPhase_ = 0;
    mpuRegPtr_ = 0;
    mpuTxPhase_ = 0;
    mpuRegs_.fill(0);
    mpuRegs_[0x75] = 0x68u; // WHO_AM_I
    mpuRegs_[0x3F] = 0x40u; // ACCEL_ZOUT_H (+1g = 16384 = 0x4000)
    mpuRegs_[0x40] = 0x00u;
    bmeRegPtr_ = 0;
    bmeTxPhase_ = 0;
    oledInDataStream_ = false;
    oledExpectControl_ = true;
    oledCursor_ = 0;
}

bool AvrCore::loadIntelHex(const std::string& hexText, std::string& errOut) {
    errOut.clear();
    std::array<std::uint8_t, kFlashBytes> image{};
    image.fill(0);

    std::istringstream iss(hexText);
    std::string rawLine;
    std::uint32_t upperAddr = 0;
    std::size_t lineNo = 0;
    std::size_t maxByteAddr = 0;
    std::size_t recordCount = 0;
    bool sawEof = false;

    while (std::getline(iss, rawLine)) {
        ++lineNo;
        const std::string line = trimAscii(rawLine);
        if (line.empty()) continue;

        if (line[0] != ':') {
            errOut = "Intel HEX line " + std::to_string(lineNo) + ": missing leading ':'";
            return false;
        }
        if (line.size() < 11 || ((line.size() - 1) % 2) != 0) {
            errOut = "Intel HEX line " + std::to_string(lineNo) + ": invalid record length";
            return false;
        }

        std::uint8_t byteCount = 0, addrHi = 0, addrLo = 0, recType = 0;
        if (!parseHexByte(line, 1, byteCount) ||
            !parseHexByte(line, 3, addrHi) ||
            !parseHexByte(line, 5, addrLo) ||
            !parseHexByte(line, 7, recType)) {
            errOut = "Intel HEX line " + std::to_string(lineNo) + ": invalid hex characters in header";
            return false;
        }

        const std::size_t expectedLen = 1 + (4 + static_cast<std::size_t>(byteCount) + 1) * 2;
        if (line.size() != expectedLen) {
            errOut = "Intel HEX line " + std::to_string(lineNo) + ": length mismatch for byte count";
            return false;
        }

        std::vector<std::uint8_t> data(byteCount);
        std::uint32_t sum = static_cast<std::uint32_t>(byteCount) + addrHi + addrLo + recType;
        for (std::size_t i = 0; i < byteCount; ++i) {
            if (!parseHexByte(line, 9 + i * 2, data[i])) {
                errOut = "Intel HEX line " + std::to_string(lineNo) + ": invalid hex data byte";
                return false;
            }
            sum += data[i];
        }

        std::uint8_t checksum = 0;
        if (!parseHexByte(line, 9 + static_cast<std::size_t>(byteCount) * 2, checksum)) {
            errOut = "Intel HEX line " + std::to_string(lineNo) + ": invalid checksum hex";
            return false;
        }
        sum += checksum;
        if ((sum & 0xFFu) != 0u) {
            const std::uint8_t expectedCs = static_cast<std::uint8_t>((0x100u - ((sum - checksum) & 0xFFu)) & 0xFFu);
            char buf[96];
            std::snprintf(buf, sizeof(buf),
                          "Intel HEX line %zu: checksum mismatch (got 0x%02X, expected 0x%02X)",
                          lineNo, static_cast<unsigned>(checksum), static_cast<unsigned>(expectedCs));
            errOut = buf;
            return false;
        }

        ++recordCount;
        const std::uint16_t addr16 = static_cast<std::uint16_t>((static_cast<std::uint16_t>(addrHi) << 8) | addrLo);

        switch (recType) {
            case 0x00: { // Data record
                for (std::size_t i = 0; i < byteCount; ++i) {
                    const std::uint32_t fullAddr = upperAddr + addr16 + static_cast<std::uint32_t>(i);
                    if (fullAddr >= kFlashBytes) {
                        errOut = "Intel HEX line " + std::to_string(lineNo) + ": address exceeds 32 KB Flash";
                        return false;
                    }
                    image[fullAddr] = data[i];
                    if (static_cast<std::size_t>(fullAddr) + 1 > maxByteAddr) {
                        maxByteAddr = static_cast<std::size_t>(fullAddr) + 1;
                    }
                }
                break;
            }
            case 0x01: { // EOF
                if (byteCount != 0) {
                    errOut = "Intel HEX line " + std::to_string(lineNo) + ": EOF record must have 0 data bytes";
                    return false;
                }
                sawEof = true;
                break;
            }
            case 0x02: { // Extended Segment Address
                if (byteCount != 2) {
                    errOut = "Intel HEX line " + std::to_string(lineNo) + ": type 02 requires 2 bytes";
                    return false;
                }
                upperAddr = (static_cast<std::uint32_t>(data[0]) << 12) |
                            (static_cast<std::uint32_t>(data[1]) << 4);
                break;
            }
            case 0x03: { // Start Segment Address (valid metadata, ignored on AVR)
                if (byteCount != 4) {
                    errOut = "Intel HEX line " + std::to_string(lineNo) + ": type 03 requires 4 bytes";
                    return false;
                }
                break;
            }
            case 0x04: { // Extended Linear Address
                if (byteCount != 2) {
                    errOut = "Intel HEX line " + std::to_string(lineNo) + ": type 04 requires 2 bytes";
                    return false;
                }
                upperAddr = (static_cast<std::uint32_t>(data[0]) << 24) |
                            (static_cast<std::uint32_t>(data[1]) << 16);
                break;
            }
            case 0x05: { // Start Linear Address (valid metadata, ignored on AVR)
                if (byteCount != 4) {
                    errOut = "Intel HEX line " + std::to_string(lineNo) + ": type 05 requires 4 bytes";
                    return false;
                }
                break;
            }
            default:
                errOut = "Intel HEX line " + std::to_string(lineNo) + ": unsupported record type " + std::to_string(recType);
                return false;
        }
        if (sawEof) break;
    }

    if (recordCount == 0 || !sawEof) {
        errOut = "Intel HEX: missing EOF (:00000001FF) record";
        return false;
    }

    reset(true);
    for (std::size_t w = 0; w < kFlashWords; ++w) {
        flash[w] = static_cast<std::uint16_t>(image[2 * w]) |
                   static_cast<std::uint16_t>(static_cast<std::uint16_t>(image[2 * w + 1]) << 8);
    }
    programBytes = maxByteAddr;
    return true;
}

std::string AvrCore::encodeIntelHex(const std::vector<std::uint16_t>& words,
                                    std::uint32_t baseByteAddr) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(words.size() * 2);
    for (std::uint16_t w : words) {
        bytes.push_back(static_cast<std::uint8_t>(w & 0xFFu));
        bytes.push_back(static_cast<std::uint8_t>((w >> 8) & 0xFFu));
    }

    std::ostringstream oss;
    auto writeRecord = [&](std::uint16_t addr, std::uint8_t recType,
                           const std::uint8_t* ptr, std::size_t len) {
        std::uint32_t sum = static_cast<std::uint32_t>(len) +
                            ((addr >> 8) & 0xFFu) + (addr & 0xFFu) + recType;
        char hdr[16];
        std::snprintf(hdr, sizeof(hdr), ":%02X%04X%02X",
                      static_cast<unsigned>(len), static_cast<unsigned>(addr),
                      static_cast<unsigned>(recType));
        oss << hdr;
        for (std::size_t i = 0; i < len; ++i) {
            sum += ptr[i];
            char hb[4];
            std::snprintf(hb, sizeof(hb), "%02X", static_cast<unsigned>(ptr[i]));
            oss << hb;
        }
        const std::uint8_t cs = static_cast<std::uint8_t>((0x100u - (sum & 0xFFu)) & 0xFFu);
        char csBuf[4];
        std::snprintf(csBuf, sizeof(csBuf), "%02X", static_cast<unsigned>(cs));
        oss << csBuf << "\n";
    };

    std::uint16_t currentUpper = static_cast<std::uint16_t>((baseByteAddr >> 16) & 0xFFFFu);
    if (currentUpper != 0) {
        const std::uint8_t ext[2] = {
            static_cast<std::uint8_t>((currentUpper >> 8) & 0xFFu),
            static_cast<std::uint8_t>(currentUpper & 0xFFu)
        };
        writeRecord(0x0000, 0x04, ext, 2);
    }

    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const std::uint32_t addr = baseByteAddr + static_cast<std::uint32_t>(offset);
        const std::uint16_t upper = static_cast<std::uint16_t>((addr >> 16) & 0xFFFFu);
        if (upper != currentUpper) {
            currentUpper = upper;
            const std::uint8_t ext[2] = {
                static_cast<std::uint8_t>((currentUpper >> 8) & 0xFFu),
                static_cast<std::uint8_t>(currentUpper & 0xFFu)
            };
            writeRecord(0x0000, 0x04, ext, 2);
        }
        const std::size_t chunk = std::min<std::size_t>(16, bytes.size() - offset);
        writeRecord(static_cast<std::uint16_t>(addr & 0xFFFFu), 0x00, bytes.data() + offset, chunk);
        offset += chunk;
    }
    oss << ":00000001FF\n";
    return oss.str();
}

std::uint8_t AvrCore::computePinRegister(std::uint16_t ddrAddr, std::uint16_t portAddr,
                                         std::uint8_t extVal, std::uint8_t drivenMask) const {
    const std::uint8_t ddr = io[ddrAddr - 0x20];
    const std::uint8_t port = io[portAddr - 0x20];
    // For output pins (ddr=1), PIN reflects PORT output level.
    // For input pins (ddr=0), PIN reflects external driven voltage if present, else pull-up (PORT).
    const std::uint8_t inputVal = static_cast<std::uint8_t>((extVal & drivenMask) | (port & ~drivenMask));
    return static_cast<std::uint8_t>((port & ddr) | (inputVal & ~ddr));
}

std::uint8_t AvrCore::readData(std::uint16_t addr) const {
    if (addr < 0x20) {
        return regs[addr];
    }
    if (addr <= 0xFF) {
        switch (addr) {
            case REG_PINB: return computePinRegister(REG_DDRB, REG_PORTB, extPinB_, drivenMaskB_);
            case REG_PINC: return computePinRegister(REG_DDRC, REG_PORTC, extPinC_, drivenMaskC_);
            case REG_PIND: return computePinRegister(REG_DDRD, REG_PORTD, extPinD_, drivenMaskD_);
            case REG_SPL:  return static_cast<std::uint8_t>(sp & 0xFFu);
            case REG_SPH:  return static_cast<std::uint8_t>((sp >> 8) & 0x0Fu);
            case REG_SREG: return sreg;
            case REG_UCSR0A: {
                std::uint8_t v = io[REG_UCSR0A - 0x20] | 0x20u; // UDRE0 always ready
                if (!uartRx_.empty()) v |= 0x80u; else v &= static_cast<std::uint8_t>(~0x80u);
                return v;
            }
            case REG_UDR0:
                return uartRx_.empty() ? 0 : uartRx_.front();
            default:
                return io[addr - 0x20];
        }
    }
    if (addr >= kRamStart && addr <= kRamEnd) {
        return sram[addr - kRamStart];
    }
    return 0;
}

void AvrCore::writeData(std::uint16_t addr, std::uint8_t value) {
    if (addr < 0x20) {
        regs[addr] = value;
        return;
    }
    if (addr <= 0xFF) {
        switch (addr) {
            // ATmega328P hardware toggle: writing 1 to PINx toggles corresponding PORTx bit
            case REG_PINB:
                io[REG_PORTB - 0x20] ^= value;
                trackPortOutputPulses(1);
                updateW25qCsState();
                updatePinInterruptFlags();
                return;
            case REG_PINC:
                io[REG_PORTC - 0x20] ^= value;
                updatePinInterruptFlags();
                return;
            case REG_PIND:
                io[REG_PORTD - 0x20] ^= value;
                trackPortOutputPulses(0);
                updatePinInterruptFlags();
                return;
            case REG_DDRB:
            case REG_PORTB:
                io[addr - 0x20] = value;
                trackPortOutputPulses(1);
                updateW25qCsState();
                updatePinInterruptFlags();
                return;
            case REG_DDRC:
            case REG_PORTC:
                io[addr - 0x20] = value;
                updatePinInterruptFlags();
                return;
            case REG_DDRD:
            case REG_PORTD:
                io[addr - 0x20] = value;
                trackPortOutputPulses(0);
                updatePinInterruptFlags();
                return;
            case REG_TIFR0:
            case REG_TIFR1:
            case REG_TIFR2:
            case REG_PCIFR:
            case REG_EIFR:
                // ATmega328P: writing 1 to an interrupt flag bit clears it
                io[addr - 0x20] = static_cast<std::uint8_t>(io[addr - 0x20] & ~value);
                return;
            case REG_EECR:
                handleEecrWrite(value);
                return;
            case REG_SPSR: {
                // SPIF (bit 7) and WCOL (bit 6) are read-only; SPI2X (bit 0) is writable
                const std::uint8_t ro = static_cast<std::uint8_t>(io[REG_SPSR - 0x20] & 0xC0u);
                io[REG_SPSR - 0x20] = static_cast<std::uint8_t>(ro | (value & 0x01u));
                return;
            }
            case REG_SPDR:
                handleSpdrWrite(value);
                return;
            case REG_ACSR:
                handleAcsrWrite(value);
                return;
            case REG_SMCR:
                io[REG_SMCR - 0x20] = static_cast<std::uint8_t>(value & 0x0Fu);
                return;
            case REG_MCUSR:
                io[REG_MCUSR - 0x20] = static_cast<std::uint8_t>(value & 0x0Fu);
                return;
            case REG_WDTCSR:
                handleWdtcsrWrite(value);
                return;
            case REG_TWCR:
                handleTwcrWrite(value);
                return;
            case REG_SPL:
                sp = static_cast<std::uint16_t>((sp & 0x0F00u) | value);
                io[REG_SPL - 0x20] = value;
                return;
            case REG_SPH:
                sp = static_cast<std::uint16_t>((static_cast<std::uint16_t>(value & 0x0Fu) << 8) | (sp & 0x00FFu));
                io[REG_SPH - 0x20] = static_cast<std::uint8_t>(value & 0x0Fu);
                return;
            case REG_SREG:
                sreg = value;
                io[REG_SREG - 0x20] = value;
                return;
            case REG_ADCSRA: {
                // Writing 1 to ADIF (bit 4) clears it; ADEN (bit 7) + ADSC (bit 6) triggers conversion
                std::uint8_t cur = io[REG_ADCSRA - 0x20];
                std::uint8_t next = static_cast<std::uint8_t>(value & ~0x10u);
                if ((value & 0x10u) == 0 && (cur & 0x10u) != 0) {
                    next |= 0x10u;
                }
                io[REG_ADCSRA - 0x20] = next;
                if ((next & 0xC0u) == 0xC0u) { // ADEN && ADSC
                    performAdcConversion();
                }
                return;
            }
            case REG_UCSR0A: {
                // Preserve read-only UDRE0 (bit 5) and RXC0 (bit 7), clear TXC0 (bit 6) if 1 written
                std::uint8_t cur = io[REG_UCSR0A - 0x20];
                if (value & 0x40u) cur &= static_cast<std::uint8_t>(~0x40u);
                cur = static_cast<std::uint8_t>((cur & 0xE0u) | (value & 0x03u) | 0x20u);
                io[REG_UCSR0A - 0x20] = cur;
                return;
            }
            case REG_UDR0: {
                io[REG_UDR0 - 0x20] = value;
                uartTx_.push_back(static_cast<char>(value));
                if (uartTx_.size() > 16384) {
                    uartTx_.erase(0, uartTx_.size() - 8192);
                }
                io[REG_UCSR0A - 0x20] |= 0x60u; // TXC0 | UDRE0
                return;
            }
            default:
                io[addr - 0x20] = value;
                return;
        }
    }
    if (addr >= kRamStart && addr <= kRamEnd) {
        sram[addr - kRamStart] = value;
    }
}

std::uint8_t AvrCore::readIo(std::uint8_t ioAddr) const {
    return readData(static_cast<std::uint16_t>(0x20u + (ioAddr & 0x3Fu)));
}

void AvrCore::writeIo(std::uint8_t ioAddr, std::uint8_t value) {
    writeData(static_cast<std::uint16_t>(0x20u + (ioAddr & 0x3Fu)), value);
}

void AvrCore::performAdcConversion() {
    const std::uint8_t admux = io[REG_ADMUX - 0x20];
    const int channel = admux & 0x0Fu;
    const std::uint8_t refs = static_cast<std::uint8_t>((admux >> 6) & 0x03u);
    const double vref = (refs == 0x03u) ? 1.1 : (arefVolts_ > 0.05 ? arefVolts_ : 5.0);

    double vin = 0.0;
    if (channel >= 0 && channel < 6) {
        vin = analogInputs_[static_cast<std::size_t>(channel)];
    } else if (channel == 0x0E) {
        vin = 1.1; // Internal 1.1V bandgap
    } else {
        vin = 0.0; // GND / unimplemented channel
    }

    const double clamped = std::clamp(vin, 0.0, vref);
    const int raw = std::clamp<int>(static_cast<int>(std::lround((clamped / vref) * 1023.0)), 0, 1023);
    const std::uint16_t u = static_cast<std::uint16_t>(raw);

    if (admux & 0x20u) { // ADLAR left adjust
        io[REG_ADCL - 0x20] = static_cast<std::uint8_t>((u & 0x03u) << 6);
        io[REG_ADCH - 0x20] = static_cast<std::uint8_t>((u >> 2) & 0xFFu);
    } else {
        io[REG_ADCL - 0x20] = static_cast<std::uint8_t>(u & 0xFFu);
        io[REG_ADCH - 0x20] = static_cast<std::uint8_t>((u >> 8) & 0x03u);
    }

    // Conversion finished: clear ADSC (bit 6), set ADIF (bit 4)
    io[REG_ADCSRA - 0x20] = static_cast<std::uint8_t>((io[REG_ADCSRA - 0x20] & ~0x40u) | 0x10u);
}

void AvrCore::advanceTimers(int cycles) {
    if (cycles <= 0) return;

    // In Power-Down (SM2:0 == 0b010) or Standby (0b110), main I/O timer clocks are halted.
    const std::uint8_t sm = static_cast<std::uint8_t>((io[REG_SMCR - 0x20] >> 1) & 0x07u);
    const bool timersHalted = sleeping_ && (sm == 0x02u || sm == 0x06u);

    // Timer0 (8-bit)
    const std::uint32_t p0 = timersHalted ? 0u : timer01Prescaler(io[REG_TCCR0B - 0x20]);
    if (p0 > 0) {
        timer0PrescaleAcc_ += static_cast<std::uint32_t>(cycles);
        const std::uint32_t ticks = timer0PrescaleAcc_ / p0;
        timer0PrescaleAcc_ %= p0;
        if (ticks > 0) {
            const std::uint32_t sum = io[REG_TCNT0 - 0x20] + ticks;
            if (sum >= 256u) io[REG_TIFR0 - 0x20] |= 0x01u;
            io[REG_TCNT0 - 0x20] = static_cast<std::uint8_t>(sum & 0xFFu);
        }
    }

    // Timer1 (16-bit) with OCR1A / OCR1B compare match & overflow
    const std::uint32_t p1 = timersHalted ? 0u : timer01Prescaler(io[REG_TCCR1B - 0x20]);
    if (p1 > 0) {
        timer1PrescaleAcc_ += static_cast<std::uint32_t>(cycles);
        const std::uint32_t ticks = timer1PrescaleAcc_ / p1;
        timer1PrescaleAcc_ %= p1;
        if (ticks > 0) {
            const std::uint32_t prev = io[REG_TCNT1L - 0x20] |
                                       (static_cast<std::uint32_t>(io[REG_TCNT1H - 0x20]) << 8);
            const std::uint32_t ocr1a = io[REG_OCR1AL - 0x20] |
                                        (static_cast<std::uint32_t>(io[REG_OCR1AH - 0x20]) << 8);
            const std::uint32_t ocr1b = io[REG_OCR1BL - 0x20] |
                                        (static_cast<std::uint32_t>(io[REG_OCR1BH - 0x20]) << 8);
            const std::uint32_t sum = prev + ticks;
            const auto crossed = [&](std::uint32_t target) -> bool {
                if (sum < 65536u) return (prev < target && sum >= target);
                return (prev < target) || ((sum & 0xFFFFu) >= target);
            };
            if (crossed(ocr1a)) io[REG_TIFR1 - 0x20] |= 0x02u; // OCF1A
            if (crossed(ocr1b)) io[REG_TIFR1 - 0x20] |= 0x04u; // OCF1B
            if (sum >= 65536u) io[REG_TIFR1 - 0x20] |= 0x01u;  // TOV1
            io[REG_TCNT1L - 0x20] = static_cast<std::uint8_t>(sum & 0xFFu);
            io[REG_TCNT1H - 0x20] = static_cast<std::uint8_t>((sum >> 8) & 0xFFu);
        }
    }

    // Timer2 (8-bit)
    const std::uint32_t p2 = timersHalted ? 0u : timer2Prescaler(io[REG_TCCR2B - 0x20]);
    if (p2 > 0) {
        timer2PrescaleAcc_ += static_cast<std::uint32_t>(cycles);
        const std::uint32_t ticks = timer2PrescaleAcc_ / p2;
        timer2PrescaleAcc_ %= p2;
        if (ticks > 0) {
            const std::uint32_t sum = io[REG_TCNT2 - 0x20] + ticks;
            if (sum >= 256u) io[REG_TIFR2 - 0x20] |= 0x01u;
            io[REG_TCNT2 - 0x20] = static_cast<std::uint8_t>(sum & 0xFFu);
        }
    }

    // Hardware TWI (I2C) bus completion timer
    if (twiPendingCycles_ > 0) {
        twiPendingCycles_ -= cycles;
        if (twiPendingCycles_ <= 0) {
            twiPendingCycles_ = 0;
            io[REG_TWSR - 0x20] = static_cast<std::uint8_t>((io[REG_TWSR - 0x20] & 0x07u) | (twiNextStatus_ & 0xF8u));
            io[REG_TWCR - 0x20] |= 0x80u; // Raise TWINT
        }
    }

    // Hardware SPI transfer completion timer
    if (spiPendingCycles_ > 0) {
        spiPendingCycles_ -= cycles;
        if (spiPendingCycles_ <= 0) {
            spiPendingCycles_ = 0;
            io[REG_SPDR - 0x20] = spiShiftRx_;
            io[REG_SPSR - 0x20] |= 0x80u; // Raise SPIF
        }
    }

    // Hardware EEPROM EEMPE 4-cycle window & EEPE busy timer
    if (eempeWindowCycles_ > 0) {
        eempeWindowCycles_ -= cycles;
        if (eempeWindowCycles_ <= 0) {
            eempeWindowCycles_ = 0;
            io[REG_EECR - 0x20] &= static_cast<std::uint8_t>(~0x04u); // auto-clear EEMPE
        }
    }
    if (eepeBusyCycles_ > 0) {
        eepeBusyCycles_ -= cycles;
        if (eepeBusyCycles_ <= 0) {
            eepeBusyCycles_ = 0;
            io[REG_EECR - 0x20] &= static_cast<std::uint8_t>(~0x02u); // clear EEPE (write complete)
        }
    }

    // Hardware Watchdog Timer (runs off independent 128 kHz RC oscillator even during SLEEP)
    advanceWatchdog(cycles);
}

void AvrCore::setComparatorVolts(double ain0Volts, double ain1Volts) {
    ain0Volts_ = ain0Volts;
    ain1Volts_ = ain1Volts;
    hasExplicitAin_ = true;
    updateAnalogComparator();
}

void AvrCore::handleWdtcsrWrite(std::uint8_t value) {
    // ATmega328P §10.9.2:
    // Bit 7=WDIF (write 1 to clear), 6=WDIE, 5=WDP3, 4=WDCE, 3=WDE, 2:0=WDP2:0
    std::uint8_t cur = io[REG_WDTCSR - 0x20];
    if (value & 0x80u) cur &= static_cast<std::uint8_t>(~0x80u); // write 1 clears WDIF

    if ((value & 0x18u) == 0x18u) {
        // Timed change enable sequence: WDCE=1 and WDE=1 opens a 4-cycle window starting AFTER this instruction
        wdceWindowCycles_ = 4;
        wdceJustOpened_ = true;
        io[REG_WDTCSR - 0x20] = static_cast<std::uint8_t>((cur & 0x80u) | (value & 0x7Fu));
        return;
    }

    // WDTCSR resides in extended I/O (0x60), so CPU writes via 2-cycle STS/ST strobe on cycle 2:
    // require >= 2 remaining cycles so 0/1/2 cycles before STS (write at t=2/3/4) succeed and >=3 (t>=5) expire.
    if (wdceWindowCycles_ >= 2) {
        // Inside 4-cycle WDCE window: allow modifying WDE and WDP3:0 freely
        io[REG_WDTCSR - 0x20] = static_cast<std::uint8_t>((cur & 0x80u) | (value & 0x6Fu));
        wdceWindowCycles_ = 0;
        wdceJustOpened_ = false;
        wdtCycleCounter_ = 0;
    } else {
        // Outside window: WDIE writable; WDE can be set (0->1) or cleared only if WDRF==0 & not locked;
        // prescaler bits WDP3:0 remain protected unless WDCE window active.
        std::uint8_t next = static_cast<std::uint8_t>((cur & 0xA7u) | (value & 0x40u));
        if (value & 0x08u) next |= 0x08u; // setting WDE is always allowed
        else if (cur & 0x08u) next |= 0x08u; // clearing WDE requires WDCE timed sequence
        io[REG_WDTCSR - 0x20] = next;
    }
}

void AvrCore::advanceWatchdog(int cycles) {
    if (wdceJustOpened_) {
        // Opening STS/ST instruction just completed; the 4-cycle WDCE window starts on the NEXT cycle.
        wdceJustOpened_ = false;
    } else if (wdceWindowCycles_ > 0) {
        wdceWindowCycles_ = std::max(0, wdceWindowCycles_ - cycles);
        if (wdceWindowCycles_ == 0) {
            io[REG_WDTCSR - 0x20] &= static_cast<std::uint8_t>(~0x10u); // auto-clear WDCE
        }
    }
    const std::uint8_t wdtcsr = io[REG_WDTCSR - 0x20];
    const bool wde = (wdtcsr & 0x08u) != 0;
    const bool wdie = (wdtcsr & 0x40u) != 0;
    if (!wde && !wdie) {
        wdtCycleCounter_ = 0;
        return;
    }
    const unsigned wdp = static_cast<unsigned>(((wdtcsr & 0x20u) ? 8u : 0u) | (wdtcsr & 0x07u));
    // 16 MHz / 128 kHz = 125 CPU cycles per WDT oscillator tick; base period = 2048 WDT ticks (~16 ms)
    const std::uint64_t timeoutCycles = (2048ULL << std::min(wdp, 9u)) * 125ULL;
    wdtCycleCounter_ += static_cast<std::uint64_t>(cycles);
    if (wdtCycleCounter_ >= timeoutCycles) {
        wdtCycleCounter_ = 0;
        const bool alreadyPending = (wdtcsr & 0x80u) != 0;
        if (wdie && !(wde && alreadyPending)) {
            io[REG_WDTCSR - 0x20] |= 0x80u; // Raise WDIF (WDIE cleared on ISR entry if WDE==1)
        } else if (wde) {
            // Hardware Watchdog System Reset: preserves SRAM/EEPROM/Flash, resets PC/SP/SREG & sets WDRF
            pc = 0;
            sp = kRamEnd;
            sreg = 0;
            sleeping_ = false;
            seiDelay_ = false;
            io[REG_SPL - 0x20] = static_cast<std::uint8_t>(sp & 0xFFu);
            io[REG_SPH - 0x20] = static_cast<std::uint8_t>((sp >> 8) & 0x0Fu);
            io[REG_SREG - 0x20] = 0;
            io[REG_MCUSR - 0x20] |= 0x08u; // WDRF
            io[REG_WDTCSR - 0x20] &= static_cast<std::uint8_t>(~0xC8u); // disarm after reset unless re-enabled
            wdceWindowCycles_ = 0;
            wdceJustOpened_ = false;
            ++wdtResetCount_;
        }
    }
}

void AvrCore::handleAcsrWrite(std::uint8_t value) {
    // Bit 7=ACD, 6=ACBG, 5=ACO(RO), 4=ACI(W1C), 3=ACIE, 2=ACIC, 1:0=ACIS1:0
    std::uint8_t cur = io[REG_ACSR - 0x20];
    if (value & 0x10u) cur &= static_cast<std::uint8_t>(~0x10u); // write 1 clears ACI
    io[REG_ACSR - 0x20] = static_cast<std::uint8_t>((cur & 0x30u) | (value & 0xCFu));
    updateAnalogComparator();
}

void AvrCore::latchTimer1InputCapture() {
    io[REG_ICR1L - 0x20] = io[REG_TCNT1L - 0x20];
    io[REG_ICR1H - 0x20] = io[REG_TCNT1H - 0x20];
    io[REG_TIFR1 - 0x20] |= 0x20u; // ICF1
    ++icp1CaptureCount_;
}

void AvrCore::updateAnalogComparator() {
    std::uint8_t acsr = io[REG_ACSR - 0x20];
    if (acsr & 0x80u) { // ACD = 1 -> comparator disabled
        io[REG_ACSR - 0x20] = static_cast<std::uint8_t>(acsr & ~0x20u);
        prevAco_ = false;
        return;
    }
    const std::uint8_t curD = computePinRegister(REG_DDRD, REG_PORTD, extPinD_, drivenMaskD_);
    const double vAin0 = hasExplicitAin_ ? ain0Volts_ : (((curD & 0x40u) != 0) ? 5.0 : 0.0); // PD6 = D6
    const double vAin1 = hasExplicitAin_ ? ain1Volts_ : (((curD & 0x80u) != 0) ? 5.0 : 0.0); // PD7 = D7
    const double vPos = (acsr & 0x40u) ? 1.1 : vAin0; // ACBG selects 1.1V internal bandgap
    const bool aco = (vPos > vAin1);
    if (aco) acsr |= 0x20u; else acsr &= static_cast<std::uint8_t>(~0x20u);

    const std::uint8_t acis = static_cast<std::uint8_t>(acsr & 0x03u);
    bool trig = false;
    if (acis == 0x00u) trig = (aco != prevAco_);      // toggle
    else if (acis == 0x02u) trig = (prevAco_ && !aco); // falling
    else if (acis == 0x03u) trig = (!prevAco_ && aco); // rising
    if (trig) {
        acsr |= 0x10u; // Raise ACI
    }
    io[REG_ACSR - 0x20] = acsr;
    if ((acsr & 0x04u) != 0) { // ACIC: route comparator output to Timer1 Input Capture
        const bool wantRising = (io[REG_TCCR1B - 0x20] & 0x40u) != 0;
        if ((wantRising && !prevAco_ && aco) || (!wantRising && prevAco_ && !aco)) {
            latchTimer1InputCapture();
        }
    }
    prevAco_ = aco;
}

AvrCore::GpioPulseTiming AvrCore::gpioPulseTiming(int pin) const {
    if (pin < 0 || pin >= static_cast<int>(gpioPulseTimings_.size())) return {};
    return gpioPulseTimings_[static_cast<std::size_t>(pin)];
}

void AvrCore::trackPortOutputPulses(int portIndex) {
    const std::uint16_t ddrAddr = (portIndex == 0) ? REG_DDRD : REG_DDRB;
    const std::uint16_t portAddr = (portIndex == 0) ? REG_PORTD : REG_PORTB;
    const std::uint8_t ddr = io[ddrAddr - 0x20];
    const std::uint8_t port = io[portAddr - 0x20];
    const int basePin = (portIndex == 0) ? 0 : 8;
    const int count = (portIndex == 0) ? 8 : 6;
    for (int bit = 0; bit < count; ++bit) {
        const int pin = basePin + bit;
        const auto index = static_cast<std::size_t>(pin);
        auto& timing = gpioPulseTimings_[index];
        const bool isOut = (ddr & (1u << bit)) != 0;
        if (!isOut) {
            // High-Z is not a driven falling edge. Discard both the unfinished
            // pulse and the pin's earlier command when switching to input.
            prevPinOut_[index] = false;
            timing = {};
            servoPulseUsByPin_.erase(pin);
            continue;
        }
        const bool level = (port & (1u << bit)) != 0;
        const bool prev = prevPinOut_[index];
        if (!prev && level) {
            pinRiseCycle_[index] = totalCycles;
        } else if (prev && !level) {
            const auto rise = pinRiseCycle_[index];
            const double pulseUs = totalCycles >= rise
                ? static_cast<double>(totalCycles - rise) / (kClockHz / 1000000.0)
                : 0.0;
            if (pulseUs >= 400.0 && pulseUs <= 2650.0) {
                const auto period = timing.valid && rise >= timing.riseCycle
                    ? rise - timing.riseCycle : 0;
                timing = {rise, period, true};
                servoPulseUsByPin_[pin] = pulseUs;
            } else {
                timing = {}; // A malformed pulse breaks the consecutive-frame streak.
            }
        }
        prevPinOut_[index] = level;
    }
}

void AvrCore::handleTwcrWrite(std::uint8_t value) {
    const bool twintClear = (value & 0x80u) != 0;
    const bool twsta = (value & 0x20u) != 0;
    const bool twsto = (value & 0x10u) != 0;
    const bool twen = (value & 0x04u) != 0;

    // Writing 1 to TWINT clears the hardware interrupt flag; otherwise preserve existing TWINT
    std::uint8_t curTwint = static_cast<std::uint8_t>(io[REG_TWCR - 0x20] & 0x80u);
    std::uint8_t nextTwcr = static_cast<std::uint8_t>(value & ~0x80u);
    if (!twintClear) nextTwcr |= curTwint;
    io[REG_TWCR - 0x20] = nextTwcr;

    if (!twen) {
        twiState_ = TwiState::Idle;
        twiPendingCycles_ = 0;
        return;
    }
    if (!twintClear) return;

    if (twsto) {
        // STOP condition completes immediately and clears TWSTO (does not assert TWINT)
        io[REG_TWCR - 0x20] = static_cast<std::uint8_t>(io[REG_TWCR - 0x20] & ~0x10u);
        io[REG_TWSR - 0x20] = static_cast<std::uint8_t>((io[REG_TWSR - 0x20] & 0x07u) | 0xF8u);
        twiState_ = TwiState::Idle;
        twiPendingCycles_ = 0;
        return;
    }

    if (twsta) {
        twiNextStatus_ = (twiState_ == TwiState::Idle) ? 0x08u : 0x10u; // START / REP_START
        twiState_ = TwiState::Started;
        twiPendingCycles_ = 24;
        return;
    }

    const std::uint8_t twdr = io[REG_TWDR - 0x20];
    if (twiState_ == TwiState::Started) {
        const std::uint8_t addr = static_cast<std::uint8_t>((twdr >> 1) & 0x7Fu);
        const bool isRead = (twdr & 0x01u) != 0;
        twiTargetAddr_ = addr;
        if (isKnownI2cSlave(addr)) {
            twiActive_ = true;
            handleI2cSlaveStart(addr, isRead);
            if (!isRead) {
                twiState_ = TwiState::MasterTxData;
                twiNextStatus_ = 0x18u; // MT_SLA_ACK
            } else {
                twiState_ = TwiState::MasterRxData;
                twiNextStatus_ = 0x40u; // MR_SLA_ACK
            }
        } else {
            ++twiNackCount_;
            twiState_ = TwiState::MasterNack;
            twiNextStatus_ = isRead ? 0x48u : 0x20u; // MR_SLA_NACK / MT_SLA_NACK
        }
        twiPendingCycles_ = 24;
        return;
    }

    if (twiState_ == TwiState::MasterTxData) {
        auto& log = twiBusLog_[twiTargetAddr_];
        if (log.size() < 4096) log.push_back(twdr);
        handleI2cSlaveWrite(twiTargetAddr_, twdr);
        twiNextStatus_ = 0x28u; // MT_DATA_ACK
        twiPendingCycles_ = 24;
        return;
    }

    if (twiState_ == TwiState::MasterRxData) {
        io[REG_TWDR - 0x20] = handleI2cSlaveRead(twiTargetAddr_);
        const bool sendAck = (value & 0x40u) != 0;
        twiNextStatus_ = sendAck ? 0x50u : 0x58u;
        twiPendingCycles_ = 24;
        return;
    }
}

bool AvrCore::isKnownI2cSlave(std::uint8_t addr) const {
    return addr == lcdI2cAddr_ || addr == 0x50u || addr == 0x68u || addr == 0x76u || addr == 0x3Cu;
}

void AvrCore::handleI2cSlaveStart(std::uint8_t addr, bool isRead) {
    if (addr == 0x50u && !isRead) {
        i2cEepromTxPhase_ = 0;
    } else if (addr == 0x68u && !isRead) {
        mpuTxPhase_ = 0;
    } else if (addr == 0x76u && !isRead) {
        bmeTxPhase_ = 0;
    } else if (addr == 0x3Cu && !isRead) {
        oledExpectControl_ = true;
    }
}

void AvrCore::handleI2cSlaveWrite(std::uint8_t addr, std::uint8_t byte) {
    if (addr == lcdI2cAddr_) {
        feedPcf8574LcdByte(byte);
    } else if (addr == 0x50u) { // 24C256 32KB EEPROM
        if (i2cEepromTxPhase_ == 0) {
            i2cEepromPtr_ = static_cast<std::uint16_t>((static_cast<std::uint16_t>(byte) << 8) & 0x7F00u);
            i2cEepromTxPhase_ = 1;
        } else if (i2cEepromTxPhase_ == 1) {
            i2cEepromPtr_ = static_cast<std::uint16_t>((i2cEepromPtr_ & 0xFF00u) | byte) & 0x7FFFu;
            i2cEepromTxPhase_ = 2;
        } else {
            i2cEeprom24c256_[i2cEepromPtr_ & 0x7FFFu] = byte;
            // 24C256 page write: only the six low address bits increment until STOP.
            i2cEepromPtr_ = static_cast<std::uint16_t>((i2cEepromPtr_ & 0x7FC0u) | ((i2cEepromPtr_ + 1u) & 63u));
        }
    } else if (addr == 0x68u) { // MPU6050 IMU
        if (mpuTxPhase_ == 0) {
            mpuRegPtr_ = static_cast<std::uint8_t>(byte & 0x7Fu);
            mpuTxPhase_ = 1;
        } else {
            mpuRegs_[mpuRegPtr_ & 0x7Fu] = byte;
            mpuRegPtr_ = static_cast<std::uint8_t>((mpuRegPtr_ + 1u) & 0x7Fu);
        }
    } else if (addr == 0x76u) { // BME280
        if (bmeTxPhase_ == 0) {
            bmeRegPtr_ = byte;
            bmeTxPhase_ = 1;
        } else {
            ++bmeRegPtr_;
        }
    } else if (addr == 0x3Cu) { // SSD1306 128x64 OLED
        if (oledExpectControl_) {
            oledInDataStream_ = (byte & 0x40u) != 0;
            oledExpectControl_ = false;
        } else if (!oledInDataStream_) {
            if (byte == 0xAFu) oledDisplayOn_ = true;
            else if (byte == 0xAEu) oledDisplayOn_ = false;
            else if ((byte & 0xF0u) == 0xB0u) {
                const std::uint16_t page = static_cast<std::uint16_t>(byte & 0x07u);
                oledCursor_ = static_cast<std::uint16_t>((page * 128u) & 0x03FFu);
            }
        } else {
            oledFramebuffer_[oledCursor_ & 0x03FFu] = byte;
            oledCursor_ = static_cast<std::uint16_t>((oledCursor_ + 1u) & 0x03FFu);
            ++oledBytesWritten_;
        }
    }
}

std::uint8_t AvrCore::handleI2cSlaveRead(std::uint8_t addr) {
    if (addr == 0x50u) {
        const std::uint8_t v = i2cEeprom24c256_[i2cEepromPtr_ & 0x7FFFu];
        i2cEepromPtr_ = static_cast<std::uint16_t>((i2cEepromPtr_ + 1u) & 0x7FFFu);
        return v;
    }
    if (addr == 0x68u) {
        const std::uint8_t r = mpuRegPtr_ & 0x7Fu;
        mpuRegPtr_ = static_cast<std::uint8_t>((r + 1u) & 0x7Fu);
        if (r == 0x75u) return 0x68u;
        if (r == 0x41u || r == 0x42u) {
            const std::int16_t rawT = static_cast<std::int16_t>(std::lround((imuTempC_ - 36.53) * 340.0));
            return (r == 0x41u) ? static_cast<std::uint8_t>((rawT >> 8) & 0xFFu)
                                : static_cast<std::uint8_t>(rawT & 0xFFu);
        }
        return mpuRegs_[r];
    }
    if (addr == 0x76u) {
        const std::uint8_t r = bmeRegPtr_++;
        if (r == 0xD0u) return 0x60u; // BME280 Chip ID
        if (r == 0xF3u) return 0x00u; // Status ready
        if (r == 0xFAu) return 0x80u; // Temp MSB (~25 C raw)
        if (r == 0xF7u) return 0x55u; // Press MSB (~1013 hPa raw)
        return 0x00u;
    }
    return 0xFFu;
}

void AvrCore::updateW25qCsState() {
    // Arduino Uno hardware SS = D10 = PB2 (bit 2 of PORTB)
    const std::uint8_t pinB = computePinRegister(REG_DDRB, REG_PORTB, extPinB_, drivenMaskB_);
    const bool csLowNow = (pinB & 0x04u) == 0;
    if (csLowNow && !w25qCsLow_) {
        w25qCmd_ = 0;
        w25qByteIdx_ = 0;
        w25qAddr_ = 0;
    } else if (!csLowNow && w25qCsLow_) {
        if (w25qCmd_ == 0x02u || w25qCmd_ == 0x20u) {
            w25qWel_ = false;
        }
        w25qCmd_ = 0;
        w25qByteIdx_ = 0;
    }
    w25qCsLow_ = csLowNow;
}

std::uint8_t AvrCore::readW25qByte(std::uint32_t addr24) const {
    auto it = w25qFlash_.find(addr24 & 0x00FFFFFFu);
    return (it == w25qFlash_.end()) ? 0xFFu : it->second;
}

std::uint8_t AvrCore::transferSpiSlave(std::uint8_t txByte) {
    if (spiLoopback_) return txByte;
    updateW25qCsState();
    if (!w25qCsLow_) return 0xFFu;

    if (w25qByteIdx_ == 0) {
        w25qCmd_ = txByte;
        w25qByteIdx_ = 1;
        if (w25qCmd_ == 0x06u) w25qWel_ = true;       // Write Enable
        else if (w25qCmd_ == 0x04u) w25qWel_ = false; // Write Disable
        return 0xFFu;
    }
    const std::uint32_t idx = w25qByteIdx_++;
    if (w25qCmd_ == 0x9Fu) { // JEDEC ID: Winbond W25Q128JV = EF 40 18
        if (idx == 1) return 0xEFu;
        if (idx == 2) return 0x40u;
        if (idx == 3) return 0x18u;
        return 0x00u;
    }
    if (w25qCmd_ == 0x05u) { // Read Status Register 1
        return w25qWel_ ? 0x02u : 0x00u;
    }
    if (w25qCmd_ == 0x03u || w25qCmd_ == 0x02u || w25qCmd_ == 0x20u) {
        if (idx == 1) { w25qAddr_ = static_cast<std::uint32_t>(txByte) << 16; return 0xFFu; }
        if (idx == 2) { w25qAddr_ |= static_cast<std::uint32_t>(txByte) << 8; return 0xFFu; }
        if (idx == 3) {
            w25qAddr_ |= static_cast<std::uint32_t>(txByte);
            if (w25qCmd_ == 0x20u && w25qWel_) { // Sector Erase 4 KB
                const std::uint32_t base = w25qAddr_ & 0x00FFF000u;
                for (auto it = w25qFlash_.lower_bound(base); it != w25qFlash_.end() && it->first < base + 4096u; ) {
                    it = w25qFlash_.erase(it);
                }
            }
            return 0xFFu;
        }
        if (w25qCmd_ == 0x03u) { // Sequential Read
            const std::uint8_t v = readW25qByte(w25qAddr_);
            w25qAddr_ = (w25qAddr_ + 1u) & 0x00FFFFFFu;
            return v;
        }
        if (w25qCmd_ == 0x02u && w25qWel_) { // Page Program (AND with existing flash bits, wrap within 256B page)
            const std::uint8_t cur = readW25qByte(w25qAddr_);
            w25qFlash_[w25qAddr_ & 0x00FFFFFFu] = static_cast<std::uint8_t>(cur & txByte);
            w25qAddr_ = (w25qAddr_ & 0x00FFFF00u) | ((w25qAddr_ + 1u) & 0xFFu);
            return 0xFFu;
        }
    }
    return 0xFFu;
}

void AvrCore::handleSpdrWrite(std::uint8_t value) {
    io[REG_SPSR - 0x20] &= static_cast<std::uint8_t>(~spsrClearOnData_);
    spsrClearOnData_ = 0;
    if (spiPendingCycles_ > 0) {
        io[REG_SPSR - 0x20] |= 0x40u; // WCOL: ignore the write; do not restart or advance the slave.
        return;
    }
    io[REG_SPDR - 0x20] = value;
    const std::uint8_t spcr = io[REG_SPCR - 0x20];
    if ((spcr & 0x50u) != 0x50u) return; // SPE and MSTR
    if (spiTxLog_.size() < 4096) spiTxLog_.push_back(value);
    ++spiTransferCount_;
    spiShiftRx_ = transferSpiSlave(value);
    const std::uint8_t spr = static_cast<std::uint8_t>(spcr & 0x03u);
    const bool spi2x = (io[REG_SPSR - 0x20] & 0x01u) != 0;
    static constexpr int kDiv[2][4] = {{4, 16, 64, 128}, {2, 8, 32, 64}};
    spiPendingCycles_ = 8 * kDiv[spi2x ? 1 : 0][spr];
}

void AvrCore::handleEecrWrite(std::uint8_t value) {
    const std::uint16_t addr = static_cast<std::uint16_t>(
        io[REG_EEARL - 0x20] | (static_cast<std::uint16_t>(io[REG_EEARH - 0x20] & 0x03u) << 8));
    const bool hadEempeWindow = (eempeWindowCycles_ > 0);
    // Bit 2 = EEMPE opens 4-cycle master write window (must be written BEFORE EEPE)
    if ((value & 0x04u) != 0 && (value & 0x02u) == 0) {
        eempeWindowCycles_ = 5;
    }
    // Bit 1 = EEPE triggers write ONLY if EEMPE window was opened in a prior instruction
    std::uint8_t stored = static_cast<std::uint8_t>(value & 0x3Fu);
    if ((value & 0x02u) != 0 && hadEempeWindow && eepeBusyCycles_ == 0) {
        const std::uint8_t eepm = static_cast<std::uint8_t>((value >> 4) & 0x03u);
        const std::uint8_t data = io[REG_EEDR - 0x20];
        if (eepm == 0x00u) eeprom_[addr & 0x03FFu] = data;                        // Erase + Write
        else if (eepm == 0x01u) eeprom_[addr & 0x03FFu] = 0xFFu;                  // Erase only
        else if (eepm == 0x02u) eeprom_[addr & 0x03FFu] &= data;                  // Write only
        ++eepromWriteCount_;
        eepeBusyCycles_ = 32;
        eempeWindowCycles_ = 0;
        stored = static_cast<std::uint8_t>((stored | 0x02u) & ~0x04u);
    } else if (eepeBusyCycles_ > 0) {
        stored |= 0x02u;
    } else {
        stored &= static_cast<std::uint8_t>(~0x02u);
    }
    // Bit 0 = EERE performs immediate read into EEDR (clears EERE immediately)
    if ((value & 0x01u) != 0 && eepeBusyCycles_ == 0) {
        io[REG_EEDR - 0x20] = eeprom_[addr & 0x03FFu];
        stored &= static_cast<std::uint8_t>(~0x01u);
    }
    io[REG_EECR - 0x20] = stored;
}

bool AvrCore::saveEepromToFile(const std::filesystem::path& path) const {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(eeprom_.data()), static_cast<std::streamsize>(eeprom_.size()));
    return ofs.good();
}

bool AvrCore::loadEepromFromFile(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::array<std::uint8_t, kEepromBytes> buf{};
    buf.fill(0xFFu);
    ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (ifs.gcount() <= 0) return false;
    eeprom_ = buf;
    return true;
}

void AvrCore::updatePinInterruptFlags() {
    const std::uint8_t curB = computePinRegister(REG_DDRB, REG_PORTB, extPinB_, drivenMaskB_);
    const std::uint8_t curC = computePinRegister(REG_DDRC, REG_PORTC, extPinC_, drivenMaskC_);
    const std::uint8_t curD = computePinRegister(REG_DDRD, REG_PORTD, extPinD_, drivenMaskD_);

    const std::uint8_t chgB = static_cast<std::uint8_t>(curB ^ prevSamplePinB_);
    const std::uint8_t chgC = static_cast<std::uint8_t>(curC ^ prevSamplePinC_);
    const std::uint8_t chgD = static_cast<std::uint8_t>(curD ^ prevSamplePinD_);

    // Pin-Change Interrupt Flags PCIFR (PCIF0..PCIF2)
    if ((chgB & io[REG_PCMSK0 - 0x20]) != 0) io[REG_PCIFR - 0x20] |= 0x01u;
    if ((chgC & io[REG_PCMSK1 - 0x20]) != 0) io[REG_PCIFR - 0x20] |= 0x02u;
    if ((chgD & io[REG_PCMSK2 - 0x20]) != 0) io[REG_PCIFR - 0x20] |= 0x04u;

    // External Interrupts INT0 (PD2) & INT1 (PD3) via EICRA
    const std::uint8_t eicra = io[REG_EICRA - 0x20];
    auto checkExt = [&](int bitIdx, std::uint8_t isc, std::uint8_t flagMask) {
        const bool prevH = (prevSamplePinD_ & (1u << bitIdx)) != 0;
        const bool curH  = (curD & (1u << bitIdx)) != 0;
        bool trig = false;
        if (isc == 0x00u) trig = !curH;              // LOW level
        else if (isc == 0x01u) trig = (prevH != curH); // ANY edge
        else if (isc == 0x02u) trig = (prevH && !curH); // FALLING edge
        else if (isc == 0x03u) trig = (!prevH && curH); // RISING edge
        if (trig) io[REG_EIFR - 0x20] |= flagMask;
    };
    checkExt(2, static_cast<std::uint8_t>(eicra & 0x03u), 0x01u);        // INT0 = PD2
    checkExt(3, static_cast<std::uint8_t>((eicra >> 2) & 0x03u), 0x02u); // INT1 = PD3

    // Timer1 Input Capture ICP1 on PB0 (Arduino D8) when ACIC == 0
    if ((io[REG_ACSR - 0x20] & 0x04u) == 0) {
        const bool curIcp1 = (curB & 0x01u) != 0;
        const bool wantRising = (io[REG_TCCR1B - 0x20] & 0x40u) != 0; // TCCR1B.ICES1
        if ((wantRising && !prevIcp1High_ && curIcp1) || (!wantRising && prevIcp1High_ && !curIcp1)) {
            latchTimer1InputCapture();
        }
        prevIcp1High_ = curIcp1;
    }

    // Refresh Analog Comparator when D6/D7 pins change
    if (!hasExplicitAin_) updateAnalogComparator();

    prevSamplePinB_ = curB;
    prevSamplePinC_ = curC;
    prevSamplePinD_ = curD;
}

void AvrCore::feedPcf8574LcdByte(std::uint8_t b) {
    // PCF8574 I2C LCD backpack mapping (LiquidCrystal_I2C standard):
    // bit0=RS, bit1=RW, bit2=EN, bit3=Backlight, bits4..7=D4..D7
    const bool rs = (b & 0x01u) != 0;
    const bool rw = (b & 0x02u) != 0;
    const bool en = (b & 0x04u) != 0;
    lcdBacklight_ = (b & 0x08u) != 0;
    const std::uint8_t nibble = static_cast<std::uint8_t>(b & 0xF0u);

    // Latch nibble on falling edge of EN (1 -> 0) when writing (RW == 0)
    if (lcdPrevEn_ && !en && !rw) {
        if (!lcdFourBitMode_) {
            if (!rs && nibble == 0x20u) {
                lcdFourBitMode_ = true;
                lcdExpectLowNibble_ = false;
            }
        } else {
            if (!lcdExpectLowNibble_) {
                lcdHighNibble_ = nibble;
                lcdExpectLowNibble_ = true;
            } else {
                const std::uint8_t full = static_cast<std::uint8_t>(lcdHighNibble_ | (nibble >> 4));
                lcdExpectLowNibble_ = false;
                executeHd44780Byte(rs, full);
            }
        }
    }
    lcdPrevEn_ = en;
}

void AvrCore::executeHd44780Byte(bool isData, std::uint8_t byte) {
    if (!isData) {
        if (byte == 0x01u) { // Clear Display
            lcdLine0_.assign(16, ' ');
            lcdLine1_.assign(16, ' ');
            lcdCursorRow_ = 0;
            lcdCursorCol_ = 0;
        } else if (byte == 0x02u) { // Return Home
            lcdCursorRow_ = 0;
            lcdCursorCol_ = 0;
        } else if ((byte & 0x80u) != 0) { // Set DDRAM address
            const std::uint8_t addr = static_cast<std::uint8_t>(byte & 0x7Fu);
            if (addr >= 0x40u) {
                lcdCursorRow_ = 1;
                lcdCursorCol_ = static_cast<int>(addr - 0x40u);
            } else {
                lcdCursorRow_ = 0;
                lcdCursorCol_ = static_cast<int>(addr);
            }
        }
        return;
    }

    // Write printable character to DDRAM (16x2 display)
    const char ch = (byte >= 0x20u && byte <= 0x7Eu) ? static_cast<char>(byte) : ' ';
    if (lcdCursorCol_ >= 0 && lcdCursorCol_ < 16) {
        if (lcdCursorRow_ == 0) lcdLine0_[static_cast<std::size_t>(lcdCursorCol_)] = ch;
        else if (lcdCursorRow_ == 1) lcdLine1_[static_cast<std::size_t>(lcdCursorCol_)] = ch;
    }
    ++lcdCursorCol_;
}

void AvrCore::serviceInterrupts() {
    if (!getFlag(SREG_I)) return;

    auto dispatch = [this](std::uint16_t vecWord) -> bool {
        if (vecWord >= kFlashWords || flash[vecWord] == 0x0000u) return false;
        pushByte(static_cast<std::uint8_t>(pc & 0xFFu));
        pushByte(static_cast<std::uint8_t>((pc >> 8) & 0xFFu));
        setFlag(SREG_I, false);
        sleeping_ = false; // Any serviced interrupt wakes CPU from SLEEP
        pc = vecWord;
        totalCycles += 4;
        ++interruptCount_;
        return true;
    };

    // Highest priority: External Interrupts INT0 / INT1 & Pin-Change PCINT0..2
    const std::uint8_t eimsk = io[REG_EIMSK - 0x20];
    const std::uint8_t eifr = io[REG_EIFR - 0x20];
    if ((eimsk & 0x01u) && (eifr & 0x01u)) {
        if (dispatch(VEC_INT0)) { io[REG_EIFR - 0x20] &= static_cast<std::uint8_t>(~0x01u); ++extIntTriggerCount_; return; }
    }
    if ((eimsk & 0x02u) && (eifr & 0x02u)) {
        if (dispatch(VEC_INT1)) { io[REG_EIFR - 0x20] &= static_cast<std::uint8_t>(~0x02u); ++extIntTriggerCount_; return; }
    }

    const std::uint8_t pcicr = io[REG_PCICR - 0x20];
    const std::uint8_t pcifr = io[REG_PCIFR - 0x20];
    if ((pcicr & 0x01u) && (pcifr & 0x01u)) {
        if (dispatch(VEC_PCINT0)) { io[REG_PCIFR - 0x20] &= static_cast<std::uint8_t>(~0x01u); ++pcintTriggerCount_; return; }
    }
    if ((pcicr & 0x02u) && (pcifr & 0x02u)) {
        if (dispatch(VEC_PCINT1)) { io[REG_PCIFR - 0x20] &= static_cast<std::uint8_t>(~0x02u); ++pcintTriggerCount_; return; }
    }
    if ((pcicr & 0x04u) && (pcifr & 0x04u)) {
        if (dispatch(VEC_PCINT2)) { io[REG_PCIFR - 0x20] &= static_cast<std::uint8_t>(~0x04u); ++pcintTriggerCount_; return; }
    }

    // Watchdog Timer Interrupt (WDT)
    const std::uint8_t wdtcsr = io[REG_WDTCSR - 0x20];
    if ((wdtcsr & 0xC0u) == 0xC0u) { // WDIF | WDIE
        if (dispatch(VEC_WDT)) {
            io[REG_WDTCSR - 0x20] &= static_cast<std::uint8_t>(~0x80u);
            if (wdtcsr & 0x08u) {
                // Interrupt + System Reset mode: clear WDIE on ISR entry so next timeout resets MCU
                io[REG_WDTCSR - 0x20] &= static_cast<std::uint8_t>(~0x40u);
            }
            ++wdtInterruptCount_;
            return;
        }
    }

    const std::uint8_t timsk1 = io[REG_TIMSK1 - 0x20];
    const std::uint8_t tifr1 = io[REG_TIFR1 - 0x20];
    if ((timsk1 & 0x20u) && (tifr1 & 0x20u)) {
        if (dispatch(VEC_TIMER1_CAPT)) { io[REG_TIFR1 - 0x20] &= static_cast<std::uint8_t>(~0x20u); return; }
    }
    if ((timsk1 & 0x02u) && (tifr1 & 0x02u)) {
        if (dispatch(VEC_TIMER1_COMPA)) { io[REG_TIFR1 - 0x20] &= static_cast<std::uint8_t>(~0x02u); return; }
    }
    if ((timsk1 & 0x04u) && (tifr1 & 0x04u)) {
        if (dispatch(VEC_TIMER1_COMPB)) { io[REG_TIFR1 - 0x20] &= static_cast<std::uint8_t>(~0x04u); return; }
    }
    if ((timsk1 & 0x01u) && (tifr1 & 0x01u)) {
        if (dispatch(VEC_TIMER1_OVF)) { io[REG_TIFR1 - 0x20] &= static_cast<std::uint8_t>(~0x01u); return; }
    }

    const std::uint8_t timsk0 = io[REG_TIMSK0 - 0x20];
    const std::uint8_t tifr0 = io[REG_TIFR0 - 0x20];
    if ((timsk0 & 0x01u) && (tifr0 & 0x01u)) {
        if (dispatch(VEC_TIMER0_OVF)) { io[REG_TIFR0 - 0x20] &= static_cast<std::uint8_t>(~0x01u); return; }
    }

    // Hardware SPI Serial Transfer Complete (SPI_STC)
    if ((io[REG_SPCR - 0x20] & 0x80u) && (io[REG_SPSR - 0x20] & 0x80u)) {
        if (dispatch(VEC_SPI_STC)) { io[REG_SPSR - 0x20] &= static_cast<std::uint8_t>(~0x80u); spsrClearOnData_ &= 0x40u; return; }
    }

    const std::uint8_t ucsr0b = io[REG_UCSR0B - 0x20];
    const std::uint8_t ucsr0a = io[REG_UCSR0A - 0x20] | 0x20u;
    if ((ucsr0b & 0x20u) && (ucsr0a & 0x20u)) {
        if (dispatch(VEC_USART_UDRE)) return;
    }

    // Hardware EEPROM Ready (EE_READY)
    const std::uint8_t eecr = io[REG_EECR - 0x20];
    if ((eecr & 0x08u) && ((eecr & 0x02u) == 0)) {
        if (dispatch(VEC_EE_READY)) return;
    }

    // Analog Comparator Interrupt (ANALOG_COMP)
    const std::uint8_t acsr = io[REG_ACSR - 0x20];
    if ((acsr & 0x18u) == 0x18u) { // ACI | ACIE
        if (dispatch(VEC_ANALOG_COMP)) {
            io[REG_ACSR - 0x20] &= static_cast<std::uint8_t>(~0x10u);
            ++analogCompTriggerCount_;
            return;
        }
    }

    const std::uint8_t twcr = io[REG_TWCR - 0x20];
    if ((twcr & 0x85u) == 0x85u && (twcr & 0x01u)) { // TWINT | TWEN | TWIE
        if (dispatch(VEC_TWI)) return;
    }
}

bool AvrCore::isTwoWordInstruction(std::uint16_t opcode) {
    return ((opcode & 0xFE0Fu) == 0x9000u) || // LDS
           ((opcode & 0xFE0Fu) == 0x9200u) || // STS
           ((opcode & 0xFE0Eu) == 0x940Cu) || // JMP
           ((opcode & 0xFE0Eu) == 0x940Eu);   // CALL
}

void AvrCore::pushByte(std::uint8_t v) {
    writeData(sp, v);
    sp = static_cast<std::uint16_t>(sp - 1);
    io[REG_SPL - 0x20] = static_cast<std::uint8_t>(sp & 0xFFu);
    io[REG_SPH - 0x20] = static_cast<std::uint8_t>((sp >> 8) & 0x0Fu);
}

std::uint8_t AvrCore::popByte() {
    sp = static_cast<std::uint16_t>(sp + 1);
    io[REG_SPL - 0x20] = static_cast<std::uint8_t>(sp & 0xFFu);
    io[REG_SPH - 0x20] = static_cast<std::uint8_t>((sp >> 8) & 0x0Fu);
    return readData(sp);
}

std::uint16_t AvrCore::getRegPair(int lowReg) const {
    return static_cast<std::uint16_t>(regs[static_cast<std::size_t>(lowReg)] |
                                      (static_cast<std::uint16_t>(regs[static_cast<std::size_t>(lowReg + 1)]) << 8));
}

void AvrCore::setRegPair(int lowReg, std::uint16_t value) {
    regs[static_cast<std::size_t>(lowReg)] = static_cast<std::uint8_t>(value & 0xFFu);
    regs[static_cast<std::size_t>(lowReg + 1)] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
}

void AvrCore::setFlag(std::uint8_t mask, bool cond) {
    if (cond) sreg |= mask;
    else sreg &= static_cast<std::uint8_t>(~mask);
    io[REG_SREG - 0x20] = sreg;
}

bool AvrCore::getFlag(std::uint8_t mask) const {
    return (sreg & mask) != 0;
}

int AvrCore::stepInstruction() {
    if (halted) return 1;
    if (sleeping_) {
        totalCycles += 1;
        ++sleepCycleCount_;
        advanceTimers(1);
        const auto beforeIrq = totalCycles;
        serviceInterrupts();
        const auto entryCycles = static_cast<int>(totalCycles - beforeIrq);
        if (entryCycles > 0) advanceTimers(entryCycles);
        return 1 + entryCycles;
    }

    const std::uint16_t op = flash[pc & 0x3FFFu];
    pc = static_cast<std::uint16_t>((pc + 1u) & 0x3FFFu);

    auto readDataExec = [this](std::uint16_t addr) -> std::uint8_t {
        const std::uint8_t val = readData(addr);
        if (addr == REG_UDR0 && !uartRx_.empty()) {
            uartRx_.erase(uartRx_.begin());
        } else if (addr == REG_SPSR) {
            spsrClearOnData_ = static_cast<std::uint8_t>(val & 0xC0u);
        } else if (addr == REG_SPDR) {
            io[REG_SPSR - 0x20] &= static_cast<std::uint8_t>(~spsrClearOnData_);
            spsrClearOnData_ = 0;
        }
        return val;
    };

    auto updateAddFlags = [this](std::uint8_t a, std::uint8_t b, std::uint8_t carryIn) -> std::uint8_t {
        const std::uint16_t res16 = static_cast<std::uint16_t>(a) + b + carryIn;
        const std::uint8_t r = static_cast<std::uint8_t>(res16 & 0xFFu);
        const bool a3 = (a & 0x08u) != 0, b3 = (b & 0x08u) != 0, r3 = (r & 0x08u) != 0;
        const bool a7 = (a & 0x80u) != 0, b7 = (b & 0x80u) != 0, r7 = (r & 0x80u) != 0;
        const bool H = (a3 && b3) || (b3 && !r3) || (!r3 && a3);
        const bool V = (a7 && b7 && !r7) || (!a7 && !b7 && r7);
        const bool N = r7;
        const bool S = N ^ V;
        const bool Z = (r == 0);
        const bool C = (res16 > 0xFFu);
        setFlag(SREG_H, H);
        setFlag(SREG_V, V);
        setFlag(SREG_N, N);
        setFlag(SREG_S, S);
        setFlag(SREG_Z, Z);
        setFlag(SREG_C, C);
        return r;
    };

    auto updateSubFlags = [this](std::uint8_t a, std::uint8_t b, std::uint8_t carryIn, bool withCarry) -> std::uint8_t {
        const int diff = static_cast<int>(a) - static_cast<int>(b) - static_cast<int>(carryIn);
        const std::uint8_t r = static_cast<std::uint8_t>(diff & 0xFF);
        const bool a3 = (a & 0x08u) != 0, b3 = (b & 0x08u) != 0, r3 = (r & 0x08u) != 0;
        const bool a7 = (a & 0x80u) != 0, b7 = (b & 0x80u) != 0, r7 = (r & 0x80u) != 0;
        const bool H = (!a3 && b3) || (b3 && r3) || (r3 && !a3);
        const bool V = (a7 && !b7 && !r7) || (!a7 && b7 && r7);
        const bool N = r7;
        const bool S = N ^ V;
        const bool C = (diff < 0);
        setFlag(SREG_H, H);
        setFlag(SREG_V, V);
        setFlag(SREG_N, N);
        setFlag(SREG_S, S);
        if (withCarry) {
            if (r != 0) setFlag(SREG_Z, false); // Z unchanged when r == 0 for SBC/SBCI/CPC
        } else {
            setFlag(SREG_Z, r == 0);
        }
        setFlag(SREG_C, C);
        return r;
    };

    auto updateLogicFlags = [this](std::uint8_t r) {
        const bool N = (r & 0x80u) != 0;
        setFlag(SREG_V, false);
        setFlag(SREG_N, N);
        setFlag(SREG_S, N);
        setFlag(SREG_Z, r == 0);
    };

    auto doSkip = [this]() -> int {
        const std::uint16_t nextOp = flash[pc & 0x3FFFu];
        if (isTwoWordInstruction(nextOp)) {
            pc = static_cast<std::uint16_t>((pc + 2u) & 0x3FFFu);
            return 3;
        }
        pc = static_cast<std::uint16_t>((pc + 1u) & 0x3FFFu);
        return 2;
    };

    int cycles = 1;
    const std::uint16_t top4 = static_cast<std::uint16_t>(op & 0xF000u);

    switch (top4) {
        case 0x0000: {
            if (op == 0x0000u) {
                // NOP
                cycles = 1;
            } else if ((op & 0xFF00u) == 0x0100u) {
                // MOVW Rd, Rr
                const int d = ((op >> 4) & 0x0Fu) * 2;
                const int r = (op & 0x0Fu) * 2;
                regs[static_cast<std::size_t>(d)] = regs[static_cast<std::size_t>(r)];
                regs[static_cast<std::size_t>(d + 1)] = regs[static_cast<std::size_t>(r + 1)];
                cycles = 1;
            } else if ((op & 0xFF00u) == 0x0200u) {
                // MULS Rd, Rr (R16..R31)
                const int d = 16 + ((op >> 4) & 0x0Fu);
                const int r = 16 + (op & 0x0Fu);
                const std::int16_t prod = static_cast<std::int16_t>(
                    static_cast<std::int8_t>(regs[static_cast<std::size_t>(d)]) *
                    static_cast<std::int8_t>(regs[static_cast<std::size_t>(r)]));
                const std::uint16_t u = static_cast<std::uint16_t>(prod);
                regs[0] = static_cast<std::uint8_t>(u & 0xFFu);
                regs[1] = static_cast<std::uint8_t>((u >> 8) & 0xFFu);
                setFlag(SREG_C, (u & 0x8000u) != 0);
                setFlag(SREG_Z, u == 0);
                cycles = 2;
            } else if ((op & 0xFF00u) == 0x0300u) {
                // MULSU / FMUL / FMULS / FMULSU (R16..R23)
                const int d = 16 + ((op >> 4) & 0x07u);
                const int r = 16 + (op & 0x07u);
                const std::uint16_t mode = static_cast<std::uint16_t>(op & 0x0088u);
                std::uint16_t u = 0;
                bool cFlag = false;
                if (mode == 0x0000u) { // MULSU
                    const std::int16_t p = static_cast<std::int16_t>(
                        static_cast<std::int8_t>(regs[static_cast<std::size_t>(d)]) *
                        static_cast<std::uint16_t>(regs[static_cast<std::size_t>(r)]));
                    u = static_cast<std::uint16_t>(p);
                    cFlag = (u & 0x8000u) != 0;
                } else if (mode == 0x0008u) { // FMUL
                    const std::uint16_t p = static_cast<std::uint16_t>(regs[static_cast<std::size_t>(d)]) *
                                            static_cast<std::uint16_t>(regs[static_cast<std::size_t>(r)]);
                    cFlag = (p & 0x8000u) != 0;
                    u = static_cast<std::uint16_t>(p << 1);
                } else if (mode == 0x0080u) { // FMULS
                    const std::uint16_t p = static_cast<std::uint16_t>(
                        static_cast<std::int8_t>(regs[static_cast<std::size_t>(d)]) *
                        static_cast<std::int8_t>(regs[static_cast<std::size_t>(r)]));
                    cFlag = (p & 0x8000u) != 0;
                    u = static_cast<std::uint16_t>(p << 1);
                } else { // FMULSU
                    const std::uint16_t p = static_cast<std::uint16_t>(
                        static_cast<std::int8_t>(regs[static_cast<std::size_t>(d)]) *
                        static_cast<std::uint16_t>(regs[static_cast<std::size_t>(r)]));
                    cFlag = (p & 0x8000u) != 0;
                    u = static_cast<std::uint16_t>(p << 1);
                }
                regs[0] = static_cast<std::uint8_t>(u & 0xFFu);
                regs[1] = static_cast<std::uint8_t>((u >> 8) & 0xFFu);
                setFlag(SREG_C, cFlag);
                setFlag(SREG_Z, u == 0);
                cycles = 2;
            } else {
                const int d = (op >> 4) & 0x1Fu;
                const int r = ((op >> 5) & 0x10u) | (op & 0x0Fu);
                const std::uint16_t sub = static_cast<std::uint16_t>(op & 0xFC00u);
                if (sub == 0x0400u) {
                    // CPC Rd, Rr
                    (void)updateSubFlags(regs[static_cast<std::size_t>(d)], regs[static_cast<std::size_t>(r)],
                                         getFlag(SREG_C) ? 1 : 0, true);
                } else if (sub == 0x0800u) {
                    // SBC Rd, Rr
                    regs[static_cast<std::size_t>(d)] =
                        updateSubFlags(regs[static_cast<std::size_t>(d)], regs[static_cast<std::size_t>(r)],
                                       getFlag(SREG_C) ? 1 : 0, true);
                } else if (sub == 0x0C00u) {
                    // ADD Rd, Rr (and LSL Rd when d == r)
                    regs[static_cast<std::size_t>(d)] =
                        updateAddFlags(regs[static_cast<std::size_t>(d)], regs[static_cast<std::size_t>(r)], 0);
                }
                cycles = 1;
            }
            break;
        }
        case 0x1000: {
            const int d = (op >> 4) & 0x1Fu;
            const int r = ((op >> 5) & 0x10u) | (op & 0x0Fu);
            const std::uint16_t sub = static_cast<std::uint16_t>(op & 0xFC00u);
            if (sub == 0x1000u) {
                // CPSE Rd, Rr
                if (regs[static_cast<std::size_t>(d)] == regs[static_cast<std::size_t>(r)]) {
                    cycles = doSkip();
                }
            } else if (sub == 0x1400u) {
                // CP Rd, Rr
                (void)updateSubFlags(regs[static_cast<std::size_t>(d)], regs[static_cast<std::size_t>(r)], 0, false);
            } else if (sub == 0x1800u) {
                // SUB Rd, Rr
                regs[static_cast<std::size_t>(d)] =
                    updateSubFlags(regs[static_cast<std::size_t>(d)], regs[static_cast<std::size_t>(r)], 0, false);
            } else if (sub == 0x1C00u) {
                // ADC Rd, Rr (and ROL Rd when d == r)
                regs[static_cast<std::size_t>(d)] =
                    updateAddFlags(regs[static_cast<std::size_t>(d)], regs[static_cast<std::size_t>(r)],
                                   getFlag(SREG_C) ? 1 : 0);
            }
            break;
        }
        case 0x2000: {
            const int d = (op >> 4) & 0x1Fu;
            const int r = ((op >> 5) & 0x10u) | (op & 0x0Fu);
            const std::uint16_t sub = static_cast<std::uint16_t>(op & 0xFC00u);
            if (sub == 0x2000u) {
                // AND Rd, Rr (TST when d == r)
                regs[static_cast<std::size_t>(d)] &= regs[static_cast<std::size_t>(r)];
                updateLogicFlags(regs[static_cast<std::size_t>(d)]);
            } else if (sub == 0x2400u) {
                // EOR Rd, Rr (CLR when d == r)
                regs[static_cast<std::size_t>(d)] ^= regs[static_cast<std::size_t>(r)];
                updateLogicFlags(regs[static_cast<std::size_t>(d)]);
            } else if (sub == 0x2800u) {
                // OR Rd, Rr
                regs[static_cast<std::size_t>(d)] |= regs[static_cast<std::size_t>(r)];
                updateLogicFlags(regs[static_cast<std::size_t>(d)]);
            } else if (sub == 0x2C00u) {
                // MOV Rd, Rr
                regs[static_cast<std::size_t>(d)] = regs[static_cast<std::size_t>(r)];
            }
            break;
        }
        case 0x3000: { // CPI Rd, K
            const int d = 16 + ((op >> 4) & 0x0Fu);
            const std::uint8_t k = static_cast<std::uint8_t>(((op >> 4) & 0xF0u) | (op & 0x0Fu));
            (void)updateSubFlags(regs[static_cast<std::size_t>(d)], k, 0, false);
            break;
        }
        case 0x4000: { // SBCI Rd, K
            const int d = 16 + ((op >> 4) & 0x0Fu);
            const std::uint8_t k = static_cast<std::uint8_t>(((op >> 4) & 0xF0u) | (op & 0x0Fu));
            regs[static_cast<std::size_t>(d)] =
                updateSubFlags(regs[static_cast<std::size_t>(d)], k, getFlag(SREG_C) ? 1 : 0, true);
            break;
        }
        case 0x5000: { // SUBI Rd, K
            const int d = 16 + ((op >> 4) & 0x0Fu);
            const std::uint8_t k = static_cast<std::uint8_t>(((op >> 4) & 0xF0u) | (op & 0x0Fu));
            regs[static_cast<std::size_t>(d)] = updateSubFlags(regs[static_cast<std::size_t>(d)], k, 0, false);
            break;
        }
        case 0x6000: { // ORI / SBR Rd, K
            const int d = 16 + ((op >> 4) & 0x0Fu);
            const std::uint8_t k = static_cast<std::uint8_t>(((op >> 4) & 0xF0u) | (op & 0x0Fu));
            regs[static_cast<std::size_t>(d)] |= k;
            updateLogicFlags(regs[static_cast<std::size_t>(d)]);
            break;
        }
        case 0x7000: { // ANDI / CBR Rd, K
            const int d = 16 + ((op >> 4) & 0x0Fu);
            const std::uint8_t k = static_cast<std::uint8_t>(((op >> 4) & 0xF0u) | (op & 0x0Fu));
            regs[static_cast<std::size_t>(d)] &= k;
            updateLogicFlags(regs[static_cast<std::size_t>(d)]);
            break;
        }
        case 0x8000:
        case 0xA000: { // LDD/STD (and LD/ST when q == 0) with Y (bit 3 = 1) or Z (bit 3 = 0)
            const std::uint16_t q = static_cast<std::uint16_t>(
                ((op & 0x2000u) >> 8) | ((op & 0x0C00u) >> 7) | (op & 0x0007u));
            const int reg = (op >> 4) & 0x1Fu;
            const bool isStore = (op & 0x0200u) != 0;
            const bool isY = (op & 0x0008u) != 0;
            const std::uint16_t base = getRegPair(isY ? 28 : 30);
            const std::uint16_t addr = static_cast<std::uint16_t>(base + q);
            if (isStore) {
                writeData(addr, regs[static_cast<std::size_t>(reg)]);
            } else {
                regs[static_cast<std::size_t>(reg)] = readDataExec(addr);
            }
            cycles = 2;
            break;
        }
        case 0x9000: {
            if ((op & 0xFE00u) == 0x9000u) {
                const int d = (op >> 4) & 0x1Fu;
                switch (op & 0x000Fu) {
                    case 0x0: { // LDS Rd, k
                        const std::uint16_t k = flash[pc & 0x3FFFu];
                        pc = static_cast<std::uint16_t>((pc + 1u) & 0x3FFFu);
                        regs[static_cast<std::size_t>(d)] = readDataExec(k);
                        cycles = 2;
                        break;
                    }
                    case 0x1: { // LD Rd, Z+
                        const std::uint16_t z = getRegPair(30);
                        regs[static_cast<std::size_t>(d)] = readDataExec(z);
                        setRegPair(30, static_cast<std::uint16_t>(z + 1u));
                        cycles = 2;
                        break;
                    }
                    case 0x2: { // LD Rd, -Z
                        const std::uint16_t z = static_cast<std::uint16_t>(getRegPair(30) - 1u);
                        setRegPair(30, z);
                        regs[static_cast<std::size_t>(d)] = readDataExec(z);
                        cycles = 2;
                        break;
                    }
                    case 0x4: // LPM Rd, Z
                    case 0x6: { // ELPM Rd, Z
                        const std::uint16_t z = getRegPair(30);
                        const std::uint16_t w = flash[(z >> 1) & 0x3FFFu];
                        regs[static_cast<std::size_t>(d)] = static_cast<std::uint8_t>((z & 1u) ? (w >> 8) : (w & 0xFFu));
                        cycles = 3;
                        break;
                    }
                    case 0x5: // LPM Rd, Z+
                    case 0x7: { // ELPM Rd, Z+
                        const std::uint16_t z = getRegPair(30);
                        const std::uint16_t w = flash[(z >> 1) & 0x3FFFu];
                        regs[static_cast<std::size_t>(d)] = static_cast<std::uint8_t>((z & 1u) ? (w >> 8) : (w & 0xFFu));
                        setRegPair(30, static_cast<std::uint16_t>(z + 1u));
                        cycles = 3;
                        break;
                    }
                    case 0x9: { // LD Rd, Y+
                        const std::uint16_t y = getRegPair(28);
                        regs[static_cast<std::size_t>(d)] = readDataExec(y);
                        setRegPair(28, static_cast<std::uint16_t>(y + 1u));
                        cycles = 2;
                        break;
                    }
                    case 0xA: { // LD Rd, -Y
                        const std::uint16_t y = static_cast<std::uint16_t>(getRegPair(28) - 1u);
                        setRegPair(28, y);
                        regs[static_cast<std::size_t>(d)] = readDataExec(y);
                        cycles = 2;
                        break;
                    }
                    case 0xC: { // LD Rd, X
                        regs[static_cast<std::size_t>(d)] = readDataExec(getRegPair(26));
                        cycles = 2;
                        break;
                    }
                    case 0xD: { // LD Rd, X+
                        const std::uint16_t x = getRegPair(26);
                        regs[static_cast<std::size_t>(d)] = readDataExec(x);
                        setRegPair(26, static_cast<std::uint16_t>(x + 1u));
                        cycles = 2;
                        break;
                    }
                    case 0xE: { // LD Rd, -X
                        const std::uint16_t x = static_cast<std::uint16_t>(getRegPair(26) - 1u);
                        setRegPair(26, x);
                        regs[static_cast<std::size_t>(d)] = readDataExec(x);
                        cycles = 2;
                        break;
                    }
                    case 0xF: { // POP Rd
                        regs[static_cast<std::size_t>(d)] = popByte();
                        cycles = 2;
                        break;
                    }
                    default:
                        cycles = 1;
                        break;
                }
            } else if ((op & 0xFE00u) == 0x9200u) {
                const int r = (op >> 4) & 0x1Fu;
                switch (op & 0x000Fu) {
                    case 0x0: { // STS k, Rr
                        const std::uint16_t k = flash[pc & 0x3FFFu];
                        pc = static_cast<std::uint16_t>((pc + 1u) & 0x3FFFu);
                        writeData(k, regs[static_cast<std::size_t>(r)]);
                        cycles = 2;
                        break;
                    }
                    case 0x1: { // ST Z+, Rr
                        const std::uint16_t z = getRegPair(30);
                        writeData(z, regs[static_cast<std::size_t>(r)]);
                        setRegPair(30, static_cast<std::uint16_t>(z + 1u));
                        cycles = 2;
                        break;
                    }
                    case 0x2: { // ST -Z, Rr
                        const std::uint16_t z = static_cast<std::uint16_t>(getRegPair(30) - 1u);
                        setRegPair(30, z);
                        writeData(z, regs[static_cast<std::size_t>(r)]);
                        cycles = 2;
                        break;
                    }
                    case 0x9: { // ST Y+, Rr
                        const std::uint16_t y = getRegPair(28);
                        writeData(y, regs[static_cast<std::size_t>(r)]);
                        setRegPair(28, static_cast<std::uint16_t>(y + 1u));
                        cycles = 2;
                        break;
                    }
                    case 0xA: { // ST -Y, Rr
                        const std::uint16_t y = static_cast<std::uint16_t>(getRegPair(28) - 1u);
                        setRegPair(28, y);
                        writeData(y, regs[static_cast<std::size_t>(r)]);
                        cycles = 2;
                        break;
                    }
                    case 0xC: { // ST X, Rr
                        writeData(getRegPair(26), regs[static_cast<std::size_t>(r)]);
                        cycles = 2;
                        break;
                    }
                    case 0xD: { // ST X+, Rr
                        const std::uint16_t x = getRegPair(26);
                        writeData(x, regs[static_cast<std::size_t>(r)]);
                        setRegPair(26, static_cast<std::uint16_t>(x + 1u));
                        cycles = 2;
                        break;
                    }
                    case 0xE: { // ST -X, Rr
                        const std::uint16_t x = static_cast<std::uint16_t>(getRegPair(26) - 1u);
                        setRegPair(26, x);
                        writeData(x, regs[static_cast<std::size_t>(r)]);
                        cycles = 2;
                        break;
                    }
                    case 0xF: { // PUSH Rr
                        pushByte(regs[static_cast<std::size_t>(r)]);
                        cycles = 2;
                        break;
                    }
                    default:
                        cycles = 1;
                        break;
                }
            } else if ((op & 0xFE00u) == 0x9400u) {
                if ((op & 0xFE0Eu) == 0x940Cu) {
                    // JMP k (32-bit)
                    const std::uint16_t low = flash[pc & 0x3FFFu];
                    const std::uint32_t k = (static_cast<std::uint32_t>((op >> 4) & 0x1Fu) << 17) |
                                            (static_cast<std::uint32_t>(op & 0x01u) << 16) | low;
                    pc = static_cast<std::uint16_t>(k & 0x3FFFu);
                    cycles = 3;
                } else if ((op & 0xFE0Eu) == 0x940Eu) {
                    // CALL k (32-bit)
                    const std::uint16_t low = flash[pc & 0x3FFFu];
                    pc = static_cast<std::uint16_t>((pc + 1u) & 0x3FFFu);
                    pushByte(static_cast<std::uint8_t>(pc & 0xFFu));
                    pushByte(static_cast<std::uint8_t>((pc >> 8) & 0xFFu));
                    const std::uint32_t k = (static_cast<std::uint32_t>((op >> 4) & 0x1Fu) << 17) |
                                            (static_cast<std::uint32_t>(op & 0x01u) << 16) | low;
                    pc = static_cast<std::uint16_t>(k & 0x3FFFu);
                    cycles = 4;
                } else if (op == 0x9508u || op == 0x9518u) {
                    // RET / RETI
                    const std::uint8_t hi = popByte();
                    const std::uint8_t lo = popByte();
                    pc = static_cast<std::uint16_t>(((static_cast<std::uint16_t>(hi) << 8) | lo) & 0x3FFFu);
                    if (op == 0x9518u) setFlag(SREG_I, true);
                    cycles = 4;
                } else if (op == 0x9409u) {
                    // IJMP
                    pc = static_cast<std::uint16_t>(getRegPair(30) & 0x3FFFu);
                    cycles = 2;
                } else if (op == 0x9509u) {
                    // ICALL
                    pushByte(static_cast<std::uint8_t>(pc & 0xFFu));
                    pushByte(static_cast<std::uint8_t>((pc >> 8) & 0xFFu));
                    pc = static_cast<std::uint16_t>(getRegPair(30) & 0x3FFFu);
                    cycles = 3;
                } else if (op == 0x95C8u || op == 0x95D8u) {
                    // LPM / ELPM (R0 <- Flash[Z])
                    const std::uint16_t z = getRegPair(30);
                    const std::uint16_t w = flash[(z >> 1) & 0x3FFFu];
                    regs[0] = static_cast<std::uint8_t>((z & 1u) ? (w >> 8) : (w & 0xFFu));
                    cycles = 3;
                } else if (op == 0x9588u) {
                    // SLEEP: enters low-power sleep mode if SMCR.SE (bit 0) is set
                    if ((io[REG_SMCR - 0x20] & 0x01u) != 0) {
                        sleeping_ = true;
                    }
                    cycles = 1;
                } else if (op == 0x95A8u) {
                    // WDR: Watchdog Timer Reset
                    wdtCycleCounter_ = 0;
                    cycles = 1;
                } else if ((op & 0xFF8Fu) == 0x9408u) {
                    // BSET s (SEC, SEZ, SEN, SEV, SES, SEH, SET, SEI)
                    const std::uint8_t s = static_cast<std::uint8_t>((op >> 4) & 0x07u);
                    if (s == 7u && !getFlag(SREG_I)) seiDelay_ = true;
                    setFlag(static_cast<std::uint8_t>(1u << s), true);
                    cycles = 1;
                } else if ((op & 0xFF8Fu) == 0x9488u) {
                    // BCLR s (CLC, CLZ, CLN, CLV, CLS, CLH, CLT, CLI)
                    const std::uint8_t s = static_cast<std::uint8_t>((op >> 4) & 0x07u);
                    setFlag(static_cast<std::uint8_t>(1u << s), false);
                    cycles = 1;
                } else {
                    const int d = (op >> 4) & 0x1Fu;
                    switch (op & 0x000Fu) {
                        case 0x0: { // COM Rd
                            const std::uint8_t r = static_cast<std::uint8_t>(~regs[static_cast<std::size_t>(d)]);
                            regs[static_cast<std::size_t>(d)] = r;
                            updateLogicFlags(r);
                            setFlag(SREG_C, true);
                            break;
                        }
                        case 0x1: { // NEG Rd
                            const std::uint8_t a = regs[static_cast<std::size_t>(d)];
                            const std::uint8_t r = static_cast<std::uint8_t>(0u - a);
                            regs[static_cast<std::size_t>(d)] = r;
                            const bool V = (r == 0x80u);
                            const bool N = (r & 0x80u) != 0;
                            setFlag(SREG_H, ((r | a) & 0x08u) != 0);
                            setFlag(SREG_V, V);
                            setFlag(SREG_N, N);
                            setFlag(SREG_S, N ^ V);
                            setFlag(SREG_Z, r == 0);
                            setFlag(SREG_C, r != 0);
                            break;
                        }
                        case 0x2: { // SWAP Rd
                            const std::uint8_t a = regs[static_cast<std::size_t>(d)];
                            regs[static_cast<std::size_t>(d)] = static_cast<std::uint8_t>((a << 4) | (a >> 4));
                            break;
                        }
                        case 0x3: { // INC Rd
                            const std::uint8_t r = static_cast<std::uint8_t>(regs[static_cast<std::size_t>(d)] + 1u);
                            regs[static_cast<std::size_t>(d)] = r;
                            const bool V = (r == 0x80u);
                            const bool N = (r & 0x80u) != 0;
                            setFlag(SREG_V, V);
                            setFlag(SREG_N, N);
                            setFlag(SREG_S, N ^ V);
                            setFlag(SREG_Z, r == 0);
                            break;
                        }
                        case 0x5: { // ASR Rd
                            const std::uint8_t a = regs[static_cast<std::size_t>(d)];
                            const std::uint8_t r = static_cast<std::uint8_t>((a >> 1) | (a & 0x80u));
                            regs[static_cast<std::size_t>(d)] = r;
                            const bool C = (a & 0x01u) != 0;
                            const bool N = (r & 0x80u) != 0;
                            const bool V = N ^ C;
                            setFlag(SREG_C, C);
                            setFlag(SREG_N, N);
                            setFlag(SREG_V, V);
                            setFlag(SREG_S, N ^ V);
                            setFlag(SREG_Z, r == 0);
                            break;
                        }
                        case 0x6: { // LSR Rd
                            const std::uint8_t a = regs[static_cast<std::size_t>(d)];
                            const std::uint8_t r = static_cast<std::uint8_t>(a >> 1);
                            regs[static_cast<std::size_t>(d)] = r;
                            const bool C = (a & 0x01u) != 0;
                            setFlag(SREG_C, C);
                            setFlag(SREG_N, false);
                            setFlag(SREG_V, C);
                            setFlag(SREG_S, C);
                            setFlag(SREG_Z, r == 0);
                            break;
                        }
                        case 0x7: { // ROR Rd
                            const std::uint8_t a = regs[static_cast<std::size_t>(d)];
                            const std::uint8_t oldC = getFlag(SREG_C) ? 0x80u : 0x00u;
                            const std::uint8_t r = static_cast<std::uint8_t>((a >> 1) | oldC);
                            regs[static_cast<std::size_t>(d)] = r;
                            const bool C = (a & 0x01u) != 0;
                            const bool N = (r & 0x80u) != 0;
                            const bool V = N ^ C;
                            setFlag(SREG_C, C);
                            setFlag(SREG_N, N);
                            setFlag(SREG_V, V);
                            setFlag(SREG_S, N ^ V);
                            setFlag(SREG_Z, r == 0);
                            break;
                        }
                        case 0xA: { // DEC Rd
                            const std::uint8_t old = regs[static_cast<std::size_t>(d)];
                            const std::uint8_t r = static_cast<std::uint8_t>(old - 1u);
                            regs[static_cast<std::size_t>(d)] = r;
                            const bool V = (old == 0x80u);
                            const bool N = (r & 0x80u) != 0;
                            setFlag(SREG_V, V);
                            setFlag(SREG_N, N);
                            setFlag(SREG_S, N ^ V);
                            setFlag(SREG_Z, r == 0);
                            break;
                        }
                        default:
                            break;
                    }
                }
            } else if ((op & 0xFF00u) == 0x9600u) {
                // ADIW Rdl, K
                const int d = 24 + (((op >> 4) & 0x03u) * 2);
                const std::uint16_t k = static_cast<std::uint16_t>(((op >> 2) & 0x30u) | (op & 0x0Fu));
                const std::uint16_t a = getRegPair(d);
                const std::uint16_t r = static_cast<std::uint16_t>(a + k);
                setRegPair(d, r);
                const bool a15 = (a & 0x8000u) != 0;
                const bool r15 = (r & 0x8000u) != 0;
                const bool V = (!a15) && r15;
                const bool N = r15;
                setFlag(SREG_V, V);
                setFlag(SREG_N, N);
                setFlag(SREG_S, N ^ V);
                setFlag(SREG_Z, r == 0);
                setFlag(SREG_C, (!r15) && a15);
                cycles = 2;
            } else if ((op & 0xFF00u) == 0x9700u) {
                // SBIW Rdl, K
                const int d = 24 + (((op >> 4) & 0x03u) * 2);
                const std::uint16_t k = static_cast<std::uint16_t>(((op >> 2) & 0x30u) | (op & 0x0Fu));
                const std::uint16_t a = getRegPair(d);
                const std::uint16_t r = static_cast<std::uint16_t>(a - k);
                setRegPair(d, r);
                const bool a15 = (a & 0x8000u) != 0;
                const bool r15 = (r & 0x8000u) != 0;
                const bool V = a15 && (!r15);
                const bool N = r15;
                setFlag(SREG_V, V);
                setFlag(SREG_N, N);
                setFlag(SREG_S, N ^ V);
                setFlag(SREG_Z, r == 0);
                setFlag(SREG_C, r15 && (!a15));
                cycles = 2;
            } else if ((op & 0xFF00u) == 0x9800u) {
                // CBI A, b
                const std::uint8_t a = static_cast<std::uint8_t>((op >> 3) & 0x1Fu);
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                writeIo(a, static_cast<std::uint8_t>(readIo(a) & ~(1u << bit)));
                cycles = 2;
            } else if ((op & 0xFF00u) == 0x9900u) {
                // SBIC A, b
                const std::uint8_t a = static_cast<std::uint8_t>((op >> 3) & 0x1Fu);
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                if ((readDataExec(static_cast<std::uint16_t>(0x20u + a)) & (1u << bit)) == 0) {
                    cycles = doSkip();
                }
            } else if ((op & 0xFF00u) == 0x9A00u) {
                // SBI A, b
                const std::uint8_t a = static_cast<std::uint8_t>((op >> 3) & 0x1Fu);
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                writeIo(a, static_cast<std::uint8_t>(readIo(a) | (1u << bit)));
                cycles = 2;
            } else if ((op & 0xFF00u) == 0x9B00u) {
                // SBIS A, b
                const std::uint8_t a = static_cast<std::uint8_t>((op >> 3) & 0x1Fu);
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                if ((readDataExec(static_cast<std::uint16_t>(0x20u + a)) & (1u << bit)) != 0) {
                    cycles = doSkip();
                }
            } else if ((op & 0xFC00u) == 0x9C00u) {
                // MUL Rd, Rr
                const int d = (op >> 4) & 0x1Fu;
                const int r = ((op >> 5) & 0x10u) | (op & 0x0Fu);
                const std::uint16_t prod = static_cast<std::uint16_t>(regs[static_cast<std::size_t>(d)]) *
                                           static_cast<std::uint16_t>(regs[static_cast<std::size_t>(r)]);
                regs[0] = static_cast<std::uint8_t>(prod & 0xFFu);
                regs[1] = static_cast<std::uint8_t>((prod >> 8) & 0xFFu);
                setFlag(SREG_C, (prod & 0x8000u) != 0);
                setFlag(SREG_Z, prod == 0);
                cycles = 2;
            }
            break;
        }
        case 0xB000: { // IN / OUT
            const int reg = (op >> 4) & 0x1Fu;
            const std::uint8_t a = static_cast<std::uint8_t>(((op >> 5) & 0x30u) | (op & 0x0Fu));
            if ((op & 0x0800u) == 0) {
                regs[static_cast<std::size_t>(reg)] = readDataExec(static_cast<std::uint16_t>(0x20u + a));
            } else {
                writeIo(a, regs[static_cast<std::size_t>(reg)]);
            }
            cycles = 1;
            break;
        }
        case 0xC000: { // RJMP k
            std::int16_t rel = static_cast<std::int16_t>(op & 0x0FFFu);
            if (rel & 0x0800) rel = static_cast<std::int16_t>(rel | 0xF000);
            pc = static_cast<std::uint16_t>((static_cast<int>(pc) + rel) & 0x3FFF);
            cycles = 2;
            break;
        }
        case 0xD000: { // RCALL k
            std::int16_t rel = static_cast<std::int16_t>(op & 0x0FFFu);
            if (rel & 0x0800) rel = static_cast<std::int16_t>(rel | 0xF000);
            pushByte(static_cast<std::uint8_t>(pc & 0xFFu));
            pushByte(static_cast<std::uint8_t>((pc >> 8) & 0xFFu));
            pc = static_cast<std::uint16_t>((static_cast<int>(pc) + rel) & 0x3FFF);
            cycles = 3;
            break;
        }
        case 0xE000: { // LDI / SER Rd, K
            const int d = 16 + ((op >> 4) & 0x0Fu);
            const std::uint8_t k = static_cast<std::uint8_t>(((op >> 4) & 0xF0u) | (op & 0x0Fu));
            regs[static_cast<std::size_t>(d)] = k;
            cycles = 1;
            break;
        }
        case 0xF000: {
            const std::uint16_t sub = static_cast<std::uint16_t>(op & 0xFC00u);
            if (sub == 0xF000u || sub == 0xF400u) {
                // BRBS (0xF000) / BRBC (0xF400)
                const std::uint8_t s = static_cast<std::uint8_t>(op & 0x07u);
                const bool wantSet = (sub == 0xF000u);
                const bool flagVal = getFlag(static_cast<std::uint8_t>(1u << s));
                if (flagVal == wantSet) {
                    std::int8_t rel = static_cast<std::int8_t>((op >> 3) & 0x7Fu);
                    if (rel & 0x40) rel = static_cast<std::int8_t>(rel | 0x80);
                    pc = static_cast<std::uint16_t>((static_cast<int>(pc) + rel) & 0x3FFF);
                    cycles = 2;
                } else {
                    cycles = 1;
                }
            } else if ((op & 0xFE08u) == 0xF800u) {
                // BLD Rd, b
                const int d = (op >> 4) & 0x1Fu;
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                if (getFlag(SREG_T)) regs[static_cast<std::size_t>(d)] |= static_cast<std::uint8_t>(1u << bit);
                else regs[static_cast<std::size_t>(d)] &= static_cast<std::uint8_t>(~(1u << bit));
            } else if ((op & 0xFE08u) == 0xFA00u) {
                // BST Rd, b
                const int d = (op >> 4) & 0x1Fu;
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                setFlag(SREG_T, (regs[static_cast<std::size_t>(d)] & (1u << bit)) != 0);
            } else if ((op & 0xFE08u) == 0xFC00u) {
                // SBRC Rr, b
                const int r = (op >> 4) & 0x1Fu;
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                if ((regs[static_cast<std::size_t>(r)] & (1u << bit)) == 0) {
                    cycles = doSkip();
                }
            } else if ((op & 0xFE08u) == 0xFE00u) {
                // SBRS Rr, b
                const int r = (op >> 4) & 0x1Fu;
                const std::uint8_t bit = static_cast<std::uint8_t>(op & 0x07u);
                if ((regs[static_cast<std::size_t>(r)] & (1u << bit)) != 0) {
                    cycles = doSkip();
                }
            } else {
                // Invalid / unimplemented 0xFxxx opcode (e.g. 0xFFFF erased flash)
                ++unknownOpcodeCount_;
                lastUnknownOpcode_ = op;
                if (op == 0xFFFFu) halted = true;
            }
            break;
        }
        default:
            ++unknownOpcodeCount_;
            lastUnknownOpcode_ = op;
            break;
    }

    totalCycles += static_cast<std::uint64_t>(cycles);
    advanceTimers(cycles);
    if (seiDelay_) {
        seiDelay_ = false; // AVR hardware executes one instruction after SEI before servicing IRQs
    } else {
        const auto beforeIrq = totalCycles;
        serviceInterrupts();
        // Dispatch has counted the interrupt entry and cleared its flag.
        // Timers and the step budget must see those same cycles, once.
        const int entryCycles = static_cast<int>(totalCycles - beforeIrq);
        if (entryCycles > 0) {
            advanceTimers(entryCycles);
            cycles += entryCycles;
        }
    }
    return cycles;
}

std::uint64_t AvrCore::stepCycles(std::uint64_t targetCycles) {
    std::uint64_t ran = 0;
    bool skipFirstBp = hitBreakpoint_;
    hitBreakpoint_ = false;
    while (ran < targetCycles && !halted) {
        if (!breakpoints_.empty() && breakpoints_.contains(pc)) {
            if (skipFirstBp) {
                skipFirstBp = false;
            } else {
                hitBreakpoint_ = true;
                lastBreakpointPc_ = pc;
                break;
            }
        }
        skipFirstBp = false;
        ran += static_cast<std::uint64_t>(stepInstruction());
    }
    return ran;
}

void AvrCore::setExternalPortInputs(std::uint8_t extPinB, std::uint8_t extPinC, std::uint8_t extPinD,
                                    std::uint8_t drivenMaskB, std::uint8_t drivenMaskC,
                                    std::uint8_t drivenMaskD) {
    extPinB_ = extPinB;
    extPinC_ = extPinC;
    extPinD_ = extPinD;
    drivenMaskB_ = drivenMaskB;
    drivenMaskC_ = drivenMaskC;
    drivenMaskD_ = drivenMaskD;
    updatePinInterruptFlags();
}

void AvrCore::setAnalogInputVolts(int channel, double volts) {
    if (channel >= 0 && channel < 6) {
        analogInputs_[static_cast<std::size_t>(channel)] = volts;
    }
}

double AvrCore::analogInputVolts(int channel) const {
    if (channel >= 0 && channel < 6) {
        return analogInputs_[static_cast<std::size_t>(channel)];
    }
    return 0.0;
}

void AvrCore::setArefVolts(double volts) {
    arefVolts_ = volts;
}

double AvrCore::arefVolts() const {
    return arefVolts_;
}

double AvrCore::pwmDutyForPin(int pinIndex, bool& enabledOut) const {
    enabledOut = false;
    auto calc8 = [](std::uint8_t com, std::uint8_t ocr, bool& en) -> double {
        if ((com & 0x03u) < 2u) return 0.0; // COMx1=0 -> normal port operation
        en = true;
        double d = static_cast<double>(ocr) / 255.0;
        if ((com & 0x03u) == 3u) d = 1.0 - d; // inverting mode
        return std::clamp(d, 0.0, 1.0);
    };

    switch (pinIndex) {
        case 6: { // D6 = PD6 = OC0A
            if ((io[REG_DDRD - 0x20] & (1u << 6)) == 0) return 0.0;
            const std::uint8_t com = static_cast<std::uint8_t>((io[REG_TCCR0A - 0x20] >> 6) & 0x03u);
            return calc8(com, io[REG_OCR0A - 0x20], enabledOut);
        }
        case 5: { // D5 = PD5 = OC0B
            if ((io[REG_DDRD - 0x20] & (1u << 5)) == 0) return 0.0;
            const std::uint8_t com = static_cast<std::uint8_t>((io[REG_TCCR0A - 0x20] >> 4) & 0x03u);
            return calc8(com, io[REG_OCR0B - 0x20], enabledOut);
        }
        case 9:
        case 10: { // D9 = PB1 = OC1A, D10 = PB2 = OC1B
            const int bit = (pinIndex == 9) ? 1 : 2;
            if ((io[REG_DDRB - 0x20] & (1u << bit)) == 0) return 0.0;
            const std::uint8_t tccr1a = io[REG_TCCR1A - 0x20];
            const std::uint8_t tccr1b = io[REG_TCCR1B - 0x20];
            const std::uint8_t com = static_cast<std::uint8_t>((pinIndex == 9 ? (tccr1a >> 6) : (tccr1a >> 4)) & 0x03u);
            if (com < 2u) return 0.0;
            enabledOut = true;
            const std::uint8_t wgm = static_cast<std::uint8_t>(((tccr1b >> 1) & 0x0Cu) | (tccr1a & 0x03u));
            double top = 255.0;
            if (wgm == 2 || wgm == 6) top = 511.0;
            else if (wgm == 3 || wgm == 7) top = 1023.0;
            else if (wgm == 10 || wgm == 14) {
                const std::uint16_t icr1 = static_cast<std::uint16_t>(
                    io[REG_ICR1L - 0x20] | (static_cast<std::uint16_t>(io[REG_ICR1H - 0x20]) << 8));
                top = (icr1 > 0) ? static_cast<double>(icr1) : 255.0;
            }
            const std::uint16_t ocr = (pinIndex == 9)
                ? static_cast<std::uint16_t>(io[REG_OCR1AL - 0x20] | (static_cast<std::uint16_t>(io[REG_OCR1AH - 0x20]) << 8))
                : static_cast<std::uint16_t>(io[REG_OCR1BL - 0x20] | (static_cast<std::uint16_t>(io[REG_OCR1BH - 0x20]) << 8));
            double d = static_cast<double>(ocr) / top;
            if (com == 3u) d = 1.0 - d;
            return std::clamp(d, 0.0, 1.0);
        }
        case 11: { // D11 = PB3 = OC2A
            if ((io[REG_DDRB - 0x20] & (1u << 3)) == 0) return 0.0;
            const std::uint8_t com = static_cast<std::uint8_t>((io[REG_TCCR2A - 0x20] >> 6) & 0x03u);
            return calc8(com, io[REG_OCR2A - 0x20], enabledOut);
        }
        case 3: { // D3 = PD3 = OC2B
            if ((io[REG_DDRD - 0x20] & (1u << 3)) == 0) return 0.0;
            const std::uint8_t com = static_cast<std::uint8_t>((io[REG_TCCR2A - 0x20] >> 4) & 0x03u);
            return calc8(com, io[REG_OCR2B - 0x20], enabledOut);
        }
        default:
            return 0.0;
    }
}

std::string AvrCore::takeUartTx() {
    std::string out;
    out.swap(uartTx_);
    return out;
}

const std::string& AvrCore::uartTxBuffer() const {
    return uartTx_;
}

void AvrCore::clearUartTx() {
    uartTx_.clear();
}

void AvrCore::pushUartRx(std::uint8_t byte) {
    uartRx_.push_back(byte);
}

// ============================================================================
// Lightweight Arduino C-like Sketch Interpreter (AST + Resumable Stepper)
// ============================================================================

namespace {

enum class TokKind {
    Eof, Ident, Number, StringLit,
    LParen, RParen, LBrace, RBrace, Semicolon, Comma, Dot, Question, Colon,
    Plus, Minus, Star, Slash, Percent,
    PlusPlus, MinusMinus,
    Assign, PlusAssign, MinusAssign, StarAssign, SlashAssign, PercentAssign,
    Eq, Neq, Lt, Le, Gt, Ge,
    AndAnd, OrOr, Bang,
    Amp, Pipe, Caret, Tilde, Shl, Shr
};

struct Token {
    TokKind kind = TokKind::Eof;
    std::string text;
    double numVal = 0.0;
    bool isFloat = false;
    int line = 1;
};

struct SkValue {
    enum class Kind { Number, String } kind = Kind::Number;
    double num = 0.0;
    bool isInt = false;
    std::string str;

    static SkValue fromInt(long long v) {
        SkValue r; r.kind = Kind::Number; r.num = static_cast<double>(v); r.isInt = true; return r;
    }
    static SkValue fromDouble(double v) {
        SkValue r; r.kind = Kind::Number; r.num = v; r.isInt = false; return r;
    }
    static SkValue fromString(std::string s) {
        SkValue r; r.kind = Kind::String; r.str = std::move(s); return r;
    }
    bool truthy() const {
        return (kind == Kind::String) ? !str.empty() : (std::fabs(num) > 1e-12);
    }
    std::string toString(int decimals = -1) const {
        if (kind == Kind::String) return str;
        char buf[64];
        if (decimals >= 0) {
            std::snprintf(buf, sizeof(buf), "%.*f", std::clamp(decimals, 0, 8), num);
            return buf;
        }
        if (isInt || std::fabs(num - std::round(num)) < 1e-9) {
            std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::llround(num)));
            return buf;
        }
        std::snprintf(buf, sizeof(buf), "%.2f", num);
        return buf;
    }
};

struct Expr {
    enum class Kind {
        Literal, Var, Unary, Binary, Ternary, Assign, PostIncDec, Call, MemberCall
    } kind = Kind::Literal;
    SkValue lit;
    std::string name;
    std::string member;
    TokKind op = TokKind::Eof;
    std::unique_ptr<Expr> a, b, c;
    std::vector<std::unique_ptr<Expr>> args;
};

struct Stmt {
    enum class Kind {
        Empty, ExprStmt, VarDecl, Block, If, While, For, Return
    } kind = Kind::Empty;
    std::string varName;
    bool varIsInt = false;
    bool varIsString = false;
    std::unique_ptr<Expr> expr;
    std::unique_ptr<Expr> cond;
    std::unique_ptr<Expr> step;
    std::unique_ptr<Stmt> init;
    std::unique_ptr<Stmt> thenBranch;
    std::unique_ptr<Stmt> elseBranch;
    std::vector<std::unique_ptr<Stmt>> body;
};

struct FuncDef {
    std::string name;
    std::vector<std::string> params;
    std::unique_ptr<Stmt> body;
};

bool isTypeKeyword(const std::string& s) {
    return s == "void" || s == "int" || s == "long" || s == "short" || s == "byte" ||
           s == "char" || s == "float" || s == "double" || s == "bool" || s == "boolean" ||
           s == "String" || s == "unsigned" || s == "signed" || s == "const" || s == "static" ||
           s == "uint8_t" || s == "uint16_t" || s == "uint32_t" ||
           s == "int8_t" || s == "int16_t" || s == "int32_t" || s == "Servo" || s == "LiquidCrystal_I2C";
}

bool tokenizeSketch(const std::string& src, std::vector<Token>& out, std::string& errOut) {
    out.clear();
    // Pre-pass: strip #include lines and collect simple #define NAME VALUE
    std::unordered_map<std::string, std::string> defines;
    std::string cleaned;
    {
        std::istringstream iss(src);
        std::string line;
        while (std::getline(iss, line)) {
            const std::string t = trimAscii(line);
            if (t.rfind("#include", 0) == 0) {
                cleaned += "\n";
                continue;
            }
            if (t.rfind("#define", 0) == 0) {
                std::istringstream ls(t.substr(7));
                std::string k, v;
                if (ls >> k) {
                    std::getline(ls, v);
                    v = trimAscii(v);
                    if (!v.empty()) defines[k] = v;
                }
                cleaned += "\n";
                continue;
            }
            cleaned += line;
            cleaned.push_back('\n');
        }
    }

    int line = 1;
    std::size_t i = 0;
    const std::size_t n = cleaned.size();

    auto push = [&](TokKind k, std::string txt) {
        Token t; t.kind = k; t.text = std::move(txt); t.line = line;
        out.push_back(std::move(t));
    };

    while (i < n) {
        const char ch = cleaned[i];
        if (ch == '\n') { ++line; ++i; continue; }
        if (std::isspace(static_cast<unsigned char>(ch))) { ++i; continue; }

        // Comments
        if (ch == '/' && i + 1 < n && cleaned[i + 1] == '/') {
            while (i < n && cleaned[i] != '\n') ++i;
            continue;
        }
        if (ch == '/' && i + 1 < n && cleaned[i + 1] == '*') {
            i += 2;
            bool closed = false;
            while (i + 1 < n) {
                if (cleaned[i] == '\n') ++line;
                if (cleaned[i] == '*' && cleaned[i + 1] == '/') {
                    i += 2;
                    closed = true;
                    break;
                }
                ++i;
            }
            if (!closed) {
                errOut = "Unterminated block comment";
                return false;
            }
            continue;
        }

        // String literal
        if (ch == '\"') {
            ++i;
            std::string val;
            bool closed = false;
            while (i < n) {
                if (cleaned[i] == '\\' && i + 1 < n) {
                    const char esc = cleaned[++i];
                    switch (esc) {
                        case 'n': val.push_back('\n'); break;
                        case 'r': val.push_back('\r'); break;
                        case 't': val.push_back('\t'); break;
                        case '\\': val.push_back('\\'); break;
                        case '\"': val.push_back('\"'); break;
                        default: val.push_back(esc); break;
                    }
                    ++i;
                    continue;
                }
                if (cleaned[i] == '\"') {
                    ++i;
                    closed = true;
                    break;
                }
                if (cleaned[i] == '\n') ++line;
                val.push_back(cleaned[i++]);
            }
            if (!closed) {
                errOut = "Line " + std::to_string(line) + ": unterminated string literal";
                return false;
            }
            push(TokKind::StringLit, std::move(val));
            continue;
        }

        // Char literal
        if (ch == '\'') {
            ++i;
            char cval = 0;
            if (i < n && cleaned[i] == '\\' && i + 1 < n) {
                ++i;
                const char esc = cleaned[i++];
                cval = (esc == 'n') ? '\n' : (esc == 'r' ? '\r' : (esc == 't' ? '\t' : esc));
            } else if (i < n) {
                cval = cleaned[i++];
            }
            if (i >= n || cleaned[i] != '\'') {
                errOut = "Line " + std::to_string(line) + ": unterminated char literal";
                return false;
            }
            ++i;
            Token t;
            t.kind = TokKind::Number;
            t.numVal = static_cast<double>(static_cast<unsigned char>(cval));
            t.isFloat = false;
            t.line = line;
            out.push_back(std::move(t));
            continue;
        }

        // Numbers (decimal or 0x hex)
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            const std::size_t start = i;
            bool isFloat = false;
            if (ch == '0' && i + 1 < n && (cleaned[i + 1] == 'x' || cleaned[i + 1] == 'X')) {
                i += 2;
                while (i < n && std::isxdigit(static_cast<unsigned char>(cleaned[i]))) ++i;
            } else {
                while (i < n && std::isdigit(static_cast<unsigned char>(cleaned[i]))) ++i;
                if (i < n && cleaned[i] == '.') {
                    isFloat = true;
                    ++i;
                    while (i < n && std::isdigit(static_cast<unsigned char>(cleaned[i]))) ++i;
                }
                if (i < n && (cleaned[i] == 'e' || cleaned[i] == 'E')) {
                    isFloat = true;
                    ++i;
                    if (i < n && (cleaned[i] == '+' || cleaned[i] == '-')) ++i;
                    while (i < n && std::isdigit(static_cast<unsigned char>(cleaned[i]))) ++i;
                }
            }
            const std::string numStr = cleaned.substr(start, i - start);
            // Skip optional numeric suffixes like UL, L, f
            while (i < n && (cleaned[i] == 'u' || cleaned[i] == 'U' || cleaned[i] == 'l' ||
                             cleaned[i] == 'L' || cleaned[i] == 'f' || cleaned[i] == 'F')) {
                if (cleaned[i] == 'f' || cleaned[i] == 'F') isFloat = true;
                ++i;
            }
            Token t;
            t.kind = TokKind::Number;
            t.text = numStr;
            t.isFloat = isFloat;
            t.line = line;
            if (numStr.size() > 2 && numStr[0] == '0' && (numStr[1] == 'x' || numStr[1] == 'X')) {
                t.numVal = static_cast<double>(std::strtoull(numStr.c_str(), nullptr, 16));
            } else {
                t.numVal = std::strtod(numStr.c_str(), nullptr);
            }
            out.push_back(std::move(t));
            continue;
        }

        // Identifiers
        if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
            const std::size_t start = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(cleaned[i])) || cleaned[i] == '_')) ++i;
            const std::string id = cleaned.substr(start, i - start);
            auto defIt = defines.find(id);
            if (defIt != defines.end()) {
                std::vector<Token> sub;
                if (!tokenizeSketch(defIt->second, sub, errOut)) return false;
                for (auto& st : sub) {
                    if (st.kind != TokKind::Eof) {
                        st.line = line;
                        out.push_back(std::move(st));
                    }
                }
                continue;
            }
            push(TokKind::Ident, id);
            continue;
        }

        // Two-character operators
        const char next = (i + 1 < n) ? cleaned[i + 1] : '\0';
        if (ch == '+' && next == '+') { push(TokKind::PlusPlus, "++"); i += 2; continue; }
        if (ch == '-' && next == '-') { push(TokKind::MinusMinus, "--"); i += 2; continue; }
        if (ch == '+' && next == '=') { push(TokKind::PlusAssign, "+="); i += 2; continue; }
        if (ch == '-' && next == '=') { push(TokKind::MinusAssign, "-="); i += 2; continue; }
        if (ch == '*' && next == '=') { push(TokKind::StarAssign, "*="); i += 2; continue; }
        if (ch == '/' && next == '=') { push(TokKind::SlashAssign, "/="); i += 2; continue; }
        if (ch == '%' && next == '=') { push(TokKind::PercentAssign, "%="); i += 2; continue; }
        if (ch == '=' && next == '=') { push(TokKind::Eq, "=="); i += 2; continue; }
        if (ch == '!' && next == '=') { push(TokKind::Neq, "!="); i += 2; continue; }
        if (ch == '<' && next == '=') { push(TokKind::Le, "<="); i += 2; continue; }
        if (ch == '>' && next == '=') { push(TokKind::Ge, ">="); i += 2; continue; }
        if (ch == '&' && next == '&') { push(TokKind::AndAnd, "&&"); i += 2; continue; }
        if (ch == '|' && next == '|') { push(TokKind::OrOr, "||"); i += 2; continue; }
        if (ch == '<' && next == '<') { push(TokKind::Shl, "<<"); i += 2; continue; }
        if (ch == '>' && next == '>') { push(TokKind::Shr, ">>"); i += 2; continue; }

        // Single-character punctuation/operators
        switch (ch) {
            case '(': push(TokKind::LParen, "("); break;
            case ')': push(TokKind::RParen, ")"); break;
            case '{': push(TokKind::LBrace, "{"); break;
            case '}': push(TokKind::RBrace, "}"); break;
            case ';': push(TokKind::Semicolon, ";"); break;
            case ',': push(TokKind::Comma, ","); break;
            case '.': push(TokKind::Dot, "."); break;
            case '?': push(TokKind::Question, "?"); break;
            case ':': push(TokKind::Colon, ":"); break;
            case '+': push(TokKind::Plus, "+"); break;
            case '-': push(TokKind::Minus, "-"); break;
            case '*': push(TokKind::Star, "*"); break;
            case '/': push(TokKind::Slash, "/"); break;
            case '%': push(TokKind::Percent, "%"); break;
            case '=': push(TokKind::Assign, "="); break;
            case '<': push(TokKind::Lt, "<"); break;
            case '>': push(TokKind::Gt, ">"); break;
            case '!': push(TokKind::Bang, "!"); break;
            case '&': push(TokKind::Amp, "&"); break;
            case '|': push(TokKind::Pipe, "|"); break;
            case '^': push(TokKind::Caret, "^"); break;
            case '~': push(TokKind::Tilde, "~"); break;
            default:
                errOut = "Line " + std::to_string(line) + ": unexpected character '" + std::string(1, ch) + "'";
                return false;
        }
        ++i;
    }

    push(TokKind::Eof, "");
    return true;
}

class SketchParser {
public:
    explicit SketchParser(const std::vector<Token>& toks) : toks_(toks) {}

    bool parseProgram(std::vector<std::unique_ptr<Stmt>>& topStmts,
                      std::unordered_map<std::string, FuncDef>& funcs,
                      std::string& errOut) {
        while (!at(TokKind::Eof)) {
            if (looksLikeFuncDef()) {
                FuncDef fn;
                if (!parseFuncDef(fn, errOut)) return false;
                funcs[fn.name] = std::move(fn);
            } else {
                auto st = parseStmt(errOut);
                if (!st) return false;
                topStmts.push_back(std::move(st));
            }
        }
        return true;
    }

private:
    const std::vector<Token>& toks_;
    std::size_t pos_ = 0;

    const Token& cur() const { return toks_[std::min(pos_, toks_.size() - 1)]; }
    const Token& peek(std::size_t k) const { return toks_[std::min(pos_ + k, toks_.size() - 1)]; }
    bool at(TokKind k) const { return cur().kind == k; }
    Token take() {
        Token t = cur();
        if (pos_ + 1 < toks_.size()) ++pos_;
        return t;
    }
    bool expect(TokKind k, const char* what, std::string& errOut) {
        if (!at(k)) {
            errOut = "Line " + std::to_string(cur().line) + ": expected " + what + ", got '" + cur().text + "'";
            return false;
        }
        take();
        return true;
    }

    bool looksLikeFuncDef() const {
        std::size_t i = pos_;
        if (i >= toks_.size() || toks_[i].kind != TokKind::Ident || !isTypeKeyword(toks_[i].text)) return false;
        while (i < toks_.size() && toks_[i].kind == TokKind::Ident && isTypeKeyword(toks_[i].text)) ++i;
        if (i >= toks_.size() || toks_[i].kind != TokKind::Ident) return false;
        ++i; // function name
        if (i >= toks_.size() || toks_[i].kind != TokKind::LParen) return false;
        int depth = 0;
        while (i < toks_.size()) {
            if (toks_[i].kind == TokKind::LParen) ++depth;
            else if (toks_[i].kind == TokKind::RParen) {
                --depth;
                if (depth == 0) {
                    ++i;
                    break;
                }
            }
            ++i;
        }
        return i < toks_.size() && toks_[i].kind == TokKind::LBrace;
    }

    bool parseFuncDef(FuncDef& fn, std::string& errOut) {
        while (at(TokKind::Ident) && isTypeKeyword(cur().text)) take();
        if (!at(TokKind::Ident)) {
            errOut = "Line " + std::to_string(cur().line) + ": expected function name";
            return false;
        }
        fn.name = take().text;
        if (!expect(TokKind::LParen, "'('", errOut)) return false;
        while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
            while (at(TokKind::Ident) && isTypeKeyword(cur().text)) take();
            if (at(TokKind::Ident)) fn.params.push_back(take().text);
            if (at(TokKind::Comma)) take();
            else break;
        }
        if (!expect(TokKind::RParen, "')'", errOut)) return false;
        fn.body = parseBlock(errOut);
        return fn.body != nullptr;
    }

    std::unique_ptr<Stmt> parseBlock(std::string& errOut) {
        if (!expect(TokKind::LBrace, "'{'", errOut)) return nullptr;
        auto blk = std::make_unique<Stmt>();
        blk->kind = Stmt::Kind::Block;
        while (!at(TokKind::RBrace) && !at(TokKind::Eof)) {
            auto st = parseStmt(errOut);
            if (!st) return nullptr;
            blk->body.push_back(std::move(st));
        }
        if (!expect(TokKind::RBrace, "'}'", errOut)) return nullptr;
        return blk;
    }

    std::unique_ptr<Stmt> parseStmt(std::string& errOut) {
        if (at(TokKind::Semicolon)) {
            take();
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::Empty;
            return s;
        }
        if (at(TokKind::LBrace)) {
            return parseBlock(errOut);
        }
        if (at(TokKind::Ident) && cur().text == "if") {
            take();
            if (!expect(TokKind::LParen, "'(' after if", errOut)) return nullptr;
            auto cond = parseExpr(errOut);
            if (!cond) return nullptr;
            if (!expect(TokKind::RParen, "')' after if condition", errOut)) return nullptr;
            auto thenB = parseStmt(errOut);
            if (!thenB) return nullptr;
            std::unique_ptr<Stmt> elseB;
            if (at(TokKind::Ident) && cur().text == "else") {
                take();
                elseB = parseStmt(errOut);
                if (!elseB) return nullptr;
            }
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::If;
            s->cond = std::move(cond);
            s->thenBranch = std::move(thenB);
            s->elseBranch = std::move(elseB);
            return s;
        }
        if (at(TokKind::Ident) && cur().text == "while") {
            take();
            if (!expect(TokKind::LParen, "'(' after while", errOut)) return nullptr;
            auto cond = parseExpr(errOut);
            if (!cond) return nullptr;
            if (!expect(TokKind::RParen, "')' after while condition", errOut)) return nullptr;
            auto body = parseStmt(errOut);
            if (!body) return nullptr;
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::While;
            s->cond = std::move(cond);
            s->thenBranch = std::move(body);
            return s;
        }
        if (at(TokKind::Ident) && cur().text == "for") {
            take();
            if (!expect(TokKind::LParen, "'(' after for", errOut)) return nullptr;
            auto init = parseStmt(errOut);
            if (!init) return nullptr;
            std::unique_ptr<Expr> cond;
            if (!at(TokKind::Semicolon)) {
                cond = parseExpr(errOut);
                if (!cond) return nullptr;
            }
            if (!expect(TokKind::Semicolon, "';' in for", errOut)) return nullptr;
            std::unique_ptr<Expr> step;
            if (!at(TokKind::RParen)) {
                step = parseExpr(errOut);
                if (!step) return nullptr;
            }
            if (!expect(TokKind::RParen, "')' in for", errOut)) return nullptr;
            auto body = parseStmt(errOut);
            if (!body) return nullptr;
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::For;
            s->init = std::move(init);
            s->cond = std::move(cond);
            s->step = std::move(step);
            s->thenBranch = std::move(body);
            return s;
        }
        if (at(TokKind::Ident) && cur().text == "return") {
            take();
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::Return;
            if (!at(TokKind::Semicolon)) {
                s->expr = parseExpr(errOut);
                if (!s->expr) return nullptr;
            }
            if (!expect(TokKind::Semicolon, "';' after return", errOut)) return nullptr;
            return s;
        }
        // Variable declaration (starts with type keyword followed by identifier)
        if (at(TokKind::Ident) && isTypeKeyword(cur().text)) {
            bool isInt = false;
            bool isStr = false;
            while (at(TokKind::Ident) && isTypeKeyword(cur().text)) {
                const std::string kw = take().text;
                if (kw == "int" || kw == "long" || kw == "short" || kw == "byte" || kw == "bool" ||
                    kw == "boolean" || kw == "uint8_t" || kw == "uint16_t" || kw == "uint32_t" ||
                    kw == "int8_t" || kw == "int16_t" || kw == "int32_t") {
                    isInt = true;
                }
                if (kw == "String") isStr = true;
            }
            if (!at(TokKind::Ident)) {
                errOut = "Line " + std::to_string(cur().line) + ": expected variable name";
                return nullptr;
            }
            auto s = std::make_unique<Stmt>();
            s->kind = Stmt::Kind::VarDecl;
            s->varName = take().text;
            s->varIsInt = isInt;
            s->varIsString = isStr;
            if (at(TokKind::LParen)) {
                // Skip constructor args like LiquidCrystal_I2C lcd(0x27, 16, 2);
                take();
                while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
                    auto dummy = parseExpr(errOut);
                    if (!dummy) return nullptr;
                    if (at(TokKind::Comma)) take(); else break;
                }
                if (!expect(TokKind::RParen, "')'", errOut)) return nullptr;
            } else if (at(TokKind::Assign)) {
                take();
                s->expr = parseExpr(errOut);
                if (!s->expr) return nullptr;
            }
            if (!expect(TokKind::Semicolon, "';' after declaration", errOut)) return nullptr;
            return s;
        }

        // Expression statement
        auto e = parseExpr(errOut);
        if (!e) return nullptr;
        if (!expect(TokKind::Semicolon, "';'", errOut)) return nullptr;
        auto s = std::make_unique<Stmt>();
        s->kind = Stmt::Kind::ExprStmt;
        s->expr = std::move(e);
        return s;
    }

    std::unique_ptr<Expr> parseExpr(std::string& errOut) { return parseAssign(errOut); }

    std::unique_ptr<Expr> parseAssign(std::string& errOut) {
        auto lhs = parseTernary(errOut);
        if (!lhs) return nullptr;
        if (at(TokKind::Assign) || at(TokKind::PlusAssign) || at(TokKind::MinusAssign) ||
            at(TokKind::StarAssign) || at(TokKind::SlashAssign) || at(TokKind::PercentAssign)) {
            if (lhs->kind != Expr::Kind::Var) {
                errOut = "Line " + std::to_string(cur().line) + ": invalid assignment target";
                return nullptr;
            }
            const TokKind op = take().kind;
            auto rhs = parseAssign(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Assign;
            e->name = lhs->name;
            e->op = op;
            e->a = std::move(rhs);
            return e;
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseTernary(std::string& errOut) {
        auto c = parseLogicalOr(errOut);
        if (!c) return nullptr;
        if (at(TokKind::Question)) {
            take();
            auto t = parseExpr(errOut);
            if (!t) return nullptr;
            if (!expect(TokKind::Colon, "':' in ternary expression", errOut)) return nullptr;
            auto f = parseTernary(errOut);
            if (!f) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Ternary;
            e->a = std::move(c);
            e->b = std::move(t);
            e->c = std::move(f);
            return e;
        }
        return c;
    }

    std::unique_ptr<Expr> parseLogicalOr(std::string& errOut) {
        auto lhs = parseLogicalAnd(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::OrOr)) {
            const TokKind op = take().kind;
            auto rhs = parseLogicalAnd(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseLogicalAnd(std::string& errOut) {
        auto lhs = parseBitOr(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::AndAnd)) {
            const TokKind op = take().kind;
            auto rhs = parseBitOr(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseBitOr(std::string& errOut) {
        auto lhs = parseBitXor(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Pipe)) {
            const TokKind op = take().kind;
            auto rhs = parseBitXor(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseBitXor(std::string& errOut) {
        auto lhs = parseBitAnd(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Caret)) {
            const TokKind op = take().kind;
            auto rhs = parseBitAnd(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseBitAnd(std::string& errOut) {
        auto lhs = parseEquality(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Amp)) {
            const TokKind op = take().kind;
            auto rhs = parseEquality(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseEquality(std::string& errOut) {
        auto lhs = parseRelational(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Eq) || at(TokKind::Neq)) {
            const TokKind op = take().kind;
            auto rhs = parseRelational(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseRelational(std::string& errOut) {
        auto lhs = parseShift(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Lt) || at(TokKind::Le) || at(TokKind::Gt) || at(TokKind::Ge)) {
            const TokKind op = take().kind;
            auto rhs = parseShift(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseShift(std::string& errOut) {
        auto lhs = parseAdd(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Shl) || at(TokKind::Shr)) {
            const TokKind op = take().kind;
            auto rhs = parseAdd(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseAdd(std::string& errOut) {
        auto lhs = parseMul(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Plus) || at(TokKind::Minus)) {
            const TokKind op = take().kind;
            auto rhs = parseMul(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseMul(std::string& errOut) {
        auto lhs = parseUnary(errOut);
        if (!lhs) return nullptr;
        while (at(TokKind::Star) || at(TokKind::Slash) || at(TokKind::Percent)) {
            const TokKind op = take().kind;
            auto rhs = parseUnary(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Binary; e->op = op; e->a = std::move(lhs); e->b = std::move(rhs);
            lhs = std::move(e);
        }
        return lhs;
    }

    std::unique_ptr<Expr> parseUnary(std::string& errOut) {
        if (at(TokKind::Minus) || at(TokKind::Plus) || at(TokKind::Bang) ||
            at(TokKind::Tilde) || at(TokKind::PlusPlus) || at(TokKind::MinusMinus)) {
            const TokKind op = take().kind;
            auto rhs = parseUnary(errOut);
            if (!rhs) return nullptr;
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Unary;
            e->op = op;
            e->a = std::move(rhs);
            return e;
        }
        return parsePostfix(errOut);
    }

    std::unique_ptr<Expr> parsePostfix(std::string& errOut) {
        auto e = parsePrimary(errOut);
        if (!e) return nullptr;
        while (true) {
            if (at(TokKind::PlusPlus) || at(TokKind::MinusMinus)) {
                if (e->kind != Expr::Kind::Var) {
                    errOut = "Line " + std::to_string(cur().line) + ": increment/decrement requires variable";
                    return nullptr;
                }
                auto p = std::make_unique<Expr>();
                p->kind = Expr::Kind::PostIncDec;
                p->name = e->name;
                p->op = take().kind;
                e = std::move(p);
            } else {
                break;
            }
        }
        return e;
    }

    std::unique_ptr<Expr> parsePrimary(std::string& errOut) {
        if (at(TokKind::Number)) {
            const Token t = take();
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Literal;
            e->lit = t.isFloat ? SkValue::fromDouble(t.numVal) : SkValue::fromInt(static_cast<long long>(std::llround(t.numVal)));
            return e;
        }
        if (at(TokKind::StringLit)) {
            const Token t = take();
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Literal;
            e->lit = SkValue::fromString(t.text);
            return e;
        }
        if (at(TokKind::LParen)) {
            take();
            // Handle C-style cast like (float)x or (int)y
            if (at(TokKind::Ident) && isTypeKeyword(cur().text) && peek(1).kind == TokKind::RParen) {
                take();
                take();
                return parseUnary(errOut);
            }
            auto inner = parseExpr(errOut);
            if (!inner) return nullptr;
            if (!expect(TokKind::RParen, "')'", errOut)) return nullptr;
            return inner;
        }
        if (at(TokKind::Ident)) {
            const std::string id = take().text;
            if (at(TokKind::Dot)) {
                take();
                if (!at(TokKind::Ident)) {
                    errOut = "Line " + std::to_string(cur().line) + ": expected member name after '.'";
                    return nullptr;
                }
                const std::string mem = take().text;
                if (!expect(TokKind::LParen, "'(' for member call", errOut)) return nullptr;
                auto e = std::make_unique<Expr>();
                e->kind = Expr::Kind::MemberCall;
                e->name = id;
                e->member = mem;
                while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
                    auto arg = parseExpr(errOut);
                    if (!arg) return nullptr;
                    e->args.push_back(std::move(arg));
                    if (at(TokKind::Comma)) take(); else break;
                }
                if (!expect(TokKind::RParen, "')' after member call", errOut)) return nullptr;
                return e;
            }
            if (at(TokKind::LParen)) {
                take();
                auto e = std::make_unique<Expr>();
                e->kind = Expr::Kind::Call;
                e->name = id;
                while (!at(TokKind::RParen) && !at(TokKind::Eof)) {
                    auto arg = parseExpr(errOut);
                    if (!arg) return nullptr;
                    e->args.push_back(std::move(arg));
                    if (at(TokKind::Comma)) take(); else break;
                }
                if (!expect(TokKind::RParen, "')' after call", errOut)) return nullptr;
                return e;
            }
            auto e = std::make_unique<Expr>();
            e->kind = Expr::Kind::Var;
            e->name = id;
            return e;
        }
        errOut = "Line " + std::to_string(cur().line) + ": unexpected token '" + cur().text + "'";
        return nullptr;
    }
};

} // namespace

struct ArduinoUno::SketchRuntime {
    std::vector<std::unique_ptr<Stmt>> topStmts;
    std::unordered_map<std::string, FuncDef> funcs;
    std::unordered_map<std::string, SkValue> vars;

    enum class FrameKind { Block, While, For };
    struct Frame {
        FrameKind kind = FrameKind::Block;
        const Stmt* stmt = nullptr;
        std::size_t idx = 0;
        int forState = 0; // 0=need init, 1=check cond, 2=need step then check cond
        int iterGuard = 0;
    };

    std::vector<Frame> stack;
    bool compiled = false;
    bool topDone = false;
    bool setupDone = false;
    double delayRemainingSec = 0.0;
    int lcdCol = 0;
    int lcdRow = 0;
    std::string lcdBuf0 = std::string(16, ' ');
    std::string lcdBuf1 = std::string(16, ' ');
    std::map<std::string, int> servoObjPin;
    std::uint8_t wireTxAddr = 0x27;
    bool wireInTx = false;

    bool compile(const std::string& source, std::string& errOut) {
        topStmts.clear();
        funcs.clear();
        vars.clear();
        stack.clear();
        compiled = false;
        topDone = false;
        setupDone = false;
        delayRemainingSec = 0.0;

        if (trimAscii(source).empty()) {
            errOut = "Empty sketch source";
            return false;
        }
        std::vector<Token> toks;
        if (!tokenizeSketch(source, toks, errOut)) return false;
        SketchParser parser(toks);
        if (!parser.parseProgram(topStmts, funcs, errOut)) return false;
        compiled = true;
        return true;
    }

    void resetExecution() {
        vars.clear();
        stack.clear();
        topDone = false;
        setupDone = false;
        delayRemainingSec = 0.0;
        lcdCol = 0;
        lcdRow = 0;
        lcdBuf0 = std::string(16, ' ');
        lcdBuf1 = std::string(16, ' ');
        servoObjPin.clear();
        wireTxAddr = 0x27;
        wireInTx = false;
    }

    bool lookupBuiltinConst(const std::string& name, SkValue& out) const {
        if (name == "HIGH" || name == "OUTPUT" || name == "true") { out = SkValue::fromInt(1); return true; }
        if (name == "LOW" || name == "INPUT" || name == "false") { out = SkValue::fromInt(0); return true; }
        if (name == "INPUT_PULLUP") { out = SkValue::fromInt(2); return true; }
        if (name == "LED_BUILTIN") { out = SkValue::fromInt(13); return true; }
        if (name == "A0") { out = SkValue::fromInt(14); return true; }
        if (name == "A1") { out = SkValue::fromInt(15); return true; }
        if (name == "A2") { out = SkValue::fromInt(16); return true; }
        if (name == "A3") { out = SkValue::fromInt(17); return true; }
        if (name == "A4") { out = SkValue::fromInt(18); return true; }
        if (name == "A5") { out = SkValue::fromInt(19); return true; }
        return false;
    }

    SkValue evalExpr(const Expr* e, ArduinoUno& board, bool& yieldedDelay) {
        if (!e) return SkValue::fromInt(0);
        switch (e->kind) {
            case Expr::Kind::Literal:
                return e->lit;
            case Expr::Kind::Var: {
                SkValue c;
                if (lookupBuiltinConst(e->name, c)) return c;
                auto it = vars.find(e->name);
                return (it != vars.end()) ? it->second : SkValue::fromInt(0);
            }
            case Expr::Kind::Unary: {
                if (e->op == TokKind::PlusPlus || e->op == TokKind::MinusMinus) {
                    if (e->a && e->a->kind == Expr::Kind::Var) {
                        auto& v = vars[e->a->name];
                        v.num += (e->op == TokKind::PlusPlus) ? 1.0 : -1.0;
                        return v;
                    }
                    return SkValue::fromInt(0);
                }
                const SkValue rhs = evalExpr(e->a.get(), board, yieldedDelay);
                switch (e->op) {
                    case TokKind::Minus: return rhs.isInt ? SkValue::fromInt(-static_cast<long long>(std::llround(rhs.num))) : SkValue::fromDouble(-rhs.num);
                    case TokKind::Plus:  return rhs;
                    case TokKind::Bang:  return SkValue::fromInt(rhs.truthy() ? 0 : 1);
                    case TokKind::Tilde: return SkValue::fromInt(~static_cast<long long>(std::llround(rhs.num)));
                    default: return rhs;
                }
            }
            case Expr::Kind::PostIncDec: {
                auto& v = vars[e->name];
                const SkValue old = v;
                v.num += (e->op == TokKind::PlusPlus) ? 1.0 : -1.0;
                return old;
            }
            case Expr::Kind::Assign: {
                const SkValue rhs = evalExpr(e->a.get(), board, yieldedDelay);
                auto& dst = vars[e->name];
                if (e->op == TokKind::Assign) {
                    dst = rhs;
                } else if (e->op == TokKind::PlusAssign) {
                    if (dst.kind == SkValue::Kind::String || rhs.kind == SkValue::Kind::String) {
                        dst = SkValue::fromString(dst.toString() + rhs.toString());
                    } else {
                        dst.num += rhs.num;
                        dst.isInt = dst.isInt && rhs.isInt;
                    }
                } else if (e->op == TokKind::MinusAssign) {
                    dst.num -= rhs.num; dst.isInt = dst.isInt && rhs.isInt;
                } else if (e->op == TokKind::StarAssign) {
                    dst.num *= rhs.num; dst.isInt = dst.isInt && rhs.isInt;
                } else if (e->op == TokKind::SlashAssign) {
                    dst.num = (std::fabs(rhs.num) > 1e-12) ? (dst.num / rhs.num) : 0.0;
                    dst.isInt = false;
                } else if (e->op == TokKind::PercentAssign) {
                    const long long b = static_cast<long long>(std::llround(rhs.num));
                    dst = SkValue::fromInt(b != 0 ? (static_cast<long long>(std::llround(dst.num)) % b) : 0);
                }
                return dst;
            }
            case Expr::Kind::Ternary: {
                const SkValue c = evalExpr(e->a.get(), board, yieldedDelay);
                return c.truthy() ? evalExpr(e->b.get(), board, yieldedDelay)
                                  : evalExpr(e->c.get(), board, yieldedDelay);
            }
            case Expr::Kind::Binary: {
                if (e->op == TokKind::AndAnd) {
                    const SkValue l = evalExpr(e->a.get(), board, yieldedDelay);
                    if (!l.truthy()) return SkValue::fromInt(0);
                    return SkValue::fromInt(evalExpr(e->b.get(), board, yieldedDelay).truthy() ? 1 : 0);
                }
                if (e->op == TokKind::OrOr) {
                    const SkValue l = evalExpr(e->a.get(), board, yieldedDelay);
                    if (l.truthy()) return SkValue::fromInt(1);
                    return SkValue::fromInt(evalExpr(e->b.get(), board, yieldedDelay).truthy() ? 1 : 0);
                }
                const SkValue l = evalExpr(e->a.get(), board, yieldedDelay);
                const SkValue r = evalExpr(e->b.get(), board, yieldedDelay);
                if (e->op == TokKind::Plus && (l.kind == SkValue::Kind::String || r.kind == SkValue::Kind::String)) {
                    return SkValue::fromString(l.toString() + r.toString());
                }
                const bool bothInt = l.isInt && r.isInt;
                const long long li = static_cast<long long>(std::llround(l.num));
                const long long ri = static_cast<long long>(std::llround(r.num));
                switch (e->op) {
                    case TokKind::Plus:    return bothInt ? SkValue::fromInt(li + ri) : SkValue::fromDouble(l.num + r.num);
                    case TokKind::Minus:   return bothInt ? SkValue::fromInt(li - ri) : SkValue::fromDouble(l.num - r.num);
                    case TokKind::Star:    return bothInt ? SkValue::fromInt(li * ri) : SkValue::fromDouble(l.num * r.num);
                    case TokKind::Slash:
                        if (std::fabs(r.num) < 1e-12) return SkValue::fromInt(0);
                        return bothInt ? SkValue::fromInt(li / ri) : SkValue::fromDouble(l.num / r.num);
                    case TokKind::Percent: return SkValue::fromInt(ri != 0 ? (li % ri) : 0);
                    case TokKind::Eq:      return SkValue::fromInt((l.kind == SkValue::Kind::String && r.kind == SkValue::Kind::String) ? (l.str == r.str) : (std::fabs(l.num - r.num) < 1e-9));
                    case TokKind::Neq:     return SkValue::fromInt((l.kind == SkValue::Kind::String && r.kind == SkValue::Kind::String) ? (l.str != r.str) : (std::fabs(l.num - r.num) >= 1e-9));
                    case TokKind::Lt:      return SkValue::fromInt(l.num < r.num ? 1 : 0);
                    case TokKind::Le:      return SkValue::fromInt(l.num <= r.num ? 1 : 0);
                    case TokKind::Gt:      return SkValue::fromInt(l.num > r.num ? 1 : 0);
                    case TokKind::Ge:      return SkValue::fromInt(l.num >= r.num ? 1 : 0);
                    case TokKind::Amp:     return SkValue::fromInt(li & ri);
                    case TokKind::Pipe:    return SkValue::fromInt(li | ri);
                    case TokKind::Caret:   return SkValue::fromInt(li ^ ri);
                    case TokKind::Shl:     return SkValue::fromInt(li << std::clamp<long long>(ri, 0, 31));
                    case TokKind::Shr:     return SkValue::fromInt(li >> std::clamp<long long>(ri, 0, 31));
                    default: return SkValue::fromInt(0);
                }
            }
            case Expr::Kind::MemberCall: {
                std::vector<SkValue> a;
                a.reserve(e->args.size());
                for (const auto& arg : e->args) a.push_back(evalExpr(arg.get(), board, yieldedDelay));

                if (e->name == "Serial") {
                    if (e->member == "begin") return SkValue::fromInt(0);
                    if (e->member == "print" || e->member == "println") {
                        std::string txt;
                        if (!a.empty()) {
                            const int dec = (a.size() >= 2) ? static_cast<int>(std::llround(a[1].num)) : -1;
                            txt = a[0].toString(dec);
                        }
                        if (e->member == "println") txt.push_back('\n');
                        board.appendSerial(txt);
                        return SkValue::fromInt(static_cast<long long>(txt.size()));
                    }
                    return SkValue::fromInt(0);
                }
                if (e->name == "Wire") {
                    board.actuators_.i2cActive = true;
                    if (e->member == "begin") {
                        return SkValue::fromInt(0);
                    }
                    if (e->member == "beginTransmission" && !a.empty()) {
                        wireTxAddr = static_cast<std::uint8_t>(static_cast<int>(std::llround(a[0].num)) & 0x7F);
                        wireInTx = true;
                        return SkValue::fromInt(0);
                    }
                    if (e->member == "write" && !a.empty()) {
                        if (wireInTx) {
                            auto& log = board.actuators_.i2cBusLog[wireTxAddr];
                            if (log.size() < 256) {
                                log.push_back(static_cast<std::uint8_t>(static_cast<int>(std::llround(a[0].num)) & 0xFF));
                            }
                        }
                        return SkValue::fromInt(1);
                    }
                    if (e->member == "endTransmission") {
                        wireInTx = false;
                        return SkValue::fromInt(0);
                    }
                    return SkValue::fromInt(0);
                }
                if (e->member == "attach" && !a.empty()) {
                    const int pin = std::clamp(static_cast<int>(std::llround(a[0].num)), 0, 19);
                    servoObjPin[e->name] = pin;
                    board.pinMode(pin, PinMode::Output);
                    board.setServoAngle(pin, 90.0);
                    return SkValue::fromInt(pin);
                }
                if (e->member == "write" && !a.empty()) {
                    const double ang = std::clamp(a[0].num, 0.0, 180.0);
                    auto itPin = servoObjPin.find(e->name);
                    if (itPin != servoObjPin.end()) {
                        board.setServoAngle(itPin->second, ang);
                    } else {
                        board.actuators_.servoAngleDeg = ang;
                    }
                    return SkValue::fromInt(0);
                }
                if (e->member == "init" || e->member == "begin") {
                    board.actuators_.i2cActive = true;
                    return SkValue::fromInt(0);
                }
                if (e->member == "backlight") {
                    board.actuators_.i2cActive = true;
                    board.actuators_.lcdBacklight = true;
                    return SkValue::fromInt(0);
                }
                if (e->member == "noBacklight") {
                    board.actuators_.i2cActive = true;
                    board.actuators_.lcdBacklight = false;
                    return SkValue::fromInt(0);
                }
                if (e->member == "clear") {
                    board.actuators_.i2cActive = true;
                    lcdBuf0.assign(16, ' ');
                    lcdBuf1.assign(16, ' ');
                    lcdCol = 0; lcdRow = 0;
                    board.setLcdLines(lcdBuf0, lcdBuf1);
                    return SkValue::fromInt(0);
                }
                if (e->member == "setCursor" && a.size() >= 2) {
                    lcdCol = std::clamp(static_cast<int>(std::llround(a[0].num)), 0, 15);
                    lcdRow = std::clamp(static_cast<int>(std::llround(a[1].num)), 0, 1);
                    return SkValue::fromInt(0);
                }
                if (e->member == "print" && !a.empty()) {
                    const int dec = (a.size() >= 2) ? static_cast<int>(std::llround(a[1].num)) : -1;
                    const std::string s = a[0].toString(dec);
                    std::string& row = (lcdRow == 0) ? lcdBuf0 : lcdBuf1;
                    for (char ch : s) {
                        if (lcdCol < 16) row[static_cast<std::size_t>(lcdCol++)] = ch;
                    }
                    board.setLcdLines(lcdBuf0, lcdBuf1);
                    return SkValue::fromInt(static_cast<long long>(s.size()));
                }
                return SkValue::fromInt(0);
            }
            case Expr::Kind::Call: {
                std::vector<SkValue> a;
                a.reserve(e->args.size());
                for (const auto& arg : e->args) a.push_back(evalExpr(arg.get(), board, yieldedDelay));

                if (e->name == "pinMode" && a.size() >= 2) {
                    const int pin = static_cast<int>(std::llround(a[0].num));
                    const int m = static_cast<int>(std::llround(a[1].num));
                    const PinMode pm = (m == 1) ? PinMode::Output : (m == 2 ? PinMode::InputPullup : PinMode::Input);
                    board.pinMode(pin, pm);
                    return SkValue::fromInt(0);
                }
                if (e->name == "digitalWrite" && a.size() >= 2) {
                    board.digitalWrite(static_cast<int>(std::llround(a[0].num)), a[1].truthy());
                    return SkValue::fromInt(0);
                }
                if (e->name == "digitalRead" && a.size() >= 1) {
                    return SkValue::fromInt(board.digitalRead(static_cast<int>(std::llround(a[0].num))) ? 1 : 0);
                }
                if (e->name == "analogWrite" && a.size() >= 2) {
                    board.analogWrite(static_cast<int>(std::llround(a[0].num)),
                                      static_cast<int>(std::llround(a[1].num)));
                    return SkValue::fromInt(0);
                }
                if (e->name == "analogRead" && a.size() >= 1) {
                    return SkValue::fromInt(board.analogRead(static_cast<int>(std::llround(a[0].num))));
                }
                if (e->name == "delay" && a.size() >= 1) {
                    const double ms = std::max(0.0, a[0].num);
                    if (ms > 0.0) {
                        delayRemainingSec += ms * 1e-3;
                        yieldedDelay = true;
                    }
                    return SkValue::fromInt(0);
                }
                if (e->name == "delayMicroseconds" && a.size() >= 1) {
                    const double us = std::max(0.0, a[0].num);
                    if (us > 0.0) {
                        delayRemainingSec += us * 1e-6;
                        yieldedDelay = true;
                    }
                    return SkValue::fromInt(0);
                }
                if (e->name == "millis") {
                    return SkValue::fromInt(static_cast<long long>(std::llround(board.simTimeSec() * 1000.0)));
                }
                if (e->name == "micros") {
                    return SkValue::fromInt(static_cast<long long>(std::llround(board.simTimeSec() * 1e6)));
                }
                if (e->name == "map" && a.size() >= 5) {
                    const double x = a[0].num, inMin = a[1].num, inMax = a[2].num, outMin = a[3].num, outMax = a[4].num;
                    if (std::fabs(inMax - inMin) < 1e-12) return SkValue::fromInt(static_cast<long long>(std::llround(outMin)));
                    const double mapped = (x - inMin) * (outMax - outMin) / (inMax - inMin) + outMin;
                    return SkValue::fromInt(static_cast<long long>(std::trunc(mapped)));
                }
                if (e->name == "constrain" && a.size() >= 3) {
                    return SkValue::fromDouble(std::clamp(a[0].num, a[1].num, a[2].num));
                }
                if (e->name == "min" && a.size() >= 2) {
                    return SkValue::fromDouble(std::min(a[0].num, a[1].num));
                }
                if (e->name == "max" && a.size() >= 2) {
                    return SkValue::fromDouble(std::max(a[0].num, a[1].num));
                }
                if (e->name == "abs" && a.size() >= 1) {
                    return SkValue::fromDouble(std::fabs(a[0].num));
                }
                if (e->name == "sqrt" && a.size() >= 1) {
                    return SkValue::fromDouble(a[0].num >= 0.0 ? std::sqrt(a[0].num) : 0.0);
                }
                if (e->name == "log" && a.size() >= 1) {
                    return SkValue::fromDouble(a[0].num > 0.0 ? std::log(a[0].num) : 0.0);
                }
                if (e->name == "pow" && a.size() >= 2) {
                    return SkValue::fromDouble(std::pow(a[0].num, a[1].num));
                }
                if (e->name == "tone" && a.size() >= 2) {
                    const int pin = static_cast<int>(std::llround(a[0].num));
                    board.pinMode(pin, PinMode::Output);
                    board.analogWrite(pin, 128);
                    board.actuators_.buzzerOn = true;
                    board.actuators_.buzzerFreqHz = std::max(0.0, a[1].num);
                    return SkValue::fromInt(0);
                }
                if (e->name == "noTone" && a.size() >= 1) {
                    const int pin = static_cast<int>(std::llround(a[0].num));
                    board.digitalWrite(pin, false);
                    board.actuators_.buzzerOn = false;
                    board.actuators_.buzzerFreqHz = 0.0;
                    return SkValue::fromInt(0);
                }
                // User-defined helper function (synchronous)
                auto fnIt = funcs.find(e->name);
                if (fnIt != funcs.end() && fnIt->second.body) {
                    std::unordered_map<std::string, SkValue> saved;
                    for (std::size_t idx = 0; idx < fnIt->second.params.size(); ++idx) {
                        const auto& p = fnIt->second.params[idx];
                        if (vars.count(p)) saved[p] = vars[p];
                        vars[p] = (idx < a.size()) ? a[idx] : SkValue::fromInt(0);
                    }
                    SkValue ret = SkValue::fromInt(0);
                    bool returned = false;
                    int budget = 5000;
                    execSyncStmt(fnIt->second.body.get(), board, ret, returned, yieldedDelay, budget);
                    for (const auto& p : fnIt->second.params) {
                        if (saved.count(p)) vars[p] = saved[p];
                        else vars.erase(p);
                    }
                    return ret;
                }
                return SkValue::fromInt(0);
            }
        }
        return SkValue::fromInt(0);
    }

    void execSyncStmt(const Stmt* s, ArduinoUno& board, SkValue& retVal, bool& returned,
                      bool& yieldedDelay, int& budget) {
        if (!s || returned || budget <= 0) return;
        --budget;
        switch (s->kind) {
            case Stmt::Kind::Empty: break;
            case Stmt::Kind::ExprStmt:
                (void)evalExpr(s->expr.get(), board, yieldedDelay);
                break;
            case Stmt::Kind::VarDecl: {
                SkValue v = s->expr ? evalExpr(s->expr.get(), board, yieldedDelay)
                                    : (s->varIsString ? SkValue::fromString("") : SkValue::fromInt(0));
                if (s->varIsInt && v.kind == SkValue::Kind::Number) {
                    v.num = std::trunc(v.num);
                    v.isInt = true;
                }
                vars[s->varName] = std::move(v);
                break;
            }
            case Stmt::Kind::Block:
                for (const auto& st : s->body) {
                    execSyncStmt(st.get(), board, retVal, returned, yieldedDelay, budget);
                    if (returned || budget <= 0) break;
                }
                break;
            case Stmt::Kind::If: {
                const SkValue c = evalExpr(s->cond.get(), board, yieldedDelay);
                if (c.truthy()) execSyncStmt(s->thenBranch.get(), board, retVal, returned, yieldedDelay, budget);
                else if (s->elseBranch) execSyncStmt(s->elseBranch.get(), board, retVal, returned, yieldedDelay, budget);
                break;
            }
            case Stmt::Kind::While: {
                int guard = 0;
                while (!returned && budget > 0 && guard++ < 5000 &&
                       evalExpr(s->cond.get(), board, yieldedDelay).truthy()) {
                    execSyncStmt(s->thenBranch.get(), board, retVal, returned, yieldedDelay, budget);
                }
                break;
            }
            case Stmt::Kind::For: {
                execSyncStmt(s->init.get(), board, retVal, returned, yieldedDelay, budget);
                int guard = 0;
                while (!returned && budget > 0 && guard++ < 5000 &&
                       (!s->cond || evalExpr(s->cond.get(), board, yieldedDelay).truthy())) {
                    execSyncStmt(s->thenBranch.get(), board, retVal, returned, yieldedDelay, budget);
                    if (returned || budget <= 0) break;
                    if (s->step) (void)evalExpr(s->step.get(), board, yieldedDelay);
                }
                break;
            }
            case Stmt::Kind::Return:
                retVal = s->expr ? evalExpr(s->expr.get(), board, yieldedDelay) : SkValue::fromInt(0);
                returned = true;
                break;
        }
    }

    // Push a statement onto the resumable frame stack
    void pushStmt(const Stmt* s, ArduinoUno& board, bool& yieldedDelay) {
        if (!s) return;
        switch (s->kind) {
            case Stmt::Kind::Empty:
                return;
            case Stmt::Kind::ExprStmt:
                (void)evalExpr(s->expr.get(), board, yieldedDelay);
                return;
            case Stmt::Kind::VarDecl: {
                SkValue v = s->expr ? evalExpr(s->expr.get(), board, yieldedDelay)
                                    : (s->varIsString ? SkValue::fromString("") : SkValue::fromInt(0));
                if (s->varIsInt && v.kind == SkValue::Kind::Number) {
                    v.num = std::trunc(v.num);
                    v.isInt = true;
                }
                vars[s->varName] = std::move(v);
                return;
            }
            case Stmt::Kind::Block:
                stack.push_back(Frame{FrameKind::Block, s, 0, 0, 0});
                return;
            case Stmt::Kind::If: {
                const SkValue c = evalExpr(s->cond.get(), board, yieldedDelay);
                if (c.truthy()) pushStmt(s->thenBranch.get(), board, yieldedDelay);
                else if (s->elseBranch) pushStmt(s->elseBranch.get(), board, yieldedDelay);
                return;
            }
            case Stmt::Kind::While:
                stack.push_back(Frame{FrameKind::While, s, 0, 0, 0});
                return;
            case Stmt::Kind::For:
                stack.push_back(Frame{FrameKind::For, s, 0, 0, 0});
                return;
            case Stmt::Kind::Return:
                stack.clear();
                return;
        }
    }

    void runUntilYieldOrEmpty(ArduinoUno& board, int maxSteps = 5000) {
        int steps = 0;
        while (!stack.empty() && steps++ < maxSteps) {
            bool yieldedDelay = false;
            Frame& top = stack.back();
            if (top.kind == FrameKind::Block) {
                if (top.idx >= top.stmt->body.size()) {
                    stack.pop_back();
                    continue;
                }
                const Stmt* nextStmt = top.stmt->body[top.idx++].get();
                pushStmt(nextStmt, board, yieldedDelay);
            } else if (top.kind == FrameKind::While) {
                if (top.iterGuard++ >= 5000 || !evalExpr(top.stmt->cond.get(), board, yieldedDelay).truthy()) {
                    stack.pop_back();
                    continue;
                }
                const Stmt* body = top.stmt->thenBranch.get();
                pushStmt(body, board, yieldedDelay);
            } else if (top.kind == FrameKind::For) {
                if (top.forState == 0) {
                    top.forState = 1;
                    const Stmt* initStmt = top.stmt->init.get();
                    if (initStmt) {
                        pushStmt(initStmt, board, yieldedDelay);
                        if (yieldedDelay) return;
                        continue;
                    }
                } else if (top.forState == 2) {
                    top.forState = 1;
                    if (top.stmt->step) {
                        (void)evalExpr(top.stmt->step.get(), board, yieldedDelay);
                        if (yieldedDelay) return;
                    }
                }
                if (top.iterGuard++ >= 5000 ||
                    (top.stmt->cond && !evalExpr(top.stmt->cond.get(), board, yieldedDelay).truthy())) {
                    stack.pop_back();
                    continue;
                }
                top.forState = 2;
                const Stmt* body = top.stmt->thenBranch.get();
                pushStmt(body, board, yieldedDelay);
            }
            if (yieldedDelay) return;
        }
    }

    void step(ArduinoUno& board, double dtSec) {
        if (!compiled) return;

        // 1. Run top-level statements (global variable initializers OR bare user snippet) once
        if (!topDone) {
            topDone = true;
            for (const auto& st : topStmts) {
                bool dummyDelay = false;
                pushStmt(st.get(), board, dummyDelay);
                runUntilYieldOrEmpty(board);
            }
        }

        // 2. Run setup() once if defined
        if (!setupDone) {
            setupDone = true;
            auto it = funcs.find("setup");
            if (it != funcs.end() && it->second.body) {
                bool dummyDelay = false;
                pushStmt(it->second.body.get(), board, dummyDelay);
                runUntilYieldOrEmpty(board);
            }
        }

        // 3. Advance cooperative delay timer and resume / invoke loop()
        double budgetSec = std::max(0.0, dtSec);
        int loopIterationsThisStep = 0;
        constexpr int kMaxLoopIterationsPerStep = 100;

        while (true) {
            if (delayRemainingSec > 0.0) {
                if (budgetSec < delayRemainingSec) {
                    delayRemainingSec -= budgetSec;
                    return;
                }
                budgetSec -= delayRemainingSec;
                delayRemainingSec = 0.0;
            }

            if (!stack.empty()) {
                runUntilYieldOrEmpty(board);
                if (delayRemainingSec > 0.0) continue;
            }

            auto loopIt = funcs.find("loop");
            if (loopIt == funcs.end() || !loopIt->second.body) {
                return; // Bare snippet or setup-only sketch finished cleanly
            }

            if (loopIterationsThisStep >= kMaxLoopIterationsPerStep) {
                return;
            }
            ++loopIterationsThisStep;

            bool yieldedDelay = false;
            pushStmt(loopIt->second.body.get(), board, yieldedDelay);
            runUntilYieldOrEmpty(board);

            // If loop() did NOT invoke delay(), execute one clean pass per step() call
            if (delayRemainingSec <= 0.0) {
                return;
            }
        }
    }
};

// ============================================================================
// ArduinoUno Board Implementation
// ============================================================================

ArduinoUno::ArduinoUno() : sketchRt_(std::make_unique<SketchRuntime>()) {
    initDefaultPins();
    reset();
}

ArduinoUno::~ArduinoUno() = default;

ArduinoUno::ArduinoUno(const ArduinoUno& other)
    : sketchRt_(std::make_unique<SketchRuntime>()),
      avr_(other.avr_),
      pins_(other.pins_),
      externalDriven_(other.externalDriven_),
      sensors_(other.sensors_),
      actuators_(other.actuators_),
      activeSketchId_(other.activeSketchId_),
      customSketchSource_(other.customSketchSource_),
      simTimeSec_(other.simTimeSec_),
      blinkPeriodSec_(other.blinkPeriodSec_),
      lastLogTimeSec_(other.lastLogTimeSec_),
      sketchSetupDone_(other.sketchSetupDone_),
      blinkState_(other.blinkState_),
      blinkAccumSec_(other.blinkAccumSec_),
      lastAlarmActive_(other.lastAlarmActive_),
      maxCyclesPerStep_(other.maxCyclesPerStep_) {
    if (!customSketchSource_.empty()) {
        std::string ignoredErr;
        sketchRt_->compile(customSketchSource_, ignoredErr);
    }
}

ArduinoUno& ArduinoUno::operator=(const ArduinoUno& other) {
    if (this == &other) return *this;
    ArduinoUno copy(other);
    *this = std::move(copy);
    return *this;
}

ArduinoUno::ArduinoUno(ArduinoUno&& other) noexcept = default;
ArduinoUno& ArduinoUno::operator=(ArduinoUno&& other) noexcept = default;

void ArduinoUno::initDefaultPins() {
    for (int i = 0; i < kNumPins; ++i) {
        auto& p = pins_[static_cast<std::size_t>(i)];
        p = PinElectricalSpec{};
        p.pinIndex = i;
        p.name = pinNameFromIndex(i);
        p.mode = (i >= 14) ? PinMode::AnalogInput : PinMode::Input;
        p.digitalHigh = false;
        p.pwmDuty = 0.0;
        p.theveninV = 0.0;
        p.theveninR = kInputImpedanceOhm;
        p.measuredVoltage = 0.0;
        p.measuredCurrentA = 0.0;
        p.overcurrentFault = false;
    }
}

void ArduinoUno::reset() {
    const bool keepFlash = (activeSketchId_ == "custom_hex");
    avr_.reset(!keepFlash);
    initDefaultPins();
    externalDriven_.fill(false);
    actuators_ = ActuatorState{};
    actuators_.lcdLine0 = formatLcdLine("ARDUINO UNO LAB");
    actuators_.lcdLine1 = formatLcdLine("READY");
    simTimeSec_ = 0.0;
    lastLogTimeSec_ = -1.0;
    sketchSetupDone_ = false;
    blinkState_ = false;
    blinkAccumSec_ = 0.0;
    lastAlarmActive_ = false;
    if (sketchRt_) {
        sketchRt_->resetExecution();
    }
}

std::vector<std::string> ArduinoUno::builtinSketchIds() {
    return {
        "blink_d13",
        "pwm_fade_d9",
        "adc_voltmeter_a0",
        "ntc_temp_alarm",
        "hcsr04_servo_radar",
        "dl_p2_i2c_servos_l298n",
        kP2Course,
        "custom_hex"
    };
}

bool ArduinoUno::selectSketch(const std::string& sketchId) {
    const auto ids = builtinSketchIds();
    const bool known = (std::find(ids.begin(), ids.end(), sketchId) != ids.end()) ||
                       (sketchId == "custom_sketch");
    if (!known) return false;
    activeSketchId_ = sketchId;
    reset();
    return true;
}

const std::string& ArduinoUno::activeSketchId() const {
    return activeSketchId_;
}

bool ArduinoUno::loadIntelHex(const std::string& hexText, std::string& errOut) {
    if (!avr_.loadIntelHex(hexText, errOut)) {
        return false;
    }
    activeSketchId_ = "custom_hex";
    initDefaultPins();
    externalDriven_.fill(false);
    actuators_ = ActuatorState{};
    actuators_.lcdLine0 = formatLcdLine("ATMEGA328P HEX");
    actuators_.lcdLine1 = formatLcdLine("RUNNING...");
    simTimeSec_ = 0.0;
    sketchSetupDone_ = true;
    return true;
}

bool ArduinoUno::loadSketchSource(const std::string& code, std::string& errOut) {
    if (!sketchRt_->compile(code, errOut)) {
        return false;
    }
    customSketchSource_ = code;
    activeSketchId_ = "custom_sketch";
    reset();
    return true;
}

const std::string& ArduinoUno::sketchSource() const {
    return customSketchSource_;
}

std::vector<std::uint16_t> ArduinoUno::assembleBlinkLed13Hex(std::string& outIntelHex) {
    return assembleBlinkLed13Hex(outIntelHex, 4000);
}

std::vector<std::uint16_t> ArduinoUno::assembleBlinkLed13Hex(std::string& outIntelHex,
                                                             std::uint16_t delayLoops) {
    // Authentic ATmega328P AVR machine-code program:
    //  1. Initialize SP = 0x08FF (RAMEND)
    //  2. Configure PB5 (D13) as OUTPUT: DDRB |= (1<<5)
    //  3. Set PB5 (D13) HIGH: PORTB |= (1<<5)
    //  4. Transmit "OK\n" over UART0 (UDR0=0xC6, polling UCSR0A=0xC0 bit 5 UDRE0) via RCALL uart_tx
    //  5. Infinite toggle loop: delay (R24:R25 countdown), then toggle PORTB bit 5 via EOR
    std::vector<std::uint16_t> w;

    // 0x0000: SP = 0x08FF
    w.push_back(avrLdi(16, 0x08));
    w.push_back(avrOut(0x3E, 16)); // SPH (I/O 0x3E = Data 0x5E)
    w.push_back(avrLdi(16, 0xFF));
    w.push_back(avrOut(0x3D, 16)); // SPL (I/O 0x3D = Data 0x5D)

    // DDRB |= (1<<5); PORTB |= (1<<5)
    w.push_back(avrSbi(0x04, 5)); // DDRB  (I/O 0x04 = Data 0x24)
    w.push_back(avrSbi(0x05, 5)); // PORTB (I/O 0x05 = Data 0x25)

    // Placeholders for 3x RCALL uart_tx (we will patch exact relative offsets once uart_tx addr is known)
    w.push_back(avrLdi(16, static_cast<std::uint8_t>('O')));
    const std::size_t callO = w.size();
    w.push_back(0x0000);

    w.push_back(avrLdi(16, static_cast<std::uint8_t>('K')));
    const std::size_t callK = w.size();
    w.push_back(0x0000);

    w.push_back(avrLdi(16, static_cast<std::uint8_t>('\n')));
    const std::size_t callNl = w.size();
    w.push_back(0x0000);

    // Main loop: R17 = 0x20 (PB5 mask)
    w.push_back(avrLdi(17, 0x20));
    const std::size_t mainLoopAddr = w.size();

    const std::uint16_t loops = (delayLoops == 0) ? 1u : delayLoops;
    w.push_back(avrLdi(24, static_cast<std::uint8_t>(loops & 0xFFu)));
    w.push_back(avrLdi(25, static_cast<std::uint8_t>((loops >> 8) & 0xFFu)));

    // Delay countdown loop: SBIW R24, 1; BRNE -2
    w.push_back(avrSbiw(0, 1));
    w.push_back(avrBrne(-2));

    // Toggle PB5 on PORTB
    w.push_back(avrIn(16, 0x05));
    w.push_back(avrEor(16, 17));
    w.push_back(avrOut(0x05, 16));

    // RJMP mainLoopAddr
    const std::int16_t loopRel = static_cast<std::int16_t>(
        static_cast<int>(mainLoopAddr) - static_cast<int>(w.size() + 1));
    w.push_back(avrRjmp(loopRel));

    // Subroutine uart_tx: polls UCSR0A (0xC0) bit 5 (UDRE0), writes R16 to UDR0 (0xC6), returns
    const std::size_t uartTxAddr = w.size();
    emitLds(w, 18, AvrCore::REG_UCSR0A); // 2 words
    w.push_back(avrSbrs(18, 5));         // skip RJMP if UDRE0 == 1
    w.push_back(avrRjmp(-4));            // loop back to LDS R18, UCSR0A
    emitSts(w, AvrCore::REG_UDR0, 16);   // 2 words
    w.push_back(avrRet());

    // Patch RCALL offsets
    auto patchCall = [&](std::size_t callPos) {
        const std::int16_t rel = static_cast<std::int16_t>(
            static_cast<int>(uartTxAddr) - static_cast<int>(callPos + 1));
        w[callPos] = avrRcall(rel);
    };
    patchCall(callO);
    patchCall(callK);
    patchCall(callNl);

    outIntelHex = AvrCore::encodeIntelHex(w, 0);
    return w;
}

int ArduinoUno::pinIndexFromName(const std::string& pinName) {
    std::string s = toUpperAscii(trimAscii(pinName));
    if (s.rfind("ARD:", 0) == 0) s = s.substr(4);
    if (s.empty()) return -1;
    if (s[0] == 'D' && s.size() >= 2) {
        char* end = nullptr;
        const long v = std::strtol(s.c_str() + 1, &end, 10);
        if (end && *end == '\0' && v >= 0 && v <= 19) return static_cast<int>(v);
        return -1;
    }
    if (s[0] == 'A' && s.size() >= 2) {
        char* end = nullptr;
        const long v = std::strtol(s.c_str() + 1, &end, 10);
        if (end && *end == '\0' && v >= 0 && v <= 5) return static_cast<int>(14 + v);
        return -1;
    }
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (end && *end == '\0' && v >= 0 && v <= 19) return static_cast<int>(v);
    return -1;
}

std::string ArduinoUno::pinNameFromIndex(int pinIndex) {
    if (pinIndex >= 0 && pinIndex <= 13) return "D" + std::to_string(pinIndex);
    if (pinIndex >= 14 && pinIndex <= 19) return "A" + std::to_string(pinIndex - 14);
    return "";
}

void ArduinoUno::updatePinElectricalFromState(int pinIndex) {
    if (pinIndex < 0 || pinIndex >= kNumPins) return;
    auto& p = pins_[static_cast<std::size_t>(pinIndex)];
    switch (p.mode) {
        case PinMode::Output:
            p.pwmDuty = p.digitalHigh ? 1.0 : 0.0;
            p.theveninV = p.digitalHigh ? kRail5V : 0.0;
            p.theveninR = kOutputImpedanceOhm;
            break;
        case PinMode::PwmOutput:
            p.pwmDuty = std::clamp(p.pwmDuty, 0.0, 1.0);
            p.digitalHigh = (p.pwmDuty >= 0.5);
            p.theveninV = kRail5V * p.pwmDuty;
            p.theveninR = kOutputImpedanceOhm;
            break;
        case PinMode::InputPullup:
            p.pwmDuty = 0.0;
            p.theveninV = kRail5V;
            p.theveninR = kPullupImpedanceOhm;
            break;
        case PinMode::Input:
        case PinMode::AnalogInput:
            p.pwmDuty = 0.0;
            p.theveninV = 0.0;
            p.theveninR = kInputImpedanceOhm;
            break;
    }
    if (!externalDriven_[static_cast<std::size_t>(pinIndex)]) {
        p.measuredVoltage = p.theveninV;
    }
}

void ArduinoUno::syncAvrExternalInputs() {
    std::uint8_t extB = 0, extC = 0, extD = 0;
    std::uint8_t maskB = 0, maskC = 0, maskD = 0;
    for (int i = 0; i < kNumPins; ++i) {
        int port = 0, bit = 0;
        if (!pinToAvrPortBit(i, port, bit)) continue;
        const bool driven = externalDriven_[static_cast<std::size_t>(i)];
        const bool high = pins_[static_cast<std::size_t>(i)].measuredVoltage >= 2.5;
        if (driven) {
            const std::uint8_t m = static_cast<std::uint8_t>(1u << bit);
            if (port == 0) { maskD |= m; if (high) extD |= m; }
            else if (port == 1) { maskB |= m; if (high) extB |= m; }
            else { maskC |= m; if (high) extC |= m; }
        }
    }
    avr_.setExternalPortInputs(extB, extC, extD, maskB, maskC, maskD);
    for (int ch = 0; ch < 6; ++ch) {
        avr_.setAnalogInputVolts(ch, resolvedAnalogVolts(ch));
    }
}

void ArduinoUno::syncPinsFromAvr() {
    for (int i = 0; i < kNumPins; ++i) {
        int port = 0, bit = 0;
        if (!pinToAvrPortBit(i, port, bit)) continue;
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << bit);
        const bool isOut = (avr_.readData(portDdrAddr(port)) & mask) != 0;
        const bool portHigh = (avr_.readData(portOutAddr(port)) & mask) != 0;

        auto& p = pins_[static_cast<std::size_t>(i)];
        if (isOut) {
            bool pwmEn = false;
            const double duty = avr_.pwmDutyForPin(i, pwmEn);
            if (pwmEn) {
                p.mode = PinMode::PwmOutput;
                p.pwmDuty = duty;
                p.digitalHigh = (duty >= 0.5);
            } else {
                p.mode = PinMode::Output;
                p.digitalHigh = portHigh;
                p.pwmDuty = portHigh ? 1.0 : 0.0;
            }
        } else {
            if (portHigh) {
                p.mode = PinMode::InputPullup;
            } else {
                p.mode = (i >= 14) ? PinMode::AnalogInput : PinMode::Input;
            }
            p.digitalHigh = externalDriven_[static_cast<std::size_t>(i)]
                                ? (p.measuredVoltage >= 2.5)
                                : portHigh;
            p.pwmDuty = 0.0;
        }
        updatePinElectricalFromState(i);
    }

    // Sync hardware TWI (I2C) PCF8574 + HD44780 LCD state from AvrCore
    if (avr_.twiActive()) {
        actuators_.i2cActive = true;
        actuators_.lcdI2cAddr = avr_.lcdI2cAddress();
        actuators_.lcdBacklight = avr_.lcdBacklight();
        actuators_.lcdLine0 = formatLcdLine(avr_.lcdLine0());
        actuators_.lcdLine1 = formatLcdLine(avr_.lcdLine1());
        actuators_.i2cBusLog = avr_.twiBusLog();
    }

    const bool l298nBound = l298nIn1Pin_ >= 0 && l298nIn2Pin_ >= 0 && l298nEnaPin_ >= 0;
    // In HEX mode GPIO pulse width is telemetry, not pin intent. Infer only a
    // live train near the modeled 20 ms servo period, never the bound motor ENA
    // or a PORT latch overridden by an AVR hardware PWM channel.
    constexpr auto minPeriodCycles = 16 * kClockHz / 1000;
    constexpr auto maxPeriodCycles = 24 * kClockHz / 1000;
    constexpr auto maxPulseAgeCycles = 27 * kClockHz / 1000;
    auto looksLikeServo = [&](int pin) {
        if (l298nBound && pin == l298nEnaPin_) return false;
        if (pin < 0 || pin >= kNumPins || pins_[static_cast<std::size_t>(pin)].mode != PinMode::Output)
            return false;
        const auto timing = avr_.gpioPulseTiming(pin);
        return timing.valid && timing.periodCycles >= minPeriodCycles &&
               timing.periodCycles <= maxPeriodCycles && avr_.totalCycles >= timing.riseCycle &&
               avr_.totalCycles - timing.riseCycle <= maxPulseAgeCycles;
    };
    std::erase_if(actuators_.servoAnglesByPin, [&](const auto& entry) {
        return !looksLikeServo(entry.first);
    });
    actuators_.servoAngleDeg = 90.0;
    for (const auto& [pin, pulseUs] : avr_.servoPulseUsByPin()) {
        if (!looksLikeServo(pin)) continue;
        const double ang = std::clamp((pulseUs - 500.0) / 2000.0 * 180.0, 0.0, 180.0);
        actuators_.servoAnglesByPin[pin] = ang;
        actuators_.servoAngleDeg = ang;
    }

    // Sync L298N H-bridge motor state if bound to AVR pins
    if (l298nBound) {
        const bool in1 = digitalRead(l298nIn1Pin_);
        const bool in2 = digitalRead(l298nIn2Pin_);
        const auto& enaP = pins_[static_cast<std::size_t>(l298nEnaPin_)];
        const double duty = (enaP.mode == PinMode::PwmOutput) ? enaP.pwmDuty : (enaP.digitalHigh ? 1.0 : 0.0);
        setL298nState(in1, in2, duty);
    }
}

void ArduinoUno::pinMode(int pin, PinMode mode) {
    if (pin < 0 || pin >= kNumPins) return;
    if (activeSketchId_ != "custom_hex") actuators_.servoAnglesByPin.erase(pin);
    int port = 0, bit = 0;
    if (pinToAvrPortBit(pin, port, bit)) {
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << bit);
        const std::uint16_t ddrAddr = portDdrAddr(port);
        const std::uint16_t portAddr = portOutAddr(port);
        if (mode == PinMode::Output || mode == PinMode::PwmOutput) {
            avr_.writeData(ddrAddr, static_cast<std::uint8_t>(avr_.readData(ddrAddr) | mask));
        } else {
            avr_.writeData(ddrAddr, static_cast<std::uint8_t>(avr_.readData(ddrAddr) & ~mask));
            if (mode == PinMode::InputPullup) {
                avr_.writeData(portAddr, static_cast<std::uint8_t>(avr_.readData(portAddr) | mask));
            } else {
                avr_.writeData(portAddr, static_cast<std::uint8_t>(avr_.readData(portAddr) & ~mask));
            }
        }
    }
    auto& p = pins_[static_cast<std::size_t>(pin)];
    p.mode = mode;
    if (mode == PinMode::InputPullup) p.digitalHigh = true;
    else if (mode == PinMode::Input || mode == PinMode::AnalogInput) p.digitalHigh = false;
    updatePinElectricalFromState(pin);
}

void ArduinoUno::digitalWrite(int pin, bool high) {
    if (pin < 0 || pin >= kNumPins) return;
    if (activeSketchId_ != "custom_hex") actuators_.servoAnglesByPin.erase(pin);
    auto& p = pins_[static_cast<std::size_t>(pin)];
    if (p.mode == PinMode::PwmOutput) {
        p.mode = PinMode::Output;
        // Disable timer COM bits on this pin in AvrCore
        if (pin == 6) avr_.writeData(AvrCore::REG_TCCR0A, static_cast<std::uint8_t>(avr_.readData(AvrCore::REG_TCCR0A) & ~0xC0u));
        else if (pin == 5) avr_.writeData(AvrCore::REG_TCCR0A, static_cast<std::uint8_t>(avr_.readData(AvrCore::REG_TCCR0A) & ~0x30u));
        else if (pin == 9) avr_.writeData(AvrCore::REG_TCCR1A, static_cast<std::uint8_t>(avr_.readData(AvrCore::REG_TCCR1A) & ~0xC0u));
        else if (pin == 10) avr_.writeData(AvrCore::REG_TCCR1A, static_cast<std::uint8_t>(avr_.readData(AvrCore::REG_TCCR1A) & ~0x30u));
        else if (pin == 11) avr_.writeData(AvrCore::REG_TCCR2A, static_cast<std::uint8_t>(avr_.readData(AvrCore::REG_TCCR2A) & ~0xC0u));
        else if (pin == 3) avr_.writeData(AvrCore::REG_TCCR2A, static_cast<std::uint8_t>(avr_.readData(AvrCore::REG_TCCR2A) & ~0x30u));
    } else if (p.mode == PinMode::Input || p.mode == PinMode::InputPullup) {
        // Real AVR behavior: writing HIGH to an INPUT pin enables internal pull-up
        p.mode = high ? PinMode::InputPullup : PinMode::Input;
    }

    p.digitalHigh = high;
    int port = 0, bit = 0;
    if (pinToAvrPortBit(pin, port, bit)) {
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << bit);
        const std::uint16_t portAddr = portOutAddr(port);
        const std::uint8_t cur = avr_.readData(portAddr);
        avr_.writeData(portAddr, high ? static_cast<std::uint8_t>(cur | mask)
                                      : static_cast<std::uint8_t>(cur & ~mask));
    }
    updatePinElectricalFromState(pin);
}

bool ArduinoUno::digitalRead(int pin) const {
    if (pin < 0 || pin >= kNumPins) return false;
    const auto& p = pins_[static_cast<std::size_t>(pin)];
    if (p.mode == PinMode::Output) return p.digitalHigh;
    if (p.mode == PinMode::PwmOutput) return p.pwmDuty >= 0.5;
    if (externalDriven_[static_cast<std::size_t>(pin)]) {
        return p.measuredVoltage >= 2.5;
    }
    return p.mode == PinMode::InputPullup;
}

void ArduinoUno::analogWrite(int pin, int value0to255) {
    if (pin < 0 || pin >= kNumPins) return;
    const int val = std::clamp(value0to255, 0, 255);
    const bool isPwmCapable = (pin == 3 || pin == 5 || pin == 6 || pin == 9 || pin == 10 || pin == 11);
    if (!isPwmCapable) {
        pinMode(pin, PinMode::Output);
        digitalWrite(pin, val >= 128);
        return;
    }

    pinMode(pin, PinMode::Output);
    auto& p = pins_[static_cast<std::size_t>(pin)];
    p.mode = PinMode::PwmOutput;
    p.pwmDuty = static_cast<double>(val) / 255.0;
    p.digitalHigh = (val >= 128);

    const std::uint8_t u8 = static_cast<std::uint8_t>(val);
    switch (pin) {
        case 6:
            avr_.writeData(AvrCore::REG_TCCR0A, static_cast<std::uint8_t>((avr_.readData(AvrCore::REG_TCCR0A) & ~0xC0u) | 0x83u));
            avr_.writeData(AvrCore::REG_OCR0A, u8);
            break;
        case 5:
            avr_.writeData(AvrCore::REG_TCCR0A, static_cast<std::uint8_t>((avr_.readData(AvrCore::REG_TCCR0A) & ~0x30u) | 0x23u));
            avr_.writeData(AvrCore::REG_OCR0B, u8);
            break;
        case 9:
            avr_.writeData(AvrCore::REG_TCCR1A, static_cast<std::uint8_t>((avr_.readData(AvrCore::REG_TCCR1A) & ~0xC0u) | 0x81u));
            avr_.writeData(AvrCore::REG_OCR1AH, 0);
            avr_.writeData(AvrCore::REG_OCR1AL, u8);
            break;
        case 10:
            avr_.writeData(AvrCore::REG_TCCR1A, static_cast<std::uint8_t>((avr_.readData(AvrCore::REG_TCCR1A) & ~0x30u) | 0x21u));
            avr_.writeData(AvrCore::REG_OCR1BH, 0);
            avr_.writeData(AvrCore::REG_OCR1BL, u8);
            break;
        case 11:
            avr_.writeData(AvrCore::REG_TCCR2A, static_cast<std::uint8_t>((avr_.readData(AvrCore::REG_TCCR2A) & ~0xC0u) | 0x83u));
            avr_.writeData(AvrCore::REG_OCR2A, u8);
            break;
        case 3:
            avr_.writeData(AvrCore::REG_TCCR2A, static_cast<std::uint8_t>((avr_.readData(AvrCore::REG_TCCR2A) & ~0x30u) | 0x23u));
            avr_.writeData(AvrCore::REG_OCR2B, u8);
            break;
        default:
            break;
    }
    updatePinElectricalFromState(pin);
}

double ArduinoUno::resolvedAnalogVolts(int channel) const {
    if (channel < 0 || channel >= 6) return 0.0;
    const int pinIdx = 14 + channel;
    if (externalDriven_[static_cast<std::size_t>(pinIdx)]) {
        return pins_[static_cast<std::size_t>(pinIdx)].measuredVoltage;
    }
    if (channel == 0 && sensors_.potA0Volts >= 0.0) {
        return sensors_.potA0Volts;
    }
    if (channel == 0 && activeSketchId_ == "ntc_temp_alarm") {
        return ntcDividerVoltage(sensors_.ambientTempC);
    }
    return pins_[static_cast<std::size_t>(pinIdx)].measuredVoltage;
}

int ArduinoUno::analogRead(int analogPinOrChannel) const {
    int ch = -1;
    if (analogPinOrChannel >= 0 && analogPinOrChannel <= 5) ch = analogPinOrChannel;
    else if (analogPinOrChannel >= 14 && analogPinOrChannel <= 19) ch = analogPinOrChannel - 14;
    if (ch < 0) return 0;

    const double vref = avr_.arefVolts() > 0.05 ? avr_.arefVolts() : kRail5V;
    const double v = std::clamp(resolvedAnalogVolts(ch), 0.0, vref);
    return std::clamp<int>(static_cast<int>(std::lround((v / vref) * 1023.0)), 0, 1023);
}

std::vector<PinElectricalSpec> ArduinoUno::electricalPins() const {
    return std::vector<PinElectricalSpec>(pins_.begin(), pins_.end());
}

PinElectricalSpec ArduinoUno::pinSpec(int pinIndex) const {
    if (pinIndex >= 0 && pinIndex < kNumPins) {
        return pins_[static_cast<std::size_t>(pinIndex)];
    }
    return PinElectricalSpec{};
}

PinElectricalSpec ArduinoUno::pinSpec(const std::string& pinName) const {
    return pinSpec(pinIndexFromName(pinName));
}

double ArduinoUno::instantaneousPinVoltage(int pinIndex, double tSec) const {
    if (pinIndex < 0 || pinIndex >= kNumPins) return 0.0;
    const auto& p = pins_[static_cast<std::size_t>(pinIndex)];
    if (p.mode != PinMode::PwmOutput) return p.theveninV;
    if (p.pwmDuty <= 0.0) return 0.0;
    if (p.pwmDuty >= 1.0) return kRail5V;
    if (activeSketchId_ != "custom_hex" && actuators_.servoAnglesByPin.contains(pinIndex)) {
        const double phaseUs = std::fmod(std::max(0.0, tSec) * 1e6, kServoFrameUs);
        return phaseUs < p.pwmDuty * kServoFrameUs ? kRail5V : 0.;
    }
    // Arduino Uno hardware PWM frequencies: Timer0 (D5/D6) ~976.56 Hz, Timer1/2 (D3/D9/D10/D11) ~490.20 Hz
    const double freqHz = (pinIndex == 5 || pinIndex == 6) ? 976.5625 : 490.196078;
    const double phase = std::fmod(std::max(0.0, tSec) * freqHz, 1.0);
    return (phase < p.pwmDuty) ? kRail5V : 0.0;
}

void ArduinoUno::applyExternalPinVoltages(const std::map<std::string, double>& pinVoltages,
                                          const std::map<std::string, double>& pinCurrents) {
    for (const auto& [name, volts] : pinVoltages) {
        const int idx = pinIndexFromName(name);
        if (idx < 0 || idx >= kNumPins) continue;
        auto& p = pins_[static_cast<std::size_t>(idx)];
        externalDriven_[static_cast<std::size_t>(idx)] = true;
        p.measuredVoltage = volts;
        if (p.mode == PinMode::Input || p.mode == PinMode::InputPullup || p.mode == PinMode::AnalogInput) {
            p.digitalHigh = (volts >= 2.5);
        }
        // If current not explicitly given, infer Thevenin pin current
        if (pinCurrents.find(name) == pinCurrents.end()) {
            const double r = std::max(p.theveninR, 1e-3);
            p.measuredCurrentA = (p.theveninV - volts) / r;
            p.overcurrentFault = (std::fabs(p.measuredCurrentA) > kMaxPinCurrentA);
        }
    }

    for (const auto& [name, amps] : pinCurrents) {
        const int idx = pinIndexFromName(name);
        if (idx < 0 || idx >= kNumPins) continue;
        auto& p = pins_[static_cast<std::size_t>(idx)];
        p.measuredCurrentA = amps;
        p.overcurrentFault = (std::fabs(amps) > kMaxPinCurrentA);
    }

    syncAvrExternalInputs();
}

void ArduinoUno::clearExternalPinDrives() {
    externalDriven_.fill(false);
    for (int i = 0; i < kNumPins; ++i) {
        auto& p = pins_[static_cast<std::size_t>(i)];
        p.measuredVoltage = p.theveninV;
        p.measuredCurrentA = 0.0;
        p.overcurrentFault = false;
    }
    syncAvrExternalInputs();
}

SensorEnvironment& ArduinoUno::sensors() { return sensors_; }
const SensorEnvironment& ArduinoUno::sensors() const { return sensors_; }
void ArduinoUno::setSensors(const SensorEnvironment& env) { sensors_ = env; }
const ActuatorState& ArduinoUno::actuators() const { return actuators_; }

void ArduinoUno::clearSerialLog() {
    actuators_.serialLog.clear();
}

void ArduinoUno::appendSerial(const std::string& text) {
    if (text.empty()) return;
    actuators_.serialLog += text;
    if (actuators_.serialLog.size() > kMaxSerialLogBytes) {
        const std::size_t excess = actuators_.serialLog.size() - kMaxSerialLogBytes;
        const std::size_t nl = actuators_.serialLog.find('\n', excess);
        if (nl != std::string::npos && nl + 1 < actuators_.serialLog.size()) {
            actuators_.serialLog.erase(0, nl + 1);
        } else {
            actuators_.serialLog.erase(0, excess);
        }
    }
}

void ArduinoUno::sendUartRx(const std::string& data) {
    for (unsigned char c : data) {
        avr_.pushUartRx(c);
    }
}

void ArduinoUno::setArefVolts(double volts) {
    avr_.setArefVolts(volts);
    (void)avr_.analogInputVolts(0);
}

void ArduinoUno::setLcdI2cAddress(std::uint8_t addr7bit) {
    avr_.setLcdI2cAddress(addr7bit);
    actuators_.lcdI2cAddr = avr_.lcdI2cAddress();
}

std::string ArduinoUno::formatLcdLine(const std::string& text) {
    std::string s = text;
    if (s.size() > 16) s.resize(16);
    else if (s.size() < 16) s.append(16 - s.size(), ' ');
    return s;
}

void ArduinoUno::setLcdLines(const std::string& line0, const std::string& line1) {
    actuators_.lcdLine0 = formatLcdLine(line0);
    actuators_.lcdLine1 = formatLcdLine(line1);
}

void ArduinoUno::setServoAngle(int pin, double angleDeg) {
    const double ang = std::clamp(angleDeg, 0.0, 180.0);
    actuators_.servoAngleDeg = ang;
    if (pin >= 0 && pin < kNumPins) {
        actuators_.servoAnglesByPin[pin] = ang;
        // Codigo.ino uses Servo.attach(pin,500,2500), then Servo.write(int).
        // Logical pulse width in us; no AVR ISR timing or mechanical model.
        const double pulseUs = activeSketchId_ == kP2Course
            ? 500 + (static_cast<int>(ang) * 2000) / 180
            : kServoMinUs + (ang / 180.) * kServoSpanUs;
        const double servoDuty = pulseUs / kServoFrameUs;
        auto& p = pins_[static_cast<std::size_t>(pin)];
        p.mode = PinMode::PwmOutput;
        p.pwmDuty = servoDuty;
        p.digitalHigh = false;
        updatePinElectricalFromState(pin);
    }
}

void ArduinoUno::setL298nState(bool in1, bool in2, double pwmDuty) {
    actuators_.l298nIn1 = in1;
    actuators_.l298nIn2 = in2;
    actuators_.l298nPwm = std::clamp(pwmDuty, 0.0, 1.0);
    if (actuators_.l298nPwm <= 0.01) {
        actuators_.l298nDirection = "STOP";
    } else if (in1 && !in2) {
        actuators_.l298nDirection = "CW";
    } else if (!in1 && in2) {
        actuators_.l298nDirection = "CCW";
    } else if (in1 && in2) {
        actuators_.l298nDirection = "BRAKE";
    } else {
        actuators_.l298nDirection = "STOP";
    }
}

void ArduinoUno::bindL298nPins(int in1Pin, int in2Pin, int enaPin) {
    l298nIn1Pin_ = (in1Pin >= 0 && in1Pin < kNumPins) ? in1Pin : -1;
    l298nIn2Pin_ = (in2Pin >= 0 && in2Pin < kNumPins) ? in2Pin : -1;
    l298nEnaPin_ = (enaPin >= 0 && enaPin < kNumPins) ? enaPin : -1;
}

double ArduinoUno::hcsr04EchoPulseUs() const {
    const double d = std::clamp(sensors_.distanceCm, 2.0, 400.0);
    return d * 58.0;
}

double ArduinoUno::ntcResistanceOhms(double tempC, double r25, double beta) {
    const double tK = std::max(100.0, tempC + 273.15);
    const double t0K = 298.15;
    return r25 * std::exp(beta * (1.0 / tK - 1.0 / t0K));
}

double ArduinoUno::ntcDividerVoltage(double tempC, double vcc, double rFixed, double r25, double beta) {
    const double rNtc = ntcResistanceOhms(tempC, r25, beta);
    return vcc * (rNtc / (rFixed + rNtc));
}

double ArduinoUno::ldrResistanceOhms(double lux) {
    const double clampedLux = std::max(0.1, lux);
    // Standard GL5528 LDR model: ~10 kOhm @ 500 lux, ~100 kOhm @ 18 lux, ~1.5 kOhm @ 7500 lux
    return 10000.0 * std::pow(500.0 / clampedLux, 0.7);
}

AvrCore& ArduinoUno::avr() { return avr_; }
const AvrCore& ArduinoUno::avr() const { return avr_; }
double ArduinoUno::simTimeSec() const { return simTimeSec_; }
void ArduinoUno::setMaxCyclesPerStep(std::uint64_t maxCycles) {
    maxCyclesPerStep_ = std::max<std::uint64_t>(1, maxCycles);
}
void ArduinoUno::setBlinkPeriodSec(double periodSec) {
    blinkPeriodSec_ = std::max(0.02, periodSec);
}

int ArduinoUno::stepSingleInstruction() {
    if (activeSketchId_ == "custom_hex") {
        syncAvrExternalInputs();
        avr_.clearBreakpointHit();
        const int cyc = avr_.halted ? 0 : avr_.stepInstruction();
        simTimeSec_ = static_cast<double>(avr_.totalCycles) / kClockHz;
        const std::string tx = avr_.takeUartTx();
        if (!tx.empty()) appendSerial(tx);
        syncPinsFromAvr();
        return cyc;
    }
    step(0.01);
    return 1;
}

std::string ArduinoUno::debugSnapshotJson() const {
    std::ostringstream oss;
    oss << "{\"sketchId\":\"" << jsonEscape(activeSketchId_) << "\""
        << ",\"pc\":" << avr_.pc
        << ",\"sp\":" << avr_.sp
        << ",\"sreg\":" << static_cast<unsigned>(avr_.sreg)
        << ",\"cycles\":" << avr_.totalCycles
        << ",\"halted\":" << (avr_.halted ? "true" : "false")
        << ",\"hitBreakpoint\":" << (avr_.hitBreakpoint() ? "true" : "false")
        << ",\"lastBreakpointPc\":" << avr_.lastBreakpointPc()
        << ",\"regs\":[";
    for (std::size_t i = 0; i < avr_.regs.size(); ++i) {
        if (i) oss << ',';
        oss << static_cast<unsigned>(avr_.regs[i]);
    }
    oss << "],\"sramPreview\":[";
    for (std::size_t i = 0; i < 32 && i < avr_.sram.size(); ++i) {
        if (i) oss << ',';
        oss << static_cast<unsigned>(avr_.sram[i]);
    }
    oss << "],\"breakpoints\":[";
    bool firstBp = true;
    for (const auto bp : avr_.breakpoints()) {
        if (!firstBp) oss << ',';
        firstBp = false;
        oss << bp;
    }
    oss << "]}";
    return oss.str();
}

void ArduinoUno::step(double dtSec) {
    const double dt = std::isfinite(dtSec) ? std::max(0.0, dtSec) : 0.0;

    if (activeSketchId_ == "custom_hex") {
        syncAvrExternalInputs();
        // The caller may request more time than this CPU can serve in one slice.
        // Clamp before conversion (including very large dt) and never advance a halted core.
        const double requested = std::round(dt * static_cast<double>(kClockHz));
        const std::uint64_t cycles = requested >= static_cast<double>(maxCyclesPerStep_)
            ? maxCyclesPerStep_
            : std::max<std::uint64_t>(dt > 0.0 ? 1 : 0, static_cast<std::uint64_t>(requested));
        if (cycles > 0) {
            avr_.stepCycles(cycles);
        }
        simTimeSec_ = static_cast<double>(avr_.totalCycles) / kClockHz;
        const std::string tx = avr_.takeUartTx();
        if (!tx.empty()) {
            appendSerial(tx);
        }
        syncPinsFromAvr();
        return;
    }

    simTimeSec_ += dt;
    if (activeSketchId_ == "custom_sketch") {
        syncAvrExternalInputs();
        sketchRt_->step(*this, dt);
        return;
    }

    runBuiltinSketch(dt);
}

void ArduinoUno::runBuiltinSketch(double dtSec) {
    char buf0[32];
    char buf1[32];

    if (activeSketchId_ == "blink_d13") {
        if (!sketchSetupDone_) {
            sketchSetupDone_ = true;
            pinMode(13, PinMode::Output);
            blinkState_ = true;
            blinkAccumSec_ = 0.0;
            digitalWrite(13, blinkState_);
            appendSerial("Lab Blink D13 started\nLED D13: HIGH\n");
            setLcdLines("LAB BLINK D13", "LED D13: ON");
            return;
        }
        blinkAccumSec_ += dtSec;
        const double halfPeriod = blinkPeriodSec_ * 0.5;
        while (blinkAccumSec_ >= halfPeriod) {
            blinkAccumSec_ -= halfPeriod;
            blinkState_ = !blinkState_;
            digitalWrite(13, blinkState_);
            appendSerial(blinkState_ ? "LED D13: HIGH\n" : "LED D13: LOW\n");
            setLcdLines("LAB BLINK D13", blinkState_ ? "LED D13: ON" : "LED D13: OFF");
        }
        return;
    }

    if (activeSketchId_ == "pwm_fade_d9") {
        if (!sketchSetupDone_) {
            sketchSetupDone_ = true;
            pinMode(9, PinMode::Output);
            pinMode(14, PinMode::AnalogInput);
        }
        int pwmVal = 0;
        if (externalDriven_[14] || sensors_.potA0Volts >= 0.0) {
            const int raw = analogRead(14);
            pwmVal = std::clamp(static_cast<int>(std::lround(raw * 255.0 / 1023.0)), 0, 255);
        } else {
            const double phase = std::fmod(simTimeSec_, 2.0) / 2.0;
            const double tri = (phase < 0.5) ? (phase * 2.0) : ((1.0 - phase) * 2.0);
            pwmVal = std::clamp(static_cast<int>(std::lround(tri * 255.0)), 0, 255);
        }
        analogWrite(9, pwmVal);
        const int pct = static_cast<int>(std::lround(pwmVal * 100.0 / 255.0));
        std::snprintf(buf1, sizeof(buf1), "DUTY:%3d%% (%3d)", pct, pwmVal);
        setLcdLines("PWM DIMMER D9", buf1);
        if (lastLogTimeSec_ < 0.0 || (simTimeSec_ - lastLogTimeSec_) >= 0.25) {
            lastLogTimeSec_ = simTimeSec_;
            char sbuf[64];
            std::snprintf(sbuf, sizeof(sbuf), "PWM D9: %d/255 (%d%%)\n", pwmVal, pct);
            appendSerial(sbuf);
        }
        return;
    }

    if (activeSketchId_ == "adc_voltmeter_a0") {
        if (!sketchSetupDone_) {
            sketchSetupDone_ = true;
            for (int p = 8; p <= 11; ++p) pinMode(p, PinMode::Output);
            pinMode(14, PinMode::AnalogInput);
        }
        const int raw = analogRead(14);
        const double volts = static_cast<double>(raw) * (kRail5V / 1023.0);

        // 4-LED bargraph on D8..D11 (1 V, 2 V, 3 V, 4 V thresholds)
        digitalWrite(8, raw >= 205);
        digitalWrite(9, raw >= 410);
        digitalWrite(10, raw >= 614);
        digitalWrite(11, raw >= 819);

        std::snprintf(buf0, sizeof(buf0), "VOLTMETER A0");
        std::snprintf(buf1, sizeof(buf1), "%4.2fV  ADC:%4d", volts, raw);
        setLcdLines(buf0, buf1);

        if (lastLogTimeSec_ < 0.0 || (simTimeSec_ - lastLogTimeSec_) >= 0.25) {
            lastLogTimeSec_ = simTimeSec_;
            char sbuf[64];
            std::snprintf(sbuf, sizeof(sbuf), "A0=%.2f V (ADC=%d)\n", volts, raw);
            appendSerial(sbuf);
        }
        return;
    }

    if (activeSketchId_ == "ntc_temp_alarm") {
        if (!sketchSetupDone_) {
            sketchSetupDone_ = true;
            pinMode(6, PinMode::Output);
            pinMode(13, PinMode::Output);
            pinMode(14, PinMode::AnalogInput);
        }
        // If breadboard didn't externally drive A0, reflect virtual NTC divider voltage onto A0
        if (!externalDriven_[14] && sensors_.potA0Volts < 0.0) {
            const double vNtc = ntcDividerVoltage(sensors_.ambientTempC);
            pins_[14].measuredVoltage = vNtc;
            avr_.setAnalogInputVolts(0, vNtc);
        }
        const int raw = analogRead(14);
        const int safeRaw = std::clamp(raw, 1, 1022);
        const double rNtc = 10000.0 * static_cast<double>(safeRaw) / static_cast<double>(1023 - safeRaw);
        const double invT = (1.0 / 298.15) + (std::log(rNtc / 10000.0) / 3950.0);
        const double tempC = (1.0 / invT) - 273.15;

        const bool alarm = (tempC > 40.0);
        if (alarm) {
            digitalWrite(13, true);
            analogWrite(6, 128);
            actuators_.buzzerOn = true;
            actuators_.buzzerFreqHz = 2000.0;
        } else {
            digitalWrite(13, false);
            digitalWrite(6, false);
            actuators_.buzzerOn = false;
            actuators_.buzzerFreqHz = 0.0;
        }

        std::snprintf(buf0, sizeof(buf0), "TEMP: %5.1f C", tempC);
        setLcdLines(buf0, alarm ? "ALARM! T > 40 C" : "STATUS: NORMAL");

        if (lastLogTimeSec_ < 0.0 || alarm != lastAlarmActive_ || (simTimeSec_ - lastLogTimeSec_) >= 0.5) {
            lastLogTimeSec_ = simTimeSec_;
            lastAlarmActive_ = alarm;
            char sbuf[80];
            std::snprintf(sbuf, sizeof(sbuf), "NTC Temp=%.1f C (ADC=%d) %s\n",
                          tempC, raw, alarm ? "[ALARM]" : "[OK]");
            appendSerial(sbuf);
        }
        return;
    }

    if (activeSketchId_ == "hcsr04_servo_radar") {
        if (!sketchSetupDone_) {
            sketchSetupDone_ = true;
            pinMode(7, PinMode::Output);  // TRIG
            pinMode(8, PinMode::Input);   // ECHO
            pinMode(9, PinMode::Output);  // Servo PWM
            pinMode(12, PinMode::Output); // Proximity Warning LED
        }
        const double echoUs = hcsr04EchoPulseUs();
        const double measCm = echoUs / 58.0;
        const double angle = std::clamp((measCm - 5.0) * 180.0 / 95.0, 0.0, 180.0);
        const bool warn = (measCm < 20.0);

        setServoAngle(9, angle);

        digitalWrite(12, warn);

        std::snprintf(buf0, sizeof(buf0), "DIST: %5.1f cm", measCm);
        std::snprintf(buf1, sizeof(buf1), "SRV:%3.0fd %s", angle, warn ? "WARN!" : "OK");
        setLcdLines(buf0, buf1);

        if (lastLogTimeSec_ < 0.0 || (simTimeSec_ - lastLogTimeSec_) >= 0.25) {
            lastLogTimeSec_ = simTimeSec_;
            char sbuf[96];
            std::snprintf(sbuf, sizeof(sbuf), "HC-SR04: %.1f cm (%.0f us) Servo=%.0f deg %s\n",
                          measCm, echoUs, angle, warn ? "[WARN]" : "[OK]");
            appendSerial(sbuf);
        }
        return;
    }

    if (activeSketchId_ == kP2Course) {
        // EL-3307 P2, Arduino/Codigo/Codigo.ino: command lines from the
        // sequential controller, not liquid-level sensors or an H-bridge.
        constexpr int commands[] = {8, 11, 12, 13, 4}; // V1, V2, V3, VE, MX
        constexpr int servos[] = {3, 5, 6, 9};
        if (!sketchSetupDone_) {
            sketchSetupDone_ = true;
            for (int pin : commands) pinMode(pin, PinMode::Input);
            for (int pin : {7, 2, 0}) pinMode(pin, PinMode::Input);
            for (int pin : {14, 15, 16, 17}) pinMode(pin, PinMode::AnalogInput);
            pinMode(10, PinMode::Output);
            actuators_.i2cActive = true;
            actuators_.lcdI2cAddr = 0x27;
            actuators_.lcdBacklight = true;
            actuators_.i2cBusLog[0x27].push_back(0x01);
            setLcdLines("> HOLA USUARIO <", "");
        }
        if (simTimeSec_ < 1.) return;

        // Profile diagnostic, not a screen produced by the sketch: a floating
        // input is not a measured zero. Suppress stale commands if disconnected.
        for (int pin : {8, 11, 12, 13, 4, 17, 16, 15, 14, 7, 2, 0}) {
            const double v = pins_[pin].measuredVoltage;
            if (externalDriven_[pin] && std::isfinite(v)) continue;
            for (int out : servos) pinMode(out, PinMode::Input);
            digitalWrite(10, false);
            setLcdLines("P2 SIN DATOS", "Entrada " + pinNameFromIndex(pin));
            return;
        }

        // A3..A0 are the four most significant bits; the source compares
        // analogRead() with 1023, not a digital threshold. D0 is also RX.
        unsigned seconds = 0;
        for (int channel : {3, 2, 1, 0})
            seconds = (seconds << 1) | (analogRead(channel) == 1023);
        for (int pin : {7, 2, 0})
            seconds = (seconds << 1) | digitalRead(pin);

        // All valves move independently. Preserve the original sequence of
        // writes to the 16x2 LCD: VE writes only row 0 and MX writes last.
        const char* const liquids[] = {" PRIMER LIQUIDO ", " SEGUNDO LIQUIDO ", " TERCER LIQUIDO "};
        bool busy = false;
        for (int i = 0; i < 4; ++i) {
            const bool open = digitalRead(commands[i]);
            if (!actuators_.servoAnglesByPin.contains(servos[i]))
                pinMode(servos[i], PinMode::Output);
            setServoAngle(servos[i], open ? 180. : 1.);
            if (!open) continue;
            busy = true;
            if (i == 3) setLcdLines(" VACIANDO TANQUE ", actuators_.lcdLine1);
            else setLcdLines(" => AGREGANDO <= ", liquids[i]);
        }
        const bool mx = digitalRead(commands[4]);
        digitalWrite(10, mx);
        if (mx) setLcdLines("=> MEZCLANDO <= ", "   Tiempo: " + std::to_string(seconds) + " s   ");
        else if (!busy) setLcdLines("ESPERANDO INICIO", "");
        return;
    }

    if (activeSketchId_ == "dl_p2_i2c_servos_l298n") {
        // Extensión didáctica con puente H, no equivale a Codigo.ino:
        // Entradas: L1=D8, L2=D11, L3=D12, L0(VE)=D13, MX=D4
        // Salidas: Servos V1=D3, V2=D5, V3=D6, VE=D9; Motor L298N ENA=D10, IN1=D7, IN2=D2; LCD I2C 0x27
        if (!sketchSetupDone_) {
            sketchSetupDone_ = true;
            pinMode(4, PinMode::Input);
            pinMode(8, PinMode::Input);
            pinMode(11, PinMode::Input);
            pinMode(12, PinMode::Input);
            pinMode(13, PinMode::Input);
            pinMode(3, PinMode::Output);
            pinMode(5, PinMode::Output);
            pinMode(6, PinMode::Output);
            pinMode(9, PinMode::Output);
            pinMode(10, PinMode::Output);
            pinMode(7, PinMode::Output);
            pinMode(2, PinMode::Output);
            actuators_.i2cActive = true;
            actuators_.lcdI2cAddr = 0x27;
            actuators_.lcdBacklight = true;
            actuators_.i2cBusLog[0x27].push_back(0x01); // LCD init/clear
            setLcdLines("> HOLA USUARIO <", "I2C 0x27 LISTO  ");
            setServoAngle(3, 1.0);
            setServoAngle(5, 1.0);
            setServoAngle(6, 1.0);
            setServoAngle(9, 1.0);
            setL298nState(false, false, 0.0);
            appendSerial("DL-P2 I2C(0x27) + 4 Servos + L298N iniciado\n");
            return;
        }
        const bool l1 = digitalRead(8);
        const bool l2 = digitalRead(11);
        const bool l3 = digitalRead(12);
        const bool l0 = digitalRead(13);
        const bool mx = digitalRead(4);

        setServoAngle(3, l1 ? 180.0 : 1.0);
        setServoAngle(5, l2 ? 180.0 : 1.0);
        setServoAngle(6, l3 ? 180.0 : 1.0);
        setServoAngle(9, l0 ? 180.0 : 1.0);

        if (mx) {
            digitalWrite(7, true);
            digitalWrite(2, false);
            analogWrite(10, 200);
            setL298nState(true, false, 200.0 / 255.0);
        } else {
            digitalWrite(7, false);
            digitalWrite(2, false);
            analogWrite(10, 0);
            setL298nState(false, false, 0.0);
        }

        if (l1) setLcdLines(" => AGREGANDO <=", " PRIMER LIQUIDO ");
        else if (l2) setLcdLines(" => AGREGANDO <=", " SEGUNDO LIQUIDO");
        else if (l3) setLcdLines(" => AGREGANDO <=", " TERCER LIQUIDO ");
        else if (l0) setLcdLines("VACIANDO TANQUE ", "VALVULA VE: 180 ");
        else if (mx) setLcdLines("  MEZCLANDO...  ", "L298N CW PWM 78%");
        else setLcdLines("ESPERANDO ORDEN ", "V1..VE=1 MX=STOP");

        if (lastLogTimeSec_ < 0.0 || (simTimeSec_ - lastLogTimeSec_) >= 0.25) {
            lastLogTimeSec_ = simTimeSec_;
            char sbuf[96];
            std::snprintf(sbuf, sizeof(sbuf), "DL-P2 L1=%d L2=%d L3=%d VE=%d MX=%d DIR=%s\n",
                          l1 ? 1 : 0, l2 ? 1 : 0, l3 ? 1 : 0, l0 ? 1 : 0, mx ? 1 : 0,
                          actuators_.l298nDirection.c_str());
            appendSerial(sbuf);
        }
        return;
    }
}

std::string ArduinoUno::toJson() const {
    std::ostringstream oss;
    oss << "{";
    oss << "\"board\":\"Arduino Uno (ATmega328P)\",";
    oss << "\"clockHz\":" << kClockHz << ",";
    oss << "\"sketchId\":\"" << jsonEscape(activeSketchId_) << "\",";
    // arduino_get_state (MCP en vivo) anuncia los ID del mismo registro
    // que consulta selectSketch; no mantener listas duplicadas en la interfaz.
    static const auto ids = builtinSketchIds();
    oss << "\"builtinSketchIds\":[";
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i) oss << ',';
        oss << '"' << jsonEscape(ids[i]) << '"';
    }
    oss << "],";
    oss << "\"simTimeSec\":";
    if (activeSketchId_ == "custom_hex") oss << std::setprecision(17) << simTimeSec_;
    else oss << jsonDouble(simTimeSec_);
    oss << ",";
    oss << "\"powerRails\":{\"5V\":" << jsonDouble(kRail5V)
        << ",\"3V3\":" << jsonDouble(kRail3V3)
        << ",\"GND\":" << jsonDouble(kRailGnd) << "},";

    oss << "\"avr\":{"
        << "\"pc\":" << avr_.pc << ","
        << "\"halted\":" << (avr_.halted ? "true" : "false") << ","
        << "\"sp\":" << avr_.sp << ","
        << "\"sreg\":" << static_cast<unsigned>(avr_.sreg) << ","
        << "\"cycles\":" << avr_.totalCycles << ","
        << "\"programBytes\":" << avr_.programBytes << ","
        << "\"ddrB\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_DDRB)) << ","
        << "\"portB\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_PORTB)) << ","
        << "\"pinB\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_PINB)) << ","
        << "\"ddrC\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_DDRC)) << ","
        << "\"portC\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_PORTC)) << ","
        << "\"pinC\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_PINC)) << ","
        << "\"ddrD\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_DDRD)) << ","
        << "\"portD\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_PORTD)) << ","
        << "\"pinD\":" << static_cast<unsigned>(avr_.readData(AvrCore::REG_PIND)) << ","
        << "\"twiNackCount\":" << avr_.twiNackCount() << ","
        << "\"spiTransferCount\":" << avr_.spiTransferCount() << ","
        << "\"eepromWriteCount\":" << avr_.eepromWriteCount() << ","
        << "\"pcintTriggerCount\":" << avr_.pcintTriggerCount() << ","
        << "\"extIntTriggerCount\":" << avr_.extIntTriggerCount() << ","
        << "\"wdtResetCount\":" << avr_.wdtResetCount() << ","
        << "\"wdtInterruptCount\":" << avr_.wdtInterruptCount() << ","
        << "\"sleepCycleCount\":" << avr_.sleepCycleCount() << ","
        << "\"sleeping\":" << (avr_.isSleeping() ? "true" : "false") << ","
        << "\"icp1CaptureCount\":" << avr_.icp1CaptureCount() << ","
        << "\"analogCompTriggerCount\":" << avr_.analogCompTriggerCount() << ","
        << "\"arefVolts\":" << jsonDouble(avr_.arefVolts()) << ","
        << "\"oledDisplayOn\":" << (avr_.oledDisplayOn() ? "true" : "false") << ","
        << "\"oledBytesWritten\":" << avr_.oledBytesWritten() << ","
        << "\"interruptCount\":" << avr_.interruptCount() << ","
        << "\"unknownOpcodeCount\":" << avr_.unknownOpcodeCount()
        << "},";

    oss << "\"pins\":[";
    for (int i = 0; i < kNumPins; ++i) {
        if (i > 0) oss << ",";
        const auto& p = pins_[static_cast<std::size_t>(i)];
        oss << "{"
            << "\"index\":" << p.pinIndex << ","
            << "\"name\":\"" << jsonEscape(p.name) << "\","
            << "\"mode\":\"" << pinModeToString(p.mode) << "\","
            << "\"digitalHigh\":" << (p.digitalHigh ? "true" : "false") << ","
            << "\"pwmDuty\":" << jsonDouble(p.pwmDuty) << ","
            << "\"theveninV\":" << jsonDouble(p.theveninV) << ","
            << "\"theveninR\":" << jsonDouble(p.theveninR) << ","
            << "\"measuredVoltage\":" << jsonDouble(p.measuredVoltage) << ","
            << "\"measuredCurrentA\":" << jsonDouble(p.measuredCurrentA) << ","
            << "\"overcurrentFault\":" << (p.overcurrentFault ? "true" : "false");
        if (activeSketchId_ != "custom_hex" && p.mode == PinMode::PwmOutput &&
            actuators_.servoAnglesByPin.contains(i)) {
            // Valor de mando ideal en el instante virtual; no confundir con
            // measuredVoltage o con el equivalente DC que toma la protoboard.
            oss << ",\"servoFrameUs\":" << jsonDouble(kServoFrameUs)
                << ",\"servoPulseUs\":" << jsonDouble(p.pwmDuty * kServoFrameUs)
                << ",\"servoCommandV\":" << jsonDouble(instantaneousPinVoltage(i, simTimeSec_));
        }
        oss << "}";
    }
    oss << "],";

    oss << "\"sensors\":{"
        << "\"distanceCm\":" << jsonDouble(sensors_.distanceCm) << ","
        << "\"ambientTempC\":" << jsonDouble(sensors_.ambientTempC) << ","
        << "\"lightLux\":" << jsonDouble(sensors_.lightLux) << ","
        << "\"potA0Volts\":" << jsonDouble(sensors_.potA0Volts) << ","
        << "\"ntcResistanceOhms\":" << jsonDouble(ntcResistanceOhms(sensors_.ambientTempC)) << ","
        << "\"ldrResistanceOhms\":" << jsonDouble(ldrResistanceOhms(sensors_.lightLux)) << ","
        << "\"hcsr04EchoUs\":" << jsonDouble(hcsr04EchoPulseUs())
        << "},";

    oss << "\"actuators\":{"
        << "\"servoAngleDeg\":" << jsonDouble(actuators_.servoAngleDeg) << ","
        << "\"servoAnglesByPin\":{";
    bool firstSrv = true;
    for (const auto& [pin, ang] : actuators_.servoAnglesByPin) {
        if (!firstSrv) oss << ",";
        firstSrv = false;
        oss << "\"" << pin << "\":" << jsonDouble(ang);
    }
    oss << "},"
        << "\"buzzerOn\":" << (actuators_.buzzerOn ? "true" : "false") << ","
        << "\"buzzerFreqHz\":" << jsonDouble(actuators_.buzzerFreqHz) << ","
        << "\"lcdLine0\":\"" << jsonEscape(actuators_.lcdLine0) << "\","
        << "\"lcdLine1\":\"" << jsonEscape(actuators_.lcdLine1) << "\","
        << "\"i2cActive\":" << (actuators_.i2cActive ? "true" : "false") << ","
        << "\"lcdI2cAddr\":" << static_cast<unsigned>(actuators_.lcdI2cAddr) << ","
        << "\"lcdBacklight\":" << (actuators_.lcdBacklight ? "true" : "false") << ","
        << "\"l298nIn1\":" << (actuators_.l298nIn1 ? "true" : "false") << ","
        << "\"l298nIn2\":" << (actuators_.l298nIn2 ? "true" : "false") << ","
        << "\"l298nPwm\":" << jsonDouble(actuators_.l298nPwm) << ","
        << "\"l298nDirection\":\"" << jsonEscape(actuators_.l298nDirection) << "\","
        << "\"serialLog\":\"" << jsonEscape(actuators_.serialLog) << "\""
        << "}";

    oss << "}";
    return oss.str();
}

} // namespace lab::mcu
