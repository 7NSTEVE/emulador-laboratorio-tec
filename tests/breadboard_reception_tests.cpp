#include "breadboard_session.h"
#include "bench_display_nets.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace {
using namespace lab::breadboard;
using lab::LabBenchState;
int tested = 0, fails = 0;
void expect(bool yes, const std::string& label) {
    ++tested;
    if (!yes) {++fails; std::cerr << "FAIL " << label << "\n";}
}
BuildRequest demo(const std::string& kind = "R") {
    return {{{"R1","R"},{"P2",kind}},
            {{"R1","a","in"},{"R1","b","tap"},{"P2","a","tap"},{"P2","b","out"},
             {"PSU_CH1_POS","terminal","in"},{"PSU_CH1_NEG","terminal","out"}},
            {{"R1",1000.0},{"P2",kind == "R" ? 1000.0 : 1.e-7}},5.0,.1};
}
void reception() {
    LabBenchState empty;
    for (const auto* kind : {"R","C","CP"}) {
        auto request=demo(kind);
        const auto candidate=prepareSchematic(request,empty);
        expect(candidate.status.ok && candidate.bench.has_value(),std::string(kind)+": placement succeeds");
        if (!candidate.bench) continue;
        const auto& board = *candidate.bench;
        expect(board.comps.size()==2 && !board.psu.on && board.psu.ch1On &&
               !board.psu.ch2On && !board.gen.on && !board.gen2.on &&
               board.psu.mode==0 && board.psu.voltage==5. && board.psu.ilimit==.1 &&
               board.wires.size()==2 && board.comps[0].b!=board.comps[1].a &&
               lab::rawNetOfEndpoint(board.comps[0].b)==lab::rawNetOfEndpoint(board.comps[1].a),
               "different contact holes on same tap, supply off");
        expect(empty.comps.empty() && empty.wires.empty() && empty.psu.on,"preview is non-mutating");
        auto blocked=prepareSchematic(request,board);
        expect(!blocked.status.ok && blocked.status.code=="bench_not_empty" && !blocked.bench,"refuse a populated board");
        auto inspect = [&](const LabBenchState& b, ValueCheck mode=ValueCheck::Exact) {
            return verifyBench(request.elements, request.pins, b, request.valuesSI, mode);
        };
        auto mutate = [&](auto mutation, const std::string& why) {
            auto bad=board;
            mutation(bad);
            const auto state=inspect(bad);
            expect(!state.ok && !state.message.empty(), why);
        };
        mutate([](auto& b){b.comps[0].actual *= 1.001;}, "0.1 percent is not a serialization tolerance");
        mutate([](auto& b){b.comps[0].nominal*=1.e-3;}, "nominal units changed");
        mutate([](auto& b){b.comps[0].actual=std::numeric_limits<double>::quiet_NaN();}, "NaN");
        mutate([](auto& b){b.comps[1].actual=0.0;}, "no fallback to nominal");
        mutate([](auto& b){b.comps[1].kind="D";}, "wrong kind");
        mutate([](auto& b){b.comps[1].id="R1";}, "duplicate ID");
        mutate([](auto& b){b.comps[1].c="H:9:10";}, "third terminal");
        mutate([](auto& b){b.comps[1].pinADisconnected=true;}, "lifted pin");
        mutate([](auto& b){b.comps[1].lifted="b";}, "lifted other pin");
        mutate([](auto& b){b.comps[1].failure="burned";}, "damaged piece");
        mutate([](auto& b){b.comps[1].a=b.comps[0].b;}, "same hole");
        mutate([](auto& b){b.wires.pop_back();}, "missing supply return");
        mutate([](auto& b){b.wires[0].b=b.comps[1].a;}, "wrong wire");
        mutate([](auto& b){b.wires[1].id=b.wires[0].id;}, "reused wire ID");
        mutate([](auto& b){b.scope.gnd2="H:0:0";}, "hidden return");
        mutate([](auto& b){b.dmm.probeR="H:0:0";}, "extra meter");
        mutate([](auto& b){b.externalPinVoltages["ARD:D3"]=3.3;}, "extra driver");
        mutate([](auto& b){b.psu.mode=1;}, "series state");
        auto encoded=board;
        encoded.comps[0].nominal=std::nextafter(encoded.comps[0].nominal,0.);
        expect(!inspect(encoded).ok && inspect(encoded,ValueCheck::JsonRoundTrip).ok,"decimal tolerance only after JSON");
        encoded.comps[0].nominal*=1.0000000000001;
        expect(!inspect(encoded,ValueCheck::JsonRoundTrip).ok,"reject 1e-13 relative drift after JSON");
        auto saved=verifySerialization(request,board);
        expect(saved.ok, "actual bench JSON: "+saved.message);

    }
    auto fail = [&](BuildRequest b, const std::string& why) {
        const auto r=prepareSchematic(b,empty);
        expect(!r.status.ok && !r.bench && r.route.assignments.empty() && r.route.jumpers.empty(),why);
    };
    auto d=demo(); d.valuesSI.erase("R1"); fail(d,"missing value");
    d=demo(); d.valuesSI["R1"]=1.e-4; fail(d,"avoid solver resistor clamp");
    d=demo(); d.valuesSI["R1"]=std::numeric_limits<double>::infinity(); fail(d,"infinite resistor");
    d=demo(); d.valuesSI["X"]=1.0; fail(d,"extra value");
    d=demo("CP"); d.valuesSI["P2"]=-1.e-9; fail(d,"negative CP");
    d=demo(); d.volts=33.0; fail(d,"voltage out of range");
    d=demo(); d.limitAmps=0.; fail(d,"avoid current floor");
    d=demo(); d.volts=std::numeric_limits<double>::quiet_NaN(); fail(d,"nonfinite source");
    d=demo(); d.pins[0].net="out"; fail(d,"unconnected source");
    d=demo("CP"); std::swap(d.pins[2].net,d.pins[3].net); fail(d,"polarized reversal");
}

