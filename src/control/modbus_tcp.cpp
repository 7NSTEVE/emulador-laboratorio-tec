#include "control/modbus_tcp.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace lab::control {
namespace {

void ensureSocketInit() {
#ifdef _WIN32
    static const bool inited = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    (void)inited;
#endif
}

void closeNativeSocket(std::intptr_t s) {
    if (s < 0) return;
#ifdef _WIN32
    closesocket(static_cast<SOCKET>(s));
#else
    ::close(static_cast<int>(s));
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

std::uint16_t rdBe16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

void wrBe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

} // namespace

ModbusTcpServer::ModbusTcpServer(std::size_t coilCount, std::size_t regCount)
    : coils_(std::max<std::size_t>(1, coilCount), false),
      discreteInputs_(std::max<std::size_t>(1, coilCount), false),
      holdingRegs_(std::max<std::size_t>(1, regCount), 0u),
      inputRegs_(std::max<std::size_t>(1, regCount), 0u) {}

ModbusTcpServer::~ModbusTcpServer() { stop(); }

bool ModbusTcpServer::start(const std::string& bindHost, std::uint16_t port, std::string* errOut) {
    stop();
    ensureSocketInit();

#ifdef _WIN32
    SOCKET ls = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) {
        if (errOut) *errOut = "socket() fallo";
        return false;
    }
#else
    int ls = ::socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) {
        if (errOut) *errOut = "socket() fallo";
        return false;
    }
#endif
    int opt = 1;
    ::setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, bindHost.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    if (::bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(ls, 8) != 0) {
        closeNativeSocket(static_cast<std::intptr_t>(ls));
        if (errOut) *errOut = "bind()/listen() fallo";
        return false;
    }

    sockaddr_in bound{};
    socklen_t blen = sizeof(bound);
    if (::getsockname(ls, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
        port_.store(ntohs(bound.sin_port));
    } else {
        port_.store(port);
    }

    listenSock_ = static_cast<std::intptr_t>(ls);
    running_.store(true);
    serverThread_ = std::thread(&ModbusTcpServer::acceptLoop, this);
    return true;
}

void ModbusTcpServer::stop() {
    if (!running_.exchange(false) && listenSock_ < 0) return;
    const std::intptr_t ls = listenSock_;
    listenSock_ = -1;
    closeNativeSocket(ls);
    if (serverThread_.joinable()) serverThread_.join();
    port_.store(0);
}

void ModbusTcpServer::setCoil(std::uint16_t addr, bool val) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (addr < coils_.size()) coils_[addr] = val;
}
bool ModbusTcpServer::getCoil(std::uint16_t addr) const {
    std::lock_guard<std::mutex> lk(mtx_);
    return addr < coils_.size() ? coils_[addr] : false;
}
void ModbusTcpServer::setDiscreteInput(std::uint16_t addr, bool val) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (addr < discreteInputs_.size()) discreteInputs_[addr] = val;
}
bool ModbusTcpServer::getDiscreteInput(std::uint16_t addr) const {
    std::lock_guard<std::mutex> lk(mtx_);
    return addr < discreteInputs_.size() ? discreteInputs_[addr] : false;
}
void ModbusTcpServer::setHoldingRegister(std::uint16_t addr, std::uint16_t val) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (addr < holdingRegs_.size()) holdingRegs_[addr] = val;
}
std::uint16_t ModbusTcpServer::getHoldingRegister(std::uint16_t addr) const {
    std::lock_guard<std::mutex> lk(mtx_);
    return addr < holdingRegs_.size() ? holdingRegs_[addr] : 0u;
}
void ModbusTcpServer::setInputRegister(std::uint16_t addr, std::uint16_t val) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (addr < inputRegs_.size()) inputRegs_[addr] = val;
}
std::uint16_t ModbusTcpServer::getInputRegister(std::uint16_t addr) const {
    std::lock_guard<std::mutex> lk(mtx_);
    return addr < inputRegs_.size() ? inputRegs_[addr] : 0u;
}

