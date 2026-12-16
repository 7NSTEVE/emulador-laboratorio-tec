#include "control/opcua_tcp.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
static void closeSock(std::intptr_t s) { if (s >= 0) closesocket(static_cast<SOCKET>(s)); }
static void initSockets() {
    static std::atomic<bool> inited{false};
    if (!inited.exchange(true)) { WSADATA wd{}; WSAStartup(MAKEWORD(2, 2), &wd); }
}
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
static void closeSock(std::intptr_t s) { if (s >= 0) ::close(static_cast<int>(s)); }
static void initSockets() {}
#endif

#include <algorithm>
#include <cstring>

namespace lab::control {

namespace {

// OPC-UA Binary Service NodeIds (IEC 62541-6 / Part 4)
constexpr std::uint32_t kSvcBrowseReq  = 527u;
constexpr std::uint32_t kSvcBrowseResp = 530u;
constexpr std::uint32_t kSvcReadReq    = 631u;
constexpr std::uint32_t kSvcReadResp   = 634u;
constexpr std::uint32_t kSvcWriteReq   = 673u;
constexpr std::uint32_t kSvcWriteResp  = 676u;

void putU8(std::vector<std::uint8_t>& b, std::uint8_t v) { b.push_back(v); }
void putU32(std::vector<std::uint8_t>& b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    b.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    b.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    b.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}
void putI32(std::vector<std::uint8_t>& b, std::int32_t v) { putU32(b, static_cast<std::uint32_t>(v)); }
void putF64(std::vector<std::uint8_t>& b, double v) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<std::uint8_t>((bits >> (i * 8)) & 0xFFu));
}
void putStr(std::vector<std::uint8_t>& b, const std::string& s) {
    putI32(b, static_cast<std::int32_t>(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}
void putVariant(std::vector<std::uint8_t>& b, const OpcUaVariant& v) {
    putU8(b, static_cast<std::uint8_t>(v.type));
    if (v.type == OpcUaValueType::Boolean) putU8(b, v.boolVal ? 1u : 0u);
    else if (v.type == OpcUaValueType::Int32) putI32(b, v.intVal);
    else putF64(b, v.doubleVal);
}

bool getU8(const std::vector<std::uint8_t>& b, std::size_t& off, std::uint8_t& out) {
    if (off + 1 > b.size()) return false;
    out = b[off++];
    return true;
}
bool getU32(const std::vector<std::uint8_t>& b, std::size_t& off, std::uint32_t& out) {
    if (off + 4 > b.size()) return false;
    out = static_cast<std::uint32_t>(b[off]) |
          (static_cast<std::uint32_t>(b[off + 1]) << 8) |
          (static_cast<std::uint32_t>(b[off + 2]) << 16) |
          (static_cast<std::uint32_t>(b[off + 3]) << 24);
    off += 4;
    return true;
}
bool getI32(const std::vector<std::uint8_t>& b, std::size_t& off, std::int32_t& out) {
    std::uint32_t u = 0;
    if (!getU32(b, off, u)) return false;
    out = static_cast<std::int32_t>(u);
    return true;
}
bool getF64(const std::vector<std::uint8_t>& b, std::size_t& off, double& out) {
    if (off + 8 > b.size()) return false;
    std::uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) bits |= (static_cast<std::uint64_t>(b[off + i]) << (i * 8));
    off += 8;
    std::memcpy(&out, &bits, sizeof(out));
    return true;
}
bool getStr(const std::vector<std::uint8_t>& b, std::size_t& off, std::string& out) {
    std::int32_t len = 0;
    if (!getI32(b, off, len)) return false;
    if (len < 0) { out.clear(); return true; }
    if (static_cast<std::size_t>(len) > 65536 || off + static_cast<std::size_t>(len) > b.size()) return false;
    out.assign(reinterpret_cast<const char*>(b.data() + off), static_cast<std::size_t>(len));
    off += static_cast<std::size_t>(len);
    return true;
}
bool getVariant(const std::vector<std::uint8_t>& b, std::size_t& off, OpcUaVariant& out) {
    std::uint8_t t = 0;
    if (!getU8(b, off, t)) return false;
    if (t == static_cast<std::uint8_t>(OpcUaValueType::Boolean)) {
        std::uint8_t bv = 0;
        if (!getU8(b, off, bv)) return false;
        out = OpcUaVariant::fromBool(bv != 0);
        return true;
    }
    if (t == static_cast<std::uint8_t>(OpcUaValueType::Int32)) {
        std::int32_t iv = 0;
        if (!getI32(b, off, iv)) return false;
        out = OpcUaVariant::fromInt32(iv);
        return true;
    }
    if (t == static_cast<std::uint8_t>(OpcUaValueType::Double)) {
        double dv = 0.0;
        if (!getF64(b, off, dv)) return false;
        out = OpcUaVariant::fromDouble(dv);
        return true;
    }
    return false;
}

std::vector<std::uint8_t> wrapHeader(const char msgType[3], char chunkType, const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> out;
    out.reserve(8 + body.size());
    out.push_back(static_cast<std::uint8_t>(msgType[0]));
    out.push_back(static_cast<std::uint8_t>(msgType[1]));
    out.push_back(static_cast<std::uint8_t>(msgType[2]));
    out.push_back(static_cast<std::uint8_t>(chunkType));
    putU32(out, static_cast<std::uint32_t>(8 + body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

bool sendAll(std::intptr_t sock, const std::uint8_t* data, std::size_t len) {
    std::size_t sent = 0;
    while (sent < len) {
        const int n = ::send(static_cast<SocketHandle>(sock),
                             reinterpret_cast<const char*>(data + sent),
                             static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

bool recvExact(std::intptr_t sock, std::uint8_t* dst, std::size_t len) {
    std::size_t got = 0;
    while (got < len) {
        const int n = ::recv(static_cast<SocketHandle>(sock),
                             reinterpret_cast<char*>(dst + got),
                             static_cast<int>(len - got), 0);
        if (n <= 0) return false;
        got += static_cast<std::size_t>(n);
    }
    return true;
}

bool recvOpcUaFrame(std::intptr_t sock, std::vector<std::uint8_t>& frame) {
    std::uint8_t hdr[8]{};
    if (!recvExact(sock, hdr, 8)) return false;
    const std::uint32_t totalLen = static_cast<std::uint32_t>(hdr[4]) |
                                   (static_cast<std::uint32_t>(hdr[5]) << 8) |
                                   (static_cast<std::uint32_t>(hdr[6]) << 16) |
                                   (static_cast<std::uint32_t>(hdr[7]) << 24);
    if (totalLen < 8 || totalLen > 1024u * 1024u) return false;
    frame.resize(totalLen);
    std::memcpy(frame.data(), hdr, 8);
    if (totalLen > 8 && !recvExact(sock, frame.data() + 8, totalLen - 8)) return false;
    return true;
}

} // namespace

// ============================================================================
// OpcUaTcpServer
// ============================================================================

OpcUaTcpServer::~OpcUaTcpServer() { stop(); }

std::string OpcUaTcpServer::endpointUrl() const {
    return "opc.tcp://127.0.0.1:" + std::to_string(port_.load());
}

bool OpcUaTcpServer::start(const std::string& bindHost, std::uint16_t port, std::string* errOut) {
    stop();
    initSockets();
    SocketHandle s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidSocket) {
        if (errOut) *errOut = "No se pudo crear socket OPC-UA TCP";
        return false;
    }
    int opt = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, bindHost.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(s, 8) != 0) {
        closeSock(static_cast<std::intptr_t>(s));
        if (errOut) *errOut = "No se pudo enlazar/escuchar OPC-UA TCP en " + bindHost;
        return false;
    }
    sockaddr_in bound{};
    socklen_t blen = sizeof(bound);
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
        port_.store(ntohs(bound.sin_port));
    }
    listenSock_ = static_cast<std::intptr_t>(s);
    running_.store(true);
    serverThread_ = std::thread([this]() { acceptLoop(); });
    return true;
}

void OpcUaTcpServer::stop() {
    running_.store(false);
    if (listenSock_ >= 0) {
        closeSock(listenSock_);
        listenSock_ = -1;
    }
    if (serverThread_.joinable()) {
        serverThread_.join();
    }
    port_.store(0);
}

void OpcUaTcpServer::registerNode(const std::string& nodeId, const std::string& browseName,
                                  OpcUaVariant initialValue, bool writable,
                                  const std::string& plcTag, bool isOutputFromPlc) {
    std::lock_guard<std::mutex> lk(mtx_);
    NodeEntry e;
    e.desc.nodeId = nodeId;
    e.desc.browseName = browseName;
    e.desc.valueType = initialValue.type;
    e.desc.writable = writable;
    e.val = initialValue;
    e.plcTag = plcTag;
    e.isOutputFromPlc = isOutputFromPlc;
    nodes_[nodeId] = std::move(e);
}

bool OpcUaTcpServer::setNodeValue(const std::string& nodeId, const OpcUaVariant& value) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = nodes_.find(nodeId);
    if (it == nodes_.end()) return false;
    it->second.val = value;
    it->second.desc.valueType = value.type;
    return true;
}

bool OpcUaTcpServer::getNodeValue(const std::string& nodeId, OpcUaVariant& out) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = nodes_.find(nodeId);
    if (it == nodes_.end()) return false;
    out = it->second.val;
    return true;
}

PlcRunResult OpcUaTcpServer::syncAndRunStructuredText(PlcRuntime& plc, const std::string& stProgram,
                                                      int scans, double cycleTimeMs) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        for (const auto& [nid, entry] : nodes_) {
            if (!entry.plcTag.empty() && !entry.isOutputFromPlc) {
                if (entry.val.type == OpcUaValueType::Boolean) plc.setVar(entry.plcTag, entry.val.boolVal ? 1.0 : 0.0);
                else plc.setVar(entry.plcTag, entry.val.doubleVal);
            }
        }
    }
    const PlcRunResult res = plc.runStructuredText(stProgram, scans, cycleTimeMs);
    if (res.ok) {
        std::lock_guard<std::mutex> lk(mtx_);
        for (auto& [nid, entry] : nodes_) {
            if (!entry.plcTag.empty() && entry.isOutputFromPlc) {
                if (entry.desc.valueType == OpcUaValueType::Boolean) {
                    entry.val = OpcUaVariant::fromBool(plc.getBool(entry.plcTag));
                } else if (entry.desc.valueType == OpcUaValueType::Int32) {
                    entry.val = OpcUaVariant::fromInt32(static_cast<std::int32_t>(plc.getVar(entry.plcTag)));
                } else {
                    entry.val = OpcUaVariant::fromDouble(plc.getVar(entry.plcTag));
                }
            }
        }
    }
    return res;
}

