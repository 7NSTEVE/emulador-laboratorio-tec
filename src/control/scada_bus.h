#pragma once
// scada_bus — Bus SCADA industrial unificado acoplado a PlcRuntime:
//   - Modbus TCP (MBAP 7 B + PDU FC01..FC16 + excepciones 0x01/0x02/0x03)
//   - Modbus RTU (CRC-16 pol. 0xA001, deteccion de tramas corruptas)
//   - MQTT v3.1.1 (CONNECT/CONNACK/PUBLISH/SUBSCRIBE/SUBACK/PINGREQ/PINGRESP/DISCONNECT)
//   - OPC-UA TCP (ns=2;s=... + suscripcion a cambios de estado)

#include "control/modbus_tcp.h"
#include "control/opcua_tcp.h"
#include "control/plc_runtime.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lab::control {

// Exact Modbus RTU CRC-16 (polynomial 0xA001, init 0xFFFF, LSB first on wire)
std::uint16_t modbusRtuCrc16(const std::uint8_t* data, std::size_t len);

// Build a Modbus RTU frame [slaveAddr][pdu...][crcLo][crcHi]
std::vector<std::uint8_t> encodeModbusRtuFrame(std::uint8_t slaveAddr,
                                               const std::vector<std::uint8_t>& pdu);

// Validate CRC-16 and dispatch a Modbus RTU frame against a ModbusTcpServer register map.
// Returns empty vector and sets errorOut on CRC failure or malformed frame.
std::vector<std::uint8_t> dispatchModbusRtuFrame(ModbusTcpServer& server,
                                                 const std::vector<std::uint8_t>& rtuReq,
                                                 std::string* errorOut = nullptr);

// Native MQTT v3.1.1 loopback broker + client for PLC process tags and HMI setpoints.
struct MqttMessage {
    std::string topic;
    std::string payload;
};

class MqttLoopbackBroker {
public:
    MqttLoopbackBroker() = default;
    ~MqttLoopbackBroker();

    MqttLoopbackBroker(const MqttLoopbackBroker&) = delete;
    MqttLoopbackBroker& operator=(const MqttLoopbackBroker&) = delete;

    bool start(const std::string& bindHost = "127.0.0.1", std::uint16_t port = 0, std::string* errOut = nullptr);
    void stop();
    std::uint16_t port() const noexcept { return port_.load(); }
    bool isRunning() const noexcept { return running_.load(); }

    void publishLocal(const std::string& topic, const std::string& payload);
    std::string latestPayload(const std::string& topic) const;
    std::map<std::string, std::string> snapshotTopics() const;

private:
    struct ClientConn {
        std::intptr_t sock = -1;
        std::vector<std::string> subscriptions;
    };

    void acceptLoop(std::intptr_t listener);
    void handleClient(std::intptr_t sock);
    void fanoutPublishLocked(const std::string& topic, const std::string& payload);

    mutable std::mutex mtx_;
    std::map<std::string, std::string> retained_;
    std::vector<ClientConn> clients_;
    std::atomic<bool> running_{false};
    std::atomic<std::uint16_t> port_{0};
    std::intptr_t listenSock_{-1};
    std::thread acceptThread_;
    std::vector<std::thread> clientThreads_; // written only by accept thread until joined
};

class MqttLoopbackClient {
public:
    MqttLoopbackClient() = default;
    ~MqttLoopbackClient();

    bool connectTo(const std::string& host, std::uint16_t port,
                   const std::string& clientId = "lab_hmi", int timeoutMs = 2000,
                   std::string* errOut = nullptr);
    void disconnect();
    bool isConnected() const noexcept { return sock_ >= 0; }

    bool publish(const std::string& topic, const std::string& payload);
    bool subscribe(const std::string& topic);
    bool ping();
    bool readMessage(MqttMessage& out, int timeoutMs = 500);

private:
    std::intptr_t sock_{-1};
    std::uint16_t nextPacketId_{1};
};

// OPC-UA change subscription record
struct OpcUaSubscriptionEvent {
    std::string nodeId;
    double oldValue = 0.0;
    double newValue = 0.0;
};

struct ScadaClosedLoopResult {
    bool ok = false;
    std::string error;
    std::string scenario;
    bool modbusTcpOk = false;
    bool modbusRtuOk = false;
    bool modbusRtuBadCrcRejected = false;
    bool modbusIllegalAddrRejected = false;
    bool mqttOk = false;
    bool opcUaOk = false;
    int plcScans = 0;
    double setpoint = 0.0;
    double tankLevel = 0.0;
    double motorCurrentA = 0.0;
    bool alarmActive = false;
    std::vector<MqttMessage> mqttDelivered;
    std::vector<OpcUaSubscriptionEvent> opcUaEvents;
};

// Runs a real closed-loop PLC + Modbus TCP + Modbus RTU + MQTT v3.1.1 + OPC-UA cycle on loopback sockets.
ScadaClosedLoopResult runScadaClosedLoopDemo(const std::string& scenario = "tank_motor_hmi",
                                             double hmiSetpoint = 75.0,
                                             int simulatedScans = 16);
std::string scadaClosedLoopResultToJson(const ScadaClosedLoopResult& r);

} // namespace lab::control
