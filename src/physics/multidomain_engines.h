#pragma once
// Multi-Domain Engineering Physics Engines (Plan v4):
// 1. 2D Electromagnetic Field Solver (Laplace/Poisson SOR + Biot-Savart/Helmholtz)
// 2. Coupled Electromechanical DC/BLDC Machine (Electrical + Mechanical + Thermal + Stall)
// 3. Switched-Mode Power Converters (Buck / Boost / Buck-Boost) & 3-Phase Y/Delta
// 4. Microelectronics / VLSI CMOS Cell VTC, Noise Margins, Dynamic Power, Elmore RC & DRC
// 5. Biomedical Educational ECG (AD8232 + Notch 60 Hz + threshold QRS)
// 6. General Physics II & III Bench (Damped SHM, Bernoulli/Venturi, Carnot, Optics)
// 7. Digital Timing Engine (Propagation Delay, Setup/Hold Metastability, Bus Contention, Glitches)
// Pure C++23 STL (zero Qt dependencies).

#include "digital/digital_engine.h"

#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace lab::physics {

// 1. 2D Electromagnetism
struct Em2dElectrostaticResult {
    bool ok = false;
    std::string error;
    std::string mode; // "parallel_plate" | "coax"
    int nx = 0, ny = 0;
    int iterations = 0;
    double maxResidual = 0.0;
    double maxEFieldVm = 0.0;
    double storedEnergyJm = 0.0;
    double capacitanceNumericalFm = 0.0;
    double capacitanceAnalyticalFm = 0.0;
    double relErrorPct = 0.0;
    std::vector<double> midlinePotentialV;
};

struct Em2dMagnetostaticResult {
    bool ok = false;
    std::string error;
    std::string mode; // "wire" | "loop" | "helmholtz"
    double bCenterT = 0.0;
    double bAnalyticalT = 0.0;
    double relErrorPct = 0.0;
    double uniformityPct = 0.0; // Helmholtz homogeneity over [-0.2R, +0.2R]
    std::vector<double> axisPosM;
    std::vector<double> axisFieldT;
};

// parallel_plate: 1 m x 1 m, grounded bottom, top at voltageV, insulated sides.
// rhoCm3 is a uniform prescribed volume charge density (C/m^3), not a sheet
// charge. Zero recovers Laplace. The coaxial example is charge-free only.
Em2dElectrostaticResult solveElectrostatic2D(const std::string& mode = "parallel_plate",
                                             int gridN = 65,
                                             double voltageV = 10.0,
                                             double er = 4.4,
                                             double rhoCm3 = 0.0);
std::string em2dElectrostaticToJson(const Em2dElectrostaticResult& r);

Em2dMagnetostaticResult solveMagnetostatic2D(const std::string& mode = "helmholtz",
                                             double currentA = 2.0,
                                             double radiusM = 0.1,
                                             int turns = 100);
std::string em2dMagnetostaticToJson(const Em2dMagnetostaticResult& r);

// 2. Coupled Electromechanical DC Machine
struct DcMotorParams {
    double vaV = 12.0;
    double raOhms = 2.0;
    double laH = 0.005;
    double keVsRad = 0.1;
    double ktNmA = 0.1;
    double jKgM2 = 0.002;
    double bNmsRad = 0.0001;
    double loadTorqueNm = 0.05;
    double rThKW = 15.0;
    double cThJK = 4.0;
    double tAmbC = 25.0;
    double tMaxC = 130.0;
    bool lockedRotorFault = false;
    double durationS = 2.0;
    double dtS = 0.0005;
};

struct DcMotorResult {
    bool ok = false;
    std::string error;
    double steadyCurrentA = 0.0;
    double steadyOmegaRadS = 0.0;
    double steadyRpm = 0.0;
    double steadyTorqueNm = 0.0;
    double steadyBackEmfV = 0.0;
    double peakCurrentA = 0.0;
    double finalTempC = 25.0;
    bool thermalTrip = false;
    double electricalPowerW = 0.0;
    double copperLossW = 0.0;
    double mechanicalPowerW = 0.0;
    double energyBalanceResidualW = 0.0; // mean electrical + mechanical imbalance
    double efficiencyPct = 0.0;
    // Integrated from rest at ambient temperature, not final power times duration.
    double electricalEnergyJ = 0.0;
    double magneticEnergyJ = 0.0;
    double kineticEnergyJ = 0.0;
    double shaftWorkJ = 0.0;
    double viscousLossJ = 0.0;
    double copperLossJ = 0.0;
    double heatStoredJ = 0.0;
    double heatReleasedJ = 0.0;
    double thermalBalanceResidualW = 0.0;
    // Diagnostic threshold crossing, not a power disconnect or a fuse model.
    double thermalTripTimeS = -1.0; // JSON null when the threshold was not crossed
    double peakTempC = 25.0;
};

