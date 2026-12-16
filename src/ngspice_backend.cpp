#include "ngspice_backend.h"
#include "spice_netlist.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <locale>
#include <mutex>
#include <optional>
#include <sstream>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace lab {
namespace {

struct NgComplex {
    double cx_real;
    double cx_imag;
};

struct VectorInfo {
    char* v_name;
    int v_type;
    short v_flags;
    double* v_realdata;
    NgComplex* v_compdata;
    int v_length;
};

using SendCharFn = int (*)(char*, int, void*);
using SendStatFn = int (*)(char*, int, void*);
using ControlledExitFn = int (*)(int, bool, bool, int, void*);

using NgInitFn = int (*)(SendCharFn, SendStatFn, ControlledExitFn, void*, void*, void*, void*);
using NgCmdFn = int (*)(char*);
using NgCircFn = int (*)(char**);
using NgGetVecFn = VectorInfo* (*)(char*);
using NgCurPlotFn = char* (*)(void);

struct NgRuntime {
    std::mutex mtx;
    bool attempted = false;
    bool loaded = false;
    std::string envSnapshot;
    NgspiceInfo info;
    std::vector<std::string> logLines;
    bool exitRequested = false;

#ifdef _WIN32
    HMODULE mod = nullptr;
#endif
    NgInitFn fnInit = nullptr;
    NgCmdFn fnCmd = nullptr;
    NgCircFn fnCirc = nullptr;
    NgGetVecFn fnGetVec = nullptr;
    NgCurPlotFn fnCurPlot = nullptr;
};

NgRuntime& runtime() {
    static NgRuntime rt;
    return rt;
}

int cbSendChar(char* s, int /*ident*/, void* ud) {
    auto* rt = static_cast<NgRuntime*>(ud);
    if (rt && s) rt->logLines.emplace_back(s);
    return 0;
}

int cbSendStat(char* /*s*/, int /*ident*/, void* /*ud*/) {
    return 0;
}

int cbControlledExit(int /*status*/, bool /*immediate*/, bool /*quit*/, int /*ident*/, void* ud) {
    auto* rt = static_cast<NgRuntime*>(ud);
    if (rt) rt->exitRequested = true;
    return 0;
}

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int sz = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (sz <= 0) return std::wstring(s.begin(), s.end());
    std::wstring w(static_cast<size_t>(sz - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), sz);
    return w;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int sz = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (sz <= 0) return {};
    std::string s(static_cast<size_t>(sz - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), sz, nullptr, nullptr);
    return s;
}

std::string getEnvStr(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

std::filesystem::path exeDirPath() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
    if (n == 0) return {};
    return std::filesystem::path(buf).parent_path();
}