void contacts() {
    // The board's contact function must induce the same PARTITION for all
    // 1,260 body holes, 504 power-rail holes and two physical CH1 terminals.
    // Merely comparing a node count cannot detect crossed or merged clips.
    std::map<std::string,std::string> nativeToExpected, expectedToNative;
    std::size_t contactsChecked=0;
    auto add=[&](const std::string& hole) {
        const auto expected=verify_detail::contact(hole);
        const auto native=lab::rawNetOfEndpoint(hole);
        const auto a=expectedToNative.try_emplace(expected,native);
        const auto b=nativeToExpected.try_emplace(native,expected);
        expect(!native.empty() && !expected.empty() && a.first->second==native && b.first->second==expected,
               "contact mismatch: "+hole+" -> "+native+" / "+expected);
        ++contactsChecked;
    };
    for(int row=0;row<63;++row) {
        for(int c=0;c<20;++c) add("H:"+std::to_string(c)+":"+std::to_string(row));
        for(int c=0;c<8;++c) add("RAIL:"+std::to_string(c)+":"+std::to_string(row));
    }
    add("PSU_CH1_POS");
    add("PSU_CH1_NEG");
    expect(contactsChecked==1766 && nativeToExpected.size()==278 && expectedToNative.size()==278,
           "four strips per row, three segments per rail and separate CH1 terminals");
}
// All perfect matchings on ten terminals: five wires, five degree-two nets.
// Counts never reveal a crossed lead, a bypass or a closed floating loop.
// Neither the oracle nor fixture construction calls the planner or verifier.
void equalDegreeRewires() {
    using Mate = std::array<int,10>;
    // CH1+/-, R1.a/b, R2.a/b, R3.a/b, C1.a/b (polarized, positive a).
    const Mate base{2,9,0,4,3,6,5,8,7,1};
    const auto requestOf=[](const Mate& mate) {
        BuildRequest r{{{"R1","R"},{"R2","R"},{"R3","R"},{"C1","CP"}},
            {{"PSU_CH1_POS","terminal",{}},{"PSU_CH1_NEG","terminal",{}},
             {"R1","a",{}},{"R1","b",{}},{"R2","a",{}},{"R2","b",{}},
             {"R3","a",{}},{"R3","b",{}},{"C1","a",{}},{"C1","b",{}}},
            {{"R1",1000.},{"R2",1000.},{"R3",1000.},{"C1",1.e-7}},5.,.1};
        int next=0;
        for (int i=0; i<10; ++i) {
            if (i==0) r.pins[i].net=mate[0]==1 ? "0" : "V+";
            else if (i==1) r.pins[i].net="0";
            else if (mate[i]<0 || mate[i]>i) r.pins[i].net="N"+std::to_string(++next);
            else r.pins[i].net=r.pins[mate[i]].net;
        }
        return r;
    };
    // This equal-degree family cannot have branches. A supported path must
    // visit all four two-lead devices, with CP.b connected to CH1- last.
    const auto admitted=[](const Mate& mate) {
        if (mate[1]!=9 || std::find(mate.begin(),mate.end(),-1)!=mate.end()) return false;
        int lead=0;
        for (int k=0; k<4; ++k) {
            if (mate[lead]<2) return false;
            lead=mate[lead]^1;
        }
        return mate[lead]==1;
    };
    const auto blank=lab::makePresetBench(12);
    const auto before=lab::benchStateToJson(blank);
    const auto seed=requestOf(base);
    const auto denied=[](const BuildCandidate& b) {
        return !b.status.ok && !b.status.message.empty() && !b.bench &&
               !b.route.ok && b.route.assignments.empty() && b.route.jumpers.empty();
    };
    const auto stale=[&](const BuildCandidate& b) {
        return denied(b) && b.status.code=="stale_preview";
    };
    int accepted=0, equivalent=0, crossed=0;
    std::set<Mate> seen;
    const auto trial=[&](const Mate& mate) {
        const auto r=requestOf(mate);
        const bool eligible=admitted(mate);
        std::string tag="equal-degree";
        for (int n:mate) tag+=" "+std::to_string(n);
        expect(seen.insert(mate).second,tag+" duplicate case");
        SchematicSession session;
        if (mate!=base) {
            expect(session.preview(seed,blank,17,"old").status.ok,tag+" prepare control");
            expect(stale(session.consume(r,blank,17,"old")),tag+" previous ticket rejected on edit");
            expect(stale(session.consume(seed,blank,17,"old")),tag+" undo cannot revive ticket");
        }
        auto p=session.preview(r,blank,17,"new");
        auto c=session.consume(r,blank,17,"new");
        expect(stale(session.consume(r,blank,17,"new")),tag+" cannot repeat transaction");
        expect(before==lab::benchStateToJson(blank),tag+" original bench must not change");
        if (!eligible) {
            expect(denied(p) && stale(c),tag+" failed preview must expose no partial board");
            return;
        }
        const bool complete=p.status.ok && p.route.ok && p.bench && c.status.ok && c.route.ok &&
                            c.bench && p.route==c.route && !c.bench->psu.on &&
                            lab::benchStateToJson(*p.bench)==lab::benchStateToJson(*c.bench);
        expect(complete,tag+" preview and consumption agree, outputs off: "+p.status.message);
        if (!complete) return;
        ++accepted;
        // Identify actual metal by pin ID, never by insertion or component order.
        auto& b=*c.bench;
        std::map<std::pair<std::string,std::string>,std::string*> contacts;
        for (auto& part:b.comps) {
            contacts[{part.id,"a"}]=&part.a;
            contacts[{part.id,"b"}]=&part.b;
        }
        for (auto& w:b.wires) contacts[{w.a,"terminal"}]=&w.b;
        std::array<std::string*,10> hole{};
        bool exact=contacts.size()==10 && b.comps.size()==4 && b.wires.size()==2;
        for (int i=0; i<10; ++i) {
            const auto it=contacts.find({r.pins[i].id,r.pins[i].pin});
            if (it==contacts.end() || !it->second->starts_with("H:")) exact=false;
            else hole[i]=it->second;
        }
        expect(exact,tag+" all ten contacts present");
        if (!exact) return;
        for (int i=0; i<10; ++i) for (int j=0; j<i; ++j) {
            const auto info=tag+" swap "+std::to_string(i)+"/"+std::to_string(j);
            const bool same=mate[i]==j;
            expect((lab::rawNetOfEndpoint(*hole[i])==lab::rawNetOfEndpoint(*hole[j]))==same,
                   info+" native copper before swap");
            // Exchange rather than overwrite: keep all ten occupied holes unique.
            std::swap(*hole[i],*hole[j]);
            const auto checked=verifyBench(r.elements,r.pins,b,r.valuesSI);
            std::swap(*hole[i],*hole[j]);
            expect(checked.ok==same && (same || checked.code=="short"),info+" partition changed");
            if (checked.ok) ++equivalent; else ++crossed;
        }
        expect(lab::benchStateToJson(b)==lab::benchStateToJson(*p.bench),tag+" swaps fully reverted");
    };
    Mate mate{};
    mate.fill(-1);
    const auto enumerate=[&](const auto& self)->void {
        int i=0;
        while (i<10 && mate[i]!=-1) ++i;
        if (i==10) {trial(mate); return;}
        for (int j=i+1; j<10; ++j) if (mate[j]==-1) {
            mate[i]=j; mate[j]=i;
            self(self);
            mate[i]=mate[j]=-1;
        }
    };
    enumerate(enumerate);
    expect(seen.size()==945,"9!! complete matchings on ten terminals");
    for (int i=0; i<10; ++i) if (base[i]>i) {
        auto open=base;
        open[i]=open[base[i]]=-1;
        trial(open);
    }
    expect(seen.size()==950 && accepted==48,"five opens plus 945 complete; 3! x 2^3 valid");
    expect(equivalent==240 && crossed==1920,"5 same-net and 40 cross-net exchanges per valid chain");
}

void transactions() {
    auto request = demo();
    LabBenchState empty;
    SchematicSession session;
    int undoDepth = 0;
    auto commit = [&](const BuildRequest& req, const std::string& token, std::uint64_t revision) {
        auto staged = session.consume(req,empty,revision,token);
        if (staged.status.ok && staged.bench) {
            ++undoDepth;
            empty = std::move(*staged.bench);
        } else expect(staged.route.jumpers.empty() && staged.route.assignments.empty() && !staged.bench,
                      "rejection never yields a usable prefix");
        return staged.status.code;
    };
    auto preview = [&]() {
        auto answer=session.preview(request,empty,41,"next-ticket");
        expect(answer.status.ok && answer.bench.has_value() && answer.route.ok &&
               emptyForSchematic(empty) && undoDepth == 0,"preview does not modify the bench or history");
    };
    expect(commit(request,"",41)=="stale_preview","apply without preview");
    preview();
    expect(commit(request,"wrong",41)=="stale_preview","wrong ticket");
    expect(commit(request,"next-ticket",41)=="stale_preview","failed attempt burns ticket");
    preview();
    expect(commit(request,"next-ticket",42)=="stale_preview","changed/undone bench");
    preview();
    auto changed=request; changed.valuesSI["R1"]=std::nextafter(1000.,0.);
    expect(commit(changed,"next-ticket",41)=="stale_preview","even a one-ulp part edit needs preview");
    preview();
    changed=request; changed.volts=6.;
    expect(commit(changed,"next-ticket",41)=="stale_preview","volts changed");
    preview();
    changed=request; changed.limitAmps=.5;
    expect(commit(changed,"next-ticket",41)=="stale_preview","amperes changed");
    preview();
    changed=request; changed.pins[1].net=changed.pins[2].net="renamed";
    expect(commit(changed,"next-ticket",41)=="stale_preview","netlist changed even if equivalent");
    preview();
    changed=request; changed.elements[1].kind="C";
    expect(commit(changed,"next-ticket",41)=="stale_preview","kind changed");
    preview();
    empty.scope.gnd1="H:0:0";
    expect(commit(request,"next-ticket",41)=="bench_not_empty","reject hidden probe even if revision was missed");
    empty.scope.gnd1.clear();
    preview();
    session.invalidate();
    expect(commit(request,"next-ticket",41)=="stale_preview","explicit invalidation");
    preview();
    changed=request; changed.pins.clear();
    expect(!session.preview(changed,empty,41,"bad").status.ok &&
           commit(request,"next-ticket",41)=="stale_preview","failed preview replaces prior preview");
    preview();
    expect(session.preview(request,empty,41,"fresh").status.ok &&
           commit(request,"next-ticket",41)=="stale_preview","new preview replaces old ticket");
    preview();
    expect(commit(request,"next-ticket",41)=="ok" && undoDepth==1 &&
           !empty.psu.on && empty.comps.size()==2 && empty.wires.size()==2,"one complete unpowered commit");
    expect(commit(request,"next-ticket",41)=="bench_not_empty" && undoDepth==1,"double-click does not duplicate");
    empty={};
    expect(commit(request,"next-ticket",41)=="stale_preview" && undoDepth==1,"even after a restore the token is dead");
}