std::vector<std::uint8_t> OpcUaTcpServer::handleMessage(const std::vector<std::uint8_t>& frame,
                                                        std::uint32_t& channelId, std::uint32_t& tokenId) {
    if (frame.size() < 8) {
        std::vector<std::uint8_t> errBody;
        putU32(errBody, kOpcUaBadDecodingError);
        putStr(errBody, "Truncated OPC-UA frame");
        return wrapHeader("ERR", 'F', errBody);
    }
    const std::string mtype(reinterpret_cast<const char*>(frame.data()), 3);
    const char chunk = static_cast<char>(frame[3]);
    std::size_t off = 8;

    if (mtype == "HEL" && chunk == 'F') {
        std::uint32_t protoVer = 0, rxBuf = 0, txBuf = 0, maxMsg = 0, maxChunk = 0;
        std::string ep;
        if (!getU32(frame, off, protoVer) || !getU32(frame, off, rxBuf) || !getU32(frame, off, txBuf) ||
            !getU32(frame, off, maxMsg) || !getU32(frame, off, maxChunk) || !getStr(frame, off, ep)) {
            std::vector<std::uint8_t> eb; putU32(eb, kOpcUaBadDecodingError); putStr(eb, "Invalid HEL");
            return wrapHeader("ERR", 'F', eb);
        }
        std::vector<std::uint8_t> ack;
        putU32(ack, 0u);          // ProtocolVersion 0
        putU32(ack, 65536u);      // ReceiveBufferSize
        putU32(ack, 65536u);      // SendBufferSize
        putU32(ack, 1048576u);    // MaxMessageSize
        putU32(ack, 1u);          // MaxChunkCount
        return wrapHeader("ACK", 'F', ack);
    }

    if (mtype == "OPN" && chunk == 'F') {
        std::uint32_t reqChan = 0, seqNum = 0, reqId = 0;
        std::string secPolicy;
        if (!getU32(frame, off, reqChan) || !getStr(frame, off, secPolicy) ||
            !getU32(frame, off, seqNum) || !getU32(frame, off, reqId)) {
            std::vector<std::uint8_t> eb; putU32(eb, kOpcUaBadDecodingError); putStr(eb, "Invalid OPN");
            return wrapHeader("ERR", 'F', eb);
        }
        channelId = nextChannelId_.fetch_add(1u);
        tokenId = 1u;
        std::vector<std::uint8_t> opn;
        putU32(opn, channelId);
        putStr(opn, "http://opcfoundation.org/UA/SecurityPolicy#None");
        putU32(opn, seqNum);
        putU32(opn, reqId);
        putU32(opn, tokenId);
        putU32(opn, kOpcUaGood);
        return wrapHeader("OPN", 'F', opn);
    }

    if (mtype == "CLO") {
        channelId = 0;
        tokenId = 0;
        return {};
    }

    if (mtype == "MSG" && chunk == 'F') {
        std::uint32_t chan = 0, tok = 0, seqNum = 0, reqId = 0, svcId = 0;
        if (!getU32(frame, off, chan) || !getU32(frame, off, tok) || !getU32(frame, off, seqNum) ||
            !getU32(frame, off, reqId) || !getU32(frame, off, svcId)) {
            std::vector<std::uint8_t> eb; putU32(eb, kOpcUaBadDecodingError); putStr(eb, "Invalid MSG header");
            return wrapHeader("ERR", 'F', eb);
        }
        std::vector<std::uint8_t> body;
        putU32(body, chan);
        putU32(body, tok);
        putU32(body, seqNum);
        putU32(body, reqId);

        if (svcId == kSvcBrowseReq) {
            std::string rootId;
            if (!getStr(frame, off, rootId)) {
                std::vector<std::uint8_t> eb; putU32(eb, kOpcUaBadDecodingError); putStr(eb, "Invalid Browse");
                return wrapHeader("ERR", 'F', eb);
            }
            putU32(body, kSvcBrowseResp);
            putU32(body, kOpcUaGood);
            std::lock_guard<std::mutex> lk(mtx_);
            std::vector<OpcUaNodeDesc> matches;
            for (const auto& [nid, entry] : nodes_) {
                if (rootId.empty() || nid.rfind(rootId, 0) == 0) {
                    matches.push_back(entry.desc);
                }
            }
            putU32(body, static_cast<std::uint32_t>(matches.size()));
            for (const auto& d : matches) {
                putStr(body, d.nodeId);
                putStr(body, d.browseName);
                putU8(body, static_cast<std::uint8_t>(d.valueType));
                putU8(body, d.writable ? 1u : 0u);
            }
            return wrapHeader("MSG", 'F', body);
        }

        if (svcId == kSvcReadReq) {
            std::string nodeId;
            if (!getStr(frame, off, nodeId)) {
                std::vector<std::uint8_t> eb; putU32(eb, kOpcUaBadDecodingError); putStr(eb, "Invalid Read");
                return wrapHeader("ERR", 'F', eb);
            }
            putU32(body, kSvcReadResp);
            std::lock_guard<std::mutex> lk(mtx_);
            auto it = nodes_.find(nodeId);
            if (it == nodes_.end()) {
                putU32(body, kOpcUaBadNodeIdUnknown);
                putVariant(body, OpcUaVariant::fromDouble(0.0));
            } else {
                putU32(body, kOpcUaGood);
                putVariant(body, it->second.val);
            }
            return wrapHeader("MSG", 'F', body);
        }

        if (svcId == kSvcWriteReq) {
            std::string nodeId;
            OpcUaVariant val;
            if (!getStr(frame, off, nodeId) || !getVariant(frame, off, val)) {
                std::vector<std::uint8_t> eb; putU32(eb, kOpcUaBadDecodingError); putStr(eb, "Invalid Write");
                return wrapHeader("ERR", 'F', eb);
            }
            putU32(body, kSvcWriteResp);
            std::lock_guard<std::mutex> lk(mtx_);
            auto it = nodes_.find(nodeId);
            if (it == nodes_.end()) {
                putU32(body, kOpcUaBadNodeIdUnknown);
            } else if (!it->second.desc.writable) {
                putU32(body, kOpcUaBadNotWritable);
            } else {
                it->second.val = val;
                it->second.desc.valueType = val.type;
                putU32(body, kOpcUaGood);
            }
            return wrapHeader("MSG", 'F', body);
        }

        putU32(body, 0u);
        putU32(body, kOpcUaBadServiceUnsupported);
        return wrapHeader("MSG", 'F', body);
    }

    std::vector<std::uint8_t> eb;
    putU32(eb, kOpcUaBadDecodingError);
    putStr(eb, "Unknown OPC-UA message type");
    return wrapHeader("ERR", 'F', eb);
}