void ModbusTcpServer::bindCoilToTag(std::uint16_t addr, const std::string& tag, bool isOutputFromPlc) {
    std::lock_guard<std::mutex> lk(mtx_);
    coilBindings_[addr] = {tag, isOutputFromPlc, 1.0};
}

void ModbusTcpServer::bindHoldingRegToTag(std::uint16_t addr, const std::string& tag,
                                          bool isOutputFromPlc, double scale) {
    std::lock_guard<std::mutex> lk(mtx_);
    regBindings_[addr] = {tag, isOutputFromPlc, scale > 0.0 ? scale : 1.0};
}

PlcRunResult ModbusTcpServer::syncAndRunStructuredText(PlcRuntime& plc, const std::string& stProgram,
                                                       int scans, double cycleTimeMs) {
    std::lock_guard<std::mutex> lk(mtx_);
    for (const auto& [addr, b] : coilBindings_) {
        if (!b.isOutputFromPlc && addr < coils_.size()) {
            plc.setVar(b.tag, coils_[addr] ? 1.0 : 0.0);
        }
    }
    for (const auto& [addr, b] : regBindings_) {
        if (!b.isOutputFromPlc && addr < holdingRegs_.size()) {
            plc.setVar(b.tag, static_cast<double>(holdingRegs_[addr]) / b.scale);
        }
    }
    PlcRunResult res = plc.runStructuredText(stProgram, scans, cycleTimeMs);
    if (res.ok) {
        for (const auto& [addr, b] : coilBindings_) {
            if (b.isOutputFromPlc && addr < coils_.size()) {
                coils_[addr] = plc.getBool(b.tag);
            }
        }
        for (const auto& [addr, b] : regBindings_) {
            if (b.isOutputFromPlc && addr < holdingRegs_.size()) {
                const double scaled = std::round(plc.getVar(b.tag) * b.scale);
                holdingRegs_[addr] = static_cast<std::uint16_t>(std::clamp(scaled, 0.0, 65535.0));
            }
        }
    }
    return res;
}

