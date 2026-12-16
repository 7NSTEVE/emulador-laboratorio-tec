#include "curriculum/sha256.h"
#include "curriculum/tec_resource_index.h"
#include "importers/pkware_blast.h"
#include "importers/zip_inflate.h"

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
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

std::vector<std::uint8_t> encodeDclBinary(const std::string& text) {
    std::vector<std::uint8_t> out;
    out.push_back(0x00); // mode = binary
    out.push_back(0x04); // dict bits = 4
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
        pushBits(0u, 1);
        pushBits(c, 8);
    }
    pushBits(1u, 1);
    pushBits(0u, 7);
    pushBits(255u, 8);
    if (bitCnt > 0) out.push_back(static_cast<std::uint8_t>(bitBuf & 0xFFu));
    return out;
}

std::vector<std::uint8_t> makeStoredZip(const std::vector<std::pair<std::string, std::string>>& files) {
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
    struct Rec { std::string name; std::uint32_t crc; std::uint32_t sz; std::uint32_t off; };
    std::vector<Rec> recs;
    for (const auto& [name, content] : files) {
        std::vector<std::uint8_t> bytes(content.begin(), content.end());
        std::uint32_t crc = lab::importers::computeCrc32(bytes);
        std::uint32_t off = static_cast<std::uint32_t>(out.size());
        pushU32(0x04034B50u);
        pushU16(20); pushU16(0); pushU16(0); pushU16(0); pushU16(0);
        pushU32(crc);
        pushU32(static_cast<std::uint32_t>(bytes.size()));
        pushU32(static_cast<std::uint32_t>(bytes.size()));
        pushU16(static_cast<std::uint16_t>(name.size()));
        pushU16(0);
        out.insert(out.end(), name.begin(), name.end());
        out.insert(out.end(), bytes.begin(), bytes.end());
        recs.push_back({name, crc, static_cast<std::uint32_t>(bytes.size()), off});
    }
    const std::uint32_t cdOff = static_cast<std::uint32_t>(out.size());
    for (const auto& r : recs) {
        pushU32(0x02014B50u);
        pushU16(20); pushU16(20); pushU16(0); pushU16(0); pushU16(0); pushU16(0);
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
    pushU32(cdSz); pushU32(cdOff); pushU16(0);
    return out;
}

} // namespace

int main() {
    using namespace lab::importers;

    // 1. SHA-256 NIST vectors
    auto shaStr = [](std::string_view sv) {
        lab::curriculum::Sha256 h;
        h.update(sv);
        return h.finalizeHex();
    };
    check(shaStr("") ==
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "SHA-256 empty vector matches NIST");
    check(shaStr("abc") ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 'abc' vector matches NIST");

    // 2. PKWARE DCL Blast roundtrip + negative cases
    {
        const std::string payload = "<MSMElectronicsWorkbench Schema=\"67\"><Test>TEC-H0</Test></MSMElectronicsWorkbench>";
        auto dcl = encodeDclBinary(payload);
        auto res = pkwareBlast(dcl, payload.size() + 16);
        check(res.has_value(), "pkwareBlast valid binary stream ok");
        if (res) {
            std::string got(res->begin(), res->end());
            check(got == payload, "pkwareBlast decoded payload exact match");
        }
        // Output limit exceeded (compression bomb guard)
        auto bomb = pkwareBlast(dcl, 12);
        check(!bomb.has_value(), "pkwareBlast rejects output exceeding declared maxOutputBytes");

        // Corrupt DCL header (invalid mode = 2)
        std::vector<std::uint8_t> badMode = {0x02, 0x04, 0x00, 0x00};
        check(!pkwareBlast(badMode, 1024).has_value(), "pkwareBlast rejects invalid mode byte");

        // Corrupt DCL header (invalid dict = 9)
        std::vector<std::uint8_t> badDict = {0x00, 0x09, 0x00, 0x00};
        check(!pkwareBlast(badDict, 1024).has_value(), "pkwareBlast rejects invalid dict bits");

        // Truncated DCL stream
        std::vector<std::uint8_t> trunc(dcl.begin(), dcl.begin() + 6);
        check(!pkwareBlast(trunc, 1024).has_value(), "pkwareBlast rejects truncated stream");
    }

    // 3. ZIP / DEFLATE reader + negative cases (truncated ZIP, compression bomb, CRC mismatch)
    {
        auto z = makeStoredZip({{"hello.txt", "TEC Electronica H0"}, {"dir/b.txt", "1234567890"}});
        auto arc = openZipBytes(z);
        check(arc.ok && arc.entries.size() == 2, "openZipBytes reads valid stored ZIP");
        auto t = arc.readText("hello.txt");
        check(t.has_value() && *t == "TEC Electronica H0", "ZIP readText matches exact content");
        check(!arc.readText("missing.txt").has_value(), "ZIP missing entry returns error");

        // Truncated ZIP
        std::vector<std::uint8_t> zTrunc(z.begin(), z.begin() + z.size() / 2);
        check(!openZipBytes(zTrunc).ok, "openZipBytes rejects truncated ZIP");

        // Output size cap (zip-bomb limit)
        auto capErr = arc.readEntry("hello.txt", 4);
        check(!capErr.has_value(), "ZIP readEntry enforces maxOutputBytes cap");

        // CRC-32 corruption detection
        auto zBadCrc = z;
        // Flip a byte in the first file's stored payload
        for (std::size_t i = 0; i + 5 < zBadCrc.size(); ++i) {
            if (zBadCrc[i] == 'T' && zBadCrc[i + 1] == 'E' && zBadCrc[i + 2] == 'C') {
                zBadCrc[i] = 'X';
                break;
            }
        }
        auto arcBad = openZipBytes(zBadCrc);
        check(arcBad.ok, "ZIP directory still parses before CRC check");
        check(!arcBad.readEntry("hello.txt").has_value(), "ZIP readEntry rejects corrupted CRC-32 payload");

        // Raw DEFLATE fixed-Huffman bomb test:
        // Block header final=1, BTYPE=01 (fixed), literal 'A' (0x41 -> code 0x30+0x41=0x71 8-bit MSB),
        // repeat len=258 dist=1 several times via valid DEFLATE stream or test deflateInflate empty/invalid
        std::vector<std::uint8_t> badDeflate = {0x07, 0xFF, 0xFF}; // BTYPE=11 reserved/invalid
        check(!deflateInflate(badDeflate, 1024).has_value(), "deflateInflate rejects reserved BTYPE=11");

        // Non-existent ZIP file
        check(!openZipFile("D:/ruta_inexistente_tec_h0/no_existe.zip").ok, "openZipFile rejects missing path");
    }

    // 4. TecResourceIndex negative cases (missing path + empty dir without catalog)
    {
        lab::curriculum::TecResourceIndex idx;
        check(!idx.load("D:/ruta_inexistente_tec_h0/drive_inexistente"),
              "TecResourceIndex rejects nonexistent path cleanly");
        check(!idx.summary().available, "TecResourceIndex marks summary unavailable on nonexistent path");

        const auto tmpDir = std::filesystem::temp_directory_path() / "tec_h0_empty_catalog_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
        std::filesystem::create_directories(tmpDir, ec);
        const bool loadedEmpty = idx.load(tmpDir);
        check(loadedEmpty && !idx.summary().loadedFromCatalogCsv && idx.summary().totalFiles == 0,
              "TecResourceIndex handles missing catalog directory via clean empty filesystem fallback");
        std::filesystem::remove_all(tmpDir, ec);
    }

    std::cout << "[SUMMARY] importers_core_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
