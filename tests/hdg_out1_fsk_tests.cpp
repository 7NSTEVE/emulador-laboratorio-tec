#include "instruments/hdg3000b/Out1Fsk.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>

namespace {
using lab::hdg3000b::Out1Fsk;
using lab::hdg3000b::solveOut1FskMna;

void require(bool ok, const char* name) {
    if (!ok) throw std::runtime_error(name);
}

// Independent integration: visit each half-key boundary explicitly, not the
// quotient/remainder used by the drive under test. Short test vectors only.
double phaseAt(double seconds, double fc, const Out1Fsk& f, double phaseDeg) {
    double turns = phaseDeg/360. + f.phaseCarryTurn;
    bool high = f.keyTurn >= .5;
    double start = 0.;
    double edge = ((high ? 1. : .5) - f.keyTurn) / f.rateHz;
    while (start < seconds) {
        const double end = std::min(seconds, edge);
        turns += (end-start) * (high ? f.hopHz : fc);
        start = end;
        high = !high;
        edge += .5/f.rateHz;
    }
    return turns;
}

lab::LabBenchState fixture() {
    auto b = lab::makePresetBench(5);
    b.solverBackend = "mna";
    b.scope.sdiv = .002;
    // Bare 50 ohm test load on OUT1. Unplug actual probes, don't just hide CH1.
    b.scope.probe1 = "off";
    b.dmm.probeR.clear();
    b.dmm.probeB.clear();
    b.gen.wave = "sine";
    b.gen.freq = 1230.;
    b.gen.phaseDeg = 17.;
    b.gen.offset = .4;
    b.gen.vpp = 4.;
    b.gen.load50 = false;
    return b;
}

void verifyLoad(const lab::TransientResult& tr, const lab::GenState& g,
                const Out1Fsk& f, bool withCap) {
    const auto& current = tr.srcTraces.at("GEN_V");
    require(tr.ok && tr.dt>0. && tr.steps>=1200 &&
            current.size()==static_cast<std::size_t>(tr.steps)+1, "invalid capture");
    double capacitor = 0.;
    const double k = g.load50 ? 2. : 1.;
    for (int i=0; i<=tr.steps; ++i) {
        const double turns = phaseAt(i*tr.dt,g.freq,f,g.phaseDeg);
        const double source = k * (g.offset + .5*g.vpp*std::sin(2.*std::numbers::pi*turns));
        double node = source/2.;
        if (withCap) {
            // A 2 uF cap, ESR=5 in parallel with the 50 ohm load sees
            // Vth=source/2, Rth=(50||50)+5. Backward Euler, including step 0.
            const double gain = tr.dt/2.e-6;
            const double ic = (node-capacitor)/(30.+gain);
            capacitor += gain*ic;
            node -= 25.*ic;
        }
        const double expected = (source-node)/50.;
        require(std::abs(current[static_cast<std::size_t>(i)]-expected)<5.e-9,
                "OUT1 current differs from independent loaded circuit");
    }
}

void run() {
    const auto original = fixture();
    const auto plain = lab::solveBench(original);
    const auto off = solveOut1FskMna(original);
    require(plain.ok && off && off->dt==plain.tr.dt &&
            off->srcTraces==plain.tr.srcTraces && off->traces==plain.tr.traces,
            "disabled mode changed legacy bench");

    const Out1Fsk f{true,100.,1875.,0.,0.};
    // Edge vectors not necessarily aligned to the electrical grid.
    require(std::abs(f.cycles(1230.,.005)-6.15)<1.e-12 &&
            std::abs(f.cycles(1230.,.010)-15.525)<1.e-12, "clock boundary");
    require(std::abs((f.cycles(1230.,.005)-f.cycles(1230.,.004999))*1.e6-1230.)<1.e-6 &&
            std::abs((f.cycles(1230.,.005001)-f.cycles(1230.,.005))*1.e6-1875.)<1.e-6,
            "incorrect tones across first edge");
    auto equal=f;
    equal.hopHz=original.gen.freq;
    const auto oneTone=solveOut1FskMna(original,equal);
    require(oneTone && oneTone->dt==plain.tr.dt, "degenerate FSK timing");
    const auto& baseline=plain.tr.srcTraces.at("GEN_V");
    const auto& single=oneTone->srcTraces.at("GEN_V");
    require(baseline.size()==single.size(), "degenerate FSK length");
    for (std::size_t i=0; i<baseline.size(); ++i)
        require(std::abs(single[i]-baseline[i])<5.e-9, "equal tones changed legacy sine");

    const auto tones = solveOut1FskMna(original,f);
    require(tones.has_value(), "missing MNA capture");
    verifyLoad(*tones,original.gen,f,false);
    const auto again = solveOut1FskMna(original,f);
    require(again && again->srcTraces==tones->srcTraces, "clock advanced on read");

    auto matched = original;
    matched.gen.load50 = true;
    matched.gen.vpp = 2.;
    matched.gen.offset = .2;
    const auto same = solveOut1FskMna(matched,f);
    require(same && same->srcTraces.at("GEN_V")==tones->srcTraces.at("GEN_V"),
            "reference conversion changed physical drive");

    auto rc = original;
    lab::BenchComp c;
    c.id = "C_FSK";
    c.kind = "C";
    c.a = "H:4:8"; c.b = "H:4:18";
    c.nominal = c.actual = 2.e-6; c.tolPct = 0.; c.esr = 5.;
    rc.comps.push_back(c);
    const auto dynamic = solveOut1FskMna(rc,f);
    require(dynamic.has_value(), "missing RC capture");
    verifyLoad(*dynamic,rc.gen,f,true);

    auto next = f.reanchored(original.gen.freq,.0063);
    require(next && std::abs(next->phaseCarryTurn-.5875)<1.e-12 &&
            std::abs(next->keyTurn-.63)<1.e-12, "wrong phase at rate change");
    next->rateHz=250.;
    const auto edge = next->reanchored(original.gen.freq,.00148);
    require(edge && edge->keyTurn==0., "rate change reset key period");
    const auto retuned = solveOut1FskMna(original,*next);
    require(retuned.has_value(), "no capture after rate change");
    verifyLoad(*retuned,original.gen,*next,false);

    auto reject=[&](const lab::LabBenchState& b, const Out1Fsk& q, const char* reason) {
        const auto r=solveOut1FskMna(b,q);
        require(!r && r.error()==reason, reason);
    };
    auto invalid=f;
    invalid.rateHz=std::numeric_limits<double>::quiet_NaN();
    reject(original,invalid,"E_FSK_STATE");
    invalid.rateHz=1.e6;
    reject(original,invalid,"E_FSK_RESOLUTION");
    invalid=f; invalid.hopHz=0.;
    reject(original,invalid,"E_FSK_STATE");
    invalid=f; invalid.keyTurn=1.;
    reject(original,invalid,"E_FSK_STATE");
    invalid=f; invalid.phaseCarryTurn=-.001;
    reject(original,invalid,"E_FSK_STATE");
    auto st=original;
    st.gen.on=false; reject(st,f,"E_FSK_OUT1_OFF");
    st=original; st.genPower=false; reject(st,f,"E_FSK_OUT1_OFF");
    st=original; st.gen.wave="noise"; reject(st,f,"E_FSK_WAVE");
    st=original; st.gen.offset=9.; reject(st,f,"E_FSK_STATE");
    st=original; st.solverBackend="ngspice"; reject(st,f,"E_FSK_BACKEND");
    st.solverBackend="crosscheck"; reject(st,f,"E_FSK_BACKEND");
    require(original.gen.phaseDeg==17. && original.gen.offset==.4 && !original.gen.load50,
            "trial mutated input");
}
} // namespace

int main() {
    try { run(); }
    catch (const std::exception& e) {
        std::cerr << "OUT1 FSK: " << e.what() << '\n';
        return 1;
    }
    std::cout << "OUT1 internal sine FSK: loaded MNA, phase, RC and guards OK\n";
    return 0;
}