void OpcUaTcpServer::acceptLoop() {
    while (running_.load()) {
        sockaddr_in cli{};
        socklen_t clen = sizeof(cli);
        SocketHandle cs = ::accept(static_cast<SocketHandle>(listenSock_), reinterpret_cast<sockaddr*>(&cli), &clen);
        if (cs == kInvalidSocket) {
            if (!running_.load()) break;
            continue;
        }
        handleClientSocket(static_cast<std::intptr_t>(cs));
        closeSock(static_cast<std::intptr_t>(cs));
    }
}

void OpcUaTcpServer::handleClientSocket(std::intptr_t clientSock) {
    std::uint32_t chanId = 0, tokId = 0;
    std::vector<std::uint8_t> frame;
    while (running_.load() && recvOpcUaFrame(clientSock, frame)) {
        const auto reply = handleMessage(frame, chanId, tokId);
        if (reply.empty()) break; // CLO
        if (!sendAll(clientSock, reply.data(), reply.size())) break;
    }
}

// ============================================================================
// OpcUaTcpClient
// ============================================================================

OpcUaTcpClient::~OpcUaTcpClient() { close(); }

bool OpcUaTcpClient::connectTo(const std::string& host, std::uint16_t port, int timeoutMs, std::string* errOut) {
    close();
    initSockets();
    SocketHandle s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidSocket) {
        if (errOut) *errOut = "No se pudo crear socket cliente OPC-UA";
        return false;
    }
