#include "breadboard_verify.h"
#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace {
using namespace lab::breadboard;
struct Circuit {
    std::vector<Component> pieces{{"R1","R"},{"R2","R"}};
    std::vector<PinNet> nets{
        {"PSU_CH1_POS","terminal","P"},{"R1","a","P"},{"R1","b","M"},
        {"R2","a","M"},{"R2","b","N"},{"PSU_CH1_NEG","terminal","N"}};
    Plan layout;
    Circuit(){
        layout.ok = true;
        layout.assignments = {{"R1","a","H:4:1"},{"R1","b","H:4:7"},
                              {"R2","a","H:3:7"},{"R2","b","H:3:13"}};
        layout.jumpers = {{"PSU_CH1_POS","H:0:1","0"},{"PSU_CH1_NEG","H:0:13","1"}};
    }
};
int checks = 0, failures = 0;
void check(bool pass, const std::string& message) {
    ++checks;
    if (!pass) { ++failures; std::cerr << "FAIL " << message << '\n'; }
}
void expect(const Circuit& circuit, const std::string& code, const std::string& label) {
    const auto result = verify(circuit.pieces, circuit.nets, circuit.layout);
    check(result.ok == (code=="ok") && result.code == code && !result.message.empty(),
          label + " expected " + code + ", got " + result.code + ": " + result.message);
}
void mutations() {
    Circuit m;
    expect(m, "ok", "R1/R2 distinct holes, same tap");
    m.pieces[1].kind="C";
    expect(m, "ok", "RC");
    m.pieces[1].kind="CP";
    expect(m, "ok", "polarized RC");
    std::swap(m.nets[3].net, m.nets[4].net);
    expect(m, "polarity", "wrong CP polarity requested");
    m = {};
    m.pieces[1].kind="CP";
    std::swap(m.layout.assignments[2].hole, m.layout.assignments[3].hole);
    expect(m,"short","same counts, physical capacitor reversed");
    m = {};
    m.layout.assignments[2].hole="H:4:7";
    expect(m,"occupied","two legs, same hole");
    m.layout.assignments[2].hole="H:5:7";
    expect(m,"open","same row, opposite clip");
    m.layout.jumpers.push_back({"H:1:7","H:6:7","4"});
    expect(m,"ok","bridge across gutter");
    m.layout.jumpers.push_back({"H:2:7","H:9:7","4"});
    expect(m,"redundant","parallel jumper");
    m = {};
    m.layout.jumpers[1].to="H:0:7";
    expect(m,"short","minus in middle node, no extra wire");
    m = {};
    std::swap(m.layout.jumpers[0].from, m.layout.jumpers[1].from);
    expect(m,"short","supply leads swapped");
    m = {};
    m.layout.jumpers.clear();
    expect(m,"open","net names do not supply voltage");
    m = {};
    m.layout.jumpers[0].from="PSU_GND";
    expect(m,"endpoint","chassis is not negative");
    m.layout.jumpers[0].from="GND";
    expect(m,"endpoint","no invented ground");
    m.layout.jumpers[0].from="BP:0";
    expect(m,"endpoint","no binding post alias");
    m = {};
    m.layout.jumpers[1].to="H:3:13";
    expect(m,"occupied","wire cannot share component hole");
    m = {};
    m.layout.jumpers.push_back({"H:1:1","H:2:2","4"});
    expect(m,"dangling","wire to unused clip");
    m = {};
    m.layout.jumpers.push_back({"H:1:2","H:2:2","4"});
    expect(m,"redundant","jumper on one strip");
    m = {};
    m.layout.jumpers.push_back({"H:1:5","H:2:8","4"});
    expect(m,"dangling","unused wire island");
    m = {};
    m.layout.jumpers.push_back({"H:1:1","H:2:13","4"});
    expect(m,"short","source short through jumper");
    m = {};
    m.layout.assignments.push_back({"R3","a","H:2:23"});
    expect(m,"assignment","extra terminal");
    m = {};
    m.layout.assignments[0].pin="c";
    expect(m,"assignment","wrong pin name");
    m = {};
    m.layout.assignments[0].id="PSU_CH1_POS";
    m.layout.assignments[0].pin="terminal";
    expect(m,"assignment","cannot insert PSU as component");
    m = {};
    m.layout.assignments.pop_back();
    expect(m,"unplaced","missing polarity assignment");
    m = {};
    m.nets[1].pin="b";
    expect(m,"pin","duplicate declared pin");
    m = {};
    m.nets.pop_back();
    expect(m,"source","missing negative contact");
    m = {};
    m.nets[5].net="P";
    expect(m,"short","source nets are aliases");
    m = {};
    m.nets[1].net="M";
    expect(m,"shunted","part deliberately bypassed");
    m = {};
    m.nets[2].net="floating";
    expect(m,"open","unwired pin");
    m = {};
    m.nets.push_back({"RAIL:0:0","terminal","P"});
    expect(m,"pin","extra terminal in desired circuit");
    m = {};
    m.pieces[0].kind="OPAMP";
    expect(m,"unsupported","unsupported footprint");
    m = {};
    m.pieces[1].id="R1";
    expect(m,"component_id","duplicate reference");
    m = {};
    m.layout.ok=false;
    expect(m,"no_plan","failed route cannot be accepted");
    m = {};
    m.pieces.insert(m.pieces.end(),{{"R3","R"},{"R4","R"}});
    m.nets.insert(m.nets.end(),{{"R3","a","X"},{"R3","b","Y"},{"R4","a","Y"},{"R4","b","X"}});
    expect(m,"island","floating schematic island");
    m = {};
    std::reverse(m.nets.begin(),m.nets.end());
    std::reverse(m.layout.assignments.begin(),m.layout.assignments.end());
    std::reverse(m.pieces.begin(),m.pieces.end());
    for(auto& wire:m.layout.jumpers){std::swap(wire.from,wire.to);wire.color="blue";}
    for(auto& pin:m.nets)pin.net="net_42_"+pin.net;
    expect(m,"ok","orientation of wires, colours, labels and order are irrelevant");
}
void potContacts() {
    // Independent fixture in a different bank and orientation from the router.
    Circuit c;
    c.pieces={{"R9","R"},{"RV2","POT"}};
    c.nets={{"PSU_CH1_POS","terminal","P"},{"PSU_CH1_NEG","terminal","N"},
            {"R9","a","W"},{"R9","b","N"},{"RV2","a","P"},{"RV2","b","N"},{"RV2","c","W"}};
    c.layout.assignments={{"R9","a","H:9:11"},{"R9","b","H:9:17"},
                          {"RV2","a","H:5:10"},{"RV2","b","H:5:12"},{"RV2","c","H:5:11"}};
    c.layout.jumpers={{"PSU_CH1_POS","H:7:10","0"},{"PSU_CH1_NEG","H:5:17","1"},
                      {"H:7:12","H:7:17","4"}};
    expect(c,"ok","POT contacts, loaded wiper");
    auto m=c; m.layout.assignments.pop_back(); expect(m,"unplaced","missing physical cursor");
    m=c; m.nets.pop_back(); expect(m,"missing_pin","missing schematic cursor");
    m=c; m.nets[2].pin="c"; expect(m,"pin","load has no cursor");
    m=c; m.nets[6].net="P"; expect(m,"shunted","cursor tied to end");
    m=c; m.layout.assignments[4].hole="H:4:11"; expect(m,"open","cursor across the centre gap");
    m=c; std::swap(m.layout.assignments[2].hole,m.layout.assignments[4].hole);
    expect(m,"short","cursor and positive end swapped");
    m=c; m.layout.assignments[4].hole="H:9:11"; expect(m,"occupied","load and cursor in one hole");
    m=c; m.layout.jumpers.pop_back(); expect(m,"open","missing return jumper");
}