std::vector<std::uint8_t> ModbusTcpServer::handleFrame(const std::vector<std::uint8_t>& req) {
    if (req.size() < 8) return {};
    const std::uint16_t txnId = rdBe16(req.data() + 0);
    const std::uint16_t protoId = rdBe16(req.data() + 2);
    const std::uint8_t unitId = req[6];
    const std::uint8_t fc = req[7];
    if (protoId != 0) return {};

    std::vector<std::uint8_t> pdu;
    auto makeExc = [&](std::uint8_t excCode) {
        pdu = {static_cast<std::uint8_t>(fc | 0x80u), excCode};
    };

    std::lock_guard<std::mutex> lk(mtx_);
    if (fc == 0x01 || fc == 0x02) {
        if (req.size() < 12) { makeExc(0x03); }
        else {
            const std::uint16_t addr = rdBe16(req.data() + 8);
            const std::uint16_t qty = rdBe16(req.data() + 10);
            const auto& table = (fc == 0x01) ? coils_ : discreteInputs_;
            if (qty == 0 || qty > 2000) makeExc(0x03);
            else if (static_cast<std::size_t>(addr) + qty > table.size()) makeExc(0x02);
            else {
                const std::uint8_t byteCnt = static_cast<std::uint8_t>((qty + 7u) / 8u);
                pdu.push_back(fc);
                pdu.push_back(byteCnt);
                for (std::uint8_t b = 0; b < byteCnt; ++b) {
                    std::uint8_t val = 0;
                    for (int bit = 0; bit < 8; ++bit) {
                        const std::size_t idx = static_cast<std::size_t>(b) * 8u + static_cast<std::size_t>(bit);
                        if (idx < qty && table[addr + idx]) val |= static_cast<std::uint8_t>(1u << bit);
                    }
                    pdu.push_back(val);
                }
            }
        }
    } else if (fc == 0x03 || fc == 0x04) {
        if (req.size() < 12) { makeExc(0x03); }
        else {
            const std::uint16_t addr = rdBe16(req.data() + 8);
            const std::uint16_t qty = rdBe16(req.data() + 10);
            const auto& table = (fc == 0x03) ? holdingRegs_ : inputRegs_;
            if (qty == 0 || qty > 125) makeExc(0x03);
            else if (static_cast<std::size_t>(addr) + qty > table.size()) makeExc(0x02);
            else {
                pdu.push_back(fc);
                pdu.push_back(static_cast<std::uint8_t>(qty * 2u));
                for (std::uint16_t i = 0; i < qty; ++i) wrBe16(pdu, table[addr + i]);
            }
        }
    } else if (fc == 0x05) {
        if (req.size() < 12) { makeExc(0x03); }
        else {
            const std::uint16_t addr = rdBe16(req.data() + 8);
            const std::uint16_t val = rdBe16(req.data() + 10);
            if (val != 0x0000u && val != 0xFF00u) makeExc(0x03);
            else if (addr >= coils_.size()) makeExc(0x02);
            else {
                coils_[addr] = (val == 0xFF00u);
                pdu.push_back(fc); wrBe16(pdu, addr); wrBe16(pdu, val);
            }
        }
    } else if (fc == 0x06) {
        if (req.size() < 12) { makeExc(0x03); }
        else {
            const std::uint16_t addr = rdBe16(req.data() + 8);
            const std::uint16_t val = rdBe16(req.data() + 10);
            if (addr >= holdingRegs_.size()) makeExc(0x02);
            else {
                holdingRegs_[addr] = val;
                pdu.push_back(fc); wrBe16(pdu, addr); wrBe16(pdu, val);
            }
        }
    } else if (fc == 0x0F) {
        if (req.size() < 13) { makeExc(0x03); }
        else {
            const std::uint16_t addr = rdBe16(req.data() + 8);
            const std::uint16_t qty = rdBe16(req.data() + 10);
            const std::uint8_t bc = req[12];
            if (qty == 0 || qty > 1968 || bc != (qty + 7u) / 8u || req.size() < 13u + bc) makeExc(0x03);
            else if (static_cast<std::size_t>(addr) + qty > coils_.size()) makeExc(0x02);
            else {
                for (std::uint16_t i = 0; i < qty; ++i) {
                    coils_[addr + i] = ((req[13u + i / 8u] >> (i % 8u)) & 1u) != 0;
                }
                pdu.push_back(fc); wrBe16(pdu, addr); wrBe16(pdu, qty);
            }
        }
    } else if (fc == 0x10) {
        if (req.size() < 13) { makeExc(0x03); }
        else {
            const std::uint16_t addr = rdBe16(req.data() + 8);
            const std::uint16_t qty = rdBe16(req.data() + 10);
            const std::uint8_t bc = req[12];
            if (qty == 0 || qty > 123 || bc != qty * 2u || req.size() < 13u + bc) makeExc(0x03);
            else if (static_cast<std::size_t>(addr) + qty > holdingRegs_.size()) makeExc(0x02);
            else {
                for (std::uint16_t i = 0; i < qty; ++i) {
                    holdingRegs_[addr + i] = rdBe16(req.data() + 13u + i * 2u);
                }
                pdu.push_back(fc); wrBe16(pdu, addr); wrBe16(pdu, qty);
            }
        }
    } else {
        makeExc(0x01); // Illegal Function
    }

    std::vector<std::uint8_t> resp;
    resp.reserve(7 + pdu.size());
    wrBe16(resp, txnId);
    wrBe16(resp, 0u);
    wrBe16(resp, static_cast<std::uint16_t>(1u + pdu.size()));
    resp.push_back(unitId);
    resp.insert(resp.end(), pdu.begin(), pdu.end());
    return resp;
}

void ModbusTcpServer::acceptLoop() {
    while (running_.load()) {
        const std::intptr_t ls = listenSock_;
        if (ls < 0) break;
        sockaddr_in cli{};
        socklen_t clen = sizeof(cli);
#ifdef _WIN32
        SOCKET cs = ::accept(static_cast<SOCKET>(ls), reinterpret_cast<sockaddr*>(&cli), &clen);
        if (cs == INVALID_SOCKET) {
            if (!running_.load()) break;
            continue;
        }
        handleClientSocket(static_cast<std::intptr_t>(cs));
#else
        int cs = ::accept(static_cast<int>(ls), reinterpret_cast<sockaddr*>(&cli), &clen);
        if (cs < 0) {
            if (!running_.load()) break;
            continue;
        }
        handleClientSocket(static_cast<std::intptr_t>(cs));
#endif
    }
}