#ifdef _WIN32
    DWORD tv = static_cast<DWORD>(std::max(100, timeoutMs));
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closeSock(static_cast<std::intptr_t>(s));
        if (errOut) *errOut = "No se pudo conectar a OPC-UA TCP " + host + ":" + std::to_string(port);
        return false;
    }
    sock_ = static_cast<std::intptr_t>(s);

    // 1. HEL -> ACK handshake
    std::vector<std::uint8_t> helBody;
    putU32(helBody, 0u);
    putU32(helBody, 65536u);
    putU32(helBody, 65536u);
    putU32(helBody, 1048576u);
    putU32(helBody, 1u);
    putStr(helBody, "opc.tcp://" + host + ":" + std::to_string(port));
    std::vector<std::uint8_t> ackFrame;
    if (!exchangeFrame(wrapHeader("HEL", 'F', helBody), ackFrame, timeoutMs, errOut) ||
        ackFrame.size() < 28 || std::memcmp(ackFrame.data(), "ACKF", 4) != 0) {
        if (errOut && errOut->empty()) *errOut = "Handshake HEL/ACK OPC-UA invalido";
        close();
        return false;
    }

    // 2. OPN SecureChannel (SecurityPolicy#None)
    std::vector<std::uint8_t> opnBody;
    putU32(opnBody, 0u);
    putStr(opnBody, "http://opcfoundation.org/UA/SecurityPolicy#None");
    putU32(opnBody, seqNum_++);
    putU32(opnBody, reqId_++);
    std::vector<std::uint8_t> opnRep;
    if (!exchangeFrame(wrapHeader("OPN", 'F', opnBody), opnRep, timeoutMs, errOut) ||
        opnRep.size() < 24 || std::memcmp(opnRep.data(), "OPNF", 4) != 0) {
        if (errOut && errOut->empty()) *errOut = "OpenSecureChannel OPC-UA fallido";
        close();
        return false;
    }
    std::size_t off = 8;
    std::uint32_t cid = 0, seq = 0, rid = 0, tid = 0, st = 0;
    std::string pol;
    if (!getU32(opnRep, off, cid) || !getStr(opnRep, off, pol) || !getU32(opnRep, off, seq) ||
        !getU32(opnRep, off, rid) || !getU32(opnRep, off, tid) || !getU32(opnRep, off, st) || st != kOpcUaGood) {
        if (errOut && errOut->empty()) *errOut = "OpenSecureChannel status invalido";
        close();
        return false;
    }
    channelId_ = cid;
    tokenId_ = tid;
    return true;
}