DcMotorResult simulateDcMotorCoupled(const DcMotorParams& p);
std::string dcMotorToJson(const DcMotorResult& r);

// 3. Switched-Mode Power Converters & Three-Phase Network
struct PowerConverterParams {
    std::string topology = "buck"; // "buck" | "boost" | "buck_boost"
    double vinV = 24.0;
    double duty = 0.5;
    double fSwHz = 50000.0;
    double lH = 220e-6;
    double cF = 100e-6;
    double rLoadOhms = 10.0;
    double rdsOnOhms = 0.05;
    double rLOhms = 0.08;
    double esrCOhms = 0.03;
    double vfDiodeV = 0.45;
};

struct PowerConverterResult {
    bool ok = false;
    std::string error;
    std::string topology;
    double voutIdealV = 0.0;
    double voutAvgV = 0.0;
    double voutRippleVpp = 0.0;
    double iInductorAvgA = 0.0;
    double iInductorRippleApp = 0.0;
    bool ccmMode = true;
    double pInW = 0.0;
    double pOutW = 0.0;
    double efficiencyPct = 0.0;
    double switchConductionLossW = 0.0;
    double inductorCopperLossW = 0.0;
    double capacitorEsrLossW = 0.0;
    double diodeLossW = 0.0;
    double storedEnergyRateW = 0.0; // signed d(E_L + E_C)/dt over measured cycles
    double powerBalanceResidualW = 0.0;
};

PowerConverterResult simulatePowerConverter(const PowerConverterParams& p);
std::string powerConverterToJson(const PowerConverterResult& r);

struct ThreePhaseResult {
    bool ok = false;
    std::string error;
    bool deltaLoad = false;
    bool floatingNeutral = false; // Three-wire star; not applicable to delta.
    double vLineRmsV = 208.0;
    double vPhaseRmsV = 120.088; // Common branch voltage only; JSON null for floating star.
    double vBranchARmsV = 0.0, vBranchBRmsV = 0.0, vBranchCRmsV = 0.0; // A/B/C or AB/BC/CA
    double neutralShiftRealV = 0.0, neutralShiftImagV = 0.0, neutralShiftRmsV = 0.0;
    double kclResidualA = 0.0;
    double iLineA = 0.0, iLineB = 0.0, iLineC = 0.0;
    double neutralCurrentA = 0.0;
    double activePowerW = 0.0;
    double reactivePowerVar = 0.0;
    double apparentPowerVA = 0.0;
    double powerFactor = std::numeric_limits<double>::quiet_NaN(); // Net P / |sum(S_branch)|; JSON null at cancellation.
    double unbalancePct = 0.0;
    bool powerFactorDefined = false;
};

ThreePhaseResult analyzeThreePhaseNetwork(double vLineRmsV,
                                          double rA, double xA,
                                          double rB, double xB,
                                          double rC, double xC,
                                          bool deltaLoad = false,
                                          bool floatingNeutral = false);
std::string threePhaseToJson(const ThreePhaseResult& r);

// 4. Microelectronics / VLSI CMOS Cell & DRC
struct VlsiCmosParams {
    double vddV = 1.8;
    double vtnV = 0.42;
    double vtpV = 0.45; // magnitude |Vtp|
    double knUaV2 = 220.0; // mu_n * Cox
    double kpUaV2 = 95.0;  // mu_p * Cox
    double wnUm = 0.5;
    double wpUm = 1.15;
    double lUm = 0.13;
    double cLoadF = 20e-15;
    double freqHz = 500e6;
    double activityAlpha = 0.5;
    double wireSegmentsR = 120.0;
    double wireSegmentsC = 8e-15;
    int wireSegments = 4;
    double metalWidthNm = 180.0;
    double metalSpacingNm = 180.0;
    double minRuleWidthNm = 140.0;
    double minRuleSpacingNm = 140.0;
};

