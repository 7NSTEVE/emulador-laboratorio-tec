// lab_cli — CLI del laboratorio completo (presets, circuitos JSON, modos DMM/Scope/Gen)
// usando el motor C++ (labengine). Usado por Blender, scripts de pruebas y el servidor MCP.
#include "lab_circuit.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>

using namespace lab;

int main(int argc, char** argv) {
    int preset = 0;
    std::string stateIn, stateOut, outJson = "lab_result.json";
    std::string dmmJack, samplesOut, solverArg, exportSpice, exportCsv, isolateGndArg;
    std::string probe1, dmmMode, genWave, dmmProbes, psuModeStr;
    double genFreq = -1, genVpp = -1, vdiv1 = -1, sdiv = -1;
    double psuV = -1, psuI = -1, psuCh2V = -1, psuCh2I = -1, trigLvl = 1e9;
    int screenAttn = -1, stopRun = -1, trigSlope = -1, mathModeArg = -1;

    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--preset") && i + 1 < argc) preset = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--state-in") && i + 1 < argc) stateIn = argv[++i];
        else if (!std::strcmp(argv[i], "--state-out") && i + 1 < argc) stateOut = argv[++i];
        else if (!std::strcmp(argv[i], "--samples-out") && i+1<argc) samplesOut=argv[++i];
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) outJson = argv[++i];
        else if (!std::strcmp(argv[i], "--probe") && i + 1 < argc) probe1 = argv[++i];
        else if (!std::strcmp(argv[i], "--screen-attn") && i + 1 < argc) screenAttn = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--dmm-jack") && i+1<argc) dmmJack=argv[++i];
        else if (!std::strcmp(argv[i], "--dmm-mode") && i + 1 < argc) dmmMode = argv[++i];
        else if (!std::strcmp(argv[i], "--dmm-probes") && i + 1 < argc) dmmProbes = argv[++i];
        else if (!std::strcmp(argv[i], "--wave") && i + 1 < argc) genWave = argv[++i];
        else if (!std::strcmp(argv[i], "--freq") && i + 1 < argc) genFreq = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--vpp") && i + 1 < argc) genVpp = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--vdiv1") && i + 1 < argc) vdiv1 = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--sdiv") && i + 1 < argc) sdiv = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-v") && i + 1 < argc) psuV = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-i") && i + 1 < argc) psuI = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-ch2-v") && i + 1 < argc) psuCh2V = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-ch2-i") && i + 1 < argc) psuCh2I = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--psu-mode") && i + 1 < argc) psuModeStr = argv[++i];
        else if (!std::strcmp(argv[i], "--trig") && i + 1 < argc) trigLvl = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--trig-slope") && i + 1 < argc) trigSlope = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--stop")) stopRun = 0;
        else if (!std::strcmp(argv[i], "--run")) stopRun = 1;
        else if (!std::strcmp(argv[i], "--solver") && i + 1 < argc) solverArg = argv[++i];
        else if (!std::strcmp(argv[i], "--export-spice") && i + 1 < argc) exportSpice = argv[++i];
        else if (!std::strcmp(argv[i], "--export-csv") && i + 1 < argc) exportCsv = argv[++i];
        else if (!std::strcmp(argv[i], "--isolate-gnd") && i + 1 < argc) isolateGndArg = argv[++i];
        else if (!std::strcmp(argv[i], "--math") && i + 1 < argc) mathModeArg = std::atoi(argv[++i]);
    }

    LabBenchState st = makePresetBench(preset);
    if (!stateIn.empty()) {
        std::ifstream ifs(stateIn);
        if (!ifs) { std::fprintf(stderr, "No se pudo leer %s\n", stateIn.c_str()); return 1; }
        std::ostringstream ss; ss << ifs.rdbuf();
        auto parsed = parseBenchStateJson(ss.str());
        if (!parsed) {
            std::fprintf(stderr, "Error JSON (%s): %s\n", stateIn.c_str(), parsed.error().c_str());
            return 2;
        }
        st = std::move(*parsed);
    }
    if (!probe1.empty()) st.scope.probe1 = probe1;
    if (screenAttn == 1 || screenAttn == 10) st.scope.screenAttn1 = screenAttn;
    if (!dmmMode.empty()) {
        st.dmm.mode = dmmMode;
        // Legacy command-line convenience; the physical Qt panel never auto-routes.
        if (stateIn.empty()) st.dmm.lowJack=dmmMode=="DCI" || dmmMode=="ACI";
    }
    if (!dmmJack.empty()) st.dmm.lowJack=dmmJack=="mA";
    if (dmmProbes == "off") { st.dmm.probeR.clear(); st.dmm.probeB.clear(); }
    if (!genWave.empty()) st.gen.wave = genWave;
    if (genFreq > 0) st.gen.freq = genFreq;
    if (genVpp > 0) st.gen.vpp = genVpp;
    if (vdiv1 > 0) st.scope.vdiv1 = vdiv1;
    if (sdiv > 0) st.scope.sdiv = sdiv;
    if (psuV >= 0) st.psu.voltage = psuV;
    if (psuI > 0) st.psu.ilimit = psuI;
    if (psuCh2V >= 0) st.psu.ch2Voltage = psuCh2V;
    if (psuCh2I > 0) st.psu.ch2Ilimit = psuCh2I;
    if (psuModeStr == "indep") st.psu.mode = 0;
    else if (psuModeStr == "series") st.psu.mode = 1;
    else if (psuModeStr == "parallel") st.psu.mode = 2;
    if (trigLvl < 1e8) st.scope.trigLevel = trigLvl;
    if (trigSlope == 0 || trigSlope == 1) st.scope.trigSlope = trigSlope;
    if (stopRun >= 0) st.scope.run = (stopRun != 0);
    if (!solverArg.empty()) st.solverBackend = solverArg;
    if (!isolateGndArg.empty()) st.scope.earthIsolated = (isolateGndArg == "on" || isolateGndArg == "1" || isolateGndArg == "true");
    if (mathModeArg >= 0 && mathModeArg <= 2) st.scope.mathMode = mathModeArg;

    LabBenchOutput out = advanceBench(st);
    {
        std::ofstream ofs(outJson);
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", outJson.c_str()); return 1; }
        ofs << benchOutputToJson(st, out);
    }
    if (!samplesOut.empty()) {
        // Full synchronous acquisition, not a resampled preview. Empty = absent.
        std::ofstream fp(samplesOut);
        if (!fp) return 1;
        fp << "t_s,before_ch1_v,before_ch2_v,ch1_v,ch2_v,math_v\n" << std::setprecision(15);
        for (size_t i=0;i<out.ch1Acq.samples.size();++i) {
            fp<<out.dt*i;
            for (const auto* v:{&out.physical1,&out.physical2,&out.ch1Acq.samples,&out.ch2Acq.samples,&out.mathSamples}) {
                fp<<',';
                if(i<v->size()) fp<<(*v)[i];
            }
            fp<<'\n';
        }
        if (!fp) return 1;
    }
    if (!stateOut.empty()) {
        std::ofstream ofs(stateOut);
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", stateOut.c_str()); return 1; }
        ofs << benchStateToJson(st);
    }
    if (!exportSpice.empty()) {
        std::ofstream ofs(exportSpice);
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", exportSpice.c_str()); return 1; }
        ofs << exportBenchSpiceNetlist(st);
    }
    if (!exportCsv.empty()) {
        std::ofstream ofs(exportCsv);
        if (!ofs) { std::fprintf(stderr, "No se pudo escribir %s\n", exportCsv.c_str()); return 1; }
        ofs << scopeOutputToCsv(st, out);
    }
    std::printf("preset=%d probe=%s ch1=%.6fV dmm=%s%s -> %s\n",
                st.presetId, st.scope.probe1.c_str(), out.ch1Dc,
                out.dmmMain.formatted.c_str(), out.dmmMain.unit.c_str(), outJson.c_str());
    return out.ok ? 0 : 1;
}