// Reference wired by hand, on the second bank, without the router or its
// assignments. The two legs at the tap occupy distinct contacts on row 43.
// This is a comparison of two wirings under the same solver, not a test of
// how the solver labels its first time sample.
void manualParity() {
    std::size_t cases = 0, samples = 0;
    double worstV = 0., worstI = 0.;
    auto compare = [&](const std::string& kind, int mask, double first, double second,
                       double volts, double amps) {
        const bool reverseTop = (mask & 1) != 0;
        const bool reverseBottom = (mask & 2) != 0;
        const auto label = kind + " orientation " + std::to_string(mask);
        BuildRequest request{
            {{"A9",kind},{"Z7","R"}},
            {{"PSU_CH1_NEG","terminal","return"},{"A9","a",reverseBottom?"return":"tap"},
             {"Z7","b",reverseTop?"hot":"tap"},{"PSU_CH1_POS","terminal","hot"},
             {"A9","b",reverseBottom?"tap":"return"},{"Z7","a",reverseTop?"tap":"hot"}},
            {{"Z7",first},{"A9",second}},volts,amps};
        const auto blank = lab::makePresetBench(12);
        SchematicSession session;
        const auto preview = session.preview(request,blank,7,"approved");
        const auto proposal = session.consume(request,blank,7,"approved");
        expect(preview.status.ok && preview.bench.has_value() && proposal.status.ok && proposal.bench.has_value(),
               label+" staged and consumed");
        if (!preview.bench || !proposal.bench) return;
        auto restored = lab::parseBenchStateJson(lab::benchStateToJson(*proposal.bench));
        expect(restored.has_value() && !restored->psu.on,label+" recovered unpowered");
        if (!restored) return;
        auto reference = lab::makePresetBench(12);
        reference.psu.voltage=volts;
        reference.psu.ilimit=amps;
        reference.psu.mode=0;
        reference.psu.ch1On=true;
        reference.psu.ch2On=false;
        reference.psu.on=false;
        reference.psu.rippleVrms=0.;
        reference.gen.on=reference.gen2.on=false;
        lab::BenchComp top, bottom;
        top.id=top.tag="Z7";
        top.kind="R";
        top.a="H:14:49";
        top.b="H:14:43";
        top.nominal=top.actual=first;
        top.tolPct=0.;
        bottom.id=bottom.tag="A9";
        bottom.kind=kind;
        bottom.a="H:10:43";
        bottom.b="H:10:37";
        bottom.nominal=bottom.actual=second;
        bottom.tolPct=0.;
        if (kind=="C") bottom.esr=2.;
        if (kind=="CP") bottom.esr=.2;
        if (reverseTop) std::swap(top.a,top.b);
        if (reverseBottom) std::swap(bottom.a,bottom.b);
        reference.comps={top,bottom};
        reference.wires={{"P","PSU_CH1_POS","H:10:49",0},{"N","PSU_CH1_NEG","H:14:37",1}};
        expect(verifyBench(request.elements, request.pins, reference, request.valuesSI).ok,
               label+" independently wired second bank");
        const auto getTap = [&](const LabBenchState& b) {
            const auto r=std::find_if(b.comps.begin(),b.comps.end(),
                                     [](const auto& c){ return c.id=="Z7"; });
            if (r==b.comps.end()) return std::string{};
            return lab::rawNetOfEndpoint(reverseTop?r->a:r->b);
        };
        const auto tapA=getTap(*restored), tapB=getTap(reference);
        expect(!tapA.empty() && !tapB.empty() && tapA!=tapB,label+" physically different strips");
        for (auto* b : {&*restored, &reference}) {
            b->psu.on=true;
            b->solverBackend="mna";
            b->scope.sdiv=kind=="CP"?.1:.0001;
        }
        const auto a=lab::solveBench(*restored);
        const auto b=lab::solveBench(reference);
        const auto usable=[](const auto& result,const auto& tap){
            return result.ok && result.dc.ok && result.tr.ok && !result.dmmConnected &&
                   !result.sharedGround && result.tr.traces.contains(tap) &&
                   result.tr.traces.contains("0") && result.tr.srcTraces.contains("PSU_CH1_V");
        };
        const bool solved=usable(a,tapA) && usable(b,tapB);
        expect(solved,label+" MNA outputs and tap");
        if (!solved) return;
        const auto& va=a.tr.traces.at(tapA);
        const auto& vb=b.tr.traces.at(tapB);
        const auto& ra=a.tr.traces.at("0");
        const auto& rb=b.tr.traces.at("0");
        const auto& ia=a.tr.srcTraces.at("PSU_CH1_V");
        const auto& ib=b.tr.srcTraces.at("PSU_CH1_V");
        const auto n=va.size();
        const bool sameGrid=n>1 && a.tr.dt>0. && a.tr.dt==b.tr.dt && a.tr.tEnd==b.tr.tEnd &&
            n==vb.size() && n==ra.size() && n==rb.size() && n==ia.size() && n==ib.size();
        expect(sameGrid,label+" matched time grids");
        if (!sameGrid) return;
        expect(a.psuCC==b.psuCC && std::abs(a.psuVout-b.psuVout)<1.e-6 &&
               std::abs(a.psuIout-b.psuIout)<1.e-9,label+" output mode and DC reading");
        bool equal=true;
        for (std::size_t i=0;i<n;++i) {
            const double dv=std::abs((va[i]-ra[i])-(vb[i]-rb[i]));
            const double di=std::abs(ia[i]-ib[i]);
            equal &= dv < 1.e-6 && di < 1.e-9;
            worstV=std::max(worstV,dv);
            worstI=std::max(worstI,di);
        }
        expect(equal,label+" voltage across lower branch and signed source current at every step");
        expect(!proposal.bench->psu.on && !preview.bench->psu.on,label+" committed copies stay off");
        ++cases;
        samples+=n;
    };
    for(int mask=0;mask<4;++mask) {
        compare("R",mask,2200.,3300.,9.,.1);
        compare("C",mask,1000.,1.e-7,5.,.1);
        if(mask<2) compare("CP",mask,1000.,1.e-4,5.,.1);
    }
    compare("R",0,1000.,1000.,5.,.1);
    compare("R",0,100.,100.,5.,.01);
    compare("R",3,1000.,1000.,0.,.1);
    expect(cases==13,"manual parity: every requested circuit compared");
    std::cout<<"Manual vs automatic: "<<cases<<" circuits, "<<samples<<" sample pairs, max dV="
             <<worstV<<" V, max dI="<<worstI<<" A\n";
}

