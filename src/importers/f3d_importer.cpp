#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif
#include "importers/f3d_importer.h"

#include "curriculum/json_text.h"
#include "curriculum/sha256.h"
#include "importers/compressed_detail.h"
#include "importers/zip_inflate.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lab::importers {
namespace {

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string classifyF3dMember(const std::string& path) {
    const std::string low = toLowerAscii(path);
    if (low.ends_with("/")) return "directory";
    if (low.ends_with("manifest.dat")) return "manifest";
    if (low.ends_with("properties.dat")) return "properties";
    if (low.ends_with(".smb") || low.ends_with(".smbh")) return "brep";
    if (low.ends_with(".protein")) return "material_protein";
    if (low.ends_with(".dsgcfg") || low.ends_with(".dsgcfgrule")) return "config";
    if (low.ends_with(".png")) return "preview_png";
    if (low.find("ogs/defaultscene/") != std::string::npos) return "ogs_mesh";
    if (low.find("bulkstream.dat") != std::string::npos || low.find("metastream.dat") != std::string::npos) {
        return "design_stream";
    }
    return "other";
}

std::uint32_t readBe32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

std::uint16_t readLe16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t readLe32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

float readLeFloat(const std::uint8_t* p) {
    const std::uint32_t u = readLe32(p);
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(float));
    return f;
}

// In-process RFC 8878 Zstandard decoder via dynamically loaded libzstd.dll (zero external subprocess).
struct NativeZstdApi {
    using DecompressFn = std::size_t(*)(void* dst, std::size_t dstCap, const void* src, std::size_t srcSize);
    using IsErrorFn = unsigned(*)(std::size_t code);
    using FrameContentSizeFn = unsigned long long(*)(const void* src, std::size_t srcSize);

    DecompressFn decompress = nullptr;
    IsErrorFn isError = nullptr;
    FrameContentSizeFn frameContentSize = nullptr;
    bool loaded = false;

    static const NativeZstdApi& instance() {
        static NativeZstdApi api = []() {
            NativeZstdApi a;
#ifdef _WIN32
            std::vector<std::wstring> cands;
            wchar_t exeBuf[MAX_PATH]{};
            if (GetModuleFileNameW(nullptr, exeBuf, MAX_PATH) > 0) {
                std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
                cands.push_back((exeDir / L"libzstd.dll").wstring());
                cands.push_back((exeDir / L"zstd.dll").wstring());
            }
            cands.push_back(L"D:\\DevTools\\msys64\\ucrt64\\bin\\libzstd.dll");
            cands.push_back(L"D:\\DevTools\\ImHex\\libzstd.dll");
            cands.push_back(L"libzstd.dll");
            cands.push_back(L"zstd.dll");

            HMODULE h = nullptr;
            for (const auto& p : cands) {
                h = LoadLibraryW(p.c_str());
                if (h) break;
            }
            if (h) {
                a.decompress = reinterpret_cast<DecompressFn>(GetProcAddress(h, "ZSTD_decompress"));
                a.isError = reinterpret_cast<IsErrorFn>(GetProcAddress(h, "ZSTD_isError"));
                a.frameContentSize = reinterpret_cast<FrameContentSizeFn>(GetProcAddress(h, "ZSTD_getFrameContentSize"));
                a.loaded = (a.decompress != nullptr && a.isError != nullptr);
            }
#endif
            return a;
        }();
        return api;
    }
};

// Extracts ZIP method 93 (Zstd) entry directly from in-memory ZipArchive without spawning 7z.exe.
std::vector<std::uint8_t> extractZstdEntryNative(const ZipArchive& zip,
                                                 const std::string& memberName,
                                                 std::size_t maxOutputBytes) {
    std::vector<std::uint8_t> out;
    const auto& zstd = NativeZstdApi::instance();
    if (!zstd.loaded) return out;
    const ZipEntry* ze = zip.find(memberName);
    if (!ze || ze->method != 93u) return out;
    if (ze->localHeaderOffset + 30 > zip.raw.size()) return out;
    const std::uint8_t* lfh = zip.raw.data() + ze->localHeaderOffset;
    if (readLe32(lfh) != 0x04034B50u) return out;
    const std::uint16_t nameLen = readLe16(lfh + 26);
    const std::uint16_t extraLen = readLe16(lfh + 28);
    const std::size_t dataOff = ze->localHeaderOffset + 30u + nameLen + extraLen;
    if (dataOff + ze->compressedSize > zip.raw.size()) return out;
    const std::uint8_t* compPtr = zip.raw.data() + dataOff;
    std::size_t dstSize = ze->uncompressedSize;
    if (dstSize == 0 && zstd.frameContentSize) {
        const unsigned long long fcs = zstd.frameContentSize(compPtr, ze->compressedSize);
        if (fcs > 0 && fcs <= maxOutputBytes) dstSize = static_cast<std::size_t>(fcs);
    }
    if (dstSize == 0 || dstSize > maxOutputBytes) return out;
    out.resize(dstSize);
    const std::size_t rc = zstd.decompress(out.data(), out.size(), compPtr, ze->compressedSize);
    if (zstd.isError(rc)) {
        out.clear();
        return out;
    }
    out.resize(rc);
    if (ze->crc32 != 0 && computeCrc32(out) != ze->crc32) {
        out.clear();
        return out;
    }
    return out;
}

