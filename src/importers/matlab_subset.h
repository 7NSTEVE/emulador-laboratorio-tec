#pragma once
// matlab_subset — Intérprete seguro en proceso para el subconjunto didáctico MATLAB (.m)
// utilizado en los cursos del TEC (Control Automático, Comunicaciones I, Circuitos).
// Sin eval de sistema, sin acceso a red ni escritura en disco; puente SymPy opt-in acotado.

#include "control/control_engine.h"

#include <complex>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct MatlabValue {
    enum class Kind { Empty, Scalar, Vector, Matrix, TransferFunc, StateSpaceVal, StepInfoVal, String };
    Kind kind = Kind::Empty;
    double scalar = 0.0;
    std::vector<std::complex<double>> vec;
    lab::control::Matrix mat;
    lab::control::TransferFunction tf;
    lab::control::StateSpace ss;
    lab::control::StepInfo stepInfo;
    std::string str;
    std::vector<MatlabValue> multiOut; // for [b, a] = butter(...) or [Gm, Pm, Wcg, Wcp] = margin(G)

    static MatlabValue makeScalar(double v) {
        MatlabValue m;
        m.kind = Kind::Scalar;
        m.scalar = v;
        return m;
    }
    static MatlabValue makeVector(std::vector<std::complex<double>> v) {
        MatlabValue m;
        m.kind = Kind::Vector;
        m.vec = std::move(v);
        return m;
    }
    static MatlabValue makeRealVector(const std::vector<double>& v) {
        MatlabValue m;
        m.kind = Kind::Vector;
        m.vec.reserve(v.size());
        for (double x : v) m.vec.emplace_back(x, 0.0);
        return m;
    }
    static MatlabValue makeMatrix(lab::control::Matrix matIn) {
        MatlabValue m;
        m.kind = Kind::Matrix;
        m.mat = std::move(matIn);
        return m;
    }
    static MatlabValue makeTf(lab::control::TransferFunction t) {
        MatlabValue m;
        m.kind = Kind::TransferFunc;
        m.tf = std::move(t);
        return m;
    }
    static MatlabValue makeSs(lab::control::StateSpace s) {
        MatlabValue m;
        m.kind = Kind::StateSpaceVal;
        m.ss = std::move(s);
        return m;
    }
    static MatlabValue makeStepInfo(lab::control::StepInfo si) {
        MatlabValue m;
        m.kind = Kind::StepInfoVal;
        m.stepInfo = si;
        return m;
    }
    static MatlabValue makeString(std::string s) {
        MatlabValue m;
        m.kind = Kind::String;
        m.str = std::move(s);
        return m;
    }

    std::vector<double> asRealVector() const;
    lab::control::Matrix asMatrix() const;
    double asScalar(double fallback = 0.0) const;
};

struct MatlabPlot {
    std::string kind; // "plot", "stem", "step", "bode", "rlocus"
    std::string title;
    std::vector<double> x;
    std::vector<double> y;
    lab::control::StepInfo stepInfo;
    lab::control::ControlBodeResult bode;
    lab::control::RootLocusResult rlocus;
};

struct MatlabExecOptions {
    bool enableSympyBridge = false;
    bool autoLoadSiblingSlx = true;
    int sympyTimeoutMs = 30000;
    std::filesystem::path sympyPythonPath; // vacío => autodetecta D:\DevTools\MathEnv_Stable\Scripts\python.exe
    std::map<std::string, MatlabValue> initialWorkspace;
    std::size_t maxVectorSize = 200000;
};

struct MatlabExecResult {
    bool ok = false;
    std::string error;
    std::string sourcePath;
    bool isSymbolic = false;
    bool isFunctionFile = false;
    bool sympyAvailable = false;
    std::string sympyOutput;
    std::string nativeSymbolicOutput;
    std::vector<std::string> symbolicStatements;
    std::map<std::string, MatlabValue> workspace;
    std::vector<MatlabPlot> plots;
    std::vector<std::string> stdoutLines;
    std::vector<std::string> warnings;
};

MatlabExecResult executeMatlabCode(const std::string& code,
                                   const MatlabExecOptions& options = {},
                                   const std::string& label = {});

MatlabExecResult executeMatlabFile(const std::filesystem::path& path,
                                   const MatlabExecOptions& options = {});

std::string matlabResultToJson(const MatlabExecResult& res);

// ============================================================================
// Lector y escritor nativo C++23 de archivos binarios MATLAB Level 5 (.mat)
// Soporta elementos sin comprimir (miMATRIX) y comprimidos con zlib (miCOMPRESSED)
// para matrices numéricas reales y complejas 2D (compatible con MATLAB y SciPy).
// ============================================================================

struct MatV5Array {
    std::string name;
    std::size_t rows = 0;
    std::size_t cols = 0;
    bool isComplex = false;
    std::vector<double> realData; // orden fila-mayor (rows * cols)
    std::vector<double> imagData; // vacío si !isComplex
};

struct MatV5File {
    bool ok = false;
    std::string error;
    std::string headerText;
    std::uint16_t version = 0x0100;
    bool bigEndian = false;
    bool hadCompressedElements = false;
    std::map<std::string, MatV5Array> arrays;
    std::vector<std::string> warnings;
};

MatV5File readMatV5Bytes(std::span<const std::uint8_t> data);
MatV5File readMatV5File(const std::filesystem::path& path);

std::vector<std::uint8_t> writeMatV5Bytes(
    const std::map<std::string, MatV5Array>& arrays,
    const std::string& description = "MATLAB 5.0 MAT-file, Platform: Lab-EL2110 C++23");

bool writeMatV5File(const std::filesystem::path& path,
                    const std::map<std::string, MatV5Array>& arrays,
                    std::string* errOut = nullptr);

std::string matV5ToJson(const MatV5File& mf);

} // namespace lab::importers
