/*
 * Native Windows x64 GDS-1202B Real-Firmware QEMU Bridge Daemon (C++23 / Qt6).
 *
 * Zero WSL2, zero Python runtime dependency, loopback-only (127.0.0.1).
 *
 * Responsibilities:
 *   1. Locate & SHA-256-verify the official GDS-1000B V1.32 firmware archive.
 *   2. Extract kernel.uImage, build virtual-nor.dtb (libfdt-1.dll: CFI02 NOR +
 *      dedicated Zynq UART0 /dev/ttyPS1 for clean SCPI), pack ephemeral.cpio.gz
 *      (liblzo2-2.dll + zlib1.dll, unmodified /usr/bin/gds1000b + GDS-1202B
 *      bwconf/SYSINFO.FIX + /dev/ttyGS0 -> /dev/ttyPS1), and generate 64 MiB
 *      blank-user.raw UBI user partition (cached by SHA-256 in runtime dir).
 *   3. Launch native Windows qemu-system-arm.exe (-M xilinx-zynq-gds1000b) inside
 *      a Windows Job Object (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE -> zero orphans).
 *   4. Serve the FirmwareBridgeClient loopback protocol on 127.0.0.1:<port>:
 *      STATUS, FRAME (GDSF RGB888 via zero-copy shared memory), BTN, KNOB,
 *      KNOBPUSH, SCPI, SYNC, SCREEN, QUIT, plus --watch-stdin clean shutdown.
 */
#include "../firmware_host/firmware_host_core.h"
#include "../firmware_host/firmware_runner.h"
#include "../firmware_host/instrument_profile.h"
#include "../firmware_host/nanovna_bridge_runner.h"
#include "../firmware_host/tinysa_bridge_runner.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#endif

namespace {

constexpr const char *kExpectedZipSha = "ed6f2e4abfd5746283b67ea350122fddfe54e60a075392990189253c9bfb97e2";
constexpr const char *kExpectedUpgSha = "2cee9e66ce63372ad88ed36db714b5541cd2d01fbdcec809b81f79c80d065dd5";
constexpr const char *kExpectedKernelSha = "78eb11c7e46ca8626df59ae3b2d1564cf6f8252f95f499023339aeee749281d2";
constexpr const char *kExpectedDtbSha = "da5b47c2e143e6fd0f3ee70709de2f0556b1163ee3c207e4c731fd29dfc050a2";
constexpr const char *kExpectedElfSha = "7693c250007ee1a9268fc665be48ed561d174e9db0bc1395e7b850940d0d3386";
constexpr const char *kExpectedBlankUbiSha = "60d1c937b020a6eca6625bf79559bc6f242e73ed1ec8ff7e45b8bee5253a2001";
constexpr const char *kCacheStampVersion = "gds1202b-native-vm-v9";

constexpr uint32_t kKernelOffset = 0x176080;
constexpr uint32_t kKernelSize   = 3118080;
constexpr uint32_t kDtbOffset    = 0x0FB32C;
constexpr uint32_t kDtbSize      = 10344;
constexpr uint32_t kUbiOffset    = 4653248;
constexpr uint32_t kUbiPebSize   = 131072;
constexpr uint32_t kUbiPebCount  = 208;

constexpr int kFbW = 800;
constexpr int kFbH = 480;
constexpr uint32_t kFbBytes = kFbW * kFbH * 3;

using lab::firmware::sha256Hex;
using lab::firmware::pickFreeLoopbackPort;
using lab::firmware::findFirstExisting;
using lab::firmware::SyncTcpChannel;
using lab::firmware::StdinWatcher;

static uint16_t rdLe16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static uint32_t rdLe32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static uint64_t rdLe64(const uint8_t *p) {
    return static_cast<uint64_t>(rdLe32(p)) | (static_cast<uint64_t>(rdLe32(p + 4)) << 32);
}

static uint32_t rdBe32(const uint8_t *p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

static void wrBe16(uint8_t *p, uint16_t v) {
    p[0] = static_cast<uint8_t>((v >> 8) & 0xff);
    p[1] = static_cast<uint8_t>(v & 0xff);
}

static void wrBe32(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xff);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xff);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xff);
    p[3] = static_cast<uint8_t>(v & 0xff);
}

static void wrBe64(uint8_t *p, uint64_t v) {
    wrBe32(p, static_cast<uint32_t>(v >> 32));
    wrBe32(p + 4, static_cast<uint32_t>(v & 0xffffffffu));
}

static void wrLe32(char *p, uint32_t v) {
    p[0] = static_cast<char>(v & 0xff);
    p[1] = static_cast<char>((v >> 8) & 0xff);
    p[2] = static_cast<char>((v >> 16) & 0xff);
    p[3] = static_cast<char>((v >> 24) & 0xff);
}

