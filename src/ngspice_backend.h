#pragma once
// ngspice_backend — carga dinámica en proceso de ngspice.dll (ngspice-47 oficial en
// D:\DevTools\ngspice o fallback ngspice-46 de KiCad 10.0) con degradación limpia a MNA.
#include "engine.h"
#include <string>
#include <vector>

namespace lab {

struct NgspiceInfo {
    bool available = false;
    std::string version;
    std::string dllPath;
    std::string error;
};

// Sondea (y carga bajo demanda) ngspice.dll respetando LAB_NGSPICE_DLL si está definida.
NgspiceInfo probeNgspice();

// Resuelve punto de operación DC (.op) con soporte de límites CV/CC vía ngspice.dll.
Solution solveDCNgspice(const std::vector<Element>& elements, std::string* errOut = nullptr);

// Resuelve transitorio (.tran uic) vía ngspice.dll e interpola a malla uniforme [0..tEnd] (steps+1 puntos).
TransientResult solveTransientNgspice(const std::vector<Element>& elements,
                                      double tEnd,
                                      int steps,
                                      const std::vector<std::string>& watchNodes = {},
                                      std::string* errOut = nullptr);

// Resuelve barrido AC (.ac dec ...) vía ngspice.dll para cotejo cruzado contra solveAC().
AcSweepResult solveACNgspice(const std::vector<Element>& elements,
                             const std::string& inputSourceId,
                             const std::string& outputNode,
                             double fStartHz,
                             double fStopHz,
                             int pointsPerDecade = 20,
                             std::string* errOut = nullptr);

} // namespace lab