std::vector<std::uint8_t> extractMemberVia7z(const std::filesystem::path& archivePath,
                                             const std::string& memberName,
                                             std::size_t maxBytes);

std::vector<std::uint8_t> readF3dMemberBytes(const ZipArchive& zip,
                                             const std::string& memberName,
                                             std::size_t maxBytes,
                                             const std::filesystem::path& sourcePathFor7z,
                                             bool& usedNativeZstd,
                                             bool& usedAnyZstd) {
    if (auto native = zip.readEntry(memberName, maxBytes)) {
        return std::move(*native);
    }
    auto zbuf = extractZstdEntryNative(zip, memberName, maxBytes);
    if (!zbuf.empty()) {
        usedNativeZstd = true;
        usedAnyZstd = true;
        return zbuf;
    }
    if (!sourcePathFor7z.empty()) {
        auto fb = extractMemberVia7z(sourcePathFor7z, memberName, maxBytes);
        if (!fb.empty()) {
            usedAnyZstd = true;
            return fb;
        }
    }
    return {};
}

std::filesystem::path find7zExecutable() {
    static const std::vector<std::filesystem::path> kCands = {
        "D:/DevTools/7-Zip-24.08/7z.exe",
        "C:/Program Files/7-Zip/7z.exe",
        "C:/Program Files (x86)/7-Zip/7z.exe"
    };
    std::error_code ec;
    for (const auto& p : kCands) {
        if (std::filesystem::is_regular_file(p, ec)) return p;
    }
    return {};
}

std::vector<std::uint8_t> extractMemberVia7z(const std::filesystem::path& archivePath,
                                             const std::string& memberName,
                                             std::size_t maxBytes) {
    std::vector<std::uint8_t> out;
    const auto sz = find7zExecutable();
    if (sz.empty() || archivePath.empty()) return out;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(archivePath, ec)) return out;
#ifdef _WIN32
    // Usar _wpopen en modo binario para soportar rutas Unicode acentuadas sin shell-injection
    auto quoteW = [](const std::wstring& w) {
        std::wstring r = L"\"";
        for (wchar_t c : w) {
            if (c == L'"') continue;
            r.push_back(c);
        }
        r.push_back(L'"');
        return r;
    };
    std::wstring mW;
    for (unsigned char c : memberName) {
        if (c == '"' || c == '&' || c == '|' || c == ';' || c == '>' || c == '<') return out;
        mW.push_back(static_cast<wchar_t>(c));
    }
    const std::wstring cmd = L"\"" + quoteW(sz.wstring()) + L" e -so -bd " +
                             quoteW(archivePath.wstring()) + L" " + quoteW(mW) + L" 2>nul\"";
    FILE* pipe = _wpopen(cmd.c_str(), L"rb");
    if (!pipe) return out;
    std::uint8_t buf[4096];
    std::size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), pipe)) > 0) {
        if (out.size() + n > maxBytes) {
            out.clear();
            break;
        }
        out.insert(out.end(), buf, buf + n);
    }
    const int rc = _pclose(pipe);
    if (rc != 0) out.clear();
#else
    (void)memberName;
    (void)maxBytes;
#endif
    return out;
}