struct VlsiCmosResult {
    bool ok = false;
    std::string error;
    double vmV = 0.0;
    double vilV = 0.0, vihV = 0.0;
    double volV = 0.0, vohV = 0.0;
    double nmlV = 0.0, nmhV = 0.0;
    double dynamicPowerW = 0.0;
    double elmoreDelayPs = 0.0;
    bool drcPassed = true;
    std::vector<std::string> drcViolations;
};

VlsiCmosResult simulateVlsiCmosInverter(const VlsiCmosParams& p);
std::string vlsiCmosToJson(const VlsiCmosResult& r);

// 5. Biomedical Educational ECG (AD8232 + Notch 60 Hz + threshold QRS)
struct EcgEducationalResult {
    bool ok = false;
    bool educationalOnly = true;
    bool clinicallyValidated = false;
    double targetBpm = 72.0;
    double measuredBpm = 0.0;
    double bpmError = 0.0;
    double snrImprovementDb = 0.0;
    int qrsPeaksDetected = 0;
    std::string disclaimer;
};

EcgEducationalResult simulateEcgAd8232(double targetBpm = 72.0, double hum60HzV = 0.08, double sampleRateHz = 250.0);
std::string ecgEducationalToJson(const EcgEducationalResult& r);

// 6. General Physics II & III Bench
// wire_null:I1_A:I2_A:d_m. Signed fields along y at an interior null only.
struct WireNullFields {
    double current1A, current2A, separationM;
    double by1T, by2T;
    double biotSavartBy1T, biotSavartBy2T;
};

struct PhysicsBenchResult {
    bool ok = false;
    std::string error;
    std::string experiment; // "shm" | "venturi" | "carnot" | "optics" | "wire_null"
    double primaryMetric = 0.0;
    double secondaryMetric = 0.0;
    double tertiaryMetric = 0.0;
    bool conservationVerified = false;
    std::string summary;
    std::optional<WireNullFields> wireNull;
};

PhysicsBenchResult simulatePhysicsExperiment(const std::string& experiment,
                                             double p1 = 0.0, double p2 = 0.0, double p3 = 0.0);
std::string physicsBenchToJson(const PhysicsBenchResult& r);

// 7. Digital Timing, Metastability, Bus Contention & Static-Hazard Glitches
struct DigitalTimingResult {
    bool ok = false;
    std::string logicFamily; // "74LS" | "74HC" | "CD4000"
    double tpLH_ns = 0.0;
    double tpHL_ns = 0.0;
    double tSetup_ns = 0.0;
    double tHold_ns = 0.0;
    bool setupViolation = false;
    bool holdViolation = false;
    bool metastableOutput = false;
    lab::digital::Logic flipFlopQ = lab::digital::Logic::Zero;
    bool busContention = false;
    lab::digital::Logic resolvedBus = lab::digital::Logic::Z;
    bool staticHazardGlitch = false;
    double glitchWidthNs = 0.0;
};

DigitalTimingResult analyzeDigitalTiming(const std::string& logicFamily,
                                         double dataArrivalBeforeClkNs,
                                         double dataHoldAfterClkNs,
                                         const std::vector<lab::digital::Logic>& busDrivers,
                                         bool checkComplementHazard = true);
std::string digitalTimingToJson(const DigitalTimingResult& r);

// 8. 3D Volumetric Electromagnetic Solvers (Yee 3D FDTD Cavity + 3D Laplace/Poisson SOR)
struct Em3dFdtdParams {
    double aM = 0.06;         // X cavity width (m)
    double bM = 0.04;         // Y cavity height (m)
    double dM = 0.08;         // Z cavity length (m)
    double er = 1.0;          // Relative permittivity
    int nx = 18;
    int ny = 12;
    int nz = 24;
    int timeSteps = 1600;
};

