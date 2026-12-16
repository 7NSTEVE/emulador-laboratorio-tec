#include "control/control_engine.h"
#include "curriculum/tec_resource_index.h"
#include "importers/matlab_subset.h"
#include "importers/slx_importer.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace lab::control;
using namespace lab::importers;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

bool near(double a, double b, double tol) {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}

int checkSympySynthetic() {
    // Solamente expresiones nuevas de prueba, sin importar fuentes del Drive.
    constexpr auto code = R"MATLAB(
syms n z k x T
E = 2*x == 6;
sol = solve(E,x);
C = ztrans(1,z);
c_at = subs(C,z,2);
P = ztrans(n^2,n,z);
p_at = subs(P,z,2);
f = iztrans(partfrac(z/(z-0.5)),z,k);
f_at = subs(f,k,3);
F = iztrans((z/(z-0.5))^2,z,k);
F_at = subs(F,k,3);
R = series(z/(z-0.5),z,'Order',6);
Q = iztrans(R,z,k);
q_at = subs(Q,k,5);
q_beyond = subs(Q,k,6);
g = ilaplace(1/((s+1)*(s+2)));
G = laplace(g);
G_at = subs(G,s,1);
H = subs(g,'t',n*T);
Z = ztrans(H);
Y = simplify(subs(Z,T,1));
Z_expected = 1/(1-exp(-1)/z)-1/(1-exp(-2)/z);
sample_at = simplify(Y - Z_expected);
decimal = solve(x+0.1==0.3,x);
)MATLAB";
    const auto disabled = executeMatlabCode(code);
    check(disabled.ok && disabled.isSymbolic && !disabled.sympyAvailable && disabled.sympyOutput.empty(),
          "Sin opt-in se conserva la declaracion; no se llama a SymPy");
    MatlabExecOptions opts;
    opts.enableSympyBridge = true;
    opts.sympyPythonPath = fs::path(u8"D:\\__lab_sympy_ausente_prueba_sintetica__\\python.exe");
    const auto missing = executeMatlabCode(code, opts);
    check(missing.ok && missing.isSymbolic && !missing.sympyAvailable && missing.sympyOutput.empty() &&
          !missing.warnings.empty(), "Interprete ausente degrada a declaracion sin inventar resultados");

    opts.sympyPythonPath = fs::path(u8"D:\\DevTools\\MathEnv_Stable\\Scripts\\python.exe");
    if (!fs::is_regular_file(opts.sympyPythonPath)) {
        std::cout << "sympy-synthetic: sin interprete local, " << g_pass << " passed, " << g_fail << " failed\n";
        return g_fail ? 1 : 77;
    }
    const auto r = executeMatlabCode(code, opts);
    check(r.ok && r.isSymbolic && r.sympyAvailable, "Puente opt-in produjo evaluacion declarativa");
    if (!r.sympyAvailable) {
        for (const auto& warning : r.warnings) std::cerr << "[DIAG] " << warning << '\n';
    }
    const std::string lines = "\n" + r.sympyOutput + "\n";
    for (const char* line : {"sol = 3", "c_at = 2", "p_at = 6", "f_at = 1/8", "F_at = 1/2",
                             "q_at = 1/32", "q_beyond = 0", "G_at = 1/6",
                             "sample_at = 0", "decimal = 1/5",
                             "series: expansion truncada en 1/z alrededor de infinito."}) {
        check(lines.find(std::string("\n") + line + "\n") != std::string::npos,
              std::string("Resultado simbolico exacto: ") + line);
    }
    for (const char* input : {
             "syms x; A = solve(x==3,x); B = unavailable(x);",
             "syms z n; A = siztrans(z/(z-0.5),z,n);",
             "syms x; A = x^28;",
             "syms x; A = solve(x^2^3==2,x);",
             "syms s; A = ilaplace(1);",
             "syms z; A = series(z/(z-0.5),z,'Order',20);",
             "syms z; A = [1,2];"}) {
        const auto rejected = executeMatlabCode(input, opts);
        check(rejected.ok && rejected.isSymbolic && !rejected.sympyAvailable && rejected.sympyOutput.empty() &&
              !rejected.warnings.empty(), "Sintaxis/operacion fuera del subconjunto no deja resultados parciales");
    }
    std::string tooLong = "syms x; A=" + std::string(1024, '1') + ";";
    const auto rejected = executeMatlabCode(tooLong, opts);
    check(rejected.isSymbolic && !rejected.sympyAvailable && rejected.sympyOutput.empty() &&
          !rejected.warnings.empty(), "Presupuesto de entrada se aplica antes de iniciar el proceso");
    std::cout << "sympy-synthetic: " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail ? 1 : 0;
}

