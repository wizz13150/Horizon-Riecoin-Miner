#pragma once

#include <cmath>
#include <optional>

// rieMiner API.cpp getstats: MP = 150*bpd*(D/600)^(patternLength+2.3)/86400.
// This normalization does not turn a modeled bpd into measured useful yield.
// In particular, pool ACKs, Q0 c/s and target integer bit width are not inputs.
namespace RiecoinMiningPower {
enum class Status {
    Available, MissingBlocksPerDay, MissingDifficulty, MissingPattern,
    UnqualifiedProvenance, InvalidInput, Unrepresentable
};
struct Inputs {
    std::optional<double> blocksPerDay;
    std::optional<double> networkDifficulty;
    std::optional<unsigned> patternLength;
    // The caller must bind every input to one observation scope and verify
    // difficulty/pattern provenance. A copied current D cannot qualify mixed-D
    // cumulative history; target_bits cannot qualify networkDifficulty.
    bool sameScopeQualified{false};
};
struct Estimate {
    Status status{Status::UnqualifiedProvenance};
    std::optional<double> value;
};
inline Estimate estimate(const Inputs& in) {
    if (!in.blocksPerDay) return {Status::MissingBlocksPerDay, std::nullopt};
    if (!in.networkDifficulty) return {Status::MissingDifficulty, std::nullopt};
    if (!in.patternLength) return {Status::MissingPattern, std::nullopt};
    const double bpd = *in.blocksPerDay, difficulty = *in.networkDifficulty;
    if (!std::isfinite(bpd) || bpd < 0.0 || !std::isfinite(difficulty) ||
        difficulty <= 0.0 || *in.patternLength == 0)
        return {Status::InvalidInput, std::nullopt};
    if (!in.sameScopeQualified)
        return {Status::UnqualifiedProvenance, std::nullopt};
    if (bpd == 0.0) return {Status::Available, 0.0};
    // A log-domain evaluation avoids an avoidable intermediate pow/product
    // overflow. Final underflow is unavailable, never a fabricated zero.
    const double logarithm = std::log(150.0 / 86400.0) + std::log(bpd) +
        (static_cast<double>(*in.patternLength) + 2.3) *
        (std::log(difficulty) - std::log(600.0));
    const double mp = std::exp(logarithm);
    if (!std::isfinite(mp) || mp <= 0.0)
        return {Status::Unrepresentable, std::nullopt};
    return {Status::Available, mp};
}
inline const char* statusText(Status status) {
    switch (status) {
    case Status::Available: return "ESTIMATE AVAILABLE";
    case Status::MissingBlocksPerDay: return "N/D: modeled blocks/day unavailable";
    case Status::MissingDifficulty: return "N/D: network difficulty source unavailable";
    case Status::MissingPattern: return "N/D: accepted pattern length unavailable";
    case Status::UnqualifiedProvenance: return "N/D: same-scope input provenance unqualified";
    case Status::InvalidInput: return "N/D: invalid normalization input";
    case Status::Unrepresentable: return "N/D: normalization outside numeric range";
    }
    return "N/D";
}
// This is an explicit identical-independent-stage model, not an exact
// conditional cascade law. Never infer bpd from Q0 c/s alone.
inline std::optional<double> independentBlocksPerDay(double cps, double r,
                                                     unsigned patternLength) {
    if (!std::isfinite(cps) || cps < 0.0 || !std::isfinite(r) || r < 1.0 ||
        patternLength == 0) return std::nullopt;
    if (cps == 0.0) return 0.0;
    const double value = std::exp(std::log(86400.0) + std::log(cps) -
        static_cast<double>(patternLength) * std::log(r));
    return std::isfinite(value) && value > 0.0
        ? std::optional<double>{value} : std::nullopt;
}
// Comparisons are meaningful only under the same normalization and bpd model.
// The caller additionally binds the observation window/profile/source.
inline std::optional<double> matchedRatio(const Inputs& candidate,
                                          const Inputs& baseline,
                                          bool sameBlocksPerDayModel) {
    if (!sameBlocksPerDayModel || !candidate.networkDifficulty ||
        !baseline.networkDifficulty || !candidate.patternLength ||
        !baseline.patternLength ||
        *candidate.networkDifficulty != *baseline.networkDifficulty ||
        *candidate.patternLength != *baseline.patternLength) return std::nullopt;
    const auto a = estimate(candidate), b = estimate(baseline);
    if (!a.value || !b.value || *b.value <= 0.0) return std::nullopt;
    const double ratio = *a.value / *b.value;
    return std::isfinite(ratio) ? std::optional<double>{ratio} : std::nullopt;
}
}