void OpcUaTcpClient::close() {
    if (sock_ >= 0) {
        if (channelId_ != 0) {
            std::vector<std::uint8_t> cloBody;
            putU32(cloBody, channelId_);
            putU32(cloBody, tokenId_);
            const auto clo = wrapHeader("CLO", 'F', cloBody);
            (void)sendAll(sock_, clo.data(), clo.size());
        }
        closeSock(sock_);
        sock_ = -1;
    }
    channelId_ = 0;
    tokenId_ = 0;
}

bool OpcUaTcpClient::exchangeFrame(const std::vector<std::uint8_t>& req, std::vector<std::uint8_t>& rep,
                                   int /*timeoutMs*/, std::string* errOut) {
    if (sock_ < 0) {
        if (errOut) *errOut = "Cliente OPC-UA no conectado";
        return false;
    }
    if (!sendAll(sock_, req.data(), req.size())) {
        if (errOut) *errOut = "Error enviando trama OPC-UA";
        return false;
    }
    if (!recvOpcUaFrame(sock_, rep)) {
        if (errOut) *errOut = "Error recibiendo trama OPC-UA";
        return false;
    }
    return true;
}

OpcUaResponse OpcUaTcpClient::browse(const std::string& rootNodeId) {
    OpcUaResponse resp;
    std::vector<std::uint8_t> body;
    putU32(body, channelId_);
    putU32(body, tokenId_);
    putU32(body, seqNum_++);
    putU32(body, reqId_++);
    putU32(body, kSvcBrowseReq);
    putStr(body, rootNodeId);
    std::vector<std::uint8_t> rep;
    if (!exchangeFrame(wrapHeader("MSG", 'F', body), rep, 2000, &resp.error)) return resp;
    std::size_t off = 8;
    std::uint32_t c = 0, t = 0, seq = 0, rid = 0, svc = 0, st = 0, cnt = 0;
    if (!getU32(rep, off, c) || !getU32(rep, off, t) || !getU32(rep, off, seq) || !getU32(rep, off, rid) ||
        !getU32(rep, off, svc) || !getU32(rep, off, st) || !getU32(rep, off, cnt) || svc != kSvcBrowseResp) {
        resp.error = "Respuesta Browse OPC-UA invalida";
        return resp;
    }
    resp.statusCode = st;
    for (std::uint32_t i = 0; i < cnt; ++i) {
        OpcUaNodeDesc d;
        std::uint8_t vt = 0, wr = 0;
        if (!getStr(rep, off, d.nodeId) || !getStr(rep, off, d.browseName) ||
            !getU8(rep, off, vt) || !getU8(rep, off, wr)) break;
        d.valueType = static_cast<OpcUaValueType>(vt);
        d.writable = (wr != 0);
        resp.nodes.push_back(std::move(d));
    }
    resp.ok = (st == kOpcUaGood);
    return resp;
}

