#pragma once
// modbus_tcp — Real networked Modbus TCP (MBAP + PDU, RFC/Modbus-IDA v1.1b3)
// Server & Client bound directly to IEC 61131-3 PlcRuntime tags/scan cycles.
// Supports FC01, FC02, FC03, FC04, FC05, FC06, FC15, FC16 and standard exception codes.
// Pure C++23 STL + WinSock2/POSIX sockets (zero Qt dependencies).

#include "control/plc_runtime.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lab::control {

struct ModbusResponse {
    bool ok = false;
    std::string error;
    std::uint8_t functionCode = 0;
    std::uint8_t exceptionCode = 0; // 0 = no exception; 0x01..0x04 = Modbus exception
    std::vector<bool> bits;         // FC01 / FC02
    std::vector<std::uint16_t> regs;// FC03 / FC04
};

class ModbusTcpServer {
public:
    explicit ModbusTcpServer(std::size_t coilCount = 64, std::size_t regCount = 64);
    ~ModbusTcpServer();

    ModbusTcpServer(const ModbusTcpServer&) = delete;
    ModbusTcpServer& operator=(const ModbusTcpServer&) = delete;

    // Bind and start serving on host:port (port=0 allocates an ephemeral port).
    bool start(const std::string& bindHost = "127.0.0.1", std::uint16_t port = 0, std::string* errOut = nullptr);
    void stop();
    std::uint16_t port() const noexcept { return port_.load(); }
    bool isRunning() const noexcept { return running_.load(); }

    // Direct register/coil table access (thread-safe)
    void setCoil(std::uint16_t addr, bool val);
    bool getCoil(std::uint16_t addr) const;
    void setDiscreteInput(std::uint16_t addr, bool val);
    bool getDiscreteInput(std::uint16_t addr) const;
    void setHoldingRegister(std::uint16_t addr, std::uint16_t val);
    std::uint16_t getHoldingRegister(std::uint16_t addr) const;
    void setInputRegister(std::uint16_t addr, std::uint16_t val);
    std::uint16_t getInputRegister(std::uint16_t addr) const;

    // Bind PLC variable tags to Modbus addresses and run a live PLC scan synced with Modbus I/O
    void bindCoilToTag(std::uint16_t addr, const std::string& tag, bool isOutputFromPlc);
    void bindHoldingRegToTag(std::uint16_t addr, const std::string& tag, bool isOutputFromPlc, double scale = 1.0);
    PlcRunResult syncAndRunStructuredText(PlcRuntime& plc, const std::string& stProgram,
                                          int scans = 1, double cycleTimeMs = 10.0);

    // Process one raw MBAP request frame (also exposed for deterministic unit testing)
    std::vector<std::uint8_t> handleFrame(const std::vector<std::uint8_t>& reqFrame);

private:
    struct TagBinding {
        std::string tag;
        bool isOutputFromPlc = false;
        double scale = 1.0;
    };

    void acceptLoop();
    void handleClientSocket(std::intptr_t clientSock);

    mutable std::mutex mtx_;
    std::vector<bool> coils_;
    std::vector<bool> discreteInputs_;
    std::vector<std::uint16_t> holdingRegs_;
    std::vector<std::uint16_t> inputRegs_;
    std::map<std::uint16_t, TagBinding> coilBindings_;
    std::map<std::uint16_t, TagBinding> regBindings_;

    std::atomic<bool> running_{false};
    std::atomic<std::uint16_t> port_{0};
    std::intptr_t listenSock_{-1};
    std::thread serverThread_;
};

class ModbusTcpClient {
public:
    ModbusTcpClient() = default;
    ~ModbusTcpClient();

    bool connectTo(const std::string& host, std::uint16_t port, int timeoutMs = 2000, std::string* errOut = nullptr);
    void close();
    bool isConnected() const noexcept { return sock_ >= 0; }

    ModbusResponse readCoils(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId = 1);
    ModbusResponse readDiscreteInputs(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId = 1);
    ModbusResponse readHoldingRegisters(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId = 1);
    ModbusResponse readInputRegisters(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId = 1);
    ModbusResponse writeSingleCoil(std::uint16_t addr, bool value, std::uint8_t unitId = 1);
    ModbusResponse writeSingleRegister(std::uint16_t addr, std::uint16_t value, std::uint8_t unitId = 1);
    ModbusResponse writeMultipleCoils(std::uint16_t startAddr, const std::vector<bool>& values, std::uint8_t unitId = 1);
    ModbusResponse writeMultipleRegisters(std::uint16_t startAddr, const std::vector<std::uint16_t>& values, std::uint8_t unitId = 1);
    ModbusResponse sendRawPdu(std::uint8_t unitId, const std::vector<std::uint8_t>& pdu);

private:
    std::intptr_t sock_{-1};
    std::uint16_t nextTxnId_{1};
};

} // namespace lab::control
