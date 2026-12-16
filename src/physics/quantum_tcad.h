#pragma once
// quantum_tcad — Solver cuantico autoconsistente 1D/2D Schrodinger-Poisson (biseccion de
// Sturm + iteracion inversa + mezclado Gummel/Anderson + potencial cuantico de Bohm) y
// transporte balistico/cuasi-balistico Landauer-NEGF para nodos sub-7 nm (7/5/3/2 nm
// FinFET y GAAFET Nanosheet). C++23 STL puro (cero Qt).

#include <string>
#include <vector>

namespace lab::physics {

struct QuantumTcadParams {
    std::string node = "3nm";           // "7nm" | "5nm" | "3nm" | "2nm"
    std::string architecture = "gaafet";// "finfet" | "gaafet"
    std::string channelMaterial = "Si"; // "Si" | "SiGe"
    double channelThicknessNm = 5.0;    // fin/nanosheet body thickness (nm)
    double gateLengthNm = 12.0;         // physical Lg (nm)
    double eotNm = 0.8;                 // HfO2 equivalent oxide thickness (0.6..1.2 nm)
    double vddV = 0.70;
    double tempK = 300.0;
    double acceptorDopingCm3 = 1e16;    // light channel doping
    int gridPoints = 64;
    int numSubbands = 4;
};

struct QuantumIvPoint {
    double vgsV = 0.0;
    double vdsV = 0.0;
    double idUAperUm = 0.0;
};

struct QuantumTcadResult {
    bool ok = false;
    std::string error;
    std::string node;
    std::string architecture;
    std::string channelMaterial;
    double gateLengthNm = 0.0;
    double channelThicknessNm = 0.0;
    double eotNm = 0.0;
    int spIterations = 0;
    bool spConverged = false;
    double groundSubbandEv = 0.0;
    double secondSubbandEv = 0.0;
    double quantumCentroidNm = 0.0;      // <z> from interface (nm)
    double quantumDeltaVthMv = 0.0;      // shift vs classical threshold (mV)
    double bohmPotentialPeakEv = 0.0;    // Density-Gradient quantum potential check
    double vthV = 0.0;
    double subthresholdSwingMvDec = 0.0; // SS (mV/dec)
    double diblMvPerV = 0.0;             // DIBL (mV/V)
    double iOnUAperUm = 0.0;
    double iOffNAperUm = 0.0;
    double onOffRatio = 0.0;
    std::vector<double> subbandEnergiesEv;
    std::vector<double> zGridNm;
    std::vector<double> chargeDensityM3;
    std::vector<QuantumIvPoint> idVgsLowVds;
    std::vector<QuantumIvPoint> idVgsHighVds;
    std::vector<QuantumIvPoint> idVdsFamily;
};

QuantumTcadResult simulateQuantumTcad(const QuantumTcadParams& params = {});
std::string quantumTcadResultToJson(const QuantumTcadResult& r);

} // namespace lab::physics
