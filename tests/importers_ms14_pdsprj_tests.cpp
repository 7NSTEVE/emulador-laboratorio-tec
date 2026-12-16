#include "curriculum/tec_resource_index.h"
#include "curriculum/sha256.h"
#include "importers/ms14_importer.h"
#include "importers/ms14_writer.h"
#include "importers/pdsprj_importer.h"
#include "importers/pdsprj_writer.h"
#include "importers/pkware_blast.h"
#include "importers/zip_inflate.h"
#include "lab_circuit.h"
#include "project/universal_project_ir.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

// Helper: construye un flujo PKWARE DCL en modo binario (mode=0, dict=4) con literales + EOS (519)
// En pkware_blast:
// - Header: byte 0 = 0 (binario), byte 1 = 4 (dict bits = 4)
// - Literal: bit 0 seguido de 8 bits LSB-first del byte
// - EOS (n=519): bit 1, símbolo de longitud 15 (código invertido en árbol lengths) + 8 bits de 0xFF
// Vamos a verificar qué bits codifican símbolo 15 en dclTree({2,35,36,53,38,23}):
//   runs: 2 -> 1x len 2; 35(0x23)->3x len 3; 36(0x24)->3x len 4; 53(0x35)->4x len 5; 38(0x26)->3x len 6; 23(0x17)->2x len 7
//   total = 1+3+3+4+3+2 = 16 símbolos (0..15). Símbolo 15 es el último (len=7, código canónico 0b1111111, invertido = 0b0000000)!
//   Extra bits para sym=15: 15-7 = 8 bits; bases[15] = 264; 264 + 255 = 519 => extra = 0xFF!
std::vector<std::uint8_t> encodeDclBinary(const std::string& text) {
    std::vector<std::uint8_t> out;
    out.push_back(0x00); // mode = binary
    out.push_back(0x04); // dict = 4
    std::uint32_t bitBuf = 0;
    unsigned bitCnt = 0;
    auto pushBits = [&](std::uint32_t v, unsigned n) {
        bitBuf |= (v & ((1u << n) - 1u)) << bitCnt;
        bitCnt += n;
        while (bitCnt >= 8) {
            out.push_back(static_cast<std::uint8_t>(bitBuf & 0xFFu));
            bitBuf >>= 8;
            bitCnt -= 8;
        }
    };
    for (unsigned char c : text) {
        pushBits(0u, 1);  // literal flag
        pushBits(c, 8);   // literal byte
    }
    // EOS: flag=1, sym=15 (7 bits inverted = 0b0000000 -> 0), extra=255 (8 bits = 0xFF)
    pushBits(1u, 1);
    pushBits(0u, 7);
    pushBits(255u, 8);
    if (bitCnt > 0) out.push_back(static_cast<std::uint8_t>(bitBuf & 0xFFu));
    return out;
}

std::vector<std::uint8_t> makeSyntheticMs14(const std::string& xml) {
    auto dcl = encodeDclBinary(xml);
    std::vector<std::uint8_t> buf;
    const std::string magic = "MSMCompressedElectronicsWorkbenchXML";
    buf.insert(buf.end(), magic.begin(), magic.end());
    auto pushU32 = [&](std::uint32_t v) {
        buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    };
    pushU32(static_cast<std::uint32_t>(xml.size()));
    pushU32(0u); // high 32 bits of uint64 total
    pushU32(static_cast<std::uint32_t>(xml.size()));
    pushU32(static_cast<std::uint32_t>(dcl.size()));
    buf.insert(buf.end(), dcl.begin(), dcl.end());
    return buf;
}

// Helper: construye un ZIP válido (method 0 stored) en memoria para fixtures independientes en CI
std::vector<std::uint8_t> makeStoredZip(const std::vector<std::pair<std::string, std::string>>& files,
                                       std::string_view undocumentedCodec = {}) {
    std::vector<std::uint8_t> out;
    auto pushU16 = [&](std::uint16_t v) {
        out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    };
    auto pushU32 = [&](std::uint32_t v) {
        out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    };
    struct Rec {
        std::string name;
        std::uint32_t crc, sz, off;
        std::uint16_t codec;
    };
    std::vector<Rec> recs;
    for (const auto& [name, content] : files) {
        std::vector<std::uint8_t> bytes(content.begin(), content.end());
        std::uint32_t crc = lab::importers::computeCrc32(bytes);
        std::uint32_t off = static_cast<std::uint32_t>(out.size());
        pushU32(0x04034B50u);
        const std::uint16_t codec = name == undocumentedCodec ? 93 : 0;
        pushU16(20); pushU16(0); pushU16(codec); pushU16(0); pushU16(0);
        pushU32(crc);
        pushU32(static_cast<std::uint32_t>(bytes.size()));
        pushU32(static_cast<std::uint32_t>(bytes.size()));
        pushU16(static_cast<std::uint16_t>(name.size()));
        pushU16(0);
        out.insert(out.end(), name.begin(), name.end());
        out.insert(out.end(), bytes.begin(), bytes.end());
        recs.push_back({name, crc, static_cast<std::uint32_t>(bytes.size()), off, codec});
    }
    const std::uint32_t cdOff = static_cast<std::uint32_t>(out.size());
    for (const auto& r : recs) {
        pushU32(0x02014B50u);
        pushU16(20); pushU16(20); pushU16(0); pushU16(r.codec); pushU16(0); pushU16(0);
        pushU32(r.crc); pushU32(r.sz); pushU32(r.sz);
        pushU16(static_cast<std::uint16_t>(r.name.size()));
        pushU16(0); pushU16(0); pushU16(0); pushU16(0);
        pushU32(0); pushU32(r.off);
        out.insert(out.end(), r.name.begin(), r.name.end());
    }
    const std::uint32_t cdSz = static_cast<std::uint32_t>(out.size()) - cdOff;
    pushU32(0x06054B50u);
    pushU16(0); pushU16(0);
    pushU16(static_cast<std::uint16_t>(recs.size()));
    pushU16(static_cast<std::uint16_t>(recs.size()));
    pushU32(cdSz); pushU32(cdOff);
    pushU16(0);
    return out;
}