struct Em3dFdtdResult {
    bool ok = false;
    std::string error;
    int nx = 0, ny = 0, nz = 0;
    int timeSteps = 0;
    double dtPs = 0.0;
    double courantNumber = 0.0;
    bool cflStable = false;
    double peakFreqGHz = 0.0;
    double analyticalTe101GHz = 0.0;
    double relErrorPct = 0.0;
    double totalEmEnergyJ = 0.0;
    std::vector<double> probeEySeries;
};

Em3dFdtdResult solveEm3dFdtdCavity(const Em3dFdtdParams& p = {});
std::string em3dFdtdToJson(const Em3dFdtdResult& r);

// 8B. 3D Yee FDTD Rectangular Waveguide (TE10 mode with 1st-order Mur Absorbing Boundary Conditions)
struct Em3dWaveguideParams {
    double aM = 0.02286;      // WR-90 X-band width (m) -> fc(TE10) ~ 6.557 GHz
    double bM = 0.01016;      // WR-90 height (m)
    double lengthM = 0.090;   // Z propagation length (m)
    double freqGHz = 10.0;    // Excitation frequency (GHz)
    double er = 1.0;          // Dielectric relative permittivity
    int nx = 14;
    int ny = 8;
    int nz = 48;
    int timeSteps = 1600;
};

struct Em3dWaveguideResult {
    bool ok = false;
    std::string error;
    double freqGHz = 0.0;
    double cutoffTe10GHz = 0.0;
    bool propagating = false;
    bool cflStable = false;
    double courantNumber = 0.0;
    double dtPs = 0.0;
    double guidedWavelengthMm = 0.0;
    double waveImpedanceOhm = 0.0;
    double analyticalAttenDb = 0.0;
    double measuredAttenDb = 0.0;
    double nearProbeRms = 0.0;
    double farProbeRms = 0.0;
    double murBoundaryReflectionCoeff = 0.0;
};

Em3dWaveguideResult solveEm3dWaveguideTe10(const Em3dWaveguideParams& p = {});
std::string em3dWaveguideToJson(const Em3dWaveguideResult& r);

struct Em3dElectrostaticResult {
    bool ok = false;
    std::string error;
    std::string mode; // "parallel_plate_3d" | "sphere"
    int n = 0;
    int iterations = 0;
    double maxResidual = 0.0;
    double storedEnergyJ = 0.0;
    double capacitanceNumericalF = 0.0;
    double capacitanceAnalyticalF = 0.0;
    double relErrorPct = 0.0;
};

Em3dElectrostaticResult solveElectrostatic3D(const std::string& mode = "parallel_plate_3d",
                                             int gridN = 25,
                                             double voltageV = 10.0,
                                             double er = 4.4);
std::string em3dElectrostaticToJson(const Em3dElectrostaticResult& r);

// 8C. 3D Berenger Split-Field PML Absorbing Boundary FDTD
struct Em3dPmlParams {
    int nx = 22;           // Total grid including PML on both faces
    int ny = 22;
    int nz = 22;
    int pmlCells = 5;      // PML thickness per side
    double cellMm = 2.0;   // Cubic Yee cell size (mm)
    int timeSteps = 140;  // 90..600: leave a late-time observation interval
    double r0Target = 1e-5; // Target theoretical PML reflection
    double er = 1.0;       // Homogeneous, lossless dielectric (mu_r=1)
};

struct Em3dPmlResult {
    bool ok = false;
    std::string error;
    int nx = 0, ny = 0, nz = 0, pmlCells = 0;
    double er = 1.0;
    double dtPs = 0.0;
    double courantNumber = 0.0;
    bool cflStable = false;
    double peakIncidentEy = 0.0;
    double latePmlRmsEy = 0.0;
    double latePecRmsEy = 0.0;
    double pmlReflectionDb = 0.0;   // 20*log10(latePmlRmsEy / peakIncidentEy)
    double pmlVsPecGainDb = 0.0;    // 20*log10(latePmlRmsEy / latePecRmsEy) (strongly negative)
    double finalEnergyRatio = 0.0;  // finalEnergy / peakEnergy
};

Em3dPmlResult solveEm3dFdtdPml(const Em3dPmlParams& p = {});
std::string em3dPmlToJson(const Em3dPmlResult& r);

