#include "dsp/em_engine.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>

namespace lab::dsp {

namespace {

constexpr double kPi = std::numbers::pi_v<double>;
constexpr double kC0 = 299792458.0;
constexpr double kMu0 = 4.0 * kPi * 1e-7;
constexpr double kEps0 = 1.0 / (kMu0 * kC0 * kC0);
using Cpx = std::complex<double>;

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else out += c;
    }
    return out;
}

std::string fmtNum(double v) {
    if (!std::isfinite(v)) return "0";
    std::ostringstream oss;
    oss << std::setprecision(8) << v;
    return oss.str();
}

std::string vecToJson(const std::vector<double>& v) {
    std::ostringstream oss;
    oss << '[';
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i > 0) oss << ',';
        oss << fmtNum(v[i]);
    }
    oss << ']';
    return oss.str();
}

double wrapHalfLambda(double x) {
    double r = std::fmod(x, 0.5);
    if (r < 0.0) r += 0.5;
    return r >= 0.5 ? 0.0 : r;
}

} // namespace

TransmissionLineResult analyzeTransmissionLine(const TransmissionLineParams& p) {
    TransmissionLineResult r;
    if (p.z0 <= 0.0 || p.freqHz <= 0.0 || p.velocityFactor <= 0.0 || p.lengthM < 0.0 || p.alphaNpM < 0.0) {
        r.error = "Parametros invalidos para linea de transmision";
        return r;
    }
    if (p.zLoad.real() < -1e-9) {
        r.error = "La resistencia de carga Re(Z_L) debe ser no negativa para una carga pasiva";
        return r;
    }

    const double vp = kC0 * p.velocityFactor;
    r.wavelengthM = vp / p.freqHz;
    const double beta = 2.0 * kPi / r.wavelengthM;
    const Cpx gamma(p.alphaNpM, beta);
    r.electricalLengthDeg = (beta * p.lengthM) * 180.0 / kPi;

    const Cpx z0c(p.z0, 0.0);
    r.zNormLoad = p.zLoad / p.z0;
    r.gammaLoad = (p.zLoad - z0c) / (p.zLoad + z0c);

    const Cpx expNeg2gl = std::exp(-2.0 * gamma * p.lengthM);
    r.gammaIn = r.gammaLoad * expNeg2gl;
    r.zNormIn = (Cpx(1.0, 0.0) + r.gammaIn) / (Cpx(1.0, 0.0) - r.gammaIn);
    r.zIn = r.zNormIn * p.z0;

    const double absG = std::min(0.999999999, std::abs(r.gammaIn));
    r.swrCircleRadius = absG;
    r.vswr = (1.0 + absG) / std::max(1e-9, 1.0 - absG);
    r.returnLossDb = (absG > 1e-12) ? (-20.0 * std::log10(absG)) : 120.0;
    r.mismatchLossDb = -10.0 * std::log10(std::max(1e-12, 1.0 - absG * absG));

    constexpr int arcPts = 65;
    r.smithArcRe.reserve(arcPts);
    r.smithArcIm.reserve(arcPts);
    for (int i = 0; i < arcPts; ++i) {
        const double l = p.lengthM * static_cast<double>(i) / static_cast<double>(arcPts - 1);
        const Cpx g = r.gammaLoad * std::exp(-2.0 * gamma * l);
        r.smithArcRe.push_back(g.real());
        r.smithArcIm.push_back(g.imag());
    }

    r.ok = true;
    return r;
}

QuarterWaveResult designQuarterWaveTransformer(double z0, double rLoad, double freqHz, double velocityFactor) {
    QuarterWaveResult r;
    if (z0 <= 0.0 || rLoad <= 0.0 || freqHz <= 0.0 || velocityFactor <= 0.0) {
        r.error = "El transformador lambda/4 requiere Z0, R_L, f y vf positivos";
        return r;
    }
    r.zQuarterWave = std::sqrt(z0 * rLoad);
    const double lambda = (kC0 * velocityFactor) / freqHz;
    r.lengthM = 0.25 * lambda;
    const auto chk = analyzeTransmissionLine({r.zQuarterWave, {rLoad, 0.0}, r.lengthM, freqHz, velocityFactor, 0.0});
    r.zInAtDesign = chk.zIn;
    r.ok = chk.ok;
    return r;
}