// Exercise the same preview ticket and native decoder used by Apply in 3D.
// The oracle is computed from the hand-specified stage widths and resistor
// values, never from the generated hole numbers or solver topology.
void branchedElectrical() {
    const auto blank = lab::makePresetBench(12);
    const auto original = lab::benchStateToJson(blank);
    int cases = 0, currents = 0;
    double worstV = 0., worstI = 0.;
    for (const std::string pattern : {"1","2","12","21","121","212","1111",
                                      "21212","212121212","1212121212","2121212121"}) {
        for (bool flip : {false,true}) {
            const auto label = pattern + (flip ? "/reversed" : "/forward");
            BuildRequest r{{},{{"PSU_CH1_POS","terminal","N0"},
                                {"PSU_CH1_NEG","terminal","N"+std::to_string(pattern.size())}},
                           {},5.0,.1};
            double total = 0.;
            std::map<std::string,double> signedDrop;
            for (std::size_t i = 0; i < pattern.size(); ++i) {
                const auto left = "N"+std::to_string(i), right = "N"+std::to_string(i+1);
                const double first = 1000.+100.*i, second = 2200.+100.*i;
                const double equivalent = pattern[i]=='1' ? first : first*second/(first+second);
                total += equivalent;
                for (int k = 0; k < pattern[i]-'0'; ++k) {
                    const auto id = "R"+std::to_string(2*i+k+1);
                    const bool reversed = flip != (k==1);
                    r.elements.push_back({id,"R"});
                    r.pins.push_back({id,"a",reversed ? right : left});
                    r.pins.push_back({id,"b",reversed ? left : right});
                    r.valuesSI[id] = k==0 ? first : second;
                    signedDrop[id] = reversed ? -equivalent : equivalent;
                }
            }
            std::reverse(r.elements.begin(),r.elements.end());
            std::reverse(r.pins.begin(),r.pins.end());
            SchematicSession session;
            const auto preview = session.preview(r,blank,42,"path");
            const auto applied = session.consume(r,blank,42,"path");
            expect(preview.status.ok && applied.status.ok && preview.bench && applied.bench &&
                   !preview.bench->psu.on && !applied.bench->psu.on && preview.route==applied.route &&
                   !session.consume(r,blank,42,"path").bench,label+" preview and single-use apply");
            if (!applied.bench) continue;
            auto copy = lab::parseBenchStateJson(lab::benchStateToJson(*applied.bench));
            expect(copy && !copy->psu.on && verifyBench(r.elements,r.pins,*copy,r.valuesSI).ok,
                   label+" physical partition survived JSON round trip");
            if (!copy) continue;
            auto broken = *copy;
            broken.comps.front().a = "H:15:0";
            expect(!verifyBench(r.elements,r.pins,broken,r.valuesSI).ok,label+" open branch detected");
            copy->solverBackend = "mna";
            copy->psu.on = true;
            const auto solved = lab::solveBench(*copy);
            const double amps = r.volts / (total + .05);
            expect(solved.ok && solved.dc.ok && !solved.psuCC &&
                   solved.compDiags.size()==r.elements.size() &&
                   std::abs(solved.psuIout-amps)<1.e-8 && std::abs(solved.psuVout-total*amps)<1.e-5,
                   label+" analytical input load including source resistance");
            for (const auto& [id,signedOhms] : signedDrop) {
                const auto d = std::find_if(solved.compDiags.begin(),solved.compDiags.end(),
                                             [&](const auto& branch){return branch.id==id;});
                if (d==solved.compDiags.end()) { expect(false,label+" missing "+id); continue; }
                const double dv = std::abs(d->voltageV-amps*signedOhms);
                const double di = std::abs(d->currentA-amps*signedOhms/r.valuesSI.at(id));
                worstV = std::max(worstV,dv);
                worstI = std::max(worstI,di);
                expect(!d->openBranch && dv<1.e-5 && di<1.e-8,label+" signed V and I of "+id);
                ++currents;
            }
            ++cases;
        }
    }
    expect(cases==22 && original==lab::benchStateToJson(blank),"all paths solved, live board unchanged");
    std::cout<<"Staged MNA: "<<cases<<" circuits, "<<currents<<" signed branch pairs, max dV="
             <<worstV<<" V, max dI="<<worstI<<" A\n";
}

void nonpolarHighPassReception() {
    constexpr double volts=5., limit=.1, resistance=1000., farads=100.e-9;
    constexpr double capEsr=2., gpeResistance=.05, scopeDiv=100.e-6;
    const BuildRequest r{
        {{"R9","R"},{"C8","C"}},
        {{"PSU_CH1_NEG","terminal","return"},{"R9","a","return"},{"R9","b","tap"},
         {"C8","a","tap"},{"C8","b","signal"},{"PSU_CH1_POS","terminal","signal"}},
        {{"R9",resistance},{"C8",farads}},volts,limit};
    const auto blank=lab::makePresetBench(12);
    const auto original=lab::benchStateToJson(blank);
    SchematicSession session;
    const auto preview=session.preview(r,blank,42,"high-pass");
    const auto applied=session.consume(r,blank,42,"high-pass");
    const auto replay=session.consume(r,blank,42,"high-pass");
    const bool accepted=preview.status.ok && applied.status.ok && preview.bench && applied.bench &&
        !preview.bench->psu.on && !applied.bench->psu.on && preview.route==applied.route &&
        !replay.bench && replay.status.code=="stale_preview" && lab::benchStateToJson(blank)==original;
    expect(accepted,"high-pass: previews and consumes once, leaves the live board untouched and CH1 off");
    if (!accepted) return;

    auto placed=lab::parseBenchStateJson(lab::benchStateToJson(*applied.bench));
    if (!placed) { expect(false,"high-pass: saved bank does not reload"); return; }

    // Hand-wire the same C-R network on other clips, without the planner.
    auto manual=blank;
    manual.psu.mode=0; manual.psu.on=false; manual.psu.ch1On=true; manual.psu.ch2On=false;
    manual.psu.voltage=volts; manual.psu.ilimit=limit; manual.psu.rippleVrms=0.;
    manual.gen.on=manual.gen2.on=false;
    lab::BenchComp cap, res;
    cap.id=cap.tag="C8"; cap.kind="C"; cap.a="H:14:43"; cap.b="H:14:49";
    cap.nominal=cap.actual=farads; cap.tolPct=0.; cap.esr=capEsr;
    res.id=res.tag="R9"; res.kind="R"; res.a="H:10:37"; res.b="H:10:43";
    res.nominal=res.actual=resistance; res.tolPct=0.;
    manual.comps={cap,res};
    manual.wires={{"P","PSU_CH1_POS","H:10:49",0},{"N","PSU_CH1_NEG","H:14:37",1}};
    const auto resistor=[](const LabBenchState& b){
        return std::find_if(b.comps.begin(),b.comps.end(),[](const auto& p){return p.id=="R9";});
    };
    const auto placedResistor=resistor(*placed);
    const auto where=resistor(manual);
    const bool exact=!placed->psu.on && placedResistor!=placed->comps.end() && where!=manual.comps.end() &&
        verifyBench(r.elements,r.pins,*placed,r.valuesSI,ValueCheck::JsonRoundTrip).ok &&
        verifyBench(r.elements,r.pins,manual,r.valuesSI).ok;
    expect(exact,"high-pass: same three electrical classes, all physical pins (including return) after reload");
    if (!exact) return;
    const auto tapA=lab::rawNetOfEndpoint(placedResistor->b), tapB=lab::rawNetOfEndpoint(where->b);
    expect(!tapA.empty() && !tapB.empty() && tapA!=tapB,"high-pass: manual and automatic use physically distinct strips");
    auto fault=*placed;
    auto raised=std::find_if(fault.comps.begin(),fault.comps.end(),[](const auto& p){return p.id=="R9";});
    raised->pinBDisconnected=true;
    expect(!verifyBench(r.elements,r.pins,fault,r.valuesSI).ok,"high-pass: lifted tap cannot pass reception");

    for (auto* b : {&*placed,&manual}) {
        b->psu.on=true; b->solverBackend="mna"; b->scope.sdiv=scopeDiv;
    }
    const auto a=lab::solveBench(*placed), b=lab::solveBench(manual);
    const auto ready=[](const auto& result,const std::string& tap) {
        return result.ok && result.dc.ok && result.tr.ok && !result.psuCC && !result.dmmConnected &&
            result.tr.traces.contains(tap) && result.tr.srcTraces.contains("PSU_CH1_V");
    };
    const bool valid=ready(a,tapA) && ready(b,tapB);
    expect(valid,"high-pass: MNA has resistor voltage and source current in both wirings");
    if (!valid) return;
    const auto& va=a.tr.traces.at(tapA); const auto& vb=b.tr.traces.at(tapB);
    const auto& ia=a.tr.srcTraces.at("PSU_CH1_V"); const auto& ib=b.tr.srcTraces.at("PSU_CH1_V");
    const auto samples=va.size();
    const bool grid=samples==1201 && samples==vb.size() && samples==ia.size() && samples==ib.size() &&
        a.tr.dt==b.tr.dt && std::abs(a.tr.tEnd-10.*scopeDiv)<1.e-12 && a.tr.dt>0.;
    expect(grid,"high-pass: same 1201-sample step-response time grid");
    if (!grid) return;
    expect(std::abs(a.dc.V(tapA))<1.e-6 && std::abs(b.dc.V(tapB))<1.e-6 &&
        std::abs(a.psuIout)<1.e-8 && std::abs(b.psuIout)<1.e-8,"high-pass: no sustained DC across R");

    // For a 0-to-5 V step into an uncharged C, tau=(R+ESR+RGPE)*C.
    // Backward Euler advances once even at recorder index zero.
    constexpr double seriesR=resistance+capEsr+gpeResistance;
    const double ratio=1./(1.+a.tr.dt/(seriesR*farads));
    double expectedI=volts/seriesR;
    bool match=true;
    double worstV=0., worstI=0.;
    for (std::size_t i=0; i<samples; ++i) {
        expectedI*=ratio;
        const auto expectedV=resistance*expectedI; // tap minus CH1 return
        const auto dv=std::max(std::abs(va[i]-expectedV),std::abs(vb[i]-expectedV));
        const auto di=std::max(std::abs(ia[i]-expectedI),std::abs(ib[i]-expectedI));
        worstV=std::max(worstV,dv); worstI=std::max(worstI,di);
        match &= std::isfinite(va[i]) && std::isfinite(vb[i]) && std::isfinite(ia[i]) &&
            std::isfinite(ib[i]) && dv<5.e-6 && di<2.e-8 &&
            std::abs(va[i]-vb[i])<1.e-6 && std::abs(ia[i]-ib[i])<1.e-9;
    }
    expect(match,"high-pass: all 1201 voltages and source currents match hand wiring and the numerical step oracle");
    std::cout<<"High-pass RC: "<<samples<<" sample pairs, max dV="<<worstV<<" V, max dI="<<worstI<<" A\n";
}