bool ensureLoadedLocked(NgRuntime& rt) {
    std::string curEnv = getEnvStr("LAB_NGSPICE_DLL");
    if (rt.attempted && curEnv == rt.envSnapshot) return rt.loaded;

    rt.attempted = true;
    rt.envSnapshot = curEnv;
    rt.loaded = false;
    rt.info = NgspiceInfo{};
    rt.logLines.clear();
    rt.exitRequested = false;

    std::vector<std::filesystem::path> candidates;
    if (!curEnv.empty()) {
        candidates.emplace_back(utf8ToWide(curEnv));
    } else {
        auto ed = exeDirPath();
        if (!ed.empty()) candidates.push_back(ed / L"ngspice.dll");
        candidates.emplace_back(L"D:\\DevTools\\ngspice\\dll\\Spice64_dll\\dll-vs\\ngspice.dll");
        candidates.emplace_back(L"D:\\DevTools\\ngspice\\bin\\ngspice.dll");
        std::string localApp = getEnvStr("LOCALAPPDATA");
        if (!localApp.empty()) {
            candidates.push_back(std::filesystem::path(utf8ToWide(localApp)) / L"Programs" / L"KiCad" / L"10.0" / L"bin" / L"ngspice.dll");
        }
        std::string progFiles = getEnvStr("ProgramFiles");
        if (!progFiles.empty()) {
            candidates.push_back(std::filesystem::path(utf8ToWide(progFiles)) / L"KiCad" / L"10.0" / L"bin" / L"ngspice.dll");
        }
    }

    std::filesystem::path chosen;
    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(c, ec) && std::filesystem::is_regular_file(c, ec)) {
            chosen = c;
            break;
        }
    }
    if (chosen.empty()) {
        rt.info.error = curEnv.empty()
            ? "ngspice.dll no encontrada en rutas autorizadas"
            : ("LAB_NGSPICE_DLL no existe: " + curEnv);
        return false;
    }

    // Configurar SPICE_SCRIPTS si existe spinit junto al paquete (habilita codemodels XSPICE sin avisos)
    auto parentDir = chosen.parent_path();
    auto scriptsDir = parentDir.parent_path() / L"share" / L"ngspice" / L"scripts";
    std::error_code ec;
    if (std::filesystem::exists(scriptsDir / L"spinit", ec)) {
        SetEnvironmentVariableW(L"SPICE_SCRIPTS", scriptsDir.c_str());
    }

    HMODULE h = LoadLibraryExW(chosen.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        rt.info.error = "LoadLibraryExW fallo para " + wideToUtf8(chosen.wstring())
            + " (err=" + std::to_string(GetLastError()) + ")";
        return false;
    }

    auto fnInit = reinterpret_cast<NgInitFn>(GetProcAddress(h, "ngSpice_Init"));
    auto fnCmd = reinterpret_cast<NgCmdFn>(GetProcAddress(h, "ngSpice_Command"));
    auto fnCirc = reinterpret_cast<NgCircFn>(GetProcAddress(h, "ngSpice_Circ"));
    auto fnGetVec = reinterpret_cast<NgGetVecFn>(GetProcAddress(h, "ngGet_Vec_Info"));
    auto fnCurPlot = reinterpret_cast<NgCurPlotFn>(GetProcAddress(h, "ngSpice_CurPlot"));
    if (!fnInit || !fnCmd || !fnCirc || !fnGetVec) {
        FreeLibrary(h);
        rt.info.error = "ngspice.dll no exporta API compartida completa";
        return false;
    }

    rt.mod = h;
    rt.fnInit = fnInit;
    rt.fnCmd = fnCmd;
    rt.fnCirc = fnCirc;
    rt.fnGetVec = fnGetVec;
    rt.fnCurPlot = fnCurPlot;

    rt.logLines.clear();
    int irc = rt.fnInit(&cbSendChar, &cbSendStat, &cbControlledExit, nullptr, nullptr, nullptr, &rt);
    if (irc != 0) {
        rt.info.error = "ngSpice_Init devolvio codigo " + std::to_string(irc);
        return false;
    }

    rt.logLines.clear();
    char cmdVer[] = "version -f";
    rt.fnCmd(cmdVer);
    std::string ver = "ngspice";
    for (const auto& l : rt.logLines) {
        auto pos = l.find("ngspice-");
        if (pos != std::string::npos) {
            size_t end = pos;
            while (end < l.size() && !std::isspace(static_cast<unsigned char>(l[end]))) ++end;
            ver = l.substr(pos, end - pos);
            break;
        }
    }

    rt.loaded = true;
    rt.info.available = true;
    rt.info.version = ver;
    rt.info.dllPath = wideToUtf8(chosen.wstring());
    rt.info.error.clear();
    return true;
}
#else
bool ensureLoadedLocked(NgRuntime& rt) {
    rt.attempted = true;
    rt.loaded = false;
    rt.info.error = "Carga dinamica ngspice implementada para Windows";
    return false;
}
#endif

bool runNetlistLocked(NgRuntime& rt, const std::string& netlist, std::string& errOut) {
    rt.logLines.clear();
    rt.exitRequested = false;

    char cmdDestroy[] = "destroy all";
    rt.fnCmd(cmdDestroy);
    char cmdRem[] = "remcirc";
    rt.fnCmd(cmdRem);

    std::vector<std::string> lines;
    std::istringstream iss(netlist);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    std::vector<char*> argv;
    argv.reserve(lines.size() + 1);
    for (auto& s : lines) argv.push_back(s.data());
    argv.push_back(nullptr);

    rt.logLines.clear();
    int crc = rt.fnCirc(argv.data());
    if (crc != 0) {
        errOut = "ngSpice_Circ fallo (" + std::to_string(crc) + ")";
        return false;
    }
    char cmdRun[] = "run";
    int rrc = rt.fnCmd(cmdRun);
    if (rrc != 0 || rt.exitRequested) {
        std::ostringstream detail;
        detail << "ngspice run fallo (rc=" << rrc << ")";
        for (const auto& l : rt.logLines) {
            if (l.find("Error") != std::string::npos || l.find("stderr") != std::string::npos) {
                detail << " | " << l;
                break;
            }
        }
        errOut = detail.str();
        return false;
    }
    return true;
}

// ngGet_Vec_Info reuses its descriptor on the next lookup. Snapshot it
// immediately. The sample arrays belong to the current plot and remain valid
// under the runtime lock until another command replaces/destroys that plot.
std::optional<VectorInfo> getVecAnyLocked(NgRuntime& rt, const std::string& name) {
    std::string copy = name;
    VectorInfo* vi = rt.fnGetVec(copy.data());
    if (vi && vi->v_length > 0 && (vi->v_realdata || vi->v_compdata)) return *vi;
    return std::nullopt;
}

std::optional<VectorInfo> getNodeVecAnyLocked(NgRuntime& rt, const std::string& origNode) {
    std::string san = spiceSanitizeNode(origNode);
    if (auto v = getVecAnyLocked(rt, san)) return v;
    return getVecAnyLocked(rt, "v(" + san + ")");
}

VectorInfo* getVecLocked(NgRuntime& rt, const std::string& name) {
    std::string copy = name;
    VectorInfo* vi = rt.fnGetVec(copy.data());
    if (vi && vi->v_realdata && vi->v_length > 0) return vi;
    return nullptr;
}

