#include "digital/fpga_toolchain.h"

#include "curriculum/json_text.h"
#include "curriculum/sha256.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace lab::digital {
namespace {

namespace fs = std::filesystem;

std::string toLowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string readTextFile(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

enum class ArtifactStatus { Unavailable, Absent, Empty, Oversize, HashFailed, Valid };

struct ArtifactFingerprint {
    std::size_t bytes = 0;
    std::string sha;
    ArtifactStatus status = ArtifactStatus::Unavailable;
};

ArtifactFingerprint fingerprintArtifact(const fs::path& p) {
    std::error_code ec;
    const auto status = fs::symlink_status(p, ec);
    if (status.type() == fs::file_type::not_found) return {0, {}, ArtifactStatus::Absent};
    if (!fs::is_regular_file(status) || ec) return {};
    const auto size = fs::file_size(p, ec);
    if (ec) return {};
    if (size == 0) return {0, {}, ArtifactStatus::Empty};
    if (size > 64u * 1024u * 1024u) return {0, {}, ArtifactStatus::Oversize};
    const auto hash = curriculum::sha256File(p);
    if (!hash || fs::file_size(p, ec) != size || ec) return {0, {}, ArtifactStatus::HashFailed};
    return {static_cast<std::size_t>(size), *hash, ArtifactStatus::Valid};
}

enum class PackFailure { None, NotLaunched, TimedOut, ExitError, OutputUnavailable,
                         OutputAbsent, OutputEmpty, OutputOversize, HashFailed };

constexpr PackFailure classifyPackFailure(bool launched, bool timedOut, int exitCode, ArtifactStatus artifact) {
    if (!launched) return PackFailure::NotLaunched;
    if (timedOut) return PackFailure::TimedOut;
    if (exitCode != 0) return PackFailure::ExitError;
    switch (artifact) {
    case ArtifactStatus::Valid: return PackFailure::None;
    case ArtifactStatus::Absent: return PackFailure::OutputAbsent;
    case ArtifactStatus::Empty: return PackFailure::OutputEmpty;
    case ArtifactStatus::Oversize: return PackFailure::OutputOversize;
    case ArtifactStatus::HashFailed: return PackFailure::HashFailed;
    case ArtifactStatus::Unavailable: return PackFailure::OutputUnavailable;
    }
    return PackFailure::OutputUnavailable;
}

// Pure synthetic fixtures; no filesystem or toolchain invocation.
static_assert(classifyPackFailure(false, false, -1, ArtifactStatus::Valid) == PackFailure::NotLaunched);
static_assert(classifyPackFailure(true, true, 124, ArtifactStatus::Absent) == PackFailure::TimedOut);
static_assert(classifyPackFailure(true, false, 17, ArtifactStatus::Valid) == PackFailure::ExitError);
static_assert(classifyPackFailure(true, false, 0, ArtifactStatus::Absent) == PackFailure::OutputAbsent);
static_assert(classifyPackFailure(true, false, 0, ArtifactStatus::Empty) == PackFailure::OutputEmpty);
static_assert(classifyPackFailure(true, false, 0, ArtifactStatus::Oversize) == PackFailure::OutputOversize);
static_assert(classifyPackFailure(true, false, 0, ArtifactStatus::HashFailed) == PackFailure::HashFailed);
static_assert(classifyPackFailure(true, false, 0, ArtifactStatus::Unavailable) == PackFailure::OutputUnavailable);
static_assert(classifyPackFailure(true, false, 0, ArtifactStatus::Valid) == PackFailure::None);

std::string ecpPackError(PackFailure failure, int exitCode) {
    switch (failure) {
    case PackFailure::None: return {};
    case PackFailure::NotLaunched: return "ecppack: no se pudo iniciar";
    case PackFailure::TimedOut: return "ecppack: excedio el tiempo limite";
    case PackFailure::ExitError: return "ecppack: codigo de salida " + std::to_string(exitCode);
    case PackFailure::OutputAbsent: return "ecppack: no produjo archivo de salida";
    case PackFailure::OutputEmpty: return "ecppack: produjo un archivo vacio";
    case PackFailure::OutputOversize: return "ecppack: salida excede el limite de huella";
    case PackFailure::HashFailed: return "ecppack: no se pudo verificar la huella de salida";
    case PackFailure::OutputUnavailable: return "ecppack: salida inaccesible o no es un archivo regular";
    }
    return "ecppack: fallo de empaquetado";
}

bool writeTextFile(const fs::path& p, const std::string& data) {
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(ofs);
}

std::string detectTopModuleName(const std::string& src) {
    static const std::regex kModRe(R"(\bmodule\s+([A-Za-z_][A-Za-z0-9_]*)\b)");
    std::smatch m;
    if (std::regex_search(src, m, kModRe)) return m[1].str();
    return "top";
}

struct ProcRunResult {
    bool launched = false;
    bool timedOut = false;
    int exitCode = -1;
    std::string output;
};

#ifdef _WIN32
std::string quoteArg(const std::string& s) {
    if (s.find_first_of(" \t\"") == std::string::npos) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

ProcRunResult runIsolatedProcess(const std::string& exePath,
                                 const std::vector<std::string>& args,
                                 const fs::path& workDir,
                                 const std::string& prependPathDir,
                                 int timeoutMs) {
    ProcRunResult res;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return res;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    // Use a closed-write-end anonymous pipe for stdin (never NUL/DEVNULL: OSS CAD ecppack.exe
    // hits 0xC0000374 during teardown on Windows when hStdInput is NUL under CREATE_NO_WINDOW).
    HANDLE hInRead = nullptr, hInWrite = nullptr;
    if (CreatePipe(&hInRead, &hInWrite, &sa, 0)) {
        SetHandleInformation(hInWrite, HANDLE_FLAG_INHERIT, 0);
    }

    auto toWide = [](const std::string& utf8) -> std::wstring {
        if (utf8.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<std::size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
        return out;
    };
    auto normSlash = [](std::string s) {
        std::replace(s.begin(), s.end(), '/', '\\');
        return s;
    };

    const std::string normExe = normSlash(exePath);
    std::string cmd = quoteArg(normExe);
    for (const auto& a : args) {
        cmd.push_back(' ');
        cmd += quoteArg(a);
    }

    // Build a clean, case-sorted minimal UTF-16 environment block for OSS CAD Suite tools.
    auto getHostEnvW = [](const wchar_t* name, const std::wstring& fallback) -> std::wstring {
        wchar_t buf[4096];
        const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n < std::size(buf)) return std::wstring(buf, n);
        return fallback;
    };
    std::map<std::wstring, std::wstring> envMap;
    const std::wstring sysRoot = getHostEnvW(L"SystemRoot", L"C:\\Windows");
    const std::wstring windir = getHostEnvW(L"WINDIR", sysRoot);
    const std::wstring comspec = getHostEnvW(L"ComSpec", sysRoot + L"\\system32\\cmd.exe");
    const std::wstring tmpDir = getHostEnvW(L"TMP", getHostEnvW(L"TEMP", workDir.wstring()));
    const std::wstring prependW = toWide(normSlash(prependPathDir));
    envMap[L"COMSPEC"] = comspec;
    envMap[L"PATH"] = (prependW.empty() ? std::wstring() : (prependW + L";")) +
                      sysRoot + L"\\system32;" + sysRoot;
    envMap[L"SYSTEMROOT"] = sysRoot;
    envMap[L"TEMP"] = tmpDir;
    envMap[L"TMP"] = tmpDir;
    envMap[L"WINDIR"] = windir;
    std::wstring envBlock;
    for (const auto& [k, v] : envMap) {
        envBlock.append(k);
        envBlock.push_back(L'=');
        envBlock.append(v);
        envBlock.push_back(L'\0');
    }
    envBlock.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = hInRead ? hInRead : GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    const std::wstring exeW = toWide(normExe);
    std::wstring cmdW = toWide(cmd);
    std::vector<wchar_t> cmdBuf(cmdW.begin(), cmdW.end());
    cmdBuf.push_back(L'\0');
    const std::wstring cwdW = workDir.wstring();
    const BOOL ok = CreateProcessW(
        exeW.c_str(), cmdBuf.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        envBlock.empty() ? nullptr : envBlock.data(),
        cwdW.empty() ? nullptr : cwdW.c_str(),
        &si, &pi);
    CloseHandle(hWrite);
    if (hInRead) CloseHandle(hInRead);
    if (hInWrite) CloseHandle(hInWrite);
    if (!ok) {
        CloseHandle(hRead);
        return res;
    }
    res.launched = true;

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(1000, timeoutMs));
    char buf[4096];
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD got = 0;
            if (ReadFile(hRead, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) && got > 0) {
                if (res.output.size() < 262144) res.output.append(buf, got);
            }
            continue;
        }
        const DWORD waitRc = WaitForSingleObject(pi.hProcess, 25);
        if (waitRc == WAIT_OBJECT_0) {
            while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD got = 0;
                if (!ReadFile(hRead, buf, std::min<DWORD>(avail, sizeof(buf)), &got, nullptr) || got == 0) break;
                if (res.output.size() < 262144) res.output.append(buf, got);
            }
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            res.timedOut = true;
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 1000);
            break;
        }
    }

    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    res.exitCode = res.timedOut ? 124 : static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(hRead);
    return res;
}
#else
ProcRunResult runIsolatedProcess(const std::string&, const std::vector<std::string>&,
                                 const fs::path&, const std::string&, int) {
    return {};
}
#endif