void ModbusTcpServer::handleClientSocket(std::intptr_t cs) {
    while (running_.load()) {
        std::uint8_t hdr[7]{};
        if (!recvExact(cs, hdr, 7)) break;
        const std::uint16_t remLen = rdBe16(hdr + 4);
        if (remLen < 2 || remLen > 260) break;
        std::vector<std::uint8_t> frame(6u + remLen);
        std::memcpy(frame.data(), hdr, 7);
        if (remLen > 1 && !recvExact(cs, frame.data() + 7, remLen - 1u)) break;
        const auto resp = handleFrame(frame);
        if (resp.empty() || !sendAll(cs, resp.data(), resp.size())) break;
    }
    closeNativeSocket(cs);
}

ModbusTcpClient::~ModbusTcpClient() { close(); }

bool ModbusTcpClient::connectTo(const std::string& host, std::uint16_t port, int timeoutMs, std::string* errOut) {
    close();
    ensureSocketInit();
#ifdef _WIN32
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { if (errOut) *errOut = "socket() fallo"; return false; }
    DWORD tv = static_cast<DWORD>(std::max(100, timeoutMs));
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
    int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { if (errOut) *errOut = "socket() fallo"; return false; }
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closeNativeSocket(static_cast<std::intptr_t>(s));
        if (errOut) *errOut = "connect() fallo";
        return false;
    }
    sock_ = static_cast<std::intptr_t>(s);
    return true;
}

void ModbusTcpClient::close() {
    closeNativeSocket(sock_);
    sock_ = -1;
}

ModbusResponse ModbusTcpClient::sendRawPdu(std::uint8_t unitId, const std::vector<std::uint8_t>& pdu) {
    ModbusResponse resp;
    if (sock_ < 0 || pdu.empty()) { resp.error = "Cliente Modbus no conectado"; return resp; }
    const std::uint16_t txn = nextTxnId_++;
    std::vector<std::uint8_t> frame;
    wrBe16(frame, txn);
    wrBe16(frame, 0u);
    wrBe16(frame, static_cast<std::uint16_t>(1u + pdu.size()));
    frame.push_back(unitId);
    frame.insert(frame.end(), pdu.begin(), pdu.end());

    if (!sendAll(sock_, frame.data(), frame.size())) {
        resp.error = "Error enviando trama Modbus TCP";
        return resp;
    }
    std::uint8_t hdr[7]{};
    if (!recvExact(sock_, hdr, 7)) {
        resp.error = "Timeout/error leyendo cabecera MBAP";
        return resp;
    }
    const std::uint16_t rxTxn = rdBe16(hdr + 0);
    const std::uint16_t rem = rdBe16(hdr + 4);
    if (rxTxn != txn || rem < 2 || rem > 260) {
        resp.error = "Cabecera MBAP invalida";
        return resp;
    }
    std::vector<std::uint8_t> rxPdu(rem - 1u);
    if (!recvExact(sock_, rxPdu.data(), rxPdu.size())) {
        resp.error = "Error leyendo PDU Modbus TCP";
        return resp;
    }
    resp.functionCode = rxPdu[0];
    if ((rxPdu[0] & 0x80u) != 0 && rxPdu.size() >= 2) {
        resp.exceptionCode = rxPdu[1];
        resp.error = "Excepcion Modbus " + std::to_string(resp.exceptionCode);
        return resp;
    }
    resp.ok = true;
    if ((rxPdu[0] == 0x01 || rxPdu[0] == 0x02) && rxPdu.size() >= 2) {
        const std::uint8_t bc = rxPdu[1];
        for (std::size_t b = 0; b < bc && 2u + b < rxPdu.size(); ++b) {
            for (int bit = 0; bit < 8; ++bit) {
                resp.bits.push_back(((rxPdu[2u + b] >> bit) & 1u) != 0);
            }
        }
    } else if ((rxPdu[0] == 0x03 || rxPdu[0] == 0x04) && rxPdu.size() >= 2) {
        const std::uint8_t bc = rxPdu[1];
        for (std::size_t off = 0; off + 1 < bc && 2u + off + 1 < rxPdu.size(); off += 2) {
            resp.regs.push_back(rdBe16(rxPdu.data() + 2u + off));
        }
    }
    return resp;
}