void contacts() {
    Circuit m;
    for (const auto* hole : {"","H:-0:7","H:+0:7","H:0:-1","H:0:007","H:x:7","H:4:63",
                            "H:20:0","H:4:7x","H:3:7:1","H:3:7 ","H: 3:7","H::7",
                            "H:3:","H:99999999999999:7","RAIL:0:7","PSU_CH1_POS"}) {
        m.layout.assignments[2].hole=hole;
        expect(m,"hole",std::string("invalid ")+hole);
    }
    for (int lane=0;lane<4;++lane) {
        m = {};
        for (int c=0;c<20;++c) {
            m.layout.assignments[1].hole="H:"+std::to_string(lane*5)+":7";
            m.layout.assignments[2].hole="H:"+std::to_string(c)+":7";
            expect(m,c==lane*5?"occupied":(c/5==lane?"ok":"open"),"strip boundary");
        }
    }
    for(int i=0;i<8;i++) {
        m = {};
        auto rail="RAIL:"+std::to_string(i)+":";
        m.layout.assignments[2].hole="H:13:7";
        m.layout.jumpers.push_back({"H:0:7",rail+"19","4"});
        m.layout.jumpers.push_back({"H:10:7",rail+"20","4"});
        expect(m,"ok","same rail segment");
        m.layout.jumpers.back().to=rail+"21";
        expect(m,"open","rail split 20/21");
        m.layout.jumpers.push_back({rail+"18",rail+"22","4"});
        expect(m,"ok","split rail repaired");
        m.layout.jumpers.back().to=rail+"42";
        expect(m,"open","rail split 41/42");
        m.layout.jumpers.back().to="RAIL:8:22";
        expect(m,"endpoint","nonexistent rail");
        m.layout.jumpers.back().to="RAIL:"+std::to_string((i+1)%8)+":22";
        expect(m,"open","separate rails");
    }
}
} // namespace
int main() {
    mutations();
    potContacts();
    contacts();
    std::cout << "breadboard verification: " << checks-failures << "/" << checks << "\n";
    return failures ? 1 : 0;
}
