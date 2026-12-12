#include "ngspice_backend.h"
#include "spice_netlist.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <mutex>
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

Solution solveDCRawLocked(NgRuntime& rt, const std::vector<Element>& elements, std::string& errOut) {
    Solution sol;
    std::string net = buildSpiceNetlist(elements, 0.0, 0, true, "TEC DC OP");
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
            case Element::Kind::OpAmp:
            case Element::Kind::LogicGate:
            case Element::Kind::Ne555:
                outSol.currents[e.id] = 0.0;
                break;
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
        tr.limited = dcSol.limited;
    }

    std::string net = buildSpiceNetlist(activeEls, tEnd, steps, false, "TEC Transient");
    if (!runNetlistLocked(rt, net, err)) {
        tr.ok = false;
        tr.error = err;
        if (errOut) *errOut = err;
        return tr;
    }

    VectorInfo* tVec = getVecLocked(rt, "time");
    if (!tVec || tVec->v_length < 2) {
        tr.ok = false;
        tr.error = "ngspice no devolvio vector 'time' valido";
        if (errOut) *errOut = tr.error;
        return tr;
    }
    const int ngLen = tVec->v_length;
    const double* ts = tVec->v_realdata;

    tr.final.ok = true;
    tr.final.converged = true;
    tr.final.nodeV["0"] = 0.0;

    for (const auto& wn : watchNodes) {
        auto& dst = tr.traces[wn];
        dst.assign(static_cast<size_t>(steps + 1), 0.0);
        if (wn.empty() || wn == "0") continue;
        VectorInfo* vVec = getNodeVecLocked(rt, wn);
        if (!vVec || vVec->v_length != ngLen) continue;
        const double* ys = vVec->v_realdata;
        int hint = 0;
        for (int k = 0; k <= steps; ++k) {
            double tk = static_cast<double>(k) * tr.dt;
            dst[static_cast<size_t>(k)] = interpSample(ts, ys, ngLen, tk, hint);
        }
        tr.final.nodeV[wn] = dst.back();
    }

    tr.ok = true;
    return tr;
}

} // namespace lab
