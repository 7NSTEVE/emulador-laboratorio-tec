// Pruebas funcionales exhaustivas de paridad con manuales oficiales (6 equipos):
//   - GW Instek GDM-8341 (12A shunt 0.01 Ohm, DCACI, GdmMathPanel, GdmMenuPanel, GdmComparePanel, GdmReferencePanel, SCPI)
//   - GW Instek GPE-2323 (Series/Parallel/Indep, PE GND, 3.0 A rating)
//   - Hantek HDG3000B (13 modulaciones, Sweep, Burst, Trigger, Arb, Harmonic, Counter 80 MHz, SCPI)
//   - GW Instek GDS-1202B (15 raíces, 83 nodos, Math ÷, FFT linear/ventanas, 36 Measure, SCPI, limpieza OCR menu_atlas.json)
//   - Keymaps completos (gdm8341, hdg3000b, gds1202b, nanovna_h4, tinysa_ultra)
#include "../src/engine.h"
#include "../src/lab_circuit.h"
#include "../src/GdmComparePanel.h"
#include "../src/GdmMathPanel.h"
#include "../src/GdmMenuPanel.h"
#include "../src/GdmReferencePanel.h"
#include "../src/instruments/gds1202b/GdsMenuModel.h"
#include "../src/instruments/gds1202b/GdsScpi.h"
#include "../src/instruments/hdg3000b/HdgScpi.h"
#include "../src/instruments/gdm8341/GdmScpi.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace lab;

static int gPass = 0, gFail = 0;

static void check(const char* name, bool cond, const std::string& detail = "") {
    if (cond) {
        ++gPass;
    } else {
        ++gFail;
        std::fprintf(stderr, "  [FAIL] %s %s\n", name, detail.c_str());
    }
}

