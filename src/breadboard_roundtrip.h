#pragma once
#include "breadboard_verify.h"
#include "lab_circuit.h"
#include <cmath>
#include <optional>
#include <limits>

namespace lab::breadboard {

using ValuesSI = std::map<std::string, double>;
enum class ValueCheck { Exact, JsonRoundTrip };
enum class LayoutPolicy { Standard, IndependentR };

struct BuildRequest {
    std::vector<Component> elements;
    std::vector<PinNet> pins;
    ValuesSI valuesSI;
    double volts = 0.0;
    double limitAmps = 0.0;
    LayoutPolicy layout = LayoutPolicy::Standard;
    bool operator==(const BuildRequest&) const = default;
};

struct BuildCandidate {
    Verification status;
    Plan route;
    std::optional<LabBenchState> bench;
};

namespace verify_detail {
// benchStateToJson emits 15 significant decimal digits. 32 eps (~7.11e-15)
// covers decimal formatting and parsing, not component tolerance.
inline constexpr double jsonEpsilon = 32.0 * std::numeric_limits<double>::epsilon();
inline bool valueMatches(double v, double target, ValueCheck mode) {
    if (!std::isfinite(v) || !std::isfinite(target) || v <= 0 || target <= 0) return false;
    return v == target || (mode == ValueCheck::JsonRoundTrip &&
                           std::abs(v - target) <= jsonEpsilon * target);
}
inline bool externalLoads(const LabBenchState& st) {
    return !st.externalPinVoltages.empty() || !st.externalPinResistances.empty() ||
           !st.dmm.probeR.empty() || !st.dmm.probeB.empty() ||
           (st.dmm2.installed && (!st.dmm2.probeR.empty() || !st.dmm2.probeB.empty())) ||
           !st.scope.tip1.empty() || !st.scope.gnd1.empty() ||
           !st.scope.tip2.empty() || !st.scope.gnd2.empty();
}
inline std::string foldedId(const std::string& id) {
    if (id.empty() || id.size() > 48) return {};
    std::string result;
    for (char c : id) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != '_') return {};
        result += c;
    }
    return result;
}
inline Verification validateValues(const std::vector<Component>& parts, const ValuesSI& intended) {
    if (intended.size() != parts.size()) return reject("values", "Falta o sobra un valor en unidades SI.");
    std::set<std::string> ids;
    for (const auto& p : parts) {
        auto key = foldedId(p.id);
        if (key.empty() || !ids.insert(key).second || key.starts_with("PSU_") ||
            key.starts_with("GEN_") || key.starts_with("DMM_") || key.starts_with("SC1_") ||
            key.starts_with("SC2_"))
            return reject("component_id", "Referencia de componente ambigua o no admitida: " + p.id);
        // The circuit model stamps A-W and W-B as two named resistors.
        if (p.kind == "POT" && (!ids.insert(key + "_A").second || !ids.insert(key + "_B").second))
            return reject("component_id", "Una referencia coincide con la pista de " + p.id + ".");
        auto it = intended.find(p.id);
        if (it == intended.end() || !std::isfinite(it->second) || it->second <= 0 ||
            (p.kind == "R" && it->second < 1.e-3) || (p.kind == "POT" && it->second < 2.e-3))
            return reject("value", "Valor SI ausente, no finito o fuera del modelo: " + p.id);
    }
    return {true, "ok", {}};
}
} // namespace verify_detail

[[nodiscard]] inline bool emptyForSchematic(const LabBenchState& st) {
    return st.comps.empty() && st.wires.empty() && !verify_detail::externalLoads(st);
}