/* Standard IEEE 802.3 CRC32 table */
static uint32_t crc32Ieee(const uint8_t *data, size_t len) {
    static uint32_t tbl[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            tbl[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        c = tbl[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

static uint32_t ubiCrc32(const uint8_t *data, size_t len) {
    return crc32Ieee(data, len) ^ 0xFFFFFFFFu;
}

/* Dynamic loaders for zlib1.dll, liblzo2-2.dll, libfdt-1.dll located beside qemu-system-arm.exe */
struct ZStreamCompat {
    const uint8_t *next_in;
    uint32_t avail_in;
    unsigned long total_in;
    uint8_t *next_out;
    uint32_t avail_out;
    unsigned long total_out;
    const char *msg;
    void *state;
    void *zalloc;
    void *zfree;
    void *opaque;
    int data_type;
    unsigned long adler;
    unsigned long reserved;
};

struct RuntimeLibs {
    QLibrary zlib;
    QLibrary lzo;
    QLibrary fdt;

    using ZlibVerFn = const char *(*)();
    using InflateInit2Fn = int (*)(ZStreamCompat *, int, const char *, int);
    using InflateFn = int (*)(ZStreamCompat *, int);
    using InflateEndFn = int (*)(ZStreamCompat *);
    using DeflateInit2Fn = int (*)(ZStreamCompat *, int, int, int, int, int, const char *, int);
    using DeflateFn = int (*)(ZStreamCompat *, int);
    using DeflateEndFn = int (*)(ZStreamCompat *);

    using LzoDecompFn = int (*)(const uint8_t *, size_t, uint8_t *, size_t *, void *);

    using FdtOpenIntoFn = int (*)(const void *, void *, int);
    using FdtPathOffsetFn = int (*)(const void *, const char *);
    using FdtSetPropFn = int (*)(void *, int, const char *, const void *, int);
    using FdtAddSubnodeFn = int (*)(void *, int, const char *);
    using FdtPackFn = int (*)(void *);
    using FdtCheckHeaderFn = int (*)(const void *);

    ZlibVerFn zlibVersion = nullptr;
    InflateInit2Fn inflateInit2 = nullptr;
    InflateFn inflate = nullptr;
    InflateEndFn inflateEnd = nullptr;
    DeflateInit2Fn deflateInit2 = nullptr;
    DeflateFn deflate = nullptr;
    DeflateEndFn deflateEnd = nullptr;
    LzoDecompFn lzoDecompressSafe = nullptr;
    FdtOpenIntoFn fdt_open_into = nullptr;
    FdtPathOffsetFn fdt_path_offset = nullptr;
    FdtSetPropFn fdt_setprop = nullptr;
    FdtAddSubnodeFn fdt_add_subnode = nullptr;
    FdtPackFn fdt_pack = nullptr;
    FdtCheckHeaderFn fdt_check_header = nullptr;

    bool loadFrom(const QString &dllDir, QString *errOut) {
#ifdef _WIN32
        SetDllDirectoryW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(dllDir).utf16()));
#endif
        auto loadOne = [&](QLibrary &lib, const QString &name) -> bool {
            lib.setFileName(QDir(dllDir).filePath(name));
            if (!lib.load()) {
                if (errOut) *errOut = QStringLiteral("No se pudo cargar %1: %2").arg(lib.fileName(), lib.errorString());
                return false;
            }
            return true;
        };
        if (!loadOne(zlib, QStringLiteral("zlib1.dll"))) return false;
        if (!loadOne(lzo, QStringLiteral("liblzo2-2.dll"))) return false;
        if (!loadOne(fdt, QStringLiteral("libfdt-1.dll"))) return false;

        zlibVersion = reinterpret_cast<ZlibVerFn>(zlib.resolve("zlibVersion"));
        inflateInit2 = reinterpret_cast<InflateInit2Fn>(zlib.resolve("inflateInit2_"));
        inflate = reinterpret_cast<InflateFn>(zlib.resolve("inflate"));
        inflateEnd = reinterpret_cast<InflateEndFn>(zlib.resolve("inflateEnd"));
        deflateInit2 = reinterpret_cast<DeflateInit2Fn>(zlib.resolve("deflateInit2_"));
        deflate = reinterpret_cast<DeflateFn>(zlib.resolve("deflate"));
        deflateEnd = reinterpret_cast<DeflateEndFn>(zlib.resolve("deflateEnd"));
        lzoDecompressSafe = reinterpret_cast<LzoDecompFn>(lzo.resolve("lzo1x_decompress_safe"));
        fdt_open_into = reinterpret_cast<FdtOpenIntoFn>(fdt.resolve("fdt_open_into"));
        fdt_path_offset = reinterpret_cast<FdtPathOffsetFn>(fdt.resolve("fdt_path_offset"));
        fdt_setprop = reinterpret_cast<FdtSetPropFn>(fdt.resolve("fdt_setprop"));
        fdt_add_subnode = reinterpret_cast<FdtAddSubnodeFn>(fdt.resolve("fdt_add_subnode"));
        fdt_pack = reinterpret_cast<FdtPackFn>(fdt.resolve("fdt_pack"));
        fdt_check_header = reinterpret_cast<FdtCheckHeaderFn>(fdt.resolve("fdt_check_header"));

        if (!zlibVersion || !inflateInit2 || !inflate || !inflateEnd || !deflateInit2 ||
            !deflate || !deflateEnd || !lzoDecompressSafe || !fdt_open_into ||
            !fdt_path_offset || !fdt_setprop || !fdt_add_subnode || !fdt_pack || !fdt_check_header) {
            if (errOut) *errOut = QStringLiteral("Faltan simbolos en zlib1/liblzo2/libfdt");
            return false;
        }
        return true;
    }

    bool inflateRaw(const uint8_t *in, size_t inLen, QByteArray &out, size_t expectedOutLen) {
        ZStreamCompat zs{};
        if (inflateInit2(&zs, -15, zlibVersion(), static_cast<int>(sizeof(ZStreamCompat))) != 0) {
            return false;
        }
        out.resize(static_cast<qsizetype>(expectedOutLen));
        zs.next_in = in;
        zs.avail_in = static_cast<uint32_t>(inLen);
        zs.next_out = reinterpret_cast<uint8_t *>(out.data());
        zs.avail_out = static_cast<uint32_t>(expectedOutLen);
        int rc = inflate(&zs, 4 /* Z_FINISH */);
        inflateEnd(&zs);
        return (rc == 1 /* Z_STREAM_END */) && (zs.total_out == expectedOutLen);
    }

    bool gzipCompress(const QByteArray &in, QByteArray &out, int level = 4) {
        ZStreamCompat zs{};
        if (deflateInit2(&zs, level, 8 /* Z_DEFLATED */, 15 + 16 /* gzip */, 8, 0,
                         zlibVersion(), static_cast<int>(sizeof(ZStreamCompat))) != 0) {
            return false;
        }
        out.clear();
        out.reserve(in.size() / 2 + 1024);
        zs.next_in = reinterpret_cast<const uint8_t *>(in.constData());
        zs.avail_in = static_cast<uint32_t>(in.size());
        uint8_t chunk[65536];
        int rc = 0;
        do {
            zs.next_out = chunk;
            zs.avail_out = sizeof(chunk);
            rc = deflate(&zs, 4 /* Z_FINISH */);
            if (rc < 0) {
                deflateEnd(&zs);
                return false;
            }
            size_t produced = sizeof(chunk) - zs.avail_out;
            out.append(reinterpret_cast<const char *>(chunk), static_cast<qsizetype>(produced));
        } while (rc != 1 /* Z_STREAM_END */);
        deflateEnd(&zs);
        return true;
    }
};

/* Minimal ZIP reader extracting a named entry using zlib1.dll */
static bool extractZipMember(const QByteArray &zipData, const QByteArray &memberName,
                             RuntimeLibs &libs, QByteArray &outData, QString *errOut) {
    const auto *base = reinterpret_cast<const uint8_t *>(zipData.constData());
    const size_t n = static_cast<size_t>(zipData.size());
    if (n < 22) {
        if (errOut) *errOut = QStringLiteral("Archivo ZIP demasiado pequeno");
        return false;
    }
    // Find EOCD signature 0x06054b50 from end
    size_t eocd = n - 22;
    size_t minSearch = (n > 65557) ? (n - 65557) : 0;
    bool foundEocd = false;
    for (size_t i = eocd + 1; i-- > minSearch;) {
        if (rdLe32(base + i) == 0x06054b50u) {
            eocd = i;
            foundEocd = true;
            break;
        }
    }
    if (!foundEocd) {
        if (errOut) *errOut = QStringLiteral("No se encontro EOCD en ZIP");
        return false;
    }
    uint16_t totalEntries = rdLe16(base + eocd + 10);
    uint32_t cdOffset = rdLe32(base + eocd + 16);
    size_t pos = cdOffset;
    for (uint16_t e = 0; e < totalEntries; ++e) {
        if (pos + 46 > n || rdLe32(base + pos) != 0x02014b50u) {
            if (errOut) *errOut = QStringLiteral("Central Directory corrupto en ZIP");
            return false;
        }
        uint16_t method = rdLe16(base + pos + 10);
        uint32_t compSz = rdLe32(base + pos + 20);
        uint32_t uncompSz = rdLe32(base + pos + 24);
        uint16_t nameLen = rdLe16(base + pos + 28);
        uint16_t extraLen = rdLe16(base + pos + 30);
        uint16_t commentLen = rdLe16(base + pos + 32);
        uint32_t localOff = rdLe32(base + pos + 42);
        QByteArray name(reinterpret_cast<const char *>(base + pos + 46), nameLen);
        pos += 46u + nameLen + extraLen + commentLen;
        if (name == memberName || name.endsWith("/" + memberName)) {
            if (localOff + 30 > n || rdLe32(base + localOff) != 0x04034b50u) {
                if (errOut) *errOut = QStringLiteral("Local header invalido en ZIP");
                return false;
            }
            uint16_t lNameLen = rdLe16(base + localOff + 26);
            uint16_t lExtraLen = rdLe16(base + localOff + 28);
            size_t dataOff = localOff + 30u + lNameLen + lExtraLen;
            if (dataOff + compSz > n) {
                if (errOut) *errOut = QStringLiteral("Entrada truncada en ZIP");
                return false;
            }
            if (method == 0) {
                outData = QByteArray(reinterpret_cast<const char *>(base + dataOff), static_cast<qsizetype>(compSz));
                return true;
            } else if (method == 8) {
                if (!libs.inflateRaw(base + dataOff, compSz, outData, uncompSz)) {
                    if (errOut) *errOut = QStringLiteral("Fallo descomprimiendo entrada DEFLATE en ZIP");
                    return false;
                }
                return true;
            }
            if (errOut) *errOut = QStringLiteral("Metodo ZIP no soportado: %1").arg(method);
            return false;
        }
    }
    if (errOut) *errOut = QStringLiteral("No se encontro %1 dentro del ZIP").arg(QString::fromUtf8(memberName));
    return false;
}

/* Build 1990-byte GDS-1202B SYSINFO.FIX struct */
static QByteArray buildSysinfoFix() {
    QByteArray buf(0x7c6, '\0');
    auto putStr = [&](int off, const char *s) {
        std::memcpy(buf.data() + off, s, std::strlen(s));
    };
    putStr(0x00, "GW");
    // 8 model slots at +0x14 (20 bytes each): idx = bw_idx(0..3) + (is_4ch ? 4 : 0)
    const char *models[8] = {
        "GDS-1052B", "GDS-1072B", "GDS-1202B", "GDS-1202B",
        "GDS-1054B", "GDS-1074B", "GDS-1104B", "GDS-1204B"
    };
    for (int i = 0; i < 8; ++i) {
        putStr(0x14 + i * 20, models[i]);
    }
    putStr(0x172, "GW");
    putStr(0x186, "EMU000001");
    return buf;
}

/* Append files cleanly into a POSIX tar archive (/etc/dso.tar) */
static QByteArray appendFilesToTar(const QByteArray &origTar,
                                   const std::vector<std::pair<QByteArray, QByteArray>> &extras) {
    qsizetype end = origTar.size();
    while (end >= 512) {
        bool allZero = true;
        const char *blk = origTar.constData() + end - 512;
        for (int i = 0; i < 512; ++i) {
            if (blk[i] != '\0') { allZero = false; break; }
        }
        if (allZero) end -= 512;
        else break;
    }
    QByteArray out = origTar.left(end);
    for (const auto &[name, body] : extras) {
        char hdr[512];
        std::memset(hdr, 0, sizeof(hdr));
        std::memcpy(hdr, name.constData(), std::min<size_t>(static_cast<size_t>(name.size()), 99));
        std::snprintf(hdr + 100, 8, "%07o", 0644);
        std::snprintf(hdr + 108, 8, "%07o", 0);
        std::snprintf(hdr + 116, 8, "%07o", 0);
        std::snprintf(hdr + 124, 12, "%011lo", static_cast<unsigned long>(body.size()));
        std::snprintf(hdr + 136, 12, "%011o", 0);
        std::memset(hdr + 148, ' ', 8);
        hdr[156] = '0';
        std::memcpy(hdr + 257, "ustar", 6);
        hdr[263] = '0'; hdr[264] = '0';
        unsigned sum = 0;
        for (int i = 0; i < 512; ++i) sum += static_cast<unsigned char>(hdr[i]);
        std::snprintf(hdr + 148, 7, "%06o", sum);
        hdr[155] = ' ';
        out.append(hdr, 512);
        out.append(body);
        qsizetype pad = (512 - (body.size() % 512)) % 512;
        if (pad > 0) out.append(QByteArray(pad, '\0'));
    }
    out.append(QByteArray(1024, '\0'));
    return out;
}

/* Build virtual-nor.dtb (CFI02 NOR + enabled Zynq UART0 /dev/ttyPS1 for SCPI) */
static bool buildVirtualNorDtb(const QByteArray &origDtb, RuntimeLibs &libs,
                               QByteArray &outDtb, QString *errOut) {
    QByteArray buf(32768, '\0');
    if (libs.fdt_open_into(origDtb.constData(), buf.data(), buf.size()) != 0) {
        if (errOut) *errOut = QStringLiteral("fdt_open_into fallo");
        return false;
    }
    auto setPropRaw = [&](const char *path, const char *key, const void *val, int len) -> bool {
        int node = libs.fdt_path_offset(buf.data(), path);
        if (node < 0) return false;
        return libs.fdt_setprop(buf.data(), node, key, val, len) == 0;
    };
    auto setPropStr = [&](const char *path, const char *key, const char *s) -> bool {
        return setPropRaw(path, key, s, static_cast<int>(std::strlen(s)) + 1);
    };
    auto setPropU32 = [&](const char *path, const char *key, std::initializer_list<uint32_t> vals) -> bool {
        std::vector<uint8_t> raw(vals.size() * 4);
        size_t idx = 0;
        for (uint32_t v : vals) {
            wrBe32(raw.data() + idx * 4, v);
            ++idx;
        }
        return setPropRaw(path, key, raw.data(), static_cast<int>(raw.size()));
    };
    auto addSub = [&](const char *parentPath, const char *name) -> bool {
        int node = libs.fdt_path_offset(buf.data(), parentPath);
        if (node < 0) return false;
        return libs.fdt_add_subnode(buf.data(), node, name) >= 0;
    };

    // 1. Disable NAND, add 64 MiB CFI02 NOR flash at 0xe2000000
    if (!setPropStr("/amba@0/ps7-smcc@e000e000/ps7-nand@e1000000", "status", "disabled")) {
        if (errOut) *errOut = QStringLiteral("No se pudo deshabilitar ps7-nand en DTB");
        return false;
    }
    if (!addSub("/", "flash@e2000000") ||
        !setPropStr("/flash@e2000000", "compatible", "cfi-flash") ||
        !setPropU32("/flash@e2000000", "reg", {0xe2000000u, 0x04000000u}) ||
        !setPropU32("/flash@e2000000", "bank-width", {1u}) ||
        !setPropU32("/flash@e2000000", "#address-cells", {1u}) ||
        !setPropU32("/flash@e2000000", "#size-cells", {1u}) ||
        !addSub("/flash@e2000000", "partition@800000") ||
        !setPropStr("/flash@e2000000/partition@800000", "label", "user") ||
        !setPropU32("/flash@e2000000/partition@800000", "reg", {0x00800000u, 0x03800000u}) ||
        !addSub("/flash@e2000000", "partition@0") ||
        !setPropStr("/flash@e2000000/partition@0", "label", "vm-reserved") ||
        !setPropU32("/flash@e2000000/partition@0", "reg", {0x00000000u, 0x00800000u})) {
        if (errOut) *errOut = QStringLiteral("Fallo agregando flash@e2000000 en DTB");
        return false;
    }

    if (libs.fdt_pack(buf.data()) != 0 || libs.fdt_check_header(buf.data()) != 0) {
        if (errOut) *errOut = QStringLiteral("fdt_pack fallo");
        return false;
    }
    uint32_t totalSz = rdBe32(reinterpret_cast<const uint8_t *>(buf.constData()) + 4);
    outDtb = buf.left(static_cast<qsizetype>(totalSz));
    return true;
}

/* Generate 64 MiB blank-user.raw (exact UBI user partition, SHA-verified against blank.py) */
static bool generateBlankUserUbi(const QString &destPath, QString *errOut) {
    auto makeEc = [](uint32_t seq) {
        QByteArray b(64, '\0');
        auto *p = reinterpret_cast<uint8_t *>(b.data());
        std::memcpy(p, "UBI#", 4);
        p[4] = 1;
        wrBe64(p + 8, 0);
        wrBe32(p + 16, 2048);
        wrBe32(p + 20, 2112);
        wrBe32(p + 24, seq);
        wrBe32(p + 60, ubiCrc32(p, 60));
        return b;
    };
    auto makeVid = [](uint32_t lnum) {
        QByteArray b(64, '\0');
        auto *p = reinterpret_cast<uint8_t *>(b.data());
        std::memcpy(p, "UBI!", 4);
        p[4] = 1; p[5] = 1; p[6] = 0; p[7] = 5;
        wrBe32(p + 8, 0x7fffefffu);
        wrBe32(p + 12, lnum);
        wrBe64(p + 40, static_cast<uint64_t>(1 + lnum));
        wrBe32(p + 60, ubiCrc32(p, 60));
        return b;
    };
    auto makeTable = [](uint32_t reserve) {
        QByteArray emptyRec(172, '\0');
        wrBe32(reinterpret_cast<uint8_t *>(emptyRec.data()) + 168,
               ubiCrc32(reinterpret_cast<const uint8_t *>(emptyRec.constData()), 168));
        QByteArray first = emptyRec;
        if (reserve > 0) {
            first.fill('\0');
            auto *p = reinterpret_cast<uint8_t *>(first.data());
            wrBe32(p + 0, reserve);
            wrBe32(p + 4, 1);
            wrBe32(p + 8, 0);
            p[12] = 1;
            p[13] = 0;
            wrBe16(p + 14, 4);
            std::memcpy(p + 16, "user", 4);
            wrBe32(p + 168, ubiCrc32(p, 168));
        }
        QByteArray out;
        out.reserve(172 * 128);
        out.append(first);
        for (int k = 0; k < 127; ++k) out.append(emptyRec);
        return out;
    };

    QFile f(destPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errOut) *errOut = QStringLiteral("No se pudo escribir %1").arg(destPath);
        return false;
    }
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    struct Region { uint32_t blocks; uint32_t reserve; uint32_t seq; };
    const Region regions[2] = { {64, 0, 27}, {448, 320, 28} };
    for (const auto &reg : regions) {
        QByteArray ec = makeEc(reg.seq);
        QByteArray tbl = makeTable(reg.reserve);
        for (uint32_t i = 0; i < reg.blocks; ++i) {
            QByteArray blk(131072, static_cast<char>(0xff));
            std::memcpy(blk.data(), ec.constData(), 64);
            if (i < 2) {
                QByteArray vid = makeVid(i);
                std::memcpy(blk.data() + 2048, vid.constData(), 64);
                std::memcpy(blk.data() + 2112, tbl.constData(), tbl.size());
            }
            f.write(blk);
            hasher.addData(blk);
        }
    }
    f.close();
    const QString gotSha = QString::fromLatin1(hasher.result().toHex());
    if (gotSha != QLatin1String(kExpectedBlankUbiSha)) {
        if (errOut) *errOut = QStringLiteral("SHA inesperado en blank-user.raw: %1").arg(gotSha);
        return false;
    }
    return true;
}

/* Parse committed UBIFS rootfs from UPG and pack ephemeral.cpio.gz with clean overlay */
static bool buildEphemeralInitramfs(const QByteArray &upgData, RuntimeLibs &libs,
                                    const QString &destPath, QString *errOut) {
    if (static_cast<size_t>(upgData.size()) != kUbiOffset + static_cast<size_t>(kUbiPebCount) * kUbiPebSize) {
        if (errOut) *errOut = QStringLiteral("Tamano de UPG inesperado");
        return false;
    }
    const auto *ubi = reinterpret_cast<const uint8_t *>(upgData.constData()) + kUbiOffset;
    std::unordered_map<uint32_t, const uint8_t *> lebs;
    for (uint32_t i = 0; i < kUbiPebCount; ++i) {
        const uint8_t *b = ubi + i * kUbiPebSize;
        if (std::memcmp(b, "UBI#", 4) != 0) continue;
        uint32_t vidOff = rdBe32(b + 16);
        uint32_t dataOff = rdBe32(b + 20);
        if (vidOff != 2048 || dataOff != 4096) continue;
        const uint8_t *hdr = b + vidOff;
        if (std::memcmp(hdr, "UBI!", 4) != 0) continue;
        uint32_t volId = rdBe32(hdr + 8);
        uint32_t lnum = rdBe32(hdr + 12);
        if (volId == 0) lebs[lnum] = b + dataOff;
    }
    if (lebs.size() != 206) {
        if (errOut) *errOut = QStringLiteral("UBIFS incompleto (%1 LEBs)").arg(lebs.size());
        return false;
    }

    struct Inode {
        uint32_t mode = 0, uid = 0, gid = 0, nlink = 1;
        uint64_t size = 0, mtime = 0;
        QByteArray inlineData;
    };
    struct Chunk { uint32_t sz = 0; uint16_t codec = 0; QByteArray raw; };

    std::unordered_map<uint32_t, Inode> inos;
    std::unordered_map<uint32_t, std::map<QByteArray, uint32_t>> dents;
    std::unordered_map<uint32_t, std::map<uint32_t, Chunk>> chunks;

    auto readNode = [&](uint32_t lnum, uint32_t off, uint8_t &kindOut, uint32_t &szOut) -> const uint8_t * {
        auto it = lebs.find(lnum);
        if (it == lebs.end() || off + 24 > (kUbiPebSize - 4096)) return nullptr;
        const uint8_t *d = it->second + off;
        if (rdLe32(d) != 0x06101831u) return nullptr;
        szOut = rdLe32(d + 16);
        kindOut = d[20];
        return d;
    };

    uint8_t mk = 0; uint32_t msz = 0;
    const uint8_t *mst = readNode(1, 0, mk, msz);
    if (!mst || mk != 7) {
        if (errOut) *errOut = QStringLiteral("Master node UBIFS invalido");
        return false;
    }
    uint32_t rootLnum = rdLe32(mst + 48);
    uint32_t rootOff = rdLe32(mst + 52);

    std::function<bool(uint32_t, uint32_t)> walkIdx = [&](uint32_t lnum, uint32_t off) -> bool {
        uint8_t k = 0; uint32_t sz = 0;
        const uint8_t *d = readNode(lnum, off, k, sz);
        if (!d) return false;
        if (k == 9) {
            uint16_t cnt = rdLe16(d + 24);
            for (uint16_t j = 0; j < cnt; ++j) {
                uint32_t cl = rdLe32(d + 28 + j * 20);
                uint32_t co = rdLe32(d + 32 + j * 20);
                if (!walkIdx(cl, co)) return false;
            }
            return true;
        }
        uint32_t ino = rdLe32(d + 24);
        uint32_t entry = rdLe32(d + 28);
        if (k == 0) {
            Inode node;
            node.size = rdLe64(d + 48);
            node.mtime = rdLe64(d + 72);
            node.nlink = rdLe32(d + 92);
            node.uid = rdLe32(d + 96);
            node.gid = rdLe32(d + 100);
            node.mode = rdLe32(d + 104);
            uint32_t dlen = rdLe32(d + 112);
            if (dlen > 0 && 160u + dlen <= sz) {
                node.inlineData = QByteArray(reinterpret_cast<const char *>(d + 160), static_cast<qsizetype>(dlen));
            }
            inos[ino] = std::move(node);
        } else if (k == 1) {
            uint32_t ix = entry & 0x1fffffffu;
            Chunk ch;
            ch.sz = rdLe32(d + 40);
            ch.codec = rdLe16(d + 44);
            ch.raw = QByteArray(reinterpret_cast<const char *>(d + 48), static_cast<qsizetype>(sz - 48));
            chunks[ino][ix] = std::move(ch);
        } else if (k == 2) {
            uint32_t childIno = static_cast<uint32_t>(rdLe64(d + 40));
            uint16_t nlen = rdLe16(d + 50);
            QByteArray name(reinterpret_cast<const char *>(d + 56), nlen);
            dents[ino][name] = childIno;
        }
        return true;
    };

    if (!walkIdx(rootLnum, rootOff)) {
        if (errOut) *errOut = QStringLiteral("Fallo recorriendo arbol UBIFS");
        return false;
    }

    std::vector<std::pair<QByteArray, uint32_t>> paths;
    std::function<void(uint32_t, const QByteArray &)> walkDir = [&](uint32_t ino, const QByteArray &p) {
        paths.push_back({p, ino});
        auto it = inos.find(ino);
        if (it != inos.end() && ((it->second.mode & 0170000u) == 0040000u)) {
            for (const auto &[name, child] : dents[ino]) {
                QByteArray next = (p == "/") ? ("/" + name) : (p + "/" + name);
                walkDir(child, next);
            }
        }
    };
    walkDir(1, "/");

    std::sort(paths.begin(), paths.end(), [](const auto &a, const auto &b) {
        auto ca = std::count(a.first.begin(), a.first.end(), '/');
        auto cb = std::count(b.first.begin(), b.first.end(), '/');
        if (ca != cb) return ca < cb;
        return a.first < b.first;
    });

    std::unordered_map<uint32_t, int> refCount;
    for (const auto &[p, i] : paths) refCount[i]++;

    auto readRegFile = [&](uint32_t ino, QByteArray &out) -> bool {
        const auto &node = inos[ino];
        out.assign(static_cast<qsizetype>(node.size), '\0');
        for (const auto &[ix, ch] : chunks[ino]) {
            size_t off = static_cast<size_t>(ix) * 4096u;
            if (off + ch.sz > node.size) return false;
            if (ch.codec == 1) {
                size_t outLen = ch.sz;
                int rc = libs.lzoDecompressSafe(
                    reinterpret_cast<const uint8_t *>(ch.raw.constData()),
                    static_cast<size_t>(ch.raw.size()),
                    reinterpret_cast<uint8_t *>(out.data()) + off,
                    &outLen, nullptr);
                if (rc != 0 || outLen != ch.sz) return false;
            } else if (ch.codec == 0) {
                std::memcpy(out.data() + off, ch.raw.constData(), ch.sz);
            } else {
                return false;
            }
        }
        return true;
    };

    QByteArray cpio;
    cpio.reserve(28 * 1024 * 1024);
    auto appendCpio = [&](const QByteArray &name, uint32_t ino, uint32_t mode,
                          uint32_t uid, uint32_t gid, uint32_t nlink, uint32_t mtime,
                          const QByteArray &body, uint32_t maj = 0, uint32_t minr = 0) {
        QByteArray n0 = name + '\0';
        char hdr[111];
        std::snprintf(hdr, sizeof(hdr),
                      "070701%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x%08x",
                      ino, mode, uid, gid, nlink, mtime, static_cast<uint32_t>(body.size()),
                      0u, 1u, maj, minr, static_cast<uint32_t>(n0.size()), 0u);
        cpio.append(hdr, 110);
        cpio.append(n0);
        while (cpio.size() % 4 != 0) cpio.append('\0');
        cpio.append(body);
        while (cpio.size() % 4 != 0) cpio.append('\0');
    };

    const QByteArray bwconfBytes(1, '\x02'); // 200 MHz (GDS-1202B)
    const QByteArray sysinfoBytes = buildSysinfoFix();
    bool sawElf = false;

    for (const auto &[path, ino] : paths) {
        const auto &node = inos[ino];
        QByteArray cname = (path == "/") ? QByteArray(".") : path.mid(1);
        QByteArray body;
        uint32_t maj = 0, minr = 0;
        uint32_t ftype = node.mode & 0170000u;
        if (ftype == 0100000u) { // regular file
            refCount[ino]--;
            if (refCount[ino] == 0) {
                if (!readRegFile(ino, body)) {
                    if (errOut) *errOut = QStringLiteral("Fallo extrayendo %1 de UBIFS").arg(QString::fromUtf8(path));
                    return false;
                }
                if (path == "/usr/bin/gds1000b") {
                    if (sha256Hex(body) != QLatin1String(kExpectedElfSha)) {
                        if (errOut) *errOut = QStringLiteral("SHA invalido en /usr/bin/gds1000b");
                        return false;
                    }
                    sawElf = true;
                } else if (path == "/etc/dso.tar") {
                    // Append GDS-1202B identity files so S90dso unpacks them to /home/dso/
                    body = appendFilesToTar(body, {
                        {QByteArray("bwconf"), bwconfBytes},
                        {QByteArray("SYSINFO.FIX"), sysinfoBytes},
                    });
                } else if (path == "/etc/inittab") {
                    // Keep ttyPS0 dedicated to SCPI (/dev/ttyGS0 -> /dev/ttyPS0) without getty contention
                    body.replace("ttyPS0::respawn:/sbin/getty", "#ttyPS0::respawn:/sbin/getty");
                } else if (path == "/etc/init.d/S90dso") {
                    // Mount fast tmpfs on /home/dso (avoids slow CFI02 byte-write sync stall),
                    // install GDS-1202B bwconf + SYSINFO.FIX, unpack unmodified /etc/dso.tar,
                    // and launch unmodified /usr/bin/gds1000b.
                    body =
                        "#!/bin/sh\n"
                        "case \"$1\" in\n"
                        "  start)\n"
                        "    mkdir -p /home/dso /tmp/disk /mnt/usb\n"
                        "    mount -t tmpfs -o size=64m tmpfs /home/dso\n"
                        "    if [ -e /etc/dso.tar ]; then\n"
                        "      tar -xf /etc/dso.tar -C /home/dso && rm -f /etc/dso.tar\n"
                        "    fi\n"
                        "    cp -f /etc/gds1202b/bwconf /home/dso/bwconf\n"
                        "    cp -f /etc/gds1202b/SYSINFO.FIX /home/dso/SYSINFO.FIX\n"
                        "    echo 90000 > /proc/sys/kernel/sched_rt_runtime_us 2>/dev/null || true\n"
                        "    echo 100000 > /proc/sys/kernel/sched_rt_period_us 2>/dev/null || true\n"
                        "    stty -F /dev/ttyPS0 115200 raw -echo -icrnl -onlcr 2>/dev/null || true\n"
                        "    ln -sf /dev/ttyPS0 /dev/ttyGS0\n"
                        "    if [ -e /usr/bin/gds1000b ]; then\n"
                        "      /usr/bin/gds1000b >/tmp/gds.log 2>&1 &\n"
                        "    fi\n"
                        "    ;;\n"
                        "  stop)\n"
                        "    killall gds1000b 2>/dev/null\n"
                        "    umount /home/dso 2>/dev/null\n"
                        "    ;;\n"
                        "esac\n"
                        "exit 0\n";
                }
            }
        } else if (ftype == 0120000u) { // symlink
            body = node.inlineData;
        } else if (ftype == 0020000u) { // char device (/dev/console)
            uint32_t dev = (node.inlineData.size() >= 4)
                ? rdLe32(reinterpret_cast<const uint8_t *>(node.inlineData.constData()))
                : (node.inlineData.size() >= 2
                    ? rdLe16(reinterpret_cast<const uint8_t *>(node.inlineData.constData()))
                    : 0u);
            maj = (dev >> 8) & 0xfffu;
            minr = (dev & 0xffu) | ((dev >> 12) & 0xfff00u);
        }
        appendCpio(cname, ino, node.mode, node.uid, node.gid, node.nlink,
                   static_cast<uint32_t>(node.mtime), body, maj, minr);
    }

    if (!sawElf) {
        if (errOut) *errOut = QStringLiteral("No se encontro /usr/bin/gds1000b en UBIFS");
        return false;
    }

    // Add clean overlay files: /etc/gds1202b/{bwconf,SYSINFO.FIX} and /etc/init.d/S89gds_vm
    const QByteArray s89Script =
        "#!/bin/sh\n"
        "# Bind Zynq UART1 (/dev/ttyPS0) as /dev/ttyGS0 for clean SCPI channel\n"
        "case \"$1\" in\n"
        "  start)\n"
        "    ln -sf /dev/ttyPS0 /dev/ttyGS0\n"
        "    ;;\n"
        "esac\n"
        "exit 0\n";

    appendCpio("etc/gds1202b", 900001, 0040755, 0, 0, 2, 0, {});
    appendCpio("etc/gds1202b/bwconf", 900002, 0100644, 0, 0, 1, 0, bwconfBytes);
    appendCpio("etc/gds1202b/SYSINFO.FIX", 900003, 0100644, 0, 0, 1, 0, sysinfoBytes);
    appendCpio("etc/init.d/S89gds_vm", 900004, 0100755, 0, 0, 1, 0, s89Script);
    appendCpio("TRAILER!!!", 0, 0, 0, 0, 1, 0, {});
    while (cpio.size() % 512 != 0) cpio.append('\0');

    QByteArray gz;
    if (!libs.gzipCompress(cpio, gz, 4)) {
        if (errOut) *errOut = QStringLiteral("Fallo comprimiendo ephemeral.cpio.gz");
        return false;
    }
    QFile out(destPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errOut) *errOut = QStringLiteral("No se pudo escribir %1").arg(destPath);
        return false;
    }
    out.write(gz);
    out.close();
    return true;
}