void twoStageRcReception() {
    constexpr double volts=5., limit=.1, r1=1000., r2=2200.;
    constexpr double cx=100.e-9, cy=47.e-9, esr=2., rgpe=.05, sdiv=300.e-6;
    const BuildRequest request{
        {{"R2","R"},{"CY","C"},{"R1","R"},{"CX","C"}},
        {{"PSU_CH1_POS","terminal","input"},{"PSU_CH1_NEG","terminal","return"},
         {"R1","a","input"},{"R1","b","tapX"},{"R2","a","tapX"},{"R2","b","tapY"},
         {"CX","a","return"},{"CX","b","tapX"},{"CY","a","tapY"},{"CY","b","return"}},
        {{"R1",r1},{"R2",r2},{"CX",cx},{"CY",cy}},volts,limit};
    const auto blank=lab::makePresetBench(12);
    const auto original=lab::benchStateToJson(blank);
    SchematicSession session;
    const auto preview=session.preview(request,blank,51,"ladder");
    const auto applied=session.consume(request,blank,51,"ladder");
    const auto replay=session.consume(request,blank,51,"ladder");
    const bool ready=preview.status.ok && applied.status.ok && preview.bench && applied.bench &&
        !preview.bench->psu.on && !applied.bench->psu.on && preview.route==applied.route &&
        replay.status.code=="stale_preview" && !replay.bench && lab::benchStateToJson(blank)==original;
    expect(ready,"two-stage RC: preview and apply exactly once, leave CH1 off");
    if (!ready) return;

    auto placed=lab::parseBenchStateJson(lab::benchStateToJson(*applied.bench));
    expect(placed && !placed->psu.on && verifyBench(request.elements,request.pins,*placed,
           request.valuesSI,ValueCheck::JsonRoundTrip).ok,"two-stage RC: exact pin partition after reload");
    if (!placed || placed->wires.size()!=3 || placed->comps.size()!=4) return;
    auto removed=*placed;
    removed.wires.pop_back(); // the blue jumper joins the two physical clips of X
    expect(!verifyBench(request.elements,request.pins,removed,request.valuesSI).ok,
           "two-stage RC: broken jumper opens X, not the common return");

    auto manual=blank; // independently wired in the other board bank
    manual.psu.mode=0; manual.psu.on=false; manual.psu.ch1On=true; manual.psu.ch2On=false;
    manual.psu.voltage=volts; manual.psu.ilimit=limit; manual.psu.rippleVrms=0.;
    manual.gen.on=manual.gen2.on=false;
    const auto part=[](const char* id,const char* kind,const char* a,const char* b,double v) {
        lab::BenchComp c;
        c.id=c.tag=id; c.kind=kind; c.a=a; c.b=b; c.actual=c.nominal=v; c.tolPct=0.;
        if (c.kind=="C") c.esr=2.;
        return c;
    };
    manual.comps={part("R1","R","H:14:49","H:14:43",r1),part("R2","R","H:14:25","H:14:31",r2),
                  part("CX","C","H:10:37","H:10:43",cx),part("CY","C","H:12:31","H:12:37",cy)};
    manual.wires={{"W1","PSU_CH1_POS","H:10:49",0},{"W2","PSU_CH1_NEG","H:14:37",1},
                  {"W3","H:12:43","H:10:25",4}};
    const bool reference=verifyBench(request.elements,request.pins,manual,request.valuesSI).ok;
    expect(reference,"two-stage RC: independent hand wiring has the same declared classes");
    if (!reference) return;
    const auto taps=[](const LabBenchState& source) {
        const lab::BoardNets nets(source);
        std::array<std::string,2> result;
        for (const auto& c:source.comps) {
            if (c.id=="CX") result[0]=nets.node(c.b);
            if (c.id=="CY") result[1]=nets.node(c.a);
        }
        return result;
    };
    const auto aa=taps(*placed), bb=taps(manual);
    for (auto* board : {&*placed,&manual}) {
        board->psu.on=true; board->solverBackend="mna"; board->scope.sdiv=sdiv;
    }
    const auto a=lab::solveBench(*placed), b=lab::solveBench(manual);
    const auto traceReady=[](const auto& data,const auto& pins) {
        return !pins[0].empty() && !pins[1].empty() && pins[0]!="0" && pins[1]!="0" &&
            pins[0]!=pins[1] && data.ok && data.dc.ok && data.tr.ok && !data.psuCC &&
            data.tr.traces.contains(pins[0]) && data.tr.traces.contains(pins[1]) &&
            data.tr.srcTraces.contains("PSU_CH1_V");
    };
    const bool usable=traceReady(a,aa) && traceReady(b,bb) && aa[0]!=bb[0] && aa[1]!=bb[1];
    expect(usable,"two-stage RC: two simultaneous distinct physical taps in both banks");
    if (!usable) return;
    const auto& ax=a.tr.traces.at(aa[0]); const auto& ay=a.tr.traces.at(aa[1]);
    const auto& bx=b.tr.traces.at(bb[0]); const auto& by=b.tr.traces.at(bb[1]);
    const auto& ai=a.tr.srcTraces.at("PSU_CH1_V"); const auto& bi=b.tr.srcTraces.at("PSU_CH1_V");
    const bool grid=ax.size()==1201 && ax.size()==ay.size() && ax.size()==bx.size() &&
        ax.size()==by.size() && ax.size()==ai.size() && ax.size()==bi.size() &&
        a.tr.dt==b.tr.dt && a.tr.dt>0. && std::abs(a.tr.tEnd-10.*sdiv)<1.e-12;
    expect(grid,"two-stage RC: both nodes share a physical time base");
    if (!grid) return;

    // Independent two-node KCL. Replace each capacitor by its previous
    // internal voltage plus the BE companion resistance dt/C and its ESR.
    const double dt=a.tr.dt, gx=1./(esr+dt/cx), gy=1./(esr+dt/cy);
    constexpr double gIn=1./(r1+rgpe), gMid=1./r2;
    const double xx=gIn+gMid+gx, yy=gMid+gy, det=xx*yy-gMid*gMid;
    double ux=0., uy=0., worst=0.;
    bool matches=true;
    for (std::size_t i=0; i<ax.size(); ++i) {
        const double kx=gIn*volts+gx*ux, ky=gy*uy;
        const double x=(yy*kx+gMid*ky)/det, y=(gMid*kx+xx*ky)/det;
        ux+=dt*gx*(x-ux)/cx;
        uy+=dt*gy*(y-uy)/cy;
        const double dv=std::max({std::abs(ax[i]-x),std::abs(ay[i]-y),std::abs(bx[i]-x),std::abs(by[i]-y)});
        const double expectedI=(volts-x)*gIn;
        worst=std::max(worst,dv);
        matches &= std::isfinite(ax[i]) && std::isfinite(ay[i]) && std::isfinite(bx[i]) &&
            std::isfinite(by[i]) && dv<5.e-6 && std::abs(ai[i]-expectedI)<2.e-8 &&
            std::abs(bi[i]-expectedI)<2.e-8;
    }
    const auto half=[](const auto& v) {
        return static_cast<std::size_t>(std::find_if(v.begin(),v.end(),[](double n){return n>=2.5;})-v.begin());
    };
    expect(matches && half(ax)<half(ay) && half(ay)<ay.size() && ax.back()>4.99 && ay.back()>4.99,
           "two-stage RC: independent KCL, same input current and distinct half-rise times");
    std::cout<<"Two-stage RC: "<<ax.size()<<" 2-channel samples, max dV="<<worst
             <<" V, t50(X/Y)="<<half(ax)*dt<<"/"<<half(ay)*dt<<" s\n";
}