void parseYosysStats(const std::string& log, FpgaBuildResult& r) {
    // Parse standard Yosys `stat` output lines, e.g. "   SB_LUT4   12"
    const auto finalStats = log.rfind("Printing statistics.");
    std::istringstream iss(finalStats == std::string::npos ? std::string{} : log.substr(finalStats));
    std::string line;
    static const std::regex kCountFirst(R"(^\s*([0-9]+)\s+([A-Za-z0-9_$]+)\s*$)");
    static const std::regex kCellRe(R"(^\s*([A-Za-z0-9_$]+)\s+([0-9]+)\s*$)");
    while (std::getline(iss, line)) {
        if (line.find("Latch inferred") != std::string::npos ||
            line.find("$_DLATCH") != std::string::npos) {
            ++r.latchWarnings;
        }
        std::smatch m;
        const bool countFirst = std::regex_match(line, m, kCountFirst);
        if (countFirst || std::regex_match(line, m, kCellRe)) {
            const std::string cell = m[countFirst ? 2 : 1].str();
            const int cnt = std::atoi(m[countFirst ? 1 : 2].str().c_str());
            if (cell == "SB_LUT4" || cell == "LUT4" || cell.rfind("LUT", 0) == 0 ||
                cell == "TRELLIS_COMB" || cell == "OXIDE_COMB") {
                r.lutCount += cnt;
            } else if (cell.rfind("SB_DFF", 0) == 0 || cell == "TRELLIS_FF" ||
                       cell.rfind("FD", 0) == 0 || cell.rfind("$_DFF", 0) == 0) {
                r.dffCount += cnt;
            } else if (cell == "SB_CARRY" || cell == "CARRY4" || cell == "CCU2C") {
                r.carryCount += cnt;
            } else if (cell.find("RAM") != std::string::npos || cell.find("DP16KD") != std::string::npos) {
                r.bramCount += cnt;
            } else if (cell.find("MAC16") != std::string::npos || cell.find("MULT18") != std::string::npos ||
                       cell.find("DSP48") != std::string::npos) {
                r.dspCount += cnt;
            } else if (cell == "SB_IO" || cell == "TRELLIS_IO" || cell == "IBUF" || cell == "OBUF") {
                r.ioCount += cnt;
            }
        }
    }
}