/* Load control -> raw/encoder mapping from keymap.json */
struct ControlSpec {
    QString kind; // "button", "knob_push", "encoder"
    int raw = -1;
    int encId = -1;
    int posDir = 1; // direction for delta > 0
    int negDir = 0; // direction for delta < 0
    int pushRaw = -1;
};

static std::unordered_map<std::string, ControlSpec> loadKeymap(const QString &keymapPath) {
    std::unordered_map<std::string, ControlSpec> m;
    QFile f(keymapPath);
    if (f.open(QIODevice::ReadOnly)) {
        const auto doc = QJsonDocument::fromJson(f.readAll());
        for (const auto &v : doc.object().value("controls").toArray()) {
            const auto o = v.toObject();
            const QString id = o.value("id").toString();
            if (id.isEmpty()) continue;
            ControlSpec sp;
            sp.kind = o.value("kind").toString();
            sp.raw = o.value("raw").toInt(-1);
            sp.encId = o.value("enc_id").toInt(-1);
            sp.pushRaw = o.value("push_raw").toInt(-1);
            if (o.contains("finer_dir")) {
                sp.posDir = o.value("finer_dir").toInt(1);
                sp.negDir = o.value("coarser_dir").toInt(0);
            } else {
                sp.posDir = o.value("cw_dir").toInt(1);
                sp.negDir = o.value("ccw_dir").toInt(0);
            }
            m[id.toUpper().toStdString()] = sp;
        }
    }
    // Canonical aliases for backward compatibility with 3D GLB/PanelAreas IDs
    auto aliasBtn = [&](const char *dst, const char *src) {
        if (m.count(src) && !m.count(dst)) m[dst] = m[src];
    };
    aliasBtn("GDS_BTN_FFT", "GDS_BTN_APP");
    aliasBtn("GDS_BTN_TRIG_SLOPE", "GDS_BTN_TRIG_MENU");
    aliasBtn("GDS_SK_COUPLING", "GDS_SK_F1");
    aliasBtn("GDS_SK_FFT", "GDS_SK_F2");
    aliasBtn("GDS_SK_INVERT", "GDS_SK_F3");
    aliasBtn("GDS_SK_BWLIMIT", "GDS_SK_F4");
    aliasBtn("GDS_SK_PROBE", "GDS_SK_F7");
    // Fallback essential mappings if keymap.json not found
    auto ensureBtn = [&](const char *id, int raw) {
        if (!m.count(id)) m[id] = ControlSpec{QStringLiteral("button"), raw, -1, 1, 0, -1};
    };
    auto ensureEnc = [&](const char *id, int encId, int pushRaw) {
        if (!m.count(id)) m[id] = ControlSpec{QStringLiteral("encoder"), -1, encId, 1, 0, pushRaw};
    };
    ensureBtn("GDS_BTN_DEFAULT", 24);
    ensureBtn("GDS_BTN_CH1", 45);
    ensureBtn("GDS_BTN_CH2", 53);
    ensureBtn("GDS_BTN_RUNSTOP", 23);
    ensureBtn("GDS_BTN_SINGLE", 22);
    ensureBtn("GDS_BTN_AUTOSET", 21);
    ensureBtn("GDS_BTN_MEASURE", 17);
    ensureBtn("GDS_BTN_CURSOR", 18);
    ensureBtn("GDS_BTN_APP", 19);
    ensureBtn("GDS_BTN_ACQUIRE", 20);
    ensureBtn("GDS_BTN_DISPLAY", 33);
    ensureBtn("GDS_BTN_HELP", 34);
    ensureBtn("GDS_BTN_SAVE_RECALL", 35);
    ensureBtn("GDS_BTN_UTILITY", 36);
    ensureBtn("GDS_BTN_ZOOM", 37);
    ensureBtn("GDS_BTN_TRIG_MENU", 39);
    ensureBtn("GDS_BTN_TRIG_50", 40);
    ensureBtn("GDS_BTN_MATH", 46);
    ensureBtn("GDS_BTN_REF", 47);
    ensureBtn("GDS_BTN_BUS", 48);
    ensureBtn("GDS_BTN_MENU_OFF", 9);
    ensureEnc("GDS_KNOB_VARIABLE", 1, -1);
    ensureEnc("GDS_KNOB_HPOS", 2, 68);
    ensureEnc("GDS_KNOB_SDIV", 3, -1);
    ensureEnc("GDS_KNOB_TRIG", 4, 71);
    ensureEnc("GDS_KNOB_VPOS1", 5, 50);
    ensureEnc("GDS_KNOB_VPOS2", 6, 52);
    ensureEnc("GDS_KNOB_CH1_VDIV", 9, -1);
    ensureEnc("GDS_KNOB_CH2_VDIV", 10, -1);
    return m;
}

