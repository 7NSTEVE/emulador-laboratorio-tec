#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace lab::breadboard {

// Placement only: the caller retains electrical values, ratings and state.
// a and b are physical leads, not a sorting convention (CP.a is positive).
struct Component {
    std::string id, kind;
    bool operator==(const Component&) const = default;
};
struct PinNet {
    std::string id, pin, net;
    bool operator==(const PinNet&) const = default;
};
struct Assignment {
    std::string id, pin, hole;
    bool operator==(const Assignment&) const = default;
};
struct Jumper {
    std::string from, to, color; // 0 red, 1 black, 4 blue (BenchWire palette)
    bool operator==(const Jumper&) const = default;
};
struct Plan {
    bool ok = false;
    std::string code, message;
    std::vector<Assignment> assignments;
    std::vector<Jumper> jumpers;
    bool operator==(const Plan&) const = default;
};

namespace detail {
inline bool validName(const std::string& text) {
    return !text.empty() && text.size() <= 128 && text.front() != ' ' && text.back() != ' ' &&
           std::none_of(text.begin(), text.end(), [](unsigned char ch) { return ch < 32 || ch == 127; });
}

// Research candidate only. Never apply this result directly to a bench.
// Plan a fresh, empty board. The two supply PinNet entries are distinct
// physical connectors, e.g. {"PSU_CH1_NEG", "terminal", "0"}. Names like
// "0", "GND" or "VCC" do not create a connection or imply a bench ground.
// An unsuccessful plan never exposes a usable prefix of an assembly.
[[nodiscard]] inline Plan planCandidate(const std::vector<Component>& components,
                                        const std::vector<PinNet>& pins) {
    constexpr int banks = 4;
    constexpr int rows = 63;
    constexpr int holesPerClip = 5;
    constexpr int pitch = 6; // 15.24 mm between leads at 2.54 mm centres
    constexpr int breakGap = 2; // at least 5.08 mm between independent end rows
    constexpr std::size_t maxCount = banks * ((rows - 1) / pitch);
    constexpr auto positive = "PSU_CH1_POS";
    constexpr auto negative = "PSU_CH1_NEG";
    const auto failure = [](const std::string& code, const std::string& text) {
        return Plan{false, code, text, {}, {}};
    };
    if (components.empty()) return failure("empty", "Faltan componentes para el montaje.");
    if (components.size() > maxCount)
        return failure("capacity", "Se supera el límite del trazado de seis pasos. Puede intentar el montaje manual.");

    struct Edge {
        std::string kind, a, b;
        bool placed = false;
    };
    std::map<std::string, Edge> edges;
    for (const auto& item : components) {
        if (!validName(item.id) || item.id == positive || item.id == negative)
            return failure("invalid_id", "Identificador inválido o reservado para la fuente.");
        if (item.kind != "R" && item.kind != "C" && item.kind != "CP")
            return failure("footprint", "Encapsulado no admitido: " + item.id + ". Revise el montaje manual.");
        if (!edges.emplace(item.id, Edge{item.kind, {}, {}, false}).second)
            return failure("duplicate_id", "Componente repetido: " + item.id + ".");
    }

    std::string plus, minus;
    std::map<std::string, std::size_t> degree;
    for (const auto& pin : pins) {
        if (!validName(pin.net)) return failure("missing_net", "Nombre de red inválido en " + pin.id + ".");
        std::string* target = nullptr;
        if (pin.id == positive || pin.id == negative) {
            if (pin.pin != "terminal")
                return failure("port", "El borne de CH1 requiere pin terminal.");
            target = pin.id == positive ? &plus : &minus;
        } else {
            const auto it = edges.find(pin.id);
            if (it == edges.end()) return failure("unplaced", "Referencia desconocida: " + pin.id + ".");
            if (pin.pin != "a" && pin.pin != "b")
                return failure("pin", "Pata desconocida en " + pin.id + ".");
            target = pin.pin == "a" ? &it->second.a : &it->second.b;
        }
        if (!target->empty()) return failure("duplicate_pin", "Pata repetida en " + pin.id + ".");
        *target = pin.net;
        ++degree[pin.net];
    }
    if (plus.empty() || minus.empty())
        return failure("port", "Indique el positivo y el retorno físicos del canal CH1.");
    if (plus == minus) return failure("short", "Ambos bornes de CH1 están en la misma red.");
    for (const auto& [id, edge] : edges) {
        if (edge.a.empty() || edge.b.empty()) return failure("open", "Falta una pata de " + id + ".");
        if (edge.a == edge.b) return failure("short", "Ambas patas de " + id + " comparten red.");
        // Preserve the schematic pin identity. A dynamic polarity check at
        // intermediate nodes requires the electrical solution, not placement.
        if (edge.kind == "CP" && (edge.a == minus || edge.b == plus))
            return failure("polarity", "Polaridad incompatible con CH1 en " + id + ".");
    }
    for (const auto& [net, count] : degree)
        if (count < 2) return failure("open", "La red solo tiene una conexión: " + net + ".");

    // Start at CH1+, traverse an unused incident edge where possible, then
    // branch from an already reached net. Use ordered IDs for deterministic
    // tie-breaking, never input order or a hard-coded circuit name.
    struct Slot {
        std::string id;
        int bank, lane, first;
        bool fromA;
    };
    std::vector<Slot> placed;
    placed.reserve(edges.size());
    std::array<int, banks> endRows{};
    std::set<std::string> reached{plus};
    std::string tail = plus;
    int bank = 0;
    while (placed.size() < edges.size()) {
        auto next = edges.end();
        int priority = 2;
        bool fromA = false;
        for (auto it = edges.begin(); it != edges.end(); ++it) {
            const auto& edge = it->second;
            if (edge.placed) continue;
            const bool linked = edge.a == tail || edge.b == tail;
            const bool seenA = reached.contains(edge.a);
            if (!linked && !seenA && !reached.contains(edge.b)) continue;
            const int candidate = linked ? 0 : 1;
            if (candidate >= priority) continue;
            next = it;
            priority = candidate;
            fromA = linked ? edge.a == tail : seenA;
            if (linked) break;
        }
        if (next == edges.end())
            return failure("floating", "Hay un grupo de piezas sin conexión al circuito de CH1.");
        auto& edge = next->second;
        // A degree-two splice fits in one strip: different holes, no wire.
        // Branches get separate strips, leaving room for up to two sleeves.
        bool splice = !placed.empty() && priority == 0 && degree.at(tail) == 2;
        int first = placed.empty() ? 0 : endRows[bank] + (splice ? 0 : breakGap);
        if (first + pitch >= rows) {
            if (++bank == banks)
                return failure("capacity", "No cabe el trazado automático. Puede intentar el montaje manual.");
            splice = false;
            first = 0;
        }
        // Columns 4/5 and 14/15 face one another across the centre gaps.
        // Two capacitor cans there at the same row can overlap even with
        // a perfectly valid netlist. Use the inner hole of banks 1 and 3,
        // preserving two pitches for adjacent sleeves and the splice.
        const int alternate = (bank % 2 == 0) ? 0 : 2;
        const int lane = splice && placed.back().lane == 4 ? alternate : 4;
        placed.push_back({next->first, bank, lane, first, fromA});
        endRows[bank] = first + pitch;
        edge.placed = true;
        reached.insert(edge.a);
        reached.insert(edge.b);
        tail = fromA ? edge.b : edge.a;
    }

    // A clip is the five contacts of ONE bank and ONE row. Do not derive
    // connectivity from physical proximity or from labels on power rails.
    struct Clip {
        int bank, row;
        unsigned mask = 0;
        std::string hole(int lane) const {
            return "H:" + std::to_string(bank * holesPerClip + lane) + ":" + std::to_string(row);
        }
        std::string take(int lane) {
            const auto bit = 1u << lane;
            if ((mask & bit) != 0) return {};
            mask |= bit;
            return hole(lane);
        }
        std::string jack() {
            for (int lane : {0, 4, 2}) {
                std::string endpoint = take(lane);
                if (!endpoint.empty()) return endpoint;
            }
            return {};
        }
    };
    Plan result;
    result.assignments.reserve(2 * placed.size());
    std::map<std::string, std::vector<Clip>> clips;
    std::map<int, std::string> owners;
    for (const auto& slot : placed) {
        const auto& edge = edges.at(slot.id);
        // Descending row numbers face the PSU. Centre short assemblies near
        // row 26, keeping the two outer lanes apart and a probe lane free.
        const int extent = endRows[slot.bank];
        const int offset = std::clamp(26 - extent / 2, 0, rows - 1 - extent);
        const int top = offset + extent - slot.first;
        for (bool isA : {true, false}) {
            const int row = top - (isA == slot.fromA ? 0 : pitch);
            const auto& net = isA ? edge.a : edge.b;
            auto& list = clips[net];
            const auto [owner, fresh] = owners.emplace(slot.bank * rows + row, net);
            if (fresh) list.push_back(Clip{slot.bank, row, 0});
            if (owner->second != net || list.empty() ||
                list.back().bank != slot.bank || list.back().row != row)
                return failure("short", "Conflicto entre redes en un clip de la placa.");
            auto hole = list.back().take(slot.lane);
            if (hole.empty()) return failure("hole_conflict", "Una pata ocuparía un hueco ya usado.");
            result.assignments.push_back({slot.id, isA ? "a" : "b", std::move(hole)});
        }
    }

    // Join the strips of one net in traversal order. Never stack banana
    // plugs: fan-out occurs only on board clips. Red/black are explicit
    // CH1 connections and blue identifies internal signal jumpers.
    for (auto& [net, list] : clips) {
        const bool pos = net == plus, neg = net == minus;
        const auto color = pos ? "0" : (neg ? "1" : "4");
        if (pos || neg) {
            auto target = list.front().jack();
            if (target.empty()) return failure("port", "Falta hueco para un borne de CH1.");
            result.jumpers.push_back({pos ? positive : negative, std::move(target), color});
        }
        for (std::size_t i = 1; i < list.size(); ++i) {
            auto from = list[i-1].jack();
            auto to = list[i].jack();
            if (from.empty() || to.empty())
                return failure("routing", "No hay dos extremos libres para un puente.");
            result.jumpers.push_back({std::move(from), std::move(to), color});
        }
    }
    result.ok = true;
    return result;
}

// This bank can carry a chain of two-terminal stages without any flying
// jumpers. A stage is a single resistor, two parallel resistors or a single
// terminal capacitor. The two-stage nonpolar C-R family also permits the capacitor
// first. Names, values and direction of drawing are irrelevant.
// 63 rows accommodate ten six-pitch spans; reserve one end row at either
// edge on the longest path. Keep the original divider centred on row 26.
constexpr int maxStages = 10;
inline int firstRow(int stages) {
    return std::max(26, 3 * stages + 1) + 3 * stages;
}
inline std::string seat(int lane, int row) {
    return "H:" + std::to_string(lane) + ":" + std::to_string(row);
}

struct StagePart {
    std::string id;
    bool fromA;
};
struct Stage {
    std::vector<StagePart> parts;
    bool capacitor = false;
    int lanes = 0;
};

// Bits 0,1,2 correspond to columns 0,2,4. Each insertion reserves two
// pitches (5.08 mm centres), including where two stages meet on one clip.
// Backtrack: choosing a free lane greedily can strand a later parallel pair.
inline bool fitLanes(std::vector<Stage>& path, std::size_t index, int previous, int end) {
    if (index == path.size()) return (previous & end) == 0;
    auto& stage = path[index];
    constexpr std::array singles{4, 1, 2}, pairs{6, 3, 5};
    for (int mask : stage.parts.size() == 2 ? pairs : singles) {
        if ((mask & previous) != 0) continue;
        stage.lanes = mask;
        if (fitLanes(path, index + 1, mask, end)) return true;
    }
    return false;
}

// Adjacent pairs need four entrances on one five-hole clip. Stagger bare
// leads, never the resistor bodies: within one span the two axes stay at
// least two pitches apart. Every compact stage uses a subset of its pair,
// so deleting a leg cannot put the next stage on an occupied contact.
// A chain of exactly two pairs needs one lead next to the return sleeve;
// longer chains keep both source sleeves two pitches from every lead.
constexpr std::array<int,2> interleaved(int i, int count) {
    if (i == 0) return {4,2};
    if (count % 2) return i % 2 ? std::array{1,3} : std::array{0,2};
    if (i == 1) return {0,3};
    return i % 2 ? std::array{0,2} : std::array{4,1};
}

inline Plan manual(std::string code, std::string reason) {
    return {false, std::move(code), std::move(reason) + " Puede montarlo manualmente.", {}, {}};
}

// Additional verified seat pattern, not arbitrary placement of a capacitor
// along a chain. In particular, do not extend the rule to polarized parts.
inline bool isTwoPartNonpolarRc(const std::vector<Component>& parts) {
    return parts.size() == 2 &&
           ((parts[0].kind == "C" && parts[1].kind == "R") ||
            (parts[0].kind == "R" && parts[1].kind == "C"));
}

// Call only after planCandidate has validated pin uniqueness, ports, polarity,
// degree and connectedness. Collapse parallel edges, then traverse from CH1+;
// a bridge, cycle, third parallel leg or branch without a return is NOT a path.
[[nodiscard]] inline Plan stageLayout(const std::vector<Component>& parts,
                                      const std::vector<PinNet>& pins) {
    struct Link { std::string kind, a, b; };
    std::map<std::string, Link> remaining;
    for (const auto& p : parts) remaining.emplace(p.id, Link{p.kind, {}, {}});
    std::string positive, negative;
    for (const auto& pin : pins) {
        if (pin.id == "PSU_CH1_POS") positive = pin.net;
        else if (pin.id == "PSU_CH1_NEG") negative = pin.net;
        else {
            auto& link = remaining.at(pin.id);
            (pin.pin == "a" ? link.a : link.b) = pin.net;
        }
    }
    std::vector<Stage> path;
    std::set<std::string> reached{positive};
    auto node = positive;
    while (node != negative) {
        if (path.size() == maxStages)
            return manual("route_depth", "El trazado automático admite hasta 10 etapas consecutivas.");
        Stage stage;
        std::string next;
        for (const auto& [id, link] : remaining) {
            if (link.a != node && link.b != node) continue;
            const auto& other = link.a == node ? link.b : link.a;
            if (!next.empty() && next != other)
                return manual("route_fork", "La red " + node + " se bifurca hacia redes distintas.");
            if (stage.parts.size() == 2)
                return manual("route_width", "Solo caben dos resistores en paralelo por etapa.");
            next = other;
            stage.capacitor |= link.kind != "R";
            stage.parts.push_back({id, link.a == node});
        }
        if (stage.parts.empty() || !reached.insert(next).second)
            return manual("route_path", "El trazado de CH1 no llega al retorno sin repetir una red.");
        if (stage.capacitor) {
            const bool endCap = !path.empty() && next == negative;
            const bool leadingC = path.empty() && next != negative && isTwoPartNonpolarRc(parts);
            if (stage.parts.size() != 1 || (!endCap && !leadingC))
                return manual("route_capacitor", "Use un único C o CP al final de la serie, o un C no polar seguido de un solo resistor.");
        }
        for (const auto& p : stage.parts) remaining.erase(p.id);
        path.push_back(std::move(stage));
        node = next;
    }
    if (!remaining.empty() || path.empty())
        return manual("route_extra", "Quedan ramas fuera del trayecto hasta el retorno de CH1.");
    const bool dense = std::adjacent_find(path.begin(),path.end(),[](const Stage& a, const Stage& b) {
        return a.parts.size() == 2 && b.parts.size() == 2;
    }) != path.end();
    // An alternating 2-1-2-...-2 chain forces both sleeves onto column 0.
    // Reverse its physical row direction, NOT the electrical drawing: the
    // two descending same-column jackets can intersect for five stages.
    const bool reverse = !dense && !fitLanes(path, 0, 1, 4);
    if (reverse && (path.back().capacitor || !fitLanes(path, 0, 1, 1))) return {};
    const int n = static_cast<int>(path.size());
    const int step = reverse ? 6 : -6;
    const int start = firstRow(n) - (reverse ? 6 * n : 0);
    int row = start;
    Plan result;
    for (int k = 0; k < n; ++k) {
        const auto& stage = path[k];
        auto lanes = interleaved(k,n);
        if (!dense) {
            int used = 0;
            for (int lane : {4,0,2})
                if (stage.lanes & (1 << (lane / 2))) lanes[used++] = lane;
        }
        for (std::size_t i = 0; i < stage.parts.size(); ++i) {
            const auto& part = stage.parts[i];
            const int lane = lanes[i];
            result.assignments.push_back({part.id, "a", seat(lane, part.fromA ? row : row + step)});
            result.assignments.push_back({part.id, "b", seat(lane, part.fromA ? row + step : row)});
        }
        row += step;
    }
    result.jumpers = {{"PSU_CH1_POS", seat(0, start), "0"},
                      {"PSU_CH1_NEG", seat(reverse ? 0 : 4, row), "1"}};
    if (negative < positive) std::swap(result.jumpers[0], result.jumpers[1]);
    result.ok = true;
    return result;
}

// Validate the *physical result*, not the chosen traversal. The board
// verifier separately checks the partition of the original named nets.
[[nodiscard]] inline bool validatedSeats(const std::vector<Component>& parts, const Plan& p) {
    if (!p.ok || parts.empty() || p.assignments.size() != parts.size() * 2 || p.jumpers.size() != 2)
        return false;
    const auto lead = [&](const char* source, const std::string& hole, const char* color) {
        return std::any_of(p.jumpers.begin(), p.jumpers.end(), [&](const Jumper& w) {
            return w.from == source && w.to == hole && w.color == color;
        });
    };
    int n = 1;
    bool reverse = false;
    for (; n <= maxStages; ++n) {
        const int top = firstRow(n), bottom = top - 6 * n;
        if (lead("PSU_CH1_POS", seat(0, top), "0") && lead("PSU_CH1_NEG", seat(4, bottom), "1")) break;
        if (n % 2 == 1 && lead("PSU_CH1_POS", seat(0, bottom), "0") &&
            lead("PSU_CH1_NEG", seat(0, top), "1")) {
            reverse = true;
            break;
        }
    }
    if (n > maxStages) return false;
    const int top = firstRow(n);
    std::map<std::pair<std::string,std::string>, std::string> holes;
    std::set<std::string> taken;
    for (const auto& w : p.jumpers) taken.insert(w.to);
    for (const auto& a : p.assignments)
        if (!taken.insert(a.hole).second || !holes.emplace(std::pair{a.id,a.pin},a.hole).second) return false;
    std::array<int, maxStages> counts{}, masks{};
    int capacitorStage = -1;
    std::set<std::string> ids;
    for (const auto& part : parts) {
        const auto a = holes.find({part.id, "a"}), b = holes.find({part.id, "b"});
        if (a == holes.end() || b == holes.end() || !ids.insert(part.id).second) return false;
        const bool cap = part.kind == "C" || part.kind == "CP";
        if (part.kind != "R" && (!cap || n == 1)) return false;
        bool fitted = false;
        for (int i = 0; i < n && !fitted; ++i) {
            const int row = top - 6 * i;
            for (int lane = 0; lane < 5; ++lane) {
                if (cap) {
                    const bool endCap = i == n - 1 && lane != 4;
                    const bool leadingC = n == 2 && i == 0 && lane == 4 &&
                                          isTwoPartNonpolarRc(parts);
                    if (reverse || (!endCap && !leadingC)) continue;
                }
                const auto high = seat(lane, row), low = seat(lane, row - 6);
                if ((a->second == high && b->second == low) ||
                    (part.kind != "CP" && a->second == low && b->second == high)) {
                    ++counts[i];
                    masks[i] |= 1 << lane;
                    if (cap) {
                        if (capacitorStage >= 0) return false;
                        capacitorStage = i;
                    }
                    fitted = true;
                    break;
                }
            }
        }
        if (!fitted) return false;
    }
    const bool dense = std::adjacent_find(counts.begin(),counts.begin()+n,[](int a,int b) {
        return a == 2 && b == 2;
    }) != counts.begin()+n;
    for (int i = 0; i < n; ++i) {
        if (counts[i] < 1 || counts[i] > 2 || (reverse && counts[i] != 2 - i % 2)) return false;
        if (dense) {
            const auto [a,b] = interleaved(i,n);
            if (reverse || masks[i] != ((1 << a) | (counts[i] == 2 ? (1 << b) : 0))) return false;
        } else if (masks[i] & 0b01010) return false;
    }
    if (capacitorStage == 0) // C in E33/E27, R in A27/A21; leads stay A33 and E21.
        return counts[0] == 1 && counts[1] == 1 && masks[0] == 0b10000 && masks[1] == 0b00001;
    return capacitorStage < 0 || counts[n - 1] == 1;
}

// After planCandidate has checked pins, kinds, connectedness and CH1.
// Recognise exactly K4 minus the supply edge. Two distinct inner nodes,
// no degree-two reduction. Names, drawing order and a/b orientation are free.
[[nodiscard]] inline Plan wheatstoneLayout(const std::vector<Component>& parts,
                                           const std::vector<PinNet>& pins) {
    if (parts.size() != 5 || pins.size() != 12 || maxStages < 5 || firstRow(5) != 41) return {};
    struct Ends { std::string a, b; };
    std::map<std::string, Ends> links;
    for (const auto& part : parts)
        if (part.kind != "R" || !links.emplace(part.id, Ends{}).second) return {};
    std::string pos, neg;
    for (const auto& p : pins) {
        if (p.id == "PSU_CH1_POS") pos = p.net;
        else if (p.id == "PSU_CH1_NEG") neg = p.net;
        else {
            const auto it = links.find(p.id);
            if (it == links.end()) return {};
            (p.pin == "a" ? it->second.a : it->second.b) = p.net;
        }
    }
    // Stable tie break: first reference incident on CH1+, never the net name.
    std::vector<std::string> arms;
    for (const auto& entry : links) {
        const auto& e = entry.second;
        if (e.a == pos || e.b == pos) arms.push_back(e.a == pos ? e.b : e.a);
    }
    if (arms.size() != 2 || arms[0] == arms[1] || pos == neg) return {};
    for (const auto& n : arms) if (n.empty() || n == pos || n == neg) return {};

    // Measured axial family only: Euler trail A-N-B-A-P-B. Rejoin A and B
    // on their two separate clips. No arbitrary research candidate is applied.
    const std::array<std::string,6> walk{arms[0], neg, arms[1], arms[0], pos, arms[1]};
    constexpr std::array<int,5> lanes{0, 2, 0, 4, 2};
    constexpr std::array<int,6> sockets{2, 4, 4, 2, 0, 4};
    std::array<bool,5> used{};
    std::set<std::string> occupied;
    const auto hole = [](int lane, std::size_t i) {
        return seat(lane, firstRow(5) - 6 * static_cast<int>(i));
    };
    std::array<std::string,6> jacks;
    for (std::size_t i = 0; i < jacks.size(); ++i) {
        jacks[i] = hole(sockets[i], i);
        if (!occupied.insert(jacks[i]).second) return {};
    }
    Plan result;
    for (const auto& [id,e] : links) {
        std::size_t i = 0;
        for (; i < lanes.size(); ++i) {
            if ((e.a == walk[i] && e.b == walk[i+1]) ||
                (e.b == walk[i] && e.a == walk[i+1])) break;
        }
        // Bijective edge-to-span assignment rejects altered degree patterns,
        // parallel copies, missing diagonals and incidental third branches.
        if (i == lanes.size() || used[i]) return {};
        used[i] = true;
        const bool forward = e.a == walk[i];
        const auto a = hole(lanes[i], forward ? i : i+1);
        const auto b = hole(lanes[i], forward ? i+1 : i);
        if (!occupied.insert(a).second || !occupied.insert(b).second) return {};
        result.assignments.push_back({id, "a", a});
        result.assignments.push_back({id, "b", b});
    }
    if (occupied.size() != 16 || std::find(used.begin(), used.end(), false) != used.end()) return {};
    result.jumpers = {{"PSU_CH1_POS", jacks[4], "0"}, {"PSU_CH1_NEG", jacks[1], "1"},
                      {jacks[0], jacks[3], "4"}, {jacks[2], jacks[5], "4"}};
    result.ok = true;
    return result;
}
// Exact two-node nonpolar RC ladder: P-R1-X-R2-Y, C1 from X to N,
// C2 from Y to N. This is not a graph-wide fallback. We place the
// four edges along the physical walk P-X-N-Y-X, joining the two X
// clips once. Fixed seats keep the three sleeves on separate approaches.
// Call only after planCandidate has validated the declared graph.
[[nodiscard]] inline Plan twoStageRcLayout(const std::vector<Component>& parts,
                                           const std::vector<PinNet>& pins) {
    if (parts.size() != 4 || pins.size() != 10) return {};
    struct Link { std::string a, b; bool capacitor; };
    std::map<std::string,Link> links;
    int nCap = 0;
    for (const auto& part : parts) {
        if ((part.kind != "R" && part.kind != "C") ||
            !links.emplace(part.id,Link{{},{},part.kind == "C"}).second) return {};
        nCap += part.kind == "C";
    }
    if (nCap != 2) return {};
    std::string pos, neg;
    for (const auto& pin : pins) {
        if (pin.id == "PSU_CH1_POS") pos = pin.net;
        else if (pin.id == "PSU_CH1_NEG") neg = pin.net;
        else {
            auto& e = links.at(pin.id);
            (pin.pin == "a" ? e.a : e.b) = pin.net;
        }
    }
    const auto other = [](const Link& e,const std::string& node) -> std::string {
        if (e.a == node) return e.b;
        if (e.b == node) return e.a;
        return {};
    };
    using Entry = std::pair<const std::string,Link>;
    const Entry *first = nullptr, *second = nullptr;
    for (const auto& e : links) {
        if (e.second.capacitor) continue;
        const bool atInput = !other(e.second,pos).empty();
        auto& slot = atInput ? first : second;
        if (slot) return {};
        slot = &e;
    }
    if (!first || !second) return {};
    const auto x = other(first->second,pos), y = other(second->second,x);
    if (x.empty() || y.empty() || x == pos || x == neg || y == pos || y == neg || x == y) return {};

    const Entry *shuntX = nullptr, *shuntY = nullptr;
    for (const auto& e : links) {
        if (!e.second.capacitor) continue;
        const auto end = other(e.second,neg);
        if (end == x && !shuntX) shuntX = &e;
        else if (end == y && !shuntY) shuntY = &e;
        else return {};
    }
    if (!shuntX || !shuntY) return {};

    constexpr std::array rows{38,32,26,20,14};
    constexpr std::array lanes{2,0,2,4};
    const std::array<std::string,5> walk{pos,x,neg,y,x};
    const std::array<const Entry*,4> stages{first,shuntX,shuntY,second};
    const auto source = seat(0,rows.front()), ground = seat(4,rows[2]);
    const auto bridgeA = seat(4,rows[1]), bridgeB = seat(0,rows.back());
    std::set<std::string> occupied{source,ground,bridgeA,bridgeB};
    Plan result;
    for (std::size_t i=0; i<stages.size(); ++i) {
        const auto& [id,part] = *stages[i];
        const bool fromA = part.a == walk[i];
        if (other(part,walk[i]) != walk[i+1]) return {};
        auto a = seat(lanes[i],rows[fromA ? i : i+1]);
        auto b = seat(lanes[i],rows[fromA ? i+1 : i]);
        if (!occupied.insert(a).second || !occupied.insert(b).second) return {};
        result.assignments.push_back({id,"a",std::move(a)});
        result.assignments.push_back({id,"b",std::move(b)});
    }
    if (occupied.size() != 12) return {};
    result.jumpers = {{"PSU_CH1_POS",source,"0"},{"PSU_CH1_NEG",ground,"1"},{bridgeA,bridgeB,"4"}};
    result.ok = true;
    return result;
}

// A three-terminal potentiometer is not a two-terminal edge. Accept only a
// loaded divider: A/B across CH1, one resistor from W to the return. Check
// every declared lead before assigning any holes, independently of draw order.
[[nodiscard]] inline Plan loadedPotLayout(const std::vector<Component>& parts,
                                          const std::vector<PinNet>& pins) {
    constexpr auto pos = "PSU_CH1_POS", neg = "PSU_CH1_NEG";
    const auto unsupported = [] {
        return manual("pot_shape", "Para el divisor use un potenciómetro entre los bornes de CH1 y una R de W a CH1−.");
    };
    if (parts.size() != 2) return unsupported();
    const auto& pot = parts[parts.front().kind == "POT" ? 0 : 1];
    const auto& load = parts[parts.front().kind == "POT" ? 1 : 0];
    if (pot.kind != "POT" || load.kind != "R") return unsupported();
    for (const auto& p : parts)
        if (!validName(p.id) || p.id == pos || p.id == neg)
            return manual("invalid_id", "Identificador inválido o reservado para la fuente.");
    if (pot.id == load.id) return manual("duplicate_id", "Componente repetido: " + pot.id + ".");

    std::string plus, minus, a, b, w, ra, rb;
    const std::map<std::pair<std::string, std::string>, std::string*> expected{
        {{pos,"terminal"},&plus}, {{neg,"terminal"},&minus},
        {{pot.id,"a"},&a}, {{pot.id,"b"},&b}, {{pot.id,"c"},&w},
        {{load.id,"a"},&ra}, {{load.id,"b"},&rb}};
    for (const auto& p : pins) {
        const auto it = expected.find({p.id,p.pin});
        if (it == expected.end()) return manual("pin", "Patilla no prevista: " + p.id + "." + p.pin);
        if (!it->second->empty()) return manual("duplicate_pin", "Patilla repetida: " + p.id + "." + p.pin);
        if (!validName(p.net)) return manual("missing_net", "Red inválida en " + p.id + "." + p.pin);
        *it->second = p.net;
    }
    for (const auto& [key,net] : expected)
        if (net->empty()) return manual("open", "Falta conectar " + key.first + "." + key.second + ".");
    if (plus == minus) return manual("short", "Ambos bornes de CH1 están en la misma red.");
    if (!((a == plus && b == minus) || (a == minus && b == plus)) ||
        w == plus || w == minus || !((ra == w && rb == minus) || (ra == minus && rb == w)))
        return unsupported();

    // A-W-B in one lane at 2.54 mm pitch. The load spans six pitches
    // transversely separated by four lanes; all sleeves use distinct holes
    // at least two pitches from a lead. Only the return needs a jumper.
    return {true, {}, {},
            {{pot.id,"a",seat(4,a == plus ? 27 : 25)}, {pot.id,"b",seat(4,b == plus ? 27 : 25)},
             {pot.id,"c",seat(4,26)}, {load.id,"a",seat(0,ra == w ? 26 : 20)},
             {load.id,"b",seat(0,rb == w ? 26 : 20)}},
            {{pos,seat(2,27),"0"}, {neg,seat(4,20),"1"}, {seat(2,25),seat(2,20),"4"}}};
}
} // namespace detail

// Single public route for preview and apply. Reject all other placements
// atomically until a layout has physical evidence as well as connectivity.
[[nodiscard]] inline Plan plan(const std::vector<Component>& components,
                               const std::vector<PinNet>& pins) {
    if (std::any_of(components.begin(), components.end(), [](const auto& p) { return p.kind == "POT"; }))
        return detail::loadedPotLayout(components, pins);
    const auto graph = detail::planCandidate(components, pins);
    if (!graph.ok) return graph;
    auto candidate = detail::stageLayout(components, pins);
    if (detail::validatedSeats(components, candidate)) return candidate;
    auto bridge = detail::wheatstoneLayout(components, pins);
    if (bridge.ok) return bridge;
    if (auto rc = detail::twoStageRcLayout(components, pins); rc.ok) return rc;
    if (!candidate.ok && !candidate.code.empty()) return candidate;
    return detail::manual("route_unverified", "No se verificó la separación de las piezas.");
}

} // namespace lab::breadboard