void parseNextpnrMetrics(const std::string& log, FpgaBuildResult& r) {
    static const std::regex kFmaxRe(R"(Max frequency for clock[^:]*:\s*([0-9]+(?:\.[0-9]+)?)\s*MHz)");
    static const std::regex kUtilRe(R"((?:ICESTORM_LC|TRELLIS_SLICE|TRELLIS_COMB):\s*[0-9]+/\s*[0-9]+\s+([0-9]+(?:\.[0-9]+)?)%)");
    std::smatch m;
    auto begin = log.cbegin();
    while (std::regex_search(begin, log.cend(), m, kFmaxRe)) {
        const double f = std::atof(m[1].str().c_str());
        if (f > 0.0 && (r.fmaxMhz == 0.0 || f < r.fmaxMhz)) r.fmaxMhz = f;
        begin = m.suffix().first;
    }
    if (std::regex_search(log, m, kUtilRe)) {
        r.utilizationPct = std::atof(m[1].str().c_str());
    }
}

void parseIcetimeDelay(const std::string& log, FpgaBuildResult& r) {
    static const std::regex kDelayRe(R"(Total path delay:\s*([0-9]+(?:\.[0-9]+)?)\s*ns\s*\(([0-9]+(?:\.[0-9]+)?)\s*MHz\))");
    std::smatch m;
    if (std::regex_search(log, m, kDelayRe)) {
        r.criticalPathNs = std::atof(m[1].str().c_str());
        const double f = std::atof(m[2].str().c_str());
        if (f > 0.0 && r.fmaxMhz == 0.0) r.fmaxMhz = f;
        r.staSummary = m[0].str();
        r.staOk = true;
    }
}

} // namespace