class GdsBridgeDaemon : public lab::firmware::IFirmwareRunner {
public:
    struct Config {
        QString host = QStringLiteral("127.0.0.1");
        quint16 port = 18430;
        bool watchStdin = false;
        QString qemuExe;
        QString firmwareZip;
        QString runtimeDir;
        QString keymapPath;
    };

    explicit GdsBridgeDaemon(const Config &cfg, QObject *parent = nullptr)
        : lab::firmware::IFirmwareRunner(parent), m_cfg(cfg) {}

    ~GdsBridgeDaemon() override { shutdown(); }

    QString profileId() const override { return QStringLiteral("gds1202b"); }
    QSize lcdSize() const override { return QSize(kFbW, kFbH); }
    bool isVmReady() const override { return m_vmReady; }
    void shutdown() override { stopAll(); }
    QJsonObject statusJson() override {
        QJsonObject resp;
        resp["profile"] = QStringLiteral("gds1202b");
        resp["ready"] = m_vmReady;
        resp["vm_ready"] = m_vmReady;
        resp["w"] = kFbW;
        resp["h"] = kFbH;
        resp["shm_name"] = m_shm.name();
        resp["frame_transport"] = QStringLiteral("win32-shm");
        resp["idn"] = m_idn;
        return resp;
    }

