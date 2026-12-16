// The cloud fixture models the historical 20 x 63 breadboard. This is not
// proof of the current bench renderer, approved footprints or live physics.
#include "breadboard_plan.h"
#include "breadboard_verify.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace lab::breadboard;
constexpr auto pos = "PSU_CH1_POS";
constexpr auto neg = "PSU_CH1_NEG";
std::size_t successful = 0, pilotAccepted = 0, rejected = 0, mutations = 0, permutations = 0;

void require(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Case {
    std::vector<Component> parts;
    std::vector<PinNet> pins;
    explicit Case(std::string first = "IN", std::string last = "0")
        : pins{{pos, "terminal", std::move(first)}, {neg, "terminal", std::move(last)}} {}
    void add(const std::string& id, const std::string& kind,
             const std::string& a, const std::string& b) {
        parts.push_back({id, kind});
        pins.push_back({id, "a", a});
        pins.push_back({id, "b", b});
    }
};

struct Hole {
    int col, row;
};
Hole parse(const std::string& s) {
    int col = -1, row = -1;
    require(s.size() >= 5 && s.starts_with("H:"), "non-board endpoint: " + s);
    const char* end = s.data() + s.size();
    const auto c = std::from_chars(s.data()+2, end, col);
    require(c.ec == std::errc{} && c.ptr != end && *c.ptr == ':', "bad column: " + s);
    const auto r = std::from_chars(c.ptr+1, end, row);
    require(r.ec == std::errc{} && r.ptr == end && col >= 0 && col < 20 && row >= 0 && row < 63,
            "off board: " + s);
    require(s == "H:" + std::to_string(col) + ":" + std::to_string(row), "noncanonical hole");
    return {col, row};
}

// This audit is geometric. Electrical equivalence is checked independently
// by verify() above an observed collection of conductors, without net labels.
void geometry(const Case& c, const Plan& result, bool benchRoute) {
    std::map<std::pair<std::string,std::string>, Hole> leads;
    std::set<std::pair<int,int>> strips;
    std::set<std::string> occupied, nets;
    std::vector<Hole> seats;
    for (const auto& p : c.pins) nets.insert(p.net);
    const auto reserve = [&](const std::string& s) {
        require(occupied.insert(s).second, "double insertion: " + s);
        const auto point = parse(s);
        seats.push_back(point);
        return point;
    };
    require(result.assignments.size() == c.parts.size()*2, "missing assignments");
    for (const auto& a : result.assignments) {
        const auto h = reserve(a.hole);
        require(leads.emplace(std::pair{a.id,a.pin}, h).second, "duplicate physical pin");
        strips.emplace(h.col/5, h.row);
    }
    int positive = 0, negative = 0;
    for (const auto& w : result.jumpers) {
        if (w.from == pos) {
            require(w.color == "0", "positive wire must be red");
            ++positive;
        } else if (w.from == neg) {
            require(w.color == "1", "negative wire must be black");
            ++negative;
        } else {
            require(w.color == "4" || w.color == "0" || w.color == "1", "bad jumper color");
            reserve(w.from);
        }
        reserve(w.to);
    }
    require(positive == 1 && negative == 1, "CH1 needs exactly one lead per physical terminal");
    require(strips.size() >= nets.size() && 2+strips.size()-nets.size() == result.jumpers.size(),
            "not a spanning forest on the occupied clips");
    // In the dense layout only, bare leads of successive stages may use
    // neighbouring holes. Only the 2+2 layout permits a one-pitch gap at
    // a source sleeve (last R lead at column 3, black sleeve at column 4).
    std::map<std::pair<int,int>,int> count;
    for (const auto& [key,h] : leads) ++count[{h.col/5,h.row}];
    const bool dense = benchRoute && std::any_of(count.begin(),count.end(),
        [](const auto& e) { return e.second == 4; });
    for (std::size_t i = 0; i < seats.size(); ++i)
        for (std::size_t j = 0; j < i; ++j) {
            const auto p = seats[i], q = seats[j];
            if (p.col/5 != q.col/5) continue;
            const int dx = p.row-q.row, dy = p.col-q.col;
            if (dx*dx + dy*dy >= 4) continue;
            const bool bare = i < leads.size();
            const bool nearReturn = i >= leads.size() && j < leads.size() &&
                 c.parts.size()==4 && p.row==20 && p.col==4 && q.col==3 &&
                 std::any_of(result.jumpers.begin(),result.jumpers.end(),[](const auto& w) {
                     return w.from==neg && w.to=="H:4:20";
                 });
            require(dense && dx==0 && std::abs(dy)==1 && (bare || nearReturn),
                    "unreviewed neighbouring board insertions");
        }
    // Historical ManifestLoader.h (4afe51cce3c13993313bab0bd276a017f066c3da):
    // banks are NOT a continuous 2.54 mm lattice in the transverse direction.
    // Disc/can and stripe including ink, or axial 6.3 mm plus band radius;
    // allow the full half-diagonal of a 2.26 mm square jumper sleeve. A
    // parallel pair has aligned axes, so check transverse radii separately.
    constexpr double pitchMm = 2.54;
    // Historical exploratory layouts are NOT offered for assembly. Retain
    // their original envelope here, never in the public routing checks.
    const double sleeveMm = benchRoute ? 1.61 : 1.45;
    const auto lateralMm = [&](int col) {
        const int index = 9-col%10;
        return (col<10 ? 25.0 : -25.0) + (index<5 ? -12.5 : 4.5) + (index%5)*pitchMm;
    };
    const auto distance = [&](const Hole& left, const Hole& right) {
        return std::hypot((left.row-right.row)*pitchMm, lateralMm(left.col)-lateralMm(right.col));
    };
    struct Body { Hole centre; double radius; bool axial; };
    std::vector<Body> bodies;
    for (const auto& part : c.parts) {
        const auto a = leads.at({part.id, "a"}), b = leads.at({part.id, "b"});
        require(a.col == b.col && std::abs(a.row-b.row) == 6, "incorrect footprint");
        const Hole centre{a.col, (a.row+b.row)/2};
        const bool axial = part.kind == "R";
        const double radiusMm = benchRoute && part.kind == "CP" ? 5.30 : 4.53;
        for (const auto& point : seats) {
            if (point.col/5 == a.col/5)
                require(std::abs(point.row-centre.row) >= 3, "body covers an insertion");
            require(distance(centre,point) > radiusMm+sleeveMm, "can interferes with sleeve");
        }
        for (const auto& other : bodies) {
            const bool parallel = axial && other.axial && centre.row == other.centre.row;
            const double minimum = parallel ? 2*1.30 : radiusMm + other.radius;
            require(distance(centre,other.centre) > minimum, "intersecting component bodies");
        }
        bodies.push_back({centre, radiusMm, axial});
    }
}

Plan good(const Case& c, bool pilot = false) {
    auto result = pilot ? plan(c.parts, c.pins) : detail::planCandidate(c.parts,c.pins);
    require(result.ok, "unexpected failure: " + result.code + ": " + result.message);
    const auto v = verify(c.parts,c.pins,result);
    require(v.ok, "independent electrical verification: " + v.code + ": " + v.message);
    geometry(c,result,pilot);
    if (pilot) ++pilotAccepted;
    else ++successful;
    return result;
}

void bad(const Case& c, const std::string& code) {
    const auto r = plan(c.parts,c.pins);
    require(!r.ok && r.code == code && !r.message.empty(), "expected " + code + ", got " + r.code);
    require(r.assignments.empty() && r.jumpers.empty(), "rejection leaked partial layout");
    ++rejected;
}

Case chain(int n, bool varied) {
    Case c;
    for (int i=0; i<n; ++i) {
        const auto kind = varied ? std::array{"R","C","CP"}[i%3] : "R";
        std::string a = i == 0 ? "IN" : "N" + std::to_string(i);
        std::string b = i+1 == n ? "0" : "N" + std::to_string(i+1);
        if (varied && (i%2) && std::string_view(kind) != "CP") std::swap(a,b);
        c.add("part-" + std::to_string(i), kind, a, b);
    }
    return c;
}
Case parallel(int n) {
    Case c;
    for (int i=0; i<n; ++i)
        c.add("load" + std::to_string(i), i%2 ? "R" : "CP", "IN", "0");
    return c;
}

Case series(const std::string& kind) {
    Case c;
    c.add("R1", "R", "IN", "OUT");
    c.add(kind == "R" ? "R2" : "C1", kind, "OUT", "0");
    return c;
}

void firstTargets() {
    for (const std::string kind : {"R", "C", "CP"}) {
        auto d = series(kind);
        const auto p = good(d,true);
        const auto& a = p.assignments;
        require(p.jumpers.size() == 2 && a[0].hole=="H:4:32" && a[1].hole=="H:4:26" &&
                a[2].hole=="H:0:26" && a[3].hole=="H:0:20", "spliced two-stage route");
        std::map<std::string,std::string> cables;
        for (const auto& w : p.jumpers) cables[w.from]=w.to;
        require(cables[pos]=="H:0:32" && cables[neg]=="H:4:20", "wrong terminal insertion");
        std::cout << "R/" << kind << "  ";
        for (const auto& end : a) std::cout << end.id << '.' << end.pin << '=' << end.hole << ' ';
        for (const auto& w : p.jumpers) std::cout << w.from << "->" << w.to << ' ';
        std::cout << '\n';
        // Every order of input components and individual pin declarations.
        for (int rev = 0; rev < 2; ++rev) {
            auto q = d;
            if (rev) std::reverse(q.parts.begin(), q.parts.end());
            std::array<int,6> index{0,1,2,3,4,5};
            do {
                for (std::size_t i=0; i < index.size(); ++i)
                    q.pins[i] = d.pins[static_cast<std::size_t>(index[i])];
                require(plan(q.parts,q.pins) == p, "nondeterminism under permutation");
                ++permutations;
            } while (std::next_permutation(index.begin(), index.end()));
        }
        const auto corrupt = [&](Plan x) {
            require(!verify(d.parts,d.pins,x).ok,"fault escaped independent checker");
            ++mutations;
        };
        Plan x = p;
        x.assignments[2].hole = x.assignments[1].hole; corrupt(x);
        x = p; x.assignments[2].hole = "H:5:26"; corrupt(x);
        x = p; x.assignments[3].hole = "H:0:26"; corrupt(x);
        x = p; x.assignments[0].hole = "H:4:63"; corrupt(x);
        x = p; std::swap(x.assignments[2].hole, x.assignments[3].hole); corrupt(x);
        x = p; std::swap(x.jumpers[0].from, x.jumpers[1].from); corrupt(x);
        x = p; x.jumpers.pop_back(); corrupt(x);
    }
}

void nonpolarHighPass() {
    for (int mask = 0; mask < 4; ++mask) {
        const bool capFlipped = (mask & 1) != 0, resFlipped = (mask & 2) != 0;
        Case c("N-17", "return");
        c.add("A9","R",resFlipped ? "return" : "tap",resFlipped ? "tap" : "return");
        c.add("Z7","C",capFlipped ? "tap" : "N-17",capFlipped ? "N-17" : "tap");
        const auto routed = good(c,true);
        const std::vector<Assignment> expected{
            {"Z7","a",capFlipped ? "H:4:26" : "H:4:32"},
            {"Z7","b",capFlipped ? "H:4:32" : "H:4:26"},
            {"A9","a",resFlipped ? "H:0:20" : "H:0:26"},
            {"A9","b",resFlipped ? "H:0:26" : "H:0:20"}};
        require(routed.assignments == expected &&
                routed.jumpers == std::vector<Jumper>{{pos,"H:0:32","0"},{neg,"H:4:20","1"}},
                "nonpolar high-pass must retain pin identity and approved cable seats");
        for (bool reverse : {false,true}) {
            auto q = c;
            if (reverse) std::reverse(q.parts.begin(),q.parts.end());
            std::array<int,6> order{0,1,2,3,4,5};
            do {
                for (std::size_t i = 0; i < order.size(); ++i)
                    q.pins[i] = c.pins[static_cast<std::size_t>(order[i])];
                require(plan(q.parts,q.pins) == routed,"high-pass changed on input permutation");
                ++permutations;
            } while (std::next_permutation(order.begin(),order.end()));
        }
        // Same nets do not establish the narrowly verified physical route.
        for (const std::string id : {"Z7","A9"}) {
            auto altered = routed;
            for (auto& a : altered.assignments)
                if (a.id == id) a.hole[2] = '2';
            require(verify(c.parts,c.pins,altered).ok &&
                    !detail::validatedSeats(c.parts,altered),
                    "electrically valid high-pass must not unlock unchecked seats");
            ++mutations;
        }
    }
}

void twoStageRcLadder() {
    std::mt19937 gen(60421);
    for (unsigned mask=0; mask<16; ++mask) {
        Case c("enter","ret");
        const auto at = [&](const char* id,const char* kind,const char* from,
                            const char* to,unsigned bit) {
            const bool flip = (mask & (1u << bit)) != 0;
            c.add(id,kind,flip ? to : from,flip ? from : to);
        };
        at("AA","R","nodeX","nodeY",0);
        at("ZZ","R","enter","nodeX",1);
        at("BB","C","nodeY","ret",2);
        at("YY","C","nodeX","ret",3);
        const auto routed=good(c,true);
        const auto pins = [&](const char* id,const char* high,const char* low,unsigned bit) {
            const bool flip = (mask & (1u << bit)) != 0;
            return std::array<Assignment,2>{{{id,"a",flip ? low : high},
                                            {id,"b",flip ? high : low}}};
        };
        const std::vector<Jumper> expectedWires{
            {pos,"H:0:38","0"},{neg,"H:4:26","1"},{"H:4:32","H:0:14","4"}};
        std::vector<Assignment> expectedParts;
        for (const auto& stage : {
                pins("ZZ","H:2:38","H:2:32",1), pins("YY","H:0:32","H:0:26",3),
                pins("BB","H:2:20","H:2:26",2), pins("AA","H:4:14","H:4:20",0)})
            expectedParts.insert(expectedParts.end(),stage.begin(),stage.end());
        require(routed.assignments == expectedParts && routed.jumpers == expectedWires,
                "two-stage RC did not keep all terminals and exact seats");
        for (int p=0; p<32; ++p) {
            auto q=c;
            std::shuffle(q.parts.begin(),q.parts.end(),gen);
            std::shuffle(q.pins.begin(),q.pins.end(),gen);
            require(plan(q.parts,q.pins) == routed,"two-stage RC changed on input permutation");
            ++permutations;
        }
        for (int fault=0; fault<3; ++fault) {
            auto copy = routed;
            if (fault==0) copy.jumpers.pop_back();
            else if (fault==1) copy.jumpers.back().to="H:0:20";
            else std::swap(copy.assignments[2].hole,copy.assignments[3].hole);
            require(!verify(c.parts,c.pins,copy).ok,"two-stage RC pin or bridge fault escaped");
            ++mutations;
        }
        if ((mask & 4u)==0) {
            // The same graph does not license a polarized package.
            c.parts[2].kind="CP";
            bad(c,"route_fork");
        }
    }
}

void loadedPotDivider() {
    Case base("N17","return");
    base.add("Trim6","POT","N17","return");
    base.pins.push_back({"Trim6","c","tap"});
    base.add("Load2","R","return","tap");
    for (int mask=0; mask<4; ++mask) {
        auto x=base;
        if (mask&1) std::swap(x.pins[2].net,x.pins[3].net);
        if (mask&2) std::swap(x.pins[5].net,x.pins[6].net);
        const auto result=plan(x.parts,x.pins);
        require(result.ok && verify(x.parts,x.pins,result).ok,"loaded pot: physical pin equivalence");
        ++pilotAccepted;
        const std::vector<Assignment> expected{
            {"Trim6","a",mask&1 ? "H:4:25" : "H:4:27"}, {"Trim6","b",mask&1 ? "H:4:27" : "H:4:25"},
            {"Trim6","c","H:4:26"}, {"Load2","a",mask&2 ? "H:0:26" : "H:0:20"},
            {"Load2","b",mask&2 ? "H:0:20" : "H:0:26"}};
        require(result.assignments==expected && result.jumpers==std::vector<Jumper>{
            {pos,"H:2:27","0"},{neg,"H:4:20","1"},{"H:2:25","H:2:20","4"}},
            "A/W/B pitch, six-pitch load and distinct CH1/return sockets");
        // Only the trimmer's own pins can be adjacent. Use its rendered
        // 9.57 x 4.90 mm footprint, not the two-lead axial envelope.
        constexpr double pitch=2.54, sleeve=1.61;
        std::vector<Hole> seats;
        for (const auto& a:result.assignments) seats.push_back(parse(a.hole));
        for (const auto& wire:result.jumpers) {
            if (wire.from.starts_with("H:")) seats.push_back(parse(wire.from));
            seats.push_back(parse(wire.to));
        }
        require(seats.size()==9,"POT socket count");
        for (std::size_t i=3; i<seats.size(); ++i) {
            const auto h=seats[i];
            for (std::size_t j=0; j<i; ++j)
                require(std::hypot(h.col-seats[j].col,h.row-seats[j].row)>=2.,"POT insertion clearance");
            const auto dx=std::max(0.,std::abs(h.col-4)*pitch-4.90/2.);
            const auto dy=std::max(0.,std::abs(h.row-26)*pitch-9.57/2.);
            require(std::hypot(dx,dy)>sleeve,"trimmer body clearance");
            if (i>=5) require(std::hypot(h.col,h.row-23)*pitch>4.53+sleeve,"load body clearance");
        }
        std::reverse(x.parts.begin(),x.parts.end());
        std::reverse(x.pins.begin(),x.pins.end());
        require(plan(x.parts,x.pins)==result,"POT route varies with insertion order");
        ++permutations;
    }
    auto x=base; x.pins.erase(x.pins.begin()+4); bad(x,"open");
    x=base; x.pins.push_back(x.pins[4]); bad(x,"duplicate_pin");
    x=base; x.pins[4].net=" "; bad(x,"missing_net");
    x=base; x.pins[4].pin="d"; bad(x,"pin");
    x=base; x.pins[5].pin="c"; bad(x,"pin");
    x=base; x.parts[1].id="Trim6"; bad(x,"duplicate_id");
    x=base; x.parts[0].id=neg; bad(x,"invalid_id");
    x=base; x.pins[1].net="N17"; bad(x,"short");
    x=base; x.pins[4].net=x.pins[6].net="N17"; bad(x,"pot_shape");
    x=base; x.pins[5].net="N17"; bad(x,"pot_shape");
    x=base; x.pins[4].net="floating"; bad(x,"pot_shape");
    x=base; x.parts[1].kind="POT"; bad(x,"pot_shape");
    x=base; x.add("R3","R","tap","return"); bad(x,"pot_shape");
}

void negatives() {
    bad(Case{}, "empty");
    auto a = series("C");
    a.pins.pop_back(); bad(a,"open");
    a = series("R"); a.pins.pop_back(); a.pins.push_back(a.pins.back()); bad(a,"duplicate_pin");
    a = series("R"); a.pins[2].pin="c"; bad(a,"pin");
    a = series("R"); a.pins[2].id="R7"; bad(a,"unplaced");
    a = series("R"); a.pins[3].net="alone"; bad(a,"open");
    a = series("R"); a.pins[1].net=a.pins[0].net; bad(a,"short");
    a = series("R"); a.pins[3].net=a.pins[2].net; bad(a,"short");
    a = series("R"); a.parts[1].id=a.parts[0].id; bad(a,"duplicate_id");
    a = series("R"); a.parts[0].id=pos; bad(a,"invalid_id");
    a = series("R"); a.pins.erase(a.pins.begin()); bad(a,"port");
    a = series("R"); a.pins[0].pin="a"; bad(a,"port");
    a = series("R"); a.pins[1].id="PSU_GND"; bad(a,"unplaced");
    a = series("R"); a.pins[1].id="GND"; bad(a,"unplaced");
    a = series("R"); a.pins[2].net=""; bad(a,"missing_net");
    a = series("R"); a.parts[0].kind="DIP"; bad(a,"footprint");
    a = series("CP"); std::swap(a.pins[4].net,a.pins[5].net); bad(a,"polarity");
    a = series("R"); a.parts[0].kind="CP"; std::swap(a.pins[2].net,a.pins[3].net); bad(a,"polarity");
    a = series("C"); a.add("X","R","P","Q"); a.add("Y","C","P","Q"); bad(a,"floating");
    for (const auto& invalid : {std::string(" trailing"), std::string("head "), std::string("a\tb"),
                                std::string("X\0Y",3), std::string(129,'A')}) {
        a = series("C"); a.parts[0].id=invalid; bad(a,"invalid_id");
        a = series("C"); a.pins[2].net=invalid; bad(a,"missing_net");
    }
    bad(chain(41,true),"capacity");
    bad(parallel(33),"capacity");
}

void pilotBoundary() {
    // Arbitrary pin order, IDs that would sort the lower part first and net
    // names not tied to VCC or ground. No implicit SPICE global connection.
    for (const std::string kind : {"R", "C", "CP"}) {
        for (int mask = 0; mask < (kind == "CP" ? 2 : 4); ++mask) {
            Case c("N-17","R-3");
            c.add("Z7","R",mask&1 ? "M" : "N-17",mask&1 ? "N-17" : "M");
            c.add("A9",kind,mask&2 ? "R-3" : "M",mask&2 ? "M" : "R-3");
            std::reverse(c.parts.begin(),c.parts.end());
            std::reverse(c.pins.begin(),c.pins.end());
            const auto routed = good(c,true);
            require(detail::validatedSeats(c.parts,routed), "pilot should accept the measured seats");
            auto changed = routed;
            changed.jumpers[0].to = changed.jumpers[0].from == neg ? "H:2:20" : "H:2:32";
            require(verify(c.parts,c.pins,changed).ok && !detail::validatedSeats(c.parts, changed),
                    "electrical equivalence must not unlock an unchecked cable seat");
        }
    }
    const auto manual = [](const Case& c, const std::string& reason) {
        const auto candidate = good(c);
        require(!detail::validatedSeats(c.parts,candidate),"unexpected allowed seat");
        const auto automatic = plan(c.parts,c.pins);
        require(!automatic.ok && automatic.code==reason &&
                automatic.message.find("manualmente")!=std::string::npos &&
                automatic.assignments.empty() && automatic.jumpers.empty(),
                "unsafe placement leaked to the bench");
        ++rejected;
    };
    manual(chain(11,false),"route_depth");
    manual(parallel(2),"route_capacitor");
    auto parallelR = parallel(3);
    for (auto& part : parallelR.parts) part.kind="R";
    manual(parallelR,"route_width");
    auto bridge = series("R");
    bridge.add("R3","R","IN","0");
    manual(bridge,"route_fork");
    auto branch = series("R");
    branch.add("R3","R","OUT","Y");
    branch.add("R4","R","OUT","Y");
    manual(branch,"route_fork");
    auto beyond = series("R");
    beyond.add("R3","R","0","Y"); beyond.add("R4","R","Y","0");
    manual(beyond,"route_extra");
    auto leadingOrMiddle = chain(3,false);
    leadingOrMiddle.parts[0].kind = "C";
    manual(leadingOrMiddle,"route_capacitor");
    leadingOrMiddle.parts[0].kind = "R";
    leadingOrMiddle.parts[1].kind = "C";
    manual(leadingOrMiddle,"route_capacitor");
    auto twoC = series("C");
    twoC.parts.front().kind = "C";
    manual(twoC,"route_capacitor");
    auto capFirst = series("R");
    capFirst.parts.front().kind = "CP";
    manual(capFirst,"route_capacitor");
    capFirst.parts.back().kind = "CP";
    manual(capFirst,"route_capacitor");
    for (int count : {19,39}) {
        auto cp = chain(count,false);
        for (auto& part : cp.parts) part.kind="CP";
        manual(cp,"route_capacitor");
    }
}

void stagedRoutes() {
    // Every pattern of one/two resistors, optionally ending in C or CP.
    // Adjacent doubles share a clip with four distinct bare leads. Reject
    // neighbouring bodies even when a netlist check alone would pass.
    std::mt19937 gen(43811);
    int resistive = 0, capacitive = 0, denseCount = 0, reversed = 0;
    std::size_t largest = 0;
    for (int n = 1; n <= 10; ++n) {
        for (int mask = 0; mask < (1<<n); ++mask) {
            for (const std::string final : {"R", "C", "CP"}) {
                if (final != "R" && (n == 1 || (mask & (1 << (n-1))))) continue;
                Case c("supply", "return");
                for (int i = 0; i < n; ++i) {
                    const auto left = i == 0 ? "supply" : "node " + std::to_string(i);
                    const auto right = i+1 == n ? "return" : "node " + std::to_string(i+1);
                    const auto kind = i+1 == n ? final : "R";
                    for (int k = 0; k <= ((mask >> i) & 1); ++k) {
                        const auto id = "X" + std::to_string(2*(n-i)+k);
                        const bool flipped = (gen() & 1) && kind != "CP";
                        c.add(id,kind,flipped?right:left,flipped?left:right);
                    }
                }
                const auto routed = good(c,true);
                const bool dense = (mask & (mask >> 1)) != 0;
                denseCount += dense;
                require(detail::validatedSeats(c.parts,routed),"production seat validation failed");
                if (n==2 && dense) {
                    auto close = routed;
                    for (auto& seat : close.assignments)
                        if (seat.hole.starts_with("H:3:")) seat.hole[2]='1';
                    require(verify(c.parts,c.pins,close).ok && !detail::validatedSeats(c.parts,close),
                            "same nets but adjacent parallel resistor bodies must be refused");
                    ++mutations;
                }
                require(routed.jumpers.size() == 2, "unintended conductor on one-bank path");
                largest = std::max(largest,c.parts.size());
                if (final=="R") ++resistive;
                else ++capacitive;
                const auto& w = routed.jumpers;
                const auto p = parse(w[w.front().from == pos ? 0 : 1].to);
                const auto m = parse(w[w.front().from == neg ? 0 : 1].to);
                require(p.col == 0 && std::abs(p.row-m.row) == 6*n, "wrong source span");
                if (p.row < m.row) {
                    require(m.col == 0 && (n & 1), "unreviewed reverse cable seats");
                    ++reversed;
                    auto badCable = routed;
                    std::swap(badCable.jumpers[0].to,badCable.jumpers[1].to);
                    require(!detail::validatedSeats(c.parts,badCable),"descending col-0 cable pair");
                } else require(m.col == 4,"unreviewed descending cable seats");
                std::shuffle(c.parts.begin(),c.parts.end(),gen);
                std::shuffle(c.pins.begin(),c.pins.end(),gen);
                require(plan(c.parts,c.pins)==routed, "changed stages under permutation");
                ++permutations;
                auto moved = routed;
                moved.assignments.front().hole = "H:5:62";
                require(!verify(c.parts,c.pins,moved).ok && !detail::validatedSeats(c.parts,moved),
                        "different clip accepted as a tapped node");
                ++mutations;
            }
        }
    }
    require(resistive==2046 && capacitive==2044 && denseCount==3256 && reversed==5 && largest==20,
            "stage coverage changed");
    std::cout << "Layout families: R=" << resistive << ", RC/CP=" << capacitive
              << ", dense=" << denseCount << ", max parts=" << largest << ", reversed=" << reversed << '\n';
}

void topologies() {
    for (int i=1; i<=40; ++i) {
        const auto p = good(chain(i,true));
        require(p.jumpers.size() == static_cast<std::size_t>(2+(i-1)/10), "continuation bridges");
    }
    for (int i=1; i<=32; ++i) good(parallel(i));
    // Before the seam guard each of these chains passed verify(), yet
    // four pairs faced each other across a 6.84 mm gap with 7.6 mm cans.
    for (int n : {19, 39}) {
        auto capacitors = chain(n,false);
        for (auto& part : capacitors.parts) part.kind="CP";
        const auto placed = good(capacitors);
        for (const auto& pin : placed.assignments) {
            const auto h = parse(pin.hole);
            require(h.col != 5 && h.col != 15, "can body on a facing gap column");
        }
    }
    // Arbitrary strings including "GND" name other nets, not a magic connector.
    Case bridge("a+", "RET");
    bridge.add("U.2","R","a+","GND");
    bridge.add("U.1","R","GND","RET");
    bridge.add("R.3","R","a+","L");
    bridge.add("R.4","R","L","RET");
    bridge.add("M","C","GND","L");
    good(bridge);
    std::mt19937 gen(126063);
    // The mesh inputs include cycles, fan-out, odd names, reversed lead
    // orientation, distant strips and three mixed two-lead footprints.
    for (int pass=0; pass<480; ++pass) {
        const int n = 2 + static_cast<int>(gen()%31);
        const int backbone = 1 + static_cast<int>(gen() % static_cast<unsigned>(n));
        Case v = chain(backbone,true);
        const auto key = [backbone](int i) {
            return i==0 ? std::string("IN") : i==backbone ? std::string("0") : "N" + std::to_string(i);
        };
        for (int j=backbone; j<n; ++j) {
            const auto count = static_cast<unsigned>(backbone+1);
            const int s = static_cast<int>(gen()%count);
            const int t = (s+1+static_cast<int>(gen()%(count-1)))%(backbone+1);
            v.add("T-" + std::to_string(j), (gen()%2 ? "R" : "C"), key(s),key(t));
        }
        const auto ref = good(v);
        std::shuffle(v.parts.begin(),v.parts.end(),gen);
        std::shuffle(v.pins.begin(),v.pins.end(),gen);
        require(detail::planCandidate(v.parts,v.pins) == ref, "permutation changed a mesh");
        ++permutations;
    }
}
} // namespace

int main() {
    try {
        firstTargets();
        nonpolarHighPass();
        twoStageRcLadder();
        loadedPotDivider();
        negatives();
        pilotBoundary();
        stagedRoutes();
        topologies();
        std::cout << "[PASS] bench routes=" << pilotAccepted
                  << " experimental observations=" << successful
                  << " atomic rejections=" << rejected << " wiring faults caught=" << mutations
                  << " identical permutations=" << permutations << '\n';
        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] accepted=" << successful << " rejected=" << rejected
                  << " permutations=" << permutations << ": " << e.what() << '\n';
        return EXIT_FAILURE;
    }
}