SingleStubResult designSingleShuntStub(double z0, std::complex<double> zLoad) {
    SingleStubResult res;
    if (!std::isfinite(z0) || !std::isfinite(zLoad.real()) || !std::isfinite(zLoad.imag()) ||
        z0 <= 0.0 || zLoad.real() <= 0.0) {
        res.error = "El adaptador de stub requiere Z0 > 0 y Re(Z_L) > 0";
        return res;
    }
    // Re[(1-Gamma)/(1+Gamma)] = 1 implica cos(arg Gamma) = -|Gamma|.
    // Resolver por fase conserva d=lambda/4 cuando Re(Z_L)=Z0 y evita la
    // cancelación de las raíces en tan(beta*d) para cargas casi adaptadas.
    const Cpx z = zLoad / z0;
    if (!std::isfinite(z.real()) || !std::isfinite(z.imag()) || !(z.real() > 0.0)) {
        res.error = "Carga normalizada fuera de rango numerico";
        return res;
    }
    const Cpx gammaLoad = (z - 1.0) / (z + 1.0);
    const double phi = std::atan2(2.0 * std::sqrt(z.real()), -std::abs(z - 1.0));

    auto solveBranch = [&](double phase, double& dLam, double& lShortLam, double& lOpenLam, double& verifyVswr) {
        // Carga ya adaptada: no requiere susceptancia, cualquier d sirve.
        dLam = z == Cpx(1.0, 0.0) ? 0.0 : wrapHalfLambda((std::arg(gammaLoad) - phase) / (4.0 * kPi));
        // Susceptancia normalizada b = B / Y0 en la unión del stub
        const double bd = 2.0 * kPi * dLam;
        const double c = std::cos(bd);
        const Cpx js(0.0, std::sin(bd));
        const Cpx yNormAtD = (c + z * js) / (z * c + js);
        const double b = yNormAtD.imag();

        // Stub en cortocircuito: y_stub = -j * cot(beta * l) = -j * b => tan(beta * l) = 1 / b
        // Stub en circuito abierto: y_stub = +j * tan(beta * l) = -j * b => tan(beta * l) = -b
        lShortLam = wrapHalfLambda(std::atan2(1.0, b) / (2.0 * kPi));
        lOpenLam = wrapHalfLambda(std::atan(-b) / (2.0 * kPi));

        // Autoverificación exacta con el stub en cortocircuito
        const double cotVal = 1.0 / std::tan(2.0 * kPi * lShortLam);
        const Cpx yTotalNorm = yNormAtD + Cpx(0.0, -cotVal);
        const double absG = std::abs((1.0 - yTotalNorm) / (1.0 + yTotalNorm));
        verifyVswr = (1.0 + absG) / std::max(1e-9, 1.0 - absG);
    };

    solveBranch(-phi, res.d1Lambda, res.lStub1ShortLambda, res.lStub1OpenLambda, res.verifyVswr1);
    solveBranch(+phi, res.d2Lambda, res.lStub2ShortLambda, res.lStub2OpenLambda, res.verifyVswr2);
    if (!std::isfinite(res.verifyVswr1) || !std::isfinite(res.verifyVswr2) ||
        res.verifyVswr1 > 1.000001 || res.verifyVswr2 > 1.000001) {
        res.error = "No se pudo verificar la adaptacion con precision suficiente";
        return res;
    }
    res.ok = true;
    return res;
}

PlaneWaveResult analyzePlaneWave(const PlaneWaveParams& p) {
    PlaneWaveResult r;
    if (p.freqHz <= 0.0 || p.er1 <= 0.0 || p.ur1 <= 0.0 || p.er2 <= 0.0 || p.ur2 <= 0.0 || p.sigma2 < 0.0) {
        r.error = "Parametros de medio invalidos para onda plana";
        return r;
    }
    const double w = 2.0 * kPi * p.freqHz;
    const double eps1 = p.er1 * kEps0;
    const double mu1 = p.ur1 * kMu0;
    const double eps2 = p.er2 * kEps0;
    const double mu2 = p.ur2 * kMu0;

    r.eta1 = std::sqrt(Cpx(mu1 / eps1, 0.0));
    // Medio 2 posiblemente con pérdidas: gamma2 = sqrt(j*w*mu2 * (sigma2 + j*w*eps2))
    const Cpx jwMu2(0.0, w * mu2);
    const Cpx sigJwEps2(p.sigma2, w * eps2);
    const Cpx gamma2 = std::sqrt(jwMu2 * sigJwEps2);
    r.alpha2 = std::max(0.0, gamma2.real());
    r.beta2 = std::max(0.0, gamma2.imag());
    r.eta2 = std::sqrt(jwMu2 / sigJwEps2);
    r.skinDepthM = (r.alpha2 > 1e-18) ? (1.0 / r.alpha2) : std::numeric_limits<double>::infinity();

    // Ángulo de Brewster (dieléctricos no magnéticos u_r1 == u_r2)
    r.brewsterAngleDeg = std::atan(std::sqrt(p.er2 / p.er1)) * 180.0 / kPi;

    const double n1 = std::sqrt(p.er1 * p.ur1);
    const double n2 = std::sqrt(p.er2 * p.ur2);
    if (n1 > n2 && p.sigma2 == 0.0) {
        r.criticalAngleDeg = std::asin(n2 / n1) * 180.0 / kPi;
    }

    const double thI = std::clamp(p.incidenceDeg, 0.0, 89.999) * kPi / 180.0;
    const double sinI = std::sin(thI);
    const double cosI = std::cos(thI);
    const Cpx k1(w * std::sqrt(mu1 * eps1), 0.0);
    const Cpx k2 = Cpx(0.0, -1.0) * gamma2; // k2 = beta2 - j*alpha2
    const Cpx sinT = (k1 / k2) * sinI;
    const Cpx cosT = std::sqrt(Cpx(1.0, 0.0) - sinT * sinT);

    r.hasTotalInternalReflection = (p.sigma2 == 0.0 && n1 > n2 && (n1 / n2) * sinI > 1.0);

    // Coeficientes de Fresnel (convención estándar Pozar/Cheng):
    // Gamma_perp = (eta2 cosI - eta1 cosT) / (eta2 cosI + eta1 cosT)
    // Gamma_par  = (eta2 cosT - eta1 cosI) / (eta2 cosT + eta1 cosI)
    r.fresnelPerp = (r.eta2 * cosI - r.eta1 * cosT) / (r.eta2 * cosI + r.eta1 * cosT);
    r.fresnelPar = (r.eta2 * cosT - r.eta1 * cosI) / (r.eta2 * cosT + r.eta1 * cosI);
    r.transPerp = Cpx(1.0, 0.0) + r.fresnelPerp;
    r.transPar = (2.0 * r.eta2 * cosI) / (r.eta2 * cosT + r.eta1 * cosI);
    r.reflectancePerp = std::norm(r.fresnelPerp);
    r.reflectancePar = std::norm(r.fresnelPar);

    r.ok = true;
    return r;
}