    bool start(QString *errOut) override {
        m_keymap = loadKeymap(m_cfg.keymapPath);

        // 1. Prepare runtime images (cached by SHA-256)
        if (!prepareRuntimeImages(errOut)) {
            return false;
        }

        // 2. Bind client TCP server FIRST so caller gets GDS_BRIDGE_LISTENING immediately
        if (!m_server.listen(QHostAddress::LocalHost, m_cfg.port)) {
            if (errOut) *errOut = QStringLiteral("No se pudo abrir 127.0.0.1:%1: %2")
                                      .arg(m_cfg.port).arg(m_server.errorString());
            return false;
        }
        m_listenPort = m_server.serverPort();
        connect(&m_server, &QTcpServer::newConnection, this, &GdsBridgeDaemon::onNewClient);

        // 3. Allocate shared memory + internal QEMU ports
        m_ctlPort = pickFreeLoopbackPort();
        m_scpiPort = pickFreeLoopbackPort();
        if (m_ctlPort == 0 || m_scpiPort == 0) {
            if (errOut) *errOut = QStringLiteral("No se pudieron asignar puertos loopback internos");
            return false;
        }

        m_shmName = QStringLiteral("Local\\gds1000b_fb_%1_%2")
                        .arg(QCoreApplication::applicationPid())
                        .arg(m_listenPort);
        if (!m_shm.create(m_shmName, kFbW, kFbH)) {
            if (errOut) *errOut = QStringLiteral("Win32ShmFramebuffer::create fallo para %1").arg(m_shmName);
            return false;
        }
        m_job.init();

        // 4. Launch native Windows qemu-system-arm.exe
        if (!launchQemu(errOut)) {
            return false;
        }

        // 5. Announce listening port to parent (FirmwareBridgeClient watches stdout!)
        std::fprintf(stdout, "GDS_BRIDGE_LISTENING 127.0.0.1:%u\n", static_cast<unsigned>(m_listenPort));
        std::fprintf(stdout, "FIRMWARE_BRIDGE_LISTENING gds1202b 127.0.0.1:%u\n",
                     static_cast<unsigned>(m_listenPort));
        std::fflush(stdout);

        // 6. Start readiness probe timer
        m_bootTimer.start();
        m_probeTimer.setInterval(250);
        connect(&m_probeTimer, &QTimer::timeout, this, &GdsBridgeDaemon::probeVmReady);
        m_probeTimer.start();

        if (m_cfg.watchStdin) {
            m_stdinWatcher = new StdinWatcher(this);
            connect(m_stdinWatcher, &QThread::finished, this, [this]() {
                stopAll();
                QCoreApplication::quit();
            });
            m_stdinWatcher->start();
        }
        return true;
    }

