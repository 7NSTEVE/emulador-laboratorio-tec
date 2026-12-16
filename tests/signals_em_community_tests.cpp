#include "curriculum/tec_resource_index.h"
#include "dsp/em_engine.h"
#include "dsp/signals_engine.h"
#include "electronics/ads1115_bpm.h"
#include "importers/ggb_importer.h"
#include "importers/stl_inspector.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace lab::dsp;
using namespace lab::electronics;
using namespace lab::importers;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& msg) {
    if (cond) ++g_pass;
    else {
        ++g_fail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

bool near(double a, double b, double tol) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}

int exportCrossCheckJson() {
    auto emitVec = [](const std::vector<double>& v) {
        std::ostringstream o;
        o << '[';
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (i > 0) o << ',';
            o << std::setprecision(17) << v[i];
        }
        o << ']';
        return o.str();
    };

    const auto butter = designButterworthLowpass(4, 250.0, 2000.0);
    const auto cheby = designChebyshev1Lowpass(4, 0.5, 250.0, 2000.0);
    const auto fir = designFirLowpass(40, 150.0, 10000.0);
    const auto t = timeAxis(1000.0, 256, false);
    const auto x = genMultitone(t, {50.0, 180.0}, {2.0, 0.8});
    const auto spec = computeSpectrum(x, 1000.0, WindowKind::Hann, false);
    const auto dsb = simulateAmDsbSc(10000.0, 5000, 300.0, 150.0, 0.0);
    const auto tec = simulateAmDsbScTec();
    const auto odd = genMultitone(timeAxis(1000.0, 255), {50.0, 180.0}, {2.0, 0.8});
    const auto hamming = computeSpectrum(odd, 1000.0, WindowKind::Hamming, false);
    const auto blackman = computeSpectrum(odd, 1000.0, WindowKind::Blackman, true);
    if (!dsb.ok || !tec.ok || dsb.demodulated.size() != 5000 || dsb.message.size() != 5000 ||
        !spec.ok || !hamming.ok || !blackman.ok) return 1;

    std::cout << "{"
              << "\"butter_b\":" << emitVec(butter.b)
              << ",\"butter_a\":" << emitVec(butter.a)
              << ",\"cheby_b\":" << emitVec(cheby.b)
              << ",\"cheby_a\":" << emitVec(cheby.a)
              << ",\"fir_b\":" << emitVec(fir.b)
              << ",\"spec_freq\":" << emitVec(spec.freqHz)
              << ",\"spec_magLin\":" << emitVec(spec.magLinear)
              << ",\"psd_hann\":" << emitVec(spec.psdLinearHz)
              << ",\"psd_hamming\":" << emitVec(hamming.psdLinearHz)
              << ",\"psd_blackman\":" << emitVec(blackman.psdLinearHz)
              << ",\"dsb_message\":" << emitVec(dsb.message)
              << ",\"dsb_modulated\":" << emitVec(dsb.modulated)
              << ",\"dsb_demod\":" << emitVec(dsb.demodulated)
              << ",\"dsb_tec_demod\":" << emitVec(tec.demodulated)
              << ",\"butter_pair\":" << filterPairToJson(designFilterPair("butterworth"))
              << ",\"cheby_pair\":" << filterPairToJson(designFilterPair("chebyshev1"))
              << ",\"notch_pair\":" << filterPairToJson(designFilterPair("notch"))
              << ",\"dsb_demod_corr\":" << std::setprecision(10) << dsb.recoveryCorrelation
              << ",\"dsb_demod_mid\":" << std::setprecision(10) << dsb.demodulated[2420]
              << ",\"dsb_msg_mid\":" << std::setprecision(10) << dsb.message[2400]
              << "}\n";
    return 0;
}