FpgaOssToolchainInfo detectOssCadToolchain() {
    FpgaOssToolchainInfo info;
    std::vector<fs::path> dirs;
    if (const char* env = std::getenv("LAB_OSS_CAD_BIN"); env && *env) {
        dirs.emplace_back(env);
    }
    dirs.emplace_back("D:/DevTools/oss-cad-suite/bin");
    dirs.emplace_back("D:/Lenguajes de Programacion y Herramientas de Desarrollo/oss-cad-suite/bin");
    dirs.emplace_back("C:/oss-cad-suite/bin");

    std::error_code ec;
    for (const auto& d : dirs) {
        if (!fs::is_directory(d, ec)) continue;
        auto probe = [&](const char* exe, bool& flag, std::string& outPath) {
            const fs::path p = d / exe;
            if (fs::is_regular_file(p, ec)) {
                flag = true;
                outPath = p.string();
            }
        };
        probe("yosys.exe", info.yosys, info.yosysPath);
        if (!info.yosys) continue;
        info.binDir = d.string();
        probe("nextpnr-ice40.exe", info.nextpnrIce40, info.nextpnrIce40Path);
        probe("nextpnr-ecp5.exe", info.nextpnrEcp5, info.nextpnrEcp5Path);
        probe("nextpnr-himbaechel.exe", info.nextpnrHimbaechel, info.nextpnrHimbaechelPath);
        probe("icetime.exe", info.icetime, info.icetimePath);
        probe("icepack.exe", info.icepack, info.icepackPath);
        probe("iceunpack.exe", info.iceunpack, info.iceunpackPath);
        probe("ecppack.exe", info.ecppack, info.ecppackPath);
        probe("ecpunpack.exe", info.ecpunpack, info.ecpunpackPath);
        break;
    }
    return info;
}