void checkTimeIntegration() {
    const auto ss = *tfToStateSpace({{1.0}, {1.0, 2.0}, 0.0});
    const auto exact = [](double t) { return -0.5 * std::expm1(-2.0 * t); };
    const auto adaptive = simulateStateSpaceRK4(ss, 1.0, 0.6, {});
    check(adaptive.ok && adaptive.t == std::vector<double>{0.0, 0.6, 1.0} &&
          adaptive.rejectedSteps > 0 && adaptive.acceptedSteps > 2 &&
          near(adaptive.y[1], exact(0.6), 2e-7) && near(adaptive.y[2], exact(1.0), 2e-7),
          "RK4 adapta por error, no avanza al rechazar y termina exactamente en tEnd");
    Rk4Options fixed;
    fixed.adaptive = false;
    const auto coarse = simulateStateSpaceRK4Configured(ss, 1.0, 0.6, {}, {}, fixed);
    // R(-1.2) = 1 - 1.2 + 1.2^2/2 - 1.2^3/6 + 1.2^4/24 = 0.3184.
    check(coarse.ok && coarse.t == adaptive.t && coarse.acceptedSteps == 2 &&
          coarse.rejectedSteps == 0 && near(coarse.y[1], 0.3408, 1e-13),
          "RK4 fijo conserva el paso solicitado y el intervalo final parcial");
    Rk4Options budget;
    budget.maxAttempts = 1;
    const auto reject = simulateStateSpaceRK4Configured(ss, 1.0, 0.6, {}, {}, budget);
    check(!reject.ok && !reject.error.empty() && !reject.info.stable && reject.t.size() == 1 &&
          reject.acceptedSteps == 0 && reject.rejectedSteps == 1,
          "RK4 no publica un paso rechazado ni certifica una trayectoria incompleta");
    budget.absTol = 0.0;
    check(!simulateStateSpaceRK4Configured(ss, 1.0, 0.5, {}, {}, budget).ok, "RK4 rechaza tolerancia nula");
    check(!simulateStateSpaceRK4(ss, 1.0, 1e-300, {}).ok &&
          !simulateStateSpaceRK4(ss, 1.0, 0.01, {}, {1.0, 2.0}).ok,
          "RK4 rechaza exceso de muestras y estado inicial de dimension incorrecta");
    const auto nanIn = simulateStateSpaceRK4(ss, 1.0, 0.5, [](double t) {
        return std::vector<double>{t == 0.25 ? std::numeric_limits<double>::quiet_NaN() : 1.0};
    });
    check(!nanIn.ok && nanIn.t.size() == 1 && !nanIn.info.stable, "RK4 detecta entrada no finita entre salidas");
    const auto heat = simulateStep({{1.0}, {1.0, -10.0}, 0.0}, 4.0, 80);
    check(!heat.ok && !heat.info.stable && !heat.error.empty(), "Divergencia no es una respuesta completa");
    const auto staticGain = simulateStep({{2.0}, {1.0}, 0.0}, 1.0, 20);
    check(staticGain.ok && near(staticGain.info.steadyState, 2.0, 0.0) &&
          staticGain.y == std::vector<double>(21, 2.0), "Sin estados se conserva y = D u");
    const auto ssGain = tfToStateSpace({{2.0}, {1.0}, 0.0});
    const auto tfGain = stateSpaceToTf(*ssGain);
    check(tfGain && tfGain->num == std::vector<double>{2.0}, "Ganancia estatica tf/ss/tf conserva sus puertos");
    const TransferFunction gd{{1.0}, {1.0, -0.5}, 0.1};
    const auto ticks = simulateStep(gd, 0.3);
    check(ticks.ok && ticks.t == std::vector<double>{0, 0.1, 0.2, 0.3} &&
          ticks.y == std::vector<double>{0, 1, 1.5, 1.75}, "G(z) no pierde el tick decimal 0.3");
    check(simulateStep(gd, 0.09).t == std::vector<double>{0.0} &&
          simulateStep(gd, 0.31).t.size() == 4 && !simulateStep(gd, 2100.0).ok,
          "G(z) no inventa muestras ni trunca en 20000 puntos");
    const auto gainBode = computeControlBode({{2.0}, {1.0, 1.0}, 0.0}, 0.01, 100.0, 512);
    check(gainBode.ok && gainBode.hasPhaseMargin && near(gainBode.phaseMarginDeg, 120.0, 0.01) &&
          near(gainBode.gainCrossoverRadS, std::sqrt(3.0), 0.001), "Bode 2/(s+1): PM=120 grados");

    PidParams pid;
    pid.kp = -2.0;
    pid.ki = -1.0;
    pid.uMin = -0.5;
    pid.uMax = 0.5;
    const TransferFunction first{{1.0}, {1.0, 1.0}, 0.0};
    const auto limited = simulateClosedLoopPid(first, pid, 0.025, 0.01);
    pid.antiWindup = false;
    const auto winding = simulateClosedLoopPid(first, pid, 0.025, 0.01);
    check(limited.ok && winding.ok && limited.t.back() == 0.025 &&
          limited.states.back()[1] == 0.0 && winding.states.back()[1] > 0.025 &&
          near(limited.y.back(), 0.5 * std::expm1(-0.025), 1e-11),
          "PID con Ki negativo congela el integrador solamente al saturar hacia afuera");
    pid.uMax = -1.0;
    check(!simulateClosedLoopPid(first, pid).ok && !simulateClosedLoopPid({{-1.0}, {1.0}, 0.0}, {}).ok &&
          !simulateClosedLoopPid(first, {}, 10.0, 1e-8).ok, "PID rechaza limites, lazo singular o malla excesiva");

    SlxModel model;
    model.ok = true;
    model.stopTime = 1.0;
    model.flatBlocks = {{"1","1","Step","U","","",{{"Time","0.95"}}},
                        {"2","2","Integrator","I","","",{}},
                        {"3","3","Scope","Y","","",{}}};
    model.flatLines = {{"","1",1,"2",1}, {"","2",1,"3",1}};
    const auto edge = simulateSlxModel(model, {}, 1.0, 0.3);
    check(edge.ok && edge.time.size() == 5 && edge.time.back() == 1.0 &&
          edge.signals.contains("Y") && near(edge.signals.at("Y").back(), 0.05, 1e-12),
          "SLX divide un salto dentro del ultimo intervalo sin exceder StopTime");
    check(simulateSlxModel(model, {}, 0.0005, 0.1).time == std::vector<double>{0.0, 0.0005} &&
          simulateSlxModel(model, {}, 1.0, 1e-6).status == "invalid_time_grid" &&
          !simulateSlxModel(model, {}, 1.0, -1.0).ok, "SLX no alarga o recorta silenciosamente la traza");
    model.flatBlocks[1].blockType = "Gain";
    model.flatLines[0].srcBlock = "2";
    const auto cycle = simulateSlxModel(model);
    check(!cycle.ok && cycle.status == "algebraic_loop" && cycle.time.empty(),
          "SLX rechaza ciclos algebraicos sin inventar retardos");
    model.flatLines[0].srcBlock = "1";
    model.flatBlocks[1].blockType = "TransferFcn";
    model.flatBlocks[1].params["Denominator"] = "[1 2;3 4]";
    check(!simulateSlxModel(model).ok, "SLX no convierte una matriz en polinomio por aplanado");

    const auto inlineCase = executeMatlabCode(
        "G=tf([1],[1 0]);t=[0 0.00001 0.00002 0.00003];u=[1 1 1 1];[y,tout]=lsim(G,u,t);"
        "z=lsim(G,[0 0.3 0.6 0.9],[0 0.3 0.6 0.9]);[s,st]=step(G,[0 0.1 0.2]);");
    check(inlineCase.ok && inlineCase.workspace.contains("tout") && inlineCase.workspace.contains("st") &&
          inlineCase.workspace.at("tout").asRealVector().size() == 4 &&
          near(inlineCase.workspace.at("y").asRealVector().back(), 3e-5, 1e-14) &&
          near(inlineCase.workspace.at("z").asRealVector().back(), 0.405, 1e-12) &&
          inlineCase.workspace.at("st").asRealVector().size() == 3 &&
          near(inlineCase.workspace.at("s").asRealVector().back(), 0.2, 1e-12),
          "lsim FOH y step preservan tiempos, rampa y muestras de 10 us: " + inlineCase.error);
    check(!executeMatlabCode("G=tf([1],[1 0]);y=lsim(G,[1 2],[0 1 2]);").ok &&
          !executeMatlabCode("G=tf([1],[1 0]);y=lsim(G,[1 2 3],[0 2 1]);").ok &&
          !executeMatlabCode("G=tf([1],[1 0],0.1);y=step(G,[0 0.2 0.4]);").ok,
          "Subconjunto .m rechaza tiempos no crecientes, Ts incompatible o longitudes incorrectas");
}