bool completePartition(const lab::importers::ImportReport& r) {
    std::set<std::string> seen;
    for (const auto* group : {&r.mapped, &r.unsupported}) {
        for (const auto& id : *group) {
            const auto it = r.components.find(id);
            if (it == r.components.end() || it->second.mapping.empty() || !seen.insert(id).second)
                return false;
        }
    }
    return seen.size() == r.components.size();
}

bool freePlacement(const lab::LabBenchState& bench) {
    std::set<std::string> holes;
    auto occupy = [&](const std::string& pin) {
        return pin.starts_with("H:") && holes.insert(pin).second;
    };
    for (const auto& c : bench.comps)
        if (!occupy(c.a) || !occupy(c.b)) return false;
    for (const auto& w : bench.wires)
        for (const auto* pin : {&w.a, &w.b})
            if (*pin != "PSU_POS" && *pin != "PSU_NEG" && !occupy(*pin)) return false;
    return true;
}

// Cross-check against the independent proteus_v3.py records. The lowest
// physical offset is a canonical net identifier, not a display label.
std::string terminalFingerprint(const lab::importers::PdsprjReport& r) {
    std::map<std::string, std::uint32_t> physical;
    for (const auto& net : r.explicitNets) {
        if (net.wireOffsets.empty() || !physical.emplace(net.name,
            *std::min_element(net.wireOffsets.begin(), net.wireOffsets.end())).second) return {};
    }
    lab::curriculum::Sha256 h;
    for (const auto& [oid, inst] : r.instances) {
        for (std::size_t i = 0; i < inst.pins.size(); ++i) {
            const auto& p = inst.pins[i];
            if (!p.wireOffset) {
                if (!p.netName.empty()) return {};
            } else if (!physical.contains(p.netName) || !r.wires.contains(p.wireOffset) ||
                       r.wires.at(p.wireOffset).explicitNet != p.netName) return {};
            h.update(std::to_string(oid) + "|" + std::to_string(i) + "|" + p.name + "|" + p.pad + "|" +
                     std::to_string(p.wireOffset) + "|" +
                     std::to_string(p.wireOffset ? physical.at(p.netName) : 0) + "\n");
        }
    }
    return h.finalizeHex();
}

std::size_t linkedPairs(const std::vector<lab::importers::PdsNetGroup>& nets) {
    std::size_t result = 0;
    for (const auto& g : nets) {
        const auto n = g.terminals.size();
        if (n > 1) result += n * (n - 1) / 2;
    }
    return result;
}

bool matchesLesson(const lab::importers::PdsprjReport& r, bool gray) {
    if (!r.teachingReference || r.teachingReference->vcd == r.decodedVcd) return false;
    const auto& example = *r.teachingReference;
    if (example.id != (gray ? "gray_counter_3bit" : "minimum_ff_fsm")) return false;
    const auto trace = lab::digital::parseVcd(example.vcd);
    if (gray) {
        constexpr std::array<int, 9> values{0,1,3,2,6,7,5,4,0};
        for (std::size_t i = 0; i < values.size(); ++i)
            for (int bit = 0; bit < 3; ++bit)
                if (trace.find("bench.q" + std::to_string(bit)).at(5 + i * 10) !=
                    std::to_string((values[i] >> bit) & 1)) return false;
    } else {
        // 101011 contains two overlapping 101 sequences.
        for (int i = 0; i < 6; ++i)
            if (trace.find("bench.detected").at(15 + i * 10) != (i == 2 || i == 4 ? "1" : "0")) return false;
    }
    return true;
}
} // namespace