void parallelTransient() {
    // Two 2k paths in parallel must charge the same simulated capacitor as
    // one 1k path. Compare every sample, including source current and ESR.
    std::size_t samples = 0;
    for (const std::string kind : {"C","CP"}) {
        auto single = demo(kind);
        auto pair = single;
        pair.elements.push_back({"R3","R"});
        pair.pins.push_back({"R3","a","tap"});
        pair.pins.push_back({"R3","b","in"});
        pair.valuesSI["R3"] = pair.valuesSI["R1"] = 2000.;
        const auto blank = lab::makePresetBench(12);
        auto a = prepareSchematic(single,blank);
        auto b = prepareSchematic(pair,blank);
        expect(a.bench && b.bench && verifySerialization(pair,*b.bench).ok,kind+" branched RC placement");
        if (!a.bench || !b.bench) continue;
        for (auto* state : {&*a.bench,&*b.bench}) {
            state->psu.on=true; state->solverBackend="mna"; state->scope.sdiv=.0001;
        }
        const auto va = lab::solveBench(*a.bench), vb = lab::solveBench(*b.bench);
        const auto ta = lab::rawNetOfEndpoint(a.bench->comps[1].a);
        const auto tb = lab::rawNetOfEndpoint(b.bench->comps[1].a);
        const bool usable = va.ok && vb.ok && va.tr.ok && vb.tr.ok && va.tr.dt==vb.tr.dt &&
            va.tr.traces.contains(ta) && vb.tr.traces.contains(tb) &&
            va.tr.srcTraces.contains("PSU_CH1_V") && vb.tr.srcTraces.contains("PSU_CH1_V");
        expect(usable,kind+" MNA tap and source current available");
        if (!usable) continue;
        const auto& sa=va.tr.traces.at(ta); const auto& sb=vb.tr.traces.at(tb);
        const auto& ia=va.tr.srcTraces.at("PSU_CH1_V"); const auto& ib=vb.tr.srcTraces.at("PSU_CH1_V");
        bool match = sa.size()>1 && sa.size()==sb.size() && sa.size()==ia.size() && sa.size()==ib.size()
                     && sa.back()-sa.front()>1.;
        for (std::size_t i=0; match && i<sa.size(); ++i) {
            match = std::abs(sa[i]-sb[i])<1.e-6 && std::abs(ia[i]-ib[i])<1.e-9;
            ++samples;
        }
        expect(match,kind+" 2k||2k matches 1k on the entire charge curve");
    }
    std::cout<<"Parallel RC/CP: "<<samples<<" MNA sample pairs\n";
}

// These checks solve only a copy of the *reloaded* candidate, not the preview,
// and exercise the actual LabBench MNA rather than a plan-derived equation.
// Whole reception path from a graph, not an assignment list or a preset.
// Each fixture uses a real preview/consume and serialises the resulting board.
void wheatstoneElectrical() {
    const auto empty = lab::makePresetBench(12);
    const auto original = lab::benchStateToJson(empty);
    const BuildRequest base{
        {{"R1","R"},{"R2","R"},{"R3","R"},{"R4","R"},{"R5","R"}},
        {{"PSU_CH1_POS","terminal","input"},{"PSU_CH1_NEG","terminal","return"},
         {"R1","a","input"},{"R1","b","left"},{"R2","a","left"},{"R2","b","return"},
         {"R3","a","input"},{"R3","b","right"},{"R4","a","right"},{"R4","b","return"},
         {"R5","a","left"},{"R5","b","right"}},
        {{"R1",1000.},{"R2",2200.},{"R3",3300.},{"R4",4700.},{"R5",1500.}},5.,.1};
    const auto first = plan(base.elements,base.pins);
    expect(first.ok && first.assignments.size()==10 && first.jumpers.size()==4,
           "Wheatstone: public route from five named resistors");
    // These are independent acceptance constraints, never placement inputs.
    const std::vector<Assignment> measured = {
        {"R1","a","H:4:17"},{"R1","b","H:4:23"},{"R2","a","H:0:41"},{"R2","b","H:0:35"},
        {"R3","a","H:2:17"},{"R3","b","H:2:11"},{"R4","a","H:2:29"},{"R4","b","H:2:35"},
        {"R5","a","H:0:23"},{"R5","b","H:0:29"}};
    const std::vector<Jumper> links = {
        {"PSU_CH1_POS","H:0:17","0"},{"PSU_CH1_NEG","H:4:35","1"},
        {"H:2:41","H:2:23","4"},{"H:4:29","H:4:11","4"}};
    expect(first.assignments==measured && first.jumpers==links,"Wheatstone: measured footprint exactly");
    for (int mask=0; mask<32; ++mask) {
        auto req=base;
        for (int i=0;i<5;++i)
            if (mask & (1<<i)) std::swap(req.pins[2+i*2].net,req.pins[3+i*2].net);
        const auto forward=plan(req.elements,req.pins);
        std::reverse(req.pins.begin(),req.pins.end());
        std::reverse(req.elements.begin(),req.elements.end());
        const auto reverse=plan(req.elements,req.pins);
        expect(forward.ok && reverse==forward && verify(req.elements,req.pins,reverse).ok,
               "Wheatstone: independent pin reversal and stable input order "+std::to_string(mask));
    }

    struct Sample { double r1,r2,r3,r4; int sign; };
    const Sample cases[]={{1000.,2200.,3300.,4700.,1},{1000.,2200.,2000.,4400.,0},
                          {3300.,4700.,1000.,2200.,-1}};
    for (const auto& s : cases) {
        auto req=base;
        req.valuesSI={{"R1",s.r1},{"R2",s.r2},{"R3",s.r3},{"R4",s.r4},{"R5",1500.}};
        SchematicSession session;
        const auto preview=session.preview(req,empty,77,"wheatstone");
        const auto applied=session.consume(req,empty,77,"wheatstone");
        expect(preview.status.ok && preview.bench && applied.status.ok && applied.bench &&
               preview.route==first && applied.route==first && !preview.bench->psu.on &&
               !applied.bench->psu.on && applied.bench->comps.size()==5 && applied.bench->wires.size()==4,
               "Wheatstone: preview and commit stage the whole unpowered graph");
        if (!applied.bench) continue;
        auto loaded=lab::parseBenchStateJson(lab::benchStateToJson(*applied.bench));
        expect(loaded && !loaded->psu.on && verifyBench(req.elements,req.pins,*loaded,req.valuesSI).ok,
               "Wheatstone: physical partition and values survive save/load");
        if (!loaded) continue;
        // Independent Thevenin solution for Vp=1, then include 50 mOhm at CH1.
        const double za=s.r1*s.r2/(s.r1+s.r2), zb=s.r3*s.r4/(s.r3+s.r4);
        const double a0=s.r2/(s.r1+s.r2), b0=s.r4/(s.r3+s.r4);
        const double i5=(a0-b0)/(za+1500.+zb);
        const double a=a0-i5*za, b=b0+i5*zb;
        const double g=(1.-a)/s.r1+(1.-b)/s.r3, vp=req.volts/(1.+.05*g);
        const std::map<std::string,double> drops={{"R1",vp*(1.-a)},{"R2",vp*a},
             {"R3",vp*(1.-b)},{"R4",vp*b},{"R5",vp*(a-b)}};
        loaded->solverBackend="mna";
        loaded->psu.on=true;
        const auto dc=lab::solveBench(*loaded);
        expect(dc.ok && dc.dc.ok && !dc.psuCC && dc.compDiags.size()==5 &&
               std::abs(dc.psuIout-vp*g)<1.e-8 && std::abs(dc.psuVout-vp)<1.e-5,
               "Wheatstone: correct loaded source and current");
        for (const auto& [id,dv] : drops) {
            const auto d=std::find_if(dc.compDiags.begin(),dc.compDiags.end(),
                                     [&](const auto& part){return part.id==id;});
            expect(d!=dc.compDiags.end() && !d->openBranch && std::abs(d->voltageV-dv)<1.e-5 &&
                   std::abs(d->currentA-dv/req.valuesSI.at(id))<1.e-8,
                   "Wheatstone: signed drop and current "+id);
            if (id=="R5" && d!=dc.compDiags.end())
                expect(s.sign ? s.sign*d->currentA>1.e-4 : std::abs(d->currentA)<1.e-8,
                       "Wheatstone: positive, balanced and negative diagonal cases");
        }
        expect(!applied.bench->psu.on && original==lab::benchStateToJson(empty),
               "Wheatstone: only the detached solver copy is energized");
    }

    const auto refuse=[&](const BuildRequest& request,const LabBenchState& bench,const std::string& wanted) {
        const auto before=lab::benchStateToJson(bench);
        SchematicSession session;
        const auto refused=session.preview(request,bench,93,"no-room");
        const auto refusedAgain=session.consume(request,bench,93,"no-room");
        const auto atomic=[](const BuildCandidate& r) {
            return !r.status.ok && !r.bench && !r.route.ok &&
                   r.route.assignments.empty() && r.route.jumpers.empty();
        };
        const auto replay = wanted=="bench_not_empty" ? "bench_not_empty" : "stale_preview";
        expect(atomic(refused) && refused.status.code==wanted && !refused.status.message.empty() &&
               atomic(refusedAgain) && refusedAgain.status.code==replay &&
               before==lab::benchStateToJson(bench),"Wheatstone: atomic refusal "+wanted+
               " (preview="+refused.status.code+", replay="+refusedAgain.status.code+")");
    };
    auto extra=base;
    // Both graphs fork at CH1+. Neither is the measured five-R bridge;
    // the public planner preserves the specific refusal, not its fallback.
    // Same four nodes and five R, but diagonal replaced by a second A-N.
    extra.pins.back().net="return";
    refuse(extra,empty,"route_fork");
    extra=base;
    extra.elements.back().kind="C"; extra.valuesSI["R5"]=1.e-7;
    refuse(extra,empty,"route_fork");
    extra=base;
    for (int n=6;n<=41;++n) {
        const auto id="R"+std::to_string(n);
        extra.elements.push_back({id,"R"});
        extra.pins.push_back({id,"a","input"}); extra.pins.push_back({id,"b","return"});
        extra.valuesSI[id]=1000.;
    }
    refuse(extra,empty,"capacity");
    const auto occupied=prepareSchematic(demo(),empty);
    expect(occupied.bench.has_value(),"Wheatstone: occupied fixture available");
    if (occupied.bench) refuse(base,*occupied.bench,"bench_not_empty");
}