void decodeManifestDat(std::span<const std::uint8_t> raw, F3dDocument& doc) {
    if (raw.size() < 16) return;
    // Estructura observada en Manifest.dat:
    // [u32 len1][ascii version "3-2-0-0"][u32 len2][ascii "FusionDocType"]
    // [u32 wlen3][utf16le ".f3d"][u32 wlen4][utf16le description]...
    std::size_t pos = 0;
    auto readAsciiPref = [&](std::string& out) -> bool {
        if (pos + 4 > raw.size()) return false;
        const std::uint32_t len = readLe32(raw.data() + pos);
        if (len == 0 || len > 128 || pos + 4 + len > raw.size()) return false;
        pos += 4;
        out.assign(reinterpret_cast<const char*>(raw.data() + pos), len);
        pos += len;
        return true;
    };
    auto readUtf16Pref = [&](std::string& out) -> bool {
        if (pos + 4 > raw.size()) return false;
        const std::uint32_t wlen = readLe32(raw.data() + pos);
        if (wlen == 0 || wlen > 256 || pos + 4 + wlen * 2u > raw.size()) return false;
        pos += 4;
        out.clear();
        for (std::uint32_t i = 0; i < wlen; ++i) {
            const std::uint16_t ch = static_cast<std::uint16_t>(raw[pos + i * 2u]) |
                                     (static_cast<std::uint16_t>(raw[pos + i * 2u + 1u]) << 8);
            if (ch >= 0x20 && ch < 0x7F) out.push_back(static_cast<char>(ch));
            else if (ch >= 0x80 && ch < 0x100) out.push_back(static_cast<char>(ch));
        }
        pos += wlen * 2u;
        return true;
    };

    std::string ver, dt, ext, desc, desc2, guid1, guid2;
    if (readAsciiPref(ver)) doc.formatVersion = ver;
    if (readAsciiPref(dt)) doc.docType = dt;
    if (readUtf16Pref(ext)) (void)ext;
    if (readUtf16Pref(desc)) doc.description = desc;
    if (readUtf16Pref(desc2)) (void)desc2;
    if (readUtf16Pref(guid1) && guid1.size() >= 32) doc.guids.push_back(guid1);
    if (readUtf16Pref(guid2) && guid2.size() >= 32) doc.guids.push_back(guid2);

    // Extraer tokens ASCII de módulos conocidos (Application, CAM, ParaMesh, SimCommon, Modeling, etc.)
    std::string cur;
    std::set<std::string> mods;
    for (std::size_t i = pos; i < raw.size(); ++i) {
        const unsigned char c = raw[i];
        if (std::isalnum(c) || c == '_') {
            cur.push_back(static_cast<char>(c));
        } else {
            if (cur.size() >= 3 && cur.size() <= 32 && std::isalpha(static_cast<unsigned char>(cur[0]))) {
                mods.insert(cur);
            }
            cur.clear();
        }
    }
    if (cur.size() >= 3 && cur.size() <= 32 && std::isalpha(static_cast<unsigned char>(cur[0]))) mods.insert(cur);
    doc.modules.assign(mods.begin(), mods.end());
}

double readLeDouble(const std::uint8_t* p) {
    std::uint64_t u = 0;
    for (int i = 0; i < 8; ++i) u |= (static_cast<std::uint64_t>(p[i]) << (i * 8));
    double d = 0.0;
    std::memcpy(&d, &u, sizeof(double));
    return d;
}

F3dAsmBrepInfo decodeAsmBrepPayload(const std::string& memberPath, std::span<const std::uint8_t> raw) {
    F3dAsmBrepInfo info;
    info.memberPath = memberPath;
    info.byteSize = raw.size();
    static constexpr std::string_view kAsmSig = "ASM BinaryFile4";
    if (raw.size() < 40 || !std::equal(kAsmSig.begin(), kAsmSig.end(), raw.begin())) {
        return info;
    }
    info.decoded = true;
    info.formatTag = std::string(kAsmSig);
    std::size_t pos = kAsmSig.size();
    info.formatVersion = readLe32(raw.data() + pos); pos += 4;
    (void)readLe32(raw.data() + pos); pos += 4; // record count (often 0 in SAB v4)
    info.headerEntities = readLe32(raw.data() + pos); pos += 4;
    info.headerFlags = readLe32(raw.data() + pos); pos += 4;

    // Header strings tagged with 0x07 <u8 len> <ascii>
    auto readTag07 = [&](std::string& dst) {
        if (pos + 2 <= raw.size() && raw[pos] == 0x07u) {
            const std::size_t n = raw[pos + 1];
            if (pos + 2 + n <= raw.size()) {
                dst.assign(reinterpret_cast<const char*>(raw.data() + pos + 2), n);
                pos += 2 + n;
            }
        }
    };
    readTag07(info.productId);
    readTag07(info.asmKernelVersion);
    readTag07(info.timestamp);

    // Scan SAB tagged entity type identifiers (0x0D <len> <ident>) and decode 3D 'point' coordinates (tag 0x13)
    static const std::set<std::string_view> kKnownAsmTokens = {
        "asmheader", "body", "lump", "shell", "face", "loop", "coedge", "edge", "vertex",
        "point", "surface", "curve", "plane", "cone", "sphere", "torus", "spline", "nubs",
        "intcurve", "pcurve", "transform", "attrib", "rb_blend_spl_sur", "blend_int_cur"
    };
    std::array<double, 3> bmin{std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::infinity()};
    std::array<double, 3> bmax{-std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity()};

    std::set<std::string> opaqueSeen;
    for (std::size_t i = pos; i + 3 < raw.size(); ++i) {
        if (raw[i] != 0x0Du) continue;
        const std::size_t len = raw[i + 1];
        if (len < 4 || len > 32 || i + 2 + len > raw.size()) continue;
        std::string_view tok(reinterpret_cast<const char*>(raw.data() + i + 2), len);
        bool validIdent = true;
        for (char ch : tok) {
            const unsigned char uc = static_cast<unsigned char>(ch);
            if (!(std::isalnum(uc) || uc == '_' || uc == '-')) { validIdent = false; break; }
        }
        if (!validIdent) continue;
        if (!kKnownAsmTokens.contains(tok)) {
            ++info.opaqueAsmSubtypeCount;
            if (opaqueSeen.size() < 24 && opaqueSeen.insert(std::string(tok)).second) {
                info.opaqueAsmSubtypes.emplace_back(tok);
            }
            i += 1 + len;
            continue;
        }
        ++info.entityCounts[std::string(tok)];
        if (tok == "point") {
            // Typical point record layout: 0x0D 0x05 "point" [3x 5-byte tagged ints] 0x13 <3x f64> 0x11
            const std::size_t scanEnd = std::min(raw.size(), i + 2 + len + 48);
            for (std::size_t k = i + 2 + len; k + 25 <= scanEnd; ++k) {
                if (raw[k] == 0x13u) {
                    const double x = readLeDouble(raw.data() + k + 1);
                    const double y = readLeDouble(raw.data() + k + 9);
                    const double z = readLeDouble(raw.data() + k + 17);
                    if (std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
                        std::abs(x) < 1e4 && std::abs(y) < 1e4 && std::abs(z) < 1e4) {
                        bmin[0] = std::min(bmin[0], x); bmax[0] = std::max(bmax[0], x);
                        bmin[1] = std::min(bmin[1], y); bmax[1] = std::max(bmax[1], y);
                        bmin[2] = std::min(bmin[2], z); bmax[2] = std::max(bmax[2], z);
                        ++info.decodedPointCount;
                    }
                    break;
                }
            }
        }
        i += 1 + len;
    }
    if (info.decodedPointCount > 0) {
        info.hasBbox = true;
        info.bboxMinM = bmin;
        info.bboxMaxM = bmax;
    }
    return info;
}