FpgaBuildResult runFpgaToolchainFlow(const FpgaBuildRequest& req) {
    FpgaBuildResult r;
    r.family = toLowerCopy(req.family.empty() ? "ice40" : req.family);
    r.device = toLowerCopy(req.device);
    r.package = toLowerCopy(req.package);
    r.topModule = req.topModule.empty() ? detectTopModuleName(req.verilogSource) : req.topModule;

    if (req.verilogSource.empty()) {
        r.error = "Fuente Verilog vacia";
        return r;
    }
    if (r.family != "ice40" && r.family != "ecp5" && r.family != "xilinx") {
        r.error = "Familia FPGA no soportada (use ice40, ecp5 o xilinx): " + r.family;
        return r;
    }

    static const std::regex safeTop("[A-Za-z_][A-Za-z0-9_]{0,95}");
    if (!std::regex_match(r.topModule, safeTop)) {
        r.error = "Identificador top Verilog invalido";
        return r;
    }

    const FpgaOssToolchainInfo tc = detectOssCadToolchain();
    if (!tc.yosys) {
        r.error = "OSS CAD Suite (yosys.exe) no encontrada en D:/DevTools/oss-cad-suite/bin ni LAB_OSS_CAD_BIN";
        return r;
    }

    static std::atomic<std::uint64_t> seq{0};
    const std::uint64_t id = ++seq;
    std::error_code ec;
    const fs::path tmpRoot = fs::temp_directory_path(ec) / ("lab_fpga_flow_" + std::to_string(id) + "_" +
                                                            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(tmpRoot, ec);
    struct Cleanup {
        fs::path dir;
        ~Cleanup() { std::error_code e; fs::remove_all(dir, e); }
    } cleanup{tmpRoot};

    const fs::path vFile = tmpRoot / "design.v";
    const fs::path jsonFile = tmpRoot / "synth.json";
    if (!writeTextFile(vFile, req.verilogSource)) {
        r.error = "No se pudo escribir design.v temporal";
        return r;
    }

    // 1. RTL Synthesis via Yosys
    std::string synthCmd;
    if (r.family == "ice40") {
        if (r.device.empty()) r.device = "up5k";
        if (r.package.empty()) r.package = "sg48";
        synthCmd = "read_verilog design.v; synth_ice40 -top " + r.topModule + " -json synth.json; stat";
    } else if (r.family == "ecp5") {
        if (r.device.empty()) r.device = "25k";
        if (r.package.empty()) r.package = "CABGA381";
        synthCmd = "read_verilog design.v; synth_ecp5 -top " + r.topModule + " -json synth.json; stat";
    } else {
        if (r.device.empty()) r.device = "xc7a100t";
        if (r.package.empty()) r.package = "csg324";
        synthCmd = "read_verilog design.v; synth_xilinx -family xc7 -top " + r.topModule + " -json synth.json; stat";
    }

    std::string childPath = tc.binDir;
    const auto suiteLib = fs::path(tc.binDir).parent_path() / "lib";
    if (fs::is_directory(suiteLib, ec)) childPath += ";" + suiteLib.string();
    const auto logFile = tmpRoot / "synthesis.log";
    const auto yosysRes = runIsolatedProcess(tc.yosysPath, {"-q", "-l", "synthesis.log", "-p", synthCmd},
                                             tmpRoot, childPath, req.timeoutMs);
    if (!yosysRes.launched || yosysRes.timedOut || yosysRes.exitCode != 0 || !fs::is_regular_file(jsonFile, ec)) {
        r.error = yosysRes.timedOut ? "Yosys excedio el tiempo limite"
                                    : ("Error en sintesis Yosys (exit=" + std::to_string(yosysRes.exitCode) + ")");
        if (!yosysRes.output.empty()) r.warnings.push_back(yosysRes.output.substr(0, 600));
        return r;
    }
    r.yosysOk = true;
    r.jsonNetlist = readTextFile(jsonFile);
    r.jsonNetlistBytes = r.jsonNetlist.size();
    const auto logBytes = fs::file_size(logFile, ec);
    if (r.jsonNetlist.empty() || ec || logBytes == 0 || logBytes > 16u * 1024u * 1024u) {
        r.ok = r.yosysOk = false;
        r.error = "Yosys no produjo netlist y log de sintesis verificables";
        return r;
    }
    parseYosysStats(readTextFile(logFile), r);
    if (r.latchWarnings > 0) {
        r.warnings.push_back("Se detectaron posibles latches inferidos durante la sintesis RTL.");
    }

    if (r.family == "xilinx") {
        // Honest architectural status: Yosys synthesizes Artix-7 netlists cleanly; final proprietary .bit
        // requires vendor bitstream database / compiler unless prjxray is configured.
        r.bitstreamProprietaryBlocked = true;
        r.bitstreamNote = "Arquitectura propietaria Artix-7: Yosys emite netlist sintetizado y conteo real LUT/FF; "
                          "el bitstream binario .bit final requiere herramientas del fabricante o base prjxray.";
        r.ok = true;
        return r;
    }

    if (!req.runPlaceAndRoute) {
        r.ok = true;
        return r;
    }

    // 2. Place-and-Route + STA + Bitstream Packing & Reverse Verification
    if (r.family == "ice40") {
        if (!tc.nextpnrIce40) {
            r.error = "nextpnr-ice40.exe no disponible en OSS CAD Suite";
            return r;
        }
        const fs::path ascFile = tmpRoot / "routed.asc";
        std::vector<std::string> pnrArgs = {"--" + r.device, "--package", r.package,
                                            "--json", "synth.json", "--asc", "routed.asc", "--seed", "1"};
        if (!req.constraintsText.empty()) {
            const fs::path pcfFile = tmpRoot / "pins.pcf";
            writeTextFile(pcfFile, req.constraintsText);
            pnrArgs.push_back("--pcf");
            pnrArgs.push_back("pins.pcf");
        } else {
            pnrArgs.push_back("--pcf-allow-unconstrained");
        }
        const auto pnrRes = runIsolatedProcess(tc.nextpnrIce40Path, pnrArgs, tmpRoot, childPath, req.timeoutMs);
        if (!pnrRes.launched || pnrRes.timedOut || pnrRes.exitCode != 0 || !fs::is_regular_file(ascFile, ec)) {
            r.error = pnrRes.timedOut ? "nextpnr-ice40 excedio el tiempo limite"
                                      : ("Error en Place-and-Route nextpnr-ice40 (exit=" + std::to_string(pnrRes.exitCode) + ")");
            if (!pnrRes.output.empty()) r.warnings.push_back(pnrRes.output.substr(0, 600));
            return r;
        }
        r.pnrOk = true;
        parseNextpnrMetrics(pnrRes.output, r);

        // 3. Static Timing Analysis with icetime
        if (tc.icetime) {
            std::string iceDev = r.device;
            if (iceDev == "hx1k" || iceDev == "lp1k") iceDev = "hx1k";
            else if (iceDev == "hx8k" || iceDev == "lp8k") iceDev = "hx8k";
            else if (iceDev == "up5k") iceDev = "up5k";
            const auto staRes = runIsolatedProcess(tc.icetimePath, {"-d", iceDev, "-mtr", "timing.rpt", "routed.asc"},
                                                   tmpRoot, childPath, req.timeoutMs);
            if (staRes.launched && !staRes.timedOut && staRes.exitCode == 0) {
                parseIcetimeDelay(staRes.output, r);
            }
        }
        if (r.criticalPathNs == 0.0 && r.fmaxMhz > 0.0) {
            r.criticalPathNs = 1000.0 / r.fmaxMhz;
            r.staOk = true;
        }

        // 4. Bitstream generation (icepack) + reverse verification (iceunpack -> icepack SHA-256)
        if (tc.icepack) {
            const fs::path binFile = tmpRoot / "design.bin";
            const auto packRes = runIsolatedProcess(tc.icepackPath, {"routed.asc", "design.bin"},
                                                    tmpRoot, childPath, req.timeoutMs);
            if (packRes.launched && !packRes.timedOut && packRes.exitCode == 0 && fs::is_regular_file(binFile, ec)) {
                const auto packed = fingerprintArtifact(binFile);
                r.bitstreamOk = !packed.sha.empty();
                r.bitstreamBytes = packed.bytes;
                r.bitstreamSha256 = packed.sha;
                r.bitstreamNote = "Bitstream binario Lattice iCE40 real emitido por icepack.";
                if (req.verifyBitstreamRoundTrip && tc.iceunpack && r.bitstreamOk) {
                    const fs::path unpAsc = tmpRoot / "unpacked.asc";
                    const fs::path repBin = tmpRoot / "repacked.bin";
                    const auto uRes = runIsolatedProcess(tc.iceunpackPath, {"-u", "design.bin", "unpacked.asc"},
                                                         tmpRoot, childPath, req.timeoutMs);
                    const auto p2Res = (uRes.exitCode == 0 && fs::is_regular_file(unpAsc, ec))
                        ? runIsolatedProcess(tc.icepackPath, {"unpacked.asc", "repacked.bin"},
                                             tmpRoot, childPath, req.timeoutMs)
                        : ProcRunResult{};
                    if (p2Res.exitCode == 0 && fs::is_regular_file(repBin, ec)) {
                        const auto repacked = fingerprintArtifact(repBin);
                        r.unpackedVerifySha256 = repacked.sha;
                        r.bitstreamVerified = !repacked.sha.empty() &&
                            repacked.bytes == packed.bytes && repacked.sha == packed.sha;
                    }
                }
            }
        }
        r.ok = r.yosysOk && r.pnrOk && r.bitstreamOk && (!req.verifyBitstreamRoundTrip || r.bitstreamVerified);
        if (!r.ok && r.error.empty()) r.error = "Fallo verificacion inversa de bitstream iCE40";
        return r;
    }

    // ECP5 flow: nextpnr-ecp5 + ecppack + ecpunpack
    if (!tc.nextpnrEcp5) {
        r.error = "nextpnr-ecp5.exe no disponible en OSS CAD Suite";
        return r;
    }
    const fs::path cfgFile = tmpRoot / "routed.config";
    std::string devFlag = "--" + r.device;
    std::string pkgUpper = r.package;
    for (char& c : pkgUpper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    std::vector<std::string> pnrArgs = {devFlag, "--package", pkgUpper,
                                        "--json", "synth.json", "--textcfg", "routed.config", "--seed", "1"};
    if (!req.constraintsText.empty()) {
        writeTextFile(tmpRoot / "pins.lpf", req.constraintsText);
        pnrArgs.push_back("--lpf");
        pnrArgs.push_back("pins.lpf");
    } else {
        pnrArgs.push_back("--lpf-allow-unconstrained");
    }
    const auto pnrRes = runIsolatedProcess(tc.nextpnrEcp5Path, pnrArgs, tmpRoot, childPath, req.timeoutMs);
    if (!pnrRes.launched || pnrRes.timedOut || pnrRes.exitCode != 0 || !fs::is_regular_file(cfgFile, ec)) {
        r.error = pnrRes.timedOut ? "nextpnr-ecp5 excedio el tiempo limite"
                                  : ("Error en Place-and-Route nextpnr-ecp5 (exit=" + std::to_string(pnrRes.exitCode) + ")");
        if (!pnrRes.output.empty()) r.warnings.push_back(pnrRes.output.substr(0, 600));
        return r;
    }
    r.pnrOk = true;
    parseNextpnrMetrics(pnrRes.output, r);
    if (r.fmaxMhz > 0.0) {
        r.criticalPathNs = 1000.0 / r.fmaxMhz;
        r.staOk = true;
    }
    if (tc.ecppack) {
        auto runTrellisWithHeapCrashRetry = [&](const std::string& exe,
                                                const std::vector<std::string>& args,
                                                const fs::path& expectedOut) -> ProcRunResult {
            constexpr int kStatusHeapCorruption = static_cast<int>(0xC0000374u);
            constexpr int kStatusAccessViolation = static_cast<int>(0xC0000005u);
            ProcRunResult last;
            for (int attempt = 0; attempt < 16; ++attempt) {
                std::error_code rmEc;
                fs::remove(expectedOut, rmEc);
                last = runIsolatedProcess(exe, args, tmpRoot, childPath, req.timeoutMs);
                if (last.launched && !last.timedOut && last.exitCode == 0) return last;
                if (last.exitCode != kStatusHeapCorruption &&
                    last.exitCode != kStatusAccessViolation) return last;
            }
            return last;
        };
        const fs::path bitFile = tmpRoot / "design.bit";
        const auto packRes = runTrellisWithHeapCrashRetry(tc.ecppackPath, {"routed.config", "design.bit"}, bitFile);
        const auto packed = packRes.launched && !packRes.timedOut && packRes.exitCode == 0
                            ? fingerprintArtifact(bitFile) : ArtifactFingerprint{};
        const auto packFailure = classifyPackFailure(packRes.launched, packRes.timedOut, packRes.exitCode, packed.status);
        if (packFailure == PackFailure::None) {
            r.bitstreamOk = !packed.sha.empty();
            r.bitstreamBytes = packed.bytes;
            r.bitstreamSha256 = packed.sha;
            r.bitstreamNote = "Bitstream binario Lattice ECP5 real emitido por ecppack.";
            if (req.verifyBitstreamRoundTrip && tc.ecpunpack && r.bitstreamOk) {
                const fs::path unpCfg = tmpRoot / "unpacked.config";
                const auto uRes = runTrellisWithHeapCrashRetry(tc.ecpunpackPath, {"design.bit", "unpacked.config"}, unpCfg);
                if (uRes.launched && !uRes.timedOut && uRes.exitCode == 0 && fs::is_regular_file(unpCfg, ec)) {
                    const fs::path repackedBit = tmpRoot / "repacked.bit";
                    const auto rpRes = runTrellisWithHeapCrashRetry(tc.ecppackPath, {"unpacked.config", "repacked.bit"}, repackedBit);
                    const auto repacked = (rpRes.launched && !rpRes.timedOut && rpRes.exitCode == 0)
                                              ? fingerprintArtifact(repackedBit) : ArtifactFingerprint{};
                    r.unpackedVerifySha256 = repacked.sha;
                    if (!repacked.sha.empty() && repacked.sha == packed.sha && repacked.bytes == packed.bytes) {
                        r.bitstreamVerified = true;
                        r.bitstreamNote += " Round-trip binario ECP5 verificado (design.bit -> ecpunpack -> ecppack -> repacked.bit, SHA-256 identico).";
                    } else {
                        r.warnings.push_back("ecppack repack exit=" + std::to_string(rpRes.exitCode) + " sha=" + repacked.sha);
                        r.bitstreamNote += " Configuracion inversa legible; SHA-256 re-empaquetado difiere.";
                    }
                } else {
                    r.warnings.push_back("ecpunpack exit=" + std::to_string(uRes.exitCode));
                }
            }
        } else {
            r.error = ecpPackError(packFailure, packRes.exitCode);
        }
    }
    r.ok = r.yosysOk && r.pnrOk && r.bitstreamOk && (!req.verifyBitstreamRoundTrip || r.bitstreamVerified);
    if (!r.ok && r.error.empty()) r.error = req.verifyBitstreamRoundTrip ? "Round-trip binario ECP5 no verificado" : "Fallo emision de bitstream ECP5";
    return r;
}

std::string fpgaBuildResultToJson(const FpgaBuildResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"lab.fpga-toolchain/1\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"family\":" << q(r.family)
       << ",\"device\":" << q(r.device)
       << ",\"package\":" << q(r.package)
       << ",\"topModule\":" << q(r.topModule)
       << ",\"yosysOk\":" << boolean(r.yosysOk)
       << ",\"pnrOk\":" << boolean(r.pnrOk)
       << ",\"staOk\":" << boolean(r.staOk)
       << ",\"bitstreamOk\":" << boolean(r.bitstreamOk)
       << ",\"bitstreamVerified\":" << boolean(r.bitstreamVerified)
       << ",\"bitstreamProprietaryBlocked\":" << boolean(r.bitstreamProprietaryBlocked)
       << ",\"bitstreamNote\":" << q(r.bitstreamNote)
       << ",\"lutCount\":" << r.lutCount
       << ",\"dffCount\":" << r.dffCount
       << ",\"bramCount\":" << r.bramCount
       << ",\"dspCount\":" << r.dspCount
       << ",\"carryCount\":" << r.carryCount
       << ",\"ioCount\":" << r.ioCount
       << ",\"latchWarnings\":" << r.latchWarnings
       << ",\"fmaxMhz\":" << r.fmaxMhz
       << ",\"criticalPathNs\":" << r.criticalPathNs
       << ",\"utilizationPct\":" << r.utilizationPct
       << ",\"jsonNetlistBytes\":" << r.jsonNetlistBytes
       << ",\"bitstreamBytes\":" << r.bitstreamBytes
       << ",\"bitstreamSha256\":" << q(r.bitstreamSha256)
       << ",\"unpackedVerifySha256\":" << q(r.unpackedVerifySha256)
       << ",\"staSummary\":" << q(r.staSummary)
       << ",\"warnings\":" << array(r.warnings, q) << "}";
    return os.str();
}

} // namespace lab::digital