void independentPaths() {
    const auto empty=lab::makePresetBench(12);
    const auto original=lab::benchStateToJson(empty);
    std::set<std::vector<int>> layouts;
    int cases=0;
    // Every ordered composition of up to eight positive counts into two
    // or more paths. Names, net ordering and terminal signs are not routing.
    for (int n=2;n<=8;++n) for (int cuts=1;cuts<(1<<(n-1));++cuts) {
        std::vector<int> lengths(1,1);
        for (int i=0;i<n-1;++i) {
            if (cuts & (1<<i)) lengths.push_back(1);
            else ++lengths.back();
        }
        std::vector<double> ohms;
        std::map<std::string,std::pair<std::size_t,int>> polarity;
        auto r=demo();
        r.layout=LayoutPolicy::IndependentR;
        r.elements.clear();r.pins.clear();r.valuesSI.clear();
        r.pins={{"PSU_CH1_POS","terminal","IN"},{"PSU_CH1_NEG","terminal","0"}};
        int serial=0;
        for (const int length:lengths) {
            double sum=0.;
            std::string from="IN";
            for (int k=0;k<length;++k) {
                const auto id="R"+std::to_string(++serial);
                const std::string to=k+1==length?"0":"tap"+std::to_string(serial);
                const bool flip=(cuts+serial)%2==0;
                r.elements.push_back({id,"R"});
                r.pins.push_back({id,"a",flip?to:from});
                r.pins.push_back({id,"b",flip?from:to});
                r.valuesSI[id]=1000.+100.*serial;
                sum+=r.valuesSI.at(id);
                polarity[id]={ohms.size(),flip?-1:1};
                from=to;
            }
            ohms.push_back(sum);
        }
        SchematicSession session;
        auto candidate=session.preview(r,empty,5,"A");
        auto alternate=r; alternate.layout=LayoutPolicy::Standard;
        auto unapproved=session.consume(alternate,empty,5,"A");
        expect(!unapproved.bench && unapproved.status.code=="stale_preview","branch policy is ticketed");
        const auto resubmitted=session.preview(r,empty,5,"B");
        const auto applied=session.consume(r,empty,5,"B");
        expect(candidate.bench && resubmitted.bench && applied.bench &&
               candidate.route==applied.route && applied.route.jumpers.size()==2*lengths.size(),
               "independent R: deterministic preview and apply");
        if (!applied.bench) continue;
        std::reverse(r.elements.begin(),r.elements.end());
        std::reverse(r.pins.begin(),r.pins.end());
        auto permuted=prepareSchematic(r,empty);
        expect(permuted.bench && permuted.route==applied.route &&
               verifySerialization(r,*applied.bench).ok,"permuted branch order and saved board");
        auto broken=*applied.bench;
        if (!broken.wires.empty()) broken.wires.pop_back();
        expect(!verifyBench(r.elements,r.pins,broken,r.valuesSI).ok,"disconnected leg end rejected");
        // Reconstruct the physical sequence rather than accepting a lower
        // branch count with electrically equivalent shorts/overlaps.
        std::sort(lengths.begin(),lengths.end());
        layouts.insert(lengths);
        const auto& wires=applied.route.jumpers;
        const int span=6*n+2*(int(lengths.size())-1);
        int row=std::max(0,26-span/2)+span;
        std::size_t pos=0,wire=0;
        std::string red="PSU_CH1_POS",black="PSU_CH1_NEG";
        const auto seat=[](int column,int y){return "H:"+std::to_string(column)+":"+std::to_string(y);};
        bool geometry=wires.size()==2*lengths.size() && applied.route.assignments.size()==2*n;
        const auto feeder=[&](bool positive,int pin) {
            auto& prior=positive?red:black;
            const auto& w=wires.at(wire++);
            geometry &= w.from==prior && w.to==seat(4-pin,row) && w.color==(positive?"0":"1");
            prior=seat(2,row);
        };
        bool reverse=false;
        if (geometry) for (const auto length:lengths) {
            feeder(!reverse,4);
            for (int i=0;i<length;++i) {
                const auto& a=applied.route.assignments.at(pos++);
                const auto& b=applied.route.assignments.at(pos++);
                const int lane=i%2?0:4;
                const bool forward=(polarity.at(a.id).second==1)!=reverse;
                geometry &= a.id==b.id && a.pin=="a" && b.pin=="b" &&
                    a.hole==seat(lane,forward?row:row-6) && b.hole==seat(lane,forward?row-6:row);
                row-=6;
            }
            feeder(reverse,length%2?4:0);
            reverse=!reverse;row-=2;
        }
        expect(geometry,"physical clip sequence and six-pitch leads");
        auto live=*applied.bench; live.psu.on=true;
        const auto dc=lab::solveBench(live);
        double g=0.;
        for (const auto resistance:ohms) g+=1./resistance;
        const auto volts=r.volts/(1.+.05*g);
        bool electric=dc.ok && dc.dc.ok && !dc.psuCC && !applied.bench->psu.on &&
            std::abs(dc.psuIout-volts*g)<1.e-8 && std::abs(dc.psuVout-volts)<1.e-5;
        for (const auto& [id,direction]:polarity) {
            const auto p=std::find_if(dc.compDiags.begin(),dc.compDiags.end(),[&](const auto& c){return c.id==id;});
            const double current=volts*direction.second/ohms.at(direction.first);
            electric &= p!=dc.compDiags.end() && !p->openBranch &&
                std::abs(p->currentA-current)<1.e-8 &&
                std::abs(p->voltageV-current*r.valuesSI.at(id))<1.e-5;
        }
        expect(electric,"measured signed branch current and loaded CH1 voltage");
        ++cases;
    }
    expect(cases==247 && layouts.size()==58 && original==lab::benchStateToJson(empty),
           "247 ordered branch partitions, 58 layouts; no changes on the source bench");
    const auto refuse=[&](BuildRequest r,const std::string& wanted) {
        r.layout=LayoutPolicy::IndependentR;
        const auto trial=prepareSchematic(r,empty);
        expect(!trial.bench && !trial.status.ok && trial.status.code==wanted &&
            trial.route.assignments.empty() && trial.route.jumpers.empty(),"independent R atomic "+wanted);
    };
    refuse(demo(),"branch_shape");
    refuse(demo("C"),"branch_kind");
    auto r=demo();
    r.elements.push_back({"R3","R"});
    r.valuesSI["R3"]=1200.;
    r.pins.push_back({"R3","a","in"});r.pins.push_back({"R3","b","out"});
    r.elements.push_back({"R4","R"});
    r.valuesSI["R4"]=1400.;
    r.pins.push_back({"R4","a","tap"});r.pins.push_back({"R4","b","out"});
    refuse(r,"branch_shape");
    for (int i=5;i<=9;++i) {
        auto id="R"+std::to_string(i); r.elements.push_back({id,"R"});r.valuesSI[id]=1500.;
        r.pins.push_back({id,"a","in"});r.pins.push_back({id,"b","out"});
    }
    refuse(r,"branch_size");
}