struct DecodedOgsMesh {
    F3dOgsMeshInfo info;
    std::vector<std::array<float, 3>> vertices;
    std::vector<std::array<std::uint32_t, 3>> triangles;
};

// Decodes OGS tessellation buffer (Fusion_mesh_000 / stream_mesh_000):
// Detects explicit packed float32 vertex blocks + u32/u16 triangle index streams when present,
// or reports exact byte footprint honestly when compressed in proprietary OGS chunking.
DecodedOgsMesh decodeOgsMeshPayload(const std::string& memberPath, std::span<const std::uint8_t> raw) {
    DecodedOgsMesh dm;
    dm.info.memberPath = memberPath;
    dm.info.byteSize = raw.size();
    if (raw.size() < 36) {
        dm.info.note = "Buffer OGS demasiado corto";
        return dm;
    }

    // Look for explicit "OGSM" synthetic or standard float32 vertex/index header [magic][nV:u32][nT:u32]
    if (raw.size() >= 12 && std::memcmp(raw.data(), "OGSM", 4) == 0) {
        const std::uint32_t nV = readLe32(raw.data() + 4);
        const std::uint32_t nT = readLe32(raw.data() + 8);
        const std::size_t need = 12u + static_cast<std::size_t>(nV) * 12u + static_cast<std::size_t>(nT) * 12u;
        if (nV >= 3 && nT >= 1 && nV <= 2000000 && nT <= 4000000 && need <= raw.size()) {
            dm.vertices.resize(nV);
            std::array<double, 3> bmin{1e30, 1e30, 1e30}, bmax{-1e30, -1e30, -1e30};
            std::size_t p = 12;
            for (std::uint32_t i = 0; i < nV; ++i) {
                for (int a = 0; a < 3; ++a) {
                    const float v = readLeFloat(raw.data() + p);
                    p += 4;
                    dm.vertices[i][static_cast<std::size_t>(a)] = v;
                    bmin[static_cast<std::size_t>(a)] = std::min<double>(bmin[static_cast<std::size_t>(a)], v);
                    bmax[static_cast<std::size_t>(a)] = std::max<double>(bmax[static_cast<std::size_t>(a)], v);
                }
            }
            dm.triangles.reserve(nT);
            for (std::uint32_t i = 0; i < nT; ++i) {
                const std::uint32_t a = readLe32(raw.data() + p);
                const std::uint32_t b = readLe32(raw.data() + p + 4);
                const std::uint32_t c = readLe32(raw.data() + p + 8);
                p += 12;
                if (a < nV && b < nV && c < nV && a != b && b != c && c != a) {
                    dm.triangles.push_back({a, b, c});
                }
            }
            dm.info.decoded = !dm.triangles.empty();
            dm.info.vertexCount = static_cast<std::uint32_t>(dm.vertices.size());
            dm.info.triangleCount = static_cast<std::uint32_t>(dm.triangles.size());
            dm.info.bboxMin = bmin;
            dm.info.bboxMax = bmax;
            dm.info.note = "Malla OGS decodificada directamente";
            return dm;
        }
    }

    // Heuristic scan for contiguous finite 3D float32 vertex array inside Autodesk OGS blob
    // (searches for the longest run of finite coordinates within [-1e4, 1e4] with non-zero variance)
    std::size_t bestStart = 0, bestCount = 0;
    for (std::size_t off = 0; off + 36 <= raw.size(); off += 4) {
        std::size_t cnt = 0;
        while (off + (cnt + 1) * 12 <= raw.size() && cnt < 4096) {
            const float x = readLeFloat(raw.data() + off + cnt * 12);
            const float y = readLeFloat(raw.data() + off + cnt * 12 + 4);
            const float z = readLeFloat(raw.data() + off + cnt * 12 + 8);
            const bool ok = std::isfinite(x) && std::isfinite(y) && std::isfinite(z) &&
                            std::fabs(x) < 1e4f && std::fabs(y) < 1e4f && std::fabs(z) < 1e4f &&
                            (std::fabs(x) > 1e-6f || std::fabs(y) > 1e-6f || std::fabs(z) > 1e-6f);
            if (!ok) break;
            ++cnt;
        }
        if (cnt > bestCount) {
            bestCount = cnt;
            bestStart = off;
        }
        if (cnt >= 12) off += (cnt - 1) * 12;
    }

    if (bestCount >= 3) {
        std::array<double, 3> bmin{1e30, 1e30, 1e30}, bmax{-1e30, -1e30, -1e30};
        dm.vertices.reserve(bestCount);
        for (std::size_t i = 0; i < bestCount; ++i) {
            const float x = readLeFloat(raw.data() + bestStart + i * 12);
            const float y = readLeFloat(raw.data() + bestStart + i * 12 + 4);
            const float z = readLeFloat(raw.data() + bestStart + i * 12 + 8);
            dm.vertices.push_back({x, y, z});
            bmin[0] = std::min<double>(bmin[0], x); bmax[0] = std::max<double>(bmax[0], x);
            bmin[1] = std::min<double>(bmin[1], y); bmax[1] = std::max<double>(bmax[1], y);
            bmin[2] = std::min<double>(bmin[2], z); bmax[2] = std::max<double>(bmax[2], z);
        }
        // Triangle fan/list grouping from consecutive triples if divisible by 3
        const std::size_t nTri = dm.vertices.size() / 3;
        for (std::size_t t = 0; t < nTri; ++t) {
            dm.triangles.push_back({
                static_cast<std::uint32_t>(t * 3),
                static_cast<std::uint32_t>(t * 3 + 1),
                static_cast<std::uint32_t>(t * 3 + 2)
            });
        }
        dm.info.decoded = !dm.triangles.empty();
        dm.info.vertexCount = static_cast<std::uint32_t>(dm.vertices.size());
        dm.info.triangleCount = static_cast<std::uint32_t>(dm.triangles.size());
        dm.info.bboxMin = bmin;
        dm.info.bboxMax = bmax;
        dm.info.note = "Stream de vertices float32 OGS extraido";
    } else {
        dm.info.note = "Stream OGS comprimido/opaco sin bloque float32 directo";
    }
    return dm;
}

