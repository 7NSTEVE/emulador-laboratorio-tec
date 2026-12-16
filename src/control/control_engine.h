#pragma once
// control_engine — Motor numérico de sistemas de control LTI, espacio de estados,
// discretización ZOH/Tustin, PID con anti-windup, Bode/Nyquist/rlocus y plantas TEC (EL-5409).
// C++23 STL puro, sin dependencias externas.

#include <complex>
#include <expected>
#include <functional>
#include <string>
#include <vector>

namespace lab::control {

struct Matrix {
    int rows = 0;
    int cols = 0;
    std::vector<double> data;

    Matrix() = default;
    Matrix(int r, int c, double fill = 0.0)
        : rows(r), cols(c), data(static_cast<std::size_t>(r > 0 && c > 0 ? r * c : 0), fill) {}

    static Matrix zeros(int r, int c) { return Matrix(r, c, 0.0); }
    static Matrix eye(int n);
    static Matrix fromRows(const std::vector<std::vector<double>>& r);
    static Matrix columnVector(const std::vector<double>& v);
    static Matrix rowVector(const std::vector<double>& v);

    bool empty() const { return rows <= 0 || cols <= 0 || data.empty(); }
    bool isSquare() const { return rows > 0 && rows == cols; }

    double& at(int r, int c) { return data[static_cast<std::size_t>(r * cols + c)]; }
    double at(int r, int c) const { return data[static_cast<std::size_t>(r * cols + c)]; }

    Matrix transpose() const;
    double normInf() const;
    double frobeniusNorm() const;
    std::expected<double, std::string> determinant() const;
    std::expected<Matrix, std::string> inverse() const;
    int rank(double tol = -1.0) const;

    std::vector<double> toVector() const { return data; }
};

std::expected<Matrix, std::string> matAdd(const Matrix& a, const Matrix& b);
std::expected<Matrix, std::string> matSub(const Matrix& a, const Matrix& b);
std::expected<Matrix, std::string> matMul(const Matrix& a, const Matrix& b);
Matrix matScale(const Matrix& a, double k);
std::expected<Matrix, std::string> matExpm(const Matrix& a);
std::expected<std::vector<std::complex<double>>, std::string> matrixEigenvalues(const Matrix& a);

// Polinomios en potencias descendentes: p[0]*s^n + p[1]*s^(n-1) + ... + p[n]
std::vector<double> polyTrim(const std::vector<double>& p, double eps = 1e-13);
std::vector<double> polyAdd(const std::vector<double>& a, const std::vector<double>& b);
std::vector<double> polySub(const std::vector<double>& a, const std::vector<double>& b);
std::vector<double> polyMul(const std::vector<double>& a, const std::vector<double>& b);
std::vector<double> polyScale(const std::vector<double>& a, double k);
std::vector<double> polyFromRoots(const std::vector<std::complex<double>>& roots);
std::complex<double> polyEval(const std::vector<double>& p, std::complex<double> z);
std::vector<std::complex<double>> polyRoots(const std::vector<double>& p);

struct TransferFunction {
    std::vector<double> num; // potencias descendentes de s o z
    std::vector<double> den; // potencias descendentes de s o z
    double ts = 0.0;         // 0.0 = continuo G(s); >0 = discreto G(z) con Ts; <0 = discreto Ts sin fijar

    bool isValid() const;
    bool isDiscrete() const { return ts != 0.0; }
    bool isProper() const;
    bool isStrictlyProper() const;
    int order() const;
    TransferFunction normalized() const;
    std::complex<double> eval(std::complex<double> sOrZ) const;
    std::string toString() const;
};

TransferFunction tfVariableS();
TransferFunction tfVariableZ(double ts = 1.0);
std::expected<TransferFunction, std::string> tfScale(const TransferFunction& g, double k);
std::expected<TransferFunction, std::string> tfSeries(const TransferFunction& a, const TransferFunction& b);
std::expected<TransferFunction, std::string> tfParallel(const TransferFunction& a, const TransferFunction& b);
std::expected<TransferFunction, std::string> tfDivide(const TransferFunction& a, const TransferFunction& b);
std::expected<TransferFunction, std::string> tfFeedback(const TransferFunction& g,
                                                        const TransferFunction& h,
                                                        double feedbackSign = -1.0);
std::expected<TransferFunction, std::string> c2dZOH(const TransferFunction& g, double ts);
std::expected<TransferFunction, std::string> c2dTustin(const TransferFunction& g, double ts);

struct StateSpace {
    Matrix A;
    Matrix B;
    Matrix C;
    Matrix D;
    double ts = 0.0;