void loadedPotElectrical() {
    const BuildRequest req{
        {{"RV1","POT"},{"R1","R"}},
        {{"PSU_CH1_POS","terminal","in"},{"PSU_CH1_NEG","terminal","ret"},
         {"RV1","a","in"},{"RV1","b","ret"},{"RV1","c","tap"},{"R1","a","ret"},{"R1","b","tap"}},
        {{"RV1",10000.},{"R1",1000.}},5.,.1};
    const auto blank=lab::makePresetBench(12);
    const auto before=lab::benchStateToJson(blank);
    SchematicSession session;
    const auto preview=session.preview(req,blank,13,"pot");
    expect(preview.status.ok && preview.bench && preview.route.assignments.size()==5 &&
           preview.route.jumpers.size()==3 && before==lab::benchStateToJson(blank),
           "POT preview validated and non-mutating: "+preview.status.message);
    if (!preview.bench) return;
    auto changed=req;
    std::swap(changed.pins[2].net,changed.pins[3].net);
    const auto refused=session.consume(changed,blank,13,"pot");
    expect(refused.status.code=="stale_preview" && !refused.bench && !refused.route.ok &&
           !session.consume(req,blank,13,"pot").bench,"swapped ends invalidate the ticket even at 50 percent");
    const auto fresh=session.preview(req,blank,13,"fresh");
    const auto applied=session.consume(req,blank,13,"fresh");
    expect(fresh.status.ok && applied.status.ok && applied.route==preview.route && applied.bench &&
           applied.bench->comps.size()==2 && !applied.bench->psu.on,"consume one validated POT preview, CH1 off");
    if (!applied.bench || applied.bench->comps.size()!=2) return;
    auto board=lab::parseBenchStateJson(lab::benchStateToJson(*applied.bench));
    expect(board && board->comps.size()==2 && board->comps[0].id=="RV1" && board->comps[0].potPos==.5 &&
           board->comps[0].c=="H:4:26" && !board->psu.on &&
           verifyBench(req.elements,req.pins,*board,req.valuesSI).ok,"physical POT cursor and position survive JSON");
    if (!board || board->comps.size()!=2) return;
    const auto rejectChange=[&](auto change,const std::string& label) {
        auto faulty=*board;
        change(faulty.comps[0]);
        expect(!verifySerialization(req,faulty).ok,label);
    };
    rejectChange([](auto& p){p.c.clear();},"no implicit W node");
    rejectChange([](auto& p){p.c="H:5:26";},"opposite clip at same row");
    rejectChange([](auto& p){p.lifted="c";},"lifted W cannot conduct");
    rejectChange([](auto& p){p.d="H:3:16";},"POT has no fourth pin");
    rejectChange([](auto& p){p.potPos=.25;},"initial cursor must be centred");
    rejectChange([](auto& p){p.potPos=std::numeric_limits<double>::quiet_NaN();},"nonfinite cursor");
    changed=req; changed.valuesSI["RV1"]=.001;
    expect(prepareSchematic(changed,blank).status.code=="value","both tracks require minimum contact resistance");
    changed=req; changed.elements[1].id="rv1_a";
    changed.pins[5].id=changed.pins[6].id="rv1_a";
    changed.valuesSI.erase("R1"); changed.valuesSI["rv1_a"]=1000.;
    expect(prepareSchematic(changed,blank).status.code=="component_id","reject load IDs aliasing a track");

    board->solverBackend="mna";
    board->psu.on=true;
    // From A towards B: R(A,W) in series with R(W,B) || 1 kOhm.
    // Check both sides of the midpoint to reveal an A/B inversion.
    for (const auto& [position,ratio]:std::array{std::pair{.25,6./23.},std::pair{.5,1./7.},std::pair{.75,2./23.}}) {
        board->comps[0].potPos=position;
        const auto result=lab::solveBench(*board);
        const auto& currents=result.dc.currents;
        const double upper=10000.*position, lower=10000.-upper;
        const double amps=5./(.05+upper+1000.*lower/(1000.+lower));
        const double vin=5.-.05*amps, vw=vin*ratio;
        const auto r=std::find_if(result.compDiags.begin(),result.compDiags.end(),[](const auto& d){return d.id=="R1";});
        expect(result.ok && result.dc.ok && !result.psuCC && std::abs(result.psuIout-amps)<1.e-8 &&
               std::abs(result.psuVout-vin)<1.e-5 && r!=result.compDiags.end() && !r->openBranch &&
               std::abs(r->voltageV+vw)<1.e-5 && std::abs(r->currentA+vw/1000.)<1.e-8,
               "loaded wiper: signed R1 voltage and current at "+std::to_string(position));
        expect(currents.count("RV1_A") && currents.count("RV1_B") &&
               std::abs(currents.at("RV1_A")-amps)<1.e-8 && std::abs(currents.at("RV1_B")-vw/lower)<1.e-8 &&
               std::abs(currents.at("RV1_A")-currents.at("RV1_B")-vw/1000.)<1.e-8,
               "loaded wiper KCL at "+std::to_string(position));
        if (r!=result.compDiags.end())
            std::cout<<"POT MNA: position="<<position<<" Vin="<<result.psuVout<<" V, Vw="<<-r->voltageV<<" V\n";
    }
    expect(!applied.bench->psu.on && before==lab::benchStateToJson(blank),"only the reloaded copy was energized");
}

void electrical() {
    auto run = [](BuildRequest request, double r1, double r2, double volts) {
        const auto blank = lab::makePresetBench(12);
        const auto before = lab::benchStateToJson(blank);
        request.valuesSI["R1"]=r1;
        request.valuesSI["P2"]=r2;
        request.volts=volts;
        const auto proposal=prepareSchematic(request,blank);
        expect(proposal.status.ok && proposal.bench.has_value() && before==lab::benchStateToJson(blank),
               "fresh board did not change while routing");
        if (!proposal.bench) return;
        auto reloaded=lab::parseBenchStateJson(lab::benchStateToJson(*proposal.bench));
        expect(reloaded.has_value() && !reloaded->psu.on, "load physical placement with CH1 OUTPUT off");
        if (!reloaded) return;
        reloaded->solverBackend="mna";
        reloaded->psu.on=true;
        const auto solved=lab::solveBench(*reloaded);
        // This engine explicitly stamps 50 mOhm on CH1; no DMM/scope load.
        const double amps=volts/(r1+r2+.05);
        expect(solved.ok && solved.dc.ok && !solved.psuCC && !solved.dmmConnected && !solved.sharedGround,
               "independent CC supply load, no probes");
        expect(std::abs(solved.psuIout-amps) < 1.e-8 &&
               std::abs(solved.psuVout - amps*(r1+r2)) < 1.e-5,
               "loaded supply current and external voltage");
        for (const auto& [id,ohms] : request.valuesSI) {
            const auto it=std::find_if(solved.compDiags.begin(),solved.compDiags.end(),
                                       [&](const auto& d){return d.id==id;});
            expect(it!=solved.compDiags.end() && !it->openBranch &&
                   std::abs(it->currentA - amps) < 1.e-8 &&
                   std::abs(it->voltageV - amps*ohms) < 1.e-5,
                   id+" branch polarity, current and voltage");
        }
        expect(!proposal.bench->psu.on && before==lab::benchStateToJson(blank),
               "energized duplicate never enabled the preview");
        std::cout << "MNA: command=" << volts << " V, expected=" << amps << " A, measured="
                  << solved.psuIout << " A, load=" << solved.psuVout << " V\n";
    };
    run(demo(),1000.,1000.,5.);
    run(demo(),2200.,3300.,9.);
    run(demo(),3300.,2200.,9.);
}
}
int main() {
    reception();
    transactions();
    equalDegreeRewires();
    loadedPotElectrical();
    electrical();
    manualParity();
    nonpolarHighPassReception();
    twoStageRcReception();
    branchedElectrical();
    wheatstoneElectrical();
    independentPaths();
    parallelTransient();
    contacts();
    std::cout << "breadboard reception: " << tested-fails << "/" << tested << "\n";
    return fails?1:0;
}
