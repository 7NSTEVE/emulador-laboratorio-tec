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

    bool hasDiode = false;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Diode) { hasDiode = true; break; }
    }
    if (hasDiode) {
        // Parametros exactos de Shockley usados en engine.cpp (1N4148, kVt ~ 25.852 mV a 27 C)
        os << ".temp 26.85\n";
        os << ".model d1n4148 d(is=2.52e-9 n=1.752 rs=0 cjo=0 tt=0)\n";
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
            case Element::Kind::Diode:
                os << "d_" << sid << " " << na << " " << nb << " d1n4148\n";
                break;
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
                } else if (s.type == SourceDesc::Type::Square) {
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
