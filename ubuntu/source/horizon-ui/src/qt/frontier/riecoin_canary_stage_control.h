#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QStringList>
#include <QRegularExpression>

#include <cmath>

// QtCore-only control/argument contract. One canary means ONE auxiliary backend
// with a bounded --live-stage-limit, not a series of UI-triggered relaunches.
// Stage count and explicitly requested session length are independent. Useful
// elapsed time still comes from engine receipts; job invalidation is unchanged.
class RiecoinCanaryStageControl final
{
public:
    // Backend changes are canary-local and never replace the Silver executable.
    static bool parseBackend(const QJsonObject& command, QString& path, QString& sha)
    {
        path.clear(); sha.clear();
        const auto p=command.value(QStringLiteral("backend_exe"));
        const auto h=command.value(QStringLiteral("backend_sha256"));
        if(p.isUndefined() && h.isUndefined())return true;
        if(!p.isString() || !h.isString() || p.toString().isEmpty())return false;
        if(!QRegularExpression(QStringLiteral("^[0-9a-fA-F]{64}$")).match(h.toString()).hasMatch())return false;
        path=p.toString();sha=h.toString();return true;
    }
    static constexpr int DefaultLimit = 1;
    static constexpr int MaximumLimit = 10;
    static constexpr int WatchdogPerStageMs = 150000;
    static constexpr int DefaultSessionSeconds = 30;
    static constexpr int MaximumSessionSeconds = 120;
    // Silver is the continuous production lane.  Keep the CUDA context alive
    // for an hour instead of rebuilding it every two minutes; live clean-job
    // replacement remains owned by the network backend.
    static constexpr int SilverSessionSeconds = 3600;
    static constexpr qulonglong BatchesPerDefaultSession = 131072ULL;
    static constexpr qulonglong SilverProductionMaxBatches =
        BatchesPerDefaultSession * static_cast<qulonglong>(SilverSessionSeconds) /
        static_cast<qulonglong>(DefaultSessionSeconds);

    static constexpr qulonglong productionMaxBatchesForSeconds(int seconds) noexcept
    {
        return validSessionSeconds(seconds)
            ? BatchesPerDefaultSession * static_cast<qulonglong>(seconds) /
                  static_cast<qulonglong>(DefaultSessionSeconds)
            : 0ULL;
    }

    static constexpr bool validSessionSeconds(int seconds) noexcept
    {
        return seconds >= DefaultSessionSeconds && seconds <= MaximumSessionSeconds;
    }

    static bool parseSessionSeconds(const QJsonObject& command, int& seconds) noexcept
    {
        seconds = DefaultSessionSeconds;
        const auto value = command.value(QStringLiteral("measured_seconds"));
        if (!value.isDouble()) return false; // explicit request, never inherited
        const double number = value.toDouble();
        if (!std::isfinite(number) || number < DefaultSessionSeconds ||
            number > MaximumSessionSeconds || std::floor(number) != number) return false;
        seconds = static_cast<int>(number);
        return true;
    }

    static bool validLimit(int limit) noexcept
    {
        return limit >= DefaultLimit && limit <= MaximumLimit;
    }

    static bool bindSessionReservation(QJsonObject& config, const QString& stageSha,
                                       const QString& gpuUuid, int positions, int seconds)
    {
        if (!validSessionSeconds(seconds) || positions <= 0 || stageSha.size() != 64)
            return false;
        const auto entriesValue = config.value(QStringLiteral("canary_reservations"));
        if (entriesValue.isUndefined()) return true; // backend default reservation
        if (!entriesValue.isObject()) return false;
        auto entries = entriesValue.toObject();
        const auto key = stageSha.toLower();
        const auto entry = entries.value(key);
        if (entry.isUndefined()) return true;
        if (!entry.isObject()) return false;
        auto rule = entry.toObject();
        if (rule.value(QStringLiteral("gpu_uuid")).toString().compare(gpuUuid,
                Qt::CaseInsensitive) != 0) return true; // other GPU never inherits
        const auto p = rule.value(QStringLiteral("positions"));
        const auto n = rule.value(QStringLiteral("max_batches"));
        const double batches = n.toDouble(-1);
        int oldSeconds = 0;
        if (!p.isDouble() || p.toDouble() != positions ||
            !parseSessionSeconds(rule, oldSeconds) || !n.isDouble() ||
            !std::isfinite(batches) || batches <= 0 || batches > 9007199254740991.0 ||
            std::floor(batches) != batches || std::fmod(batches, 16.0) != 0 ||
            static_cast<long double>(batches) * positions >= 18446744073709551616.0L)
            return false;
        // Same explicit session must bind CLI and reservation. Do not resize the
        // nonce span, change another engine, or edit the shared pool config.
        rule.insert(QStringLiteral("measured_seconds"), seconds);
        entries.insert(key, rule);
        config.insert(QStringLiteral("canary_reservations"), entries);
        return true;
    }