// 8D. 3D Unstructured Tetrahedral FEM Electrostatic Solver (Poisson/Laplace + PCG)
struct FemNode3d {
    double x = 0.0, y = 0.0, z = 0.0;
};

struct FemTet3d {
    int n0 = 0, n1 = 0, n2 = 0, n3 = 0;
    double er = 1.0;
};

struct Em3dFemMesh {
    std::vector<FemNode3d> nodes;
    std::vector<FemTet3d> tets;
    std::map<int, double> dirichletV; // node index -> fixed voltage (V)
};

struct Em3dFemResult {
    bool ok = false;
    std::string error;
    std::string mode;
    int nodeCount = 0;
    int tetCount = 0;
    int pcgIterations = 0;
    double residualNorm = 0.0;
    double totalVolumeM3 = 0.0;
    double storedEnergyJ = 0.0;
    double capacitanceNumericalF = 0.0;
    double capacitanceAnalyticalF = 0.0;
    double relErrorPct = 0.0;
    double maxPotentialV = 0.0;
    double minPotentialV = 0.0;
    std::vector<double> nodePotentialsV;
};

struct Em3dTriangle {
    std::array<double, 3> a{};
    std::array<double, 3> b{};
    std::array<double, 3> c{};
};

Em3dFemResult solveEm3dFemMesh(const Em3dFemMesh& mesh, const std::string& modeLabel = "custom_tet");
Em3dFemResult solveEm3dFemFromTriangles(const std::vector<Em3dTriangle>& triangles,
                                        int divN = 6,
                                        double voltageV = 10.0,
                                        double er = 4.4,
                                        const std::string& modeLabel = "stl_tet",
                                        double coordScaleToMeters = 1e-3);
Em3dFemResult solveEm3dFemFromStlFile(const std::string& path,
                                      int divN = 6,
                                      double voltageV = 10.0,
                                      double er = 4.4,
                                      double coordScaleToMeters = 1e-3);
Em3dFemResult solveEm3dFemPreset(const std::string& preset = "parallel_plate_tet",
                                 int divN = 6,
                                 double voltageV = 10.0,
                                 double er = 4.4);
// Quadratic 10-node isoparametric tetrahedral FEM (P2) with curved cylindrical
// boundary mid-edge node projection and 4-point symmetric Gauss quadrature.
Em3dFemResult solveEm3dFemCurvedCoaxP2(int nr = 4,
                                       int nTheta = 16,
                                       int nz = 2,
                                       double voltageV = 10.0,
                                       double er = 4.4,
                                       double rIn = 0.002,
                                       double rOut = 0.006,
                                       double len = 0.02);
std::string em3dFemToJson(const Em3dFemResult& r);

// 11. Extended Plan 809 Domain Solvers (Sensors S08, 6-DOF Kinematics S17, Displays S14,
//     Virtual Instruments S11, SiC/GaN/TL431/INA128 S03-S04, GDSII 2D SVG S21)
struct SensorSuiteResult {
    bool ok = false;
    std::string error;
    std::string sensorKind; // "hx711" | "gps_nmea" | "mq_gas" | "ph_nernst" | "lidar_uart"
    std::map<std::string, double> metrics;
    std::string summary;
};

SensorSuiteResult simulateSensorDevice(const std::string& kind,
                                       double p1 = 0.0, double p2 = 0.0,
                                       const std::string& rawPayload = {});
std::string sensorSuiteToJson(const SensorSuiteResult& r);

struct RobotArm6DofResult {
    bool ok = false;
    std::string error;
    std::array<double, 6> jointDeg{};
    std::array<double, 3> endEffectorMm{};
    std::array<double, 3> targetMm{};
    bool ikSolved = false;
    int ikIterations = 0;
    double posErrorMm = 0.0;
    std::array<std::array<double, 4>, 4> transform{};
};

RobotArm6DofResult solveRobotArm6Dof(const std::array<double, 6>& jointDeg,
                                     bool solveIk = false,
                                     const std::array<double, 3>& targetMm = {0.0, 0.0, 0.0});
std::string robotArm6DofToJson(const RobotArm6DofResult& r);

struct DisplayPeripheralResult {
    bool ok = false;
    std::string error;
    std::string kind; // "ili9341" | "ws2812b"
    int width = 0, height = 0;
    int pixelsWritten = 0;
    std::vector<std::uint32_t> rgbValues; // RGB888 decoded pixels / LEDs
    std::string summary;
};