// Reconstruct the observed pin partition from the actual bench. Do not reuse
// the planner's assignments here. No wire colour or component count is an LVS.
[[nodiscard]] inline Verification verifyBench(const std::vector<Component>& parts,
                                              const std::vector<PinNet>& pins,
                                              const LabBenchState& bench,
                                              const ValuesSI& intendedSI,
                                              ValueCheck mode = ValueCheck::Exact) {
    using namespace verify_detail;
    if (auto v = validateValues(parts, intendedSI); !v.ok) return v;
    if (externalLoads(bench)) return reject("extra_terminal", "Hay puntas u otras cargas ajenas al esquema.");
    if (bench.psu.mode != 0 || !bench.psu.ch1On || bench.psu.rippleVrms != 0.0)
        return reject("source", "Se requiere CH1 independiente de corriente continua.");
    if (bench.comps.size() != parts.size()) return reject("parts", "Falta o sobra un componente en el banco.");

    std::map<std::string, std::string> expectedKind;
    for (const auto& p : parts) expectedKind.emplace(p.id, p.kind);
    Plan observed;
    observed.ok = true;
    std::set<std::string> ids;
    for (const auto& part : bench.comps) {
        const auto found = expectedKind.find(part.id);
        if (found == expectedKind.end() || found->second != part.kind || !ids.insert(foldedId(part.id)).second)
            return reject("part", "Pieza no prevista, duplicada o de otro tipo: " + part.id);
        if ((part.kind != "POT" && !part.c.empty()) || !part.d.empty() || !part.e.empty())
            return reject("extra_terminal", "Hay terminales adicionales: " + part.id);
        if (part.pinADisconnected || part.pinBDisconnected || !part.lifted.empty() || !part.failure.empty())
            return reject("disconnected", "Pieza dañada o con patilla desconectada: " + part.id);
        const double value = intendedSI.at(part.id);
        if (!valueMatches(part.actual, value, mode) || !valueMatches(part.nominal, value, mode))
            return reject("value_mismatch", "Cambió el valor nominal o efectivo de " + part.id + ".");
        observed.assignments.push_back({part.id, "a", part.a});
        observed.assignments.push_back({part.id, "b", part.b});
        if (part.kind == "POT") {
            if (part.c.empty()) return reject("missing_pin", "Falta el contacto del cursor " + part.id + ".c.");
            if (!std::isfinite(part.potPos) || part.potPos < 0. || part.potPos > 1.)
                return reject("pot_position", "Posición del cursor inválida: " + part.id);
            observed.assignments.push_back({part.id, "c", part.c});
        }
    }
    for (const auto& w : bench.wires) {
        const auto key = foldedId(w.id);
        if (key.empty() || !ids.insert(key).second) return reject("wire_id", "Referencia de cable ambigua: " + w.id);
        observed.jumpers.push_back({w.a, w.b, {}});
    }
    if (auto predicted = verify(parts, pins, observed); !predicted.ok) return predicted;
    return check(parts, pins, observed, [](const std::string& end) { return lab::rawNetOfEndpoint(end); });
}

