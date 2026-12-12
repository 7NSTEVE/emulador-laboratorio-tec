#include "spice_netlist.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace lab {
namespace {

std::string fmtSci(double v) {
    if (!std::isfinite(v)) return "0";
    std::ostringstream os;
    os << std::setprecision(12) << v;
    return os.str();
}

} // namespace

std::string spiceSanitizeNode(const std::string& node) {
    if (node.empty() || node == "0") return "0";
    std::string out;
    out.reserve(node.size() + 2);
    for (unsigned char ch : node) {
        if (std::isalnum(ch)) out.push_back(static_cast<char>(std::tolower(ch)));
        else out.push_back('_');
    }
    if (out == "0") return "n_0";
    return out;
}

std::string spiceSanitizeId(const std::string& id) {
    std::string out;
    out.reserve(id.size() + 2);
    for (unsigned char ch : id) {
        if (std::isalnum(ch)) out.push_back(static_cast<char>(std::tolower(ch)));
        else out.push_back('_');
    }
    return out.empty() ? std::string("x") : out;
}

std::string buildSpiceNetlist(const std::vector<Element>& elements,
                              double tEnd,
                              int steps,
                              bool forDcOp,
                              const std::string& title) {
    std::ostringstream os;
    os << "* " << title << "\n";
    os << "* Generado automaticamente desde el modelo canonico C++ (labengine)\n";
    os << ".options gmin=1e-12 rshunt=1e12 reltol=1e-4 abstol=1e-12 vntol=1e-6\n";

    bool hasDefaultDiode = false;
    bool hasAnySemicon = false;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Diode || e.kind == Element::Kind::Zener ||
            e.kind == Element::Kind::BjtNpn || e.kind == Element::Kind::BjtPnp ||
            e.kind == Element::Kind::Nmos) {
            hasAnySemicon = true;
        }
        if (e.kind == Element::Kind::Diode &&
            std::fabs(e.Is - 2.52e-9) < 1e-13 && std::fabs(e.n - 1.752) < 1e-6) {
            hasDefaultDiode = true;
        }
    }
    if (hasAnySemicon) {
        // Parametros exactos a T = 26.85 C (kVt ~ 25.852 mV)
        os << ".temp 26.85\n";
    }
    if (hasDefaultDiode) {
        os << ".model d1n4148 d(is=2.52e-9 n=1.752 rs=0 cjo=0 tt=0)\n";
    }
    for (const auto& e : elements) {
        const std::string sid = spiceSanitizeId(e.id);
        if (e.kind == Element::Kind::Diode &&
            !(std::fabs(e.Is - 2.52e-9) < 1e-13 && std::fabs(e.n - 1.752) < 1e-6)) {
            os << ".model dmod_" << sid << " d(is=" << fmtSci(std::max(1e-18, e.Is))
               << " n=" << fmtSci(std::max(0.5, e.n)) << " rs=0 cjo=0 tt=0)\n";
        } else if (e.kind == Element::Kind::Zener) {
            os << ".model dz_" << sid << " d(is=" << fmtSci(std::max(1e-18, e.Is))
               << " n=" << fmtSci(std::max(0.5, e.n))
               << " bv=" << fmtSci(std::max(1.5, e.Vz)) << " ibv=1e-3 nbv=2.0 rs=0 cjo=0 tt=0)\n";
        } else if (e.kind == Element::Kind::BjtNpn || e.kind == Element::Kind::BjtPnp) {
            const double isB = (e.Is > 0.0 && e.Is < 1e-11) ? e.Is : 1e-14;
            os << ".model q_" << sid << (e.kind == Element::Kind::BjtNpn ? " npn(" : " pnp(")
               << "is=" << fmtSci(isB) << " bf=" << fmtSci(std::max(5.0, e.betaF))
               << " br=" << fmtSci(std::max(0.5, e.betaR)) << ")\n";
        } else if (e.kind == Element::Kind::Nmos) {
            os << ".model m_" << sid << " nmos(level=1 vto=" << fmtSci(e.vth)
               << " kp=" << fmtSci(e.kp) << " lambda=" << fmtSci(e.lambda) << ")\n";
        }
    }

    const double dt = (tEnd > 0.0 && steps > 0) ? (tEnd / static_cast<double>(steps)) : 1e-6;

    for (const auto& e : elements) {
        const std::string na = spiceSanitizeNode(e.a);
        const std::string nb = spiceSanitizeNode(e.b);
        const std::string sid = spiceSanitizeId(e.id);
        switch (e.kind) {
            case Element::Kind::Resistor:
                os << "r_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e-9, e.R)) << "\n";
                break;
            case Element::Kind::Capacitor:
                if (forDcOp) {
                    // En DC un capacitor es circuito abierto (conductancia Gmin del solver)
                    os << "* c_" << sid << " abierto en .op (" << fmtSci(e.C) << " F)\n";
                    os << "r_copen_" << sid << " " << na << " " << nb << " 1e12\n";
                } else {
                    os << "c_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e-18, e.C))
                       << " ic=" << fmtSci(e.v0) << "\n";
                }
                break;
            case Element::Kind::Inductor:
                if (forDcOp) {
                    // Coincide con 1e5 S (1e-5 Ohm) en engine.cpp DC
                    os << "r_ldc_" << sid << " " << na << " " << nb << " 1e-5\n";
                } else {
                    os << "l_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e-15, e.L))
                       << " ic=" << fmtSci(e.i0) << "\n";
                }
                break;
            case Element::Kind::Diode: {
                const bool isDef = std::fabs(e.Is - 2.52e-9) < 1e-13 && std::fabs(e.n - 1.752) < 1e-6;
                os << "d_" << sid << " " << na << " " << nb << " " << (isDef ? "d1n4148" : ("dmod_" + sid)) << "\n";
                break;
            }
            case Element::Kind::Zener:
                os << "d_" << sid << " " << na << " " << nb << " dz_" << sid << "\n";
                break;
            case Element::Kind::BjtNpn:
            case Element::Kind::BjtPnp: {
                const std::string nc = spiceSanitizeNode(e.c);
                os << "q_" << sid << " " << na << " " << nb << " " << nc << " q_" << sid << "\n";
                break;
            }
            case Element::Kind::Nmos: {
                const std::string nc = spiceSanitizeNode(e.c);
                os << "m_" << sid << " " << na << " " << nb << " " << nc << " " << nc << " m_" << sid << " w=1 l=1\n";
                break;
            }
            case Element::Kind::OpAmp: {
                const std::string nc = spiceSanitizeNode(e.c);
                const std::string vPExpr = (na == "0") ? "0" : ("v(" + na + ")");
                const std::string vNExpr = (nb == "0") ? "0" : ("v(" + nb + ")");
                const std::string vccExpr = e.d.empty() ? "15" : (spiceSanitizeNode(e.d) == "0" ? "0" : ("v(" + spiceSanitizeNode(e.d) + ")"));
                const std::string veeExpr = e.e.empty() ? "-15" : (spiceSanitizeNode(e.e) == "0" ? "0" : ("v(" + spiceSanitizeNode(e.e) + ")"));
                os << "r_oain_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e3, e.rin)) << "\n";
                os << "b_oa_" << sid << " oa_int_" << sid << " 0 v = "
                   << "(0.5*((" << vccExpr << "-" << fmtSci(e.vDrop) << ")+(" << veeExpr << "+" << fmtSci(e.vDrop) << ")))"
                   << " + (0.5*((" << vccExpr << "-" << fmtSci(e.vDrop) << ")-(" << veeExpr << "+" << fmtSci(e.vDrop) << ")))"
                   << "*tanh((" << fmtSci(e.gain) << "*(" << vPExpr << "-" << vNExpr << "))"
                   << "/max(0.05,0.5*((" << vccExpr << "-" << fmtSci(e.vDrop) << ")-(" << veeExpr << "+" << fmtSci(e.vDrop) << "))))\n";
                os << "r_oaout_" << sid << " oa_int_" << sid << " " << nc << " " << fmtSci(std::max(1.0, e.rout)) << "\n";
                break;
            }
            case Element::Kind::LogicGate: {
                const std::string nc = spiceSanitizeNode(e.c);
                const std::string ng = e.e.empty() ? "0" : spiceSanitizeNode(e.e);
                const std::string vA = (na == "0") ? "0" : ("v(" + na + ")");
                const std::string vB = (nb == "0") ? "0" : ("v(" + nb + ")");
                const std::string vHi = e.d.empty() ? "5" : (spiceSanitizeNode(e.d) == "0" ? "0" : ("v(" + spiceSanitizeNode(e.d) + ")"));
                const std::string vLo = (ng == "0") ? "0" : ("v(" + ng + ")");
                const std::string vThr = "(0.5*((" + vHi + ")+(" + vLo + ")))";
                const std::string sA = "(0.5*(1+tanh(((" + vA + ")-" + vThr + ")/0.15)))";
                const std::string sB = "(0.5*(1+tanh(((" + vB + ")-" + vThr + ")/0.15)))";
                std::string yExpr = "(" + sA + "*" + sB + ")";
                if (e.subtype == "NOT") yExpr = "(1-" + sA + ")";
                else if (e.subtype == "OR") yExpr = "(1-(1-" + sA + ")*(1-" + sB + "))";
                else if (e.subtype == "NAND") yExpr = "(1-" + sA + "*" + sB + ")";
                else if (e.subtype == "XOR") yExpr = "(" + sA + "*(1-" + sB + ")+(1-" + sA + ")*" + sB + ")";
                os << "r_ga_" << sid << " " << na << " " << ng << " 1e7\n";
                if (e.subtype != "NOT") os << "r_gb_" << sid << " " << nb << " " << ng << " 1e7\n";
                os << "b_g_" << sid << " g_int_" << sid << " 0 v = (" << vLo << ") + ((" << vHi << ")-(" << vLo << "))*" << yExpr << "\n";
                os << "r_go_" << sid << " g_int_" << sid << " " << nc << " 50\n";
                break;
            }
            case Element::Kind::Ne555: {
                const std::string nc = spiceSanitizeNode(e.c);
                const std::string ng = e.e.empty() ? "0" : spiceSanitizeNode(e.e);
                os << "* NE555 macromodelo conductual en " << sid << "\n";
                os << "r_555in_" << sid << " " << na << " " << ng << " 1e7\n";
                os << "r_555d_" << sid << " " << nb << " " << ng << " 1e7\n";
                os << "r_555o_" << sid << " " << nc << " " << ng << " 1e6\n";
                break;
            }
            case Element::Kind::ISource:
                os << "i_" << sid << " " << na << " " << nb << " dc " << fmtSci(e.I) << "\n";
                break;
            case Element::Kind::VSource: {
                const SourceDesc& s = e.source;
                const double dcVal = sourceValue(e, 0.0);
                if (forDcOp || s.type == SourceDesc::Type::Dc) {
                    os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(dcVal) << "\n";
                } else if (s.type == SourceDesc::Type::Step) {
                    if (s.t0 <= 0.0) {
                        os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(s.v1) << "\n";
                    } else {
                        double tr = std::max(1e-9, dt * 0.05);
                        os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(s.v0)
                           << " pulse(" << fmtSci(s.v0) << " " << fmtSci(s.v1) << " " << fmtSci(s.t0)
                           << " " << fmtSci(tr) << " " << fmtSci(tr) << " 1e6 2e6)\n";
                    }
                } else if (s.type == SourceDesc::Type::Sine) {
                    double amp = s.vpp * 0.5;
                    os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(s.offset)
                       << " sin(" << fmtSci(s.offset) << " " << fmtSci(amp) << " " << fmtSci(s.freq)
                       << " 0 0 " << fmtSci(s.phaseDeg) << ")\n";
                } else if (s.type == SourceDesc::Type::Square || s.type == SourceDesc::Type::Pulse) {
                    double amp = s.vpp * 0.5;
                    double T = s.freq > 0.0 ? (1.0 / s.freq) : 1.0;
                    double d = std::max(0.01, std::min(0.99, s.duty));
                    double tr = std::max(1e-9, std::min(dt * 0.1, T * 1e-4));
                    // Coincide exactamente con engine.cpp: inicia en +amp para 0 <= frac < duty
                    double td = d * T;
                    double pw = std::max(tr, (1.0 - d) * T - tr);
                    os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(s.offset + amp)
                       << " pulse(" << fmtSci(s.offset + amp) << " " << fmtSci(s.offset - amp)
                       << " " << fmtSci(td) << " " << fmtSci(tr) << " " << fmtSci(tr)
                       << " " << fmtSci(pw) << " " << fmtSci(T) << ")\n";
                } else if (s.type == SourceDesc::Type::Triangle) {
                    double amp = s.vpp * 0.5;
                    double T = s.freq > 0.0 ? (1.0 / s.freq) : 1.0;
                    double d = std::max(0.01, std::min(0.99, s.duty));
                    double tr = std::max(1e-9, d * T);
                    double tf = std::max(1e-9, (1.0 - d) * T);
                    os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(s.offset - amp)
                       << " pulse(" << fmtSci(s.offset - amp) << " " << fmtSci(s.offset + amp)
                       << " 0 " << fmtSci(tr) << " " << fmtSci(tf) << " 1e-9 " << fmtSci(T) << ")\n";
                } else if (s.type == SourceDesc::Type::Ramp) {
                    double amp = s.vpp * 0.5;
                    double T = s.freq > 0.0 ? (1.0 / s.freq) : 1.0;
                    double tr = std::max(1e-9, T * 0.998);
                    double tf = std::max(1e-9, T * 0.001);
                    os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(s.offset - amp)
                       << " pulse(" << fmtSci(s.offset - amp) << " " << fmtSci(s.offset + amp)
                       << " 0 " << fmtSci(tr) << " " << fmtSci(tf) << " 1e-9 " << fmtSci(T) << ")\n";
                } else {
                    // Noise determinista: tabla PWL evaluada en puntos del transitorio
                    int nPts = std::min(steps, 400);
                    os << "v_" << sid << " " << na << " " << nb << " pwl(";
                    for (int k = 0; k <= nPts; ++k) {
                        double tk = (nPts > 0) ? (tEnd * static_cast<double>(k) / static_cast<double>(nPts)) : 0.0;
                        if (k > 0) os << " ";
                        os << fmtSci(tk) << " " << fmtSci(sourceValue(e, tk));
                    }
                    os << ")\n";
                }
                break;
            }
        }
    }

    if (forDcOp) {
        os << ".op\n";
    } else if (tEnd > 0.0 && steps > 0) {
        double maxStep = std::max(1e-9, dt * 0.5);
        os << ".tran " << fmtSci(dt) << " " << fmtSci(tEnd) << " 0 " << fmtSci(maxStep) << " uic\n";
    }
    os << ".end\n";
    return os.str();
}

} // namespace lab