DisplayPeripheralResult simulateDisplayPeripheral(const std::string& kind,
                                                  const std::vector<std::uint32_t>& commandsOrTimingsNs);
std::string displayPeripheralToJson(const DisplayPeripheralResult& r);

struct VirtualInstrumentResult {
    bool ok = false;
    std::string error;
    std::string instrument; // "nanovna" | "smu_4q" | "saleae_8ch" | "tinysa"
    std::map<std::string, double> measurements;
    std::vector<double> traceX;
    std::vector<double> traceY;
    std::string summary;
};

VirtualInstrumentResult simulateVirtualInstrument(const std::string& instrument,
                                                  double p1 = 0.0, double p2 = 0.0, double p3 = 0.0);
std::string virtualInstrumentToJson(const VirtualInstrumentResult& r);

struct AdvancedDeviceResult {
    bool ok = false;
    std::string error;
    std::string device; // "sic_mosfet" | "gan_hemt" | "tl431" | "ina128"
    std::map<std::string, double> metrics;
    std::string summary;
};

// An omitted INA128 differential selects the 10 mV example. Zero is a real input.
// The other devices retain their historical parameter defaults.
inline double advancedDeviceDefaultP2(const std::string& device) noexcept {
    return device == "ina128" ? 10.0 : 0.0;
}
AdvancedDeviceResult simulateAdvancedDevice(const std::string& device,
                                            double p1, double p2, double p3 = 0.0);
inline AdvancedDeviceResult simulateAdvancedDevice(const std::string& device, double p1 = 0.0) {
    return simulateAdvancedDevice(device, p1, advancedDeviceDefaultP2(device));
}
std::string advancedDeviceToJson(const AdvancedDeviceResult& r);

struct GdsiiRect;
std::string renderGdsiiRectsToSvg(const std::string& cellName,
                                  const std::vector<GdsiiRect>& rects,
                                  int widthPx = 480, int heightPx = 360);

// 9. VLSI Process TCAD (Deal-Grove Oxidation, LSS Implant + Crank-Nicolson Diffusion, Rayleigh Lithography) & Binary GDSII
struct VlsiTcadParams {
    // Thermal oxidation
    bool wetOxidation = true;
    double oxTempC = 1000.0;
    double oxTimeMin = 60.0;
    double initialOxideNm = 2.0;
    // Ion implant & anneal diffusion (boron in silicon)
    double implantDoseCm2 = 1e14;
    double implantRpUm = 0.15;
    double implantDeltaRpUm = 0.05;
    double substrateDopingCm3 = 1e16;
    double annealTempC = 1000.0;
    double annealTimeMin = 30.0;
    // Optical lithography (Rayleigh)
    double wavelengthNm = 193.0;
    double numericalAperture = 1.35;
    double k1Factor = 0.35;
    double k2Factor = 0.50;
    double maskPitchNm = 160.0;
    double maskLineWidthNm = 80.0;
};

struct VlsiTcadResult {
    bool ok = false;
    std::string error;
    double oxideThicknessNm = 0.0;
    double dealGroveLinearUmHr = 0.0;
    double dealGroveParabolicUm2Hr = 0.0;
    double initialDoseCm2 = 0.0;
    double finalDoseCm2 = 0.0;
    double doseConservationErrorPct = 0.0;
    double junctionDepthUm = 0.0;
    // Deprecated compatibility alias for peakConcentrationCm3, NOT C(0).
    double peakSurfaceConcCm3 = 0.0;
    double sheetResistanceOhmSq = 0.0;
    double rayleighResolutionNm = 0.0;
    double depthOfFocusNm = 0.0;
    double aerialContrast = 0.0;
    double printedCdNm = 0.0;
    // Post-anneal implant profile: the maximum is sampled at a mesh node.
    double surfaceConcentrationCm3 = 0.0; // C(0)
    double peakConcentrationCm3 = 0.0;    // max(C)
    double peakDepthUm = 0.0;             // depth of the first maximizing node
    double meshPitchUm = 0.0;
};