    static bool parseLimit(const QJsonObject& command, int& limit) noexcept
    {
        limit = DefaultLimit; // never inherit a previous request's value
        const auto value = command.value(QStringLiteral("stage_limit"));
        if (value.isUndefined()) return true;
        if (!value.isDouble()) return false;
        const double number = value.toDouble();
        if (!std::isfinite(number) || number < DefaultLimit || number > MaximumLimit ||
            std::floor(number) != number) return false;
        limit = static_cast<int>(number);
        return true;
    }

    static int watchdogForLimit(int limit, int seconds = DefaultSessionSeconds) noexcept
    {
        // Preserve the existing 120s/stage interruption/setup allowance.
        return validLimit(limit) && validSessionSeconds(seconds)
            ? (WatchdogPerStageMs + (seconds - DefaultSessionSeconds) * 1000) * limit : 0;
    }

    static QJsonValue limitForAck(bool parsed, int limit)
    {
        return parsed && validLimit(limit) ? QJsonValue(limit) : QJsonValue(QJsonValue::Null);
    }

    static QJsonValue watchdogForAck(bool parsed, int limit,
                                    int seconds = DefaultSessionSeconds)
    {
        return parsed && validLimit(limit) && validSessionSeconds(seconds)
                                          ? QJsonValue(watchdogForLimit(limit, seconds))
                                          : QJsonValue(QJsonValue::Null);
    }

    bool queueLimit(int limit, int seconds = DefaultSessionSeconds) noexcept
    {
        if (!validLimit(limit) || !validSessionSeconds(seconds)) return false;
        m_pendingLimit = limit;
        m_pendingSeconds = seconds;
        return true;
    }

    void cancelPending() noexcept { m_pendingLimit = DefaultLimit; m_pendingSeconds = DefaultSessionSeconds; }
    void resetActive() noexcept { m_activeLimit = DefaultLimit; m_activeSeconds = DefaultSessionSeconds; }

    void selectCanary(bool fromPendingControl) noexcept
    {
        m_activeLimit = fromPendingControl ? m_pendingLimit : DefaultLimit;
        m_activeSeconds = fromPendingControl ? m_pendingSeconds : DefaultSessionSeconds;
        cancelPending(); // consumed once; environment canaries remain one stage
    }

    int activeLimit() const noexcept { return m_activeLimit; }
    int activeSessionSeconds() const noexcept { return m_activeSeconds; }
    int watchdogMs() const noexcept { return watchdogForLimit(m_activeLimit, m_activeSeconds); }

    QStringList auxiliaryArguments(const QString& configPath,
                                   const QString& selectedStage,
                                   const QString& liveState,
                                   const QString& controlToken,
                                   bool canary,
                                   int silverPositions) const
    {
        const int sessionSeconds = canary ? m_activeSeconds : SilverSessionSeconds;
        const qulonglong maxBatches = canary
            ? productionMaxBatchesForSeconds(sessionSeconds)
            : SilverProductionMaxBatches;
        return {QStringLiteral("--live"),
                QStringLiteral("--config"), configPath,
                QStringLiteral("--stage-exe"), selectedStage,
                QStringLiteral("--live-state"), liveState,
                QStringLiteral("--control-token"), controlToken,
                QStringLiteral("--positions"), canary ? QStringLiteral("524288") : QString::number(silverPositions),
                QStringLiteral("--primorial-number"), QStringLiteral("114"),
                QStringLiteral("--primorial-offset"), QStringLiteral("114023297140211"),
                QStringLiteral("--difficulty-offset"), QStringLiteral("0"),
                QStringLiteral("--device"), QStringLiteral("0"),
                QStringLiteral("--factor-origin"), QStringLiteral("0"),
                QStringLiteral("--production-session-seconds"),
                    QString::number(sessionSeconds),
                QStringLiteral("--production-max-batches"), QString::number(maxBatches),
                QStringLiteral("--live-stage-limit"), canary ? QString::number(m_activeLimit) : QStringLiteral("0"),
                QStringLiteral("--rejected-audit-per-stage"), QStringLiteral("8")};
    }

private:
    int m_pendingLimit{DefaultLimit};
    int m_activeLimit{DefaultLimit};
    int m_pendingSeconds{DefaultSessionSeconds};
    int m_activeSeconds{DefaultSessionSeconds};
};
