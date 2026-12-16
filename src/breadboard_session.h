#pragma once
#include "breadboard_roundtrip.h"
#include <cstdint>

namespace lab::breadboard {

// One pending schematic per bridge. The controller supplies an opaque fresh
// token and a monotone bench revision, never the client-side list of holes.
// The UI is only returned the proposed placements, not a writable snapshot.
class SchematicSession {
    struct Ticket {
        BuildRequest request;
        Plan route;
        std::string token;
        std::uint64_t revision;
    };
    std::optional<Ticket> pending_;

    static BuildCandidate stale() {
        return {verify_detail::reject("stale_preview",
            "La vista previa ya no corresponde al esquema o al banco. Vuelva a generarla."), {}, std::nullopt};
    }

    static BuildCandidate validated(const BuildRequest& request, const LabBenchState& state) {
        auto proposal = prepareSchematic(request, state);
        if (!proposal.status.ok || !proposal.bench) return proposal;
        auto v = verifySerialization(request, *proposal.bench);
        if (!v.ok) return {std::move(v), {}, std::nullopt};
        return proposal;
    }
public:
    void invalidate() noexcept { pending_.reset(); }

    [[nodiscard]] BuildCandidate preview(const BuildRequest& request, const LabBenchState& state,
                                          std::uint64_t revision, const std::string& token) {
        invalidate();
        if (token.empty()) return stale();
        auto proposal = validated(request, state);
        if (proposal.status.ok && proposal.bench)
            pending_ = Ticket{request, proposal.route, token, revision};
        return proposal;
    }

    // No live mutation here. A single-use ticket is consumed even on refusal.
    // Commit immediately in the synchronous caller, as one undoable operation.
    [[nodiscard]] BuildCandidate consume(const BuildRequest& request, const LabBenchState& state,
                                          std::uint64_t revision, const std::string& token) {
        const auto ticket = std::exchange(pending_, std::nullopt);
        if (!emptyForSchematic(state))
            return {verify_detail::reject("bench_not_empty",
                "Hay piezas, cables o sondas. El montaje actual se conserva."), {}, std::nullopt};
        if (!ticket || ticket->revision != revision || ticket->token != token || ticket->request != request)
            return stale();
        auto proposal = validated(request, state);
        if (proposal.status.ok && (!proposal.bench || ticket->route != proposal.route)) return stale();
        return proposal;
    }
};
} // namespace lab::breadboard
