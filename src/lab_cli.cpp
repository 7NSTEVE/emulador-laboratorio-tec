// lab_cli — CLI del laboratorio completo (presets, circuitos JSON, modos DMM/Scope/Gen)
// usando el motor C++ (labengine). Usado por Blender, scripts de pruebas y el servidor MCP.
#include "lab_circuit.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

using namespace lab;

int main(int argc, char** argv) {
    int preset = 0;
    std::string stateIn, stateOut, outJson = "lab_result.json";
    std::string probe1, dmmMode, genWave, dmmProbes;
    double genFreq = -1, genVpp = -1, vdiv1 = -1;
    int screenAttn = -1;

    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--preset") && i + 1 < argc) preset = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--state-in") && i + 1 < argc) stateIn = argv[++i];
        else if (!std::strcmp(argv[i], "--state-out") && i + 1 < argc) stateOut = argv[++i];
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) outJson = argv[++i];
        else if (!std::strcmp(argv[i], "--probe") && i + 1 < argc) probe1 = argv[++i];
        else if (!std::strcmp(argv[i], "--screen-attn") && i + 1 < argc) screenAttn = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--dmm-mode") && i + 1 < argc) dmmMode = argv[++i];
        else if (!std::strcmp(argv[i], "--dmm-probes") && i + 1 < argc) dmmProbes = argv[++i];
        else if (!std::strcmp(argv[i], "--wave") && i + 1 < argc) genWave = argv[++i];
        else if (!std::strcmp(argv[i], "--freq") && i + 1 < argc) genFreq = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--vpp") && i + 1 < argc) genVpp = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--vdiv1") && i + 1 < argc) vdiv1 = std::atof(argv[++i]);
    }

    LabBenchState st = makePresetBench(preset);
    if (!stateIn.empty()) {
        std::ifstream ifs(stateIn);
        if (!ifs) { std::fprintf(stderr, "No se pudo leer %s\n", stateIn.c_str()); return 1; }
        std::ostringstream ss; ss << ifs.rdbuf();
        std::string err;
        if (!loadBenchStateFromJson(ss.str(), st, err)) {
            std::fprintf(stderr, "Error JSON (%s): %s\n", stateIn.c_str(), err.c_str());
            return 2;
        }
    }
    if (!probe1.empty()) st.scope.probe1 = probe1;
    if (screenAttn == 1 || screenAttn == 10) st.scope.screenAttn1 = screenAttn;
    if (!dmmMode.empty()) st.dmm.mode = dmmMode;
    if (dmmProbes == "off") { st.dmm.probeR.clear(); st.dmm.probeB.clear(); }
    if (!genWave.empty()) st.gen.wave = genWave;
    if (genFreq > 0) st.gen.freq = genFreq;
    if (genVpp > 0) st.gen.vpp = genVpp;
    if (vdiv1 > 0) st.scope.vdiv1 = vdiv1;

    LabBenchOutput out = solveBench(st);
    {
        std::ofstream ofs(outJson);
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", outJson.c_str()); return 1; }
        ofs << benchOutputToJson(st, out);
    }
    if (!stateOut.empty()) {
        std::ofstream ofs(stateOut);
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", stateOut.c_str()); return 1; }
        ofs << benchStateToJson(st);
    }
    std::printf("preset=%d probe=%s ch1=%.6fV dmm=%s%s -> %s\n",
                st.presetId, st.scope.probe1.c_str(), out.ch1Dc,
                out.dmmMain.formatted.c_str(), out.dmmMain.unit.c_str(), outJson.c_str());
    return out.ok ? 0 : 1;
}