VectorInfo* getNodeVecLocked(NgRuntime& rt, const std::string& origNode) {
    std::string san = spiceSanitizeNode(origNode);
    if (auto* v = getVecLocked(rt, san)) return v;
    return getVecLocked(rt, "v(" + san + ")");
}

VectorInfo* getRawNodeVecLocked(NgRuntime& rt, const std::string& rawNode) {
    if (auto* v = getVecLocked(rt, rawNode)) return v;
    return getVecLocked(rt, "v(" + rawNode + ")");
}

Solution solveDCRawLocked(NgRuntime& rt, const std::vector<Element>& elements, std::string& errOut) {
    Solution sol;
    std::string net = buildSpiceNetlist(elements, 0.0, 0, true, "Lab DC OP");
    if (!runNetlistLocked(rt, net, errOut)) {
        sol.ok = false;
        return sol;
    }
    sol.ok = true;
    sol.converged = true;
    sol.nodeV["0"] = 0.0;
    for (const auto& e : elements) {
        for (const std::string& nm : {e.a, e.b, e.c, e.d, e.e}) {
            if (nm.empty() || nm == "0") continue;
            if (sol.nodeV.count(nm)) continue;
            if (auto* vi = getNodeVecLocked(rt, nm)) {
                sol.nodeV[nm] = vi->v_realdata[0];
            } else {
                sol.nodeV[nm] = 0.0;
            }
        }
        if (e.kind == Element::Kind::VSource) {
            std::string bname = "v_" + spiceSanitizeId(e.id) + "#branch";
            if (auto* bi = getVecLocked(rt, bname)) {
                sol.branch[e.id] = bi->v_realdata[0];
            } else {
                sol.branch[e.id] = 0.0;
            }
        }
    }
    return sol;
}