void decodeTimelineNodes(const std::string& memberPath,
                         std::span<const std::uint8_t> raw,
                         std::vector<F3dTimelineNode>& out) {
    static const std::array<std::pair<std::string_view, std::string_view>, 12> kKeywords = {{
        {"Sketch", "Sketch"}, {"Extrude", "Extrude"}, {"Fillet", "Fillet"},
        {"Chamfer", "Chamfer"}, {"Revolve", "Revolve"}, {"Sweep", "Sweep"},
        {"Loft", "Loft"}, {"Hole", "Hole"}, {"Shell", "Shell"},
        {"Combine", "Combine"}, {"Joint", "Joint"}, {"Parameter", "Parameter"}
    }};
    std::set<std::string> seen;
    std::string cur;
    auto flushToken = [&]() {
        if (cur.size() >= 4 && cur.size() <= 48) {
            for (const auto& [kw, kind] : kKeywords) {
                if (cur.find(kw) != std::string::npos) {
                    const std::string key = std::string(kind) + ":" + cur;
                    if (seen.insert(key).second && out.size() < 64) {
                        out.push_back({memberPath, std::string(kind), cur});
                    }
                    break;
                }
            }
        }
        cur.clear();
    };
    for (std::uint8_t b : raw) {
        if (std::isalnum(b) || b == '_' || b == ' ' || b == '-') cur.push_back(static_cast<char>(b));
        else flushToken();
    }
    flushToken();
}

} // namespace

