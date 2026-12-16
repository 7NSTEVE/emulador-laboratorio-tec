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
    // Preserve the published .print/watch names of physical clips (S1L,
    // B2S12R). A user label with different case must not alias that clip.
    const auto clip = [](std::string_view s, std::string_view first, std::string_view second,
                         char left, char right) {
        if (s.starts_with(first)) s.remove_prefix(first.size());
        else if (s.starts_with(second)) s.remove_prefix(second.size());
        else return false;
        return s.size() >= 2 && (s.back() == left || s.back() == right)
            && s.find_first_not_of("0123456789") == s.size() - 1;
    };
    if (clip(node, "S", "B2S", 'L', 'R')) {
        std::string wire = node;
        for (auto& ch : wire) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        return wire;
    }
    // No convertir «GND» en tierra por su nombre, ni fundir A:B con A_B
    // o Vin con vin en un simulador que no distingue las mayúsculas.
    static constexpr std::string_view reserved[] = {
        "tec_n_", "tp_int_", "ts_int_", "scr_gopen_", "scr_m_", "pv_int_",
        "oa_int_", "g_int_", "q555_", "q555d_", "o555_", "pd_int_", "reg_int_",
        "tr_gopen_", "tr_a1_", "tr_g1_", "tr_m1_", "tr_a2_", "tr_g2_", "tr_m2_"
    };
    const bool literal = node.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos
        && !clip(node, "s", "b2s", 'l', 'r')
        && node != "gnd" && node != "vss" && node != "earth" && node != "com"
        && node.find_first_not_of('0') != std::string::npos
        && std::none_of(std::begin(reserved), std::end(reserved),
                        [&](std::string_view prefix) { return node.starts_with(prefix); });
    if (literal) return node;
    static constexpr char hex[] = "0123456789abcdef";
    std::string out = "tec_n_";
    out.reserve(6 + 2 * node.size());
    for (const unsigned char ch : node) {
        out.push_back(hex[ch >> 4]);
        out.push_back(hex[ch & 15]);
    }
    return out;
}