int exportCrossCheckJson() {
    // 1. G1(s) = 4 / (s^2 + 2s + 4)  (wn=2, zeta=0.5)
    TransferFunction g1{{4.0}, {1.0, 2.0, 4.0}, 0.0};
    const auto step1 = simulateStep(g1, 6.0, 300);
    const auto bode1 = computeControlBode(g1, 0.1, 100.0, 61);
    const auto zoh1 = c2dZOH(g1, 0.1);
    const auto tus1 = c2dTustin(g1, 0.1);

    // 2. G2(s) = 1 / (s+1)^3  (GM = 18.0618 dB at w = sqrt(3))
    TransferFunction g2{{1.0}, {1.0, 3.0, 3.0, 1.0}, 0.0};
    const auto bode2 = computeControlBode(g2, 0.05, 50.0, 200);

    // 3. Espacio de estados del ejemplo ej_12_1 (A-BK cerrado)
    // A=[0 1 0;0 0 1;0 -4 -5], B=[0;0;1], C=[100 20 0], K=[406.3 135.3 15.81]
    StateSpace ssClosed;
    ssClosed.A = Matrix::fromRows({{0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}, {-406.3, -139.3, -20.81}});
    ssClosed.B = Matrix::columnVector({0.0, 0.0, 1.0});
    ssClosed.C = Matrix::rowVector({100.0, 20.0, 0.0});
    ssClosed.D = Matrix(1, 1, 0.0);
    const auto ssStep = simulateStateSpaceRK4(ssClosed, 4.0, 0.02, [](double) { return std::vector<double>{1.0}; });
    const auto ramp = simulateStateSpaceRK4(*tfToStateSpace({{3.0}, {1.0, 12.0}, 0.0}), 4.0, 0.4,
        [](double t) { return std::vector<double>{t}; });
    if (!ssStep.ok || !step1.ok || !zoh1 || !tus1 || !ramp.ok) return 1;

    auto emitVec = [](const std::vector<double>& v) {
        std::ostringstream o;
        o << '[';
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (i > 0) o << ',';
            o << std::setprecision(10) << v[i];
        }
        o << ']';
        return o.str();
    };

    std::cout << "{"
              << "\"step1_t\":" << emitVec(step1.t)
              << ",\"step1_y\":" << emitVec(step1.y)
              << ",\"step1_info\":" << stepInfoToJson(step1.info)
              << ",\"bode1_w\":" << emitVec(bode1.freqRadS)
              << ",\"bode1_magDb\":" << emitVec(bode1.magDb)
              << ",\"bode1_phaseDeg\":" << emitVec(bode1.phaseDeg)
              << ",\"zoh1_num\":" << emitVec(zoh1->num)
              << ",\"zoh1_den\":" << emitVec(zoh1->den)
              << ",\"tustin1_num\":" << emitVec(tus1->num)
              << ",\"tustin1_den\":" << emitVec(tus1->den)
              << ",\"bode2_gmDb\":" << std::setprecision(10) << bode2.gainMarginDb
              << ",\"bode2_wpc\":" << std::setprecision(10) << bode2.phaseCrossoverRadS
              << ",\"ss_t\":" << emitVec(ssStep.t)
              << ",\"ss_y\":" << emitVec(ssStep.y)
              << ",\"ramp_t\":" << emitVec(ramp.t)
              << ",\"ramp_y\":" << emitVec(ramp.y)
              << ",\"ramp_rejected\":" << ramp.rejectedSteps
              << "}\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc >= 2 && std::string(argv[1]) == "--sympy-synthetic") {
        return checkSympySynthetic();
    }
    if (argc >= 2 && std::string(argv[1]) == "--export-crosscheck-json") {
        return exportCrossCheckJson();
    }
    const bool controlOnly = argc >= 2 && std::string(argv[1]) == "--control-only";
    checkTimeIntegration();

    // ========================================================================
    // 1. Motor LTI, Espacio de Estados, ZOH/Tustin, Ackermann, PID, Bode/Nyquist/rlocus
    // ========================================================================
    {
        // Segundo orden subamortiguado: G(s) = 4 / (s^2 + 2s + 4), wn=2, zeta=0.5
        TransferFunction g{{4.0}, {1.0, 2.0, 4.0}, 0.0};
        check(g.isValid() && g.isProper() && g.isStrictlyProper(), "G(s) 2do orden valido y estrictamente propio");

        const auto pz = computePolesZeros(g);
        check(pz.ok && pz.stable && pz.poles.size() == 2, "Polos de G(s) estables");
        const double expectedIm = std::sqrt(3.0);
        check(near(pz.poles[0].real(), -1.0, 1e-8) && near(std::abs(pz.poles[0].imag()), expectedIm, 1e-8),
              "Polos exactos -1 +- j*sqrt(3)");

        const auto step = simulateStep(g, 8.0, 800);
        check(step.ok && step.info.stable, "Simulacion escalon G(s) estable");
        const double mpAnalytic = 100.0 * std::exp(-std::numbers::pi * 0.5 / std::sqrt(0.75)); // 16.30335%
        const double tpAnalytic = std::numbers::pi / (2.0 * std::sqrt(0.75));                  // 1.8138 s
        check(near(step.info.steadyState, 1.0, 0.005), "y_ss = 1.0");
        check(near(step.info.overshootPct, mpAnalytic, 0.35), "Mp% coincide con solucion analitica (16.30%)");
        check(near(step.info.peakTime, tpAnalytic, 0.025), "tp coincide con solucion analitica (1.814 s)");

        // Roundtrip TF -> SS -> TF
        const auto ss = tfToStateSpace(g);
        check(ss.has_value() && ss->stateDim() == 2, "tfToStateSpace orden 2");
        const auto gBack = stateSpaceToTf(*ss);
        check(gBack.has_value() && near(gBack->num.back(), 4.0, 1e-8) && near(gBack->den[1], 2.0, 1e-8),
              "stateSpaceToTf recupera G(s) exacto");

        // Discretización ZOH y Tustin (Ts = 0.1 s)
        const auto zoh = c2dZOH(g, 0.1);
        check(zoh.has_value() && zoh->isDiscrete(), "c2dZOH exitoso");
        const auto pzZoh = computePolesZeros(*zoh);
        check(pzZoh.ok && pzZoh.stable && pzZoh.poles.size() == 2, "Polos discretos ZOH dentro del circulo unitario");
        // Polo esperado z = exp((-1 + j*sqrt(3))*0.1) -> |z| = exp(-0.1) = 0.9048374
        check(near(std::abs(pzZoh.poles[0]), std::exp(-0.1), 1e-6), "Magnitud de polo ZOH = exp(-0.1)");
        // Ganancia DC G(z=1) = 1.0
        check(near(zoh->eval({1.0, 0.0}).real(), 1.0, 1e-6), "Ganancia DC ZOH = 1.0");

        const auto tus = c2dTustin(g, 0.1);
        check(tus.has_value() && tus->isDiscrete(), "c2dTustin exitoso");
        check(near(tus->eval({1.0, 0.0}).real(), 1.0, 1e-6), "Ganancia DC Tustin = 1.0");

        // Controlabilidad, observabilidad y asignación de polos Ackermann
        Matrix A = Matrix::fromRows({{0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}, {0.0, -4.0, -5.0}});
        Matrix B = Matrix::columnVector({0.0, 0.0, 1.0});
        Matrix C = Matrix::rowVector({100.0, 20.0, 0.0});
        const auto Co = controllabilityMatrix(A, B);
        const auto Ob = observabilityMatrix(A, C);
        check(Co && Co->rank() == 3, "Matriz de controlabilidad rango 3");
        check(Ob && Ob->rank() == 3, "Matriz de observabilidad rango 3");

        const std::vector<std::complex<double>> desPoles = {{-3.0, 0.0}, {-4.0, 2.0}, {-4.0, -2.0}};
        const auto K = placePolesAckermann(A, B, desPoles);
        check(K.has_value() && K->rows == 1 && K->cols == 3, "Ackermann calcula ganancia K 1x3");
        const auto Acl = *matSub(A, *matMul(B, *K));
        const auto eigs = matrixEigenvalues(Acl);
        check(eigs.has_value() && eigs->size() == 3, "Autovalores de A-BK calculados");
        double sumReal = 0.0;
        for (const auto& z : *eigs) sumReal += z.real();
        check(near(sumReal, -11.0, 1e-6), "Traza de A-BK coincide con suma de polos deseados (-11)");

        // Bode y márgenes en G(s) = 1/(s+1)^3 -> w_pc = sqrt(3), GM = 18.0618 dB
        TransferFunction g3{{1.0}, {1.0, 3.0, 3.0, 1.0}, 0.0};
        const auto bode3 = computeControlBode(g3, 0.05, 50.0, 300);
        check(bode3.ok && bode3.hasGainMargin, "Bode G(s)=1/(s+1)^3 detecta margen de ganancia");
        check(near(bode3.phaseCrossoverRadS, std::sqrt(3.0), 0.03), "w_pc ~= sqrt(3) = 1.732 rad/s");
        check(near(bode3.gainMarginDb, 20.0 * std::log10(8.0), 0.15), "GM ~= +18.06 dB");

        // Nyquist y Root Locus
        const auto nyq = computeNyquist(g3, 0.05, 50.0, 200);
        check(nyq.ok && nyq.real.size() == 200 && nyq.minDistToNegOne > 0.7, "Nyquist G(s)=1/(s+1)^3 estable");

        TransferFunction gOpen{{1.0}, {1.0, 10.0, 24.0, 0.0}, 0.0}; // 1 / (s*(s+4)*(s+6))
        const auto rl = computeRootLocus(gOpen);
        check(rl.ok && rl.branches.size() == 3 && rl.gains.size() > 50, "Root Locus 3 ramas en 1/(s(s+4)(s+6))");

        // PID con anti-windup sobre Motor DC y TRMS 33-942
        const auto dcMotor = plantDcMotor();
        const auto pidRes = simulateClosedLoopPid(dcMotor.tf, dcMotor.suggestedPid, 3.0, 0.005);
        check(pidRes.ok && pidRes.info.stable, "PID en Motor DC estable");
        check(near(pidRes.info.steadyState, dcMotor.suggestedPid.setpoint, 0.02), "PID alcanza setpoint en Motor DC");
        double maxU = 0.0;
        for (double u : pidRes.u) maxU = std::max(maxU, std::abs(u));
        check(maxU <= dcMotor.suggestedPid.uMax + 1e-6, "Anti-windup respeta saturacion del actuador");

        const auto trms = plantTrms33942();
        const auto trmsPid = simulateClosedLoopPid(trms.tf, trms.suggestedPid, 12.0, 0.01);
        check(trmsPid.ok && trmsPid.info.stable && near(trmsPid.info.steadyState, trms.suggestedPid.setpoint, 0.03),
              "PID sobre planta TRMS 33-942 (EL-5409) converge al setpoint");

        const auto pend = plantInvertedPendulum();
        const auto pendPz = computePolesZeros(pend.tf);
        check(pendPz.ok && !pendPz.stable, "Pendulo invertido en lazo abierto detectado como inestable");
        check(listCurricularPlants().size() == 4, "4 plantas curriculares integradas");
    }

    // ========================================================================
    // 2. Pruebas negativas estrictas
    // ========================================================================
    {
        TransferFunction improper{{1.0, 0.0, 1.0}, {1.0, 1.0}, 0.0};
        check(!improper.isProper(), "TF impropia detectada");
        check(!tfToStateSpace(improper).has_value(), "tfToStateSpace rechaza TF impropia");
        check(!simulateStep(improper).ok, "simulateStep rechaza TF impropia");
        check(!c2dZOH(improper, 0.1).has_value(), "c2dZOH rechaza TF impropia");

        TransferFunction badDen{{1.0}, {0.0, 0.0}, 0.0};
        check(!badDen.isValid(), "TF con denominador nulo rechazada");

        // Sistema no controlable para Ackermann
        Matrix Au = Matrix::fromRows({{-1.0, 0.0}, {0.0, -2.0}});
        Matrix Bu = Matrix::columnVector({1.0, 0.0});
        check(!placePolesAckermann(Au, Bu, {{-3.0, 0.0}, {-4.0, 0.0}}).has_value(),
              "Ackermann rechaza sistema no controlable");

        // Sistema inestable
        TransferFunction unst{{1.0}, {1.0, -2.0}, 0.0};
        check(!computePolesZeros(unst).stable, "Polos en semiplano derecho marcados inestables");

        // .slx corrupto rechazado
        const std::vector<std::uint8_t> junk = {'N', 'O', 'T', 'A', 'Z', 'I', 'P'};
        const auto badSlx = parseSlxBytes(junk, "corrupt.slx");
        check(!badSlx.ok && badSlx.status == "error", "SLX corrupto rechazado limpiamente");

        // MATLAB con variable no definida rechazado limpiamente
        const auto badMat = executeMatlabCode("y = variable_inexistente + 1;");
        check(!badMat.ok && !badMat.error.empty(), "MATLAB rechaza variable no definida");

        // MATLAB ampliado: matrices 2D, inv/det/eig/ctrb/obsv/acker/ss/margin/butter/for/if y simbolico nativo
        const std::string matAdv = R"(
A = [0, 1; -4, -5];
B = [0; 1];
C = [1, 0];
D = 0;
dA = det(A);
invA = inv(A);
I2 = A * invA;
Co = ctrb(A, B);
rCo = rank(Co);
Ob = obsv(A, C);
rOb = rank(Ob);
K = acker(A, B, [-3, -4]);
Acl = A - B * K;
trAcl = trace(Acl);
sys = ss(A, B, C, D);
G = tf(sys);
dc = dcgain(G);
[Gm, Pm, Wcg, Wcp] = margin(tf([1], [1, 3, 3, 1]));
[bF, aF] = butter(4, 0.25);
acc = 0;
for k = 1:5
    if k > 2
        acc = acc + k;
    else
        acc = acc + 1;
    end
end
w_acc = 0;
w_k = 1;
while w_k <= 5
    w_acc = w_acc + w_k;
    w_k = w_k + 1;
end
)";
        const auto mAdv = executeMatlabCode(matAdv);
        check(mAdv.ok, "MATLAB ampliado 2D/control/butter/for/if/while ejecuta sin errores (" + mAdv.error + ")");
        if (mAdv.ok) {
            check(near(mAdv.workspace.at("dA").asScalar(), 4.0, 1e-9), "MATLAB det(A)=4");
            check(near(mAdv.workspace.at("I2").asMatrix().at(0, 0), 1.0, 1e-8) &&
                  near(mAdv.workspace.at("I2").asMatrix().at(1, 1), 1.0, 1e-8), "MATLAB A*inv(A)=I");
            check(near(mAdv.workspace.at("rCo").asScalar(), 2.0, 1e-9) &&
                  near(mAdv.workspace.at("rOb").asScalar(), 2.0, 1e-9), "MATLAB ctrb/obsv full rank=2");
            check(near(mAdv.workspace.at("trAcl").asScalar(), -7.0, 1e-6), "MATLAB acker trace(A-BK) = -7");
            check(near(mAdv.workspace.at("dc").asScalar(), 0.25, 1e-6), "MATLAB dcgain(tf(ss)) = 0.25");
            check(near(mAdv.workspace.at("Gm").asScalar(), 8.0, 0.15), "MATLAB margin(1/(s+1)^3) Gm ~= 8");
            check(mAdv.workspace.at("bF").asRealVector().size() == 5 &&
                  mAdv.workspace.at("aF").asRealVector().size() == 5, "MATLAB [b,a]=butter(4,0.25) 5 coeficientes");
            // acc = 1 (k=1) + 1 (k=2) + 3 + 4 + 5 = 14
            check(near(mAdv.workspace.at("acc").asScalar(), 14.0, 1e-9), "MATLAB for/if/else acc = 14");
            check(near(mAdv.workspace.at("w_acc").asScalar(), 15.0, 1e-9), "MATLAB while w_acc = 15");
        }

        // Native C++23 symbolic fallback without Python/SymPy
        const auto mSymNative = executeMatlabCode("syms t s\nF1 = laplace(exp(-3*t));\nF2 = ilaplace(1/(s+5));\nD1 = diff(4*t^3, t);");
        check(mSymNative.ok && mSymNative.isSymbolic &&
              mSymNative.nativeSymbolicOutput.find("1/(s+3)") != std::string::npos &&
              mSymNative.nativeSymbolicOutput.find("exp(-5*t)") != std::string::npos &&
              mSymNative.nativeSymbolicOutput.find("12*t^2") != std::string::npos,
              "MATLAB simbolico nativo C++23 resuelve laplace/ilaplace/diff sin Python (" + mSymNative.nativeSymbolicOutput + ")");

        // Native C++23 MAT-file Level 5 binary writer + reader (real + complex + negative tests)
        {
            std::map<std::string, MatV5Array> outArrays;
            MatV5Array a;
            a.name = "A"; a.rows = 2; a.cols = 3;
            a.realData = {1.5, -2.25, 3.0, 4.5, 5.125, -6.0};
            outArrays["A"] = a;
            MatV5Array z;
            z.name = "Z"; z.rows = 1; z.cols = 2; z.isComplex = true;
            z.realData = {10.0, -3.5};
            z.imagData = {2.5, 4.25};
            outArrays["Z"] = z;

            const auto bytes = writeMatV5Bytes(outArrays);
            const auto parsed = readMatV5Bytes(bytes);
            check(parsed.ok && !parsed.bigEndian && parsed.arrays.size() == 2 &&
                  parsed.arrays.contains("A") && parsed.arrays.contains("Z"),
                  "MAT v5 C++23 write/read round-trip decodes A and Z");
            if (parsed.arrays.contains("A") && parsed.arrays.contains("Z")) {
                const auto& pa = parsed.arrays.at("A");
                const auto& pz = parsed.arrays.at("Z");
                check(pa.rows == 2 && pa.cols == 3 && pa.realData.size() == 6 &&
                      near(pa.realData[0], 1.5, 1e-12) && near(pa.realData[1], -2.25, 1e-12) &&
                      near(pa.realData[4], 5.125, 1e-12) && near(pa.realData[5], -6.0, 1e-12),
                      "MAT v5 preserves row-major <-> column-major 2x3 double matrix exactly");
                check(pz.isComplex && pz.rows == 1 && pz.cols == 2 &&
                      near(pz.realData[0], 10.0, 1e-12) && near(pz.imagData[1], 4.25, 1e-12),
                      "MAT v5 preserves complex double vector exactly");
            }
            // Negative cases: truncated, invalid endianness, Level 4 zero header
            std::vector<std::uint8_t> shortBuf(64, 0x20);
            check(!readMatV5Bytes(shortBuf).ok, "MAT v5 rejects file shorter than 128B header");
            auto badEndian = bytes;
            badEndian[126] = 'X';
            check(!readMatV5Bytes(badEndian).ok, "MAT v5 rejects invalid endianness marker");
            auto v4Hdr = bytes;
            v4Hdr[0] = v4Hdr[1] = v4Hdr[2] = v4Hdr[3] = 0;
            check(!readMatV5Bytes(v4Hdr).ok, "MAT v5 rejects legacy Level 4 header");

            // Adversarial MAT v5 tests:
            // (a) NaN / Inf values must serialize as RFC 8259 valid JSON ("null", never raw nan/inf)
            {
                std::map<std::string, MatV5Array> specArrays;
                MatV5Array s;
                s.name = "S"; s.rows = 1; s.cols = 3;
                s.realData = {1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
                specArrays["S"] = s;
                const auto sBytes = writeMatV5Bytes(specArrays);
                const auto sParsed = readMatV5Bytes(sBytes);
                const std::string sJson = matV5ToJson(sParsed);
                check(sParsed.ok &&
                      sJson.find("nan") == std::string::npos &&
                      sJson.find("inf") == std::string::npos &&
                      sJson.find("[1,null,null]") != std::string::npos,
                      "MAT v5 JSON serializes NaN/Inf as valid RFC 8259 null (" + sJson + ")");
            }
            // (b) 64-bit dimension multiplication overflow [1048576, 1048576, 16777216] -> 2^64 == 0 MUST be rejected
            {
                std::vector<std::uint8_t> ovf(128, 0x20);
                const char* hdr = "MATLAB 5.0 MAT-file, overflow probe";
                std::copy(hdr, hdr + 35, ovf.begin());
                ovf[124] = 0x00; ovf[125] = 0x01; ovf[126] = 'I'; ovf[127] = 'M';
                auto push32 = [&](std::uint32_t v) {
                    for (int k = 0; k < 4; ++k) ovf.push_back(static_cast<std::uint8_t>((v >> (8 * k)) & 0xFFu));
                };
                // miMATRIX header: flags(16) + dims(20+pad4=24) + name(8) + real(8) = 56 bytes
                push32(14); push32(56);
                push32(6); push32(8); push32(6); push32(0); // mxDOUBLE_CLASS
                push32(5); push32(12); // miINT32 x 3 dims
                push32(1048576u); push32(1048576u); push32(16777216u); push32(0u); // padded to 8B
                push32((1u << 16) | 1u); push32('X'); // small element name "X"
                push32(9); push32(0); // empty miDOUBLE payload
                const auto rOvf = readMatV5Bytes(ovf);
                check(!rOvf.ok || rOvf.arrays.empty(),
                      "MAT v5 rejects 64-bit dimension overflow [2^20, 2^20, 2^24]");
            }
            // (c) MAT v7.3 (HDF5 version 0x0200 + signature at offset 512) rejected cleanly with 0 bogus warnings
            {
                std::vector<std::uint8_t> v73(600, 0x20);
                const char* h = "MATLAB 7.3 MAT-file, HDF5";
                std::copy(h, h + 25, v73.begin());
                v73[124] = 0x00; v73[125] = 0x02; v73[126] = 'I'; v73[127] = 'M';
                const std::uint8_t hdfSig[8] = {0x89, 'H', 'D', 'F', '\r', '\n', 0x1A, '\n'};
                std::copy(hdfSig, hdfSig + 8, v73.begin() + 512);
                const auto r73 = readMatV5Bytes(v73);
                check(!r73.ok && r73.warnings.empty() && r73.error.find("HDF5") != std::string::npos,
                      "MAT v5 detects MAT v7.3/HDF5 cleanly without bogus element warnings");
            }
            // (d) Zlib FDICT flag (flg & 0x20) rejected cleanly
            {
                std::vector<std::uint8_t> zf(128, 0x20);
                const char* h = "MATLAB 5.0 MAT-file, fdict probe";
                std::copy(h, h + 32, zf.begin());
                zf[124] = 0x00; zf[125] = 0x01; zf[126] = 'I'; zf[127] = 'M';
                auto push32 = [&](std::uint32_t v) {
                    for (int k = 0; k < 4; ++k) zf.push_back(static_cast<std::uint8_t>((v >> (8 * k)) & 0xFFu));
                };
                push32(15); push32(8); // miCOMPRESSED, 8 bytes
                // cmf=0x78, flg=0x3F -> (0x78*256+0x3F)=30783 == 993*31 (%31 == 0) AND FDICT bit 0x20 set!
                zf.insert(zf.end(), {0x78, 0x3F, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00});
                const auto rFd = readMatV5Bytes(zf);
                check(!rFd.ok && rFd.error.find("FDICT") != std::string::npos,
                      "MAT v5 rejects unsupported zlib FDICT preset dictionary cleanly");
            }
        }
    }

    // ========================================================================
    // 3. Validacion real sobre los 9/9 .slx y scripts .m del Drive TEC (si existe)
    // ========================================================================
    const auto driveRoot = lab::curriculum::TecResourceIndex::discoverDriveRoot();
    if (driveRoot.has_value()) {
        const fs::path copyRoot = *driveRoot / fs::path(u8"Tec San Carlos (copia parcial)");
        const fs::path slxDir = copyRoot / fs::path(u8"05 Control/Control Automático/Simulaciones/Espacio de Estados");

        if (controlOnly && !fs::exists(slxDir)) {
            std::cerr << "[SKIP] Sin los 9 SLX para prueba dirigida\n";
            return g_fail ? 1 : 77;
        }
        if (fs::exists(slxDir)) {
            int slxCount = 0;
            int slxNumericSimOk = 0;
            int slxEmbeddedSimOk = 0;
            SlxSimulationResult p124Sim;

            for (const auto& entry : fs::directory_iterator(slxDir)) {
                if (!entry.is_regular_file() || entry.path().extension() != ".slx") continue;
                ++slxCount;
                const std::string fname = entry.path().filename().string();
                const auto parsed = parseSlxFile(entry.path());
                check(parsed.ok && parsed.sha256.size() == 64 && !parsed.flatBlocks.empty(),
                      "SLX parseado con SHA-256: " + fname);
                const bool embedded=fname=="ej_12_3.slx" || fname=="ej_12_4.slx" || fname=="ej_12_5.slx";
                const auto sim=simulateSlxModel(parsed, {}, std::min(4.0,parsed.stopTime), 0.01);
                check(sim.ok && sim.status == "simulated" && sim.time.size() >= 20 && !sim.primarySignalName.empty(),
                      "SLX original simulado sin workspace inventado: " + fname + " (" + sim.error + ")");
                if (embedded) {
                    check(parsed.workspaceSource=="embedded_model_workspace_literals" &&
                          sim.workspaceSource==parsed.workspaceSource && parsed.missingVariables.empty(),
                          "SLX usa los literales del ModelWorkspace original: "+fname);
                    if (sim.ok && parsed.workspaceSource=="embedded_model_workspace_literals") ++slxEmbeddedSimOk;
                    if (fname=="ej_12_3.slx" && parsed.embeddedWorkspace.contains("K")) {
                        check(near(parsed.embeddedWorkspace.at("K").at(0,0),211.,0.),
                              "Ej 12.3 conserva K del paquete, no el valor del libro");
                        WorkspaceMap explicitWs{{"K", Matrix::rowVector({212.0,13.0})}};
                        const auto overrideSim=simulateSlxModel(parsed,explicitWs,1.5,0.01);
                        check(overrideSim.ok && overrideSim.workspaceSource=="embedded_literals_with_explicit_override",
                              "SLX permite override explícito sin cambiar el modelo original");
                    } else if (fname=="ej_12_5.slx" && parsed.embeddedWorkspace.contains("xh_0")) {
                        const auto& xh=parsed.embeddedWorkspace.at("xh_0");
                        check(xh.rows==3 && xh.cols==1 && near(xh.at(0,0),100.,0.) && near(xh.at(2,0),100.,0.),
                              "Ej 12.5 conserva el estado inicial del observador original");
                    }
                } else if (sim.ok) {
                    ++slxNumericSimOk;
                }
                if (fname == "p_12_4_simulink.slx") p124Sim = sim;
            }

            check(slxCount == 9, "9/9 archivos .slx encontrados y procesados (count=" + std::to_string(slxCount) + ")");
            check(slxNumericSimOk == 6, "6/6 .slx con parametros en bloques simulados de forma nativa");
            check(slxEmbeddedSimOk == 3, "3/3 .slx con ModelWorkspace literal original simulados de forma nativa");
            if (controlOnly) {
                std::cout << "control-only: " << g_pass << " passed, " << g_fail << " failed; SLX="
                          << slxNumericSimOk + slxEmbeddedSimOk << "/9; sin scripts .m externos\n";
                return g_fail ? 1 : 0;
            }

            // Validar scripts p_12_4/7/14/20.m con auto-carga nativa de sibling .slx (sin inyeccion manual)
            for (const char* mName : {"p_12_4.m", "p_12_7.m", "p_12_14.m", "p_12_20.m"}) {
                const fs::path mp = slxDir / mName;
                if (!fs::exists(mp)) continue;
                const auto mAuto = executeMatlabFile(mp);
                check(mAuto.ok && mAuto.workspace.contains("info") &&
                          mAuto.workspace.at("info").kind == MatlabValue::Kind::StepInfoVal &&
                          !mAuto.plots.empty(),
                      std::string("Auto-sibling SLX ejecuta ") + mName + " con stepinfo y plot");
            }
        }

        // Validar scripts MATLAB de Control y Comunicaciones del Drive
        const std::vector<fs::path> controlScripts = {
            copyRoot / fs::path(u8"05 Control/Control Automático/Simulaciones/Scripts HUGOD/EJ_9_3.m"),
            copyRoot / fs::path(u8"05 Control/Control Automático/Simulaciones/Scripts HUGOD/EJ_9_5.m"),
            copyRoot / fs::path(u8"05 Control/Control Automático/Simulaciones/Scripts HUGOD/EJ_9_6.m"),
            copyRoot / fs::path(u8"05 Control/Control Automático/Simulaciones/Scripts Mauricio/Ejemplo_13_10.m"),
            copyRoot / fs::path(u8"05 Control/Control Automático/Simulaciones/Scripts Mauricio/Ejemplo_13_11.m"),
            copyRoot / fs::path(u8"05 Control/Control Automático/Simulaciones/Scripts Mauricio/Problem_13_17.m")
        };
        for (const auto& p : controlScripts) {
            if (!fs::exists(p)) continue;
            const auto r = executeMatlabFile(p);
            check(r.ok && !r.plots.empty(), "Script Control .m ejecutado con graficas: " + p.filename().string());
        }

        const std::vector<fs::path> commScripts = {
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Comunicaciones Eléctricas I/Prácticas/Experimentos/codigo1.m"),
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Comunicaciones Eléctricas I/Prácticas/Experimentos/codigo2.m"),
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Comunicaciones Eléctricas I/Prácticas/Experimentos/demodulacion_dsb_sc.m"),
            copyRoot / fs::path(u8"04 Señales y Comunicaciones/Comunicaciones Eléctricas I/Simulaciones/S7/Base.m")
        };
        for (const auto& p : commScripts) {
            if (!fs::exists(p)) continue;
            const auto r = executeMatlabFile(p);
            check(r.ok && !r.plots.empty(), "Script Senales/Comms .m ejecutado: " + p.filename().string());
            if (p.filename() == "demodulacion_dsb_sc.m" && r.ok) {
                check(r.workspace.contains("s_rec") && r.workspace.at("s_rec").vec.size() == 5000,
                      "demodulacion_dsb_sc.m calcula s_rec (5000 muestras via fir1+filter)");
            }
        }

        // Script simbólico funcion_transferencia.m: detección + degradación limpia + puente SymPy
        const fs::path symScript = copyRoot / fs::path(u8"02 Electrónica Analógica/Circuitos Integrados Analógicos/Exámenes/P2/funcion_transferencia.m");
        if (fs::exists(symScript)) {
            MatlabExecOptions offOpts;
            offOpts.enableSympyBridge = true;
            offOpts.sympyPythonPath = fs::path(u8"D:\\RutaInexistente\\python.exe");
            const auto rFallback = executeMatlabFile(symScript, offOpts);
            check(rFallback.ok && rFallback.isSymbolic && !rFallback.sympyAvailable,
                  "Script simbolico degrada limpiamente sin Python/SymPy");

            MatlabExecOptions onOpts;
            onOpts.enableSympyBridge = true;
            const auto symStart = std::chrono::steady_clock::now();
            const auto rSym = executeMatlabFile(symScript, onOpts);
            const auto symMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - symStart).count();
            check(rSym.ok && rSym.isSymbolic, "funcion_transferencia.m reconocido como simbolico");
            if (fs::exists(fs::path(u8"D:\\DevTools\\MathEnv_Stable\\Scripts\\python.exe"))) {
                const bool resolved = rSym.sympyAvailable
                    && rSym.sympyOutput.find("transfer") != std::string::npos;
                if (!resolved) {
                    std::cerr << "[DIAG] SymPy file_call_ms=" << symMs
                              << " bridge_timeout_ms=" << onOpts.sympyTimeoutMs
                              << " available=" << rSym.sympyAvailable
                              << " output_bytes=" << rSym.sympyOutput.size()
                              << " warnings=" << rSym.warnings.size() << '\n';
                    for (const auto& w : rSym.warnings)
                        std::cerr << "[DIAG] SymPy warning: " << w << '\n';
                }
                check(resolved, "Puente SymPy opt-in resuelve funcion_transferencia.m");
            }
        }
    } else {
        std::cout << "[INFO] Recursos Drive TEC no presente localmente; se omiten pruebas de archivos externos.\n";
        if (controlOnly) return g_fail ? 1 : 77;
    }

    // 7. Legacy Simulink .mdl parser + nonlinear blocks (Saturation, DeadZone, Abs, Product, Switch, Relay)
    {
        const std::string mdl = R"(
Model {
  Name "nonlinear_mdl_demo"
  StopTime "4.0"
  System {
    Name "nonlinear_mdl_demo"
    Block {
      BlockType Step
      Name "Step1"
      Time "0.0"
      Before "0.0"
      After "5.0"
    }
    Block {
      BlockType Saturation
      Name "Sat1"
      LowerLimit "-2.0"
      UpperLimit "2.0"
    }
    Block {
      BlockType TransferFcn
      Name "Plant"
      Numerator "[1]"
      Denominator "[0.5 1]"
    }
    Block {
      BlockType DeadZone
      Name "DZ1"
      LowerValue "-0.5"
      UpperValue "0.5"
    }
    Block {
      BlockType Scope
      Name "OutScope"
    }
    Line {
      SrcBlock "Step1"
      SrcPort 1
      DstBlock "Sat1"
      DstPort 1
    }
    Line {
      SrcBlock "Sat1"
      SrcPort 1
      DstBlock "Plant"
      DstPort 1
    }
    Line {
      SrcBlock "Plant"
      SrcPort 1
      DstBlock "DZ1"
      DstPort 1
    }
    Line {
      SrcBlock "DZ1"
      SrcPort 1
      DstBlock "OutScope"
      DstPort 1
    }
  }
}
)";
        const auto m = parseMdlText(mdl, "nonlinear_mdl_demo.mdl");
        check(m.ok && m.status == "ready" && m.flatBlocks.size() == 5 && m.flatLines.size() == 4,
              "Legacy Simulink .mdl parsed cleanly (5 blocks, 4 lines)");
        const auto sim = simulateSlxModel(m);
        // Step=5 -> Sat clamps to 2.0 -> 1/(0.5s+1) settles to 2.0 -> DeadZone(+-0.5) -> 1.5
        const double yFinal = (sim.ok && sim.signals.contains(sim.primarySignalName) && !sim.signals.at(sim.primarySignalName).empty())
            ? sim.signals.at(sim.primarySignalName).back() : -999.0;
        check(sim.ok && std::fabs(yFinal - 1.5) < 0.05,
              "Legacy .mdl + Saturation + TransferFcn + DeadZone settles to 1.5 (got " + std::to_string(yFinal) + ")");
        check(!parseMdlText("NOT AN MDL FILE").ok, "Neg .mdl parser rejects malformed input");
    }

    // 8. Oleada 4: MATLAB load('file.mat'), .mlx execution via executeMatlabFile, and MAT v7.3 HDF5 delegation
    {
        const auto mDir = fs::temp_directory_path() / "lab_matlab_load_mlx_test";
        fs::create_directories(mDir);
        std::map<std::string, MatV5Array> saveMap;
        MatV5Array gainArr;
        gainArr.name = "k_gain"; gainArr.rows = 1; gainArr.cols = 1; gainArr.realData = {7.5};
        MatV5Array vecArr;
        vecArr.name = "samples"; vecArr.rows = 1; vecArr.cols = 3; vecArr.realData = {2.0, 4.0, 6.0};
        saveMap["k_gain"] = gainArr;
        saveMap["samples"] = vecArr;
        const auto matPath = mDir / "bench_data.mat";
        std::string wErr;
        check(writeMatV5File(matPath, saveMap, &wErr), "writeMatV5File succeeded for load() test");

        const auto loadScriptPath = mDir / "run_load.m";
        {
            std::ofstream sf(loadScriptPath, std::ios::trunc);
            sf << "load('bench_data.mat');\ntotal = k_gain * sum(samples);\n";
        }
        const auto loadRes = executeMatlabFile(loadScriptPath);
        check(loadRes.ok && loadRes.workspace.contains("k_gain") && loadRes.workspace.contains("total") &&
              near(loadRes.workspace.at("total").scalar, 90.0, 1e-9),
              "MATLAB load('bench_data.mat') populates workspace (total == 90.0)");

        // Synthetic .mlx Live Script ZIP executed directly by executeMatlabFile()
        auto makeStoredZip = [](const std::string& fname, const std::string& body) {
            std::vector<std::uint8_t> z;
            auto p16 = [&](std::uint16_t v) { z.push_back(v & 0xFF); z.push_back((v >> 8) & 0xFF); };
            auto p32 = [&](std::uint32_t v) { for (int k = 0; k < 4; ++k) z.push_back((v >> (8 * k)) & 0xFF); };
            std::uint32_t crc = 0xFFFFFFFFu;
            for (unsigned char c : body) {
                crc ^= c;
                for (int b = 0; b < 8; ++b) crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
            }
            crc ^= 0xFFFFFFFFu;
            p32(0x04034B50u); p16(20); p16(0); p16(0); p16(0); p16(0);
            p32(crc); p32(static_cast<std::uint32_t>(body.size())); p32(static_cast<std::uint32_t>(body.size()));
            p16(static_cast<std::uint16_t>(fname.size())); p16(0);
            z.insert(z.end(), fname.begin(), fname.end());
            z.insert(z.end(), body.begin(), body.end());
            const std::uint32_t cdOff = static_cast<std::uint32_t>(z.size());
            p32(0x02014B50u); p16(20); p16(20); p16(0); p16(0); p16(0); p16(0);
            p32(crc); p32(static_cast<std::uint32_t>(body.size())); p32(static_cast<std::uint32_t>(body.size()));
            p16(static_cast<std::uint16_t>(fname.size())); p16(0); p16(0); p16(0); p16(0); p32(0); p32(0);
            z.insert(z.end(), fname.begin(), fname.end());
            const std::uint32_t cdSz = static_cast<std::uint32_t>(z.size()) - cdOff;
            p32(0x06054B50u); p16(0); p16(0); p16(1); p16(1); p32(cdSz); p32(cdOff); p16(0);
            return z;
        };
        const auto mlxPath = mDir / "live_calc.mlx";
        const auto mlxBytes = makeStoredZip("matlab/document.xml",
            "<w:document><w:body><w:p><w:pPr><w:pStyle w:val=\"code\"/></w:pPr>"
            "<w:r><w:t>a = 6; b = 7; prod = a * b;</w:t></w:r></w:p></w:body></w:document>");
        {
            std::ofstream mf(mlxPath, std::ios::binary | std::ios::trunc);
            mf.write(reinterpret_cast<const char*>(mlxBytes.data()), static_cast<std::streamsize>(mlxBytes.size()));
        }
        const auto mlxRes = executeMatlabFile(mlxPath);
        check(mlxRes.ok && mlxRes.workspace.contains("prod") && near(mlxRes.workspace.at("prod").scalar, 42.0, 1e-9),
              "executeMatlabFile() extracts and executes .mlx Live Script (prod == 42.0)");
    }

    std::cout << "control_slx_matlab_tests: " << g_pass << " passed, " << g_fail << " failed\n";
    return g_fail == 0 ? 0 : 1;
}