    bool isValid() const;
    int stateDim() const { return A.rows; }
    // Una ganancia estática no tiene estados ni matrices B/C, pero sí puertos.
    int inputDim() const { return stateDim() == 0 ? D.cols : B.cols; }
    int outputDim() const { return stateDim() == 0 ? D.rows : C.rows; }
};

std::expected<StateSpace, std::string> tfToStateSpace(const TransferFunction& g);
std::expected<TransferFunction, std::string> stateSpaceToTf(const StateSpace& ss);
std::expected<Matrix, std::string> controllabilityMatrix(const Matrix& A, const Matrix& B);
std::expected<Matrix, std::string> observabilityMatrix(const Matrix& A, const Matrix& C);
std::expected<Matrix, std::string> placePolesAckermann(const Matrix& A,
                                                       const Matrix& B,
                                                       const std::vector<std::complex<double>>& desiredPoles);

struct StepInfo {
    double riseTime = 0.0;
    double settlingTime = 0.0;
    double settlingMin = 0.0;
    double settlingMax = 0.0;
    double overshootPct = 0.0;
    double undershootPct = 0.0;
    double peak = 0.0;
    double peakTime = 0.0;
    double steadyState = 0.0;
    double steadyStateError = 0.0;
    bool stable = true;
};

struct TimeResponse {
    bool ok = false;
    std::string error;
    std::vector<double> t;
    std::vector<double> y;
    std::vector<double> u;
    std::vector<std::vector<double>> states;
    StepInfo info;
    int acceptedSteps = 0; // internos, no muestras de salida
    int rejectedSteps = 0;
};

// Todos los consumidores comparten el mismo contrato de muestreo. En continuo
// se incluye tEnd (último intervalo parcial); G(z) solo observa ticks de Ts.
std::expected<std::vector<double>, std::string> responseTimes(
    double tEnd, double period, int maxIntervals, bool discrete = false);

struct Rk4Options {
    bool adaptive = true;     // false: un RK4 por intervalo de salida
    double absTol = 1e-9;
    double relTol = 1e-7;
    int maxAttempts = 200000; // incluye pasos rechazados en toda la corrida
};

StepInfo computeStepInfo(const std::vector<double>& t,
                         const std::vector<double>& y,
                         double targetRef = 1.0,
                         double settlingFraction = 0.02);

TimeResponse simulateStateSpaceRK4(const StateSpace& ss,
                                   double tEnd,
                                   double dt,
                                   const std::function<std::vector<double>(double)>& inputFn,
                                   const std::vector<double>& x0 = {});

// dt es el período de salida, no el paso adaptativo; inputFn debe ser pura.
TimeResponse simulateStateSpaceRK4Configured(
    const StateSpace& ss, double tEnd, double dt,
    const std::function<std::vector<double>(double)>& inputFn,
    const std::vector<double>& x0, const Rk4Options& options);

TimeResponse simulateStep(const TransferFunction& g,
                          double tEnd = 0.0,
                          int numPoints = 400);

TimeResponse simulateImpulse(const TransferFunction& g,
                             double tEnd = 0.0,
                             int numPoints = 400);

struct PidParams {
    double kp = 1.0;
    double ki = 0.0;
    double kd = 0.0;
    double filterOmega = 100.0; // filtro derivativo N (rad/s)
    double uMin = -1e6;
    double uMax = 1e6;
    bool antiWindup = true;
    double setpoint = 1.0;
};

TimeResponse simulateClosedLoopPid(const TransferFunction& plant,
                                   const PidParams& pid,
                                   double tEnd = 10.0,
                                   double dt = 0.005);

struct ControlBodeResult {
    bool ok = false;
    std::string error;
    std::vector<double> freqRadS;
    std::vector<double> magDb;
    std::vector<double> phaseDeg;
    double gainMarginDb = 0.0;
    double phaseMarginDeg = 0.0;
    double gainCrossoverRadS = 0.0;
    double phaseCrossoverRadS = 0.0;
    bool hasGainMargin = false;
    bool hasPhaseMargin = false;
};

ControlBodeResult computeControlBode(const TransferFunction& g,
                                     double wMin = 0.01,
                                     double wMax = 1000.0,
                                     int points = 240);

struct NyquistResult {
    bool ok = false;
    std::string error;
    std::vector<double> freqRadS;
    std::vector<double> real;
    std::vector<double> imag;
    double minDistToNegOne = 0.0;
};

NyquistResult computeNyquist(const TransferFunction& g,
                             double wMin = 0.01,
                             double wMax = 1000.0,
                             int points = 300);

struct PoleZeroMap {
    bool ok = false;
    std::string error;
    bool discrete = false;
    std::vector<std::complex<double>> poles;
    std::vector<std::complex<double>> zeros;
    bool stable = false;
};

PoleZeroMap computePolesZeros(const TransferFunction& g);

struct RootLocusResult {
    bool ok = false;
    std::string error;
    bool discrete = false;
    std::vector<double> gains;
    std::vector<std::vector<std::complex<double>>> branches; // branches[branchIdx][kIdx]
};

RootLocusResult computeRootLocus(const TransferFunction& g,
                                 const std::vector<double>& kValues = {});

struct CurricularPlant {
    std::string id;
    std::string name;
    std::string courseCode;
    std::string description;
    TransferFunction tf;
    StateSpace ss;
    PidParams suggestedPid;
    double suggestedTEnd = 10.0;
};

CurricularPlant plantMassSpringDamper(double m = 1.0, double b = 0.8, double k = 4.0);
CurricularPlant plantDcMotor(double J = 0.01, double b = 0.1, double K = 0.01, double R = 1.0, double L = 0.5);
CurricularPlant plantInvertedPendulum(double M = 0.5, double m = 0.2, double b = 0.1, double I = 0.006, double l = 0.3);
CurricularPlant plantTrms33942();
std::vector<CurricularPlant> listCurricularPlants();
std::expected<CurricularPlant, std::string> findCurricularPlant(const std::string& id);

// Serialización JSON ligera para UI, CLI y MCP
std::string stepInfoToJson(const StepInfo& info);
std::string timeResponseToJson(const TimeResponse& res);
std::string controlBodeToJson(const ControlBodeResult& res);
std::string nyquistToJson(const NyquistResult& res);
std::string poleZeroToJson(const PoleZeroMap& pz);
std::string rootLocusToJson(const RootLocusResult& rl);
std::string curricularPlantsToJson();

} // namespace lab::control
