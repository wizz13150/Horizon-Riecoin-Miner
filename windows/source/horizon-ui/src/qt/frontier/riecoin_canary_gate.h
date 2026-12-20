#pragma once

#include <cstdint>

// A completed GPU stage is not a completed network canary. This gate requires
// the backend's drained, work-bound receipt and a normal process exit.
struct RiecoinCanaryNetworkGate {
    bool process_clean{false};
    bool stage_exact{false};
    bool network_completed{false};
    bool work_matches{false};
    bool counters_present{false};
    bool pool_verified{false};
    std::uint64_t submitted{0}, accepted{0}, rejected{0}, stale{0}, errors{0}, pending{0}, unknown{0};

    // Returning to the unchanged Silver is not promotion of the candidate.
    // Require a clean, bound terminal receipt with every outcome accounted for;
    // a known stale/reject must not leave the validated Silver lane idle.
    bool safelyDrained() const noexcept {
        return process_clean && network_completed && work_matches && counters_present &&
            errors == 0 && pending == 0 && unknown == 0 && accepted <= submitted &&
            rejected <= submitted - accepted && stale == submitted - accepted - rejected;
    }

    bool verified() const noexcept {
        return process_clean && stage_exact && network_completed && work_matches &&
            counters_present && pool_verified && submitted > 0 && accepted == submitted &&
            rejected == 0 && stale == 0 && errors == 0 && pending == 0 && unknown == 0;
    }
};

struct RiecoinHandoffGate {
    bool process_clean{false}, receipt_matches{false}, counters_present{false}, journaled{false};
    std::uint64_t pending{0}, unknown{0}, errors{0};
    bool verified() const noexcept {
        return process_clean && receipt_matches && counters_present && journaled &&
            pending == 0 && unknown == 0 && errors == 0;
    }
};