ModbusResponse ModbusTcpClient::readCoils(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId) {
    std::vector<std::uint8_t> pdu{0x01};
    wrBe16(pdu, startAddr); wrBe16(pdu, quantity);
    auto r = sendRawPdu(unitId, pdu);
    if (r.ok && r.bits.size() > quantity) r.bits.resize(quantity);
    return r;
}

ModbusResponse ModbusTcpClient::readDiscreteInputs(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId) {
    std::vector<std::uint8_t> pdu{0x02};
    wrBe16(pdu, startAddr); wrBe16(pdu, quantity);
    auto r = sendRawPdu(unitId, pdu);
    if (r.ok && r.bits.size() > quantity) r.bits.resize(quantity);
    return r;
}

ModbusResponse ModbusTcpClient::readHoldingRegisters(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId) {
    std::vector<std::uint8_t> pdu{0x03};
    wrBe16(pdu, startAddr); wrBe16(pdu, quantity);
    return sendRawPdu(unitId, pdu);
}

ModbusResponse ModbusTcpClient::readInputRegisters(std::uint16_t startAddr, std::uint16_t quantity, std::uint8_t unitId) {
    std::vector<std::uint8_t> pdu{0x04};
    wrBe16(pdu, startAddr); wrBe16(pdu, quantity);
    return sendRawPdu(unitId, pdu);
}

ModbusResponse ModbusTcpClient::writeSingleCoil(std::uint16_t addr, bool value, std::uint8_t unitId) {
    std::vector<std::uint8_t> pdu{0x05};
    wrBe16(pdu, addr); wrBe16(pdu, value ? 0xFF00u : 0x0000u);
    return sendRawPdu(unitId, pdu);
}

ModbusResponse ModbusTcpClient::writeSingleRegister(std::uint16_t addr, std::uint16_t value, std::uint8_t unitId) {
    std::vector<std::uint8_t> pdu{0x06};
    wrBe16(pdu, addr); wrBe16(pdu, value);
    return sendRawPdu(unitId, pdu);
}

ModbusResponse ModbusTcpClient::writeMultipleCoils(std::uint16_t startAddr, const std::vector<bool>& values, std::uint8_t unitId) {
    const std::uint16_t qty = static_cast<std::uint16_t>(values.size());
    const std::uint8_t bc = static_cast<std::uint8_t>((qty + 7u) / 8u);
    std::vector<std::uint8_t> pdu{0x0F};
    wrBe16(pdu, startAddr); wrBe16(pdu, qty); pdu.push_back(bc);
    for (std::uint8_t b = 0; b < bc; ++b) {
        std::uint8_t v = 0;
        for (int bit = 0; bit < 8; ++bit) {
            const std::size_t idx = static_cast<std::size_t>(b) * 8u + static_cast<std::size_t>(bit);
            if (idx < qty && values[idx]) v |= static_cast<std::uint8_t>(1u << bit);
        }
        pdu.push_back(v);
    }
    return sendRawPdu(unitId, pdu);
}

ModbusResponse ModbusTcpClient::writeMultipleRegisters(std::uint16_t startAddr, const std::vector<std::uint16_t>& values, std::uint8_t unitId) {
    const std::uint16_t qty = static_cast<std::uint16_t>(values.size());
    std::vector<std::uint8_t> pdu{0x10};
    wrBe16(pdu, startAddr); wrBe16(pdu, qty); pdu.push_back(static_cast<std::uint8_t>(qty * 2u));
    for (std::uint16_t v : values) wrBe16(pdu, v);
    return sendRawPdu(unitId, pdu);
}

} // namespace lab::control