std::map<std::string, std::string> spiceNodeNames(const std::vector<Element>& elements,
                                                   std::ostream& deck, bool preserveCase) {
    std::map<std::string, std::string> names{{"", "0"}, {"0", "0"}};
    std::map<std::string, unsigned> foldedCounts;
    for (const auto& e : elements) {
        for (const auto* pin : {&e.a, &e.b, &e.c, &e.d, &e.e}) {
            if (names.contains(*pin)) continue;
            auto& folded = names[*pin];
            folded = *pin;
            if (preserveCase) {
                for (char& ch : folded) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
                ++foldedCounts[folded];
            }
        }
    }
    for (auto& [raw, wire] : names) {
        if (raw.empty() || raw == "0") continue;
        if (preserveCase && foldedCounts.at(wire) == 1 && spiceSanitizeNode(wire) == wire)
            wire = raw;
        else
            wire = spiceSanitizeNode(raw);
        if (wire == raw) continue;
        // Never insert line breaks from a user label into a SPICE deck.
        if (raw.find_first_of("\r\n\0", 0, 3) == std::string::npos)
            deck << spiceNodeCard << wire << ' ' << raw << '\n';
        else
            deck << "* Unsupported control character in node label: " << wire << '\n';
    }
    return names;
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

std::string buildSpiceNetlistImpl(const std::vector<Element>& elements,
                                  double tEnd,
                                  int steps,
                                  bool forDcOp,
                                  bool forAcSweep,
                                  const std::string& acSourceId,
                                  double fStartHz,
                                  double fStopHz,
                                  int pointsPerDecade,
                                  const std::string& title) {
    std::ostringstream os;
    os << "* " << title << "\n";
    os << "* Generado automaticamente desde el modelo canonico C++ (labengine)\n";
    const auto nodeNames = spiceNodeNames(elements, os, false);
    os << ".options gmin=1e-12 rshunt=1e12 reltol=1e-4 abstol=1e-12 vntol=1e-6\n";

    bool hasDefaultDiode = false;
    bool hasAnySemicon = false;
    bool hasScrModel = false;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Diode || e.kind == Element::Kind::Zener ||
            e.kind == Element::Kind::BjtNpn || e.kind == Element::Kind::BjtPnp ||
            e.kind == Element::Kind::Nmos || e.kind == Element::Kind::Pmos ||
            e.kind == Element::Kind::Scr || e.kind == Element::Kind::PvCell ||
            e.kind == Element::Kind::JfetN || e.kind == Element::Kind::Varactor ||
            e.kind == Element::Kind::Photodiode || e.kind == Element::Kind::TunnelDiode ||
            e.kind == Element::Kind::SchottkyDiode || e.kind == Element::Kind::Igbt ||
            e.kind == Element::Kind::Triac) {
            hasAnySemicon = true;
        }
        if (e.kind == Element::Kind::Scr || e.kind == Element::Kind::Triac) hasScrModel = true;
        if (e.kind == Element::Kind::Diode &&
            std::fabs(e.Is - 2.52e-9) < 1e-13 && std::fabs(e.n - 1.752) < 1e-6) {
            hasDefaultDiode = true;
        }
    }
    if (hasAnySemicon) {
        // The canonical device parameters are at 300 K (kVt = 25.852 mV).
        // TEMP alone applies a correction from ngspice's default TNOM (27 C)
        // to the effective KP/VTO, and to other semiconductor parameters.
        os << ".options tnom=26.85\n.temp 26.85\n";
    }
    if (hasDefaultDiode) {
        os << ".model d1n4148 d(is=2.52e-9 n=1.752 rs=0 cjo=0 tt=0)\n";
    }
    if (hasScrModel) {
        os << ".model q_scr_pnp pnp(is=1e-13 bf=30 br=1)\n";
        os << ".model q_scr_npn npn(is=1e-13 bf=50 br=1)\n";
        os << ".model d_trgate d(is=1e-12 n=1.5 rs=5)\n";
        os << ".model d_trblk d(is=1e-9 n=1.2 rs=0.2)\n";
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
        } else if (e.kind == Element::Kind::Pmos) {
            os << ".model mp_" << sid << " pmos(level=1 vto=" << fmtSci(-std::fabs(e.vth))
               << " kp=" << fmtSci(e.kp) << " lambda=" << fmtSci(e.lambda) << ")\n";
        } else if (e.kind == Element::Kind::PvCell) {
            const PvModelParams pm = computePvModelParams(e);
            // Escala n efectiva para igualar nTotal * vtV a T_spice = 26.85 C (kVt)
            const double nSpice = (pm.nTotal * pm.vtV) / kVt;
            os << ".model dpv_" << sid << " d(is=" << fmtSci(pm.i0A)
               << " n=" << fmtSci(nSpice) << " rs=0 cjo=0 tt=0)\n";
        } else if (e.kind == Element::Kind::JfetN) {
            const double vp = -std::max(0.1, std::fabs(e.vth));
            os << ".model j_" << sid << " njf(vto=" << fmtSci(vp)
               << " beta=" << fmtSci(std::max(1e-7, e.kp))
               << " lambda=" << fmtSci(std::max(0.0, e.lambda)) << " is=1e-14)\n";
        } else if (e.kind == Element::Kind::Varactor) {
            os << ".model dvar_" << sid << " d(is=" << fmtSci(std::max(1e-18, e.Is))
               << " n=" << fmtSci(std::max(0.5, e.n))
               << " cjo=" << fmtSci(std::max(1e-15, e.cjo))
               << " vj=" << fmtSci(std::max(0.2, e.vj))
               << " m=" << fmtSci(std::clamp(e.mj, 0.1, 0.95)) << ")\n";
        } else if (e.kind == Element::Kind::Photodiode) {
            os << ".model dpd_" << sid << " d(is=" << fmtSci(std::max(1e-18, e.Is))
               << " n=" << fmtSci(std::max(0.5, e.n))
               << " cjo=" << fmtSci(std::max(1e-15, e.cjo))
               << " vj=" << fmtSci(std::max(0.2, e.vj))
               << " m=" << fmtSci(std::clamp(e.mj, 0.1, 0.95)) << ")\n";
        } else if (e.kind == Element::Kind::SchottkyDiode) {
            const bool isDef = std::fabs(e.Is - 2.52e-9) < 1e-13 && std::fabs(e.n - 1.752) < 1e-6;
            const double isEff = isDef ? 2.0e-5 : std::max(1e-15, e.Is);
            const double nEff = isDef ? 1.08 : std::max(0.5, e.n);
            os << ".model dsch_" << sid << " d(is=" << fmtSci(isEff)
               << " n=" << fmtSci(nEff) << " rs=0.05 cjo=10p tt=0)\n";
        }
    }

    const double dt = (tEnd > 0.0 && steps > 0) ? (tEnd / static_cast<double>(steps)) : 1e-6;

    for (const auto& e : elements) {
        const std::string na = nodeNames.at(e.a);
        const std::string nb = nodeNames.at(e.b);
        const std::string sid = spiceSanitizeId(e.id);
        switch (e.kind) {
            case Element::Kind::Resistor:
                os << "r_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e-9, e.R)) << "\n";
                break;
            case Element::Kind::Capacitor:
                if (forDcOp && !forAcSweep) {
                    // En DC un capacitor es circuito abierto (conductancia Gmin del solver)
                    os << "* c_" << sid << " abierto en .op (" << fmtSci(e.C) << " F)\n";
                    os << "r_copen_" << sid << " " << na << " " << nb << " 1e12\n";
                } else if (forAcSweep) {
                    os << "c_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e-18, e.C)) << "\n";
                } else {
                    os << "c_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e-18, e.C))
                       << " ic=" << fmtSci(e.v0) << "\n";
                }
                break;
            case Element::Kind::Inductor:
                if (forDcOp && !forAcSweep) {
                    // Coincide con 1e5 S (1e-5 Ohm) en engine.cpp DC
                    os << "r_ldc_" << sid << " " << na << " " << nb << " 1e-5\n";
                } else if (forAcSweep) {
                    os << "l_" << sid << " " << na << " " << nb << " " << fmtSci(std::max(1e-15, e.L)) << "\n";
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
                const std::string nc = nodeNames.at(e.c);
                os << "q_" << sid << " " << na << " " << nb << " " << nc << " q_" << sid << "\n";
                break;
            }
            case Element::Kind::Nmos: {
                const std::string nc = nodeNames.at(e.c);
                os << "m_" << sid << " " << na << " " << nb << " " << nc << " " << nc << " m_" << sid << " w=1 l=1\n";
                break;
            }
            case Element::Kind::Pmos: {
                const std::string nc = nodeNames.at(e.c);
                os << "mp_" << sid << " " << na << " " << nb << " " << nc << " " << nc << " mp_" << sid << " w=1 l=1\n";
                break;
            }
            case Element::Kind::Vcvs: {
                const std::string nc = nodeNames.at(e.c);
                const std::string nd = nodeNames.at(e.d);
                os << "e_" << sid << " " << na << " " << nb << " " << nc << " " << nd << " " << fmtSci(e.gain) << "\n";
                break;
            }
            case Element::Kind::Vccs: {
                const std::string nc = nodeNames.at(e.c);
                const std::string nd = nodeNames.at(e.d);
                os << "g_" << sid << " " << na << " " << nb << " " << nc << " " << nd << " " << fmtSci(e.gain) << "\n";
                break;
            }
            case Element::Kind::Ccvs: {
                if (!e.c.empty() || !e.d.empty()) {
                    const std::string nc = nodeNames.at(e.c);
                    const std::string nd = nodeNames.at(e.d);
                    os << "vsense_" << sid << " " << nc << " " << nd << " dc 0\n";
                    os << "h_" << sid << " " << na << " " << nb << " vsense_" << sid << " " << fmtSci(e.gain) << "\n";
                } else if (!e.ctrlId.empty()) {
                    os << "h_" << sid << " " << na << " " << nb << " v_" << spiceSanitizeId(e.ctrlId) << " " << fmtSci(e.gain) << "\n";
                }
                break;
            }
            case Element::Kind::Cccs: {
                if (!e.c.empty() || !e.d.empty()) {
                    const std::string nc = nodeNames.at(e.c);
                    const std::string nd = nodeNames.at(e.d);
                    os << "vsense_" << sid << " " << nc << " " << nd << " dc 0\n";
                    os << "f_" << sid << " " << na << " " << nb << " vsense_" << sid << " " << fmtSci(e.gain) << "\n";
                } else if (!e.ctrlId.empty()) {
                    os << "f_" << sid << " " << na << " " << nb << " v_" << spiceSanitizeId(e.ctrlId) << " " << fmtSci(e.gain) << "\n";
                }
                break;
            }
            case Element::Kind::Transformer: {
                const std::string nc = nodeNames.at(e.c);
                const std::string nd = nodeNames.at(e.d);
                const double rw = std::max(1e-3, e.rWinding);
                const double L1 = (e.L > 1e-12) ? e.L : 2.0;
                const double n = (e.turnsRatio > 1e-6) ? e.turnsRatio : 0.5;
                const double L2 = (e.L2 > 1e-12) ? e.L2 : (L1 * n * n);
                const double k = std::clamp(e.kCoupling, 0.0, 0.9995);
                if (forDcOp && !forAcSweep) {
                    os << "r_tpdc_" << sid << " " << na << " " << nb << " " << fmtSci(rw) << "\n";
                    os << "r_tsdc_" << sid << " " << nc << " " << nd << " " << fmtSci(rw) << "\n";
                } else {
                    os << "r_tp_" << sid << " " << na << " tp_int_" << sid << " " << fmtSci(rw) << "\n";
                    os << "l_tp_" << sid << " tp_int_" << sid << " " << nb << " " << fmtSci(L1) << "\n";
                    os << "r_ts_" << sid << " " << nc << " ts_int_" << sid << " " << fmtSci(rw) << "\n";
                    os << "l_ts_" << sid << " ts_int_" << sid << " " << nd << " " << fmtSci(L2) << "\n";
                    os << "k_" << sid << " l_tp_" << sid << " l_ts_" << sid << " " << fmtSci(k) << "\n";
                }
                break;
            }
            case Element::Kind::Scr: {
                // Modelo regenerativo de 2 transistores (PNP + NPN) para tiristor SCR
                const std::string ng = e.c.empty() ? ("scr_gopen_" + sid) : nodeNames.at(e.c);
                const std::string nMid = "scr_m_" + sid;
                const double rGk = std::clamp(0.7 / std::max(1e-6, e.iGateTrig), 50.0, 1e5);
                os << "q_scrp_" << sid << " " << ng << " " << nMid << " " << na << " q_scr_pnp\n";
                os << "q_scrn_" << sid << " " << nMid << " " << ng << " " << nb << " q_scr_npn\n";
                os << "r_scrgk_" << sid << " " << ng << " " << nb << " " << fmtSci(rGk) << "\n";
                os << "r_scroff_" << sid << " " << na << " " << nb << " 1e7\n";
                break;
            }
            case Element::Kind::PvCell: {
                const PvModelParams pm = computePvModelParams(e);
                const std::string pInt = "pv_int_" + sid;
                os << "i_pv_" << sid << " " << nb << " " << pInt << " dc " << fmtSci(pm.iPhotoA) << "\n";
                os << "d_pv_" << sid << " " << pInt << " " << nb << " dpv_" << sid << "\n";
                os << "r_pvsh_" << sid << " " << pInt << " " << nb << " " << fmtSci(pm.rShuntOhm) << "\n";
                os << "r_pvrs_" << sid << " " << pInt << " " << na << " " << fmtSci(pm.rSeriesOhm) << "\n";
                break;
            }
            case Element::Kind::OpAmp: {
                const std::string nc = nodeNames.at(e.c);
                const std::string vPExpr = (na == "0") ? "0" : ("v(" + na + ")");
                const std::string vNExpr = (nb == "0") ? "0" : ("v(" + nb + ")");
                const std::string vccExpr = e.d.empty() ? "15" : (nodeNames.at(e.d) == "0" ? "0" : ("v(" + nodeNames.at(e.d) + ")"));
                const std::string veeExpr = e.e.empty() ? "-15" : (nodeNames.at(e.e) == "0" ? "0" : ("v(" + nodeNames.at(e.e) + ")"));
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
                const std::string nc = nodeNames.at(e.c);
                const std::string ng = e.e.empty() ? "0" : nodeNames.at(e.e);
                const std::string vA = (na == "0") ? "0" : ("v(" + na + ")");
                const std::string vB = (nb == "0") ? "0" : ("v(" + nb + ")");
                const std::string vHi = e.d.empty() ? "5" : (nodeNames.at(e.d) == "0" ? "0" : ("v(" + nodeNames.at(e.d) + ")"));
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
                const std::string nc = nodeNames.at(e.c);
                const std::string ng = e.e.empty() ? "0" : nodeNames.at(e.e);
                const std::string vccExpr = e.d.empty() ? "5"
                    : (nodeNames.at(e.d) == "0" ? "0" : ("v(" + nodeNames.at(e.d) + ")"));
                const std::string vgndExpr = (ng == "0") ? "0" : ("v(" + ng + ")");
                const std::string vaExpr = (na == "0") ? "0" : ("v(" + na + ")");
                const std::string vbExpr = (nb == "0") ? "0" : ("v(" + nb + ")");
                const std::string vSpan = "(max(0.5,(" + vccExpr + ")-(" + vgndExpr + ")))";
                const std::string vHi = "((" + vgndExpr + ")+(2.0/3.0)*" + vSpan + ")";
                const std::string vLo = "((" + vgndExpr + ")+(1.0/3.0)*" + vSpan + ")";
                const std::string sTrig = "(0.5*(1+tanh((" + vLo + "-(" + vaExpr + "))/0.02)))";
                const std::string rThr = "(0.5*(1+tanh(((" + vaExpr + ")-" + vHi + ")/0.02)))";
                const std::string qNode = "q555_" + sid;
                const std::string qDrv = "q555d_" + sid;
                const std::string oInt = "o555_" + sid;
                os << "* NE555 macromodelo conductual completo (comparadores 1/3-2/3 Vcc + latch SR + DISCH + OUT)\n";
                os << "r_555in_" << sid << " " << na << " " << ng << " 1e7\n";
                os << "b_555q_" << sid << " " << qDrv << " 0 v = 0.5*(1+tanh(10*(v(" << qNode
                   << ")-0.5+1.5*" << sTrig << "-1.5*" << rThr << ")))\n";
                os << "r_555q_" << sid << " " << qDrv << " " << qNode << " 1k\n";
                if (forDcOp) {
                    os << "r_555qdc_" << sid << " " << qNode << " 0 1e9\n";
                    os << ".nodeset v(" << qNode << ")=1\n";
                } else {
                    os << "c_555q_" << sid << " " << qNode << " 0 100p ic=1\n";
                }
                os << "b_555dis_" << sid << " " << nb << " " << ng << " i = ((" << vbExpr << ")-(" << vgndExpr
                   << "))*((1-v(" << qNode << "))/15.0 + 1e-8)\n";
                os << "b_555out_" << sid << " " << oInt << " 0 v = (" << vgndExpr << "+0.15) + (max("
                   << vgndExpr << ",(" << vccExpr << ")-1.2)-(" << vgndExpr << "+0.15))*v(" << qNode << ")\n";
                os << "r_555out_" << sid << " " << oInt << " " << nc << " 50\n";
                break;
            }
            case Element::Kind::JfetN: {
                const std::string nc = nodeNames.at(e.c);
                os << "j_" << sid << " " << na << " " << nb << " " << nc << " j_" << sid << "\n";
                break;
            }
            case Element::Kind::Varactor: {
                os << "d_" << sid << " " << na << " " << nb << " dvar_" << sid << "\n";
                break;
            }
            case Element::Kind::Photodiode: {
                const std::string pInt = "pd_int_" + sid;
                const double rs = std::max(0.1, e.rSeries > 0.0 ? e.rSeries : 5.0);
                const double rsh = std::max(100.0, e.rShunt > 200.0 ? e.rShunt : 1e8);
                const double iPh = std::max(0.0, e.responsivityAW * e.opticalPowerW);
                os << "i_pd_" << sid << " " << nb << " " << pInt << " dc " << fmtSci(iPh) << "\n";
                os << "d_pd_" << sid << " " << pInt << " " << nb << " dpd_" << sid << "\n";
                os << "r_pdsh_" << sid << " " << pInt << " " << nb << " " << fmtSci(rsh) << "\n";
                os << "r_pdrs_" << sid << " " << pInt << " " << na << " " << fmtSci(rs) << "\n";
                break;
            }
            case Element::Kind::TunnelDiode: {
                const std::string vExpr = (na == "0" && nb == "0") ? "0"
                    : (nb == "0" ? ("v(" + na + ")") : (na == "0" ? ("(-v(" + nb + "))") : ("(v(" + na + ")-v(" + nb + "))")));
                const double ip = std::max(1e-6, e.tunnelIp);
                const double vp = std::max(1e-3, e.tunnelVp);
                const double iv = std::max(1e-7, e.tunnelIv);
                const double vv = std::max(vp * 2.0, e.tunnelVv);
                const double nVt = std::max(0.5, e.n) * kVt;
                const double isD = std::max(1e-12, e.Is);
                os << "b_tun_" << sid << " " << na << " " << nb << " i = "
                   << "(((" << vExpr << ")>=0) ? ("
                   << fmtSci(ip) << "*((" << vExpr << ")/" << fmtSci(vp) << ")*exp(1-min(60,(" << vExpr << ")/" << fmtSci(vp) << ")) + "
                   << fmtSci(iv) << "*(exp(min(20,3*((" << vExpr << ")-" << fmtSci(vv) << ")))-exp(" << fmtSci(-3.0 * vv) << ")) + "
                   << fmtSci(isD) << "*(exp(min(38,(" << vExpr << ")/" << fmtSci(nVt) << "))-1)"
                   << ") : (" << fmtSci((ip * std::exp(1.0)) / vp) << "*(" << vExpr << ")))\n";
                if (!forDcOp && e.cjo > 0.0) {
                    os << "c_tun_" << sid << " " << na << " " << nb << " " << fmtSci(e.cjo) << "\n";
                }
                break;
            }
            case Element::Kind::AnalogSwitch: {
                const std::string nc = nodeNames.at(e.c);
                const std::string vC = (nc == "0") ? "0" : ("v(" + nc + ")");
                const std::string vD = e.d.empty() ? "5" : (nodeNames.at(e.d) == "0" ? "0" : ("v(" + nodeNames.at(e.d) + ")"));
                const std::string vS = e.e.empty() ? "0" : (nodeNames.at(e.e) == "0" ? "0" : ("v(" + nodeNames.at(e.e) + ")"));
                const std::string vAB = (nb == "0") ? ("v(" + na + ")") : (na == "0" ? ("(-v(" + nb + "))") : ("(v(" + na + ")-v(" + nb + "))"));
                os << "b_sw_" << sid << " " << na << " " << nb << " i = (" << vAB << ")*(("
                   << "0.5*(1+tanh(((" << vC << ")-0.5*((" << vD << ")+(" << vS << ")))/0.15)))/"
                   << fmtSci(std::max(1.0, e.rOn)) << " + " << fmtSci(1.0 / std::max(1e3, e.rOff)) << ")\n";
                if (!forDcOp && e.C > 0.0) {
                    os << "c_sw_" << sid << " " << na << " " << nb << " " << fmtSci(e.C) << "\n";
                }
                break;
            }
            case Element::Kind::Regulator: {
                const std::string nc = nodeNames.at(e.c);
                const std::string vIn = (na == "0") ? "0" : ("v(" + na + ")");
                const std::string vG = (nb == "0") ? "0" : ("v(" + nb + ")");
                const double vReg = std::max(0.5, e.vReg);
                const double vDrop = std::max(0.05, e.vDrop);
                const double rOut = std::max(0.01, e.rout > 0.0 ? std::min(e.rout, 1.0) : 0.02);
                os << "b_reg_" << sid << " reg_int_" << sid << " " << nb << " v = min("
                   << fmtSci(vReg) << ", max(0, (" << vIn << ")-(" << vG << ")-" << fmtSci(vDrop) << "))\n";
                os << "r_rego_" << sid << " reg_int_" << sid << " " << nc << " " << fmtSci(rOut) << "\n";
                os << "r_regq_" << sid << " " << na << " " << nb << " 1e4\n";
                break;
            }
            case Element::Kind::SchottkyDiode:
                os << "d_" << sid << " " << na << " " << nb << " dsch_" << sid << "\n";
                break;
            case Element::Kind::Igbt: {
                const std::string nc = nodeNames.at(e.c);
                const std::string vC = (na == "0") ? "0" : ("v(" + na + ")");
                const std::string vG = (nb == "0") ? "0" : ("v(" + nb + ")");
                const std::string vE = (nc == "0") ? "0" : ("v(" + nc + ")");
                const std::string vCE = "((" + vC + ")-(" + vE + "))";
                const std::string vGE = "((" + vG + ")-(" + vE + "))";
                const double vth = std::max(0.5, e.vth);
                const double kp = std::max(1e-4, e.kp);
                const double vKnee = std::clamp(e.vDrop > 0.0 ? e.vDrop : 1.2, 0.3, 3.0);
                const double lam = std::max(0.0, e.lambda);
                // Piecewise-exact C^inf softplus matching engine.cpp evalIgbt (no clipping for Vce > 2.25 V)
                const std::string vEffExpr = "((" + vCE + ">2.25) ? (" + vCE + "-0.75) : (0.05*ln(1+exp(max(-30,(" + vCE + "-0.75)/0.05)))))";
                os << "r_igbtge_" << sid << " " << nb << " " << nc << " 1e11\n";
                os << "b_igbt_" << sid << " " << na << " " << nc << " i = "
                   << "((" << vGE << ">" << fmtSci(vth) << ")&&(" << vCE << ">0)) ? ("
                   << fmtSci(0.5 * kp) << "*(" << vGE << "-" << fmtSci(vth) << ")^2"
                   << "*tanh(" << vEffExpr << "/" << fmtSci(vKnee) << ")"
                   << "*(1+" << fmtSci(lam) << "*" << vCE << ")) : 0\n";
                break;
            }
            case Element::Kind::Triac: {
                // Modelo bidireccional de 2 tiristores antiparalelos (Cuadrantes I y III) con diodos
                // bloqueadores en serie para evitar polarizacion directa parasita de la rama inactiva.
                const std::string ng = e.c.empty() ? ("tr_gopen_" + sid) : nodeNames.at(e.c);
                const double rGk = std::clamp(0.7 / std::max(1e-6, e.iGateTrig), 50.0, 1e5);
                // Rama directa (Cuadrante I: MT2 > MT1, pulso positivo en Gate)
                const std::string nA1 = "tr_a1_" + sid;
                const std::string nG1 = "tr_g1_" + sid;
                const std::string nM1 = "tr_m1_" + sid;
                os << "d_trblk1_" << sid << " " << na << " " << nA1 << " d_trblk\n";
                os << "d_trg1_" << sid << " " << ng << " " << nG1 << " d_trgate\n";
                os << "q_trp1_" << sid << " " << nG1 << " " << nM1 << " " << nA1 << " q_scr_pnp\n";
                os << "q_trn1_" << sid << " " << nM1 << " " << nG1 << " " << nb << " q_scr_npn\n";
                os << "r_trgk1_" << sid << " " << nG1 << " " << nb << " " << fmtSci(rGk) << "\n";
                os << "r_trm1_" << sid << " " << nM1 << " " << nA1 << " " << fmtSci(rGk) << "\n";
                // Rama inversa (Cuadrante III: MT1 > MT2, pulso negativo en Gate)
                const std::string nA2 = "tr_a2_" + sid;
                const std::string nG2 = "tr_g2_" + sid;
                const std::string nM2 = "tr_m2_" + sid;
                os << "d_trblk2_" << sid << " " << nA2 << " " << na << " d_trblk\n";
                os << "d_trg2_" << sid << " " << nG2 << " " << ng << " d_trgate\n";
                os << "q_trp2_" << sid << " " << nM2 << " " << nG2 << " " << nb << " q_scr_pnp\n";
                os << "q_trn2_" << sid << " " << nG2 << " " << nM2 << " " << nA2 << " q_scr_npn\n";
                os << "r_trgk2_" << sid << " " << nG2 << " " << nb << " " << fmtSci(rGk) << "\n";
                os << "r_trm2_" << sid << " " << nM2 << " " << nA2 << " " << fmtSci(rGk) << "\n";
                os << "r_troff_" << sid << " " << na << " " << nb << " 1e7\n";
                break;
            }
            case Element::Kind::ISource:
                os << "i_" << sid << " " << na << " " << nb << " dc " << fmtSci(e.I);
                if (forAcSweep && e.id == acSourceId) os << " ac 1 0";
                os << "\n";
                break;
            case Element::Kind::VSource: {
                const SourceDesc& s = e.source;
                const double dcVal = sourceValue(e, 0.0);
                if (forAcSweep) {
                    os << "v_" << sid << " " << na << " " << nb << " dc " << fmtSci(dcVal);
                    if (e.id == acSourceId) os << " ac 1 0";
                    os << "\n";
                } else if (forDcOp || s.type == SourceDesc::Type::Dc) {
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

    if (forAcSweep) {
        os << ".ac dec " << std::max(1, pointsPerDecade) << " "
           << fmtSci(std::max(1e-6, fStartHz)) << " "
           << fmtSci(std::max(fStartHz * 1.001, fStopHz)) << "\n";
    } else if (forDcOp) {
        os << ".op\n";
    } else if (tEnd > 0.0 && steps > 0) {
        double maxStep = std::max(1e-9, dt * 0.5);
        os << ".tran " << fmtSci(dt) << " " << fmtSci(tEnd) << " 0 " << fmtSci(maxStep) << " uic\n";
    }
    os << ".end\n";
    return os.str();
}

std::string buildSpiceNetlist(const std::vector<Element>& elements,
                              double tEnd,
                              int steps,
                              bool forDcOp,
                              const std::string& title) {
    return buildSpiceNetlistImpl(elements, tEnd, steps, forDcOp, false, {}, 0.0, 0.0, 0, title);
}

std::string buildSpiceAcNetlist(const std::vector<Element>& elements,
                                const std::string& inputSourceId,
                                double fStartHz,
                                double fStopHz,
                                int pointsPerDecade,
                                const std::string& title) {
    return buildSpiceNetlistImpl(elements, 0.0, 0, false, true, inputSourceId,
                                 fStartHz, fStopHz, pointsPerDecade, title);
}

} // namespace lab