int main() {
    using namespace lab::importers;

    // =========================================================================
    // 1. PKWARE DCL sintético + pruebas negativas (corrupto, truncado, anti-bomba)
    // =========================================================================
    {
        const std::string payload = "TEC_EL2110_PKWARE_DCL_TEST_0123456789";
        auto dcl = encodeDclBinary(payload);
        auto dec = pkwareBlast(dcl, 1024);
        check(dec.has_value(), "pkwareBlast synthetic ok");
        if (dec) {
            std::string got(dec->begin(), dec->end());
            check(got == payload, "pkwareBlast round-trip exact match");
        }
        // Negativo 1: límite anti-bomba excedido
        auto bomb = pkwareBlast(dcl, 10);
        check(!bomb.has_value(), "pkwareBlast rejects output > maxOutputBytes");

        // Negativo 2: cabecera inválida (mode=9)
        std::vector<std::uint8_t> badHdr = {0x09, 0x04, 0x00, 0x00};
        check(!pkwareBlast(badHdr, 1024).has_value(), "pkwareBlast rejects invalid header mode");

        // Negativo 3: flujo truncado
        std::vector<std::uint8_t> trunc(dcl.begin(), dcl.begin() + 6);
        check(!pkwareBlast(trunc, 1024).has_value(), "pkwareBlast rejects truncated stream");
    }

    // =========================================================================
    // 2. ZIP / DEFLATE sintético + pruebas negativas (corrupto, CRC, límite)
    // =========================================================================
    {
        auto zipBytes = makeStoredZip({
            {"PROJECT.XML", "<?xml version='1.0'?><PROJECT><TIMESTAMP RELEASE=\"813\" FILEVER=\"830\"/></PROJECT>"},
            {"SCRIPTS/PWRRAILS.DAT", "*RAILS\nVCC=5V\n*BINDINGS\n"}
        });
        auto z = openZipBytes(zipBytes);
        check(z.ok, "openZipBytes synthetic ok");
        check(z.has("PROJECT.XML"), "ZIP has PROJECT.XML");
        check(z.has("SCRIPTS/PWRRAILS.DAT"), "ZIP has SCRIPTS/PWRRAILS.DAT");
        auto txt = z.readText("PROJECT.XML");
        check(txt.has_value() && txt->find("RELEASE=\"813\"") != std::string::npos, "ZIP readText PROJECT.XML ok");

        // Negativo: límite anti-bomba
        auto tooSmall = z.readEntry("PROJECT.XML", 10);
        check(!tooSmall.has_value(), "ZIP readEntry rejects maxOutputBytes overflow");

        // Negativo: CRC corrupto
        auto badCrc = zipBytes;
        badCrc[45] ^= 0xFFu;
        auto zBad = openZipBytes(badCrc);
        check(zBad.ok, "ZIP directory still parses before entry CRC check");
        check(!zBad.readEntry("PROJECT.XML").has_value(), "ZIP readEntry rejects corrupted CRC-32");

        // Negativo: no es ZIP
        std::vector<std::uint8_t> junk = {'N', 'O', 'T', '_', 'Z', 'I', 'P'};
        check(!openZipBytes(junk).ok, "openZipBytes rejects non-ZIP bytes");
    }

    // =========================================================================
    // 3. Importador .ms14 sintético (CI independiente): divisor 10V R1=1k R2=1k -> 5V
    // =========================================================================
    {
        const std::string xml =
            "<MSMElectronicsWorkbench Schema=\"67\"><Project>"
            "<Items>"
            "<Item CiID=\"10\"><CiNode LocalName=\"0\" Circuit=\"1\"><Ports><Item CiID=\"101\"/><Item CiID=\"202\"/></Ports></CiNode></Item>"
            "<Item CiID=\"11\"><CiNode LocalName=\"1\" Circuit=\"1\"><Ports><Item CiID=\"102\"/><Item CiID=\"103\"/></Ports></CiNode></Item>"
            "<Item CiID=\"12\"><CiNode LocalName=\"2\" Circuit=\"1\"><Ports><Item CiID=\"104\"/><Item CiID=\"201\"/></Ports></CiNode></Item>"
            "<Item CiID=\"101\"><CiPort LocalName=\"1\" Component=\"1\"><Nodes><Item CiID=\"10\"/></Nodes></CiPort></Item>"
            "<Item CiID=\"102\"><CiPort LocalName=\"1\" Component=\"2\"><Nodes><Item CiID=\"11\"/></Nodes></CiPort></Item>"
            "<Item CiID=\"103\"><CiPort LocalName=\"1\" Component=\"3\"><Nodes><Item CiID=\"11\"/></Nodes></CiPort></Item>"
            "<Item CiID=\"104\"><CiPort LocalName=\"2\" Component=\"3\"><Nodes><Item CiID=\"12\"/></Nodes></CiPort></Item>"
            "<Item CiID=\"201\"><CiPort LocalName=\"1\" Component=\"4\"><Nodes><Item CiID=\"12\"/></Nodes></CiPort></Item>"
            "<Item CiID=\"202\"><CiPort LocalName=\"2\" Component=\"4\"><Nodes><Item CiID=\"10\"/></Nodes></CiPort></Item>"
            "<Item CiID=\"1\"><CiComponent LocalName=\"GND\" Circuit=\"1\"><Ports><Item CiID=\"101\"/></Ports>"
            "<CiaCollString><strings><Item Value=\"POWER_SOURCES\"/><Item Value=\"GROUND\"/></strings></CiaCollString></CiComponent></Item>"
            "<Item CiID=\"2\"><CiComponent LocalName=\"VCC\" Circuit=\"1\"><Ports><Item CiID=\"102\"/></Ports>"
            "<CiaCollString><strings><Item Value=\"POWER_SOURCES\"/><Item Value=\"VCC\"/></strings></CiaCollString>"
            "<parameters><Item Value=\"10V\"/></parameters></CiComponent></Item>"
            "<Item CiID=\"3\"><CiComponent LocalName=\"R1\" Circuit=\"1\"><Ports><Item CiID=\"103\"/><Item CiID=\"104\"/></Ports>"
            "<CiaCollString><strings><Item Value=\"RESISTOR\"/><Item Value=\"RESISTOR\"/></strings></CiaCollString>"
            "<parameters><Item Value=\"0\"/><Item Value=\"1kOhm\"/></parameters></CiComponent></Item>"
            "<Item CiID=\"4\"><CiComponent LocalName=\"R2\" Circuit=\"1\"><Ports><Item CiID=\"201\"/><Item CiID=\"202\"/></Ports>"
            "<CiaCollString><strings><Item Value=\"RESISTOR\"/><Item Value=\"RESISTOR\"/></strings></CiaCollString>"
            "<parameters><Item Value=\"0\"/><Item Value=\"1kOhm\"/></parameters></CiComponent></Item>"
            "</Items></Project></MSMElectronicsWorkbench>";
        auto ms14 = makeSyntheticMs14(xml);
        check(ms14Xml(ms14, xml.size()).has_value() && !ms14Xml(ms14, xml.size() - 1),
              "MS14 honors the exact decompression boundary");
        auto trailing = ms14;
        trailing.push_back(0);
        check(!ms14Xml(trailing), "MS14 rejects trailing bytes");
        auto badTotal = ms14;
        badTotal[40] = 1;
        check(!ms14Xml(badTotal), "MS14 checks all 64 bits of the declared size");
        auto wrongBlock = ms14;
        wrongBlock[44] ^= 1;
        check(!ms14Xml(wrongBlock), "MS14 rejects an inconsistent block length");
        auto rep = importMs14Bytes(ms14);
        check(rep.ok, "Synthetic .ms14 import ok (" + rep.error + ")");
        check(rep.sha256.size() == 64, "Synthetic .ms14 sha256 valid");
        check(rep.mapped.size() == 4 && rep.unsupported.empty(), "Synthetic .ms14 all 4 comps mapped");
        check(rep.bench.comps.size() == 2, "Synthetic .ms14 placed 2 resistors on breadboard");
        check(rep.spice.find("R3") != std::string::npos && rep.spice.find(".end") != std::string::npos, "Synthetic .ms14 SPICE valid");
        check(rep.kicadSch.find("(kicad_sch") != std::string::npos, "Synthetic .ms14 KiCad schematic valid");

        // Simular el LabBenchState importado y comprobar divisor 10V -> 5.0 V en R2
        auto out = lab::solveBench(rep.bench);
        check(out.ok && out.dc.ok, "Synthetic .ms14 imported bench solves cleanly");
        check(out.compDiags.size() == 2 && std::fabs(std::fabs(out.compDiags[1].voltageV) - 5.0) < 0.05,
              "Synthetic .ms14 imported bench divider V_R2 = 5.0 V");
        auto unknown = xml;
        unknown.replace(unknown.rfind("RESISTOR\"/><Item Value=\"RESISTOR"), 8, "UNKNOWN");
        const auto partial = importMs14Bytes(makeSyntheticMs14(unknown));
        check(partial.ok && completePartition(partial) && partial.unsupported == std::vector<std::string>{"4"} &&
              partial.bench.comps.size() == 1 && !partial.warnings.empty(),
              "Unknown component remains in unsupported with a reason and no invented resistance");

        const std::string goodLink = "<Item CiID=\"104\"/><Item CiID=\"201\"/>";
        auto missing = xml;
        missing.replace(missing.find(goodLink), goodLink.size(), "<Item CiID=\"104\"/>");
        const auto oneWay = importMs14Bytes(makeSyntheticMs14(missing));
        check(oneWay.ok && completePartition(oneWay) && oneWay.unsupported == std::vector<std::string>{"4"} &&
              oneWay.pins.at("201").nodes == std::vector<std::string>{"12"} &&
              oneWay.nodes.at("12").ports == std::vector<std::string>{"104"} &&
              oneWay.bench.comps.size() == 1 && oneWay.spice.find("\nR4 ") == std::string::npos,
              "MS14 one-way port remains visible without creating a bench wire or SPICE resistor");

        auto duplicate = xml;
        duplicate.insert(duplicate.find(goodLink) + goodLink.size(), "<Item CiID=\"201\"/>");
        const auto repeated = importMs14Bytes(makeSyntheticMs14(duplicate));
        check(repeated.ok && repeated.unsupported == std::vector<std::string>{"4"} &&
              repeated.nodes.at("12").ports == std::vector<std::string>{"104", "201", "201"} &&
              repeated.bench.comps.size() == 1,
              "MS14 duplicate reverse claims are not normalized into trusted wiring");

        const std::string groundLink = "Component=\"1\"><Nodes><Item CiID=\"10\"/>";
        auto inconsistentGround = xml;
        inconsistentGround.replace(inconsistentGround.find(groundLink), groundLink.size(),
                                   "Component=\"1\"><Nodes><Item CiID=\"11\"/>");
        const auto badGround = importMs14Bytes(makeSyntheticMs14(inconsistentGround));
        check(badGround.ok && badGround.unsupported == std::vector<std::string>{"1"} &&
              badGround.nodes.at("11").net == "N11" && badGround.nodes.at("10").net == "0",
              "MS14 unilateral GND port cannot collapse a live net into the zero reference");
    }

    // =========================================================================
    // 4. Importador .pdsprj sintético (CI independiente) + gemelo digital
    // =========================================================================
    {
        auto pds = makeStoredZip({
            {"PROJECT.XML", "<?xml version='1.0' encoding='UTF-8'?><PROJECT><TIMESTAMP RELEASE=\"813\" FILEVER=\"830\" CREATED=\"1731606498\" MODIFIED=\"1731606498\"/><SCRIPTS><STRING>PWRRAILS.DAT</STRING></SCRIPTS></PROJECT>"},
            {"SCRIPTS/PWRRAILS.DAT", "*RAILS\nVDD=5V\n*BINDINGS\n"},
            {"ROOT.DSN", "ISIS SCHEMATIC FILE\x1a 74LS74 CLOCK LOGICPROBE"}
        });
        auto repGray = importPdsprjBytes(pds, "CONTADOR GRAY.pdsprj");
        check(repGray.ok, "Synthetic .pdsprj Gray ok");
        check(repGray.release == "813" && repGray.fileVer == "830", "Synthetic .pdsprj release/filever");
        check(repGray.hasIsisHeader, "Synthetic .pdsprj ISIS header detected");
        check(!repGray.hasDigitalTwin && !repGray.teachingReference && repGray.twinProvenance == "metadata_only" &&
              repGray.twinVcdPreview.empty(), "A Gray filename cannot fabricate a circuit or VCD");
        check(repGray.scripts == std::vector<std::string>{"PWRRAILS.DAT"} &&
              repGray.powerRails == std::vector<std::string>{"VDD=5V"}, "Read XML script names and rail records");
        const auto metadata = makeStoredZip({
            {"PROJECT.XML", "<PROJECT RELEASE='813' FILEVER='830'><SCRIPTS><!-- <STRING>ignored</STRING> -->"
                            "<STRING>RE&#70;.DAT</STRING></SCRIPTS></PROJECT>"},
            {"ROOT.DSN", "header before ISIS SCHEMATIC FILE\x1a"}});
        const auto namedFsm = importPdsprjBytes(metadata, "Maquina de estados.pdsprj");
        check(namedFsm.ok && !namedFsm.hasIsisHeader && !namedFsm.hasDigitalTwin && !namedFsm.teachingReference &&
              namedFsm.release == "813" && namedFsm.fileVer == "830" &&
              namedFsm.scripts == std::vector<std::string>{"REF.DAT"},
              "Legacy root version; XML text not comments; no misleading FSM fallback");
        for (const auto* bad : {"<PROJECT>", "<WRONG/>", "<PROJECT><TIMESTAMP/><TIMESTAMP/></PROJECT>",
                                "<PROJECT RELEASE='813'><TIMESTAMP RELEASE='812'/></PROJECT>"}) {
            const auto broken = importPdsprjBytes(makeStoredZip({{"PROJECT.XML", bad}}), "gray.pdsprj");
            check(!broken.ok && !broken.error.empty() && !broken.hasDigitalTwin && !broken.teachingReference,
                  "Broken or ambiguous PROJECT.XML is not a supported project");
        }

        auto repGeneric = importPdsprjBytes(pds, "generic_circuit.pdsprj");
        check(repGeneric.ok && !repGeneric.hasDigitalTwin && repGeneric.twinProvenance == "metadata_only",
              "Generic .pdsprj reports metadata_only honestly");
    }

    {
        using namespace lab::project;
        const std::string xml = "<PROJECT RELEASE=\"813\" FILEVER=\"830\"/>";
        const std::string payload("\0\xff\x01\0", 4);
        const std::string payloadSha = "947f75f8308e86512899844e7608135e99e7d9d90eaac0e6569a5f3764611b8a";
        const std::string unicode = "recursos/archivo-\xc3\xb1.bin";
        const auto input = makeStoredZip({{unicode, payload}, {"PROJECT.XML", xml}, {"duplicado.bin", payload}});
        const auto project = inspectBytesToUniversalProject(input, "fixture.pdsprj");
        check(project.ok && project.metadata.at("pds_member_identity_complete") == "true" &&
              project.metadata.at("pds_member_payloads") == "original_container_required" &&
              project.entries.size() == 3 && project.entries[0].path == unicode &&
              project.entries[1].path == "PROJECT.XML" && project.entries[2].path == "duplicado.bin",
              "PDS manifest retains ZIP order, Unicode and distinct paths with equal payload");
        check(project.entries.size() == 3 && project.entries[0].sha256 == payloadSha &&
              project.entries[2].sha256 == payloadSha && project.entries[0].sizeBytes == payload.size() &&
              project.entries[0].opaque && project.entries[2].opaque &&
              project.entries[1].sha256 == "b9dd77dceb6d28a4170ff0ed1dc1352bbc1bad7fc95b2d78ccff6d4a37778437",
              "PDS inventory hashes full bytes, not text/CRC; unknown resource remains opaque");
        const auto original = project;
        const auto restored = universalProjectFromJson(universalProjectToJson(project));
        check(restored && restored->entries == project.entries && project == original &&
              verifyUniversalProjectRoundTrip(project).ok,
              "PDS neutral JSON round-trip preserves every member identity without modifying original");

        const auto duplicate = inspectBytesToUniversalProject(
            makeStoredZip({{"PROJECT.XML", xml}, {"rep.bin", payload},
                           {"rep.bin", "different"}, {"later.bin", payload}}), "duplicate.pdsprj");
        check(!duplicate.ok && duplicate.entries.size() == 4 &&
              duplicate.entries[1].sha256.empty() && duplicate.entries[2].sha256.empty() &&
              !duplicate.compatibility.levels[1], "PDS retains ambiguous entries but never hashes them through the first path match");

        const auto unknownCodec = inspectBytesToUniversalProject(
            makeStoredZip({{"PROJECT.XML", xml}, {"blob.bin", payload}}, "blob.bin"), "codec.pdsprj");
        check(unknownCodec.ok && unknownCodec.entries.size() == 2 && unknownCodec.entries[1].opaque &&
              unknownCodec.entries[1].sha256.empty() && !unknownCodec.compatibility.levels[1] &&
              unknownCodec.metadata.at("pds_member_identity_complete") == "false" && !unknownCodec.warnings.empty(),
              "PDS unavailable codec is reported without inventing hash or passing N2");
    }

    // =========================================================================
    // 5. Validación REAL sobre 39/39 .ms14 y 2/2 .pdsprj del Drive TEC (si existe localmente)
    // =========================================================================
    const auto driveRoot = lab::curriculum::TecResourceIndex::discoverDriveRoot();
    if (driveRoot) {
        const std::filesystem::path subCopy = *driveRoot / "Tec San Carlos (copia parcial)";
        const std::filesystem::path scanRoot = std::filesystem::exists(subCopy) ? subCopy : *driveRoot;
        std::cout << "[INFO] Drive TEC copy root: " << scanRoot.string() << "\n";
        std::vector<std::filesystem::path> ms14Files, pdsprjFiles;
        std::error_code ec;
        for (auto it = std::filesystem::recursive_directory_iterator(scanRoot, ec);
             it != std::filesystem::recursive_directory_iterator(); ++it) {
            if (!it->is_regular_file(ec)) continue;
            std::string ext = it->path().extension().string();
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".ms14") ms14Files.push_back(it->path());
            else if (ext == ".pdsprj") pdsprjFiles.push_back(it->path());
        }
        std::cout << "[INFO] Encontrados " << ms14Files.size() << " .ms14 y " << pdsprjFiles.size() << " .pdsprj\n";
        check(ms14Files.size() == 39, "39 archivos .ms14 encontrados en Drive TEC");
        check(pdsprjFiles.size() == 2, "2 archivos .pdsprj encontrados en Drive TEC");

        int ms14Ok = 0;
        int ms14WithComps = 0;
        std::size_t components = 0, pins = 0, nodes = 0, xmlBytes = 0, mapped = 0, unsupported = 0;
        std::size_t analog = 0, logic = 0;
        std::vector<std::string> digests;
        for (const auto& f : ms14Files) {
            auto rep = importMs14(f);
            const auto fileUtf8 = f.generic_u8string();
            if (fileUtf8.find(u8"/Circuitos Integrados Analógicos/") != std::u8string::npos) ++analog;
            if (fileUtf8.find(u8"/Diseño Lógico/") != std::u8string::npos) ++logic;
            digests.push_back(rep.sha256);
            components += rep.components.size();
            pins += rep.pins.size();
            nodes += rep.nodes.size();
            xmlBytes += rep.xmlBytes;
            mapped += rep.mapped.size();
            unsupported += rep.unsupported.size();
            check(rep.ok && completePartition(rep) && freePlacement(rep.bench) &&
                  (rep.unsupported.empty() || !rep.warnings.empty()),
                  "MS14 exact mapped/unsupported partition and no shared board holes: " + rep.sha256);
            if (rep.ok && rep.xmlBytes > 1000 && rep.sha256.size() == 64 &&
                (!rep.components.empty() || !rep.warnings.empty())) {
                ++ms14Ok;
                if (!rep.components.empty()) ++ms14WithComps;
            } else {
                std::cerr << "[FAIL] .ms14 fallo: " << f.filename().string() << " err=" << rep.error << "\n";
            }
        }
        check(ms14Ok == static_cast<int>(ms14Files.size()),
              "39/39 archivos .ms14 reales descomprimidos y parseados (" + std::to_string(ms14Ok) + "/39)");
        check(ms14WithComps == 38, "38/39 .ms14 con CiComponent; uno solo tiene el dibujo");
        std::sort(digests.begin(), digests.end());
        lab::curriculum::Sha256 manifest;
        for (const auto& sha : digests) manifest.update(sha);
        check(analog == 16 && logic == 23 &&
              manifest.finalizeHex() == "61d20dcb734fb621a57cba4ffbf019a954337bc94b435c75d1a79b72d8080d9b",
              "Drive TEC: exact SHA-256 manifest, 16 analog and 23 logic files");
        check(xmlBytes == 166911436 && components == 2822 && pins == 10733 && nodes == 4865 &&
              mapped + unsupported == components, "All MS14 XML objects and bytes accounted for");
        std::cout << "[INFO] MS14 xml=" << xmlBytes << " components=" << components << " pins=" << pins
                  << " nodes=" << nodes << " mapped=" << mapped << " unsupported=" << unsupported << "\n";

        int pdsOk = 0;
        std::set<std::string> projects;
        for (const auto& f : pdsprjFiles) {
            auto rep = importPdsprj(f);
            const bool gray = rep.sha256 == "e3ba7ac0bacd279d01a8693bd3461d05acdd2c3d75e32e3bd59427e3df04a764";
            const bool fsm = rep.sha256 == "70a0598e20df53518e8d3359ab399321967e942055c9e271a20d0292ea02adc6";
            check((gray || fsm) && projects.insert(rep.sha256).second, "Distinct original PDS projects, not renamed copies");
            check(rep.binaryDecoded && !rep.labelMergesInferred && rep.inferredMergedNetCount == 0 &&
                  rep.instances.size() == (gray ? 53 : 50) && rep.assignedPinCount == (gray ? 155 : 148) &&
                  rep.unassignedPinCount == (gray ? 18 : 6) && rep.badEndpointCount == 0 &&
                  rep.explicitNets.size() == (gray ? 99 : 115) && rep.candidateNets.size() == (gray ? 51 : 50) &&
                  linkedPairs(rep.candidateNets) == linkedPairs(rep.explicitNets) + (gray ? 147 : 176),
                  "DSN physical nets separate from same-label candidates: " + rep.sha256);
            check(terminalFingerprint(rep) == (gray ?
                  "2b56eb4809f97328a643faae13313d3048fdbb24701bbbdf3e6dfaed88d814d7" :
                  "4857d31f82eb52dba11d802f4b48c904a3b8820ec6daaef850f51616af471ae8"),
                  "PDS every pin, pad, wire, explicit net and NC matches independent decoder: " + rep.sha256);
            check(matchesLesson(rep, gray), "Separate teaching model has expected Gray/overlapping Moore signals");
            const std::array<std::string_view, 4> expectedMemberHashes{{
                "1381cf6c26c8fc808c265e1c3affeedaf4041454d2ed843a9df56f67871776d7",
                gray ? "da75b8ffe63fc7ffd109f8ecabebeb67d60f3ecd01f6e74bc44dc004e3e45740"
                     : "d4b32d787c915eff18c69f57405579ea08999951b37d28fbfefafac29498799a",
                gray ? "c1071056fd7242823a4894ef654a2e24244662737456bcc142f391a2aa215af9"
                     : "690095bcb1bdf3d8b70e5d4d0c5de81edb282801d47c0ef33260978fff67fd1a",
                gray ? "7aa84f63f925bc5c5aca45ae03516a97955613a3bd332fcb321e4f84102299a0"
                     : "7f7e8d359d1f968443613453833c61d617031340fd209321229bde8526eeaa60"
            }};
            const std::array<std::string_view, 4> expectedNames{{"SCRIPTS/PWRRAILS.DAT", "ROOT.CDB", "ROOT.DSN", "PROJECT.XML"}};
            bool fingerprints = rep.memberIdentityComplete && rep.archiveMembers.size() == expectedNames.size();
            for (std::size_t i = 0; fingerprints && i < expectedNames.size(); ++i)
                fingerprints = rep.archiveMembers[i].path == expectedNames[i] &&
                               rep.archiveMembers[i].sha256 == expectedMemberHashes[i];
            check(fingerprints, "PDS exact ZIP member identity and order against independent SHA-256 reference");
            const auto json = pdsprjJson(f);
            check(json.find("\"provenance\":\"independent_teaching_template\"") != std::string::npos &&
                  json.find("\"twin_provenance\":\"decoded_cdb_dsn_netlist\"") != std::string::npos,
                  "CLI distinguishes the native partial trace from the independent example");
            std::cout << "[INFO] PDS " << rep.sha256 << " pins=" << rep.assignedPinCount << "+" << rep.unassignedPinCount
                      << " NC, explicit=" << rep.explicitNets.size() << " candidates=" << rep.candidateNets.size() << "\n";
            if (rep.ok && rep.release == "813" && rep.fileVer == "830" &&
                rep.hasIsisHeader && rep.hasDigitalTwin && rep.decodedDigitalSimulated &&
                rep.twinProvenance == "decoded_cdb_dsn_netlist" && rep.twinVcdPreview == rep.decodedVcd &&
                !lab::digital::parseVcd(rep.decodedVcd).channels.empty()) {
                ++pdsOk;
            } else {
                std::cerr << "[FAIL] .pdsprj fallo: " << f.filename().string() << " err=" << rep.error << "\n";
            }
        }
        check(pdsOk == static_cast<int>(pdsprjFiles.size()),
              "2/2 archivos .pdsprj reales con traza parcial nativa (" + std::to_string(pdsOk) + "/2)");
    } else {
        std::cout << "[INFO] Drive TEC no presente; validación ejecutada en modo CI sintético\n";
    }

    // =========================================================================
    // 6. Fase 3A/3B: Ms14ImportOptions, ms14_writer (from-scratch + patch),
    //    74LS193 completo, ProteusSimPolicy y pdsprj_writer relocalizable
    // =========================================================================
    {
        // 6a. An inferred lab snapshot remains readable, not a native Schema 67 export.
        auto bench = lab::makePresetBench(0);
        bench.gen.on = false;
        for (auto& comp : bench.comps) comp.nominal = comp.actual = 1000.0;
        const auto baseline = exportMs14Bytes(bench, "Divider_RoundTrip");
        auto msWr = exportBenchToMs14Bytes(bench, "Divider_RoundTrip");
        check(msWr.ok && msWr.dclRoundTripVerified && !msWr.bytes.empty() && msWr.bytes == baseline &&
                  msWr.scope == Ms14WriteScope::InferredBenchPreview,
              "ms14_writer preserves the exact existing INFERRED_WRITER_V1 payload: " + msWr.error);
        const auto previewXml = ms14Xml(msWr.bytes);
        const std::string xmlText = previewXml ? std::string(previewXml->begin(), previewXml->end()) : "";
        check(xmlText.find("FormatNote=\"INFERRED_WRITER_V1\"") != std::string::npos &&
                  xmlText.find("Schema=\"67\"") == std::string::npos,
              "Inferred bench snapshot does not claim Schema 67");
        auto reimp = importMs14Bytes(msWr.bytes);
        check(reimp.ok && reimp.bench.comps.size() == 2,
              "ms14_writer exported file reimports with 2 resistors");
        auto reOut = lab::solveBench(reimp.bench);
        check(reOut.ok && reOut.compDiags.size() == 2 &&
              std::fabs(std::fabs(reOut.compDiags[1].voltageV) - 5.0) < 0.08,
              "ms14_writer reimported divider solves to ~5.0 V");

        // Pending: native export and a verified, lossless DOM patch (1k/3k -> 7.5 V).
        // A textual replacement cannot guarantee component/circuit identity.
        const auto original = msWr.bytes;
        const std::vector<std::vector<Ms14PatchEdit>> deniedEdits{
            {}, {{"R2", "", ""}}, {{"INEXISTENTE", "3kOhm", ""}}, {{"R2", "3kOhm", ""}},
            {{"R2", "3kOhm", ""}, {"R2", "4kOhm", ""}},
            {{"R2", "3kOhm", ""}, {"INEXISTENTE", "4kOhm", ""}},
        };
        for (const auto& edits : deniedEdits) {
            const auto patched = patchMs14Bytes(msWr.bytes, edits);
            check(!patched.ok && !patched.dclRoundTripVerified && patched.bytes.empty() &&
                      patched.scope == Ms14WriteScope::None && patched.patchedComponents == 0 &&
                      patched.error.starts_with("MS14_PATCH_DISABLED:") && msWr.bytes == original,
                  "MS14 patch fails closed, emits no artefact and preserves input bytes");
        }

        // Ms14ImportOptions includeIncompleteDrafts preserves open-pin draft component
        const std::string draftXml =
            "<MSMElectronicsWorkbench Schema=\"67\"><Project><Items>"
            "<Item CiID=\"10\"><CiNode LocalName=\"0\" Circuit=\"1\"><Ports><Item CiID=\"101\"/></Ports></CiNode></Item>"
            "<Item CiID=\"101\"><CiPort LocalName=\"1\" Component=\"1\"><Nodes><Item CiID=\"10\"/></Nodes></CiPort></Item>"
            "<Item CiID=\"1\"><CiComponent LocalName=\"GND\" Circuit=\"1\"><Ports><Item CiID=\"101\"/></Ports>"
            "<CiaCollString><strings><Item Value=\"POWER_SOURCES\"/><Item Value=\"GROUND\"/></strings></CiaCollString></CiComponent></Item>"
            "<Item CiID=\"9\"><CiComponent LocalName=\"U_OPEN\" Circuit=\"1\"><Ports/>"
            "<CiaCollString><strings><Item Value=\"RESISTOR\"/><Item Value=\"RESISTOR\"/></strings></CiaCollString>"
            "<parameters><Item Value=\"0\"/><Item Value=\"1kOhm\"/></parameters></CiComponent></Item>"
            "</Items></Project></MSMElectronicsWorkbench>";
        const auto draftBytes = makeSyntheticMs14(draftXml);
        Ms14ImportOptions draftOpts;
        draftOpts.includeIncompleteDrafts = true;
        draftOpts.tieOpenInputsLow = true;
        const auto draftRep = importMs14Bytes(draftBytes, draftOpts);
        check(draftRep.ok && !draftRep.draftPreserved.empty() && draftRep.components.contains("9") &&
                  draftRep.components.at("9").draftIncomplete,
              "Ms14ImportOptions preserves incomplete draft metadata cleanly");

        // 6b. Native 74LS193 counter (parallel load + count up + count down + MR + TCU/TCD)
        lab::digital::Ls193Counter cnt;
        using L = lab::digital::Logic;
        auto o0 = cnt.sample(L::One, L::One, L::One, L::One, {L::Zero, L::One, L::Zero, L::One});
        check(o0.q == lab::digital::Bits({L::Zero, L::Zero, L::Zero, L::Zero}), "74LS193 MR clears Q to 0");
        // Parallel load 14 (0b1110)
        auto oLoad = cnt.sample(L::One, L::One, L::Zero, L::Zero, {L::Zero, L::One, L::One, L::One});
        check(oLoad.q == lab::digital::Bits({L::Zero, L::One, L::One, L::One}), "74LS193 PL_n loads 14");
        // Release PL_n, drop CPU to 0 then rise to 1 -> 15
        cnt.sample(L::Zero, L::One, L::Zero, L::One);
        auto o15 = cnt.sample(L::One, L::One, L::Zero, L::One);
        check(o15.q == lab::digital::Bits({L::One, L::One, L::One, L::One}) && o15.tcu == L::One, "74LS193 counts up 14->15");
        // Drop CPU while Q==15 -> TCU goes active-low (Zero)
        auto oTcu = cnt.sample(L::Zero, L::One, L::Zero, L::One);
        check(oTcu.tcu == L::Zero, "74LS193 TCU active-low at Q=15 & CPU=0");
        // Rise CPU -> wraps 15->0
        auto oWrap = cnt.sample(L::One, L::One, L::Zero, L::One);
        check(oWrap.q == lab::digital::Bits({L::Zero, L::Zero, L::Zero, L::Zero}), "74LS193 wraps 15->0");
        // Drop CPD while Q==0 -> TCD active-low, then rise CPD -> counts down 0->15
        auto oTcd = cnt.sample(L::One, L::Zero, L::Zero, L::One);
        check(oTcd.tcd == L::Zero, "74LS193 TCD active-low at Q=0 & CPD=0");
        auto oDown = cnt.sample(L::One, L::One, L::Zero, L::One);
        check(oDown.q == lab::digital::Bits({L::One, L::One, L::One, L::One}), "74LS193 counts down 0->15");

        // 6c. Locally readable inferred PDS preview. Native template relocation is pending (N8).
        std::vector<PdsExportDevice> devs;
        devs.push_back({"ST_UP", "LOGICSTATE", {{"Q0", "CLK"}}});
        devs.push_back({"ST_MR", "LOGICSTATE", {{"Q0", "MR"}}});
        devs.push_back({"ST_DN", "LOGICSTATE", {{"Q0", "DN"}}});
        devs.push_back({"ST_LD", "LOGICSTATE", {{"Q0", "LD"}}});
        devs.push_back({"U1", "74LS193", {
            {"UP", "CLK"}, {"DOWN", "DN"}, {"MR", "MR"}, {"LOAD", "LD"},
            {"Q0", "Q0_NET"}, {"Q1", "Q1_NET"}, {"Q2", "Q2_NET"}, {"Q3", "Q3_NET"}
        }});
        devs.push_back({"PR0", "LOGICPROBE", {{"D0", "Q0_NET"}}});
        devs.push_back({"PR1", "LOGICPROBE", {{"D0", "Q1_NET"}}});
        auto pdsWr = exportPdsprjFromScratch(devs, "Counter74LS193");
        check(pdsWr.ok && pdsWr.roundTripVerified && pdsWr.badEndpointCount == 0 &&
                  pdsWr.scope == PdsprjWriteScope::InferredDigitalPreview &&
                  pdsWr.bytes == exportPdsprjDigitalBytes(devs, "Counter74LS193"),
              "pdsprj_writer reuses exact local 74LS193 preview bytes: " + pdsWr.error);
        auto pdsRe = importPdsprjBytes(pdsWr.bytes, "cnt193.pdsprj", ProteusSimPolicy{false, false});
        std::set<std::set<std::string>> partition;
        for (const auto& net : pdsRe.explicitNets)
            partition.emplace(net.terminals.begin(), net.terminals.end());
        const std::set<std::set<std::string>> expectedPartition{
            {"ST_UP:Q0", "U1:UP"}, {"ST_MR:Q0", "U1:MR"}, {"ST_DN:Q0", "U1:DOWN"},
            {"ST_LD:Q0", "U1:LOAD"}, {"PR0:D0", "U1:Q0"}, {"PR1:D0", "U1:Q1"},
        };
        check(pdsRe.ok && pdsRe.binaryDecoded && pdsRe.badEndpointCount == 0 &&
                  partition == expectedPartition && pdsRe.unassignedPinCount == 2,
              "Local 74LS193 preview keeps the six explicit physical nets and two open pins");

        // Pending N8: rename a different-length label, preserve pointers and opaque
        // members, and independently verify circuit invariance before emitting bytes.
        using EditKind = PdsTemplateEdit::Kind;
        const PdsTemplateEdit rename{EditKind::RenameWireLabel, "CLK", "MASTER_CLOCK_SIGNAL"};
        const PdsTemplateEdit value{EditKind::SetPartValue, "U1", "74LS193N"};
        const auto originalPds = pdsWr.bytes;
        for (const std::vector<PdsTemplateEdit>& edits :
             std::vector<std::vector<PdsTemplateEdit>>{{}, {rename}, {value}, {rename, value}, {rename, rename}}) {
            const auto pdsPat = patchPdsprjTemplateBytes(pdsWr.bytes, edits);
            check(!pdsPat.ok && !pdsPat.roundTripVerified && pdsPat.bytes.empty() &&
                      pdsPat.scope == PdsprjWriteScope::None && pdsPat.relocatedPointers == 0 &&
                      pdsPat.error.starts_with("PDSPRJ_PATCH_DISABLED:") && pdsWr.bytes == originalPds,
                  "PDS template patch fails closed without altering input or emitting bytes");
        }
        // 6d. 4013 DFF open async reset respects policy.tieOpenAsyncControlsLow (no silent tie to 0 when false)
        {
            std::vector<PdsExportDevice> dffDevs;
            dffDevs.push_back({"ST_D", "LOGICSTATE", {{"Q0", "START"}}});
            dffDevs.push_back({"ST_CLK", "LOGICSTATE", {{"Q0", "CLK"}}});
            dffDevs.push_back({"U1", "4013", {{"D", "START"}, {"CLK", "CLK"}, {"Q", "Q_OUT"}}});
            dffDevs.push_back({"PRQ", "LOGICPROBE", {{"D0", "Q_OUT"}}});
            auto dffWr = exportPdsprjFromScratch(dffDevs, "DffOpenR");
            check(dffWr.ok, "exportPdsprjFromScratch builds 4013 with open R/S");
            auto strictRep = importPdsprjBytes(dffWr.bytes, "dff_open_r.pdsprj", ProteusSimPolicy{false, false});
            auto tiedRep = importPdsprjBytes(dffWr.bytes, "dff_open_r.pdsprj", ProteusSimPolicy{false, true});
            check(strictRep.ok && !strictRep.assumedByPolicy &&
                      strictRep.decodedProbeFinalStates.contains("Q_OUT") &&
                      strictRep.decodedProbeFinalStates.at("Q_OUT") == "x",
                  "4013 open R stays uncertain (x) and assumedByPolicy=false when tieOpenAsyncControlsLow=false");
            check(tiedRep.ok && tiedRep.assumedByPolicy &&
                      tiedRep.decodedProbeFinalStates.contains("Q_OUT") &&
                      tiedRep.decodedProbeFinalStates.at("Q_OUT") == "1",
                  "4013 open R ties low and clocks Q=1 when tieOpenAsyncControlsLow=true");
        }
    }

    std::cout << "[SUMMARY] importers_ms14_pdsprj_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
