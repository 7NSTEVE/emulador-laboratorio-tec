// divisor_cli — genera el estado eléctrico del divisor del hito obligatorio
// usando el motor C++ (labengine). Lo consume la escena 3D de Blender para
// pintar la pantalla del GDS-1202B con datos del motor, no una imagen fija.
//
// Uso: divisor_cli --probe off|1x|10x --out estado.json   (legacy: --load 0|1)
//   off: sin sonda             ideal 5.000000 V
//   1x:  sonda 1 MOhm/16 pF     ideal 3.333333 V  (punta efectiva: sonda + entrada)
//   10x: sonda 10 MOhm/10 pF    ideal 4.761905 V
// Nota Frijol: la entrada desnuda del GDS-1202B es 1 MOhm/~14 pF (ficha
// oficial); 16 pF es la capacitancia efectiva en la punta con sonda 1x.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "engine.h"

using namespace lab;

static Element R(const char* id, const char* a, const char* b, double r) {
    Element e; e.id=id; e.kind=Element::Kind::Resistor; e.a=a; e.b=b; e.R=r; return e;
}

int main(int argc, char** argv) {
    std::string probe = "off";
    std::string wave = "sine";
    double genFreq = 1000.0, genVpp = 5.0, genOff = 0.0, genPhase = 0.0, genDuty = 0.5;
    std::string out = "divisor_estado.json";
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--load") && i + 1 < argc) probe = std::atoi(argv[++i]) ? "1x" : "off";
        else if (!std::strcmp(argv[i], "--probe") && i + 1 < argc) probe = argv[++i];
        else if (!std::strcmp(argv[i], "--wave") && i + 1 < argc) wave = argv[++i];
        else if (!std::strcmp(argv[i], "--freq") && i + 1 < argc) genFreq = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--vpp") && i + 1 < argc) genVpp = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--offset") && i + 1 < argc) genOff = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--phase") && i + 1 < argc) genPhase = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--duty") && i + 1 < argc) genDuty = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
    }
    double probeR = 0, probeC = 0;
    if (probe == "off") { /* sin carga */ }
    else if (probe == "1x") { probeR = 1e6; probeC = 16e-12; }
    else if (probe == "10x") { probeR = 10e6; probeC = 10e-12; }
    else { std::fprintf(stderr, "modo de sonda invalido: %s (use off|1x|10x)\n", probe.c_str()); return 2; }
    const bool load = probe != "off";
    Element vs; vs.id="V1"; vs.kind=Element::Kind::VSource; vs.a="in"; vs.b="0";
    vs.source.type = SourceDesc::Type::Dc; vs.source.value = 10.0;
    std::vector<Element> els = { vs, R("R1","in","mid",1e6), R("R2","mid","0",1e6) };
    if (load) {
        els.push_back(R("PROBE_R","mid","0",probeR));
        Element c; c.id="PROBE_C"; c.kind=Element::Kind::Capacitor; c.a="mid"; c.b="0"; c.C=probeC;
        els.push_back(c);
    }
    Solution dc = solveDC(els);
    const double vdc = dc.V("mid");
    // Transitorio corto para ver la estabilización de la capacitancia de la sonda
    TransientResult tr = solveTransient(els, 60e-6, 300, {"mid"});
    FILE* f = std::fopen(out.c_str(), "w");
    if (!f) { std::fprintf(stderr, "no se pudo escribir %s\n", out.c_str()); return 1; }
    std::fprintf(f, "{\n  \"loaded\": %s,\n  \"probe_mode\": \"%s\",\n  \"probe_R\": %.0f,\n  \"probe_CpF\": %.1f,\n  \"vs\": 10.0,\n  \"r1\": 1000000,\n  \"r2\": 1000000,\n",
                 load ? "true" : "false", probe.c_str(), probeR, probeC * 1e12);
    const double rPar = load ? (1e6 * probeR) / (1e6 + probeR) : 1e6;
    const double vIdeal = 10.0 * rPar / (1e6 + rPar);
    std::fprintf(f, "  \"v_mid_dc\": %.6f,\n  \"v_ideal_no_load\": 5.0,\n  \"v_ideal_loaded\": %.6f,\n",
                 vdc, vIdeal);
    std::fprintf(f, "  \"dt\": %.3e,\n  \"trace\": [", tr.dt);
    if (tr.ok) {
        const auto& y = tr.traces["mid"];
        int n = (int)y.size(), take = 120;
        for (int i = 0; i < take; ++i) {
            size_t idx = (size_t)((double)i / (take - 1) * (n - 1));
            std::fprintf(f, "%s%.4f", i ? "," : "", y[idx]);
        }
    }
    // Traza del generador (fuente del motor) para la pantalla del Hantek
    Element gen; gen.id = "GEN"; gen.kind = Element::Kind::VSource; gen.a = "g"; gen.b = "0";
    SourceDesc& gs = gen.source;
    gs.freq = genFreq; gs.vpp = genVpp; gs.offset = genOff; gs.phaseDeg = genPhase; gs.duty = genDuty;
    if (wave == "sine") gs.type = SourceDesc::Type::Sine;
    else if (wave == "square") gs.type = SourceDesc::Type::Square;
    else if (wave == "triangle") gs.type = SourceDesc::Type::Triangle;
    else if (wave == "ramp") gs.type = SourceDesc::Type::Ramp;
    else if (wave == "noise") gs.type = SourceDesc::Type::Noise;
    else { std::fprintf(stderr, "onda invalida: %s\n", wave.c_str()); std::fclose(f); return 2; }
    const double span = genFreq > 0 ? 2.0 / genFreq : 1.0;
    std::fprintf(f, "],\n  \"gen\": {\"wave\": \"%s\", \"freq\": %.3f, \"vpp\": %.3f, \"offset\": %.3f, \"phase\": %.2f, \"duty\": %.3f, \"trace\": [",
                 wave.c_str(), genFreq, genVpp, genOff, genPhase, genDuty);
    for (int i = 0; i < 240; ++i) {
        double t = span * i / 239.0;
        std::fprintf(f, "%s%.4f", i ? "," : "", sourceValue(gen, t));
    }
    std::fprintf(f, "]}\n}\n");
    std::fclose(f);
    std::printf("probe=%s  Vmid(DC)=%.6f V  -> %s\n", probe.c_str(), vdc, out.c_str());
    return 0;
}