std::string makeUnitCubeAsciiStl() {
    // 12 triángulos de un cubo [0,1]^3 con normales salientes
    auto tri = [](double x0, double y0, double z0,
                  double x1, double y1, double z1,
                  double x2, double y2, double z2) {
        std::ostringstream o;
        o << "  facet normal 0 0 0\n    outer loop\n"
          << "      vertex " << x0 << " " << y0 << " " << z0 << "\n"
          << "      vertex " << x1 << " " << y1 << " " << z1 << "\n"
          << "      vertex " << x2 << " " << y2 << " " << z2 << "\n"
          << "    endloop\n  endfacet\n";
        return o.str();
    };
    std::ostringstream s;
    s << "solid unit_cube\n";
    // -Z
    s << tri(0,0,0, 0,1,0, 1,1,0) << tri(0,0,0, 1,1,0, 1,0,0);
    // +Z
    s << tri(0,0,1, 1,0,1, 1,1,1) << tri(0,0,1, 1,1,1, 0,1,1);
    // -Y
    s << tri(0,0,0, 1,0,0, 1,0,1) << tri(0,0,0, 1,0,1, 0,0,1);
    // +Y
    s << tri(0,1,0, 0,1,1, 1,1,1) << tri(0,1,0, 1,1,1, 1,1,0);
    // -X
    s << tri(0,0,0, 0,0,1, 0,1,1) << tri(0,0,0, 0,1,1, 0,1,0);
    // +X
    s << tri(1,0,0, 1,1,0, 1,1,1) << tri(1,0,0, 1,1,1, 1,0,1);
    s << "endsolid unit_cube\n";
    return s.str();
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "--export-crosscheck-json") {
        return exportCrossCheckJson();
    }

    // ========================================================================
    // 1. DSP, FFT, Filtros y Comunicaciones I/II
    // ========================================================================
    {
        const auto t = timeAxis(1024.0, 512, false);
        const auto x = genMultitone(t, {50.0, 200.0}, {2.0, 0.5});
        const auto sp = computeSpectrum(x, 1024.0, WindowKind::Hann, false);
        check(sp.ok && near(sp.peakFreqHz, 50.0, 0.01) && near(sp.peakMagLinear, 2.0, 0.01),
              "FFT/PSD detecta pico exacto en 50 Hz con amplitud 2.0");
        const auto spJson = spectrumToJson(sp);
        check(spJson.contains("\"magLinear\":[") && spJson.contains("\"psdLinearHz\":["),
              "FFT/PSD expone ambas escalas a CLI y MCP");
        const std::vector<double> clock{-1.0, -0.5, 0.0, 0.5, 1.0};
        check(genRect(clock, 2.0) == std::vector<double>({0,1,1,1,0}) &&
              genTri(clock) == std::vector<double>({0,0.5,1,0.5,0}) &&
              near(genSinc(clock)[2], 1.0, 1e-12) && near(genSinc(clock)[0], 0.0, 1e-12) &&
              genStep(clock) == std::vector<double>({0,0,1,1,1}) &&
              genPulse(clock, 1.0) == std::vector<double>({1,0,1,0,1}) &&
              near(genChirp(clock, 0.0, 1.0).back(), 1.0, 1e-12),
              "Sintesis rect/tri/sinc/escalon/pulso/chirp: origen y bordes");
        // La PSD unilateral integra a potencia media ponderada, incluso si se
        // rellena con ceros, si N es impar o si hay componente DC y de Nyquist.
        for (const auto window : {WindowKind::Rectangular, WindowKind::Hann, WindowKind::Hamming, WindowKind::Blackman}) {
            for (const auto n : {255, 256}) {
                auto source = genMultitone(timeAxis(1024, n), {0, 50, 512}, {1, 0.75, 2});
                const auto w = windowWeights(window, source.size());
                double energy = 0.0, norm = 0.0;
                for (std::size_t i = 0; i < w.size(); ++i) {
                    energy += std::pow(w[i] * source[i], 2);
                    norm += w[i] * w[i];
                }
                for (bool padded : {false, true}) {
                    const auto density = computeSpectrum(source, 1024, window, padded);
                    double integral = std::accumulate(density.psdLinearHz.begin(), density.psdLinearHz.end(), 0.0)
                                      * density.fs / density.fftSize;
                    bool consistent = density.ok && density.psdLinearHz.size() == density.fftSize / 2 + 1 &&
                        density.psdLinearHz.size() == density.psdDbHz.size();
                    for (std::size_t i = 0; consistent && i < density.psdDbHz.size(); ++i)
                        consistent = near(std::pow(10.0, density.psdDbHz[i] / 10.0),
                                          std::max(1e-18, density.psdLinearHz[i]), 1e-12);
                    check(consistent && near(integral, energy / norm, 1e-10), "PSD lineal/dB y Parseval");
                }
            }
        }

        // Bluestein FFT + IFFT roundtrip en longitud no potencia de 2 (N=300)
        std::vector<std::complex<double>> sig300(300);
        for (int i = 0; i < 300; ++i) sig300[static_cast<std::size_t>(i)] = {std::sin(0.1 * i), 0.2 * std::cos(0.3 * i)};
        const auto rt = ifft(fft(sig300));
        double maxErr = 0.0;
        for (int i = 0; i < 300; ++i) maxErr = std::max(maxErr, std::abs(rt[static_cast<std::size_t>(i)] - sig300[static_cast<std::size_t>(i)]));
        check(maxErr < 1e-10, "Bluestein FFT/IFFT roundtrip N=300 (<1e-10)");

        // Convolución y correlación
        const auto conv = convolve({1.0, 2.0, 3.0}, {1.0, 1.0});
        check(conv.size() == 4 && near(conv[0], 1.0, 1e-9) && near(conv[1], 3.0, 1e-9) &&
                  near(conv[2], 5.0, 1e-9) && near(conv[3], 3.0, 1e-9),
              "Convolucion discreta exacta");
        const auto corr = correlate({1.0, 2.0, 1.0}, {1.0, 2.0, 1.0});
        check(corr.size() == 5 && near(corr[2], 6.0, 1e-9), "Autocorrelacion en lag=0 igual a energia");

        // Filtros Butterworth, Chebyshev I, Notch 60 Hz
        const auto bw = designButterworthLowpass(4, 250.0, 2000.0);
        check(bw.ok, "Diseno Butterworth 4to orden");
        const auto bwResp = computeFilterResponse(bw, 401); // bin 100 = 250 Hz exacto
        check(bwResp.ok && near(bwResp.magDb[0], 0.0, 0.01) && near(bwResp.magDb[100], -3.0103, 0.05) &&
                  bwResp.magDb[200] < -20.0,
              "Butterworth 4to orden: 0 dB DC, -3.01 dB en fc=250 Hz, <-20 dB en 500 Hz");

        const auto ch = designChebyshev1Lowpass(4, 0.5, 250.0, 2000.0);
        check(ch.ok, "Diseno Chebyshev Tipo I 4to orden (0.5 dB)");
        const auto chResp = computeFilterResponse(ch, 401);
        check(chResp.ok && near(chResp.magDb[0], -0.5, 0.02) && near(chResp.magDb[100], -0.5, 0.05) &&
                  chResp.magDb[200] < -35.0,
              "Chebyshev I 4to orden: rizado 0.5 dB y atenuacion pronunciada");

        const auto notch = designNotchFilter(60.0, 20.0, 1000.0);
        const auto nResp = computeFilterResponse(notch, 501); // bin 60 = 60 Hz exacto
        check(notch.ok && nResp.ok && near(nResp.magDb[0], 0.0, 0.05) && nResp.magDb[60] < -40.0,
              "Notch 60 Hz rechaza >-40 dB en 60 Hz y preserva DC");
        for (const std::string kind : {"butterworth", "chebyshev1", "notch"}) {
            const auto pair = designFilterPair(kind);
            const auto& a = pair.analogResponse;
            const auto& d = pair.digitalResponse;
            const auto bin = kind == "notch" ? 60u : 100u;
            const auto reference = kind == "butterworth" ? -10.0 * std::log10(2.0) : -1.0;
            check(pair.ok && a.ok && d.ok && a.freqHz == d.freqHz && a.freqHz.size() == 501 &&
                  near(a.freqHz[bin], pair.cutoffHz, 1e-8) &&
                  (kind == "notch" ? a.magDb[bin] < -150 && d.magDb[bin] < -150
                                   : near(a.magDb[bin], reference, 1e-8) && near(d.magDb[bin], reference, 1e-8)),
                  "H(s) y H(z) con el mismo corte fisico: " + kind);
        }
        const auto oddFilter = designFilterPair("chebyshev1", 3, 0.5, 500);
        check(oddFilter.ok && near(oddFilter.analogResponse.magDb[0], 0.0, 1e-8) &&
              near(oddFilter.digitalResponse.magDb[0], 0.0, 1e-8), "Chebyshev impar: DC unitaria en s y z");

        // Comunicaciones: AM-DSB-LC, AM-DSB-SC coherente, FM/PM, BPSK/QPSK/FSK/ASK
        const auto amLc = simulateAmDsbLc();
        check(amLc.ok && amLc.recoveryCorrelation > 0.97, "AM-DSB-LC demodulacion de envolvente (r>0.97)");

        const auto amSc = simulateAmDsbSc(10000.0, 5000, 300.0, 150.0, 0.0);
        check(amSc.ok && amSc.recoveryCorrelation > 0.99, "AM-DSB-SC coherente recupera m(t) (r>0.99)");
        const auto tec = simulateAmDsbScTec();
        check(tec.ok && tec.lpfCutoffHz == 75.0 && amSc.lpfCutoffHz == 150.0 &&
              tec.modulated == amSc.modulated && tec.demodulated != amSc.demodulated &&
              tec.recoveryCorrelation > 0.99, "DSB-SC TEC: fir1(40,W*Ts) no confunde W con corte en Hz");
        const auto amScQuad = simulateAmDsbSc(10000.0, 5000, 300.0, 150.0, std::numbers::pi * 0.5);
        check(amScQuad.ok && std::abs(amScQuad.recoveryCorrelation) < 0.15,
              "AM-DSB-SC con error de fase 90 deg presenta desvanecimiento en cuadratura");

        const auto fm = simulateFmPm(20000.0, 0.05, 100.0, 1500.0, 3.0, false);
        const auto pm = simulateFmPm(20000.0, 0.05, 100.0, 1500.0, 2.0, true);
        check(fm.ok && fm.recoveryCorrelation > 0.98, "FM demodulacion analitica (r>0.98)");
        check(pm.ok && pm.recoveryCorrelation > 0.98, "PM demodulacion analitica (r>0.98)");

        const auto bpsk = simulateDigitalMod(DigitalModScheme::BPSK, 6.0, 20000, 42u);
        const auto qpsk = simulateDigitalMod(DigitalModScheme::QPSK, 6.0, 20000, 42u);
        const auto fsk = simulateDigitalMod(DigitalModScheme::FSK, 6.0, 10000, 42u);
        const auto ask = simulateDigitalMod(DigitalModScheme::ASK, 6.0, 10000, 42u);
        check(bpsk.ok && std::abs(bpsk.berSimulated - bpsk.berTheoretical) < 0.003,
              "BPSK BER simulada coincide con 0.5*erfc(sqrt(Eb/N0))");
        check(qpsk.ok && std::abs(qpsk.berSimulated - qpsk.berTheoretical) < 0.003 && !qpsk.eyeTraces.empty(),
              "QPSK Gray BER coincide con teoria y genera diagrama de ojo");
        check(fsk.ok && fsk.berTheoretical > bpsk.berTheoretical, "FSK requiere +3 dB frente a BPSK");
        check(ask.ok && ask.constellationI.size() == 400 && ask.ebN0CurveDb.size() >= 8,
              "ASK constelacion y curva BER generadas");
        for (const auto* d : {&ask, &fsk, &bpsk, &qpsk}) {
            bool sampled = d->eyeTime.size() == 33 && d->eyeTraces.size() == 24 &&
                d->eyeTime[16] == 1.0 && d->eyeTime.back() == 2.0 && d->eyeStartSymbol >= 0;
            for (std::size_t row = 0; sampled && row < d->eyeTraces.size(); ++row) {
                sampled = d->eyeTraces[row].size() == d->eyeTime.size();
                for (std::size_t k = 0; sampled && k <= 2; ++k) {
                    const auto idx = d->eyeStartSymbol + row + k;
                    const auto decision = d == &fsk ? d->constellationQ.at(idx) - d->constellationI.at(idx)
                                                    : d->constellationI.at(idx);
                    sampled = near(d->eyeTraces[row][16*k], decision, 1e-12);
                }
            }
            check(sampled && digitalModToJson(*d).contains("\"eyeTraces\":[[") &&
                  near(d->eyeThreshold, d == &ask ? std::numbers::sqrt2/2 : 0.0, 1e-12),
                  "Ojo y constelacion proceden de los mismos simbolos recibidos: " + d->schemeName);
        }
    }

    // ========================================================================
    // 2. Electromagnetismo 1D: Lineas, Carta de Smith, Stub, Fresnel/Brewster
    // ========================================================================
    {
        // Carga adaptada
        const auto matched = analyzeTransmissionLine({50.0, {50.0, 0.0}, 0.25, 300e6, 1.0, 0.0});
        check(matched.ok && near(matched.vswr, 1.0, 1e-6) && matched.returnLossDb > 100.0,
              "Linea adaptada Z_L=Z_0 -> VSWR=1, RL>100 dB");

        // Carga 100 Ohm en linea de 50 Ohm de longitud exacta lambda/4 -> Z_in = 50^2/100 = 25 Ohm, VSWR = 2.0
        const double qLen = 0.25 * (299792458.0 / 300e6);
        const auto qLine = analyzeTransmissionLine({50.0, {100.0, 0.0}, qLen, 300e6, 1.0, 0.0});
        check(qLine.ok && near(qLine.vswr, 2.0, 1e-6) && near(qLine.zIn.real(), 25.0, 1e-6) && near(qLine.zIn.imag(), 0.0, 1e-6),
              "Inversion lambda/4: Z_in = Z0^2/Z_L = 25 Ohm, VSWR = 2.0");

        // Linea con perdidas: |Gamma_in| = |Gamma_L| * exp(-2*alpha*l)
        const auto lossy = analyzeTransmissionLine({50.0, {150.0, 0.0}, 1.0, 300e6, 1.0, 0.2});
        check(lossy.ok && near(std::abs(lossy.gammaIn), 0.5 * std::exp(-0.4), 1e-6),
              "Linea con perdidas atenua |Gamma_in| = |Gamma_L| exp(-2*alpha*l)");

        // Transformador lambda/4: 50 Ohm -> 200 Ohm => Zq = 100 Ohm
        const auto qw = designQuarterWaveTransformer(50.0, 200.0, 1e9, 1.0);
        check(qw.ok && near(qw.zQuarterWave, 100.0, 1e-6) && near(qw.zInAtDesign.real(), 50.0, 1e-6),
              "Transformador lambda/4 Zq=100 Ohm adapta 200 Ohm a 50 Ohm");

        // Adaptador de stub simple en derivacion (Pozar ej. 5.2: Z_L = 60 - j80 Ohm en Z0 = 50 Ohm)
        const auto stub = designSingleShuntStub(50.0, {60.0, -80.0});
        check(stub.ok && near(stub.verifyVswr1, 1.0, 1e-4) && near(stub.verifyVswr2, 1.0, 1e-4),
              "Stub simple en derivacion adapta carga compleja con VSWR=1.000 en ambas ramas");
        const auto resonant = designSingleShuntStub(50.0, {50.0, 50.0});
        check(resonant.ok && near(resonant.d1Lambda, 0.25, 1e-12) &&
              near(resonant.d2Lambda, 0.42620819117478337, 1e-12) &&
              near(resonant.lStub1ShortLambda, 0.125, 1e-12) && near(resonant.lStub1OpenLambda, 0.375, 1e-12),
              "Stub con R=Z0 y reactancia conserva la solucion de un cuarto de onda");
        // Verificacion independiente de ramas abiertas/cortas: giro del coeficiente de reflexion.
        int matchedStubs = 0;
        for (double r : {0.01, 0.1, 0.5, 0.75, 1.0-1e-8, 1.0-1e-12, 1.0, 1.0+1e-12, 1.0+1e-8, 2., 5., 10., 100.}) {
            for (int x = -10; x <= 10; ++x) {
                const std::complex<double> z{r, static_cast<double>(x)};
                const auto pair = designSingleShuntStub(50., z * 50.);
                auto valid = [&](double d, double ls, double lo) {
                    constexpr double tau = 2.0 * std::numbers::pi;
                    const auto g = (z - 1.0) / (z + 1.0) * std::polar(1.0, -2.0 * tau * d);
                    const auto y = (1.0 - g) / (1.0 + g);
                    const std::complex<double> j(0.0, 1.0);
                    return d >= 0 && d < 0.5 && ls >= 0 && ls < 0.5 && lo >= 0 && lo < 0.5 &&
                        std::abs(y - j / std::tan(tau * ls) - 1.0) < 1e-8 &&
                        std::abs(y + j * std::tan(tau * lo) - 1.0) < 1e-8;
                };
                if (pair.ok && (z == 1.0 || pair.d1Lambda != pair.d2Lambda) &&
                    valid(pair.d1Lambda, pair.lStub1ShortLambda, pair.lStub1OpenLambda) &&
                    valid(pair.d2Lambda, pair.lStub2ShortLambda, pair.lStub2OpenLambda)) ++matchedStubs;
            }
        }
        check(matchedStubs == 273, "273 cargas: ambas ramas de stub abierto/corto adaptan sin duplicar soluciones");

        // Onda plana: Aire -> dielectrico er2=4 en angulo de Brewster (63.4349 deg) -> Gamma_par = 0
        const double thB = std::atan(2.0) * 180.0 / std::numbers::pi;
        const auto pwB = analyzePlaneWave({1e9, 1.0, 1.0, 4.0, 1.0, 0.0, thB});
        check(pwB.ok && near(pwB.brewsterAngleDeg, thB, 1e-6) && std::abs(pwB.fresnelPar) < 1e-6,
              "Angulo de Brewster exacto (63.435 deg) anula reflexion TM");

        // Profundidad pelicular en cobre a 1 MHz (sigma = 5.8e7 S/m => delta ~= 66.09 um)
        const auto pwCu = analyzePlaneWave({1e6, 1.0, 1.0, 1.0, 1.0, 5.8e7, 0.0});
        const double deltaRef = 1.0 / std::sqrt(std::numbers::pi * 1e6 * (4.0 * std::numbers::pi * 1e-7) * 5.8e7);
        check(pwCu.ok && near(pwCu.skinDepthM, deltaRef, 1e-7),
              "Profundidad pelicular en cobre a 1 MHz (~66.1 um)");

        // Reflexion interna total (er1=4 -> er2=1, theta_c=30 deg, incidencia 45 deg)
        const auto pwTir = analyzePlaneWave({1e9, 4.0, 1.0, 1.0, 1.0, 0.0, 45.0});
        check(pwTir.ok && near(pwTir.criticalAngleDeg, 30.0, 1e-5) && pwTir.hasTotalInternalReflection &&
                  near(pwTir.reflectancePerp, 1.0, 1e-6) && near(pwTir.reflectancePar, 1.0, 1e-6),
              "Reflexion interna total con |Gamma|=1 por encima del angulo critico");
    }

    // ========================================================================
    // 3. ADS1115 16-bit + PPG/BPM Educativo + STL ASCII
    // ========================================================================
    {
        check(near(ads1115LsbVolts(Ads1115Pga::Fs4_096V), 125e-6, 1e-10), "ADS1115 LSB @ +-4.096V = 125 uV");
        check(ads1115Quantize(1.0, Ads1115Pga::Fs4_096V) == 8000, "ADS1115 cuantizacion 1.0 V == 8000 cuentas");
        check(ads1115Quantize(10.0, Ads1115Pga::Fs4_096V) == 32767, "ADS1115 saturacion positiva 32767");

        for (double bpmTarget : {60.0, 75.0, 120.0}) {
            PpgSynthParams sp;
            sp.targetBpm = bpmTarget;
            sp.durationS = 10.0;
            sp.hum60HzAmpV = 0.08;
            const auto res = simulateAndAnalyzePpg(sp);
            check(res.ok && res.educationalSynthetic && near(res.estimatedBpm, bpmTarget, 2.0),
                  "ADS1115+Notch60Hz estima BPM dentro de +-2 BPM para objetivo=" + std::to_string(static_cast<int>(bpmTarget)));
        }

        // STL ASCII cubo unitario (area=6, volumen=1)
        const std::string cube = makeUnitCubeAsciiStl();
        const std::span<const std::uint8_t> cubeSpan(reinterpret_cast<const std::uint8_t*>(cube.data()), cube.size());
        const auto cubeStl = inspectStlBytes(cubeSpan, "unit_cube.stl");
        check(cubeStl.ok && cubeStl.format == "ascii" && cubeStl.triangleCount == 12 &&
                  near(cubeStl.surfaceAreaMm2, 6.0, 1e-6) && near(cubeStl.volumeMm3, 1.0, 1e-6),
              "STL ASCII cubo unitario: 12 triangulos, area=6 mm2, volumen=1 mm3");
    }

    // ========================================================================
    // 4. Pruebas negativas estrictas
    // ========================================================================
    {
        check(!designButterworthLowpass(4, 1000.0, 2000.0).ok, "Butterworth rechaza fc >= fs/2");
        const double nan = std::numeric_limits<double>::quiet_NaN();
        check(!designFilterPair("butterworth", 2.5).ok && !designFilterPair("notch", 500, 5, 1000).ok &&
              !designFilterPair("chebyshev1", 4, nan).ok && !designFilterPair("unknown").ok,
              "Filtro rechaza familia, orden, Nyquist o rizado invalidos");
        check(!computeSpectrum({1, 2, nan, 3}, 1000.0).ok && !simulateDigitalMod(DigitalModScheme::ASK, nan).ok
                  && !simulateAmDsbSc(10000, 5000, 300, 150, nan).ok, "DSP rechaza entradas no finitas");
        check(!analyzeTransmissionLine({50.0, {-10.0, 0.0}, 0.1, 1e9, 1.0, 0.0}).ok,
              "Linea EM rechaza resistencia de carga negativa");
        check(!designSingleShuntStub(nan, {50., 0.}).ok && !designSingleShuntStub(50., {50., nan}).ok &&
              !designSingleShuntStub(50., {0., 1.}).ok, "Stub rechaza valores no finitos y carga sin disipacion");
        const std::vector<std::uint8_t> junk = {'B', 'A', 'D', 'D', 'A', 'T', 'A'};
        check(!parseGgbBytes(junk, "bad.ggb").ok, "GGB corrupto rechazado");
        GgbDocument synthetic;
        synthetic.ok = true;
        GgbElement slider;
        slider.type = "numeric"; slider.label = "a"; slider.hasValue = true; slider.value = 0.38;
        slider.isSlider = true; slider.sliderMin = -5.; slider.sliderMax = 5.;
        GgbElement oldVector;
        oldVector.type = "vector3d"; oldVector.label = "u"; oldVector.hasCoords = true;
        oldVector.x = 1.; oldVector.y = 2.76; oldVector.z = 1.1;
        synthetic.elements = {slider, oldVector};
        synthetic.expressions = {{"a","0.38"}, {"A","(1,2,3)"}, {"B","(0,-2*a,5*a)"}};
        synthetic.commands = {{"Vector","B, A","u"}};
        const auto moved = evaluateGgbDocument(synthetic, {{"a", 2.0}});
        check(moved.ok && std::any_of(moved.points.begin(), moved.points.end(), [](const auto& p) {
            return p.label == "u" && p.is3d && near(p.x, 1., 1e-12) && near(p.y, 6., 1e-12) &&
                   near(p.z, -7., 1e-12);
        }), "GGB sintetico: Vector(B,A) debe seguir a B, no conservar las coordenadas del ZIP");
        check(!evaluateGgbDocument(synthetic, {{"a", 6.0}}).ok &&
              !evaluateGgbDocument(synthetic, {{"a", nan}}).ok &&
              !evaluateGgbDocument(synthetic, {{"desconocido", 0.0}}).ok,
              "GGB: rechaza deslizadores inexistentes y valores no finitos/fuera de rango");
        std::vector<std::uint8_t> truncStl(90, 0);
        truncStl[80] = 5; // declara 5 triangulos (requiere 84+250=334 bytes) pero solo tiene 90
        check(!inspectStlBytes(truncStl, "trunc.stl").ok, "STL binario truncado rechazado");
        PpgSynthParams badPpg;
        badPpg.targetBpm = 5.0;
        check(!simulateAndAnalyzePpg(badPpg).ok, "PPG rechaza BPM fuera de rango");
    }

    // ========================================================================
    // 5. Archivos reales del Drive TEC: 4/4 .ggb y laptop-case.stl
    // ========================================================================
    const auto driveRoot = lab::curriculum::TecResourceIndex::discoverDriveRoot();
    if (driveRoot.has_value()) {
        const fs::path copyRoot = *driveRoot / fs::path(u8"Tec San Carlos (copia parcial)");
        const std::vector<fs::path> ggbs = {
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Señales y Sistemas/Simulaciones/P28.ggb"),
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Señales y Sistemas/Simulaciones/P40.ggb"),
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Teoría Electromagnética I/Simulaciones/P1.21.ggb"),
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Teoría Electromagnética I/Simulaciones/P2.17.ggb")
        };
        int ggbOk = 0;
        for (const auto& p : ggbs) {
            if (!fs::exists(p)) continue;
            const auto doc = parseGgbFile(p);
            check(doc.ok && doc.sha256.size() == 64 && doc.format == "5.0" &&
                      !doc.elements.empty() && !doc.expressions.empty() &&
                      doc.hasThumbnail && doc.thumbnailWidth > 100 && doc.thumbnailHeight > 100,
                  "GGB real parseado con XML + thumbnail + SHA-256: " + p.filename().string());
            if (doc.ok) ++ggbOk;
            auto pointAt = [](const GgbEvalResult& result, const std::string& label, double x, double y, double z) {
                return result.ok && std::any_of(result.points.begin(), result.points.end(), [&](const auto& pt) {
                    return pt.label == label && near(pt.x, x, 1e-9) && near(pt.y, y, 1e-9) && near(pt.z, z, 1e-9);
                });
            };
            if (p.filename() == "P40.ggb") {
                check(std::any_of(doc.elements.begin(), doc.elements.end(), [](const auto& e) {
                    return e.label == "b" && e.isSlider && near(e.sliderMin, 0., 1e-12) &&
                           near(e.sliderMax, 2.0 * std::numbers::pi, 1e-12) && e.value <= e.sliderMax;
                }), "P40.ggb: limite de b=5.2 es 2*pi y no 0");
                const auto ev = evaluateGgbDocument(doc, {{"b", 0.}});
                check(pointAt(ev, "A", 5.7, -1.8, 0.) && pointAt(ev, "v", 5.7, -1.8, 0.) &&
                      pointAt(ev, "w", 0.7, 0.2, 0.), "P40.ggb: b=0 propaga A, v y w=v+u");
            } else if (p.filename() == "P28.ggb") {
                const auto ev = evaluateGgbDocument(doc, {{"a", 1.}, {"b", 2.}, {"d", 0.}, {"f", 3.}});
                check(pointAt(ev, "u", -1., -2., 0.) && pointAt(ev, "v", 2., -2., 0.) &&
                      pointAt(ev, "A", 2., -2., 0.), "P28.ggb: negacion y diferencia de vectores y puntos");
            } else if (p.filename() == "P2.17.ggb") {
                const auto ev = evaluateGgbDocument(doc, {{"a", 2.}});
                check(pointAt(ev, "B", 0., -4., 10.) && pointAt(ev, "u", 1., 6., -7.),
                      "P2.17.ggb: a=2 recalcula B y el vector dirigido u=A-B");
            } else if (p.filename() == "P1.21.ggb") {
                const auto ev = evaluateGgbDocument(doc);
                check(pointAt(ev, "d", -4., -6., 9.) && pointAt(ev, "g", .832, -.555, 0.),
                      "P1.21.ggb: diferencia de vectores y coordenadas 3D conservadas");
            }
        }
        check(ggbOk == 4, "4/4 archivos .ggb reales validados (count=" + std::to_string(ggbOk) + ")");

        const fs::path stlPath = copyRoot / fs::path(u8"02 Electrónica Analógica/Procesamiento Electrónico de Potencia/Material/Modelos 3D/laptop-case.stl");
        if (fs::exists(stlPath)) {
            const auto stl = inspectStlFile(stlPath);
            check(stl.ok && stl.format == "binary" && stl.triangleCount == 48740 &&
                      stl.sha256.size() == 64 && stl.surfaceAreaMm2 > 1000.0 && stl.volumeMm3 > 1000.0,
                  "laptop-case.stl real validado (48740 triangulos, area y volumen positivos)");
        }
    } else {
        std::cout << "[INFO] Recursos Drive TEC no presente localmente; pruebas externas omitidas.\n";
    }

    std::cout << "signals_em_community_tests: " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
