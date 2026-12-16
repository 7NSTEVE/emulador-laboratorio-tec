#include "digital_engine.h"
#include <bit>
#include <stdexcept>
#include <algorithm>
namespace lab::digital {
using namespace std;
namespace {
constexpr Logic zero = Logic::Zero, one = Logic::One, x = Logic::X, z = Logic::Z;
Logic known(Logic v) {
    return v == z ? x : v;
}
Logic invert(Logic v) {
    return v == zero ? one : v == one ? zero : x;
}
Logic mux(Logic a, Logic b, Logic sel) {
    return a == b || sel == zero ? a : sel == one ? b : x;
}
void check(bool ok) {
    if (!ok)
        throw invalid_argument("Invalid digital component parameters");
}
optional<uint64_t> number(const Bits &v) {
    check(v.size() <= 64);
    uint64_t a = 0;
    for (auto b = v.rbegin(); b != v.rend(); ++b) {
        if (known(*b) == x)
            return {};
        a = (a << 1) | (*b == one);
    }
    return a;
}
Bits bits(uint64_t n, unsigned width) {
    check(width >= 1 && width <= 64);
    Bits b(width);
    for (unsigned i = 0; i < width; ++i)
        b[i] = logic((n >> i) & 1);
    return b;
}
} // namespace
Logic logic(bool v) {
    return v ? one : zero;
}
Logic gate(Gate op, const Bits &v) {
    check(!v.empty());
    if (op == Gate::Mux) {
        check(v.size() == 3);
        return mux(v[0], v[1], v[2]);
    }
    if (op == Gate::TriState) {
        check(v.size() == 2);
        return mux(z, v[0], v[1]);
    }
    if (op == Gate::Resolve) {
        Logic a = z;
        for (auto b : v) {
            if (b != z) {
                if (a != z && a != b)
                    return x;
                a = b;
            }
        }
        return a;
    }
    if (op == Gate::Not || op == Gate::Buffer) {
        check(v.size() == 1);
        return op == Gate::Not ? invert(v[0]) : known(v[0]);
    }
    bool andOp = op == Gate::And || op == Gate::Nand, orOp = op == Gate::Or || op == Gate::Nor;
    Logic r = andOp ? one : zero;
    for (auto b : v) {
        if (andOp)
            r = mux(zero, r, known(b));
        else if (orOp)
            r = mux(r, one, known(b));
        else
            r = mux(r, invert(r), known(b));
    }
    return op == Gate::Nand || op == Gate::Nor || op == Gate::Xnor ? invert(r) : r;
}
Bits demux(Logic d, const Bits &a) {
    check(a.size() <= 16);
    Bits out(size_t{1} << a.size(), d);
    for (size_t i = 0; i < out.size(); ++i)
        for (size_t k = 0; k < a.size(); ++k)
            out[i] = gate(Gate::And, {out[i], (i >> k) & 1 ? a[k] : invert(a[k])});
    return out;
}
Bits decode(const Bits &a) {
    return demux(one, a);
}
Bits ls283(const Bits &a, const Bits &b, Logic c) {
    check(a.size() == 4 && b.size() == 4);
    Bits y;
    for (unsigned i = 0; i < 4; ++i) {
        y.push_back(gate(Gate::Xor, {a[i], b[i], c}));
        c = gate(Gate::Or,
                 {gate(Gate::And, {a[i], b[i]}), gate(Gate::And, {a[i], c}), gate(Gate::And, {b[i], c})});
    }
    y.push_back(c);
    return y;
}
Bits ls47(const Bits &b) {
    check(b.size() == 4);
    static const vector<uint64_t> table = {0x40, 0x79, 0x24, 0x30, 0x19, 0x12, 0x02, 0x78,
                                           0x00, 0x10, 0x27, 0x33, 0x1d, 0x31, 0x07, 0x7f};
    return rom(table, b, 7);
}
Bits rom(const vector<uint64_t> &t, const Bits &a, unsigned w) {
    check(w >= 1 && w <= 64);
    auto idx = number(a);
    return idx && *idx < t.size() ? bits(t[*idx], w) : Bits(w, x);
}
Ls193Outputs Ls193Counter::sample(Logic cpu, Logic cpd, Logic mr, Logic pl_n, const Bits &d) {
    if (state.size() != 4)
        state.assign(4, x);
    const Logic kCpu = known(cpu);
    const Logic kCpd = known(cpd);
    const Logic kMr = known(mr);
    const Logic kPln = known(pl_n);
    const bool riseUp = prevCpu == zero && kCpu == one;
    const bool riseDown = prevCpd == zero && kCpd == one;
    prevCpu = kCpu;
    prevCpd = kCpd;

    Bits n = state;
    if (kMr == one) {
        n.assign(4, zero);
    } else if (kMr == zero) {
        if (kPln == zero) {
            for (unsigned i = 0; i < 4; ++i)
                n[i] = i < d.size() ? known(d[i]) : zero;
        } else if (kPln == one) {
            if (riseUp && kCpd == one) {
                auto v = number(state);
                n = v ? bits((*v + 1u) & 0xFu, 4) : Bits(4, x);
            } else if (riseDown && kCpu == one) {
                auto v = number(state);
                n = v ? bits((*v + 15u) & 0xFu, 4) : Bits(4, x);
            }
        } else {
            n.assign(4, x);
        }
    } else {
        n.assign(4, x);
    }
    state = n;

    // TCU (active low): LOW when Q == 15 (1111) and CPU == LOW
    // TCD (active low): LOW when Q == 0  (0000) and CPD == LOW
    auto v = number(state);
    Logic tcu = one;
    Logic tcd = one;
    if (!v || kCpu == x) {
        tcu = (kCpu == one) ? one : x;
    } else {
        tcu = (*v == 15u && kCpu == zero) ? zero : one;
    }
    if (!v || kCpd == x) {
        tcd = (kCpd == one) ? one : x;
    } else {
        tcd = (*v == 0u && kCpd == zero) ? zero : one;
    }
    return {state, tcu, tcd};
}
Bits Sequential::sample(Logic clk, Logic rst, const Bits &data, Logic ld) {
    check(width >= 1 && width <= 64);
    if (state.empty())
        state.assign(width, x);
    check(state.size() == width);
    bool rise = previous == zero && clk == one;
    bool ambiguous = (previous == zero && known(clk) == x) || (known(previous) == x && clk == one);
    previous = clk;
    Bits n = state;
    if ((rise || ambiguous) && rst != one) {
        if (kind == Sequence::Gray || kind == Sequence::Binary) {
            auto v = number(state);
            if (v)
                n = bits(*v + 1, width);
            else {
                // Preserve every known bit that is independent of an uncertain
                // carry. A partially unknown counter still advances on a clock.
                Logic carry = one;
                for (unsigned i = 0; i < width; ++i) {
                    n[i] = gate(Gate::Xor, {state[i], carry});
                    carry = gate(Gate::And, {state[i], carry});
                }
            }
        } else if (kind == Sequence::Fsm) {
            check(!data.empty());
            auto a = state;
            a.insert(a.begin(), data[0]);
            n = rom(table, a, width);
        } else if (kind == Sequence::Shift) {
            check(data.size() >= 1 && (ld == zero || data.size() > width));
            for (unsigned i = 0; i < width; ++i)
                n[i] = mux(i ? state[i - 1] : known(data[0]), ld == zero ? x : known(data[i + 1]), ld);
        } else {
            check(data.size() >= width * (kind == Sequence::JK ? 2u : 1u));
            for (unsigned i = 0; i < width; ++i) {
                if (kind == Sequence::D)
                    n[i] = known(data[i]);
                else if (kind == Sequence::JK)
                    n[i] = mux(known(data[i]), invert(data[width + i]), state[i]);
                else
                    n[i] = mux(state[i], invert(state[i]), data[i]);
            }
        }
    }
    for (unsigned i = 0; i < width; ++i) {
        if (ambiguous)
            n[i] = mux(state[i], n[i], x);
        if (asyncReset || rise || ambiguous)
            n[i] = mux(n[i], zero, ambiguous && !asyncReset && rst == one ? x : rst);
    }
    state = n;
    if (kind == Sequence::Gray)
        for (unsigned i = 0; i + 1 < width; ++i)
            n[i] = gate(Gate::Xor, {state[i], state[i + 1]});
    return n;
}
void MixerP2::tick(const MixerInputs &i, bool second) {
    check(i.seconds <= 127);
    alarm = state > Empty;
    pst = tm = false;
    if (alarm || i.stop) {
        state = Init;
        remaining = 0;
        return;
    }
    switch (state) {
    case Init:
        if (i.start)
            state = Fill1;
        break;
    case Fill1:
        if (i.l1)
            state = Fill2;
        break;
    case Fill2:
        if (i.l2)
            state = i.threeIngredients ? Fill3 : Mix;
        break;
    case Fill3:
        if (i.l3)
            state = Mix;
        break;
    case Mix:
        if (!remaining)
            state = Empty;
        else if (second) {
            tm = true;
            --remaining;
        }
        return;
    case Empty:
        if (i.l0)
            state = Init;
        break;
    }
    if (state == Mix) {
        pst = true;
        remaining = i.seconds;
    }
}
array<bool, 5> MixerP2::outputs() const {
    return {state == Fill1, state == Fill2, state == Fill3, state == Empty, state == Mix};
}
map<string, double> MixerP2::unoInputs() const {
    auto o = outputs();
    map<string, double> pins;
    size_t i = 0;
    for (auto name : {"D8", "D11", "D12", "D13", "D4"})
        pins[name] = o[i++] ? 5. : 0.;
    for (unsigned k = 0; k < 7; ++k) {
        string name = k < 4 ? "A" + to_string(3 - k) : k == 4 ? "D7" : k == 5 ? "D2" : "D0";
        pins[name] = (remaining & (1u << (6 - k))) ? 5. : 0.;
    }
    return pins;
}
namespace {
enum Action : unsigned { Hold, Load, Sum, Shift };
struct Micro {
    Action action;
    MultiplierP3::State next;
};
constexpr auto microcode = [] {
    using M = MultiplierP3;
    // Address = state[2:0] : G : Q0 : Z
    array<Micro, 64> romWords{};
    for (unsigned flags = 0; flags < 8; ++flags) {
        romWords[M::Idle * 8 + flags] = {Hold, (flags & 4) ? M::Init : M::Idle};
        romWords[M::Init * 8 + flags] = {Load, M::Mul0};
        romWords[M::Mul0 * 8 + flags] = {Hold, (flags & 2) ? M::Add : M::Mul1};
        romWords[M::Add * 8 + flags] = {Sum, M::Mul1};
        romWords[M::Mul1 * 8 + flags] = {Shift, (flags & 1) ? M::Idle : M::Mul0};
    }
    return romWords;
}();
} // namespace
void MultiplierP3::tick(bool go, unsigned opB, unsigned opQ) {
    check(opB < 32 && opQ < 32 && state <= Mul1);
    if (state == Idle && go) {
        b = opB;
        q = opQ;
        done = false;
        cycles = 0;
        trace = {};
    }
    Micro cmd{};
    if (control == Control::Microcode) {
        cmd = microcode[state * 8 + unsigned(go) * 4 + (q & 1) * 2 + unsigned(p == 0)];
    } else {
        switch (state) {
        case Idle:
            cmd = {Hold, go ? Init : Idle};
            break;
        case Init:
            cmd = {Load, Mul0};
            break;
        case Mul0:
            cmd = {Hold, (q & 1) ? Add : Mul1};
            break;
        case Add:
            cmd = {Sum, Mul1};
            break;
        case Mul1:
            cmd = {Shift, p ? Mul0 : Idle};
            break;
        }
    }
    switch (cmd.action) {
    case Hold:
        break;
    case Load:
        a = carry = 0;
        p = 4;
        break;
    case Sum:
        carry = (a + b) >> 5;
        a = (a + b) & 31;
        break;
    case Shift:
        q = (q >> 1) | ((a & 1) << 4);
        a = (a >> 1) | (carry << 4);
        carry = 0;
        done = p == 0;
        p = (p - 1) & 7;
        break;
    }
    state = cmd.next;
    ++cycles;
    trace.endTime = cycles;
    unsigned i = 0;
    auto record = [&](const string &name, unsigned width, unsigned value) {
        if (trace.channels.size() == i)
            trace.channels.push_back({"p3." + name, width});
        trace.channels[i++].record(cycles, binary(value, width));
    };
    record("state", 3, state);
    record("A", 5, a);
    record("B", 5, b);
    record("Q", 5, q);
    record("C", 1, carry);
    record("P", 3, p);
    record("done", 1, done);
    record("product", 10, product());
}
void ShiftMultiplier::start(uint32_t a, uint32_t b) {
    accumulator = 0;
    shifted = a;
    remaining = b;
    count = 32;
    state = State::AddShift;
}
void ShiftMultiplier::tick() {
    if (state != State::AddShift)
        return;
    if (remaining & 1)
        accumulator += shifted;
    remaining >>= 1;
    shifted <<= 1;
    if (!--count)
        state = State::Done;
}
void DigitalCircuit::addGate(const string &name, Gate op, Names in, uint64_t delay) {
    elements.push_back({name, op, move(in), delay});
    queue[now];
}
void DigitalCircuit::addRegister(const string &name, Sequential dev, Names data, string clk, string rst,
                                 string ld) {
    Element el;
    el.output = name;
    el.inputs = move(data);
    el.seq = move(dev);
    el.clk = move(clk);
    el.rst = move(rst);
    el.load = move(ld);
    elements.push_back(move(el));
    queue[now];
}
void DigitalCircuit::addLs193(const string &prefix, string cpu, string cpd, string mr,
                              string pl_n, Names data, string tcuOut, string tcdOut) {
    Element el;
    el.output = prefix;
    el.inputs = move(data);
    el.ls193 = Ls193Counter{};
    el.clk = move(cpu);
    el.cpd = move(cpd);
    el.rst = move(mr);
    el.load = move(pl_n);
    el.tcuOut = move(tcuOut);
    el.tcdOut = move(tcdOut);
    elements.push_back(move(el));
    queue[now];
}
void DigitalCircuit::addRom(const string &name, unsigned width, Names addr, vector<uint64_t> table) {
    check(!table.empty());
    Element el;
    el.output = name;
    el.inputs = move(addr);
    el.table = move(table);
    el.width = width;
    elements.push_back(move(el));
    queue[now];
}
void DigitalCircuit::drive(const string &name, Logic v, uint64_t t) {
    check(t >= now && !name.empty());
    queue[t][name] = v;
}
Logic DigitalCircuit::read(const string &name) const {
    auto it = nets.find(name);
    return it == nets.end() ? x : it->second;
}
uint64_t DigitalCircuit::bus(const string &prefix, unsigned width) const {
    check(width >= 1 && width <= 64);
    Bits v;
    for (unsigned i = 0; i < width; ++i)
        v.push_back(read(prefix + to_string(i)));
    auto n = number(v);
    if (!n)
        throw runtime_error("Indeterminate bus");
    return *n;
}
void DigitalCircuit::run(uint64_t end) {
    check(end >= now);
    unsigned budget = 1000000;
    while (!queue.empty() && queue.begin()->first <= end) {
        if (!--budget)
            throw runtime_error("Digital oscillation/event limit");
        auto e = queue.extract(queue.begin());
        now = e.key();
        for (auto &[name, v] : e.mapped()) {
            nets[name] = v;
            auto &s = waves[name];
            s.name = "bench." + name;
            s.record(now, string(1, "01xz"[int(v)]));
        }
        for (auto &part : elements) {
            Bits a;
            for (auto &in : part.inputs)
                a.push_back(read(in));
            Bits y;
            if (part.ls193) {
                const Logic cpuV = part.clk.empty() ? one : read(part.clk);
                const Logic cpdV = part.cpd.empty() ? one : read(part.cpd);
                const Logic mrV  = part.rst.empty() ? zero : read(part.rst);
                const Logic plnV = part.load.empty() ? one : read(part.load);
                const auto res = part.ls193->sample(cpuV, cpdV, mrV, plnV, a);
                y = res.q;
                auto emitSpecial = [&](const string &netName, Logic val) {
                    if (netName.empty()) return;
                    if (read(netName) == val && nets.contains(netName)) return;
                    drive(netName, val, now);
                };
                emitSpecial(part.tcuOut, res.tcu);
                emitSpecial(part.tcdOut, res.tcd);
            } else if (part.seq)
                y = part.seq->sample(read(part.clk), read(part.rst), a,
                                     part.load.empty() ? zero : read(part.load));
            else if (!part.table.empty())
                y = rom(part.table, a, part.width);
            else
                y = {gate(part.op, a)};
            for (size_t i = 0; i < y.size(); ++i) {
                auto n = part.output + (part.seq || part.ls193 || !part.table.empty() ? to_string(i) : "");
                if (read(n) == y[i] && nets.contains(n) && !part.delay)
                    continue;
                if (part.delay) {
                    // Transport delay: propagate each new input-derived output, even for short pulses.
                    auto key = "~" + n;
                    if (read(key) == y[i] && nets.contains(key))
                        continue;
                    nets[key] = y[i];
                    check(now <= UINT64_MAX - part.delay);
                }
                drive(n, y[i], now + part.delay);
            }
        }
    }
    now = end;
}
string DigitalCircuit::vcd() const {
    VcdTrace t;
    t.endTime = now;
    for (auto &[_, s] : waves)
        t.channels.push_back(s);
    return t.serialize();
}
DigitalCircuit DigitalCircuit::grayCounter(unsigned width) {
    DigitalCircuit c;
    c.addRegister("q", {Sequence::Gray, width});
    return c;
}
DigitalCircuit DigitalCircuit::minimumFsm() {
    DigitalCircuit c;
    c.addRegister("q", {Sequence::Fsm, 2, true, {0, 1, 2, 1, 0, 3, 2, 1}}, {"in"});
    c.addGate("detected", Gate::And, {"q0", "q1"});
    return c;
}
DigitalCircuit DigitalCircuit::timer(unsigned ticks) {
    check(ticks > 0 && ticks <= 32767);
    DigitalCircuit c;
    Sequential dev{Sequence::Fsm, static_cast<unsigned>(bit_width(ticks))};
    for (unsigned i = 0; i <= ticks; ++i) {
        dev.table.push_back(i);
        dev.table.push_back(min(ticks, i + 1));
    }
    Names in;
    for (unsigned i = 0; i < dev.width; ++i)
        in.push_back("q" + to_string(i));
    vector<uint64_t> lut(ticks + 1);
    lut.back() = 1;
    c.addRegister("q", dev, {"enable"});
    c.addRom("done", 1, in, lut);
    return c;
}
} // namespace lab::digital