namespace detail {
// Optional family: two or more paths between the supply terminals. They
// share NO internal nodes. Neither the research layout nor guessed physical
// contacts are used. The ordinary chain/bridge policy remains unchanged.
// Keep this on the same electrical, serialization and history path.
[[nodiscard]] inline Plan branchLayout(const std::vector<Component>& parts,
                                       const std::vector<PinNet>& pins) {
    if (const auto graph=planCandidate(parts,pins); !graph.ok) return graph;
    if (parts.size()<2 || parts.size()>8)
        return manual("branch_size","Ramas R admite de dos a ocho resistores en total.");
    struct Ends { std::string a,b; };
    std::map<std::string,Ends> edges;
    for (const auto& p:parts) {
        if (p.kind!="R") return manual("branch_kind","Ramas R solo admite resistores.");
        edges.emplace(p.id,Ends{});
    }
    std::string plus,minus;
    for (const auto& p:pins) {
        if (p.id=="PSU_CH1_POS") plus=p.net;
        else if (p.id=="PSU_CH1_NEG") minus=p.net;
        else {
            auto& edge=edges.at(p.id);
            (p.pin=="a" ? edge.a : edge.b)=p.net;
        }
    }
    std::map<std::string,std::vector<std::string>> reach;
    for (const auto& [id,e]:edges) {
        reach[e.a].push_back(id);
        reach[e.b].push_back(id);
    }
    const auto unsupported=[] {
        return manual("branch_shape","Se requieren al menos dos ramas independientes, de CH1+ a CH1−. No una nodos intermedios.");
    };
    if (reach[plus].size()<2 || reach[plus].size()!=reach[minus].size()) return unsupported();
    for (const auto& [node,incident]:reach)
        if (node!=plus && node!=minus && incident.size()!=2) return unsupported();

    using Leg=std::vector<StagePart>;
    std::vector<Leg> legs;
    std::set<std::string> used;
    for (auto next:reach.at(plus)) {
        auto at=plus;
        Leg leg;
        for (;;) {
            if (!used.insert(next).second) return unsupported();
            const auto& edge=edges.at(next);
            const bool forward=edge.a==at;
            leg.push_back({next,forward});
            at=forward ? edge.b : edge.a;
            if (at==minus) break;
            if (at==plus) return unsupported();
            const auto& ends=reach.at(at);
            next=ends[0]==next ? ends[1] : ends[0];
        }
        legs.push_back(std::move(leg));
    }
    if (used.size()!=parts.size()) return unsupported();
    // Keep the PSU leads close together. Longest-first would put the two
    // jackets through one another for e.g. seven resistors versus one.
    // Ties preserve the sorted first reference, not insertion or net order.
    std::stable_sort(legs.begin(),legs.end(),[](const Leg& a,const Leg& b) {
        return a.size()<b.size();
    });
    const int span=6*int(parts.size())+2*(int(legs.size())-1); // 62 maximum
    int row=std::max(0,26-span/2)+span;
    Plan result;
    std::string red="PSU_CH1_POS",black="PSU_CH1_NEG";
    const auto connect=[&](bool positive,int leadLane) {
        auto& previous=positive ? red : black;
        // Every branch end has three disjoint possible insertions. The
        // component and incoming cable take the edges, outgoing takes #2.
        result.jumpers.push_back({previous,seat(4-leadLane,row),positive?"0":"1"});
        previous=seat(2,row);
    };
    bool reverse=false;
    for (auto& leg:legs) {
        if (reverse) std::reverse(leg.begin(),leg.end());
        int lane=4;
        connect(!reverse,lane);
        for (const auto& component:leg) {
            const bool first=component.fromA!=reverse;
            result.assignments.push_back({component.id,"a",seat(lane,first?row:row-6)});
            result.assignments.push_back({component.id,"b",seat(lane,first?row-6:row)});
            row-=6;
            lane=4-lane;
        }
        connect(reverse,4-lane);
        row-=2;
        reverse=!reverse;
    }
    result.ok=true;
    return result;
}
} // namespace detail

// A failure carries no partial bench. Ownership passes to the caller only
// after validation; preview and stale requests cannot change the live state.
[[nodiscard]] inline BuildCandidate prepareSchematic(const BuildRequest& request,
                                                     const LabBenchState& current) {
    using namespace verify_detail;
    const auto fail = [](Verification v) { return BuildCandidate{std::move(v), {}, std::nullopt}; };
    if (!emptyForSchematic(current))
        return fail(reject("bench_not_empty", "El banco tiene piezas, cables o sondas. Guarde su trabajo y deje el banco vacío."));
    if (!std::isfinite(request.volts) || request.volts < 0.0 || request.volts > 32.0 ||
        !std::isfinite(request.limitAmps) || request.limitAmps < .01 || request.limitAmps > 3.0)
        return fail(reject("source_range", "CH1 admite 0 a 32 V y el modelo limita entre 0,01 y 3 A."));
    if (auto v = validateValues(request.elements, request.valuesSI); !v.ok) return fail(std::move(v));
    auto routed = request.layout==LayoutPolicy::IndependentR
        ? detail::branchLayout(request.elements,request.pins) : plan(request.elements,request.pins);
    if (!routed.ok) return fail(reject(routed.code, routed.message));
    if (auto v = verify(request.elements, request.pins, routed); !v.ok) return fail(std::move(v));

    LabBenchState next = current;
    next.presetId = 12; // same base as a manual assembly on the empty bench
    next.tecLabId.clear();
    next.psu.mode = 0;
    next.psu.on = false;
    next.psu.ch1On = true;
    next.psu.ch2On = false;
    next.psu.voltage = request.volts;
    next.psu.ilimit = request.limitAmps;
    next.psu.rippleVrms = 0.0;
    next.gen.on = false;
    next.gen2.on = false;
    std::map<Pin, std::string> slotsByPin;
    for (const auto& place : routed.assignments) slotsByPin.emplace(Pin{place.id, place.pin}, place.hole);
    std::set<std::string> ids;
    for (const auto& part : request.elements) {
        BenchComp c;
        c.id = c.tag = part.id;
        c.kind = part.kind;
        c.a = slotsByPin.at({part.id, "a"});
        c.b = slotsByPin.at({part.id, "b"});
        if (part.kind == "POT") {
            c.c = slotsByPin.at({part.id, "c"});
            c.potPos = .5;
        }
        c.nominal = c.actual = request.valuesSI.at(part.id);
        c.tolPct = 0.0;
        // These are the simulator's generic teaching models, not a vendor part.
        if (part.kind == "R" || part.kind == "POT") c.ratedPowerW = .25;
        else {
            // Match manual LabBridge placement for the small disc capacitor.
            c.esr = part.kind == "C" && c.nominal <= 1.e-7 ? 2. : .2;
            c.ratingV = 10.;
        }
        ids.insert(foldedId(c.id));
        next.comps.push_back(std::move(c));
    }
    std::size_t serial = 0;
    for (const auto& j : routed.jumpers) {
        BenchWire w;
        do { w.id = "W" + std::to_string(++serial); } while (!ids.insert(w.id).second);
        w.a = j.from;
        w.b = j.to;
        if (j.color.size() != 1 || j.color.front() < '0' || j.color.front() > '4')
            return fail(reject("color", "Color de puente no disponible."));
        w.color = j.color.front() - '0';
        next.wires.push_back(std::move(w));
    }
    auto result = verifyBench(request.elements, request.pins, next, request.valuesSI);
    if (!result.ok) return fail(std::move(result));
    return {std::move(result), std::move(routed), std::move(next)};
}