OpcUaResponse OpcUaTcpClient::readNode(const std::string& nodeId) {
    OpcUaResponse resp;
    std::vector<std::uint8_t> body;
    putU32(body, channelId_);
    putU32(body, tokenId_);
    putU32(body, seqNum_++);
    putU32(body, reqId_++);
    putU32(body, kSvcReadReq);
    putStr(body, nodeId);
    std::vector<std::uint8_t> rep;
    if (!exchangeFrame(wrapHeader("MSG", 'F', body), rep, 2000, &resp.error)) return resp;
    std::size_t off = 8;
    std::uint32_t c = 0, t = 0, seq = 0, rid = 0, svc = 0, st = 0;
    if (!getU32(rep, off, c) || !getU32(rep, off, t) || !getU32(rep, off, seq) || !getU32(rep, off, rid) ||
        !getU32(rep, off, svc) || !getU32(rep, off, st) || !getVariant(rep, off, resp.value) || svc != kSvcReadResp) {
        resp.error = "Respuesta Read OPC-UA invalida";
        return resp;
    }
    resp.statusCode = st;
    resp.ok = (st == kOpcUaGood);
    return resp;
}

OpcUaResponse OpcUaTcpClient::writeNode(const std::string& nodeId, const OpcUaVariant& value) {
    OpcUaResponse resp;
    std::vector<std::uint8_t> body;
    putU32(body, channelId_);
    putU32(body, tokenId_);
    putU32(body, seqNum_++);
    putU32(body, reqId_++);
    putU32(body, kSvcWriteReq);
    putStr(body, nodeId);
    putVariant(body, value);
    std::vector<std::uint8_t> rep;
    if (!exchangeFrame(wrapHeader("MSG", 'F', body), rep, 2000, &resp.error)) return resp;
    std::size_t off = 8;
    std::uint32_t c = 0, t = 0, seq = 0, rid = 0, svc = 0, st = 0;
    if (!getU32(rep, off, c) || !getU32(rep, off, t) || !getU32(rep, off, seq) || !getU32(rep, off, rid) ||
        !getU32(rep, off, svc) || !getU32(rep, off, st) || svc != kSvcWriteResp) {
        resp.error = "Respuesta Write OPC-UA invalida";
        return resp;
    }
    resp.statusCode = st;
    resp.ok = (st == kOpcUaGood);
    return resp;
}

} // namespace lab::control
