#pragma once
// Independent schematic-to-breadboard connectivity check, without Qt or a solver.
// Net names are opaque labels on the schematic. No layout label, colour, coordinate
// proximity, component body or shared "ground" name creates a conductor.
#include "breadboard_plan.h"
#include <algorithm>
#include <charconv>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lab::breadboard {
struct Verification {
    bool ok = false;
    std::string code, message;
};

namespace verify_detail {
inline constexpr auto positive = "PSU_CH1_POS";
inline constexpr auto negative = "PSU_CH1_NEG";
inline bool terminal(const std::string& s) { return s == positive || s == negative; }
inline Verification reject(std::string code, std::string message) {
    return {false, std::move(code), std::move(message)};
}
inline bool label(const std::string& s) {
    if (s.empty() || s.size() > 128 || s.front() == ' ' || s.back() == ' ') return false;
    return std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

// rawNetOfEndpoint uses atoi on legacy input. Never pass a malformed contact
// to it: "H:x:1", "H:0:01" or a trailing token must not alias a valid hole.
inline bool position(std::string_view s, int maximum, int& value) {
    if (s.empty() || s.size() > 2 || (s.size() > 1 && s.front() == '0') ||
        s.front() < '0' || s.front() > '9') return false;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), value);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size() && value < maximum;
}
inline bool decode(std::string_view s, bool& rail, int& col, int& row) {
    rail = s.starts_with("RAIL:");
    if (!rail && !s.starts_with("H:")) return false;
    s.remove_prefix(rail ? 5 : 2);
    const auto sep = s.find(':');
    return sep != s.npos && position(s.substr(0, sep), rail ? 8 : 20, col)
                        && position(s.substr(sep + 1), 63, row);
}
inline std::string contact(const std::string& key) {
    if (terminal(key)) return key;
    bool rail = false;
    int col = 0, row = 0;
    if (!decode(key, rail, col, row)) return {};
    if (rail) return "r" + std::to_string(col) + ":" + std::to_string(row / 21);
    return "s" + std::to_string(col / 5) + ":" + std::to_string(row);
}

using Pin = std::pair<std::string, std::string>;
using Graph = std::map<std::string, std::vector<std::string>>;
inline void edge(Graph& g, const std::string& a, const std::string& b) {
    g[a].push_back(b);
    g[b].push_back(a);
}
// Iterative flood fill over the physical conductor graph. A per-node label is
// *computed* here, never copied from the router or the desired eléctrical nets.
inline std::map<std::string, std::string> roots(const Graph& g) {
    std::map<std::string, std::string> out;
    std::vector<std::string> stack;
    for (const auto& [start, adjacent] : g) {
        if (!out.emplace(start, start).second) continue;
        stack.push_back(start);
        while (!stack.empty()) {
            auto here = std::move(stack.back());
            stack.pop_back();
            for (const auto& next : g.at(here))
                if (out.emplace(next, start).second) stack.push_back(next);
        }
    }
    return out;
}

// PhysicalComparison permits only independently placed components whose
// labels/values have already been validated. The router and round-trip gates
// call verify(), which has its own kind list (including a three-lead POT).
enum class PartScope { AutoLayout, PhysicalComparison };