[[nodiscard]] inline Verification verifySerialization(const BuildRequest& request, const LabBenchState& candidate) {
    using namespace verify_detail;
    if (auto v = verifyBench(request.elements, request.pins, candidate, request.valuesSI); !v.ok) return v;
    const auto restored = lab::parseBenchStateJson(lab::benchStateToJson(candidate));
    if (!restored) return reject("serialization", "El banco no se pudo recuperar desde JSON: " + restored.error());
    if (candidate.psu.on || restored->psu.on || restored->psu.ch2On || restored->gen.on || restored->gen2.on ||
        candidate.psu.voltage != request.volts || candidate.psu.ilimit != request.limitAmps ||
        !std::isfinite(restored->psu.voltage) || !std::isfinite(restored->psu.ilimit) ||
        std::abs(restored->psu.voltage - request.volts) > jsonEpsilon * request.volts ||
        std::abs(restored->psu.ilimit - request.limitAmps) > jsonEpsilon * request.limitAmps)
        return reject("source_mismatch", "La consigna o el estado apagado de CH1 no se conservaron.");
    if (auto v = verifyBench(request.elements, request.pins, *restored, request.valuesSI, ValueCheck::JsonRoundTrip);
        !v.ok) return v;
    // Functional equivalence is necessary but not sufficient for save/reload:
    // a lead can move to another free hole of the same strip without changing the net.
    if (restored->wires.size() != candidate.wires.size())
        return reject("saved_wires", "No se conservaron los cables del montaje.");
    for (std::size_t i = 0; i < candidate.wires.size(); ++i) {
        const auto& a = candidate.wires[i];
        const auto& b = restored->wires[i];
        if (a.id != b.id || a.a != b.a || a.b != b.b || a.color != b.color)
            return reject("saved_wire", "Cambió la ubicación o el color de " + a.id + ".");
    }
    for (std::size_t i = 0; i < candidate.comps.size(); ++i) {
        const auto& a = candidate.comps[i];
        const auto& b = restored->comps[i];
        const bool resistive = a.kind == "R" || a.kind == "POT";
        if (a.id != b.id || a.a != b.a || a.b != b.b || a.c != b.c || a.tolPct != b.tolPct ||
            (a.kind == "POT" && (a.potPos != .5 || b.potPos != a.potPos)) ||
            (resistive && !valueMatches(b.ratedPowerW, a.ratedPowerW, ValueCheck::JsonRoundTrip)) ||
            (!resistive && (!valueMatches(b.esr, a.esr, ValueCheck::JsonRoundTrip) ||
                            !valueMatches(b.ratingV, a.ratingV, ValueCheck::JsonRoundTrip))))
            return reject("saved_part", "Cambió la posición o el modelo de " + a.id + ".");
    }
    return {true, "ok", "Verificación correcta antes y después de guardar el montaje."};
}
} // namespace lab::breadboard
