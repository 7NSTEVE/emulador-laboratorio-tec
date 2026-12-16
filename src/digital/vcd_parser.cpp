#include "vcd_parser.h"
#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>
#include <map>
#include <cmath>
namespace lab::digital {
using namespace std;
namespace {
[[noreturn]] void fail(const string &msg) {
    throw runtime_error("VCD: " + msg);
}
uint64_t number(const string &token) {
    uint64_t x{};
    auto r = from_chars(token.data(), token.data() + token.size(), x);
    if (r.ec != errc{} || r.ptr != token.data() + token.size())
        fail("invalid unsigned integer " + token);
    return x;
}
void scale(const string &t) {
    auto p = t.find_first_not_of("0123456789");
    auto num = t.substr(0, p);
    if ((num != "1" && num != "10" && num != "100") || p == string::npos)
        fail("invalid timescale");
    auto unit = t.substr(p);
    if (unit != "s" && unit != "ms" && unit != "us" && unit != "ns" && unit != "ps" && unit != "fs")
        fail("invalid time unit");
}
bool isReal(const VcdSignal &s) {
    return s.type == "real" || s.type == "realtime";
}
void validateId(const string &id) {
    if (id.empty() || any_of(id.begin(), id.end(), [](unsigned char c) { return c < 33 || c > 126; }))
        fail("invalid identifier code");
}
void validateAlias(const VcdSignal &original, const VcdSignal &alias) {
    // The same net may be declared reg at the source and wire at its consumer.
    if (original.width != alias.width || isReal(original) != isReal(alias))
        fail("inconsistent alias width or value kind");
}
} // namespace
string binary(uint64_t x, unsigned n) {
    if (n < 1 || n > 64)
        fail("numeric width not 1..64");
    string s(n, '0');
    for (unsigned i = 0; i < n; ++i)
        if ((x >> i) & 1)
            s[n - i - 1] = '1';
    return s;
}
string VcdSignal::at(uint64_t t) const {
    auto p = upper_bound(changes.begin(), changes.end(), t,
                         [](auto time, const auto &e) { return time < e.time; });
    return p == changes.begin() ? string(width, 'x') : prev(p)->value;
}
optional<uint64_t> VcdSignal::lastUnsigned() const {
    if (changes.empty() || isReal(*this) || width == 0 || width > 64)
        return {};
    const auto &v = changes.back().value;
    if (v.size() != width)
        return {};
    uint64_t value{};
    const auto result = from_chars(v.data(), v.data() + v.size(), value, 2);
    if (result.ec != errc{} || result.ptr != v.data() + v.size())
        return {};
    return value;
}
void VcdSignal::record(uint64_t t, const string &v) {
    if (!changes.empty() && changes.back().time > t)
        fail("time went backwards");
    if (changes.empty() || changes.back().value != v)
        changes.push_back({t, v});
}
const VcdSignal &VcdTrace::find(const string &name) const {
    for (auto &s : channels)
        if (s.name == name)
            return s;
    fail("unknown signal " + name);
}
VcdTrace parseVcd(const string &text) {
    if (text.size() > (64u << 20))
        fail("input too large");
    VcdTrace out;
    vector<string> scope;
    map<string, vector<size_t>> ids;
    istringstream f(text);
    string tok;
    bool header = true, dump = false;
    size_t budget = 128u << 20;
    auto pop = [&]() {
        string t;
        if (!(f >> t))
            fail("unexpected EOF");
        return t;
    };
    auto end = [&]() {
        if (pop() != "$end")
            fail("expected $end");
    };
    while (f >> tok) {
        if (tok == "$date" || tok == "$version" || tok == "$comment") {
            while (pop() != "$end") {
            }
            continue;
        }
        if (header) {
            if (tok == "$timescale") {
                string s;
                for (string a = pop(); a != "$end"; a = pop())
                    s += a;
                scale(s);
                out.timescale = s;
            } else if (tok == "$scope") {
                pop();
                scope.push_back(pop());
                if (scope.size() > 256)
                    fail("scope nesting");
                end();
            } else if (tok == "$upscope") {
                if (scope.empty())
                    fail("scope underflow");
                scope.pop_back();
                end();
            } else if (tok == "$var") {
                VcdSignal s;
                s.type = pop();
                auto n = number(pop());
                if (!n || n > 65536 || out.channels.size() >= 65536)
                    fail("signal limit");
                s.width = unsigned(n);
                s.id = pop();
                validateId(s.id);
                for (auto &level : scope) {
                    s.name += level + ".";
                    if (s.name.size() > 4096)
                        fail("scope path too long");
                }
                s.name += pop();
                auto tail = pop();
                if (tail != "$end") {
                    s.range = tail;
                    end();
                }
                auto &a = ids[s.id];
                if (!a.empty())
                    validateAlias(out.channels[a.front()], s);
                a.push_back(out.channels.size());
                out.channels.push_back(s);
            } else if (tok == "$enddefinitions") {
                if (!scope.empty())
                    fail("unclosed scope");
                header = false;
                end();
            } else
                fail("unexpected declaration " + tok);
            continue;
        }
        if (tok == "$dumpvars" || tok == "$dumpall" || tok == "$dumpon" || tok == "$dumpoff") {
            if (dump)
                fail("nested dump");
            dump = true;
            continue;
        }
        if (tok == "$end" && dump) {
            dump = false;
            continue;
        }
        if (tok[0] == '#') {
            auto t = number(tok.substr(1));
            if (t < out.endTime)
                fail("nonmonotonic timestamp");
            out.endTime = t;
            continue;
        }
        bool vec = tok[0] == 'b' || tok[0] == 'B', real = tok[0] == 'r' || tok[0] == 'R';
        auto id = vec || real ? pop() : tok.substr(1);
        auto v = vec || real ? tok.substr(1) : tok.substr(0, 1);
        if (!ids.contains(id) || v.empty())
            fail("invalid value or unknown id " + id);
        if (real) {
            double x;
            auto r = from_chars(v.data(), v.data() + v.size(), x);
            if (r.ec != errc{} || r.ptr != v.data() + v.size() || !isfinite(x))
                fail("invalid real");
        } else {
            for (auto &c : v) {
                if (c == 'X' || c == 'Z')
                    c = char(c - 'A' + 'a');
                if (c != '0' && c != '1' && c != 'x' && c != 'z')
                    fail("invalid bit");
            }
        }
        for (auto i : ids.at(id)) {
            auto &s = out.channels[i];
            if (real != isReal(s))
                fail("wrong value kind");
            if (!real) {
                if (v.size() > s.width || (!vec && s.width != 1))
                    fail("signal width mismatch");
                v.insert(0, s.width - v.size(), v[0] == '1' ? '0' : v[0]);
            }
            if (budget < v.size() + 48)
                fail("trace too large");
            budget -= v.size() + 48;
            s.record(out.endTime, v);
        }
    }
    if (header || dump || out.channels.empty())
        fail("incomplete input");
    return out;
}
string VcdTrace::serialize() const {
    scale(timescale);
    ostringstream o;
    o << "$timescale " << timescale << " $end\n";
    vector<string> scope;
    map<uint64_t, vector<string>> rows;
    // Preserve imported identifier codes (including ports aliased across scopes).
    // Reserve all codes before assigning fresh ones to locally generated signals.
    map<string, size_t> owners;
    for (size_t i = 0; i < channels.size(); ++i) {
        const auto &s = channels[i];
        if (s.id.empty())
            continue;
        validateId(s.id);
        auto [entry, first] = owners.emplace(s.id, i);
        if (!first) {
            const auto &original = channels[entry->second];
            validateAlias(original, s);
            if (!equal(original.changes.begin(), original.changes.end(), s.changes.begin(), s.changes.end(),
                       [](const VcdChange &a, const VcdChange &b) {
                           return a.time == b.time && a.value == b.value;
                       }))
                fail("conflicting changes for aliased identifier " + s.id);
        }
    }
    size_t nextId = 0;
    for (size_t i = 0; i < channels.size(); ++i) {
        auto &s = channels[i];
        string id = s.id;
        if (id.empty()) {
            do {
                id = "n" + to_string(nextId++);
            } while (owners.contains(id));
        }
        istringstream n(s.name);
        vector<string> levels;
        string seg;
        while (getline(n, seg, '.'))
            levels.push_back(seg);
        if (levels.empty() || s.name.find_first_of(" \t\r\n") != string::npos)
            fail("invalid reference");
        string name = levels.back();
        levels.pop_back();
        if (levels.empty())
            levels.push_back("bench");
        size_t shared = 0;
        while (shared < levels.size() && shared < scope.size() && levels[shared] == scope[shared])
            ++shared;
        while (scope.size() > shared) {
            o << "$upscope $end\n";
            scope.pop_back();
        }
        for (; shared < levels.size(); ++shared) {
            o << "$scope module " << levels[shared] << " $end\n";
            scope.push_back(levels[shared]);
        }
        o << "$var " << s.type << " " << s.width << " " << id << " " << name << " " << s.range << " $end\n";
        if (!s.id.empty() && owners.at(s.id) != i)
            continue; // One sequence of changes per identifier, not one per alias.
        for (auto &e : s.changes) {
            if (e.time > endTime)
                fail("change after trace end");
            auto real = isReal(s);
            rows[e.time].push_back((real           ? "r" + e.value + " "
                                    : s.width == 1 ? e.value
                                                   : "b" + e.value + " ") +
                                   id);
        }
    }
    while (!scope.empty()) {
        o << "$upscope $end\n";
        scope.pop_back();
    }
    o << "$enddefinitions $end\n";
    rows[0];
    rows[endTime];
    for (auto &[t, events] : rows) {
        o << "#" << t << "\n";
        if (t == 0)
            o << "$dumpvars\n";
        for (auto &ev : events)
            o << ev << "\n";
        if (t == 0)
            o << "$end\n";
    }
    return o.str();
}
} // namespace lab::digital