VlsiTcadResult simulateVlsiProcessTcad(const VlsiTcadParams& p = {});
std::string vlsiTcadToJson(const VlsiTcadResult& r);

struct GdsiiRect {
    int layer = 1; // 1=NWELL, 2=ACTIVE, 3=POLY, 4=CONTACT, 5=METAL1
    int datatype = 0;
    int x0Nm = 0, y0Nm = 0, x1Nm = 0, y1Nm = 0;
};

struct GdsiiResult {
    bool ok = false;
    std::string error;
    std::string cellName;
    int inputRectCount = 0;
    int parsedBoundaryCount = 0;
    int extractedNmosCount = 0;
    int extractedPmosCount = 0;
    bool drcClean = false;
    bool lvsMatched = false;
    std::vector<std::string> drcViolations;
    std::vector<std::uint8_t> gdsBytes;
    // Geometry decoded from the stream used by DRC/LVS, in database units (1 nm).
    std::vector<GdsiiRect> parsedRects;
};

// Omission selects the example; an explicitly empty name is never an alias.
inline constexpr char gdsiiEmptyCellError[] = "Indique el nombre de la celda.";
GdsiiResult generateAndVerifyGdsii(const std::string& cellName = "CMOS_INV_X1",
                                   const std::vector<GdsiiRect>& customRects = {},
                                   int minWidthNm = 130,
                                   int minSpacingNm = 130);
std::string gdsiiResultToJson(const GdsiiResult& r);

// 10. Analog RF & Signal ICs: PLL CD4046, DDS AD9833, Analog Multiplier AD633
struct PllParams {
    double fRefStartHz = 10000.0;
    double fRefStepHz = 12000.0;
    double fVcoFreeHz = 10000.0;
    double kVcoHzPerV = 4000.0;
    double kPhaseVPerRad = 0.8; // Charge-pump/PFD effective gain V/rad
    int dividerN = 1;
    double r1Ohms = 10000.0;
    double r2Ohms = 3300.0;
    double cF = 100e-9;
    double durationS = 0.04;
};

struct PllResult {
    bool ok = false;
    std::string error;
    double omegaNatRadS = 0.0;
    double dampingZeta = 0.0;
    double finalFreqHz = 0.0;
    double targetFreqHz = 0.0;
    double steadyFreqErrorHz = 0.0;
    double steadyPhaseErrorDeg = 0.0;
    double overshootPct = 0.0;
    double lockTimeMs = 0.0;
    bool locked = false;
};

PllResult simulatePllCd4046(const PllParams& p = {});
std::string pllResultToJson(const PllResult& r);

struct DdsParams {
    double mclkHz = 25000000.0;
    double targetFreqHz = 100000.0;
    int phaseAccBits = 28;
    int dacBits = 10;
    int fftSamples = 2048;
};

struct DdsResult {
    bool ok = false;
    std::string error;
    std::uint32_t tuningWord = 0;
    int spectrumSamples = 0;
    bool spectrumResolved = false;
    double actualFreqHz = 0.0;
    double freqResolutionHz = 0.0;
    double freqErrorHz = 0.0;
    double sfdrDbc = 0.0;
    double snrDb = 0.0;
    double thdPct = 0.0;
};

DdsResult simulateDdsAd9833(const DdsParams& p = {});
std::string ddsResultToJson(const DdsResult& r);

struct Ad633Params {
    std::string mode = "am_modulator"; // "am_modulator" | "dsb_sc" | "frequency_doubler" | "dc_point"
    double x1V = 2.0, x2V = 0.0;
    double y1V = 5.0, y2V = 0.0;
    double zV = 0.0;
    double carrierHz = 10000.0;
    double modHz = 1000.0;
    double modIndex = 0.5;
    double supplyRailV = 15.0;
};

struct Ad633Result {
    bool ok = false;
    std::string error;
    std::string mode;
    double outputDcV = 0.0;
    double outputVrms = 0.0;
    double outputVpp = 0.0;
    double primaryHarmonicHz = 0.0;
    double primaryHarmonicV = 0.0;
    double sidebandOrSecondHarmonicV = 0.0; // upper sideband in AM and DSB-SC
    double lowerSidebandV = 0.0;
    double lowerSidebandHz = 0.0;
    double upperSidebandHz = 0.0;
    bool clipped = false;
};

