#pragma once
// opcua_tcp — Native IEC 62541-6 OPC-UA Binary TCP (opc.tcp://host:port)
// Server & Client bound directly to IEC 61131-3 PlcRuntime tags/scan cycles.
// Supports HEL/ACK handshake, OPN/CLO SecureChannel, and MSG services:
//   - Browse (ns=2;s=PLC.*)
//   - Read   (Bool / Double / Int32 values with OPC-UA StatusCodes)
//   - Write  (Bool / Double / Int32 values with live PlcRuntime sync)
// Pure C++23 STL + WinSock2/POSIX sockets (zero external dependencies).

#include "control/plc_runtime.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lab::control {

enum class OpcUaValueType : std::uint8_t {
    Boolean = 1,
    Int32   = 6,
    Double  = 11,
};

struct OpcUaVariant {
    OpcUaValueType type = OpcUaValueType::Double;
    bool boolVal = false;
    std::int32_t intVal = 0;
    double doubleVal = 0.0;

    static OpcUaVariant fromBool(bool b) {
        OpcUaVariant v; v.type = OpcUaValueType::Boolean; v.boolVal = b; v.doubleVal = b ? 1.0 : 0.0; return v;
    }
    static OpcUaVariant fromInt32(std::int32_t n) {
        OpcUaVariant v; v.type = OpcUaValueType::Int32; v.intVal = n; v.doubleVal = static_cast<double>(n); return v;
    }
    static OpcUaVariant fromDouble(double d) {
        OpcUaVariant v; v.type = OpcUaValueType::Double; v.doubleVal = d; return v;
    }
};

struct OpcUaNodeDesc {
    std::string nodeId;       // e.g. "ns=2;s=PLC.START"
    std::string browseName;   // e.g. "START"
    OpcUaValueType valueType = OpcUaValueType::Double;
    bool writable = true;
};

struct OpcUaResponse {
    bool ok = false;
    std::uint32_t statusCode = 0; // 0x00000000 = Good, 0x80340000 = BadNodeIdUnknown, 0x80070000 = BadDecodingError
    std::string error;
    OpcUaVariant value;
    std::vector<OpcUaNodeDesc> nodes;
};

constexpr std::uint32_t kOpcUaGood                = 0x00000000u;
constexpr std::uint32_t kOpcUaBadDecodingError    = 0x80070000u;
constexpr std::uint32_t kOpcUaBadNodeIdUnknown    = 0x80340000u;
constexpr std::uint32_t kOpcUaBadNotWritable      = 0x803B0000u;
constexpr std::uint32_t kOpcUaBadServiceUnsupported = 0x800B0000u;

class OpcUaTcpServer {
public:
    OpcUaTcpServer() = default;
    ~OpcUaTcpServer();

    OpcUaTcpServer(const OpcUaTcpServer&) = delete;
    OpcUaTcpServer& operator=(const OpcUaTcpServer&) = delete;

    bool start(const std::string& bindHost = "127.0.0.1", std::uint16_t port = 0, std::string* errOut = nullptr);
    void stop();
    std::uint16_t port() const noexcept { return port_.load(); }
    bool isRunning() const noexcept { return running_.load(); }
    std::string endpointUrl() const;

    // Register OPC-UA variable nodes in namespace 2 (e.g. "ns=2;s=PLC.MOTOR")
    void registerNode(const std::string& nodeId, const std::string& browseName,
                      OpcUaVariant initialValue, bool writable = true,
                      const std::string& plcTag = {}, bool isOutputFromPlc = false);
    bool setNodeValue(const std::string& nodeId, const OpcUaVariant& value);
    bool getNodeValue(const std::string& nodeId, OpcUaVariant& out) const;

    // Sync bound inputs -> run IEC 61131-3 ST scan -> publish bound outputs
    PlcRunResult syncAndRunStructuredText(PlcRuntime& plc, const std::string& stProgram,
                                          int scans = 1, double cycleTimeMs = 10.0);

    // Deterministic single-message handler (IEC 62541-6 8-byte header + body)
    std::vector<std::uint8_t> handleMessage(const std::vector<std::uint8_t>& frame,
                                            std::uint32_t& channelId, std::uint32_t& tokenId);

private:
    struct NodeEntry {
        OpcUaNodeDesc desc;
        OpcUaVariant val;
        std::string plcTag;
        bool isOutputFromPlc = false;
    };

    void acceptLoop();
    void handleClientSocket(std::intptr_t clientSock);

    mutable std::mutex mtx_;
    std::map<std::string, NodeEntry> nodes_;
    std::atomic<std::uint32_t> nextChannelId_{1};
    std::atomic<bool> running_{false};
    std::atomic<std::uint16_t> port_{0};
    std::intptr_t listenSock_{-1};
    std::thread serverThread_;
};

class OpcUaTcpClient {
public:
    OpcUaTcpClient() = default;
    ~OpcUaTcpClient();

    bool connectTo(const std::string& host, std::uint16_t port, int timeoutMs = 2000, std::string* errOut = nullptr);
    void close();
    bool isConnected() const noexcept { return sock_ >= 0 && channelId_ != 0; }
    std::uint32_t channelId() const noexcept { return channelId_; }

    OpcUaResponse browse(const std::string& rootNodeId = "ns=2;s=PLC");
    OpcUaResponse readNode(const std::string& nodeId);
    OpcUaResponse writeNode(const std::string& nodeId, const OpcUaVariant& value);

private:
    bool exchangeFrame(const std::vector<std::uint8_t>& req, std::vector<std::uint8_t>& rep,
                       int timeoutMs, std::string* errOut);

    std::intptr_t sock_{-1};
    std::uint32_t channelId_{0};
    std::uint32_t tokenId_{0};
    std::uint32_t seqNum_{1};
    std::uint32_t reqId_{1};
};

} // namespace lab::control