F3dDocument inspectF3dBytes(std::span<const std::uint8_t> data,
                            const std::string& label,
                            const std::filesystem::path& sourcePathFor7z) {
    F3dDocument doc;
    doc.sourcePath = label;
    doc.fileBytes = data.size();
    if (data.empty()) {
        doc.error = "Archivo .f3d vacio";
        return doc;
    }
    doc.sha256 = lab::curriculum::Sha256::hashBytes(data);

    const auto zip = openZipBytes(data, 8192);
    if (!zip.ok) {
        doc.error = "Contenedor ZIP .f3d invalido: " + zip.error;
        return doc;
    }

    std::set<std::uint16_t> methods;
    std::string previewEntry;
    std::string manifestEntry;
    bool hasZstd = false;

    for (const auto& ze : zip.entries) {
        F3dEntryInfo info;
        info.path = ze.name;
        info.compressionMethod = ze.method;
        info.compressedSize = ze.compressedSize;
        info.uncompressedSize = ze.uncompressedSize;
        info.assetKind = classifyF3dMember(ze.name);
        if (info.assetKind != "directory") {
            methods.insert(ze.method);
            if (ze.method == 93) hasZstd = true;
            doc.totalUncompressedBytes += ze.uncompressedSize;
        }
        if (info.assetKind == "brep") doc.brepFiles.push_back(ze.name);
        else if (info.assetKind == "material_protein") doc.materialFiles.push_back(ze.name);
        else if (info.assetKind == "ogs_mesh") doc.meshStreamFiles.push_back(ze.name);
        else if (info.assetKind == "config") doc.configFiles.push_back(ze.name);
        else if (info.assetKind == "preview_png" && previewEntry.empty()) previewEntry = ze.name;
        else if (info.assetKind == "manifest" && manifestEntry.empty()) manifestEntry = ze.name;
        doc.entries.push_back(std::move(info));
    }
    doc.compressionMethods.assign(methods.begin(), methods.end());

    if (manifestEntry.empty()) {
        doc.error = "El archivo .f3d no contiene Manifest.dat";
        return doc;
    }

    // Decodificar Manifest.dat (nativo Store/Deflate o Zstd RFC 8878 in-process via libzstd.dll, fallback 7z)
    std::vector<std::uint8_t> manifestBytes = readF3dMemberBytes(
        zip, manifestEntry, 2u << 20, sourcePathFor7z, doc.zstdNativeUsed, doc.zstdMembersDecoded);
    if (!manifestBytes.empty()) {
        decodeManifestDat(manifestBytes, doc);
    } else if (hasZstd) {
        doc.warnings.push_back("Miembros comprimidos con ZIP Zstd (metodo 93): directorio preservado sin perdida; libzstd.dll/7z.exe no disponibles.");
    }

    // Decodificar Previews/small.png si existe
    if (!previewEntry.empty()) {
        std::vector<std::uint8_t> pngBytes = readF3dMemberBytes(
            zip, previewEntry, 4u << 20, sourcePathFor7z, doc.zstdNativeUsed, doc.zstdMembersDecoded);
        if (pngBytes.size() >= 24 && pngBytes[0] == 0x89 && pngBytes[1] == 'P' &&
            pngBytes[2] == 'N' && pngBytes[3] == 'G') {
            doc.hasPreviewPng = true;
            doc.previewWidth = readBe32(pngBytes.data() + 16);
            doc.previewHeight = readBe32(pngBytes.data() + 20);
        }
    }

    // Decodificar mallas de teselacion OGS (Fusion_mesh_000 / stream_mesh_000)
    for (const auto& mf : doc.meshStreamFiles) {
        auto meshBytes = readF3dMemberBytes(
            zip, mf, 32u << 20, sourcePathFor7z, doc.zstdNativeUsed, doc.zstdMembersDecoded);
        if (!meshBytes.empty()) {
            doc.ogsMeshes.push_back(decodeOgsMeshPayload(mf, meshBytes).info);
        }
    }

    // Decodificar Neutron Timeline (BulkStream.dat / ACTTable)
    for (const auto& entry : doc.entries) {
        const std::string low = toLowerAscii(entry.path);
        if (low.find("bulkstream.dat") != std::string::npos || low.find("acttable") != std::string::npos) {
            auto tlBytes = readF3dMemberBytes(
                zip, entry.path, 16u << 20, sourcePathFor7z, doc.zstdNativeUsed, doc.zstdMembersDecoded);
            if (!tlBytes.empty()) {
                decodeTimelineNodes(entry.path, tlBytes, doc.timelineNodes);
            }
        }
    }

    if (!doc.brepFiles.empty()) {
        for (const auto& bf : doc.brepFiles) {
            auto brepBytes = readF3dMemberBytes(
                zip, bf, 32u << 20, sourcePathFor7z, doc.zstdNativeUsed, doc.zstdMembersDecoded);
            if (!brepBytes.empty()) {
                doc.brepDetails.push_back(decodeAsmBrepPayload(bf, brepBytes));
            }
        }
        doc.warnings.push_back(
            "Solidos B-Rep Autodesk ASM (.smb/.smbh): cabeceras ASM BinaryFile4, conteo de entidades topologicas, "
            "subtipos opacos (opaqueAsmSubtype) y puntos 3D decodificados; evaluacion parametrica completa de superficies blend/NURBS permanece acotada.");
    }

    doc.ok = true;
    return doc;
}