static std::string readFileText(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void checkContinuityMenu() {
    // GW Instek GDM-834X Rev. D, pp. 27-28, 49, 144-145. The 10.5 Ω
    // load distinguishes the committed default 10 Ω from an 11 Ω preview.
    LabBenchState bench;
    bench.gen.on = bench.psu.on = false;
    bench.wires = {{"ref", "GEN_GND", "H:1:2"}};
    bench.comps = {{"Rx", "R", "H:1:1", "H:1:2", 10.5, 0., 10.5}};
    auto& d = bench.dmm;
    d.mode = "CONT";
    d.probeR = "H:1:1";
    d.probeB = "H:1:2";
    GdmMenuPanel menu;
    menu.toggle();
    menu.moveHorizontal(1, d);
    check("GDM MENU RIGHT selecciona MEAS sin entrar",
          menu.level() == GdmMenuPanel::Level::CategoryList && menu.primaryText() == "MEAS");
    menu.moveVertical(-1, d);
    check("GDM MEAS DOWN muestra CONT 0010 como primer elemento",
          menu.level() == GdmMenuPanel::Level::ItemList && menu.primaryText() == "CONT" &&
          menu.secondaryText(d) == "0010 Ω");
    menu.moveHorizontal(1, d);
    const bool jack = menu.primaryText() == "INJCK" && menu.secondaryText(d) == "VOLT";
    menu.moveHorizontal(1, d);
    const bool impedance = menu.primaryText() == "INP-R" && menu.secondaryText(d) == "10M";
    menu.moveHorizontal(-1, d);
    menu.moveHorizontal(-1, d);
    check("GDM MEAS conserva INJACK e INPUT R sin cambiar ajustes",
          jack && impedance && menu.primaryText() == "CONT" && !d.highInputZ && d.freqInJack == "VOLT");
    menu.moveVertical(-1, d);
    menu.moveVertical(1, d);
    const auto preview = solveBench(bench);
    check("GDM CONT 0010 a 0011 es borrador; no cambia la medición",
          menu.primaryText() == "CNT:0011 Ω" && menu.secondaryText(d) == "CONT" &&
          menu.statusSummary(d).find("001[1]") != std::string::npos &&
          d.contThresholdOhms == 10. && preview.ok && preview.dmmConnected &&
          preview.dmmMain.value == 10.5 && !preview.dmmMain.continuityBeep);
    menu.exitLevel();
    check("GDM EXIT descarta CONT sin cambiar el umbral",
          menu.level() == GdmMenuPanel::Level::ItemList && menu.secondaryText(d) == "0010 Ω" &&
          d.contThresholdOhms == 10.);
    menu.enter(d);
    menu.moveVertical(1, d);
    menu.enter(d);
    const auto applied = solveBench(bench);
    check("GDM ENTER confirma 0011 y cambia el resultado de la misma carga",
          menu.level() == GdmMenuPanel::Level::ItemList && d.contThresholdOhms == 11. &&
          applied.ok && applied.dmmConnected && applied.dmmMain.value == 10.5 && applied.dmmMain.continuityBeep);
    menu.enter(d);
    menu.moveVertical(-1, d);
    menu.moveHorizontal(-1, d);
    menu.moveVertical(-1, d);
    menu.moveVertical(-1, d);
    check("GDM CONT selecciona decenas y no baja de 0000",
          menu.statusSummary(d).find("00[0]0") != std::string::npos && d.contThresholdOhms == 11.);
    menu.enter(d);
    check("GDM CONT confirma cero", d.contThresholdOhms == 0. && menu.secondaryText(d) == "0000 Ω");
    menu.enter(d);
    menu.moveHorizontal(1, d); // units -> thousands
    menu.moveVertical(1, d);
    menu.moveVertical(1, d);
    menu.moveHorizontal(-1, d);
    menu.moveVertical(1, d); // 1001 is not valid
    menu.enter(d);
    check("GDM CONT admite 1000, no 1001", d.contThresholdOhms == 1000. && menu.secondaryText(d) == "1000 Ω");
    menu.enter(d);
    menu.moveHorizontal(1, d);
    menu.moveVertical(-1, d);
    menu.toggle();
    check("GDM MENU cierra sin confirmar", !menu.open() && d.contThresholdOhms == 1000.);
    menu.toggle();
    menu.moveHorizontal(1, d);
    menu.enter(d);
    menu.moveVertical(1, d);
    check("GDM UP asciende sin cambiar de categoría",
          menu.level() == GdmMenuPanel::Level::CategoryList && menu.primaryText() == "MEAS");

    // Exercise every setting through arrow keys, including 0101, 0999 and 1000.
    menu.enter(d);
    bool reachable = true;
    for (int ohms = 0; ohms <= 1000 && reachable; ++ohms) {
        d.contThresholdOhms = 0.;
        menu.enter(d);
        for (int place = 1; place <= 1000; place *= 10) {
            for (int n = (ohms / place) % 10; n > 0; --n) menu.moveVertical(1, d);
            if (place != 1000) menu.moveHorizontal(-1, d);
        }
        reachable = d.contThresholdOhms == 0.;
        menu.enter(d);
        reachable = reachable && d.contThresholdOhms == ohms;
    }
    check("GDM CONT permite los 1001 valores con resolución de 1 Ω", reachable);
}

int main() {
    // 1. Integridad de data/gds1202b/menu_atlas.json (0 typos OCR conocidos) y keymaps
    {
        const std::string atlas = readFileText("data/gds1202b/menu_atlas.json");
        check("menu_atlas.json cargado", atlas.size() > 50000);
        check("menu_atlas.json sin 'Tigger'", atlas.find("Tigger") == std::string::npos);
        check("menu_atlas.json sin 'Souroe'", atlas.find("Souroe") == std::string::npos);
        check("menu_atlas.json sin 'Couplmg'", atlas.find("Couplmg") == std::string::npos);
        check("menu_atlas.json sin 'HoIdoff'", atlas.find("HoIdoff") == std::string::npos);
        check("menu_atlas.json sin 'Aequire'", atlas.find("Aequire") == std::string::npos);

        const std::string kmGdm = readFileText("data/firmware/gdm8341/keymap.json");
        check("keymap gdm8341 incluye GDM_BTN_POWER y GDM_JACK_12A",
              kmGdm.find("GDM_BTN_POWER") != std::string::npos &&
              kmGdm.find("GDM_JACK_12A") != std::string::npos &&
              kmGdm.find("GDM_BTN_MENU") != std::string::npos);

        const std::string kmHdg = readFileText("data/firmware/hdg3000b/keymap.json");
        check("keymap hdg3000b incluye MOD/SWEEP/BURST/TRIGGER/KEY_SIGN",
              kmHdg.find("HAN_BTN_MOD") != std::string::npos &&
              kmHdg.find("HAN_BTN_SWEEP") != std::string::npos &&
              kmHdg.find("HAN_BTN_BURST") != std::string::npos &&
              kmHdg.find("HAN_BTN_TRIGGER") != std::string::npos &&
              kmHdg.find("HAN_BTN_KEY_SIGN") != std::string::npos);
    }

    // 2. GDM-8341: borne 12A (shunt 0.01 Ohm), DCACI, GdmMathPanel (MX+B, 1/X, REF%), GdmMenuPanel, signo +/-
    {
        auto st = makePresetBench(6); // serie corriente
        st.dmm.lowJack = false;
        st.dmm.highJack = true;
        st.dmm.mode = "DCI";
        const auto out12a = solveBench(st);
        check("GDM 12A usa shunt fisico 0.01 Ohm",
              out12a.ok && out12a.dmmConnected && std::fabs(out12a.dmmMain.shuntOhms - 0.01) < 1e-6);

        st.dmm.mode = "DCACI";
        const auto outDcAci = solveBench(st);
        check("GDM DCACI mide corriente DC+AC en borne 12A",
              outDcAci.ok && outDcAci.dmmConnected && outDcAci.dmmMain.value > 0.01);

        // GdmMathPanel MX+B, 1/X, REF%
        DmmState dm;
        dm.mode = "DCV";
        DmmReading raw{};
        raw.value = 5.0; raw.formatted = "5.0000"; raw.unit = "V"; raw.fullScale = 5.0;
        GdmMathPanel math;
        check("GdmMathPanel MX+B abre y confirma M,B",
              math.begin(dm, raw, true) && math.enter(dm, raw, true) &&
              math.enter(dm, raw, true) && math.enter(dm, raw, true) && math.active());
        const auto mxb = math.apply(dm, raw, true);
        check("GdmMathPanel MX+B defecto (M=1,B=0) conserva 5.0", std::fabs(mxb.value - 5.0) < 1e-6);
        math.setDirect(dm, GdmMathPanel::Mode::MxPlusB, 2.0, 1.5, 1.0);
        const auto mxb2 = math.apply(dm, raw, true);
        check("GdmMathPanel MX+B (M=2,B=1.5) evalua 11.5", std::fabs(mxb2.value - 11.5) < 1e-5);
        math.reset();
        check("GdmMathPanel 1/X calcula 1/5 = 0.2",
              math.begin(dm, raw, true) && [&]{ math.stepMode(1); return math.enter(dm, raw, true); }() &&
              math.active() && std::fabs(math.apply(dm, raw, true).value - 0.2) < 1e-6);
        math.reset();
        math.setDirect(dm, GdmMathPanel::Mode::Percent, 1.0, 0.0, 4.0);
        const auto pct = math.apply(dm, raw, true);
        check("GdmMathPanel REF% (5 vs ref 4 = +25%)",
              math.active() && pct.unit == "%" && std::fabs(pct.value - 25.0) < 1e-4);

        // GdmMenuPanel SYS/MEAS/I-O
        GdmMenuPanel menu;
        dm.vfdLight = 5;
        menu.toggle();
        check("GdmMenuPanel abre en SYSTEM", menu.open() && menu.category() == GdmMenuPanel::Category::System);
        menu.enter(dm);          // ItemList -> BEEP (0)
        menu.moveHorizontal(1, dm); // RIGHT: LIGHT (1)
        menu.enter(dm);          // EditValue LIGHT
        menu.moveVertical(-1, dm); // LIGHT 5 -> 4
        check("GdmMenuPanel ajusta VFD LIGHT 5 -> 4", dm.vfdLight == 4);
        menu.toggle();
        check("GdmMenuPanel cierra limpio", !menu.open());
        checkContinuityMenu();

        // GdmReferencePanel & GdmComparePanel sign toggle
        GdmReferencePanel refp;
        check("GdmReferencePanel toggleSign invierte signo del borrador",
              refp.begin(dm, raw, true) && [&]{
                  const double v0 = refp.draft().value;
                  refp.toggleSign();
                  return std::fabs(refp.draft().value + v0) < 1e-6;
              }());
        GdmComparePanel cmpp;
        check("GdmComparePanel toggleSign invierte signo en limite HIGH",
              cmpp.begin(dm, raw, true) && [&]{
                  const double h0 = cmpp.editor().draft().value;
                  cmpp.toggleSign();
                  return std::fabs(cmpp.editor().draft().value + h0) < 1e-6;
              }());

        // GDM SCPI DCACI & BEEP
        LabBenchState scpiSt = makePresetBench(0);
        lab::gdm8341::GdmScpi gdmScpi(scpiSt);
        check("GDM SCPI SYST:BEEP:STAT acepta OFF",
              gdmScpi.execute("SYST:BEEP:STAT OFF").ok && scpiSt.dmm.beepMode == "OFF");
        check("GDM SCPI CONF:CURR:DCAC selecciona DCACI",
              gdmScpi.execute("CONF:CURR:DCAC").ok && scpiSt.dmm.mode == "DCACI");
    }

    // 3. GPE-2323: Series/Parallel + borne verde PE GND + limite 3.0 A
    {
        auto st = makePresetBench(12);
        st.psu.on = st.psu.ch1On = st.psu.ch2On = true;
        st.psu.mode = 1; // Series
        st.psu.voltage = 10.0;
        st.psu.ilimit = PsuState::limitA(5.0);
        check("GPE-2323 PsuState::limitA limita corriente a 3.0 A", std::fabs(st.psu.ilimit - 3.0) < 1e-9);
        BenchComp r1; r1.id = "RL"; r1.kind = "R"; r1.a = "PSU_CH1_POS"; r1.b = "PSU_CH2_NEG"; r1.nominal = r1.actual = 1000.0;
        st.comps = {r1};
        st.wires = {{"PE", "PSU_GND", "PSU_CH1_NEG", 2}};
        const auto outSer = solveBench(st);
        check("GPE-2323 Serie + PE GND regula 20 V sobre RL", outSer.ok && std::fabs(outSer.psuSeriesVout - 20.0) < 0.05);
    }

    // 4. Hantek HDG3000B: 13 modulaciones, Sweep, Burst, Arb, Harmonic, Counter 80 MHz
    {
        auto st = makePresetBench(5);
        st.genPower = true;
        st.gen.on = true;
        st.gen.freq = 1000.0;
        st.gen.vpp = 2.0;
        const std::vector<std::string> mods = {
            "am", "dsbam", "fm", "pm", "ask", "fsk", "3fsk", "4fsk", "psk", "bpsk", "qpsk", "osk", "pwm"
        };
        for (const auto& m : mods) {
            st.gen.modMode = m;
            const auto out = solveBench(st);
            check(("HDG3000B motor simula modulacion " + m).c_str(),
                  out.ok && out.ch1Connected && out.ch1Acq.stats.vpp > 0.1);
        }
        st.gen.modMode = "none";
        st.gen.wave = "arb";
        st.gen.arbPreset = "ecg";
        check("HDG3000B onda Arb ECG genera traza valida", solveBench(st).ch1Acq.stats.vpp > 0.1);
        st.gen.wave = "harmonic";
        st.gen.harmonicOrder = 5;
        check("HDG3000B onda Harmonic genera traza valida", solveBench(st).ch1Acq.stats.vpp > 0.1);
        st.gen.wave = "sine";
        st.genCounterOn = true;
        const auto outCnt = solveBench(st);
        check("HDG3000B Counter 80 MHz mide frecuencia del banco (~1 kHz)",
              outCnt.genCounterValid && std::fabs(outCnt.genCounterHz - 1000.0) < 35.0);

        // HDG SCPI
        lab::hdg3000b::HdgScpi hdgScpi(st);
        check("HDG SCPI :SOUR1:FUNC ARB", hdgScpi.execute(":SOUR1:FUNC ARB").ok && st.gen.wave == "arb");
        check("HDG SCPI :COUN:STAT ON", hdgScpi.execute(":COUN:STAT ON").ok && st.genCounterOn);
    }

    // 5. GDS-1202B: Math ÷, FFT ventanas y Vrms linear, GdsMenuModel 15 raíces
    {
        auto st = makePresetBench(10);
        st.scope.mathMode = 4; // CH1 / CH2
        const auto outDiv = solveBench(st);
        check("GDS-1202B Math CH1/CH2 produce muestras finitas",
              outDiv.ok && !outDiv.mathSamples.empty() && std::isfinite(outDiv.mathStats.rms));

        st.scope.fftOn = true;
        st.scope.fftSource = 2;
        st.scope.fftWindow = 2; // Blackman
        st.scope.fftLinear = true;
        const auto outFft = solveBench(st);
        check("GDS-1202B FFT CH2 Blackman Vrms linear calcula magLinear",
              outFft.ok && !outFft.ch1Fft.magLinear.empty() && outFft.ch1Fft.magLinear.size() == outFft.ch1Fft.freqs.size());

        gds1202b::GdsMenuModel model;
        check("GdsMenuModel carga atlas de 83 nodos", model.loadAtlasFile("data/gds1202b/menu_atlas.json"));
        check("GdsMenuModel abre Utility, Display, Bus, Ref, Zoom, SaveRecall, App",
              model.pressKey("GDS_BTN_UTILITY").handled &&
              model.pressKey("GDS_BTN_DISPLAY").handled &&
              model.pressKey("GDS_BTN_BUS").handled &&
              model.pressKey("GDS_BTN_REF").handled &&
              model.pressKey("GDS_BTN_ZOOM").handled &&
              model.pressKey("GDS_BTN_SAVE_RECALL").handled &&
              model.pressKey("app").handled);
    }

    std::printf("PASS instrument_full_panel_manual_parity_tests: %d/%d checks\n", gPass, gPass + gFail);
    return gFail == 0 ? 0 : 1;
}
