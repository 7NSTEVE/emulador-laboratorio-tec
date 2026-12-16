#pragma once
// em_engine — Motor analítico 1D para Teoría Electromagnética I y II:
// líneas de transmisión sin/con pérdidas, Carta de Smith (Gamma, VSWR, RL),
// transformador lambda/4, adaptador de stub simple en derivación,
// onda plana (profundidad pelicular, ángulo de Brewster y coeficientes de Fresnel).

#include <complex>
#include <string>
#include <vector>

namespace lab::dsp {

struct TransmissionLineParams {
    double z0 = 50.0;                           // impedancia característica [Ohm]
    std::complex<double> zLoad{100.0, 50.0};    // impedancia de carga [Ohm]
    double lengthM = 0.25;                      // longitud física [m]
    double freqHz = 300e6;                      // frecuencia [Hz]
    double velocityFactor = 1.0;                // v_p / c0
    double alphaNpM = 0.0;                      // atenuación [Np/m] (0 = sin pérdidas)
};

struct TransmissionLineResult {
    bool ok = false;
    std::string error;
    double wavelengthM = 0.0;
    double electricalLengthDeg = 0.0;
    std::complex<double> gammaLoad{0.0, 0.0};
    std::complex<double> gammaIn{0.0, 0.0};
    std::complex<double> zIn{0.0, 0.0};
    std::complex<double> zNormLoad{0.0, 0.0};
    std::complex<double> zNormIn{0.0, 0.0};
    double vswr = 1.0;
    double returnLossDb = 0.0;
    double mismatchLossDb = 0.0;
    double swrCircleRadius = 0.0;
    std::vector<double> smithArcRe; // trayectoria en el plano Gamma desde carga hacia generador
    std::vector<double> smithArcIm;
};

TransmissionLineResult analyzeTransmissionLine(const TransmissionLineParams& p);

struct QuarterWaveResult {
    bool ok = false;
    std::string error;
    double zQuarterWave = 0.0;
    double lengthM = 0.0;
    std::complex<double> zInAtDesign{0.0, 0.0};
};

QuarterWaveResult designQuarterWaveTransformer(double z0,
                                               double rLoad,
                                               double freqHz,
                                               double velocityFactor = 1.0);

struct SingleStubResult {
    bool ok = false;
    std::string error;
    double d1Lambda = 0.0;
    double lStub1ShortLambda = 0.0;
    double lStub1OpenLambda = 0.0;
    double verifyVswr1 = 0.0;
    double d2Lambda = 0.0;
    double lStub2ShortLambda = 0.0;
    double lStub2OpenLambda = 0.0;
    double verifyVswr2 = 0.0;
};

SingleStubResult designSingleShuntStub(double z0, std::complex<double> zLoad);

struct PlaneWaveParams {
    double freqHz = 1e9;
    double er1 = 1.0;
    double ur1 = 1.0;
    double er2 = 4.0;
    double ur2 = 1.0;
    double sigma2 = 0.0;        // conductividad del medio 2 [S/m]
    double incidenceDeg = 30.0; // ángulo de incidencia [grados]
};

struct PlaneWaveResult {
    bool ok = false;
    std::string error;
    std::complex<double> eta1{0.0, 0.0};
    std::complex<double> eta2{0.0, 0.0};
    double alpha2 = 0.0;
    double beta2 = 0.0;
    double skinDepthM = 0.0;
    double brewsterAngleDeg = 0.0;
    double criticalAngleDeg = 90.0;
    bool hasTotalInternalReflection = false;
    std::complex<double> fresnelPerp{0.0, 0.0}; // TE / s-polarización
    std::complex<double> fresnelPar{0.0, 0.0};  // TM / p-polarización
    std::complex<double> transPerp{0.0, 0.0};
    std::complex<double> transPar{0.0, 0.0};
    double reflectancePerp = 0.0;
    double reflectancePar = 0.0;
};

PlaneWaveResult analyzePlaneWave(const PlaneWaveParams& p);

std::string transmissionLineToJson(const TransmissionLineResult& r);
std::string singleStubToJson(const SingleStubResult& r);
std::string planeWaveToJson(const PlaneWaveResult& r);

} // namespace lab::dsp