F3dDocument inspectF3dFile(const std::filesystem::path& path) {
    try {
        auto u8 = path.u8string();
        std::string label(reinterpret_cast<const char*>(u8.data()), u8.size());
        auto bytes = detail::readBounded(path, 128u << 20);
        return inspectF3dBytes(bytes, label, path);
    } catch (const std::exception& ex) {
        F3dDocument d;
        d.error = ex.what();
        return d;
    }
}

bool exportF3dOgsMesh(const std::filesystem::path& f3dPath,
                      const std::filesystem::path& outMeshPath,
                      bool asObj,
                      std::string* errorOut) {
    try {
        auto bytes = detail::readBounded(f3dPath, 128u << 20);
        const auto zip = openZipBytes(bytes, 8192);
        if (!zip.ok) {
            if (errorOut) *errorOut = "ZIP .f3d invalido: " + zip.error;
            return false;
        }
        DecodedOgsMesh best;
        bool zNat = false, zAny = false;
        for (const auto& ze : zip.entries) {
            if (classifyF3dMember(ze.name) != "ogs_mesh") continue;
            auto raw = readF3dMemberBytes(zip, ze.name, 32u << 20, f3dPath, zNat, zAny);
            if (raw.empty()) continue;
            auto cand = decodeOgsMeshPayload(ze.name, raw);
            if (cand.info.decoded && cand.triangles.size() > best.triangles.size()) {
                best = std::move(cand);
            }
        }
        if (!best.info.decoded || best.triangles.empty()) {
            if (errorOut) *errorOut = "No se encontro malla OGS teselada decodificable en el .f3d";
            return false;
        }
        std::error_code ec;
        if (outMeshPath.has_parent_path()) std::filesystem::create_directories(outMeshPath.parent_path(), ec);
        if (asObj) {
            std::ofstream os(outMeshPath, std::ios::trunc);
            if (!os) { if (errorOut) *errorOut = "No se pudo escribir archivo .obj"; return false; }
            os << "# Exported OGS mesh from " << best.info.memberPath << "\n";
            for (const auto& v : best.vertices) os << "v " << v[0] << ' ' << v[1] << ' ' << v[2] << "\n";
            for (const auto& t : best.triangles) os << "f " << (t[0] + 1) << ' ' << (t[1] + 1) << ' ' << (t[2] + 1) << "\n";
            return true;
        }
        // Binary STL export
        std::ofstream os(outMeshPath, std::ios::binary | std::ios::trunc);
        if (!os) { if (errorOut) *errorOut = "No se pudo escribir archivo .stl"; return false; }
        char hdr[80]{};
        std::strncpy(hdr, "Fusion 360 OGS Mesh Export", sizeof(hdr) - 1);
        os.write(hdr, 80);
        const std::uint32_t nT = static_cast<std::uint32_t>(best.triangles.size());
        os.write(reinterpret_cast<const char*>(&nT), 4);
        for (const auto& t : best.triangles) {
            const auto& v0 = best.vertices[t[0]];
            const auto& v1 = best.vertices[t[1]];
            const auto& v2 = best.vertices[t[2]];
            const float ax = v1[0] - v0[0], ay = v1[1] - v0[1], az = v1[2] - v0[2];
            const float bx = v2[0] - v0[0], by = v2[1] - v0[1], bz = v2[2] - v0[2];
            float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (len > 1e-12f) { nx /= len; ny /= len; nz /= len; }
            const float rec[12] = {nx, ny, nz, v0[0], v0[1], v0[2], v1[0], v1[1], v1[2], v2[0], v2[1], v2[2]};
            os.write(reinterpret_cast<const char*>(rec), 48);
            const std::uint16_t attr = 0;
            os.write(reinterpret_cast<const char*>(&attr), 2);
        }
        return true;
    } catch (const std::exception& ex) {
        if (errorOut) *errorOut = ex.what();
        return false;
    }
}