std::string transmissionLineToJson(const TransmissionLineResult& r) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"wavelengthM\":" << fmtNum(r.wavelengthM)
        << ",\"electricalLengthDeg\":" << fmtNum(r.electricalLengthDeg)
        << ",\"gammaLoad\":{\"re\":" << fmtNum(r.gammaLoad.real()) << ",\"im\":" << fmtNum(r.gammaLoad.imag()) << "}"
        << ",\"gammaIn\":{\"re\":" << fmtNum(r.gammaIn.real()) << ",\"im\":" << fmtNum(r.gammaIn.imag()) << "}"
        << ",\"zIn\":{\"re\":" << fmtNum(r.zIn.real()) << ",\"im\":" << fmtNum(r.zIn.imag()) << "}"
        << ",\"zNormLoad\":{\"re\":" << fmtNum(r.zNormLoad.real()) << ",\"im\":" << fmtNum(r.zNormLoad.imag()) << "}"
        << ",\"zNormIn\":{\"re\":" << fmtNum(r.zNormIn.real()) << ",\"im\":" << fmtNum(r.zNormIn.imag()) << "}"
        << ",\"vswr\":" << fmtNum(r.vswr)
        << ",\"returnLossDb\":" << fmtNum(r.returnLossDb)
        << ",\"mismatchLossDb\":" << fmtNum(r.mismatchLossDb)
        << ",\"swrCircleRadius\":" << fmtNum(r.swrCircleRadius)
        << ",\"smithArcRe\":" << vecToJson(r.smithArcRe)
        << ",\"smithArcIm\":" << vecToJson(r.smithArcIm) << '}';
    return oss.str();
}

std::string singleStubToJson(const SingleStubResult& r) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"d1Lambda\":" << fmtNum(r.d1Lambda)
        << ",\"lStub1ShortLambda\":" << fmtNum(r.lStub1ShortLambda)
        << ",\"lStub1OpenLambda\":" << fmtNum(r.lStub1OpenLambda)
        << ",\"verifyVswr1\":" << fmtNum(r.verifyVswr1)
        << ",\"d2Lambda\":" << fmtNum(r.d2Lambda)
        << ",\"lStub2ShortLambda\":" << fmtNum(r.lStub2ShortLambda)
        << ",\"lStub2OpenLambda\":" << fmtNum(r.lStub2OpenLambda)
        << ",\"verifyVswr2\":" << fmtNum(r.verifyVswr2) << '}';
    return oss.str();
}

std::string planeWaveToJson(const PlaneWaveResult& r) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"eta1\":{\"re\":" << fmtNum(r.eta1.real()) << ",\"im\":" << fmtNum(r.eta1.imag()) << "}"
        << ",\"eta2\":{\"re\":" << fmtNum(r.eta2.real()) << ",\"im\":" << fmtNum(r.eta2.imag()) << "}"
        << ",\"skinDepthM\":" << (std::isfinite(r.skinDepthM) ? fmtNum(r.skinDepthM) : "null")
        << ",\"brewsterAngleDeg\":" << fmtNum(r.brewsterAngleDeg)
        << ",\"criticalAngleDeg\":" << fmtNum(r.criticalAngleDeg)
        << ",\"hasTotalInternalReflection\":" << (r.hasTotalInternalReflection ? "true" : "false")
        << ",\"fresnelPerp\":{\"re\":" << fmtNum(r.fresnelPerp.real()) << ",\"im\":" << fmtNum(r.fresnelPerp.imag()) << "}"
        << ",\"fresnelPar\":{\"re\":" << fmtNum(r.fresnelPar.real()) << ",\"im\":" << fmtNum(r.fresnelPar.imag()) << "}"
        << ",\"reflectancePerp\":" << fmtNum(r.reflectancePerp)
        << ",\"reflectancePar\":" << fmtNum(r.reflectancePar) << '}';
    return oss.str();
}

} // namespace lab::dsp
