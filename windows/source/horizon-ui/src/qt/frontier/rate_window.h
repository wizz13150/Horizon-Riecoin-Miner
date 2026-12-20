#pragma once

#include <QString>

#include <cmath>
#include <deque>
#include <initializer_list>
#include <optional>

struct FrontierEpochRates {
    std::optional<double> positionsPerSecond;
    std::optional<double> adjacentPairsPerSecond;
    std::optional<qulonglong> adjacentPairs;
};

inline FrontierEpochRates FrontierComputeEpochRates(
    double domainRows,
    std::initializer_list<double> stageMilliseconds,
    std::optional<double> probableCount = std::nullopt)
{
    FrontierEpochRates result;
    if (!std::isfinite(domainRows) || domainRows <= 0.0 ||
        std::floor(domainRows) != domainRows) return result;
    double elapsedMs = 0.0;
    for (const double stage : stageMilliseconds) {
        if (!std::isfinite(stage) || stage < 0.0) return result;
        elapsedMs += stage;
    }
    if (elapsedMs <= 0.0) return result;
    result.positionsPerSecond = domainRows * 1000.0 / elapsedMs;
    if (probableCount && std::isfinite(*probableCount) && *probableCount >= 1.0 &&
        std::floor(*probableCount) == *probableCount) {
        result.adjacentPairs = static_cast<qulonglong>(*probableCount - 1.0);
        result.adjacentPairsPerSecond =
            static_cast<double>(*result.adjacentPairs) * 1000.0 / elapsedMs;
    }
    return result;
}

class FrontierCounterRateWindow {
public:
    explicit FrontierCounterRateWindow(qint64 windowMs = 2000, qint64 minimumSpanMs = 250)
        : m_windowMs(windowMs), m_minimumSpanMs(minimumSpanMs)
    {
    }

    std::optional<double> push(const QString& runId,
                               qint64 observedUtcMs,
                               const QString& decimalCounter)
    {
        if (runId != m_runId) {
            m_runId = runId;
            m_samples.clear();
        }
        bool ok = false;
        const qulonglong counter = decimalCounter.toULongLong(&ok);
        if (!ok || observedUtcMs <= 0) return std::nullopt;
        if (!m_samples.empty() &&
            (observedUtcMs <= m_samples.back().observedUtcMs ||
             counter < m_samples.back().counter)) {
            m_samples.clear();
        }
        m_samples.push_back({observedUtcMs, counter});
        while (m_samples.size() >= 3 &&
               observedUtcMs - m_samples[1].observedUtcMs >= m_windowMs) {
            m_samples.pop_front();
        }
        if (m_samples.size() < 2) return std::nullopt;
        const Sample& first = m_samples.front();
        const Sample& last = m_samples.back();
        const qint64 elapsedMs = last.observedUtcMs - first.observedUtcMs;
        if (elapsedMs < m_minimumSpanMs || last.counter < first.counter) return std::nullopt;
        return static_cast<double>(last.counter - first.counter) * 1000.0 /
            static_cast<double>(elapsedMs);
    }

    void reset()
    {
        m_runId.clear();
        m_samples.clear();
    }

private:
    struct Sample {
        qint64 observedUtcMs;
        qulonglong counter;
    };

    qint64 m_windowMs;
    qint64 m_minimumSpanMs;
    QString m_runId;
    std::deque<Sample> m_samples;
};