template<class Resolve>
Verification check(const std::vector<Component>& parts, const std::vector<PinNet>& pins,
                   const Plan& routed, const Resolve& resolve,
                   PartScope scope=PartScope::AutoLayout) {
    if (!routed.ok) return reject("no_plan", "El trazador no propuso un montaje válido.");
    if (parts.empty() || parts.size() > 630 || pins.size() > 1262 ||
        routed.assignments.size() > 1260 || routed.jumpers.size() > 883)
        return reject("capacity", "Número de piezas o puentes fuera de capacidad.");
    std::map<std::string, std::string> kinds;
    for (const auto& part : parts) {
        if (part.kind != "R" && part.kind != "C" && part.kind != "CP" &&
            (scope!=PartScope::PhysicalComparison || part.kind!="ZENER") &&
            (scope!=PartScope::AutoLayout || part.kind!="POT"))
            return reject("unsupported", "No se admite la pieza " + part.id + " (" + part.kind + ").");
        if (!label(part.id) || terminal(part.id) || !kinds.emplace(part.id, part.kind).second)
            return reject("component_id", "Identificador inválido o repetido: " + part.id);
    }

    const Pin pos{positive, "terminal"}, neg{negative, "terminal"};
    std::map<Pin, std::string> target;
    std::map<std::string, std::size_t> uses;
    for (const auto& t : pins) {
        const bool valid = terminal(t.id) ? t.pin == "terminal" :
                           kinds.contains(t.id) && (t.pin == "a" || t.pin == "b" ||
                               (kinds.at(t.id) == "POT" && t.pin == "c"));
        if (!valid || !label(t.net) || !target.emplace(Pin{t.id, t.pin}, t.net).second)
            return reject("pin", "Extremo eléctrico inválido o repetido: " + t.id + "." + t.pin);
        ++uses[t.net];
    }
    if (!target.contains(pos) || !target.contains(neg))
        return reject("source", "Faltan los dos bornes declarados de CH1.");
    if (target.at(pos) == target.at(neg)) return reject("short", "CH1+ y CH1- están en la misma red.");
    Graph schematic;
    for (const auto& part : parts) {
        const Pin pa{part.id, "a"}, pb{part.id, "b"};
        if (!target.contains(pa) || !target.contains(pb))
            return reject("missing_pin", "Falta una patilla del esquema: " + part.id);
        const auto& a = target.at(pa);
        const auto& b = target.at(pb);
        if (a == b) return reject("shunted", "Ambas patillas de " + part.id + " están en la misma red.");
        if (part.kind == "CP" && (a == target.at(neg) || b == target.at(pos)))
            return reject("polarity", "Revise la polaridad del capacitor " + part.id + ".");
        // Resistive tracks join islands in the schematic, not copper groups.
        if (part.kind == "POT") {
            const Pin cursor{part.id,"c"};
            if (!target.contains(cursor)) return reject("missing_pin", "Falta el cursor " + part.id + ".c.");
            const auto& w = target.at(cursor);
            if (w == a || w == b) return reject("shunted", "El cursor de " + part.id + " está puenteado.");
            edge(schematic, a, w);
            edge(schematic, w, b);
        } else edge(schematic, a, b);
    }
    for (const auto& [net, count] : uses)
        if (count < 2) return reject("open", "La red " + net + " tiene una sola conexión.");
    const auto islands = roots(schematic);
    for (const auto& [net, root] : islands)
        if (root != islands.at(target.at(pos)))
            return reject("island", "La red " + net + " está aislada de CH1.");

    std::set<std::string> occupied;
    std::map<Pin, std::string> actual;
    Graph copper;
    std::set<std::string> pinContacts;
    for (const auto& p : routed.assignments) {
        const Pin key{p.id, p.pin};
        if (terminal(p.id) || !target.contains(key) || actual.contains(key))
            return reject("assignment", "Patilla sobrante o repetida: " + p.id + "." + p.pin);
        bool rail = false;
        int col = 0, row = 0;
        if (!decode(p.hole, rail, col, row) || rail)
            return reject("hole", "Agujero de componente inválido: " + p.hole);
        if (!occupied.emplace(p.hole).second)
            return reject("occupied", "Agujero ocupado por dos extremos: " + p.hole);
        const auto node = resolve(p.hole);
        if (node.empty()) return reject("hole", "No hay contacto en " + p.hole);
        actual.emplace(key, node);
        pinContacts.insert(node);
        copper.try_emplace(node);
    }
    for (const auto& terminalPin : {pos, neg}) {
        const auto node = resolve(terminalPin.first);
        if (node.empty()) return reject("terminal", "Borne sin contacto: " + terminalPin.first);
        actual.emplace(terminalPin, node);
        pinContacts.insert(node);
        copper.try_emplace(node);
    }
    for (const auto& wire : routed.jumpers) {
        if (terminal(wire.from) && terminal(wire.to))
            return reject("short", "No una directamente dos bornes de la fuente.");
        for (const auto* end : {&wire.from, &wire.to}) {
            if (contact(*end).empty())
                return reject("endpoint", "Extremo de cable inválido o sin declarar: " + *end);
            if (!occupied.emplace(*end).second)
                return reject("occupied", "Se intentó ocupar dos veces " + *end);
        }
        const auto a = resolve(wire.from);
        const auto b = resolve(wire.to);
        if (a.empty() || b.empty()) return reject("endpoint", "Extremo sin contacto.");
        if (a == b) return reject("redundant", "El puente vuelve al mismo contacto.");
        edge(copper, a, b);
    }
    const auto classes = roots(copper);
    std::map<std::string, std::string> netToContact, contactToNet;
    // Enforce both directions, per pin and including supply polarity: a split
    // desired net is an open; a merged pair of distinct nets is a short.
    for (const auto& [pin, net] : target) {
        if (!actual.contains(pin))
            return reject("unplaced", "Sin montar: " + pin.first + "." + pin.second);
        const auto& group = classes.at(actual.at(pin));
        if (contactToNet.contains(group) && contactToNet.at(group) != net)
            return reject("short", "Corto entre " + contactToNet.at(group) + " y " + net +
                                   " junto a " + pin.first + "." + pin.second + ".");
        contactToNet.emplace(group, net);
    }
    for (const auto& [pin, net] : target) {
        const auto& group = classes.at(actual.at(pin));
        if (netToContact.contains(net) && netToContact.at(net) != group)
            return reject("open", "Red abierta: " + net + " en " + pin.first + "." + pin.second + ".");
        netToContact.emplace(net, group);
    }
    for (const auto& [node, adjacent] : copper) {
        if (!contactToNet.contains(classes.at(node)) || (adjacent.size() == 1 && !pinContacts.contains(node)))
            return reject("dangling", "Queda un cable sin destino en " + node + ".");
    }
    if (copper.size() != contactToNet.size() + routed.jumpers.size())
        return reject("redundant", "El montaje contiene un lazo conductor redundante.");
    return {true, "ok", "Todas las patillas pertenecen a su red eléctrica."};
}
} // namespace verify_detail

[[nodiscard]] inline Verification verify(const std::vector<Component>& parts,
                                          const std::vector<PinNet>& pins,
                                          const Plan& routed) {
    return verify_detail::check(parts, pins, routed, verify_detail::contact);
}
} // namespace lab::breadboard