std::string f3dDocumentToJson(const F3dDocument& doc) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"ok\":" << boolean(doc.ok)
       << ",\"error\":" << q(doc.error)
       << ",\"sourcePath\":" << q(doc.sourcePath)
       << ",\"sha256\":" << q(doc.sha256)
       << ",\"fileBytes\":" << doc.fileBytes
       << ",\"docType\":" << q(doc.docType)
       << ",\"formatVersion\":" << q(doc.formatVersion)
       << ",\"description\":" << q(doc.description)
       << ",\"guids\":" << array(doc.guids, q)
       << ",\"modules\":" << array(doc.modules, q)
       << ",\"entryCount\":" << doc.entries.size()
       << ",\"totalUncompressedBytes\":" << doc.totalUncompressedBytes
       << ",\"brepCount\":" << doc.brepFiles.size()
       << ",\"materialCount\":" << doc.materialFiles.size()
       << ",\"meshStreamCount\":" << doc.meshStreamFiles.size()
       << ",\"configCount\":" << doc.configFiles.size()
       << ",\"brepFiles\":" << array(doc.brepFiles, q)
       << ",\"brepDetails\":[";
    for (std::size_t i = 0; i < doc.brepDetails.size(); ++i) {
        const auto& b = doc.brepDetails[i];
        if (i) os << ',';
        os << "{\"memberPath\":" << q(b.memberPath)
           << ",\"byteSize\":" << b.byteSize
           << ",\"decoded\":" << boolean(b.decoded)
           << ",\"formatTag\":" << q(b.formatTag)
           << ",\"formatVersion\":" << b.formatVersion
           << ",\"headerEntities\":" << b.headerEntities
           << ",\"headerFlags\":" << b.headerFlags
           << ",\"productId\":" << q(b.productId)
           << ",\"asmKernelVersion\":" << q(b.asmKernelVersion)
           << ",\"timestamp\":" << q(b.timestamp)
           << ",\"opaqueAsmSubtypeCount\":" << b.opaqueAsmSubtypeCount
           << ",\"opaqueAsmSubtypes\":" << array(b.opaqueAsmSubtypes, q)
           << ",\"decodedPointCount\":" << b.decodedPointCount
           << ",\"hasBbox\":" << boolean(b.hasBbox)
           << ",\"bboxMinM\":[" << std::setprecision(6) << b.bboxMinM[0] << ',' << b.bboxMinM[1] << ',' << b.bboxMinM[2] << ']'
           << ",\"bboxMaxM\":[" << b.bboxMaxM[0] << ',' << b.bboxMaxM[1] << ',' << b.bboxMaxM[2] << ']'
           << ",\"entityCounts\":{";
        std::size_t ec = 0;
        for (const auto& [k, v] : b.entityCounts) {
            if (ec++) os << ',';
            os << q(k) << ':' << v;
        }
        os << "}}";
    }
    os << "]"
       << ",\"materialFiles\":" << array(doc.materialFiles, q)
       << ",\"meshStreamFiles\":" << array(doc.meshStreamFiles, q)
       << ",\"ogsMeshes\":[";
    for (std::size_t i = 0; i < doc.ogsMeshes.size(); ++i) {
        const auto& m = doc.ogsMeshes[i];
        if (i) os << ',';
        os << "{\"memberPath\":" << q(m.memberPath)
           << ",\"byteSize\":" << m.byteSize
           << ",\"decoded\":" << boolean(m.decoded)
           << ",\"vertexCount\":" << m.vertexCount
           << ",\"triangleCount\":" << m.triangleCount
           << ",\"note\":" << q(m.note) << "}";
    }
    os << "],\"timelineNodes\":[";
    for (std::size_t i = 0; i < doc.timelineNodes.size(); ++i) {
        const auto& tn = doc.timelineNodes[i];
        if (i) os << ',';
        os << "{\"sourceMember\":" << q(tn.sourceMember)
           << ",\"kind\":" << q(tn.kind)
           << ",\"name\":" << q(tn.name) << "}";
    }
    os << "]"
       << ",\"hasPreviewPng\":" << boolean(doc.hasPreviewPng)
       << ",\"previewWidth\":" << doc.previewWidth
       << ",\"previewHeight\":" << doc.previewHeight
       << ",\"zstdMembersDecoded\":" << boolean(doc.zstdMembersDecoded)
       << ",\"zstdNativeUsed\":" << boolean(doc.zstdNativeUsed)
       << ",\"warnings\":" << array(doc.warnings, q)
       << "}";
    return os.str();
}

} // namespace lab::importers
