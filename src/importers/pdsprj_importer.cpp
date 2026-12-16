#include "importers/pdsprj_importer.h"
#include "curriculum/json_text.h"
#include "curriculum/sha256.h"
#include "importers/compressed_detail.h"
#include "importers/xml_pull.h"
#include "importers/zip_inflate.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>

namespace lab::importers {
namespace {

std::string toUpperAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string trimAscii(std::string s) {
    auto isSp = [](unsigned char c) { return c <= ' '; };
    s.erase(s.begin(), std::find_if_not(s.begin(), s.end(), isSp));
    while (!s.empty() && isSp(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::uint16_t readU16Le(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t readU32Le(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::int32_t readI32Le(const std::uint8_t* p) {
    return static_cast<std::int32_t>(readU32Le(p));
}

struct BinReader {
    std::span<const std::uint8_t> data;
    std::size_t pos = 0;

    std::span<const std::uint8_t> take(std::size_t n) {
        if (n > data.size() - pos) throw std::runtime_error("TRUNCATED_RECORD");
        auto s = data.subspan(pos, n);
        pos += n;
        return s;
    }
    std::int32_t i32() {
        auto s = take(4);
        return readI32Le(s.data());
    }
    std::string pstr() {
        auto lb = take(1);
        const std::size_t len = lb[0];
        auto s = take(len);
        return std::string(reinterpret_cast<const char*>(s.data()), s.size());
    }
    void expectBytes(std::span<const std::uint8_t> expected) {
        auto got = take(expected.size());
        if (!std::equal(got.begin(), got.end(), expected.begin())) {
            throw std::runtime_error("CDB_LAYOUT_UNSUPPORTED");
        }
    }
};

bool decodeRootCdb(std::span<const std::uint8_t> cdbBytes, PdsprjReport& r, std::string& errOut) {
    try {
        // Cabecera CDB-v7 single-root (little-endian)
        std::vector<std::uint8_t> pre;
        auto pushU32 = [&](std::uint32_t v) {
            pre.push_back(static_cast<std::uint8_t>(v & 0xFF));
            pre.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
            pre.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
            pre.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
        };
        for (std::uint32_t v : {7u, 1u, 1u, 0u}) pushU32(v);
        pre.push_back(4);
        for (char c : std::string_view("ROOT")) pre.push_back(static_cast<std::uint8_t>(c));
        for (int i = 0; i < 5; ++i) pre.push_back(0);
        for (std::uint32_t v : {1u, 1u, 2u, 1u, 3u, 1u}) pushU32(v);
        pre.push_back(0);
        for (std::uint32_t v : {10u, 0u, 2u, 2u, 0u}) pushU32(v);

        BinReader rd{cdbBytes, 0};
        rd.expectBytes(pre);
        r.sheetName = rd.pstr();
        const std::array<std::uint8_t, 8> postSheet = {10,0,0,0, 0,0,0,0};
        rd.expectBytes(postSheet);

        const std::int32_t nInst = rd.i32();
        if (nInst <= 0 || nInst > 4096) throw std::runtime_error("CDB_INSTANCE_COUNT");
        std::size_t totalPins = 0;
        for (std::int32_t i = 0; i < nInst; ++i) {
            const std::int32_t oid = rd.i32();
            const std::int32_t owner = rd.i32();
            const std::int32_t flags = rd.i32();
            const std::int32_t link = rd.i32();
            if (oid <= 0 || r.instances.contains(oid) || owner != 1 || flags != 0 || link != oid) {
                throw std::runtime_error("CDB_OBJECT_ID");
            }
            PdsInstance inst;
            inst.oid = oid;
            inst.ref = rd.pstr();
            const std::int32_t nPins = rd.i32();
            totalPins += static_cast<std::size_t>(std::max(0, nPins));
            if (nPins <= 0 || nPins > 128 || totalPins > 65536) throw std::runtime_error("CDB_PIN_COUNT");
            inst.pins.reserve(static_cast<std::size_t>(nPins));
            for (std::int32_t p = 0; p < nPins; ++p) {
                PdsPin pin;
                pin.name = rd.pstr();
                pin.pad = rd.pstr();
                inst.pins.push_back(std::move(pin));
            }
            const std::int32_t extra = rd.i32();
            const std::int32_t pid = rd.i32();
            const std::int32_t unit = rd.i32();
            if (extra != 0 || pid < 0) throw std::runtime_error("CDB_OBJECT_LINK");
            inst.partId = pid;
            inst.unitIndex = unit;
            r.instances[oid] = std::move(inst);
        }

        const std::array<std::uint8_t, 14> sep = {1,0,0,0, 1,0,0,0, 0,0, 1,0,0,0};
        rd.expectBytes(sep);
        const std::int32_t nParts = rd.i32();
        if (nParts < 0 || nParts > 4096) throw std::runtime_error("CDB_PART_COUNT");
        const std::array<std::uint8_t, 16> partHdr = {1,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0};
        for (std::int32_t i = 0; i < nParts; ++i) {
            const std::int32_t pid = rd.i32();
            rd.expectBytes(partHdr);
            if (pid <= 0 || r.parts.contains(pid)) throw std::runtime_error("CDB_PART_ID");
            PdsPart pt;
            pt.pid = pid;
            pt.ref = rd.pstr();
            pt.model = rd.pstr();
            pt.value = rd.pstr();
            pt.package = rd.pstr();
            const std::int32_t propLen = rd.i32();
            if (propLen < 5 || propLen > 65536) throw std::runtime_error("CDB_PROPERTY_LENGTH");
            auto rawProps = rd.take(static_cast<std::size_t>(propLen - 4));
            if (rawProps.empty() || rawProps.back() != 0) throw std::runtime_error("CDB_PROPERTY_TERMINATOR");
            std::string propText(reinterpret_cast<const char*>(rawProps.data()), rawProps.size() - 1);
            std::istringstream iss(propText);
            std::string line;
            while (std::getline(iss, line)) {
                line = trimAscii(line);
                if (line.size() >= 4 && line.front() == '{' && line.back() == '}') {
                    auto eq = line.find('=');
                    if (eq != std::string::npos && eq > 1) {
                        pt.properties.emplace_back(line.substr(1, eq - 1), line.substr(eq + 1, line.size() - eq - 2));
                    }
                }
            }
            r.parts[pid] = std::move(pt);
        }

        const std::array<std::uint8_t, 4> trailer = {0,0,0,0};
        rd.expectBytes(trailer);
        if (rd.pos != cdbBytes.size()) throw std::runtime_error("CDB_TRAILING_BYTES");
        for (const auto& [oid, inst] : r.instances) {
            if (inst.partId > 0) {
                auto it = r.parts.find(inst.partId);
                if (it == r.parts.end()) throw std::runtime_error("DANGLING_PART");
            }
        }
        r.cdbProfile = "CDB7_SINGLE_ROOT";
        return true;
    } catch (const std::exception& ex) {
        errOut = ex.what();
        return false;
    }
}

bool isValidModelChar(unsigned char c) {
    return std::isalnum(c) || c == '_' || c == ' ' || c == '(' || c == ')' || c == '$' || c == '.' || c == '-';
}

bool decodeRootDsn(std::span<const std::uint8_t> dsn, PdsprjReport& r, std::string& errOut,
                   bool mergeCandidateLabels) {
    try {
        static constexpr char kSig[] = "ISIS SCHEMATIC FILE\x1a";
        if (dsn.size() < 20 || std::memcmp(dsn.data(), kSig, 20) != 0) {
            throw std::runtime_error("DSN_SIGNATURE");
        }
        static const std::array<std::uint8_t, 30> kWireMarker = {
            0x00,0x1d,0x00,0x00, 0x00,0x00,0xc0,0x9e, 0x00,0x00,0x00,0x40,
            0x00,0x00,0x01,0xff, 0xff,0xff,0x00,0xff, 0xff,0xff,0x00,0x02,
            0x7f,'W','I','R','E',0x00
        };
        static const std::array<std::uint8_t, 15> kWireLabelTrailer = {
            'W','I','R','E',' ','L','A','B','E','L',0,0,0,0,0
        };

        std::vector<std::pair<std::size_t, std::size_t>> spans;

        // 1. Extraer registros WIRE y sus etiquetas/polilíneas
        std::size_t searchPos = 0;
        std::size_t prevEnd = 0;
        std::size_t totalPoints = 0;
        while (searchPos + kWireMarker.size() <= dsn.size()) {
            auto it = std::search(dsn.begin() + static_cast<std::ptrdiff_t>(searchPos), dsn.end(),
                                  kWireMarker.begin(), kWireMarker.end());
            if (it == dsn.end()) break;
            const std::size_t w = static_cast<std::size_t>(it - dsn.begin());
            std::size_t p = w + kWireMarker.size();
            if (w < prevEnd) throw std::runtime_error("DSN_OVERLAPPING_WIRES");
            if (r.wires.size() >= 16384 || p + 4 > dsn.size()) throw std::runtime_error("WIRE_LIMIT");
            const std::uint16_t hasLbl = readU16Le(dsn.data() + p);
            p += 2;
            if (hasLbl != 0 && hasLbl != 1) throw std::runtime_error("WIRE_LABEL_LAYOUT");
            PdsWire wire;
            wire.offset = static_cast<std::uint32_t>(w);
            if (hasLbl == 1) {
                if (p + 2 > dsn.size() || dsn[p] != 0xFF) throw std::runtime_error("WIRE_LABEL_MARKER");
                const std::size_t lblLen = dsn[p + 1];
                p += 2;
                if (p + lblLen + 47 + 15 > dsn.size()) throw std::runtime_error("WIRE_LABEL_TRUNCATED");
                wire.label.assign(reinterpret_cast<const char*>(dsn.data() + p), lblLen);
                p += lblLen + 47;
                if (!std::equal(kWireLabelTrailer.begin(), kWireLabelTrailer.end(), dsn.data() + p)) {
                    throw std::runtime_error("WIRE_LABEL_TRAILER");
                }
                p += 15;
            }
            if (p + 2 > dsn.size()) throw std::runtime_error("WIRE_POINTS");
            const std::uint16_t kPts = readU16Le(dsn.data() + p);
            p += 2;
            if (kPts < 2 || kPts > 1024 || p + 8u * kPts > dsn.size()) throw std::runtime_error("WIRE_POINTS");
            totalPoints += kPts;
            if (totalPoints > 131072) throw std::runtime_error("DSN_POINT_LIMIT");
            wire.points.reserve(kPts);
            for (std::uint16_t i = 0; i < kPts; ++i) {
                const std::int32_t px = readI32Le(dsn.data() + p + 8u * i);
                const std::int32_t py = readI32Le(dsn.data() + p + 8u * i + 4u);
                wire.points.emplace_back(px, py);
            }
            prevEnd = p + 8u * kPts;
            spans.emplace_back(w, prevEnd);
            r.wires[wire.offset] = std::move(wire);
            searchPos = prevEnd;
        }
        if (r.wires.empty()) throw std::runtime_error("NO_WIRE_RECORDS");

        // 2. Vincular instancias CDB con registros DSN y sus punteros de cable por pin
        std::set<std::int32_t> matchedOids;
        std::map<std::uint32_t, std::vector<std::string>> wireTerminals;
        std::size_t assignedPins = 0, unassignedPins = 0;

        for (std::size_t pos = 0; pos + 4 < dsn.size(); ++pos) {
            const std::uint8_t nPins = dsn[pos];
            if (nPins < 1 || nPins > 128) continue;
            if (dsn[pos + 1] != 0) continue;
            const std::uint8_t nameLen = dsn[pos + 2];
            if (nameLen < 1 || nameLen > 64) continue;
            const std::size_t k = pos + 3 + nameLen;
            const std::size_t end = k + 25 + 4u * nPins;
            if (end > dsn.size()) continue;
            const std::uint32_t oidU = readU32Le(dsn.data() + k + 12);
            const std::int32_t oid = static_cast<std::int32_t>(oidU);
            auto instIt = r.instances.find(oid);
            if (instIt == r.instances.end()) continue;
            if (instIt->second.pins.size() != nPins) continue;
            bool nameOk = true;
            for (std::size_t i = 0; i < nameLen; ++i) {
                if (!isValidModelChar(dsn[pos + 3 + i])) { nameOk = false; break; }
            }
            if (!nameOk) continue;
            std::string modelName(reinterpret_cast<const char*>(dsn.data() + pos + 3), nameLen);
            if (instIt->second.partId > 0) {
                auto ptIt = r.parts.find(instIt->second.partId);
                if (ptIt != r.parts.end() && ptIt->second.model != modelName) continue;
            }
            if (matchedOids.contains(oid)) throw std::runtime_error("DSN_DUPLICATE_INSTANCE");

            instIt->second.model = modelName;
            instIt->second.x = readI32Le(dsn.data() + k);
            instIt->second.y = readI32Le(dsn.data() + k + 4);
            instIt->second.orientation = readU32Le(dsn.data() + k + 8);
            for (std::size_t slot = 0; slot < nPins; ++slot) {
                const std::uint32_t wRef = readU32Le(dsn.data() + k + 25 + 4u * slot);
                instIt->second.pins[slot].wireOffset = wRef;
                if (wRef != 0) {
                    if (!r.wires.contains(wRef)) throw std::runtime_error("DSN_UNKNOWN_WIRE_POINTER");
                    wireTerminals[wRef].push_back(instIt->second.ref + ":" + instIt->second.pins[slot].name);
                    ++assignedPins;
                } else {
                    ++unassignedPins;
                }
            }
            matchedOids.insert(oid);
            spans.emplace_back(pos, end);
        }
        if (matchedOids.size() != r.instances.size()) throw std::runtime_error("DSN_INSTANCE_COVERAGE");

        // 3. Extraer nodos de unión (junctions) explícitos por punteros a cables
        std::map<std::uint32_t, std::size_t> junctionIncidence;
        std::vector<std::vector<std::uint32_t>> junctions;
        for (std::size_t j = 0; j + 25 <= dsn.size(); ++j) {
            if (dsn[j] != 0x01) continue;
            const std::uint32_t w1 = readU32Le(dsn.data() + j + 9);
            if (!r.wires.contains(w1)) continue;
            const std::int32_t x = readI32Le(dsn.data() + j + 1);
            const std::int32_t y = readI32Le(dsn.data() + j + 5);
            const std::array<std::uint32_t, 4> ws = {
                w1,
                readU32Le(dsn.data() + j + 13),
                readU32Le(dsn.data() + j + 17),
                readU32Le(dsn.data() + j + 21)
            };
            std::vector<std::uint32_t> refs;
            bool valid = true;
            for (std::uint32_t w : ws) {
                if (w == 0) continue;
                auto wit = r.wires.find(w);
                if (wit == r.wires.end()) { valid = false; break; }
                const auto& pts = wit->second.points;
                const std::pair<std::int32_t, std::int32_t> xy{x, y};
                if (pts.front() != xy && pts.back() != xy) { valid = false; break; }
                refs.push_back(w);
            }
            if (!valid || refs.empty()) continue;
            std::set<std::uint32_t> uniq(refs.begin(), refs.end());
            if (uniq.size() != refs.size() || junctions.size() >= 32768) throw std::runtime_error("DSN_JUNCTION_LAYOUT");
            for (std::uint32_t w : refs) ++junctionIncidence[w];
            junctions.push_back(std::move(refs));
            spans.emplace_back(j, j + 25);
        }

        std::sort(spans.begin(), spans.end());
        for (std::size_t i = 1; i < spans.size(); ++i) {
            if (spans[i - 1].second > spans[i].first) throw std::runtime_error("DSN_OVERLAPPING_RECORDS");
        }

        std::size_t badEndpoints = 0;
        for (const auto& [wOff, wire] : r.wires) {
            const std::size_t deg = wireTerminals[wOff].size() + junctionIncidence[wOff];
            if (deg != 2) ++badEndpoints;
        }
        r.junctionCount = junctions.size();
        r.assignedPinCount = assignedPins;
        r.unassignedPinCount = unassignedPins;
        r.badEndpointCount = badEndpoints;
        if (badEndpoints != 0) throw std::runtime_error("DSN_ENDPOINT_COVERAGE");

        // 4. Union-Find para redes explícitas (uniones) y redes fusionadas por etiqueta común
        std::map<std::uint32_t, std::uint32_t> parent;
        for (const auto& [wOff, _] : r.wires) parent[wOff] = wOff;
        auto findRoot = [&](std::uint32_t w) {
            while (parent[w] != w) {
                parent[w] = parent[parent[w]];
                w = parent[w];
            }
            return w;
        };
        auto joinWires = [&](std::uint32_t a, std::uint32_t b) {
            a = findRoot(a);
            b = findRoot(b);
            if (a != b) parent[std::max(a, b)] = std::min(a, b);
        };

        for (const auto& refs : junctions) {
            for (std::size_t i = 1; i < refs.size(); ++i) joinWires(refs[0], refs[i]);
        }

        auto buildNetGroups = [&](bool assignMerged) {
            std::map<std::uint32_t, PdsNetGroup> buckets;
            for (const auto& [wOff, wire] : r.wires) {
                const std::uint32_t root = findRoot(wOff);
                auto& g = buckets[root];
                g.wireOffsets.push_back(wOff);
                if (!wire.label.empty() &&
                    std::find(g.labels.begin(), g.labels.end(), wire.label) == g.labels.end()) {
                    g.labels.push_back(wire.label);
                }
                for (const auto& term : wireTerminals[wOff]) g.terminals.push_back(term);
            }
            std::vector<PdsNetGroup> out;
            int anonIdx = 1;
            std::set<std::string> usedNames{"NC", "__CONST_ZERO"};
            for (auto& [root, g] : buckets) {
                std::sort(g.labels.begin(), g.labels.end());
                std::sort(g.terminals.begin(), g.terminals.end());
                std::string nm = !g.labels.empty() ? g.labels.front() : ("NET_" + std::to_string(anonIdx++));
                if (nm.starts_with("ff_inst_") || nm.starts_with("cnt_inst_") || nm.starts_with('~'))
                    nm = "WIRE_" + nm;
                while (!usedNames.insert(nm).second) nm += "_" + std::to_string(root);
                g.name = nm;
                for (std::uint32_t wOff : g.wireOffsets) {
                    if (assignMerged) r.wires[wOff].mergedNet = g.name;
                    else r.wires[wOff].explicitNet = g.name;
                }
                out.push_back(std::move(g));
            }
            return out;
        };

        r.explicitNets = buildNetGroups(false);

        std::map<std::string, std::uint32_t> labelLeader;
        std::map<std::string, std::vector<std::uint32_t>> labelWires;
        for (const auto& [wOff, wire] : r.wires) {
            if (!wire.label.empty()) {
                labelWires[wire.label].push_back(wOff);
                auto [it, inserted] = labelLeader.emplace(wire.label, wOff);
                if (!inserted) joinWires(it->second, wOff);
            }
        }
        for (const auto& [lbl, offs] : labelWires) {
            std::set<std::string> distinctExplicit;
            for (std::uint32_t wOff : offs) distinctExplicit.insert(r.wires.at(wOff).explicitNet);
            if (distinctExplicit.size() >= 2) {
                PdsLabelLinkEvidence ev;
                ev.label = lbl;
                ev.wireOffsets = offs;
                ev.explicitNetNames.assign(distinctExplicit.begin(), distinctExplicit.end());
                r.labelLinkEvidence.push_back(std::move(ev));
            }
        }
        r.candidateNets = buildNetGroups(true);

        // A matching label may be global, but this DSN profile does not prove
        // its scope. Only physical pointers and junctions drive DigitalCircuit
        // unless mergeCandidateLabels is explicitly requested (marked INFERRED).
        if (r.candidateNets.size() != r.explicitNets.size()) {
            if (mergeCandidateLabels) {
                r.labelMergesInferred = true;
                r.inferredMergedNetCount = r.explicitNets.size() > r.candidateNets.size()
                    ? (r.explicitNets.size() - r.candidateNets.size()) : 0;
                r.warnings.push_back(
                    "PDS: uniones por etiqueta aplicadas en modo INFERRED (sin netlist exportado desde Proteus).");
            } else {
                r.warnings.push_back("PDS: coincidencias de etiqueta sin alcance confirmado; no simuladas como uniones.");
            }
        }
        for (auto& [oid, inst] : r.instances) {
            for (auto& pin : inst.pins) {
                if (pin.wireOffset != 0) {
                    const auto& w = r.wires.at(pin.wireOffset);
                    pin.netName = mergeCandidateLabels ? w.mergedNet : w.explicitNet;
                }
            }
        }
        r.binaryDecoded = true;
        return true;
    } catch (const std::exception& ex) {
        errOut = ex.what();
        return false;
    }
}

void compileDecodedProteusToDigital(PdsprjReport& r, const ProteusSimPolicy& policy) {
    if (!r.binaryDecoded) return;
    using namespace lab::digital;

    if (r.labelMergesInferred) r.assumedByPolicy = true;

    DigitalCircuit circ;
    std::set<std::string> stimuli;
    std::set<std::string> probes;
    std::map<std::string, std::string> counterTestStimuli;
    std::size_t mapped = 0;
    std::size_t unsupported = 0;

    auto findPinNet = [](const PdsInstance& inst, std::string_view pinName) -> std::string {
        const std::string want = toUpperAscii(std::string(pinName));
        for (const auto& p : inst.pins) {
            if (toUpperAscii(p.name) == want) return p.netName;
        }
        return {};
    };
    struct PinPeer { const PdsPin* pin; bool source; bool probe; };
    std::map<std::string, std::vector<PinPeer>> wiredPeers;
    for (const auto& [_, candidate] : r.instances) {
        const auto model = toUpperAscii(candidate.model);
        for (const auto& pin : candidate.pins) {
            if (!pin.netName.empty()) {
                wiredPeers[pin.netName].push_back({&pin, model == "LOGICSTATE" && toUpperAscii(pin.name) == "Q0",
                                                    model.rfind("LOGICPROBE", 0) == 0});
            }
        }
    }

    for (auto& [oid, inst] : r.instances) {
        const std::string m = toUpperAscii(inst.model);
        const std::string safeRef = "inst_" + std::to_string(oid);

        if (m == "LOGICSTATE") {
            std::string net = findPinNet(inst, "Q0");
            if (net.empty() && !inst.pins.empty()) net = inst.pins.front().netName;
            if (!net.empty()) stimuli.insert(net);
            inst.mappedToDigital = true;
            inst.mappingNote = "digital_stimulus:" + net;
            ++mapped;
            continue;
        }
        if (m.rfind("LOGICPROBE", 0) == 0) {
            std::string net = findPinNet(inst, "D0");
            if (net.empty() && !inst.pins.empty()) net = inst.pins.front().netName;
            if (!net.empty()) probes.insert(net);
            inst.mappedToDigital = true;
            inst.mappingNote = "digital_probe:" + net;
            ++mapped;
            continue;
        }

        // Compuertas combinacionales 74xx / genéricas
        auto mapGate = [&](Gate gKind) -> bool {
            std::string outNet;
            std::vector<std::string> inNets;
            for (const auto& p : inst.pins) {
                const std::string pn = toUpperAscii(p.name);
                if (pn == "Y" || pn == "Q" || pn == "OUT") {
                    if (!p.netName.empty()) outNet = p.netName;
                } else if (pn != "VCC" && pn != "GND" && !p.netName.empty()) {
                    inNets.push_back(p.netName);
                }
            }
            if (outNet.empty() || inNets.empty()) return false;
            circ.addGate(outNet, gKind, inNets, 1);
            return true;
        };

        if (m == "74LS08" || m == "74HC08" || m == "AND" || m.rfind("AND_", 0) == 0) {
            inst.mappedToDigital = mapGate(Gate::And);
            inst.mappingNote = inst.mappedToDigital ? "gate:AND" : "unwired_gate";
        } else if (m == "74LS32" || m == "74HC32" || m == "OR" || m.rfind("OR_", 0) == 0) {
            inst.mappedToDigital = mapGate(Gate::Or);
            inst.mappingNote = inst.mappedToDigital ? "gate:OR" : "unwired_gate";
        } else if (m == "74LS386" || m == "74LS86" || m == "XOR" || m.rfind("XOR_", 0) == 0) {
            inst.mappedToDigital = mapGate(Gate::Xor);
            inst.mappingNote = inst.mappedToDigital ? "gate:XOR" : "unwired_gate";
        } else if (m == "74LS02" || m == "NOR" || m.rfind("NOR_", 0) == 0) {
            inst.mappedToDigital = mapGate(Gate::Nor);
            inst.mappingNote = inst.mappedToDigital ? "gate:NOR" : "unwired_gate";
        } else if (m == "74LS00" || m == "NAND" || m.rfind("NAND_", 0) == 0) {
            inst.mappedToDigital = mapGate(Gate::Nand);
            inst.mappingNote = inst.mappedToDigital ? "gate:NAND" : "unwired_gate";
        } else if (m == "74LS04" || m == "NOT" || m == "INV") {
            inst.mappedToDigital = mapGate(Gate::Not);
            inst.mappingNote = inst.mappedToDigital ? "gate:NOT" : "unwired_gate";
        } else if (m == "4013" || m == "CD4013" || m == "74LS74" || m == "DFF") {
            const std::string netD = findPinNet(inst, "D");
            const std::string netClk = findPinNet(inst, "CLK");
            const std::string netQ = findPinNet(inst, "Q");
            const std::string netQn = findPinNet(inst, "$Q$");
            std::string netR = findPinNet(inst, "R");
            std::string netS = findPinNet(inst, "S");
            if (netR.empty()) r.openAsyncControls.push_back(inst.ref + ":R");
            if (netS.empty()) r.openAsyncControls.push_back(inst.ref + ":S");
            if (!netD.empty() && !netClk.empty() && (!netQ.empty() || !netQn.empty())) {
                if (netR.empty()) {
                    netR = "__CONST_ZERO";
                    if (policy.tieOpenAsyncControlsLow) r.assumedByPolicy = true;
                }
                if (netS.empty() && policy.tieOpenAsyncControlsLow) {
                    netS = "__CONST_ZERO";
                    r.assumedByPolicy = true;
                }
                const std::string regPref = "ff_" + safeRef + "_";
                circ.addRegister(regPref, Sequential{Sequence::D, 1, true}, {netD}, netClk, netR);
                const std::string qInternal = regPref + "0";
                if (!netQ.empty()) {
                    if (!netS.empty()) circ.addGate(netQ, Gate::Or, {qInternal, netS}, 1);
                    else circ.addGate(netQ, Gate::Buffer, {qInternal}, 1);
                }
                if (!netQn.empty()) {
                    if (!netS.empty()) circ.addGate(netQn, Gate::Nor, {qInternal, netS}, 1);
                    else circ.addGate(netQn, Gate::Not, {qInternal}, 1);
                }
                inst.mappedToDigital = true;
                inst.mappingNote = "seq:DFF_4013";
            } else {
                inst.mappedToDigital = false;
                inst.mappingNote = "dff_incomplete_pins";
            }
        } else if (m == "74LS193" || m == "74193") {
            auto findAnyPinNet = [&](std::initializer_list<const char*> names) -> std::string {
                for (const char* nm : names) {
                    const std::string net = findPinNet(inst, nm);
                    if (!net.empty()) return net;
                }
                return {};
            };
            std::string netCpu = findAnyPinNet({"UP", "CPU", "CLKU"});
            std::string netCpd = findAnyPinNet({"DOWN", "CPD", "CLKD"});
            std::string netMr  = findAnyPinNet({"MR", "CLR", "RST"});
            std::string netPln = findAnyPinNet({"LOAD", "PL_N", "PL", "$PL$", "LD"});
            if (netMr.empty())  r.openAsyncControls.push_back(inst.ref + ":MR");
            if (netPln.empty()) r.openAsyncControls.push_back(inst.ref + ":PL_n");
            if (netCpu.empty()) r.openAsyncControls.push_back(inst.ref + ":CPU");
            if (netCpd.empty()) r.openAsyncControls.push_back(inst.ref + ":CPD");

            std::vector<std::string> dNets;
            for (int b = 0; b < 4; ++b) {
                std::string dn = findPinNet(inst, "D" + std::to_string(b));
                if (dn.empty()) dn = findPinNet(inst, "P" + std::to_string(b));
                if (dn.empty()) dn = "__CONST_ZERO";
                dNets.push_back(dn);
            }
            const std::string netTcu = findAnyPinNet({"CO", "TCU", "$CO$", "$TCU$"});
            const std::string netTcd = findAnyPinNet({"BO", "TCD", "$BO$", "$TCD$"});

            bool canMap = (!netCpu.empty() || !netCpd.empty());
            std::string unresolvedReason;
            if (!policy.tieOpenAsyncControlsLow) {
                // Strict evidence mode: require explicit physical controls on UP/MR/LOAD/DOWN
                // and distinct stimulus sources (never assign conflicting pilot roles to a shared net).
                const std::pair<const char*, std::string> ctrls[4] = {
                    {"UP", netCpu}, {"MR", netMr}, {"LOAD", netPln}, {"DOWN", netCpd}
                };
                for (const auto& [pinNm, netNm] : ctrls) {
                    if (netNm.empty()) {
                        canMap = false;
                        unresolvedReason = std::string("counter_74LS193_unresolved:open:") + pinNm;
                        break;
                    }
                }
                if (canMap) {
                    for (int a = 0; a < 4 && canMap; ++a) {
                        const auto& [pinNm, netNm] = ctrls[a];
                        bool shared = false;
                        for (int b = 0; b < 4; ++b) {
                            if (b != a && ctrls[b].second == netNm) { shared = true; break; }
                        }
                        if (shared || !stimuli.contains(netNm)) {
                            canMap = false;
                            unresolvedReason = std::string("counter_74LS193_unresolved:unverified_source:") + pinNm;
                        }
                    }
                }
            }
            if (canMap) {
                if (netCpu.empty()) { netCpu = "__CONST_ONE"; r.assumedByPolicy = true; }
                if (netCpd.empty()) { netCpd = "__CONST_ONE"; r.assumedByPolicy = true; }
                if (netMr.empty())  { netMr  = "__CONST_ZERO"; r.assumedByPolicy = true; }
                if (netPln.empty()) { netPln = "__CONST_ONE"; r.assumedByPolicy = true; }
                if (stimuli.contains(netCpu)) counterTestStimuli.emplace(netCpu, "UP");
                if (stimuli.contains(netMr))  counterTestStimuli.emplace(netMr, "MR");
                if (stimuli.contains(netPln) && netPln != "__CONST_ONE") counterTestStimuli.emplace(netPln, "LOAD");
                if (stimuli.contains(netCpd) && netCpd != "__CONST_ONE") counterTestStimuli.emplace(netCpd, "DOWN");

                const std::string cntPref = "cnt_" + safeRef + "_";
                circ.addLs193(cntPref, netCpu, netCpd, netMr, netPln, dNets, netTcu, netTcd);
                for (int b = 0; b < 4; ++b) {
                    const std::string qNet = findPinNet(inst, "Q" + std::to_string(b));
                    if (!qNet.empty()) circ.addGate(qNet, Gate::Buffer, {cntPref + std::to_string(b)}, 1);
                }
                inst.mappedToDigital = true;
                inst.mappingNote = policy.tieOpenAsyncControlsLow
                    ? "seq:74LS193_FULL_POLICY"
                    : "seq:COUNTER4_74LS193_UP_ONLY_PILOT";
            } else {
                inst.mappedToDigital = false;
                inst.mappingNote = unresolvedReason.empty() ? "counter_74LS193_open_controls" : unresolvedReason;
                r.warnings.emplace_back(safeRef + ": 74LS193 sin resolver (" + inst.mappingNote + ").");
            }
        } else {
            inst.mappedToDigital = false;
            inst.mappingNote = "unsupported_proteus_model:" + inst.model;
        }

        if (inst.mappedToDigital) ++mapped;
        else ++unsupported;
    }

    r.mappedDigitalInstances = mapped;
    r.unsupportedDigitalInstances = unsupported;
    r.decodedStimulusNets.assign(stimuli.begin(), stimuli.end());
    r.decodedProbeNets.assign(probes.begin(), probes.end());

    if (mapped == 0) return;

    // Simular la netlist real extraída con secuencia de reset + pulsos de reloj sobre los estímulos decodificados
    try {
        circ.drive("__CONST_ZERO", Logic::Zero, 0);
        circ.drive("__CONST_ONE", Logic::One, 0);
        // Identificar redes de reset, reloj y control presentes en los estímulos reales
        std::vector<std::string> clkNets;
        std::vector<std::string> pilotClks;
        std::vector<std::string> rstNets;
        std::vector<std::string> otherStim;
        for (const auto& sn : r.decodedStimulusNets) {
            if (const auto pilot = counterTestStimuli.find(sn); pilot != counterTestStimuli.end()) {
                if (pilot->second == "UP") pilotClks.push_back(sn);
                else if (pilot->second == "MR") rstNets.push_back(sn);
                else circ.drive(sn, Logic::One, 0);
                continue;
            }
            const std::string up = toUpperAscii(sn);
            if (up.find("RESET") != std::string::npos || up == "RST" || up == "MR") rstNets.push_back(sn);
            else if (up.find("CLK") != std::string::npos || up.find("CLOCK") != std::string::npos) clkNets.push_back(sn);
            else otherStim.push_back(sn);
        }
        // Si ningún estímulo explícito tiene nombre CLK/CLOCK pero existen redes estímulo, buscar un pin CLK conectado a un estímulo
        if (clkNets.empty()) {
            for (const auto& [_, inst] : r.instances) {
                const std::string m = toUpperAscii(inst.model);
                if (m == "4013" || m == "CD4013" || m == "74LS74") {
                    std::string cn = findPinNet(inst, "CLK");
                    if (!cn.empty() && stimuli.contains(cn) &&
                        std::find(clkNets.begin(), clkNets.end(), cn) == clkNets.end()) {
                        clkNets.push_back(cn);
                    }
                }
            }
        }
        clkNets.insert(clkNets.end(), pilotClks.begin(), pilotClks.end());

        for (const auto& sn : rstNets) {
            circ.drive(sn, Logic::One, 0);
            circ.drive(sn, Logic::Zero, 10);
        }
        for (const auto& sn : otherStim) {
            const std::string up = toUpperAscii(sn);
            if (up == "START") {
                circ.drive(sn, Logic::Zero, 0);
                circ.drive(sn, Logic::One, 15);
            } else {
                circ.drive(sn, Logic::Zero, 0);
            }
        }
        for (const auto& cn : clkNets) {
            circ.drive(cn, Logic::Zero, 0);
            for (int cyc = 0; cyc < 8; ++cyc) {
                circ.drive(cn, Logic::One, static_cast<std::uint64_t>(20 + cyc * 20));
                circ.drive(cn, Logic::Zero, static_cast<std::uint64_t>(30 + cyc * 20));
            }
        }
        circ.run(190);
        r.decodedVcd = circ.vcd();
        for (const auto& pn : r.decodedProbeNets) {
            const Logic v = circ.read(pn);
            r.decodedProbeFinalStates[pn] = std::string(1, "01xz"[static_cast<int>(v)]);
        }
        r.decodedCircuit = std::move(circ);
        r.decodedDigitalSimulated = true;

        // Mantener compatibilidad con propiedades de visualización existentes
        r.hasDigitalTwin = true;
        r.twinId = "decoded_proteus_netlist";
        r.twinTitle = "Esquemático Proteus decodificado (" + std::to_string(r.parts.size()) +
                      " partes, " + std::to_string(r.wires.size()) + " cables, " +
                      std::to_string(r.explicitNets.size()) + " redes explicitas)";
        r.twinProvenance = r.labelMergesInferred ? "inferred_label_merge" : "decoded_cdb_dsn_netlist";
        if (r.labelMergesInferred) r.twinTitle += " [INFERRED: uniones por etiqueta]";
        if (r.unassignedPinCount || r.explicitNets.size() != r.candidateNets.size() || unsupported) {
            r.twinTitle += " [simulación parcial]";
            r.warnings.emplace_back("Traza parcial con estímulos de prueba; no equivale a una validación del proyecto completo en VSM.");
        }
        r.digitalTwin = r.decodedCircuit;
        r.twinVcdPreview = r.decodedVcd;
    } catch (const std::exception& ex) {
        r.warnings.push_back(std::string("Simulacion de netlist Proteus decodificada interrumpida: ") + ex.what());
    }
}

std::vector<std::string> extractDsnPartTokens(std::span<const std::uint8_t> dsn) {
    std::set<std::string> found;
    std::string cur;
    auto flush = [&]() {
        if (cur.size() >= 3 && cur.size() <= 32) {
            const std::string up = toUpperAscii(cur);
            if (up.find("74") != std::string::npos || up.find("40") == 0 ||
                up.find("CLOCK") != std::string::npos || up.find("LOGIC") != std::string::npos ||
                up.find("AND") != std::string::npos || up.find("OR") == 0 ||
                up.find("XOR") != std::string::npos || up.find("NAND") != std::string::npos ||
                up.find("NOT") == 0 || up.find("FLIP") != std::string::npos ||
                up.find("DFF") != std::string::npos || up.find("JKFF") != std::string::npos ||
                up.find("LED") != std::string::npos || up.find("ISIS") != std::string::npos ||
                up.find("GRAY") != std::string::npos || up.find("7SEG") != std::string::npos) {
                found.insert(cur);
            }
        }
        cur.clear();
    };
    for (std::uint8_t b : dsn) {
        if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') ||
            b == '_' || b == '-' || b == ' ') {
            cur.push_back(static_cast<char>(b));
        } else {
            flush();
        }
        if (found.size() >= 40) break;
    }
    flush();
    return std::vector<std::string>(found.begin(), found.end());
}

void attachTeachingReference(PdsprjReport& r) {
    // The two P2 exercises have independent examples in DigitalCircuit. A
    // filename does not identify a project, and a reference is never an
    // alternate execution path for an undecodable DSN or a missing wire.
    if (!r.binaryDecoded || r.release != "813" || r.fileVer != "830") return;
    const bool gray = r.sha256 == "e3ba7ac0bacd279d01a8693bd3461d05acdd2c3d75e32e3bd59427e3df04a764";
    const bool fsm = r.sha256 == "70a0598e20df53518e8d3359ab399321967e942055c9e271a20d0292ea02adc6";
    if (!gray && !fsm) return;
    auto& example = r.teachingReference.emplace();
    example.id = gray ? "gray_counter_3bit" : "minimum_ff_fsm";
    example.title = gray ? "Plantilla didáctica: contador Gray de 3 bits"
                         : "Plantilla didáctica: detector Moore 101 de 2 bits";
    auto& c = example.circuit;
    c = gray ? digital::DigitalCircuit::grayCounter(3) : digital::DigitalCircuit::minimumFsm();
    c.drive("reset", digital::Logic::One, 0);
    c.drive("clk", digital::Logic::Zero, 0);
    if (fsm) c.drive("in", digital::Logic::Zero, 0);
    c.drive("reset", digital::Logic::Zero, 5);
    constexpr std::array<bool, 6> seq{true, false, true, false, true, true};
    const std::size_t cycles = gray ? 8 : seq.size();
    for (std::size_t i = 0; i < cycles; ++i) {
        if (fsm) c.drive("in", digital::logic(seq[i]), 8 + i * 10);
        c.drive("clk", digital::Logic::One, 10 + i * 10);
        c.drive("clk", digital::Logic::Zero, 15 + i * 10);
    }
    c.run(15 + cycles * 10);
    example.vcd = c.vcd();
}

} // namespace

PdsprjReport importPdsprjBytes(std::span<const std::uint8_t> data, const std::string& fileNameHint,
                               bool mergeCandidateLabels) {
    ProteusSimPolicy pol;
    pol.mergeSameLabelNets = mergeCandidateLabels;
    return importPdsprjBytes(data, fileNameHint, pol);
}

PdsprjReport importPdsprjBytes(std::span<const std::uint8_t> data, const std::string& fileNameHint,
                               const ProteusSimPolicy& policy) {
    const bool mergeCandidateLabels = policy.mergeSameLabelNets;
    PdsprjReport r;
    r.fileName = fileNameHint;
    if (data.empty()) {
        r.error = "Archivo .pdsprj vacio";
        return r;
    }
    constexpr std::size_t maxArchiveBytes = 64u << 20;
    constexpr std::size_t maxMemberBytes = 16u << 20;
    constexpr std::size_t maxVerifiedBytes = 64u << 20;
    if (data.size() > maxArchiveBytes) {
        r.error = "Contenedor .pdsprj supera el límite de entrada";
        return r;
    }
    r.sha256 = curriculum::Sha256::hashBytes(data);

    const ZipArchive zip = openZipBytes(data, 128);
    if (!zip.ok) {
        r.error = "Contenedor ZIP .pdsprj invalido: " + zip.error;
        return r;
    }
    // Freeze the manifest in ZIP directory order. We key by member path, not
    // hash; distinct paths may legitimately contain exactly the same bytes.
    std::set<std::string> seen;
    for (const auto& entry : zip.entries) {
        r.zipEntries.push_back(entry.name);
        r.archiveMembers.push_back({entry.name, entry.uncompressedSize, entry.compressedSize, entry.method, {}});
        if (!seen.insert(entry.name).second && r.error.empty()) {
            r.error = "Nombre repetido en directorio .pdsprj: " + entry.name;
        }
    }
    if (!r.error.empty()) return r;
    std::optional<detail::Buffer> project, rails, cdb, dsn;
    std::size_t remaining = maxVerifiedBytes;
    std::string requiredError;
    for (auto& member : r.archiveMembers) {
        auto* target = member.path == "PROJECT.XML" ? &project :
                       member.path == "SCRIPTS/PWRRAILS.DAT" ? &rails :
                       member.path == "ROOT.CDB" ? &cdb :
                       member.path == "ROOT.DSN" ? &dsn : nullptr;
        const std::size_t limit = target == &project ? 4u << 20 :
                                  target == &rails ? 1u << 20 : maxMemberBytes;
        // Charge declared output size before decompression; even a failed
        // CRC or stream must not make this budget available a second time.
        if (member.sizeBytes > limit || member.sizeBytes > remaining) {
            r.warnings.push_back("Miembro .pdsprj sin verificar (límite): " + member.path);
            if (target && requiredError.empty()) requiredError = r.warnings.back();
            continue;
        }
        remaining -= member.sizeBytes;
        auto bytes = zip.readEntry(member.path, member.sizeBytes);
        if (!bytes) {
            r.warnings.push_back("Miembro .pdsprj sin verificar: " + member.path + " (" + bytes.error() + ")");
            if (target && requiredError.empty()) requiredError = r.warnings.back();
            continue;
        }
        member.sha256 = curriculum::Sha256::hashBytes(*bytes);
        if (target) *target = std::move(*bytes);
    }
    r.memberIdentityComplete = !r.archiveMembers.empty() &&
        std::all_of(r.archiveMembers.begin(), r.archiveMembers.end(),
                    [](const PdsArchiveMember& member) { return member.sha256.size() == 64; });
    if (!requiredError.empty()) {
        r.error = std::move(requiredError);
        return r;
    }

    // 1. Leer PROJECT.XML
    if (!project) {
        r.error = "PROJECT.XML ausente en .pdsprj";
        return r;
    }
    try {
        const std::string projXml(project->begin(), project->end());
        XmlPull pull(projXml);
        XmlTag t;
        std::vector<std::string> path;
        bool timestamp = false;
        while (pull.next(t)) {
            if (t.closing) {
                if (path.size() == 3 && path[1] == "SCRIPTS" && t.name == "STRING") {
                    auto name = trimAscii(t.text);
                    if (!name.empty()) r.scripts.push_back(std::move(name));
                }
                path.pop_back();
                continue;
            }
            if (path.empty()) {
                if (t.name != "PROJECT") throw std::runtime_error("PROJECT_ROOT");
                // First native writer used root attributes, not TIMESTAMP.
                r.release = t.attr("RELEASE");
                r.fileVer = t.attr("FILEVER");
            } else if (path.size() == 1 && t.name == "TIMESTAMP") {
                if (timestamp || (!r.release.empty() && r.release != t.attr("RELEASE")) ||
                    (!r.fileVer.empty() && r.fileVer != t.attr("FILEVER")))
                    throw std::runtime_error("PROJECT_VERSION_CONFLICT");
                timestamp = true;
                r.release = t.attr("RELEASE");
                r.fileVer = t.attr("FILEVER");
                r.createdTimestamp = t.attr("CREATED");
                r.modifiedTimestamp = t.attr("MODIFIED");
            }
            if (!t.selfClosing) path.push_back(t.name);
        }
    } catch (const std::exception& ex) {
        r.error = std::string("PROJECT.XML inválido: ") + ex.what();
        return r;
    }

    // 2. Leer SCRIPTS/PWRRAILS.DAT si existe
    if (rails) {
        std::istringstream iss{std::string(rails->begin(), rails->end())};
        std::string line;
        while (std::getline(iss, line)) {
            line = trimAscii(line);
            if (!line.empty() && line.front() != '*') r.powerRails.push_back(line);
        }
    } else if (std::find(r.scripts.begin(), r.scripts.end(), "PWRRAILS.DAT") != r.scripts.end()) {
        r.warnings.emplace_back("PROJECT.XML referencia SCRIPTS/PWRRAILS.DAT pero falta el miembro.");
    }

    // 3. Decodificar ROOT.CDB + ROOT.DSN reales
    if (cdb) r.rootCdbBytes = cdb->size();
    if (dsn) {
        r.rootDsnBytes = dsn->size();
        constexpr std::string_view sig = "ISIS SCHEMATIC FILE\x1a";
        r.hasIsisHeader = dsn->size() >= sig.size() && std::equal(sig.begin(), sig.end(), dsn->begin());
        r.dsnDetectedTokens = extractDsnPartTokens(*dsn);
    } else {
        r.warnings.push_back("ROOT.DSN no encontrado en contenedor .pdsprj");
    }

    if (r.release != "813" || r.fileVer != "830") {
        r.warnings.emplace_back("Perfil distinto de 813/830: solo metadatos; no se interpreta el binario.");
    } else if (cdb && dsn) {
        std::string cdbErr, dsnErr;
        if (decodeRootCdb(*cdb, r, cdbErr)) {
            if (decodeRootDsn(*dsn, r, dsnErr, mergeCandidateLabels)) {
                compileDecodedProteusToDigital(r, policy);
            } else {
                r.warnings.push_back("Decodificacion binaria ROOT.DSN incompleta: " + dsnErr);
            }
        } else {
            r.warnings.push_back("Decodificacion binaria ROOT.CDB no aplicable: " + cdbErr);
        }
    }

    if (!r.decodedDigitalSimulated) r.twinProvenance = "metadata_only";
    attachTeachingReference(r);
    r.ok = true;
    return r;
}

PdsprjReport importPdsprj(const std::filesystem::path& path,
                          bool mergeCandidateLabels) {
    ProteusSimPolicy pol;
    pol.mergeSameLabelNets = mergeCandidateLabels;
    return importPdsprj(path, pol);
}

PdsprjReport importPdsprj(const std::filesystem::path& path,
                          const ProteusSimPolicy& policy) {
    try {
        auto bytes = detail::readBounded(path, 64u << 20);
        return importPdsprjBytes(bytes, path.filename().string(), policy);
    } catch (const std::exception& ex) {
        PdsprjReport r;
        r.fileName = path.filename().string();
        r.error = ex.what();
        return r;
    }
}

namespace {

std::uint32_t zipCrc32(std::span<const std::uint8_t> data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::uint8_t b : data) {
        crc ^= b;
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

std::vector<std::uint8_t> buildStoreZip(
    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& entries) {
    std::vector<std::uint8_t> out;
    auto pushU16 = [&](std::vector<std::uint8_t>& buf, std::uint16_t v) {
        buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    };
    auto pushU32 = [&](std::vector<std::uint8_t>& buf, std::uint32_t v) {
        buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    };

    std::vector<std::uint8_t> cd;
    for (const auto& [name, payload] : entries) {
        const std::uint32_t lfhOff = static_cast<std::uint32_t>(out.size());
        const std::uint32_t crc = zipCrc32(payload);
        const std::uint32_t sz = static_cast<std::uint32_t>(payload.size());
        const std::uint16_t nlen = static_cast<std::uint16_t>(name.size());

        pushU32(out, 0x04034B50u);
        pushU16(out, 20u);
        pushU16(out, 0u);
        pushU16(out, 0u); // STORE
        pushU16(out, 0u);
        pushU16(out, 0u);
        pushU32(out, crc);
        pushU32(out, sz);
        pushU32(out, sz);
        pushU16(out, nlen);
        pushU16(out, 0u);
        out.insert(out.end(), name.begin(), name.end());
        out.insert(out.end(), payload.begin(), payload.end());

        pushU32(cd, 0x02014B50u);
        pushU16(cd, 20u);
        pushU16(cd, 20u);
        pushU16(cd, 0u);
        pushU16(cd, 0u);
        pushU16(cd, 0u);
        pushU16(cd, 0u);
        pushU32(cd, crc);
        pushU32(cd, sz);
        pushU32(cd, sz);
        pushU16(cd, nlen);
        pushU16(cd, 0u);
        pushU16(cd, 0u);
        pushU16(cd, 0u);
        pushU16(cd, 0u);
        pushU32(cd, 0u);
        pushU32(cd, lfhOff);
        cd.insert(cd.end(), name.begin(), name.end());
    }
    const std::uint32_t cdOff = static_cast<std::uint32_t>(out.size());
    const std::uint32_t cdSz = static_cast<std::uint32_t>(cd.size());
    out.insert(out.end(), cd.begin(), cd.end());
    pushU32(out, 0x06054B50u);
    pushU16(out, 0u);
    pushU16(out, 0u);
    pushU16(out, static_cast<std::uint16_t>(entries.size()));
    pushU16(out, static_cast<std::uint16_t>(entries.size()));
    pushU32(out, cdSz);
    pushU32(out, cdOff);
    pushU16(out, 0u);
    return out;
}

} // namespace

std::vector<std::uint8_t> exportPdsprjDigitalBytes(const std::vector<PdsExportDevice>& devices,
                                                   const std::string& sheetName) {
    auto pushU16 = [](std::vector<std::uint8_t>& buf, std::uint16_t v) {
        buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    };
    auto pushU32 = [](std::vector<std::uint8_t>& buf, std::uint32_t v) {
        buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    };
    auto pushI32 = [&](std::vector<std::uint8_t>& buf, std::int32_t v) {
        pushU32(buf, static_cast<std::uint32_t>(v));
    };
    auto pushPstr = [](std::vector<std::uint8_t>& buf, const std::string& s) {
        const std::size_t n = std::min<std::size_t>(s.size(), 255);
        buf.push_back(static_cast<std::uint8_t>(n));
        buf.insert(buf.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
    };

    // 1. Build ROOT.CDB (CDB7_SINGLE_ROOT profile)
    std::vector<std::uint8_t> cdb;
    for (std::uint32_t v : {7u, 1u, 1u, 0u}) pushU32(cdb, v);
    pushPstr(cdb, "ROOT");
    for (int i = 0; i < 5; ++i) cdb.push_back(0);
    for (std::uint32_t v : {1u, 1u, 2u, 1u, 3u, 1u}) pushU32(cdb, v);
    cdb.push_back(0);
    for (std::uint32_t v : {10u, 0u, 2u, 2u, 0u}) pushU32(cdb, v);
    pushPstr(cdb, sheetName.empty() ? "Master Sheet" : sheetName);
    for (std::uint8_t b : std::array<std::uint8_t, 8>{10,0,0,0, 0,0,0,0}) cdb.push_back(b);

    pushI32(cdb, static_cast<std::int32_t>(devices.size()));
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const std::int32_t oid = static_cast<std::int32_t>(i + 1);
        const auto& dev = devices[i];
        pushI32(cdb, oid);
        pushI32(cdb, 1);
        pushI32(cdb, 0);
        pushI32(cdb, oid);
        pushPstr(cdb, dev.ref);
        pushI32(cdb, static_cast<std::int32_t>(dev.pinNets.size()));
        for (std::size_t p = 0; p < dev.pinNets.size(); ++p) {
            pushPstr(cdb, dev.pinNets[p].first);
            pushPstr(cdb, std::to_string(p + 1));
        }
        pushI32(cdb, 0);
        pushI32(cdb, oid);
        pushI32(cdb, 0);
    }

    for (std::uint8_t b : std::array<std::uint8_t, 14>{1,0,0,0, 1,0,0,0, 0,0, 1,0,0,0}) cdb.push_back(b);
    pushI32(cdb, static_cast<std::int32_t>(devices.size()));
    const std::array<std::uint8_t, 16> partHdr = {1,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0};
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const std::int32_t pid = static_cast<std::int32_t>(i + 1);
        const auto& dev = devices[i];
        pushI32(cdb, pid);
        cdb.insert(cdb.end(), partHdr.begin(), partHdr.end());
        pushPstr(cdb, dev.ref);
        pushPstr(cdb, dev.model);
        pushPstr(cdb, dev.model);
        pushPstr(cdb, "DIP14");
        const std::string props = "{MODFILE=" + dev.model + "}\n";
        pushI32(cdb, static_cast<std::int32_t>(props.size() + 5));
        cdb.insert(cdb.end(), props.begin(), props.end());
        cdb.push_back(0);
    }
    pushU32(cdb, 0u);

    // 2. Build ROOT.DSN (ISIS SCHEMATIC FILE + exact degree-2 wires + instances + junctions)
    std::vector<std::uint8_t> dsn;
    static constexpr char kSig[] = "ISIS SCHEMATIC FILE\x1a";
    dsn.insert(dsn.end(), kSig, kSig + 20);
    for (int i = 0; i < 12; ++i) dsn.push_back(0);

    static const std::array<std::uint8_t, 30> kWireMarker = {
        0x00,0x1d,0x00,0x00, 0x00,0x00,0xc0,0x9e, 0x00,0x00,0x00,0x40,
        0x00,0x00,0x01,0xff, 0xff,0xff,0x00,0xff, 0xff,0xff,0x00,0x02,
        0x7f,'W','I','R','E',0x00
    };
    static const std::array<std::uint8_t, 15> kWireLabelTrailer = {
        'W','I','R','E',' ','L','A','B','E','L',0,0,0,0,0
    };

    auto emitWire = [&](const std::string& label, std::int32_t x0, std::int32_t y0,
                        std::int32_t x1, std::int32_t y1) -> std::uint32_t {
        const std::uint32_t off = static_cast<std::uint32_t>(dsn.size());
        dsn.insert(dsn.end(), kWireMarker.begin(), kWireMarker.end());
        if (!label.empty()) {
            pushU16(dsn, 1u);
            dsn.push_back(0xFFu);
            const std::size_t n = std::min<std::size_t>(label.size(), 64);
            dsn.push_back(static_cast<std::uint8_t>(n));
            dsn.insert(dsn.end(), label.begin(), label.begin() + static_cast<std::ptrdiff_t>(n));
            dsn.insert(dsn.end(), 47, 0u);
            dsn.insert(dsn.end(), kWireLabelTrailer.begin(), kWireLabelTrailer.end());
        } else {
            pushU16(dsn, 0u);
        }
        pushU16(dsn, 2u);
        pushI32(dsn, x0); pushI32(dsn, y0);
        pushI32(dsn, x1); pushI32(dsn, y1);
        return off;
    };

    std::map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> netPins;
    for (std::size_t di = 0; di < devices.size(); ++di) {
        for (std::size_t pi = 0; pi < devices[di].pinNets.size(); ++pi) {
            const std::string& nn = devices[di].pinNets[pi].second;
            if (!nn.empty()) netPins[nn].emplace_back(di, pi);
        }
    }

    std::vector<std::vector<std::uint32_t>> pinWireOffs(devices.size());
    for (std::size_t di = 0; di < devices.size(); ++di) {
        pinWireOffs[di].assign(devices[di].pinNets.size(), 0u);
    }

    struct JunctionRec {
        std::int32_t x = 0, y = 0;
        std::array<std::uint32_t, 4> ws{0, 0, 0, 0};
    };
    std::vector<JunctionRec> junctions;

    std::int32_t netRow = 1;
    for (const auto& [netName, plist] : netPins) {
        const std::int32_t yBase = netRow * 1000;
        ++netRow;
        if (plist.size() < 2) continue;
        if (plist.size() == 2) {
            const std::uint32_t w = emitWire(netName, 100, yBase, 500, yBase);
            pinWireOffs[plist[0].first][plist[0].second] = w;
            pinWireOffs[plist[1].first][plist[1].second] = w;
        } else {
            std::int32_t jx = 500;
            std::uint32_t prevCarry = 0;
            for (std::size_t k = 0; k < plist.size(); ) {
                const std::size_t rem = plist.size() - k;
                if (prevCarry == 0 && rem <= 4) {
                    JunctionRec jr{jx, yBase, {0, 0, 0, 0}};
                    for (std::size_t m = 0; m < rem; ++m) {
                        const std::uint32_t w = emitWire(m == 0 ? netName : "",
                                                         100 + static_cast<std::int32_t>(m * 80), yBase - 100,
                                                         jx, yBase);
                        pinWireOffs[plist[k + m].first][plist[k + m].second] = w;
                        jr.ws[m] = w;
                    }
                    junctions.push_back(jr);
                    k += rem;
                } else if (prevCarry == 0) {
                    const std::int32_t nextJx = jx + 400;
                    JunctionRec jr{jx, yBase, {0, 0, 0, 0}};
                    for (std::size_t m = 0; m < 3; ++m) {
                        const std::uint32_t w = emitWire(m == 0 ? netName : "",
                                                         100 + static_cast<std::int32_t>(m * 80), yBase - 100,
                                                         jx, yBase);
                        pinWireOffs[plist[k + m].first][plist[k + m].second] = w;
                        jr.ws[m] = w;
                    }
                    const std::uint32_t bridge = emitWire("", jx, yBase, nextJx, yBase);
                    jr.ws[3] = bridge;
                    junctions.push_back(jr);
                    prevCarry = bridge;
                    jx = nextJx;
                    k += 3;
                } else if (rem <= 3) {
                    JunctionRec jr{jx, yBase, {prevCarry, 0, 0, 0}};
                    for (std::size_t m = 0; m < rem; ++m) {
                        const std::uint32_t w = emitWire("",
                                                         jx + static_cast<std::int32_t>(m * 60), yBase - 100,
                                                         jx, yBase);
                        pinWireOffs[plist[k + m].first][plist[k + m].second] = w;
                        jr.ws[1 + m] = w;
                    }
                    junctions.push_back(jr);
                    k += rem;
                } else {
                    const std::int32_t nextJx = jx + 400;
                    JunctionRec jr{jx, yBase, {prevCarry, 0, 0, 0}};
                    for (std::size_t m = 0; m < 2; ++m) {
                        const std::uint32_t w = emitWire("",
                                                         jx + static_cast<std::int32_t>(m * 60), yBase - 100,
                                                         jx, yBase);
                        pinWireOffs[plist[k + m].first][plist[k + m].second] = w;
                        jr.ws[1 + m] = w;
                    }
                    const std::uint32_t bridge = emitWire("", jx, yBase, nextJx, yBase);
                    jr.ws[3] = bridge;
                    junctions.push_back(jr);
                    prevCarry = bridge;
                    jx = nextJx;
                    k += 2;
                }
            }
        }
    }

    for (std::size_t di = 0; di < devices.size(); ++di) {
        const auto& dev = devices[di];
        const std::uint8_t nPins = static_cast<std::uint8_t>(dev.pinNets.size());
        const std::uint8_t nameLen = static_cast<std::uint8_t>(std::min<std::size_t>(dev.model.size(), 64));
        dsn.push_back(0x00);
        dsn.push_back(nPins);
        dsn.push_back(0x00);
        dsn.push_back(nameLen);
        dsn.insert(dsn.end(), dev.model.begin(), dev.model.begin() + nameLen);
        pushI32(dsn, static_cast<std::int32_t>((di + 1) * 500));
        pushI32(dsn, 1000);
        pushU32(dsn, 0u);
        pushU32(dsn, static_cast<std::uint32_t>(di + 1));
        dsn.insert(dsn.end(), 9, 0u);
        for (std::uint32_t wOff : pinWireOffs[di]) pushU32(dsn, wOff);
    }

    for (const auto& jr : junctions) {
        dsn.push_back(0x00);
        dsn.push_back(0x01u);
        pushI32(dsn, jr.x);
        pushI32(dsn, jr.y);
        for (std::uint32_t w : jr.ws) pushU32(dsn, w);
    }

    const std::string projXml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<PROJECT FORMAT_NOTE=\"INFERRED_WRITER_V1\">\n"
        "  <TIMESTAMP RELEASE=\"813\" FILEVER=\"830\"/>\n"
        "  <SCRIPTS><STRING>PWRRAILS.DAT</STRING></SCRIPTS>\n"
        "</PROJECT>\n";
    const std::string pwrRails = "*RAILS\nVCC=+5V\nGND=0V\n*BINDINGS\n";

    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> zipItems;
    zipItems.emplace_back("PROJECT.XML", std::vector<std::uint8_t>(projXml.begin(), projXml.end()));
    zipItems.emplace_back("SCRIPTS/PWRRAILS.DAT", std::vector<std::uint8_t>(pwrRails.begin(), pwrRails.end()));
    zipItems.emplace_back("ROOT.CDB", std::move(cdb));
    zipItems.emplace_back("ROOT.DSN", std::move(dsn));
    return buildStoreZip(zipItems);
}

std::string pdsprjJson(const std::filesystem::path& path,
                       bool mergeCandidateLabels) {
    ProteusSimPolicy pol;
    pol.mergeSameLabelNets = mergeCandidateLabels;
    return pdsprjJson(path, pol);
}

std::string pdsprjJson(const std::filesystem::path& path,
                       const ProteusSimPolicy& policy) {
    using namespace curriculum::detail;
    const auto r = importPdsprj(path, policy);
    std::ostringstream os;
    os << "{\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"sha256\":" << q(r.sha256)
       << ",\"release\":" << q(r.release)
       << ",\"file_ver\":" << q(r.fileVer)
       << ",\"has_isis_header\":" << boolean(r.hasIsisHeader)
       << ",\"root_cdb_bytes\":" << r.rootCdbBytes
       << ",\"root_dsn_bytes\":" << r.rootDsnBytes
       << ",\"binary_decoded\":" << boolean(r.binaryDecoded)
       << ",\"cdb_profile\":" << q(r.cdbProfile)
       << ",\"sheet_name\":" << q(r.sheetName)
       << ",\"part_count\":" << r.parts.size()
       << ",\"instance_count\":" << r.instances.size()
       << ",\"wire_count\":" << r.wires.size()
       << ",\"junction_count\":" << r.junctionCount
       << ",\"assigned_pin_count\":" << r.assignedPinCount
       << ",\"unassigned_pin_count\":" << r.unassignedPinCount
       << ",\"bad_endpoint_count\":" << r.badEndpointCount
       << ",\"explicit_net_count\":" << r.explicitNets.size()
       << ",\"candidate_net_count\":" << r.candidateNets.size()
       << ",\"label_merges_inferred\":" << boolean(r.labelMergesInferred)
       << ",\"assumed_by_policy\":" << boolean(r.assumedByPolicy)
       << ",\"inferred_merged_net_count\":" << r.inferredMergedNetCount
       << ",\"open_async_controls\":" << array(r.openAsyncControls, q)
       << ",\"label_link_evidence\":" << array(r.labelLinkEvidence, [](const PdsLabelLinkEvidence& ev) {
              return "{\"label\":" + q(ev.label) +
                     ",\"wire_offsets\":" + array(ev.wireOffsets, [](std::uint32_t o) { return std::to_string(o); }) +
                     ",\"explicit_nets\":" + array(ev.explicitNetNames, q) + "}";
          })
       << ",\"decoded_digital_simulated\":" << boolean(r.decodedDigitalSimulated)
       << ",\"mapped_digital_instances\":" << r.mappedDigitalInstances
       << ",\"unsupported_digital_instances\":" << r.unsupportedDigitalInstances
       << ",\"decoded_stimulus_nets\":" << array(r.decodedStimulusNets, q)
       << ",\"decoded_probe_nets\":" << array(r.decodedProbeNets, q)
       << ",\"decoded_vcd_bytes\":" << r.decodedVcd.size()
       << ",\"zip_entries\":" << array(r.zipEntries, q)
       << ",\"member_identity_complete\":" << boolean(r.memberIdentityComplete)
       << ",\"archive_members\":" << array(r.archiveMembers, [](const PdsArchiveMember& m) {
              return "{\"path\":" + q(m.path) + ",\"size_bytes\":" + std::to_string(m.sizeBytes) +
                     ",\"compressed_bytes\":" + std::to_string(m.compressedBytes) +
                     ",\"compression_method\":" + std::to_string(m.compressionMethod) +
                     ",\"sha256\":" + (m.sha256.empty() ? "null" : q(m.sha256)) + "}";
          })
       << ",\"scripts\":" << array(r.scripts, q)
       << ",\"power_rails\":" << array(r.powerRails, q)
       << ",\"dsn_tokens\":" << array(r.dsnDetectedTokens, q)
       << ",\"has_digital_twin\":" << boolean(r.hasDigitalTwin)
       << ",\"twin_id\":" << q(r.twinId)
       << ",\"twin_title\":" << q(r.twinTitle)
       << ",\"twin_provenance\":" << q(r.twinProvenance)
       << ",\"teaching_reference\":";
    if (const auto& example = r.teachingReference) {
        os << "{\"id\":" << q(example->id) << ",\"title\":" << q(example->title)
           << ",\"provenance\":\"independent_teaching_template\",\"vcd\":" << q(example->vcd) << "}";
    } else os << "null";
    os << ",\"warnings\":" << array(r.warnings, q)
       << "}";
    return os.str();
}

} // namespace lab::importers