    void stopAll() {
        m_probeTimer.stop();
        m_server.close();
        for (QTcpSocket *c : m_clients) {
            c->disconnect(this);
            c->abort();
            c->deleteLater();
        }
        m_clients.clear();
        m_ctl.close();
        m_scpi.close();

        if (m_qemu) {
            if (m_qemu->state() != QProcess::NotRunning) {
                m_qemu->terminate();
                if (!m_qemu->waitForFinished(1200)) {
                    m_qemu->kill();
                    m_qemu->waitForFinished(1000);
                }
            }
            delete m_qemu;
            m_qemu = nullptr;
        }
        m_job.close();
        m_shm.destroy();
    }

private:
    bool prepareRuntimeImages(QString *errOut) {
        QDir rdir(m_cfg.runtimeDir);
        if (!rdir.exists() && !rdir.mkpath(QStringLiteral("."))) {
            if (errOut) *errOut = QStringLiteral("No se pudo crear directorio runtime: %1").arg(m_cfg.runtimeDir);
            return false;
        }

        m_kernelPath = rdir.filePath(QStringLiteral("kernel.uImage"));
        m_dtbPath    = rdir.filePath(QStringLiteral("virtual-nor.dtb"));
        m_cpioPath   = rdir.filePath(QStringLiteral("ephemeral.cpio.gz"));
        m_blankPath  = rdir.filePath(QStringLiteral("blank-user.raw"));
        m_uartLog    = rdir.filePath(QStringLiteral("uart.log"));
        const QString stampPath = rdir.filePath(QStringLiteral("cache_stamp.json"));

        // Check valid cache
        if (QFileInfo::exists(m_kernelPath) && QFileInfo::exists(m_dtbPath) &&
            QFileInfo::exists(m_cpioPath) && QFileInfo::exists(m_blankPath) &&
            QFileInfo::exists(stampPath)) {
            QFile sf(stampPath);
            if (sf.open(QIODevice::ReadOnly)) {
                const auto st = QJsonDocument::fromJson(sf.readAll()).object();
                if (st.value("version").toString() == QLatin1String(kCacheStampVersion) &&
                    st.value("zip_sha").toString() == QLatin1String(kExpectedZipSha) &&
                    QFileInfo(m_blankPath).size() == 64LL * 1024LL * 1024LL) {
                    return true;
                }
            }
        }

        // Load zlib1.dll, liblzo2-2.dll, libfdt-1.dll from qemu directory
        RuntimeLibs libs;
        const QString dllDir = QFileInfo(m_cfg.qemuExe).absolutePath();
        if (!libs.loadFrom(dllDir, errOut)) {
            return false;
        }

        // Read & verify official ZIP
        QFile zf(m_cfg.firmwareZip);
        if (!zf.open(QIODevice::ReadOnly)) {
            if (errOut) *errOut = QStringLiteral("No se pudo abrir firmware ZIP: %1").arg(m_cfg.firmwareZip);
            return false;
        }
        const QByteArray zipBytes = zf.readAll();
        zf.close();
        if (sha256Hex(zipBytes) != QLatin1String(kExpectedZipSha)) {
            if (errOut) *errOut = QStringLiteral("SHA-256 invalido para %1").arg(m_cfg.firmwareZip);
            return false;
        }

        QByteArray upgBytes;
        if (!extractZipMember(zipBytes, QByteArray("gds1000b_V1.32.upg"), libs, upgBytes, errOut)) {
            return false;
        }
        if (sha256Hex(upgBytes) != QLatin1String(kExpectedUpgSha)) {
            if (errOut) *errOut = QStringLiteral("SHA-256 invalido para gds1000b_V1.32.upg");
            return false;
        }

        // Extract kernel.uImage
        const QByteArray kernel = upgBytes.mid(kKernelOffset, kKernelSize);
        if (sha256Hex(kernel) != QLatin1String(kExpectedKernelSha)) {
            if (errOut) *errOut = QStringLiteral("SHA-256 invalido para kernel.uImage");
            return false;
        }
        {
            QFile kf(m_kernelPath);
            if (!kf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                if (errOut) *errOut = QStringLiteral("No se pudo escribir kernel.uImage");
                return false;
            }
            kf.write(kernel);
        }

        // Build virtual-nor.dtb
        const QByteArray origDtb = upgBytes.mid(kDtbOffset, kDtbSize);
        if (sha256Hex(origDtb) != QLatin1String(kExpectedDtbSha)) {
            if (errOut) *errOut = QStringLiteral("SHA-256 invalido para original-board.dtb");
            return false;
        }
        QByteArray virtDtb;
        if (!buildVirtualNorDtb(origDtb, libs, virtDtb, errOut)) {
            return false;
        }
        {
            QFile df(m_dtbPath);
            if (!df.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                if (errOut) *errOut = QStringLiteral("No se pudo escribir virtual-nor.dtb");
                return false;
            }
            df.write(virtDtb);
        }

        // Pack ephemeral.cpio.gz
        if (!buildEphemeralInitramfs(upgBytes, libs, m_cpioPath, errOut)) {
            return false;
        }

        // Generate blank-user.raw (64 MiB)
        if (!generateBlankUserUbi(m_blankPath, errOut)) {
            return false;
        }

        // Write cache stamp
        QJsonObject stamp;
        stamp["version"] = QString::fromLatin1(kCacheStampVersion);
        stamp["zip_sha"] = QString::fromLatin1(kExpectedZipSha);
        stamp["upg_sha"] = QString::fromLatin1(kExpectedUpgSha);
        stamp["cpio_size"] = static_cast<qint64>(QFileInfo(m_cpioPath).size());
        QFile sf(stampPath);
        if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            sf.write(QJsonDocument(stamp).toJson(QJsonDocument::Indented));
        }
        return true;
    }

    bool launchQemu(QString *errOut) {
        const qint64 cpioSz = QFileInfo(m_cpioPath).size();
        const QString appendStr = QStringLiteral(
            "console=ttyPS0,115200n8 ro earlyprintk mem=124M "
            "rootfstype=ramfs ubi.mtd=0,2048 initrd=0x04000000,%1 loglevel=6")
            .arg(cpioSz);

        // Pass pure-ASCII filenames relative to working directory (m_cfg.runtimeDir) so
        // QEMU's MinGW/GLib argv parser works even when the portable path contains non-ASCII
        // characters (e.g. "Electrónica", accented user names) or spaces/commas.
        QStringList args{
            QStringLiteral("-M"), QStringLiteral("xilinx-zynq-gds1000b"),
            QStringLiteral("-accel"), QStringLiteral("tcg,thread=single"),
            QStringLiteral("-m"), QStringLiteral("256M"),
            QStringLiteral("-smp"), QStringLiteral("1"),
            QStringLiteral("-nodefaults"), QStringLiteral("-no-user-config"),
            QStringLiteral("-display"), QStringLiteral("none"),
            QStringLiteral("-monitor"), QStringLiteral("none"),
            QStringLiteral("-nic"), QStringLiteral("none"),
            QStringLiteral("-no-reboot"),
            QStringLiteral("-chardev"),
            QStringLiteral("socket,id=gdsctl,host=127.0.0.1,port=%1,server=on,wait=off").arg(m_ctlPort),
            QStringLiteral("-serial"), QStringLiteral("null"),
            QStringLiteral("-serial"),
            QStringLiteral("tcp:127.0.0.1:%1,server=on,wait=off").arg(m_scpiPort),
            QStringLiteral("-kernel"), QStringLiteral("kernel.uImage"),
            QStringLiteral("-dtb"), QStringLiteral("virtual-nor.dtb"),
            QStringLiteral("-device"),
            QStringLiteral("loader,file=ephemeral.cpio.gz,addr=0x04000000,force-raw=on"),
            QStringLiteral("-device"),
            QStringLiteral("loader,file=blank-user.raw,addr=0xe2000000,force-raw=on"),
            QStringLiteral("-append"), appendStr,
        };

        m_qemu = new QProcess(this);
        m_qemu->setWorkingDirectory(m_cfg.runtimeDir);
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        const QString qemuDir = QFileInfo(m_cfg.qemuExe).absolutePath();
        env.insert(QStringLiteral("PATH"), qemuDir + QStringLiteral(";") + env.value(QStringLiteral("PATH")));
        m_qemu->setProcessEnvironment(env);
        const QString qErrPath = QDir(m_cfg.runtimeDir).filePath(QStringLiteral("qemu_stderr.log"));
        m_qemu->setStandardErrorFile(qErrPath);
        connect(m_qemu, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, [this, qErrPath](int code, QProcess::ExitStatus) {
            QString tail;
            QFile ef(qErrPath);
            if (ef.open(QIODevice::ReadOnly)) {
                tail = QString::fromUtf8(ef.readAll().right(512)).trimmed();
            }
            m_vmError = QStringLiteral("qemu-system-arm.exe finalizo inesperadamente (codigo %1)%2")
                            .arg(code)
                            .arg(tail.isEmpty() ? QString() : (QStringLiteral(": ") + tail));
            m_vmReady = false;
            std::fprintf(stderr, "[gds_bridge_daemon] %s\n", m_vmError.toUtf8().constData());
            std::fflush(stderr);
        });

        m_qemu->start(m_cfg.qemuExe, args);
        if (!m_qemu->waitForStarted(5000)) {
            if (errOut) *errOut = QStringLiteral("No se pudo iniciar %1: %2").arg(m_cfg.qemuExe, m_qemu->errorString());
            return false;
        }
        if (m_qemu->processId() > 0) {
            m_job.assignPid(m_qemu->processId());
        }
        return true;
    }

    QByteArray ctlCommand(const QByteArray &cmd, int timeoutMs = 1500) {
        if (!m_ctl.isConnected()) {
            if (!m_ctl.connectTo(m_ctlPort, 500)) return {};
            QByteArray ack;
            m_ctl.sendRaw("SHM " + m_shmName.toLatin1() + "\n");
            m_ctl.readLine(ack, 500);
        }
        m_ctl.drain();
        if (!m_ctl.sendRaw(cmd.endsWith('\n') ? cmd : (cmd + "\n"), timeoutMs)) {
            m_ctl.close();
            return {};
        }
        QByteArray line;
        if (!m_ctl.readLine(line, timeoutMs)) {
            m_ctl.drain();
            return {};
        }
        return line;
    }

    bool scpiCommand(const QString &cmd, QString &replyOut, QString &errOut, int timeoutMs = 6000) {
        if (!m_scpi.isConnected()) {
            if (!m_scpi.connectTo(m_scpiPort, 500)) {
                errOut = QStringLiteral("Canal SCPI no conectado");
                return false;
            }
        }
        const QString trimmed = cmd.trimmed();
        const QString upper = trimmed.toUpper();
        const bool isRst = (upper == QLatin1String("*RST"));
        if (isRst) {
            if (m_ctl.isConnected()) {
                ctlCommand("KEYCLEAR", 300);
            }
            invalidateSyncCache();
        } else if (upper.startsWith(QLatin1String(":CHAN")) || upper.startsWith(QLatin1String(":TIM"))) {
            invalidateSyncCache();
        }
        m_scpi.drain();
        const bool isQuery = trimmed.contains('?');
        QByteArray wire = trimmed.toUtf8() + "\n";
        if (!m_scpi.sendRaw(wire, 1000)) {
            m_scpi.close();
            errOut = QStringLiteral("Fallo enviando comando SCPI");
            return false;
        }
        if (!isQuery) {
            // Heavy reconfiguration setters (*RST, :CHAN*:SCAL, :TIM:SCAL, :CHAN*:DISP, :ACQ:MOD)
            // can keep gds1000b busy for 0.1-5s. Synchronize with a 5-byte *IDN? barrier so the
            // next SCPI command never overflows the UART RX FIFO or shifts subsequent replies.
            const bool needsBarrier = isRst ||
                upper.contains(QLatin1String(":SCAL ")) ||
                upper.contains(QLatin1String(":DISP ")) ||
                upper.startsWith(QLatin1String(":ACQ:MOD"));
            if (needsBarrier) {
                scpiBarrier(9000);
            } else {
                QThread::msleep(15);
            }
            replyOut.clear();
            return true;
        }
        QByteArray line;
        if (!m_scpi.readLine(line, timeoutMs)) {
            m_scpi.drainQuiet(250);
            errOut = QStringLiteral("Timeout esperando respuesta SCPI");
            return false;
        }
        replyOut = QString::fromUtf8(line).trimmed();
        return true;
    }

    void scpiBarrier(int timeoutMs = 9000) {
        if (!m_scpi.isConnected()) return;
        m_scpi.sendRaw("*IDN?\n", 1000);
        QByteArray dummy;
        if (!m_scpi.readLine(dummy, timeoutMs)) {
            m_scpi.drainQuiet(250);
        }
    }

    void invalidateSyncCache() {
        m_syncValid = false;
        m_lastSyncCh1.clear();
        m_lastSyncCh2.clear();
        m_lastSyncTim.clear();
        m_lastSyncCh2On = -1;
    }

    void probeVmReady() {
        if (m_vmReady || !m_vmError.isEmpty()) {
            m_probeTimer.stop();
            return;
        }
        if (!m_qemu || m_qemu->state() == QProcess::NotRunning) {
            return;
        }
        if (!m_ctl.isConnected()) {
            if (m_ctl.connectTo(m_ctlPort, 200)) {
                QByteArray ack;
                m_ctl.sendRaw("SHM " + m_shmName.toLatin1() + "\n");
                m_ctl.readLine(ack, 300);
            }
        }
        if (!m_scpi.isConnected()) {
            m_scpi.connectTo(m_scpiPort, 200);
        } else {
            // Capture boot console output from ttyPS0 into uart.log until firmware is ready
            QByteArray bootChunk = m_scpi.readAvailable();
            if (!bootChunk.isEmpty()) {
                QFile uf(m_uartLog);
                if (uf.open(QIODevice::WriteOnly | QIODevice::Append)) {
                    uf.write(bootChunk);
                }
            }
        }
        if (!m_ctl.isConnected()) return;

        const QByteArray stRaw = ctlCommand("STATUS", 400);
        const auto stDoc = QJsonDocument::fromJson(stRaw);
        if (stDoc.isObject()) {
            m_qemuStatus = stDoc.object();
        }
        const int lcdcEn = m_qemuStatus.value("lcdc_enable").toInt(0);
        // Wait until gds1000b enables layers 0+1 (lcdc_enable >= 3) AND answers *IDN?
        if (lcdcEn >= 3 && m_scpi.isConnected()) {
            QString idn, err;
            if (scpiCommand(QStringLiteral("*IDN?"), idn, err, 600) && idn.contains(QStringLiteral("GDS-"))) {
                m_idn = idn;
                m_vmReady = true;
                m_probeTimer.stop();
                std::fprintf(stderr, "[gds_bridge_daemon] VM READY in %lld ms: %s\n",
                             static_cast<long long>(m_bootTimer.elapsed()),
                             idn.toUtf8().constData());
                std::fflush(stderr);
            }
        }
    }

    void onNewClient() {
        while (m_server.hasPendingConnections()) {
            QTcpSocket *sock = m_server.nextPendingConnection();
            sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
            m_clients.push_back(sock);
            m_clientRx[sock] = QByteArray{};
            connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { onClientData(sock); });
            connect(sock, &QTcpSocket::disconnected, this, [this, sock]() {
                m_clientRx.erase(sock);
                m_clients.erase(std::remove(m_clients.begin(), m_clients.end(), sock), m_clients.end());
                sock->deleteLater();
            });
        }
    }

    void sendJsonLine(QTcpSocket *sock, const QJsonObject &obj) {
        QByteArray out = QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n";
        sock->write(out);
        sock->flush();
    }

    void onClientData(QTcpSocket *sock) {
        auto &buf = m_clientRx[sock];
        buf.append(sock->readAll());
        int nl = -1;
        while ((nl = buf.indexOf('\n')) >= 0) {
            const QByteArray line = buf.left(nl).trimmed();
            buf.remove(0, nl + 1);
            if (!line.isEmpty()) {
                handleClientCommand(sock, line);
            }
        }
    }

    void handleClientCommand(QTcpSocket *sock, const QByteArray &rawLine) {
        const QString line = QString::fromUtf8(rawLine).trimmed();
        // Bus v2 dual-framed JSON envelope support (preserves 100% legacy GDS verbs below)
        if (line.startsWith(QLatin1Char('{'))) {
            QJsonParseError pe{};
            const QJsonDocument doc = QJsonDocument::fromJson(rawLine, &pe);
            if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
                sendJsonLine(sock, {{"ok", false}, {"error", "invalid_json_envelope"}});
                return;
            }
            const QJsonObject req = doc.object();
            const QString jcmd = req.value("cmd").toString().trimmed().toLower();
            if (jcmd == QLatin1String("status") || jcmd == QLatin1String("ping")) {
                handleClientCommand(sock, "STATUS");
                return;
            }
            if (jcmd == QLatin1String("render") || jcmd == QLatin1String("frame")) {
                handleClientCommand(sock, "RENDER");
                return;
            }
            if (jcmd == QLatin1String("command") || jcmd == QLatin1String("scpi")) {
                const QString sc = req.value("command").toString(req.value("scpi").toString());
                handleClientCommand(sock, QByteArray("SCPI ") + sc.toUtf8());
                return;
            }
            if (jcmd == QLatin1String("control") || jcmd == QLatin1String("press")) {
                const QString ctrl = req.value("control").toString(req.value("button").toString());
                const int delta = req.value("delta").toInt(0);
                if (delta != 0) handleClientCommand(sock, QByteArray("KNOB ") + ctrl.toUtf8() + " " + QByteArray::number(delta));
                else if (req.value("push").toBool(false)) handleClientCommand(sock, QByteArray("KNOBPUSH ") + ctrl.toUtf8());
                else handleClientCommand(sock, QByteArray("BTN ") + ctrl.toUtf8());
                return;
            }
            if (jcmd == QLatin1String("stimulus")) {
                const QString kind = req.value("kind").toString().toLower();
                if (kind == QLatin1String("screen")) {
                    const int ch = req.value("channel").toInt(0);
                    const double f = req.value("freq_hz").toDouble(1000.0);
                    const QString hex = req.value("samples_hex").toString();
                    handleClientCommand(sock, QByteArray("SCREEN ") + QByteArray::number(ch) + " " +
                                              QByteArray::number(f, 'f', 3) + " " + hex.toUtf8());
                    return;
                }
                sendJsonLine(sock, {{"ok", true}, {"profile", "gds1202b"}, {"kind", kind}});
                return;
            }
            if (jcmd == QLatin1String("actuators")) {
                sendJsonLine(sock, {{"ok", true}, {"profile", "gds1202b"},
                                    {"ch_disp_mask", m_qemuStatus.value("ch_disp_mask").toInt(1)},
                                    {"led", m_qemuStatus.value("led").toInt(0)}});
                return;
            }
            if (jcmd == QLatin1String("quit") || jcmd == QLatin1String("shutdown")) {
                handleClientCommand(sock, "QUIT");
                return;
            }
            sendJsonLine(sock, {{"ok", false}, {"error", "unknown_bus_v2_cmd"}, {"cmd", jcmd}});
            return;
        }
        const int sp = line.indexOf(' ');
        const QString verb = (sp < 0 ? line : line.left(sp)).toUpper();
        const QString rest = (sp < 0 ? QString() : line.mid(sp + 1).trimmed());

        if (verb == QLatin1String("STATUS")) {
            if (m_ctl.isConnected()) {
                const auto doc = QJsonDocument::fromJson(ctlCommand("STATUS", 1200));
                if (doc.isObject() && !doc.object().isEmpty()) m_qemuStatus = doc.object();
            }
            QJsonObject resp;
            resp["profile"] = QStringLiteral("gds1202b");
            resp["ready"] = m_vmReady;
            resp["vm_ready"] = m_vmReady;
            resp["w"] = kFbW;
            resp["h"] = kFbH;
            resp["frame_transport"] = QStringLiteral("win32-shm");
            resp["fps"] = 60.0;
            resp["backend"] = QStringLiteral("native-windows-qemu");
            resp["fpga1_ver"] = m_qemuStatus.value("fpga1_ver").toInt(43);
            resp["fpga2_ver"] = m_qemuStatus.value("fpga2_ver").toInt(12);
            resp["lcdc_enable"] = m_qemuStatus.value("lcdc_enable").toInt(0);
            resp["ch_disp_mask"] = m_qemuStatus.value("ch_disp_mask").toInt(1);
            resp["dma_count"] = m_qemuStatus.value("dma_count").toInteger(0);
            resp["led"] = m_qemuStatus.value("led").toInt(0);
            resp["shm_name"] = m_shmName;
            resp["idn"] = m_idn;
            resp["uptime_ms"] = static_cast<qint64>(m_bootTimer.elapsed());
            if (!m_vmError.isEmpty()) resp["error"] = m_vmError;
            sendJsonLine(sock, resp);
            return;
        }

        if (verb == QLatin1String("RENDER") || verb == QLatin1String("FRAME_SHM")) {
            QByteArray replySeq;
            if (!m_lastFrameTimer.isValid() || m_lastFrameTimer.elapsed() >= 16) {
                replySeq = ctlCommand("FRAME", 1000);
                m_lastFrameTimer.restart();
                const int spSeq = replySeq.indexOf(' ');
                if (spSeq > 0) {
                    m_lastFrameSeq = replySeq.mid(spSeq + 1).trimmed().toULongLong();
                } else {
                    ++m_lastFrameSeq;
                }
            }
            sendJsonLine(sock, {
                {"ok", m_shm.isValid()},
                {"w", kFbW},
                {"h", kFbH},
                {"bytes", static_cast<qint64>(kFbBytes)},
                {"seq", static_cast<qint64>(m_lastFrameSeq)},
                {"shm_name", m_shmName},
            });
            return;
        }

        if (verb == QLatin1String("FRAME")) {
            if (!m_lastFrameTimer.isValid() || m_lastFrameTimer.elapsed() >= 16) {
                const QByteArray replySeq = ctlCommand("FRAME", 1000);
                m_lastFrameTimer.restart();
                const int spSeq = replySeq.indexOf(' ');
                if (spSeq > 0) {
                    m_lastFrameSeq = replySeq.mid(spSeq + 1).trimmed().toULongLong();
                } else {
                    ++m_lastFrameSeq;
                }
            }
            char hdr[16];
            std::memcpy(hdr, "GDSF", 4);
            wrLe32(hdr + 4, static_cast<uint32_t>(kFbW));
            wrLe32(hdr + 8, static_cast<uint32_t>(kFbH));
            wrLe32(hdr + 12, kFbBytes);
            sock->write(hdr, 16);
            if (m_shm.data()) {
                sock->write(reinterpret_cast<const char *>(m_shm.data()), static_cast<qint64>(kFbBytes));
            } else {
                sock->write(QByteArray(static_cast<qsizetype>(kFbBytes), '\0'));
            }
            sock->flush();
            return;
        }

        if (verb == QLatin1String("BTN")) {
            int raw = -1;
            bool okNum = false;
            int asNum = rest.toInt(&okNum, 0);
            if (okNum && asNum >= 0 && asNum < 128) {
                raw = asNum;
            } else {
                auto it = m_keymap.find(rest.toUpper().toStdString());
                if (it != m_keymap.end()) raw = it->second.raw;
            }
            if (raw < 0) {
                sendJsonLine(sock, {{"ok", false}, {"error", "unknown_button"}, {"control", rest}});
                return;
            }
            const QByteArray r = ctlCommand(QByteArray("KEY ") + QByteArray::number(raw));
            sendJsonLine(sock, {{"ok", r.startsWith("OK")}, {"control", rest}, {"raw", raw}});
            return;
        }

        if (verb == QLatin1String("KNOBPUSH")) {
            int raw = -1;
            auto it = m_keymap.find(rest.toUpper().toStdString());
            if (it != m_keymap.end()) {
                raw = (it->second.pushRaw >= 0) ? it->second.pushRaw : it->second.raw;
            }
            if (raw < 0) {
                sendJsonLine(sock, {{"ok", false}, {"error", "no_push_raw"}, {"control", rest}});
                return;
            }
            const QByteArray r = ctlCommand(QByteArray("KEY ") + QByteArray::number(raw));
            sendJsonLine(sock, {{"ok", r.startsWith("OK")}, {"control", rest}, {"raw", raw}});
            return;
        }

        if (verb == QLatin1String("KNOB")) {
            const QStringList parts = rest.split(' ', Qt::SkipEmptyParts);
            if (parts.size() < 2) {
                sendJsonLine(sock, {{"ok", false}, {"error", "bad_knob_args"}});
                return;
            }
            const QString ctrl = parts[0];
            const int delta = parts[1].toInt();
            if (delta == 0) {
                sendJsonLine(sock, {{"ok", true}, {"control", ctrl}, {"delta", 0}});
                return;
            }
            auto it = m_keymap.find(ctrl.toUpper().toStdString());
            if (it == m_keymap.end() || it->second.encId < 0) {
                sendJsonLine(sock, {{"ok", false}, {"error", "unknown_knob"}, {"control", ctrl}});
                return;
            }
            const int dir = (delta > 0) ? it->second.posDir : it->second.negDir;
            const int steps = std::clamp(std::abs(delta), 1, 32);
            const QByteArray cmd = QByteArray("ENC ") + QByteArray::number(it->second.encId) + " "
                                 + QByteArray::number(dir) + " " + QByteArray::number(steps);
            const QByteArray r = ctlCommand(cmd);
            sendJsonLine(sock, {{"ok", r.startsWith("OK")}, {"control", ctrl},
                                {"enc_id", it->second.encId}, {"dir", dir}, {"steps", steps}});
            return;
        }

        if (verb == QLatin1String("SCPI")) {
            QString reply, err;
            bool ok = scpiCommand(rest, reply, err, 5500);
            QJsonObject o{{"ok", ok}, {"reply", reply}};
            if (!ok) o["error"] = err;
            sendJsonLine(sock, o);
            return;
        }

        if (verb == QLatin1String("SYNC")) {
            const QStringList p = rest.split(' ', Qt::SkipEmptyParts);
            if (p.size() >= 4 && m_vmReady) {
                const int ch2On = (p[3] == QLatin1String("1")) ? 1 : 0;
                auto syncField = [&](const QString &c) {
                    if (!m_scpi.isConnected() && !m_scpi.connectTo(m_scpiPort, 500)) return;
                    m_scpi.drain();
                    m_scpi.sendRaw(c.toUtf8() + "\n", 1000);
                    scpiBarrier(9000);
                };
                if (!m_syncValid || m_lastSyncCh1 != p[0]) {
                    syncField(QStringLiteral(":CHAN1:SCAL %1").arg(p[0]));
                    m_lastSyncCh1 = p[0];
                }
                if (!m_syncValid || m_lastSyncCh2 != p[1]) {
                    syncField(QStringLiteral(":CHAN2:SCAL %1").arg(p[1]));
                    m_lastSyncCh2 = p[1];
                }
                if (!m_syncValid || m_lastSyncTim != p[2]) {
                    syncField(QStringLiteral(":TIM:SCAL %1").arg(p[2]));
                    m_lastSyncTim = p[2];
                }
                if (!m_syncValid || m_lastSyncCh2On != ch2On) {
                    syncField(QStringLiteral(":CHAN2:DISP %1").arg(ch2On ? "ON" : "OFF"));
                    m_lastSyncCh2On = ch2On;
                }
                m_syncValid = true;
            }
            sendJsonLine(sock, {{"ok", true}});
            return;
        }

        if (verb == QLatin1String("SCREEN") || verb == QLatin1String("SAMPLES")) {
            const QByteArray r = ctlCommand(QByteArray("SCREEN ") + rest.toUtf8(), 1000);
            sendJsonLine(sock, {{"ok", r.startsWith("OK")}});
            return;
        }

        if (verb == QLatin1String("ADCMODE") || verb == QLatin1String("OVERLAY") || verb == QLatin1String("ENCRAW")) {
            const QByteArray r = ctlCommand(rawLine, 1000);
            sendJsonLine(sock, {{"ok", r.startsWith("OK")}, {"reply", QString::fromUtf8(r)}});
            return;
        }

        if (verb == QLatin1String("QUIT")) {
            sendJsonLine(sock, {{"ok", true}, {"stopping", true}});
            QTimer::singleShot(30, this, [this]() {
                stopAll();
                QCoreApplication::quit();
            });
            return;
        }

        sendJsonLine(sock, {{"ok", false}, {"error", "unknown_command"}, {"verb", verb}});
    }

    Config m_cfg;
    std::unordered_map<std::string, ControlSpec> m_keymap;
    QTcpServer m_server;
    quint16 m_listenPort = 0;
    quint16 m_ctlPort = 0;
    quint16 m_scpiPort = 0;
    std::vector<QTcpSocket *> m_clients;
    std::unordered_map<QTcpSocket *, QByteArray> m_clientRx;

    QString m_kernelPath;
    QString m_dtbPath;
    QString m_cpioPath;
    QString m_blankPath;
    QString m_uartLog;
    QString m_shmName;

    QProcess *m_qemu = nullptr;
    SyncTcpChannel m_ctl;
    SyncTcpChannel m_scpi;
    QTimer m_probeTimer;
    QElapsedTimer m_bootTimer;
    QElapsedTimer m_lastFrameTimer;
    quint64 m_lastFrameSeq = 0;
    StdinWatcher *m_stdinWatcher = nullptr;

    QJsonObject m_qemuStatus;
    QString m_idn;
    QString m_vmError;
    bool m_vmReady = false;
    bool m_syncValid = false;
    QString m_lastSyncCh1;
    QString m_lastSyncCh2;
    QString m_lastSyncTim;
    int m_lastSyncCh2On = -1;

    lab::firmware::Win32ShmFramebuffer m_shm;
    lab::firmware::Win32JobGuard m_job;
};

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QString parentDir = QDir(exeDir).filePath(QStringLiteral(".."));

    GdsBridgeDaemon::Config cfg;
    QString profileId = QStringLiteral("gds1202b");
    bool listProfiles = false;
    bool portExplicit = false;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args[i];
        if (a == QLatin1String("--host") && i + 1 < args.size()) cfg.host = args[++i];
        else if (a == QLatin1String("--port") && i + 1 < args.size()) {
            cfg.port = static_cast<quint16>(args[++i].toUInt());
            portExplicit = true;
        }
        else if (a == QLatin1String("--watch-stdin")) cfg.watchStdin = true;
        else if (a == QLatin1String("--qemu-exe") && i + 1 < args.size()) cfg.qemuExe = args[++i];
        else if (a == QLatin1String("--firmware-zip") && i + 1 < args.size()) cfg.firmwareZip = args[++i];
        else if (a == QLatin1String("--runtime-dir") && i + 1 < args.size()) cfg.runtimeDir = args[++i];
        else if (a == QLatin1String("--keymap") && i + 1 < args.size()) cfg.keymapPath = args[++i];
        else if (a == QLatin1String("--profile") && i + 1 < args.size()) profileId = args[++i];
        else if (a == QLatin1String("--list-profiles")) listProfiles = true;
    }

    if (listProfiles) {
        QJsonArray arr;
        for (const auto &p : lab::firmware::allInstrumentProfiles()) {
            arr.append(QJsonObject{
                {QStringLiteral("id"), p.id},
                {QStringLiteral("display_name"), p.displayName},
                {QStringLiteral("lcd_w"), p.lcdSize.width()},
                {QStringLiteral("lcd_h"), p.lcdSize.height()},
                {QStringLiteral("default_port"), static_cast<int>(p.defaultPort)},
                {QStringLiteral("runnable"), p.isRunnable()},
                {QStringLiteral("blocked_reason"), p.blockedReason},
            });
        }
        const QByteArray out = QJsonDocument(QJsonObject{
            {QStringLiteral("schema"), QStringLiteral("instrument-firmware-profiles/1")},
            {QStringLiteral("profiles"), arr},
        }).toJson(QJsonDocument::Compact);
        std::fwrite(out.constData(), 1, static_cast<size_t>(out.size()), stdout);
        std::fputc('\n', stdout);
        return 0;
    }

    const auto profile = lab::firmware::findInstrumentProfile(profileId);
    if (!profile.has_value()) {
        std::fprintf(stderr, "FIRMWARE_HOST_ERROR: perfil desconocido '%s'\n", profileId.toUtf8().constData());
        return 2;
    }
    if (!profile->isRunnable()) {
        std::fprintf(stderr, "FIRMWARE_HOST_BLOCKED: %s\n", profile->blockedReason.toUtf8().constData());
        return 3;
    }
    if (profile->id == QLatin1String("nanovna_h4")) {
        lab::firmware::NanoVnaBridgeDaemon::Config nvCfg;
        if (cfg.host != QLatin1String("127.0.0.1") && cfg.host != QLatin1String("localhost")) {
            std::fprintf(stderr, "NANOVNA_BRIDGE_ERROR: solo se admite control local IPv4\n");
            return 2;
        }
        nvCfg.host = QStringLiteral("127.0.0.1");
        nvCfg.port = portExplicit ? cfg.port : profile->defaultPort;
        nvCfg.watchStdin = cfg.watchStdin;
        nvCfg.qemuExe = cfg.qemuExe.isEmpty() ? findFirstExisting({
            qEnvironmentVariable("GDS_VM_QEMU_EXE"),
            QDir(exeDir).filePath(QStringLiteral("gds_vm/qemu-system-arm.exe")),
            QDir(parentDir).filePath(QStringLiteral("gds_vm/qemu-system-arm.exe")),
            QStringLiteral("D:/gds1000b-vm/bin/qemu-system-arm.exe"),
        }) : cfg.qemuExe;
        nvCfg.firmwareBin = cfg.firmwareZip.isEmpty() ? findFirstExisting({
            qEnvironmentVariable("NANOVNA_FIRMWARE_BIN"),
            QDir(exeDir).filePath(QStringLiteral("data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin")),
            QDir(parentDir).filePath(QStringLiteral("data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin")),
            QDir(exeDir).filePath(QStringLiteral("gds_vm/NanoVNA.H4.v1.2.46.bin")),
        }) : cfg.firmwareZip;
        if (nvCfg.qemuExe.isEmpty() || !QFileInfo::exists(nvCfg.qemuExe)) {
            std::fprintf(stderr, "NANOVNA_BRIDGE_ERROR: qemu-system-arm.exe no encontrado\n");
            return 2;
        }
        if (nvCfg.firmwareBin.isEmpty() || !QFileInfo::exists(nvCfg.firmwareBin)) {
            std::fprintf(stderr, "NANOVNA_BRIDGE_ERROR: NanoVNA.H4.v1.2.46.bin no encontrado\n");
            return 3;
        }
        lab::firmware::NanoVnaBridgeDaemon nvDaemon(nvCfg);
        QString err;
        if (!nvDaemon.start(&err)) {
            std::fprintf(stderr, "NANOVNA_BRIDGE_ERROR: %s\n", err.toUtf8().constData());
            return 1;
        }
        return app.exec();
    }
    if (profile->id == QLatin1String("tinysa_ultra")) {
        lab::firmware::TinySaBridgeDaemon::Config saCfg;
        if (cfg.host != QLatin1String("127.0.0.1") && cfg.host != QLatin1String("localhost")) {
            std::fprintf(stderr, "TINYSA_BRIDGE_ERROR: solo se admite control local IPv4\n");
            return 2;
        }
        saCfg.host = QStringLiteral("127.0.0.1");
        saCfg.port = portExplicit ? cfg.port : profile->defaultPort;
        saCfg.watchStdin = cfg.watchStdin;
        saCfg.qemuExe = cfg.qemuExe.isEmpty() ? findFirstExisting({
            qEnvironmentVariable("GDS_VM_QEMU_EXE"),
            QDir(exeDir).filePath(QStringLiteral("gds_vm/qemu-system-arm.exe")),
            QDir(parentDir).filePath(QStringLiteral("gds_vm/qemu-system-arm.exe")),
            QStringLiteral("D:/gds1000b-vm/bin/qemu-system-arm.exe"),
        }) : cfg.qemuExe;
        saCfg.firmwareBin = cfg.firmwareZip.isEmpty() ? findFirstExisting({
            qEnvironmentVariable("TINYSA_FIRMWARE_BIN"),
            QDir(exeDir).filePath(QStringLiteral("data/firmware/tinysa_ultra/tinySA4_v1.4-354-gd17726a.bin")),
            QDir(parentDir).filePath(QStringLiteral("data/firmware/tinysa_ultra/tinySA4_v1.4-354-gd17726a.bin")),
            QDir(exeDir).filePath(QStringLiteral("gds_vm/tinySA4_v1.4-354-gd17726a.bin")),
        }) : cfg.firmwareZip;
        if (saCfg.qemuExe.isEmpty() || !QFileInfo::exists(saCfg.qemuExe)) {
            std::fprintf(stderr, "TINYSA_BRIDGE_ERROR: qemu-system-arm.exe no encontrado\n");
            return 2;
        }
        if (saCfg.firmwareBin.isEmpty() || !QFileInfo::exists(saCfg.firmwareBin)) {
            std::fprintf(stderr, "TINYSA_BRIDGE_ERROR: tinySA4_v1.4-354-gd17726a.bin no encontrado\n");
            return 3;
        }
        lab::firmware::TinySaBridgeDaemon saDaemon(saCfg);
        QString err;
        if (!saDaemon.start(&err)) {
            std::fprintf(stderr, "TINYSA_BRIDGE_ERROR: %s\n", err.toUtf8().constData());
            return 1;
        }
        return app.exec();
    }
    if (profile->id != QLatin1String("gds1202b")) {
        std::fprintf(stderr, "FIRMWARE_HOST_INFO: perfil '%s' utiliza su backend dedicado (%dx%d)\n",
                     profile->id.toUtf8().constData(), profile->lcdSize.width(), profile->lcdSize.height());
        return 4;
    }

    if (cfg.qemuExe.isEmpty()) {
        cfg.qemuExe = findFirstExisting({
            qEnvironmentVariable("GDS_VM_QEMU_EXE"),
            QDir(exeDir).filePath(QStringLiteral("gds_vm/qemu-system-arm.exe")),
            QDir(parentDir).filePath(QStringLiteral("gds_vm/qemu-system-arm.exe")),
            QStringLiteral("D:/gds1000b-vm/bin/qemu-system-arm.exe"),
        });
    }
    if (cfg.firmwareZip.isEmpty()) {
        cfg.firmwareZip = findFirstExisting({
            qEnvironmentVariable("GDS_VM_FIRMWARE_ZIP"),
            QDir(exeDir).filePath(QStringLiteral("data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip")),
            QDir(parentDir).filePath(QStringLiteral("data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip")),
            QDir(exeDir).filePath(QStringLiteral("gds_vm/GDS-1000B-v1.32-oficial.zip")),
            QStringLiteral("D:/Descargas/GDS-1000B-v1.32-oficial.zip"),
        });
    }
    if (cfg.keymapPath.isEmpty()) {
        cfg.keymapPath = findFirstExisting({
            QDir(exeDir).filePath(QStringLiteral("data/gds1202b/keymap.json")),
            QDir(parentDir).filePath(QStringLiteral("data/gds1202b/keymap.json")),
        });
    }
    if (cfg.runtimeDir.isEmpty()) {
        const QString envRt = qEnvironmentVariable("GDS_VM_RUNTIME_DIR");
        if (!envRt.isEmpty()) {
            cfg.runtimeDir = envRt;
        } else if (QFileInfo::exists(QDir(exeDir).filePath(QStringLiteral("gds_vm/qemu-system-arm.exe")))) {
            cfg.runtimeDir = QDir(exeDir).filePath(QStringLiteral("gds_vm/runtime"));
        } else if (QDir(QStringLiteral("D:/gds1000b-vm")).exists()) {
            cfg.runtimeDir = QStringLiteral("D:/gds1000b-vm/runtime");
        } else {
            cfg.runtimeDir = QDir(exeDir).filePath(QStringLiteral("gds_vm_runtime"));
        }
    }

    if (cfg.qemuExe.isEmpty() || !QFileInfo::exists(cfg.qemuExe)) {
        std::fprintf(stderr, "GDS_BRIDGE_ERROR: qemu-system-arm.exe no encontrado\n");
        return 2;
    }
    if (cfg.firmwareZip.isEmpty() || !QFileInfo::exists(cfg.firmwareZip)) {
        std::fprintf(stderr, "GDS_BRIDGE_ERROR: GDS-1000B-v1.32-oficial.zip no encontrado\n");
        return 3;
    }

    GdsBridgeDaemon daemon(cfg);
    QString err;
    if (!daemon.start(&err)) {
        std::fprintf(stderr, "GDS_BRIDGE_ERROR: %s\n", err.toUtf8().constData());
        return 1;
    }
    return app.exec();
}