Ad633Result simulateAd633Multiplier(const Ad633Params& p = {});
std::string ad633ResultToJson(const Ad633Result& r);

// 12. Monte Carlo Passive Tolerance Engine (0.01%..20%, prose [82]),
//     Full-Range Passives pF..F / nH..H with Core Saturation & Parasitics (prose [84], [85], S02),
//     and Multi-Domain Subsystem Physics Models (S03..S26)
struct MonteCarloToleranceResult {
    bool ok = false;
    std::string error;
    std::string topology; // "divider" | "rc_cutoff" | "rlc_resonance"
    int trials = 0;
    std::uint32_t seed = 0;
    double tolPct1 = 0.0;
    double tolPct2 = 0.0;
    double nominalValue = 0.0;
    double meanValue = 0.0;
    double stdDevMonteCarlo = 0.0;
    double stdDevAnalyticalRss = 0.0;
    double rssAgreementPct = 0.0;
    double minValue = 0.0;
    double maxValue = 0.0;
    double p05Value = 0.0;
    double p95Value = 0.0;
    double worstCasePct = 0.0;
};

MonteCarloToleranceResult runMonteCarloPassiveTolerance(const std::string& topology = "divider",
                                                        double nom1 = 10000.0,
                                                        double tolPct1 = 5.0,
                                                        double nom2 = 10000.0,
                                                        double tolPct2 = 5.0,
                                                        int trials = 2000,
                                                        std::uint32_t seed = 2110u);
std::string monteCarloToleranceToJson(const MonteCarloToleranceResult& r);

struct PassiveScaleResult {
    bool ok = false;
    std::string error;
    std::string kind; // "capacitor" | "inductor" | "cm_choke" | "piezo_xtal" | "delay_line"
    double nominalValueSI = 0.0;
    double effectiveValueSI = 0.0;
    double freqHz = 0.0;
    double currentA = 0.0;
    double tempC = 25.0;
    double esrOrDcrOhm = 0.0;
    double parasiticLOrC = 0.0;
    double srfHz = 0.0;
    double impedanceMagOhm = 0.0;
    double qualityFactorQ = 0.0;
    double saturationRatio = 0.0;
    std::map<std::string, double> metrics;
    std::string summary;
};

PassiveScaleResult analyzePassiveFullRange(const std::string& kind,
                                           double valueSI,
                                           double freqHz = 10000.0,
                                           double currentA = 0.5,
                                           double tempC = 25.0);
std::string passiveScaleToJson(const PassiveScaleResult& r);

struct SubsystemModelResult {
    bool ok = false;
    std::string error;
    std::string domain;
    std::string model;
    bool educationalOnly = false;
    bool referenceParityVerified = false;
    std::map<std::string, double> metrics;
    std::string summary;
};

// Omitted parameters are distinct from explicit zero. Keep the five-argument ABI.
struct SubsystemDefaults { double p1, p2, p3; };
inline SubsystemDefaults subsystemDefaults(const std::string& domain,
                                            const std::string& model) noexcept {
    if (domain == "electromagnetics" && model == "point_charges_coulomb")
        return {1.0, -1.0, 0.1}; // microcoulombs, microcoulombs, metres
    return {0.0, 0.0, 0.0};
}
SubsystemModelResult simulateSubsystemModel(const std::string& domain, const std::string& model,
                                            double p1, double p2, double p3);
inline SubsystemModelResult simulateSubsystemModel(const std::string& domain, const std::string& model) {
    const auto d = subsystemDefaults(domain, model);
    return simulateSubsystemModel(domain, model, d.p1, d.p2, d.p3);
}
inline SubsystemModelResult simulateSubsystemModel(const std::string& domain, const std::string& model,
                                                   double p1) {
    const auto d = subsystemDefaults(domain, model);
    return simulateSubsystemModel(domain, model, p1, d.p2, d.p3);
}
inline SubsystemModelResult simulateSubsystemModel(const std::string& domain, const std::string& model,
                                                   double p1, double p2) {
    return simulateSubsystemModel(domain, model, p1, p2, subsystemDefaults(domain, model).p3);
}
std::string subsystemModelToJson(const SubsystemModelResult& r);

} // namespace lab::physics
