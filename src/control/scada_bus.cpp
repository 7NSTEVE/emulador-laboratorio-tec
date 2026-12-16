#include "control/scada_bus.h"

#include "curriculum/json_text.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace lab::control {
namespace {

void ensureWsa() {
#ifdef _WIN32
    static const bool inited = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    (void)inited;
#endif
}

void closeSock(std::intptr_t& s) {
    if (s < 0) return;
#ifdef _WIN32
    closesocket(static_cast<SOCKET>(s));
#else
    close(static_cast<int>(s));
#endif
    s = -1;
}

void setSockTimeout(std::intptr_t s, int timeoutMs) {
#ifdef _WIN32
    DWORD tv = static_cast<DWORD>(std::max(50, timeoutMs));
    setsockopt(static_cast<SOCKET>(s), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    setsockopt(static_cast<SOCKET>(s), SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    timeval tv{};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    setsockopt(static_cast<int>(s), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(static_cast<int>(s), SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

bool sendAll(std::intptr_t s, const std::uint8_t* data, std::size_t len) {
    std::size_t sent = 0;
    while (sent < len) {
#ifdef _WIN32
        const int n = ::send(static_cast<SOCKET>(s), reinterpret_cast<const char*>(data + sent),
                             static_cast<int>(len - sent), 0);
#else
        const ssize_t n = ::send(static_cast<int>(s), data + sent, len - sent, 0);
#endif
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

bool recvExact(std::intptr_t s, std::uint8_t* dst, std::size_t len) {
    std::size_t got = 0;
    while (got < len) {
#ifdef _WIN32
        const int n = ::recv(static_cast<SOCKET>(s), reinterpret_cast<char*>(dst + got),
                             static_cast<int>(len - got), 0);
#else
        const ssize_t n = ::recv(static_cast<int>(s), dst + got, len - got, 0);
#endif
        if (n <= 0) return false;
        got += static_cast<std::size_t>(n);
    }
    return true;
}

void encodeMqttRemLen(std::vector<std::uint8_t>& out, std::size_t x) {
    do {
        std::uint8_t b = static_cast<std::uint8_t>(x & 0x7Fu);
        x >>= 7;
        if (x > 0) b |= 0x80u;
        out.push_back(b);
    } while (x > 0);
}

bool readMqttPacket(std::intptr_t s, std::uint8_t& outHeader, std::vector<std::uint8_t>& outBody) {
    outBody.clear();
    if (!recvExact(s, &outHeader, 1)) return false;
    std::size_t mult = 1;
    std::size_t remLen = 0;
    for (int i = 0; i < 4; ++i) {
        std::uint8_t b = 0;
        if (!recvExact(s, &b, 1)) return false;
        remLen += static_cast<std::size_t>(b & 0x7Fu) * mult;
        if ((b & 0x80u) == 0) break;
        mult *= 128;
    }
    if (remLen > 65536) return false;
    outBody.resize(remLen);
    if (remLen > 0 && !recvExact(s, outBody.data(), remLen)) return false;
    return true;
}

std::vector<std::uint8_t> buildMqttPublishPacket(const std::string& topic, const std::string& payload) {
    std::vector<std::uint8_t> body;
    body.push_back(static_cast<std::uint8_t>((topic.size() >> 8) & 0xFF));
    body.push_back(static_cast<std::uint8_t>(topic.size() & 0xFF));
    body.insert(body.end(), topic.begin(), topic.end());
    body.insert(body.end(), payload.begin(), payload.end());
    std::vector<std::uint8_t> pkt;
    pkt.push_back(0x30u); // PUBLISH QoS 0
    encodeMqttRemLen(pkt, body.size());
    pkt.insert(pkt.end(), body.begin(), body.end());
    return pkt;
}

bool mqttTopicMatches(const std::string& filter, const std::string& topic) {
    if (filter == "#" || filter == topic) return true;
    if (filter.size() >= 2 && filter.ends_with("/#")) {
        const std::string prefix = filter.substr(0, filter.size() - 1);
        return topic.rfind(prefix, 0) == 0;
    }
    return false;
}

} // namespace

// ============================================================================
// Modbus RTU CRC-16 (0xA001) + framing over ModbusTcpServer
// ============================================================================

std::uint16_t modbusRtuCrc16(const std::uint8_t* data, std::size_t len) {
    std::uint16_t crc = 0xFFFFu;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= static_cast<std::uint16_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x0001u) crc = static_cast<std::uint16_t>((crc >> 1) ^ 0xA001u);
            else crc = static_cast<std::uint16_t>(crc >> 1);
        }
    }
    return crc;
}

std::vector<std::uint8_t> encodeModbusRtuFrame(std::uint8_t slaveAddr,
                                               const std::vector<std::uint8_t>& pdu) {
    std::vector<std::uint8_t> frame;
    frame.reserve(pdu.size() + 3);
    frame.push_back(slaveAddr);
    frame.insert(frame.end(), pdu.begin(), pdu.end());
    const std::uint16_t crc = modbusRtuCrc16(frame.data(), frame.size());
    frame.push_back(static_cast<std::uint8_t>(crc & 0xFFu));
    frame.push_back(static_cast<std::uint8_t>((crc >> 8) & 0xFFu));
    return frame;
}

std::vector<std::uint8_t> dispatchModbusRtuFrame(ModbusTcpServer& server,
                                                 const std::vector<std::uint8_t>& rtuReq,
                                                 std::string* errorOut) {
    if (rtuReq.size() < 4) {
        if (errorOut) *errorOut = "Trama Modbus RTU demasiado corta (<4 bytes)";
        return {};
    }
    const std::size_t payloadLen = rtuReq.size() - 2;
    const std::uint16_t calcCrc = modbusRtuCrc16(rtuReq.data(), payloadLen);
    const std::uint16_t wireCrc = static_cast<std::uint16_t>(rtuReq[payloadLen]) |
                                  (static_cast<std::uint16_t>(rtuReq[payloadLen + 1]) << 8);
    if (calcCrc != wireCrc) {
        if (errorOut) *errorOut = "Error CRC-16 Modbus RTU";
        return {};
    }
    const std::uint8_t unitId = rtuReq[0];
    const std::size_t pduLen = payloadLen - 1;
    // Wrap into MBAP 7-byte header and execute on canonical ModbusTcpServer register table
    std::vector<std::uint8_t> mbap(7 + pduLen, 0);
    mbap[0] = 0; mbap[1] = 1; // txnId
    mbap[2] = 0; mbap[3] = 0; // protoId
    const std::uint16_t lenField = static_cast<std::uint16_t>(1 + pduLen);
    mbap[4] = static_cast<std::uint8_t>((lenField >> 8) & 0xFF);
    mbap[5] = static_cast<std::uint8_t>(lenField & 0xFF);
    mbap[6] = unitId;
    std::memcpy(mbap.data() + 7, rtuReq.data() + 1, pduLen);

    const auto mbapResp = server.handleFrame(mbap);
    if (mbapResp.size() < 8) {
        if (errorOut) *errorOut = "Respuesta MBAP invalida desde servidor Modbus";
        return {};
    }
    std::vector<std::uint8_t> respPdu(mbapResp.begin() + 7, mbapResp.end());
    return encodeModbusRtuFrame(unitId, respPdu);
}

// ============================================================================
// MQTT v3.1.1 Loopback Broker & Client
// ============================================================================

MqttLoopbackBroker::~MqttLoopbackBroker() { stop(); }

bool MqttLoopbackBroker::start(const std::string& bindHost, std::uint16_t port, std::string* errOut) {
    if (bindHost != "127.0.0.1") {
        if (errOut) *errOut = "MQTT simulado solo permite 127.0.0.1";
        return false;
    }
    stop();
    ensureWsa();
    const std::intptr_t ls = static_cast<std::intptr_t>(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (ls < 0) {
        if (errOut) *errOut = "socket() MQTT fallo";
        return false;
    }
    int opt = 1;
    setsockopt(static_cast<SOCKET>(ls), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, bindHost.c_str(), &addr.sin_addr) != 1) {
        std::intptr_t tmp = ls; closeSock(tmp);
        if (errOut) *errOut = "Direccion MQTT invalida";
        return false;
    }
    if (::bind(static_cast<SOCKET>(ls), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        ::listen(static_cast<SOCKET>(ls), 8) != 0) {
        std::intptr_t tmp = ls; closeSock(tmp);
        if (errOut) *errOut = "bind/listen MQTT fallo";
        return false;
    }
    sockaddr_in bound{};
    socklen_t blen = sizeof(bound);
    if (getsockname(static_cast<SOCKET>(ls), reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
        port_.store(ntohs(bound.sin_port));
    }
    listenSock_ = ls;
    running_.store(true);
    acceptThread_ = std::thread([this, ls]() { acceptLoop(ls); });
    return true;
}

void MqttLoopbackBroker::stop() {
    running_.store(false);
    if (listenSock_ >= 0) {
#ifdef _WIN32
        ::shutdown(static_cast<SOCKET>(listenSock_), SD_BOTH);
#else
        ::shutdown(static_cast<int>(listenSock_), SHUT_RDWR);
#endif
    }
    closeSock(listenSock_);
    if (acceptThread_.joinable()) acceptThread_.join();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        for (const auto& c : clients_) {
#ifdef _WIN32
            ::shutdown(static_cast<SOCKET>(c.sock), SD_BOTH);
#else
            ::shutdown(static_cast<int>(c.sock), SHUT_RDWR);
#endif
        }
    }
    for (auto& worker : clientThreads_) if (worker.joinable()) worker.join();
    clientThreads_.clear();
    port_.store(0);
}

void MqttLoopbackBroker::publishLocal(const std::string& topic, const std::string& payload) {
    std::lock_guard<std::mutex> lk(mtx_);
    retained_[topic] = payload;
    fanoutPublishLocked(topic, payload);
}

std::string MqttLoopbackBroker::latestPayload(const std::string& topic) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = retained_.find(topic);
    return it == retained_.end() ? std::string{} : it->second;
}

std::map<std::string, std::string> MqttLoopbackBroker::snapshotTopics() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return retained_;
}

void MqttLoopbackBroker::fanoutPublishLocked(const std::string& topic, const std::string& payload) {
    const auto pkt = buildMqttPublishPacket(topic, payload);
    for (auto& c : clients_) {
        if (c.sock < 0) continue;
        for (const auto& f : c.subscriptions) {
            if (mqttTopicMatches(f, topic)) {
                sendAll(c.sock, pkt.data(), pkt.size());
                break;
            }
        }
    }
}

void MqttLoopbackBroker::acceptLoop(std::intptr_t listener) {
    while (running_.load()) {
        sockaddr_in cli{};
        socklen_t clen = sizeof(cli);
        const std::intptr_t cs = static_cast<std::intptr_t>(
            ::accept(static_cast<SOCKET>(listener), reinterpret_cast<sockaddr*>(&cli), &clen));
        if (cs < 0) break;
        try {
            clientThreads_.emplace_back([this, cs]() { handleClient(cs); });
        } catch (...) {
            auto rejected = cs;
            closeSock(rejected);
            break;
        }
    }
}

void MqttLoopbackBroker::handleClient(std::intptr_t sock) {
    setSockTimeout(sock, 2000);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        clients_.push_back({sock, {}});
    }
    std::uint8_t hdr = 0;
    std::vector<std::uint8_t> body;
    while (running_.load() && readMqttPacket(sock, hdr, body)) {
        const std::uint8_t pktType = static_cast<std::uint8_t>(hdr >> 4);
        if (pktType == 1) { // CONNECT -> CONNACK
            const std::uint8_t ack[4] = {0x20u, 0x02u, 0x00u, 0x00u};
            sendAll(sock, ack, 4);
        } else if (pktType == 3) { // PUBLISH
            if (body.size() >= 2) {
                const std::size_t tlen = (static_cast<std::size_t>(body[0]) << 8) | body[1];
                const std::uint8_t qos = (hdr >> 1) & 0x03u;
                std::size_t off = 2 + tlen + (qos > 0 ? 2 : 0);
                if (2 + tlen <= body.size() && off <= body.size()) {
                    const std::string topic(reinterpret_cast<const char*>(body.data() + 2), tlen);
                    const std::string payload(reinterpret_cast<const char*>(body.data() + off), body.size() - off);
                    std::lock_guard<std::mutex> lk(mtx_);
                    retained_[topic] = payload;
                    fanoutPublishLocked(topic, payload);
                }
            }
        } else if (pktType == 8) { // SUBSCRIBE -> SUBACK
            if (body.size() >= 5) {
                const std::uint8_t pidHi = body[0], pidLo = body[1];
                const std::size_t tlen = (static_cast<std::size_t>(body[2]) << 8) | body[3];
                if (4 + tlen <= body.size()) {
                    const std::string filter(reinterpret_cast<const char*>(body.data() + 4), tlen);
                    std::lock_guard<std::mutex> lk(mtx_);
                    for (auto& c : clients_) {
                        if (c.sock == sock) {
                            c.subscriptions.push_back(filter);
                            break;
                        }
                    }
                }
                const std::uint8_t suback[5] = {0x90u, 0x03u, pidHi, pidLo, 0x00u};
                sendAll(sock, suback, 5);
            }
        } else if (pktType == 12) { // PINGREQ -> PINGRESP
            const std::uint8_t resp[2] = {0xD0u, 0x00u};
            sendAll(sock, resp, 2);
        } else if (pktType == 14) { // DISCONNECT
            break;
        }
    }
    {
        std::lock_guard<std::mutex> lk(mtx_);
        clients_.erase(std::remove_if(clients_.begin(), clients_.end(),
                                      [sock](const ClientConn& c) { return c.sock == sock; }),
                       clients_.end());
    }
    closeSock(sock);
}

MqttLoopbackClient::~MqttLoopbackClient() { disconnect(); }

bool MqttLoopbackClient::connectTo(const std::string& host, std::uint16_t port,
                                   const std::string& clientId, int timeoutMs,
                                   std::string* errOut) {
    if (host != "127.0.0.1") {
        if (errOut) *errOut = "MQTT simulado solo permite 127.0.0.1";
        return false;
    }
    disconnect();
    ensureWsa();
    const std::intptr_t s = static_cast<std::intptr_t>(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (s < 0) { if (errOut) *errOut = "socket() MQTT cliente fallo"; return false; }
    setSockTimeout(s, timeoutMs);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1 ||
        ::connect(static_cast<SOCKET>(s), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        std::intptr_t tmp = s; closeSock(tmp);
        if (errOut) *errOut = "connect() MQTT fallo";
        return false;
    }
    // Build MQTT 3.1.1 CONNECT packet
    std::vector<std::uint8_t> body = {
        0x00, 0x04, 'M', 'Q', 'T', 'T', // Protocol Name
        0x04,                           // Protocol Level 4 (3.1.1)
        0x02,                           // Clean Session
        0x00, 0x3C                      // Keep Alive 60s
    };
    body.push_back(static_cast<std::uint8_t>((clientId.size() >> 8) & 0xFF));
    body.push_back(static_cast<std::uint8_t>(clientId.size() & 0xFF));
    body.insert(body.end(), clientId.begin(), clientId.end());
    std::vector<std::uint8_t> pkt = {0x10u};
    encodeMqttRemLen(pkt, body.size());
    pkt.insert(pkt.end(), body.begin(), body.end());
    if (!sendAll(s, pkt.data(), pkt.size())) {
        std::intptr_t tmp = s; closeSock(tmp);
        return false;
    }
    std::uint8_t hdr = 0;
    std::vector<std::uint8_t> ack;
    if (!readMqttPacket(s, hdr, ack) || (hdr >> 4) != 2 || ack.size() < 2 || ack[1] != 0x00) {
        std::intptr_t tmp = s; closeSock(tmp);
        if (errOut) *errOut = "CONNACK MQTT invalido";
        return false;
    }
    sock_ = s;
    return true;
}

void MqttLoopbackClient::disconnect() {
    if (sock_ >= 0) {
        const std::uint8_t disc[2] = {0xE0u, 0x00u};
        sendAll(sock_, disc, 2);
        closeSock(sock_);
    }
}

bool MqttLoopbackClient::publish(const std::string& topic, const std::string& payload) {
    if (sock_ < 0) return false;
    const auto pkt = buildMqttPublishPacket(topic, payload);
    return sendAll(sock_, pkt.data(), pkt.size());
}

bool MqttLoopbackClient::subscribe(const std::string& topic) {
    if (sock_ < 0) return false;
    const std::uint16_t pid = nextPacketId_++;
    std::vector<std::uint8_t> body;
    body.push_back(static_cast<std::uint8_t>((pid >> 8) & 0xFF));
    body.push_back(static_cast<std::uint8_t>(pid & 0xFF));
    body.push_back(static_cast<std::uint8_t>((topic.size() >> 8) & 0xFF));
    body.push_back(static_cast<std::uint8_t>(topic.size() & 0xFF));
    body.insert(body.end(), topic.begin(), topic.end());
    body.push_back(0x00u); // QoS 0
    std::vector<std::uint8_t> pkt = {0x82u};
    encodeMqttRemLen(pkt, body.size());
    pkt.insert(pkt.end(), body.begin(), body.end());
    if (!sendAll(sock_, pkt.data(), pkt.size())) return false;
    std::uint8_t hdr = 0;
    std::vector<std::uint8_t> suback;
    return readMqttPacket(sock_, hdr, suback) && (hdr >> 4) == 9;
}

bool MqttLoopbackClient::ping() {
    if (sock_ < 0) return false;
    const std::uint8_t req[2] = {0xC0u, 0x00u};
    if (!sendAll(sock_, req, 2)) return false;
    std::uint8_t hdr = 0;
    std::vector<std::uint8_t> resp;
    return readMqttPacket(sock_, hdr, resp) && (hdr >> 4) == 13;
}

bool MqttLoopbackClient::readMessage(MqttMessage& out, int timeoutMs) {
    if (sock_ < 0) return false;
    setSockTimeout(sock_, timeoutMs);
    std::uint8_t hdr = 0;
    std::vector<std::uint8_t> body;
    if (!readMqttPacket(sock_, hdr, body) || (hdr >> 4) != 3 || body.size() < 2) return false;
    const std::size_t tlen = (static_cast<std::size_t>(body[0]) << 8) | body[1];
    if (2 + tlen > body.size()) return false;
    out.topic.assign(reinterpret_cast<const char*>(body.data() + 2), tlen);
    out.payload.assign(reinterpret_cast<const char*>(body.data() + 2 + tlen), body.size() - 2 - tlen);
    return true;
}

// ============================================================================
// Integrated Closed-Loop SCADA Runner (PLC + Modbus TCP/RTU + MQTT + OPC-UA)
// ============================================================================

ScadaClosedLoopResult runScadaClosedLoopDemo(const std::string& scenario, double hmiSetpoint, int simulatedScans) {
    ScadaClosedLoopResult res;
    res.scenario = scenario;
    if (simulatedScans < 1 || simulatedScans > 64 || !std::isfinite(hmiSetpoint)) {
        res.error = "SCADA simulado requiere 1..64 scans y setpoint finito";
        return res;
    }
    res.setpoint = std::clamp(hmiSetpoint, 0.0, 100.0);

    PlcRuntime plc;
    plc.setVar("SETPOINT", res.setpoint);
    plc.setVar("LEVEL", 20.0);
    plc.setVar("MOTOR_I", 0.0);
    plc.setVar("PUMP_CMD", 0.0);
    plc.setVar("ALARM", 0.0);

    const std::string stProg = R"ST(
IF LEVEL < SETPOINT THEN
    PUMP_CMD := 1;
    LEVEL := LEVEL + 5;
    MOTOR_I := 4.2;
ELSE
    PUMP_CMD := 0;
    MOTOR_I := 0.2;
END_IF;
IF LEVEL > 90 THEN
    ALARM := 1;
ELSE
    ALARM := 0;
END_IF;
)ST";

    // 1. Modbus TCP server + client + RTU CRC-16 check
    ModbusTcpServer mbSrv(32, 32);
    mbSrv.bindHoldingRegToTag(0, "SETPOINT", false, 10.0);
    mbSrv.bindHoldingRegToTag(1, "LEVEL", true, 10.0);
    mbSrv.bindHoldingRegToTag(2, "MOTOR_I", true, 100.0);
    mbSrv.bindCoilToTag(0, "PUMP_CMD", true);
    mbSrv.bindCoilToTag(1, "ALARM", true);

    std::string err;
    if (!mbSrv.start("127.0.0.1", 0, &err)) {
        res.error = "Modbus TCP start: " + err;
        return res;
    }

    ModbusTcpClient mbCli;
    if (mbCli.connectTo("127.0.0.1", mbSrv.port(), 2000, &err)) {
        const auto wSp = mbCli.writeSingleRegister(0, static_cast<std::uint16_t>(std::round(res.setpoint * 10.0)));
        // Each simulated 20 ms scan adds five units while pumping. From
        // 20 to 95 takes 15 scans; scan 16 settles the motor at idle.
        const auto scan1 = mbSrv.syncAndRunStructuredText(plc, stProg, simulatedScans, 20.0);
        res.plcScans = scan1.scansExecuted;
        const auto rHold = mbCli.readHoldingRegisters(0, 3);
        const auto rCoils = mbCli.readCoils(0, 2);
        res.modbusTcpOk = wSp.ok && scan1.ok && rHold.ok && rHold.regs.size() == 3 && rCoils.ok && rCoils.bits.size() == 2;
        if (rHold.ok && rHold.regs.size() == 3) {
            res.tankLevel = rHold.regs[1] / 10.0;
            res.motorCurrentA = rHold.regs[2] / 100.0;
        }
        if (rCoils.ok && rCoils.bits.size() >= 2) {
            res.alarmActive = rCoils.bits[1];
        }
        // Negative test: illegal address (>32 regs) must return exception 0x02
        const auto badAddr = mbCli.readHoldingRegisters(200, 2);
        res.modbusIllegalAddrRejected = !badAddr.ok && badAddr.exceptionCode == 0x02;
        mbCli.close();
    }

    // 2. Modbus RTU framing with valid CRC-16 & corrupted CRC-16 negative test
    {
        const std::vector<std::uint8_t> fc03Pdu = {0x03, 0x00, 0x00, 0x00, 0x03};
        const auto rtuReq = encodeModbusRtuFrame(1, fc03Pdu);
        std::string rtuErr;
        const auto rtuResp = dispatchModbusRtuFrame(mbSrv, rtuReq, &rtuErr);
        res.modbusRtuOk = (rtuResp.size() == 11 && rtuResp[0] == 1 && rtuResp[1] == 0x03 && rtuResp[2] == 6);

        auto corrupted = rtuReq;
        corrupted.back() ^= 0xFFu;
        std::string badErr;
        const auto badResp = dispatchModbusRtuFrame(mbSrv, corrupted, &badErr);
        res.modbusRtuBadCrcRejected = badResp.empty() && !badErr.empty();
    }
    mbSrv.stop();

    // 3. MQTT v3.1.1 broker + HMI subscriber + process tag publisher
    MqttLoopbackBroker broker;
    if (broker.start("127.0.0.1", 0, &err)) {
        MqttLoopbackClient hmi;
        MqttLoopbackClient plcPub;
        if (hmi.connectTo("127.0.0.1", broker.port(), "hmi_sub") &&
            plcPub.connectTo("127.0.0.1", broker.port(), "plc_pub")) {
            const bool subOk = hmi.subscribe("plant/#");
            const bool pingOk = hmi.ping();
            plcPub.publish("plant/tank/level", std::to_string(res.tankLevel));
            plcPub.publish("plant/motor/current", std::to_string(res.motorCurrentA));
            plcPub.publish("plant/alarm/state", res.alarmActive ? "1" : "0");
            for (int i = 0; i < 3; ++i) {
                MqttMessage msg;
                if (hmi.readMessage(msg, 400)) res.mqttDelivered.push_back(std::move(msg));
            }
            res.mqttOk = subOk && pingOk && res.mqttDelivered.size() == 3;
            hmi.disconnect();
            plcPub.disconnect();
        }
        broker.stop();
    }

    // 4. OPC-UA Binary TCP browse/read, plus local node change tracking (not a subscription)
    OpcUaTcpServer uaSrv;
    uaSrv.registerNode("ns=2;s=PLC.SETPOINT", "SETPOINT", OpcUaVariant::fromDouble(res.setpoint), true, "SETPOINT", false);
    uaSrv.registerNode("ns=2;s=PLC.LEVEL", "LEVEL", OpcUaVariant::fromDouble(20.0), false, "LEVEL", true);
    uaSrv.registerNode("ns=2;s=PLC.MOTOR_I", "MOTOR_I", OpcUaVariant::fromDouble(0.0), false, "MOTOR_I", true);
    if (uaSrv.start("127.0.0.1", 0, &err)) {
        OpcUaTcpClient uaCli;
        if (uaCli.connectTo("127.0.0.1", uaSrv.port(), 2000, &err)) {
            constexpr auto levelNode = "ns=2;s=PLC.LEVEL";
            OpcUaVariant beforeLvl;
            const bool readBefore = uaSrv.getNodeValue(levelNode, beforeLvl) &&
                                    beforeLvl.type == OpcUaValueType::Double;
            const bool setLevel = uaSrv.setNodeValue(levelNode, OpcUaVariant::fromDouble(res.tankLevel));
            const bool setCurrent = uaSrv.setNodeValue("ns=2;s=PLC.MOTOR_I", OpcUaVariant::fromDouble(res.motorCurrentA));
            // One snapshot update after the scans, not per-scan OPC-UA monitoring.
            const bool levelChanged = readBefore && std::fabs(res.tankLevel - beforeLvl.doubleVal) > 1e-6;
            if (setLevel && levelChanged)
                res.opcUaEvents.push_back({levelNode, beforeLvl.doubleVal, res.tankLevel});
            const auto rd = uaCli.readNode(levelNode);
            const auto br = uaCli.browse("ns=2;s=PLC.");
            res.opcUaOk = readBefore && setLevel && setCurrent && rd.ok && br.ok &&
                          rd.value.type == OpcUaValueType::Double &&
                          std::fabs(rd.value.doubleVal - res.tankLevel) < 1e-6 && br.nodes.size() >= 3;
            uaCli.close();
        }
        uaSrv.stop();
    }

    res.ok = res.modbusTcpOk && res.modbusRtuOk && res.modbusRtuBadCrcRejected &&
             res.modbusIllegalAddrRejected && res.mqttOk && res.opcUaOk;
    if (!res.ok && res.error.empty()) res.error = "Algun subprotocolo SCADA no completo el ciclo";
    return res;
}

std::string scadaClosedLoopResultToJson(const ScadaClosedLoopResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"lab.scada-bus/1\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"scenario\":" << q(r.scenario)
       << ",\"modbusTcpOk\":" << boolean(r.modbusTcpOk)
       << ",\"modbusRtuOk\":" << boolean(r.modbusRtuOk)
       << ",\"modbusRtuBadCrcRejected\":" << boolean(r.modbusRtuBadCrcRejected)
       << ",\"modbusIllegalAddrRejected\":" << boolean(r.modbusIllegalAddrRejected)
       << ",\"mqttOk\":" << boolean(r.mqttOk)
       << ",\"opcUaOk\":" << boolean(r.opcUaOk)
       << ",\"plcScans\":" << r.plcScans
       << ",\"setpoint\":" << r.setpoint
       << ",\"tankLevel\":" << r.tankLevel
       << ",\"motorCurrentA\":" << r.motorCurrentA
       << ",\"alarmActive\":" << boolean(r.alarmActive)
       << ",\"mqttDeliveredCount\":" << r.mqttDelivered.size()
       << ",\"opcUaEventCount\":" << r.opcUaEvents.size() << "}";
    return os.str();
}

} // namespace lab::control