std::vector<Element> applyDcLimitsLocked(NgRuntime& rt,
                                         const std::vector<Element>& elements,
                                         Solution& outSol,
                                         std::string& errOut) {
    std::vector<Element> els = elements;
    outSol = solveDCRawLocked(rt, els, errOut);
    if (!outSol.ok) return els;

    std::vector<std::string> limitedAll;
    for (int round = 0; round < 4; ++round) {
        bool changed = false;
        std::vector<Element> next;
        next.reserve(els.size());
        for (auto e : els) {
            bool already = std::find(limitedAll.begin(), limitedAll.end(), e.id) != limitedAll.end();
            if (e.kind == Element::Kind::VSource && e.ilimit && !already) {
                double supplied = -(outSol.branch.count(e.id) ? outSol.branch.at(e.id) : 0.0);
                if (std::fabs(supplied) > *e.ilimit) {
                    Element is;
                    is.id = e.id; is.kind = Element::Kind::ISource; is.a = e.a; is.b = e.b;
                    is.I = -(*e.ilimit) * (supplied >= 0.0 ? 1.0 : -1.0);
                    next.push_back(is);
                    limitedAll.push_back(e.id);
                    changed = true;
                    continue;
                }
            }
            next.push_back(e);
        }
        if (!changed) break;
        els = std::move(next);
        outSol = solveDCRawLocked(rt, els, errOut);
        if (!outSol.ok) break;
    }
    outSol.limited = limitedAll;

    // Calcular corrientes por elemento (mismo convenio que engine.cpp)
    for (const auto& e : elements) {
        double va = outSol.V(e.a), vb = outSol.V(e.b);
        switch (e.kind) {
            case Element::Kind::Resistor: outSol.currents[e.id] = (va - vb) / std::max(1e-9, e.R); break;
            case Element::Kind::Capacitor: outSol.currents[e.id] = 0.0; break;
            case Element::Kind::Inductor: outSol.currents[e.id] = (va - vb) * 1e5; break;
            case Element::Kind::Diode: {
                double arg = std::max(-100.0, std::min(100.0, (va - vb) / (e.n * kVt)));
                outSol.currents[e.id] = e.Is * (std::exp(arg) - 1.0);
                break;
            }
            case Element::Kind::Zener: {
                const double vd = va - vb;
                const double vz = std::max(1.5, e.Vz);
                outSol.currents[e.id] = e.Is * (std::exp(std::clamp(vd / (e.n * kVt), -80.0, 45.0)) - 1.0)
                                      - 1e-3 * std::exp(std::clamp((-vd - vz) / (2.0 * kVt), -80.0, 40.0));
                break;
            }
            case Element::Kind::BjtNpn:
            case Element::Kind::BjtPnp: {
                const double pol = (e.kind == Element::Kind::BjtNpn) ? 1.0 : -1.0;
                const double isB = (e.Is > 0.0 && e.Is < 1e-11) ? e.Is : 1e-14;
                const double vc = outSol.V(e.a), vb2 = outSol.V(e.b), ve = outSol.V(e.c);
                const double iF = isB * (std::exp(std::clamp(pol * (vb2 - ve) / kVt, -80.0, 38.0)) - 1.0);
                const double iR = isB * (std::exp(std::clamp(pol * (vb2 - vc) / kVt, -80.0, 38.0)) - 1.0);
                outSol.currents[e.id] = pol * (iF - iR * (1.0 + 1.0 / std::max(0.5, e.betaR)));
                break;
            }
            case Element::Kind::Nmos: {
                const double vd = outSol.V(e.a), vg = outSol.V(e.b), vs = outSol.V(e.c);
                const double vgs = vg - vs, vds = vd - vs;
                if (vds >= 0.0 && vgs > e.vth) {
                    const double vov = vgs - e.vth;
                    outSol.currents[e.id] = (vds < vov)
                        ? e.kp * (vov * vds - 0.5 * vds * vds) * (1.0 + e.lambda * vds)
                        : 0.5 * e.kp * vov * vov * (1.0 + e.lambda * vds);
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Pmos: {
                const double vd = outSol.V(e.a), vg = outSol.V(e.b), vs = outSol.V(e.c);
                const double vtp = std::fabs(e.vth);
                const double vsg = vs - vg, vsd = vs - vd;
                if (vsd >= 0.0 && vsg > vtp) {
                    const double vov = vsg - vtp;
                    const double isd = (vsd < vov)
                        ? e.kp * (vov * vsd - 0.5 * vsd * vsd) * (1.0 + e.lambda * vsd)
                        : 0.5 * e.kp * vov * vov * (1.0 + e.lambda * vsd);
                    outSol.currents[e.id] = -isd;
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Vccs:
                outSol.currents[e.id] = e.gain * (outSol.V(e.c) - outSol.V(e.d));
                break;
            case Element::Kind::Vcvs: {
                const std::string bname = "e_" + spiceSanitizeId(e.id) + "#branch";
                if (auto* bi = getVecLocked(rt, bname)) outSol.currents[e.id] = -bi->v_realdata[0];
                else outSol.currents[e.id] = 0.0;
                break;
            }
            case Element::Kind::Ccvs: {
                const std::string bname = "h_" + spiceSanitizeId(e.id) + "#branch";
                if (auto* bi = getVecLocked(rt, bname)) outSol.currents[e.id] = -bi->v_realdata[0];
                else outSol.currents[e.id] = 0.0;
                break;
            }
            case Element::Kind::Cccs: {
                const std::string sid = spiceSanitizeId(e.id);
                std::string sname = (!e.c.empty() || !e.d.empty())
                    ? ("vsense_" + sid + "#branch")
                    : ("v_" + spiceSanitizeId(e.ctrlId) + "#branch");
                if (auto* bi = getVecLocked(rt, sname)) outSol.currents[e.id] = e.gain * bi->v_realdata[0];
                else outSol.currents[e.id] = 0.0;
                break;
            }
            case Element::Kind::Transformer:
                outSol.currents[e.id] = (va - vb) / std::max(1e-3, e.rWinding);
                break;
            case Element::Kind::Scr: {
                const std::string sid = spiceSanitizeId(e.id);
                const std::string nMid = "scr_m_" + sid;
                auto* vMid = getRawNodeVecLocked(rt, nMid);
                const double vm = vMid ? vMid->v_realdata[0] : vb;
                const double rOff = 1e7;
                const double iLeak = (va - vb) / rOff;
                const double veb = va - vm;
                const double iPnp = 1e-12 * (std::exp(std::clamp(veb / kVt, -80.0, 38.0)) - 1.0);
                outSol.currents[e.id] = iPnp + iLeak;
                break;
            }
            case Element::Kind::PvCell: {
                const PvModelParams pm = computePvModelParams(e);
                const std::string pInt = "pv_int_" + spiceSanitizeId(e.id);
                if (auto* vi = getRawNodeVecLocked(rt, pInt)) {
                    outSol.currents[e.id] = (vi->v_realdata[0] - va) / pm.rSeriesOhm;
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::OpAmp: {
                const std::string oInt = "oa_int_" + spiceSanitizeId(e.id);
                if (auto* vi = getRawNodeVecLocked(rt, oInt)) {
                    outSol.currents[e.id] = (vi->v_realdata[0] - outSol.V(e.c)) / std::max(1.0, e.rout);
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::LogicGate: {
                const std::string gInt = "g_int_" + spiceSanitizeId(e.id);
                if (auto* vi = getRawNodeVecLocked(rt, gInt)) {
                    outSol.currents[e.id] = (vi->v_realdata[0] - outSol.V(e.c)) / 50.0;
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Ne555: {
                const std::string oInt = "o555_" + spiceSanitizeId(e.id);
                if (auto* vi = getRawNodeVecLocked(rt, oInt)) {
                    outSol.currents[e.id] = (vi->v_realdata[0] - outSol.V(e.c)) / 50.0;
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::JfetN: {
                const double vd = outSol.V(e.a), vg = outSol.V(e.b), vs = outSol.V(e.c);
                const double vgs = vg - vs, vds = vd - vs;
                const double vp = -std::max(0.5, std::fabs(e.vth > 0.0 ? e.vth : 2.5));
                const double beta = std::max(1e-5, e.kp > 0.0 ? e.kp : 1.5e-3);
                if (vds >= 0.0 && vgs > vp) {
                    const double vov = vgs - vp;
                    outSol.currents[e.id] = (vds < vov)
                        ? beta * (2.0 * vov * vds - vds * vds) * (1.0 + e.lambda * vds)
                        : beta * vov * vov * (1.0 + e.lambda * vds);
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Varactor:
            case Element::Kind::SchottkyDiode: {
                const double nEff = std::max(0.5, e.n);
                const double arg = std::clamp((va - vb) / (nEff * kVt), -80.0, 45.0);
                outSol.currents[e.id] = e.Is * (std::exp(arg) - 1.0);
                break;
            }
            case Element::Kind::Photodiode: {
                const std::string pInt = "pd_int_" + spiceSanitizeId(e.id);
                const double rs = std::max(0.1, e.rSeries > 0.0 ? e.rSeries : 5.0);
                if (auto* vi = getRawNodeVecLocked(rt, pInt)) {
                    outSol.currents[e.id] = (vi->v_realdata[0] - va) / rs;
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::TunnelDiode: {
                const double v = va - vb;
                const double ip = std::max(1e-6, e.tunnelIp);
                const double vp = std::max(1e-3, e.tunnelVp);
                const double iv = std::max(1e-7, e.tunnelIv);
                const double vv = std::max(vp * 2.0, e.tunnelVv);
                const double nVt = std::max(0.5, e.n) * kVt;
                const double isD = std::max(1e-12, e.Is);
                if (v >= 0.0) {
                    outSol.currents[e.id] = ip * (v / vp) * std::exp(1.0 - std::min(60.0, v / vp))
                                          + iv * (std::exp(std::min(20.0, 3.0 * (v - vv))) - std::exp(-3.0 * vv))
                                          + isD * (std::exp(std::min(38.0, v / nVt)) - 1.0);
                } else {
                    outSol.currents[e.id] = (ip * std::exp(1.0) / vp) * v;
                }
                break;
            }
            case Element::Kind::AnalogSwitch: {
                const double vc = outSol.V(e.c);
                const double vd = e.d.empty() ? 5.0 : outSol.V(e.d);
                const double vs = e.e.empty() ? 0.0 : outSol.V(e.e);
                const double s = 0.5 * (1.0 + std::tanh((vc - 0.5 * (vd + vs)) / 0.15));
                outSol.currents[e.id] = (va - vb) * (s / std::max(1.0, e.rOn) + 1.0 / std::max(1e3, e.rOff));
                break;
            }
            case Element::Kind::Regulator: {
                const std::string rInt = "reg_int_" + spiceSanitizeId(e.id);
                const double rOut = std::max(0.01, e.rout > 0.0 ? std::min(e.rout, 1.0) : 0.02);
                if (auto* vi = getRawNodeVecLocked(rt, rInt)) {
                    outSol.currents[e.id] = (vi->v_realdata[0] - outSol.V(e.c)) / rOut;
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Igbt: {
                const double vc = outSol.V(e.a), vg = outSol.V(e.b), ve = outSol.V(e.c);
                const double vce = vc - ve, vge = vg - ve;
                const double vth = std::max(0.5, e.vth);
                const double kp = std::max(1e-4, e.kp);
                const double vKnee = std::clamp(e.vDrop > 0.0 ? e.vDrop : 1.2, 0.3, 3.0);
                const double lam = std::max(0.0, e.lambda);
                if (vge > vth && vce > 0.0) {
                    const double vEff = (vce > 2.25) ? (vce - 0.75)
                        : (0.05 * std::log(1.0 + std::exp(std::max(-30.0, (vce - 0.75) / 0.05))));
                    outSol.currents[e.id] = 0.5 * kp * (vge - vth) * (vge - vth)
                                          * std::tanh(vEff / vKnee) * (1.0 + lam * vce);
                } else {
                    outSol.currents[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Triac: {
                const std::string sid = spiceSanitizeId(e.id);
                auto* vA1 = getRawNodeVecLocked(rt, "tr_a1_" + sid);
                auto* vA2 = getRawNodeVecLocked(rt, "tr_a2_" + sid);
                const double i1 = vA1
                    ? 1e-12 * (std::exp(std::clamp((va - vA1->v_realdata[0]) / kVt, -80.0, 40.0)) - 1.0)
                    : 0.0;
                const double i2 = vA2
                    ? 1e-12 * (std::exp(std::clamp((vA2->v_realdata[0] - va) / kVt, -80.0, 40.0)) - 1.0)
                    : 0.0;
                outSol.currents[e.id] = i1 - i2 + (va - vb) / 1e7;
                break;
            }
            case Element::Kind::ISource: outSol.currents[e.id] = e.I; break;
            case Element::Kind::VSource: {
                bool isLim = std::find(limitedAll.begin(), limitedAll.end(), e.id) != limitedAll.end();
                if (isLim && e.ilimit) {
                    double sign = 1.0;
                    for (const auto& curEl : els) {
                        if (curEl.id == e.id && curEl.kind == Element::Kind::ISource) {
                            sign = (curEl.I <= 0.0) ? 1.0 : -1.0;
                            break;
                        }
                    }
                    outSol.currents[e.id] = sign * (*e.ilimit);
                } else {
                    outSol.currents[e.id] = -(outSol.branch.count(e.id) ? outSol.branch.at(e.id) : 0.0);
                }
                break;
            }
        }
    }
    return els;
}

double interpSample(const double* ts, const double* ys, int n, double tTarget, int& hint) {
    if (n <= 0) return 0.0;
    if (tTarget <= ts[0] || n == 1) return ys[0];
    if (tTarget >= ts[n - 1]) return ys[n - 1];
    while (hint + 1 < n && ts[hint + 1] < tTarget) ++hint;
    while (hint > 0 && ts[hint] > tTarget) --hint;
    double t0 = ts[hint], t1 = ts[hint + 1];
    double dt = t1 - t0;
    if (dt <= 1e-30) return ys[hint];
    double alpha = (tTarget - t0) / dt;
    return ys[hint] + alpha * (ys[hint + 1] - ys[hint]);
}

} // namespace

NgspiceInfo probeNgspice() {
    auto& rt = runtime();
    std::lock_guard<std::mutex> lk(rt.mtx);
    ensureLoadedLocked(rt);
    return rt.info;
}

Solution solveDCNgspice(const std::vector<Element>& elements, std::string* errOut) {
    auto& rt = runtime();
    std::lock_guard<std::mutex> lk(rt.mtx);
    Solution sol;
    if (!ensureLoadedLocked(rt)) {
        if (errOut) *errOut = rt.info.error;
        return sol;
    }
    if (elements.empty()) {
        sol.ok = true;
        sol.converged = true;
        sol.nodeV["0"] = 0.0;
        return sol;
    }
    std::string err;
    applyDcLimitsLocked(rt, elements, sol, err);
    if (errOut && !err.empty()) *errOut = err;
    return sol;
}

TransientResult solveTransientNgspice(const std::vector<Element>& elements,
                                      double tEnd,
                                      int steps,
                                      const std::vector<std::string>& watchNodes,
                                      std::string* errOut) {
    auto& rt = runtime();
    std::lock_guard<std::mutex> lk(rt.mtx);
    TransientResult tr;
    const auto failure = [&](const std::string& message) {
        TransientResult failed;
        failed.error = message;
        failed.final.converged = false;
        if (errOut) *errOut = message;
        return failed;
    };
    if (steps <= 0 || steps == (std::numeric_limits<int>::max)() ||
        !std::isfinite(tEnd) || !(tEnd / steps > 0.0))
        return failure("ngspice: malla temporal invalida");
    tr.tEnd = tEnd;
    tr.steps = steps;
    tr.dt = steps > 0 ? tEnd / static_cast<double>(steps) : 0.0;

    if (!ensureLoadedLocked(rt)) {
        tr.ok = false;
        tr.error = rt.info.error;
        if (errOut) *errOut = rt.info.error;
        return tr;
    }
    if (elements.empty()) {
        tr.ok = true;
        tr.final.ok = true;
        tr.final.nodeV["0"] = 0.0;
        for (const auto& wn : watchNodes) tr.traces[wn].assign(static_cast<size_t>(steps + 1), 0.0);
        return tr;
    }

    // Determinar fuentes limitadas en CC antes de correr .tran (preserva límite en cortos CC)
    std::string err;
    Solution dcSol;
    bool hasLimitedCheck = false;
    for (const auto& e : elements) if (e.kind == Element::Kind::VSource && e.ilimit) { hasLimitedCheck = true; break; }
    std::vector<Element> activeEls = elements;
    if (hasLimitedCheck) {
        activeEls = applyDcLimitsLocked(rt, elements, dcSol, err);
        if (!dcSol.ok || !dcSol.converged)
            return failure(err.empty() ? "ngspice: no se pudo determinar CV/CC" : err);
        tr.limited = dcSol.limited;
    }

    std::string net = buildSpiceNetlist(activeEls, tEnd, steps, false, "Lab Transient");
    if (!runNetlistLocked(rt, net, err)) {
        tr.ok = false;
        tr.error = err;
        if (errOut) *errOut = err;
        return tr;
    }

    auto readTimeCoverage = [&](VectorInfo*& outVec, bool& outMissingStart, bool& outMissingEnd) -> bool {
        outVec = getVecLocked(rt, "time");
        if (!outVec || outVec->v_length < 2) return false;
        const int len = outVec->v_length;
        const double* data = outVec->v_realdata;
        const double tol = tEnd * 1.e-10;
        outMissingStart = data[0] < -tol || data[0] > tr.dt + tol;
        outMissingEnd = data[len - 1] < tEnd - tol;
        return true;
    };

    VectorInfo* tVec = nullptr;
    bool missingStart = false, missingEnd = false;
    if (!readTimeCoverage(tVec, missingStart, missingEnd)) {
        tr.ok = false;
        tr.error = "ngspice no devolvio vector 'time' valido";
        if (errOut) *errOut = tr.error;
        return tr;
    }

    const auto emitted = [&](std::string_view literal) {
        return std::any_of(rt.logLines.begin(), rt.logLines.end(), [&](const std::string& line) {
            return line.find(literal) != std::string::npos;
        });
    };

    // Stiff switching diode/capacitor circuits (e.g. full-wave bridge + bulk filter) can hit
    // trapezoidal "Timestep too small" on the default options. Retry the exact unmodified nominal
    // circuit using Gear-2 stiff integration options (zero topology modifications, zero fallback).
    if ((missingStart || missingEnd) && (emitted("Timestep too small") || emitted("simulation(s) aborted"))) {
        static const std::string kDefaultOpts =
            ".options gmin=1e-12 rshunt=1e12 reltol=1e-4 abstol=1e-12 vntol=1e-6";
        const std::size_t pos = net.find(kDefaultOpts);
        if (pos != std::string::npos) {
            const std::vector<std::string> retryOpts = {
                ".options method=gear maxord=2 itl4=100 trtol=7 gmin=1e-10 rshunt=1e11 reltol=1e-3 abstol=1e-10 vntol=1e-5",
                ".options method=gear maxord=2 itl4=200 trtol=7 gmin=1e-9 rshunt=1e10 reltol=2e-3 abstol=1e-9 vntol=1e-4"
            };
            for (const auto& ro : retryOpts) {
                std::string retryNet = net;
                retryNet.replace(pos, kDefaultOpts.size(), ro);
                std::string retryErr;
                if (runNetlistLocked(rt, retryNet, retryErr)) {
                    VectorInfo* retryVec = nullptr;
                    bool rMissStart = false, rMissEnd = false;
                    if (readTimeCoverage(retryVec, rMissStart, rMissEnd) && !rMissStart && !rMissEnd) {
                        tVec = retryVec;
                        missingStart = false;
                        missingEnd = false;
                        break;
                    }
                    if (retryVec) {
                        tVec = retryVec;
                        missingStart = rMissStart;
                        missingEnd = rMissEnd;
                    }
                }
            }
        }
    }

    const int ngLen = tVec->v_length;
    const double* ts = tVec->v_realdata;
    if (missingStart || missingEnd) {
        // ngSpice_Command("run") can return 0 for a partial plot left by an
        // aborted solver. Classify the callback message without exposing its
        // arbitrary net/node names, and never interpolate over the missing tail.
        const char* category = emitted("Timestep too small") ? "paso_minimo"
            : emitted("simulation(s) aborted") ? "aborto_transitorio" : "sin_indicio_de_aborto";
        std::ostringstream detail;
        detail.imbue(std::locale::classic());
        detail << std::setprecision(std::numeric_limits<double>::max_digits10)
               << "ngspice: cobertura temporal incompleta"
               << " | categoria=" << category
               << " | falta_inicio=" << missingStart << " | falta_final=" << missingEnd
               << " | muestras=" << ngLen << " | t0_s=" << ts[0]
               << " | t_final_s=" << ts[ngLen - 1]
               << " | t_solicitado_s=" << tEnd << " | paso_s=" << tr.dt;
        return failure(detail.str());
    }
    for (int i = 0; i < ngLen; ++i)
        if (!std::isfinite(ts[i]) || (i && ts[i] < ts[i-1]))
            return failure("ngspice: malla temporal no finita o desordenada");

    tr.final.ok = true;
    tr.final.converged = true;
    tr.final.nodeV["0"] = 0.0;

    for (const auto& wn : watchNodes) {
        if (wn.empty()) continue;
        if (wn == "0") {
            tr.traces[wn].assign(static_cast<size_t>(steps + 1), 0.0);
            continue;
        }
        VectorInfo* vVec = getNodeVecLocked(rt, wn);
        if (!vVec) continue; // an unstamped optional contact is not a zero-volt vector
        if (vVec->v_length != ngLen) return failure("ngspice: traza incompleta de " + wn);
        auto& dst = tr.traces[wn];
        dst.resize(static_cast<size_t>(steps + 1));
        const double* ys = vVec->v_realdata;
        if (!std::all_of(ys, ys + ngLen, [](double v) { return std::isfinite(v); }))
            return failure("ngspice: traza no finita de " + wn);
        int hint = 0;
        for (int k = 0; k <= steps; ++k) {
            double tk = static_cast<double>(k) * tr.dt;
            dst[static_cast<size_t>(k)] = interpSample(ts, ys, ngLen, tk, hint);
            if (!std::isfinite(dst[static_cast<size_t>(k)]))
                return failure("ngspice: interpolacion no finita de " + wn);
        }
        tr.final.nodeV[wn] = dst.back();
    }

    tr.ok = true;
    return tr;
}

AcSweepResult solveACNgspice(const std::vector<Element>& elements,
                             const std::string& inputSourceId,
                             const std::string& outputNode,
                             double fStartHz,
                             double fStopHz,
                             int pointsPerDecade,
                             std::string* errOut) {
    auto& rt = runtime();
    std::lock_guard<std::mutex> lk(rt.mtx);
    AcSweepResult res;
    if (!std::isfinite(fStartHz) || !std::isfinite(fStopHz) ||
        fStartHz <= 0.0 || fStopHz <= fStartHz || pointsPerDecade <= 0) {
        res.ok = false;
        res.error = "Rango de frecuencia AC invalido";
        if (errOut) *errOut = res.error;
        return res;
    }
    if (!ensureLoadedLocked(rt)) {
        res.ok = false;
        res.error = rt.info.error;
        if (errOut) *errOut = res.error;
        return res;
    }
    std::string err;
    const Element* input = nullptr;
    for (const auto& e : elements) {
        if (e.id != inputSourceId ||
            (e.kind != Element::Kind::VSource && e.kind != Element::Kind::ISource)) continue;
        if (input) {
            res.error = "Fuente de excitacion AC ambigua: " + inputSourceId;
            if (errOut) *errOut = res.error;
            return res;
        }
        input = &e;
    }
    if (!input || outputNode.empty()) {
        res.error = !input ? "Fuente de excitacion AC no encontrada: " + inputSourceId
                           : "Nodo de salida AC vacio";
        if (errOut) *errOut = res.error;
        return res;
    }
    std::string net = buildSpiceAcNetlist(elements, inputSourceId, fStartHz, fStopHz, pointsPerDecade, "Lab AC Bode");
    if (!runNetlistLocked(rt, net, err)) {
        res.ok = false;
        res.error = err;
        if (errOut) *errOut = err;
        return res;
    }
    const auto fVec = getVecAnyLocked(rt, "frequency");
    // SPICE has no voltage vector for node zero. A named "GND" is not zero.
    const auto ground = [](const std::string& node) { return node.empty() || node == "0"; };
    const auto nodeVec = [&](const std::string& node) -> std::optional<VectorInfo> {
        return ground(node) ? std::nullopt : getNodeVecAnyLocked(rt, node);
    };
    const auto vVec = nodeVec(outputNode);
    const bool current = input->kind == Element::Kind::ISource;
    const auto branch = current ? std::nullopt :
        getVecAnyLocked(rt, "v_" + spiceSanitizeId(inputSourceId) + "#branch");
    const auto va = current ? nodeVec(input->a) : std::nullopt;
    const auto vb = current ? nodeVec(input->b) : std::nullopt;
    const auto valid = [&](const std::optional<VectorInfo>& v) {
        return v && fVec && v->v_length == fVec->v_length && (v->v_compdata || v->v_realdata);
    };
    if (!valid(fVec) || fVec->v_length <= 0 || (!ground(outputNode) && !valid(vVec)) ||
        (!current && !valid(branch)) ||
        (current && ((!ground(input->a) && !valid(va)) || (!ground(input->b) && !valid(vb))))) {
        res.ok = false;
        res.error = "ngspice no devolvio vectores AC validos para " + outputNode;
        if (errOut) *errOut = res.error;
        return res;
    }
    const auto sample = [](const std::optional<VectorInfo>& v, int i) -> std::complex<double> {
        if (!v) return {}; // only a verified ground terminal
        if (v->v_compdata) return {v->v_compdata[i].cx_real, v->v_compdata[i].cx_imag};
        return {v->v_realdata[i], 0.};
    };

    const int n = fVec->v_length;
    res.points.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        double fHz = fVec->v_realdata ? fVec->v_realdata[i]
                                      : (fVec->v_compdata ? fVec->v_compdata[i].cx_real : 0.0);
        const auto gain = sample(vVec, i);
        if (!std::isfinite(fHz) || fHz <= 0.0 ||
            (!res.points.empty() && fHz <= res.points.back().freqHz) ||
            !std::isfinite(gain.real()) || !std::isfinite(gain.imag())) {
            res.ok = false;
            res.points.clear();
            res.error = "ngspice: frecuencia o ganancia AC invalida para " + outputNode;
            if (errOut) *errOut = res.error;
            return res;
        }
        AcSweepPoint pt;
        pt.freqHz = fHz;
        pt.gain = gain;
        pt.magDb = 20.0 * std::log10(std::max(1e-15, std::abs(gain)));
        pt.phaseDeg = std::atan2(gain.imag(), gain.real()) * (180.0 / 3.14159265358979323846);
        if (current) {
            pt.inputImpedance = sample(vb, i) - sample(va, i);
        } else {
            const auto iIn = -sample(branch, i);
            pt.inputImpedance = (std::abs(iIn) > 1e-15)
                ? (std::complex<double>(1.0, 0.0) / iIn)
                : std::complex<double>(1e12, 0.0);
        }
        if (!std::isfinite(pt.inputImpedance.real()) || !std::isfinite(pt.inputImpedance.imag())) {
            res.points.clear();
            res.error = "ngspice: impedancia AC no finita para " + inputSourceId;
            if (errOut) *errOut = res.error;
            return res;
        }
        res.points.push_back(pt);
    }
    computeAcSweepMetrics(res);
    res.ok = true;
    return res;
}

} // namespace lab
