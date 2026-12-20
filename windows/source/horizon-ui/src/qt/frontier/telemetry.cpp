#include "telemetry.h"
#include "run_filter.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonParseError>
#include <QJsonValue>
#include <QHash>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTimeZone>

#include <cmath>
#include <algorithm>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace {

constexpr qint64 MaximumTelemetryLineBytes = 1024 * 1024;
constexpr qint64 InitialTelemetryBackfillBytes = 32 * 1024 * 1024;
// The producer contract currently flushes every ~3 seconds. Four missing
// heartbeats withdraw live authority without turning normal scheduling jitter
// into a false alarm.
constexpr qint64 StaleAfterMilliseconds = 12000;

QString HashFileSha256(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1024 * 1024);
        if (chunk.isEmpty() && file.error() != QFileDevice::NoError) return {};
        hash.addData(chunk);
    }
    return QString::fromLatin1(hash.result().toHex());
}

QString RequiredString(const QJsonObject& object, const char* key, QString& error)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (!value.isString() || value.toString().isEmpty()) {
        error = QStringLiteral("required string '%1' is absent or empty").arg(QLatin1String(key));
        return {};
    }
    return value.toString();
}

QJsonObject RequiredObject(const QJsonObject& object, const char* key, QString& error)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (!value.isObject()) {
        error = QStringLiteral("required object '%1' is absent").arg(QLatin1String(key));
        return {};
    }
    return value.toObject();
}

QString OptionalString(const QJsonObject& object, const char* key)
{
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isString() ? value.toString() : QString{};
}

std::optional<double> OptionalFiniteNumber(const QJsonObject& object, const char* key)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (!value.isDouble()) return std::nullopt;
    const double number = value.toDouble();
    if (!std::isfinite(number)) return std::nullopt;
    return number;
}

struct ThrottleReasonSpec {
    const char* key;
    const char* label;
    int category;
};

// Categories deliberately remain coarser than the raw driver reasons.  The
// card gets one stable primary label while the tooltip retains every reason,
// including simultaneous causes.  A missing/partial reason set is UNKNOWN;
// it is never silently promoted to NONE.
constexpr ThrottleReasonSpec kThrottleReasonSpecs[] = {
    {"sw_thermal_slowdown", "sw_thermal_slowdown", 1},
    {"hw_thermal_slowdown", "hw_thermal_slowdown", 1},
    {"sw_power_cap", "sw_power_cap", 2},
    {"hw_power_brake_slowdown", "hw_power_brake_slowdown", 2},
    {"hw_slowdown", "hw_slowdown", 2},
    {"applications_clocks_setting", "applications_clocks_setting", 3},
    {"display_clock_setting", "display_clock_setting", 3},
    {"sync_boost", "sync_boost", 3},
};

void ParseThrottleStatus(const QJsonObject& object, FrontierResourceDevice& device)
{
    const QJsonValue raw = object.value(QStringLiteral("throttle"));
    if (!raw.isObject()) {
        device.throttleClass = QStringLiteral("UNKNOWN");
        device.throttleDetail = QStringLiteral("driver/OS throttle-reason telemetry unavailable");
        return;
    }
    const QJsonObject throttle = raw.toObject();
    const QJsonObject reasons = throttle.value(QStringLiteral("reasons")).toObject();
    bool allPresent = !reasons.isEmpty();
    bool thermal = false;
    bool power = false;
    bool clock = false;
    for (const ThrottleReasonSpec& spec : kThrottleReasonSpecs) {
        const QJsonValue value = reasons.value(QLatin1String(spec.key));
        if (!value.isBool()) {
            allPresent = false;
            continue;
        }
        const bool active = value.toBool();
        device.throttleReasons.append(QStringLiteral("%1=%2")
                                          .arg(QLatin1String(spec.label),
                                               active ? QStringLiteral("ACTIVE")
                                                      : QStringLiteral("NOT ACTIVE")));
        if (!active) continue;
        if (spec.category == 1) thermal = true;
        else if (spec.category == 2) power = true;
        else if (spec.category == 3) clock = true;
    }
    const QJsonValue available = throttle.value(QStringLiteral("telemetry_available"));
    device.throttleTelemetryAuthoritative = available.isBool() && available.toBool() && allPresent;
    device.throttleDetail = OptionalString(throttle, "detail");
    if (!device.throttleTelemetryAuthoritative) {
        device.throttleClass = QStringLiteral("UNKNOWN");
        if (device.throttleDetail.isEmpty()) {
            device.throttleDetail = QStringLiteral("driver/OS throttle-reason telemetry incomplete");
        }
    } else if (thermal) {
        device.throttleClass = QStringLiteral("THERMAL");
    } else if (power) {
        device.throttleClass = QStringLiteral("POWER/CURRENT");
    } else if (clock) {
        device.throttleClass = QStringLiteral("CLOCK/POLICY");
    } else {
        device.throttleClass = QStringLiteral("NONE");
    }
}

std::optional<int> OptionalPositiveInt(const QJsonObject& object, const char* key)
{
    const QJsonValue value = object.value(QLatin1String(key));
    qlonglong parsed = 0;
    bool ok = false;
    if (value.isString()) {
        parsed = value.toString().toLongLong(&ok);
    } else if (value.isDouble()) {
        const double number = value.toDouble();
        ok = std::isfinite(number) && std::floor(number) == number &&
            number <= static_cast<double>(std::numeric_limits<int>::max());
        if (ok) parsed = static_cast<qlonglong>(number);
    }
    if (!ok || parsed <= 0 || parsed > std::numeric_limits<int>::max()) return std::nullopt;
    return static_cast<int>(parsed);
}

bool IsDecimal(const QString& value, bool allowNegative)
{
    static const QRegularExpression unsignedPattern(QStringLiteral("^(0|[1-9][0-9]*)$"));
    static const QRegularExpression signedPattern(QStringLiteral("^-?(0|[1-9][0-9]*)$"));
    return (allowNegative ? signedPattern : unsignedPattern).match(value).hasMatch();
}

QString NonNegativeIntegerText(const QJsonValue& value)
{
    if (value.isString()) {
        const QString text = value.toString();
        return IsDecimal(text, false) ? text : QString{};
    }
    if (!value.isDouble()) return {};
    const double number = value.toDouble();
    if (!std::isfinite(number) || number < 0.0 || std::floor(number) != number ||
        number > 9007199254740991.0) return {};
    return QString::number(static_cast<qulonglong>(number));
}

bool ValidateDecimalField(const QString& value,
                          const char* key,
                          bool allowNegative,
                          QString& error)
{
    if (!IsDecimal(value, allowNegative)) {
        error = QStringLiteral("'%1' must be a canonical decimal string").arg(QLatin1String(key));
        return false;
    }
    return true;
}

bool DecimalDifferenceEquals(const QString& left,
                             const QString& right,
                             qulonglong expectedDifference)
{
    if (!IsDecimal(left, false) || !IsDecimal(right, false) ||
        left.size() != right.size() || right < left) return false;
    QString difference(right.size(), QLatin1Char('0'));
    int borrow = 0;
    for (qsizetype index = right.size(); index-- > 0;) {
        int digit = right.at(index).digitValue() - left.at(index).digitValue() - borrow;
        if (digit < 0) {
            digit += 10;
            borrow = 1;
        } else {
            borrow = 0;
        }
        difference[index] = QChar(QLatin1Char('0').unicode() + digit);
    }
    if (borrow != 0) return false;
    qsizetype first = 0;
    while (first + 1 < difference.size() && difference.at(first) == QLatin1Char('0')) ++first;
    bool ok = false;
    const qulonglong parsed = difference.mid(first).toULongLong(&ok);
    return ok && parsed == expectedDifference;
}

struct ResolvedCandidateLine {
    QJsonObject source;
    QString gpuUuid;
    QString gpuName;
};

struct CandidateSourceIndex {
    qint64 size{-1};
    qint64 modifiedUtcMs{-1};
    QHash<QString, ResolvedCandidateLine> byLineSha256;
};

CandidateSourceIndex IndexCandidateSource(const QString& path)
{
    CandidateSourceIndex index;
    const QFileInfo info(path);
    index.size = info.size();
    index.modifiedUtcMs = info.lastModified().toUTC().toMSecsSinceEpoch();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return index;

    QHash<QString, QPair<QString, QString>> gpuByRun;
    while (!file.atEnd()) {
        QByteArray line = file.readLine(MaximumTelemetryLineBytes + 2);
        if (line.size() > MaximumTelemetryLineBytes + 1) continue;
        if (line.endsWith('\n')) line.chop(1);
        if (line.endsWith('\r')) line.chop(1);
        if (line.isEmpty()) continue;
        const bool candidateEnvelope =
            line.contains("frontier-highbit-gap-candidate-v2");
        const bool producerEnvelope =
            line.contains("gapcoin-frontier-telemetry-v1") && line.contains("\"gpu\"");
        if (!candidateEnvelope && !producerEnvelope) continue;

        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) continue;
        const QJsonObject root = document.object();
        const QString schema = root.value(QStringLiteral("schema")).toString();
        const QString runId = root.value(QStringLiteral("run_id")).toString();
        if (schema == QLatin1String("gapcoin-frontier-telemetry-v1")) {
            const QJsonObject gpu = root.value(QStringLiteral("gpu")).toObject();
            const QString uuid = gpu.value(QStringLiteral("uuid")).toString();
            const QString name = gpu.value(QStringLiteral("name")).toString();
            if (!runId.isEmpty() && !uuid.isEmpty()) gpuByRun.insert(runId, {uuid, name});
            continue;
        }
        if (schema != QLatin1String("frontier-highbit-gap-candidate-v2")) continue;
        const QString hash = QString::fromLatin1(
            QCryptographicHash::hash(line, QCryptographicHash::Sha256).toHex());
        const auto gpu = gpuByRun.constFind(runId);
        index.byLineSha256.insert(hash, {root,
            gpu == gpuByRun.cend() ? QString{} : gpu->first,
            gpu == gpuByRun.cend() ? QString{} : gpu->second});
    }
    return index;
}

std::optional<ResolvedCandidateLine> ResolveCandidateLine(
    const QString& expectedLineSha256,
    const QString& receiptSourcePath,
    const QStringList& candidateTelemetrySources)
{
    QStringList sources{receiptSourcePath};
    sources.append(candidateTelemetrySources);
    QSet<QString> visited;
    static QHash<QString, CandidateSourceIndex> cache;
    for (const QString& source : sources) {
        if (source.trimmed().isEmpty()) continue;
        const QString absolute = QFileInfo(source).absoluteFilePath();
        const QString key = QDir::toNativeSeparators(absolute).toLower();
        if (visited.contains(key)) continue;
        visited.insert(key);
        const QFileInfo info(absolute);
        if (!info.exists() || !info.isFile()) continue;
        const qint64 modified = info.lastModified().toUTC().toMSecsSinceEpoch();
        auto cached = cache.find(key);
        if (cached != cache.end()) {
            const auto alreadyIndexed = cached->byLineSha256.constFind(expectedLineSha256);
            if (alreadyIndexed != cached->byLineSha256.cend()) return *alreadyIndexed;
        }
        if (cached == cache.end() || cached->size != info.size() ||
            cached->modifiedUtcMs != modified) {
            cached = cache.insert(key, IndexCandidateSource(absolute));
        }
        const auto resolved = cached->byLineSha256.constFind(expectedLineSha256);
        if (resolved != cached->byLineSha256.cend()) return *resolved;
    }
    return std::nullopt;
}

QString TailHeight(const QString& logPath)
{
    QFile file(logPath);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const qint64 length = file.size();
    const qint64 take = qMin<qint64>(length, 512 * 1024);
    if (!file.seek(length - take)) return {};
    const QString tail = QString::fromUtf8(file.read(take));

    const QVector<QRegularExpression> patterns{
        QRegularExpression(QStringLiteral("(?:height[=: ]+)([0-9]{1,12})"),
                           QRegularExpression::CaseInsensitiveOption),
        QRegularExpression(QStringLiteral("UpdateTip:.*?height=([0-9]{1,12})"),
                           QRegularExpression::CaseInsensitiveOption),
    };
    for (const QRegularExpression& pattern : patterns) {
        QString last;
        auto iterator = pattern.globalMatch(tail);
        while (iterator.hasNext()) last = iterator.next().captured(1);
        if (!last.isEmpty()) return last;
    }
    return {};
}

} // namespace

void FrontierApplyGpuClockMasks(const QString& supportedText, const QString& activeText,
                                FrontierResourceDevice& device)
{
    device.throttleClass = QStringLiteral("UNKNOWN");
    device.throttleReasons.clear();
    device.throttleTelemetryAuthoritative = false;
    device.throttleDetail = QStringLiteral("NVML supported/active clock mask unavailable or inconsistent");
    static const QRegularExpression hex(QStringLiteral("^0x[0-9a-fA-F]{1,16}$"));
    const QString supportedString = supportedText.trimmed();
    const QString activeString = activeText.trimmed();
    if (!hex.match(supportedString).hasMatch() || !hex.match(activeString).hasMatch()) return;
    bool okSupported = false, okActive = false;
    const quint64 supported = supportedString.mid(2).toULongLong(&okSupported, 16);
    const quint64 active = activeString.mid(2).toULongLong(&okActive, 16);
    // nvml.h clock-event bits 0..8. Unknown active bits must not become NONE.
    if (!okSupported || !okActive || supported == 0 || (active & ~supported) || (active & ~quint64(0x1ff))) return;
    constexpr quint64 bits[] = {0x20, 0x40, 0x4, 0x80, 0x8, 0x2, 0x100, 0x10};
    QJsonObject reasons;
    for (unsigned index = 0; index < sizeof(bits) / sizeof(bits[0]); ++index) {
        // Explicit unsupported bits are not asserted as inactive: the existing
        // parser requires a complete reason set before reporting NONE.
        if (supported & bits[index]) reasons.insert(QLatin1String(kThrottleReasonSpecs[index].key), bool(active & bits[index]));
    }
    QJsonObject throttle{{QStringLiteral("telemetry_available"), true},
                         {QStringLiteral("reasons"), reasons},
                         {QStringLiteral("detail"), QStringLiteral("NVML supported=%1 active=%2").arg(supportedString, activeString)}};
    ParseThrottleStatus(QJsonObject{{QStringLiteral("throttle"), throttle}}, device);
    device.throttleReasons.append(QStringLiteral("gpu_idle=%1").arg((active & 1) ? QStringLiteral("ACTIVE") : QStringLiteral("NOT ACTIVE")));
    if (device.throttleTelemetryAuthoritative && active == 1) device.throttleClass = QStringLiteral("IDLE");
}

FrontierTelemetryReader::FrontierTelemetryReader(QString path, QObject* parent,
                                                 bool strictGapEventsOnly)
    : QObject(parent), m_path(QDir::toNativeSeparators(std::move(path))),
      m_strictGapEventsOnly(strictGapEventsOnly)
{
    m_timer.setInterval(250);
    connect(&m_timer, &QTimer::timeout, this, [this] { pollNow(); });
}

void FrontierTelemetryReader::start()
{
    if (!m_timer.isActive()) m_timer.start();
    pollNow();
}

void FrontierTelemetryReader::publishError(const QString& error, bool stale)
{
    if (error == m_lastPublishedError && stale == m_lastPublishedStale) return;
    FrontierTelemetrySnapshot snapshot;
    if (m_haveGood) snapshot = m_lastGood;
    snapshot.telemetryPath = m_path;
    snapshot.error = error;
    snapshot.stale = stale;
    snapshot.state = QStringLiteral("disconnected");
    snapshot.authoritative = false;
    m_lastPublishedError = error;
    m_lastPublishedStale = stale;
    if (onSnapshot) onSnapshot(snapshot);
}

void FrontierTelemetryReader::publishStaleIfNeeded()
{
    if (!m_haveGood) return;
    if (m_lastGood.terminalSealed) return;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const qint64 observedAge = m_lastGood.observedUtc.msecsTo(now);
    const QFileInfo fileInfo(m_path);
    const qint64 fileAge = fileInfo.lastModified().toUTC().msecsTo(now);
    if (observedAge > StaleAfterMilliseconds || fileAge > StaleAfterMilliseconds) {
        publishError(QStringLiteral("telemetry stale (last complete sequence %1)").arg(m_lastGood.sequence),
                     true);
    }
}

std::optional<FrontierTelemetrySnapshot>
FrontierTelemetryReader::parseLine(const QByteArray& line, QString& error) const
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        error = QStringLiteral("last complete line is not a JSON object: %1")
                    .arg(parseError.errorString());
        return std::nullopt;
    }

    const QJsonObject root = document.object();
    FrontierTelemetrySnapshot out;
    out.raw = root;
    out.telemetryPath = m_path;

    const QString schema = RequiredString(root, "schema", error);
    if (!error.isEmpty()) return std::nullopt;
    if (schema != QLatin1String("gapcoin-frontier-telemetry-v1")) {
        error = QStringLiteral("unsupported telemetry schema '%1'").arg(schema);
        return std::nullopt;
    }
    out.runId = RequiredString(root, "run_id", error);
    if (!error.isEmpty()) return std::nullopt;

    const QJsonValue sequenceValue = root.value(QStringLiteral("sequence"));
    if (!sequenceValue.isDouble()) {
        error = QStringLiteral("required integer 'sequence' is absent");
        return std::nullopt;
    }
    const double sequence = sequenceValue.toDouble();
    if (!std::isfinite(sequence) || sequence < 0.0 || std::floor(sequence) != sequence
        || sequence > 9007199254740991.0) {
        error = QStringLiteral("'sequence' must be an exact non-negative JSON integer");
        return std::nullopt;
    }
    out.sequence = static_cast<qint64>(sequence);

    const QString observed = RequiredString(root, "observed_utc", error);
    if (!error.isEmpty()) return std::nullopt;
    out.observedUtc = QDateTime::fromString(observed, Qt::ISODateWithMs);
    if (!out.observedUtc.isValid()) out.observedUtc = QDateTime::fromString(observed, Qt::ISODate);
    if (!out.observedUtc.isValid() || out.observedUtc.timeSpec() == Qt::LocalTime) {
        error = QStringLiteral("'observed_utc' must be a timezone-qualified ISO-8601 timestamp");
        return std::nullopt;
    }
    out.observedUtc = out.observedUtc.toUTC();
    if (QDateTime::currentDateTimeUtc().msecsTo(out.observedUtc) > 5000) {
        error = QStringLiteral("'observed_utc' is more than five seconds in the future");
        return std::nullopt;
    }

    // The physical root controllers intentionally expose a compact live wire
    // record: source, engine and domain are scalar provenance fields, and GPU
    // counters use NVML's native names/units.  Accept that shape only when all
    // three discriminators are scalars.  Missing scientific fields stay
    // visibly NOT EMITTED; they are never synthesized from wall time.
    const bool compactPhysicalLive = root.value(QStringLiteral("source")).isString() &&
        root.value(QStringLiteral("engine")).isString() &&
        root.value(QStringLiteral("domain")).isString();
    if (compactPhysicalLive) {
        out.state = RequiredString(root, "state", error).toLower();
        if (!error.isEmpty()) return std::nullopt;
        static const QSet<QString> compactStates{
            QStringLiteral("disconnected"), QStringLiteral("starting"),
            QStringLiteral("segment_start"), QStringLiteral("running"),
            QStringLiteral("segment_complete"), QStringLiteral("complete"),
            QStringLiteral("failed"), QStringLiteral("verifying"),
            QStringLiteral("candidate"), QStringLiteral("exact"),
            QStringLiteral("rejected")};
        if (!compactStates.contains(out.state)) {
            error = QStringLiteral("invalid compact telemetry state '%1'").arg(out.state);
            return std::nullopt;
        }

        out.sourceMode = RequiredString(root, "source", error).toLower();
        if (!error.isEmpty()) return std::nullopt;
        if (out.sourceMode != QLatin1String("live") &&
            out.sourceMode != QLatin1String("benchmark")) {
            error = QStringLiteral(
                "compact physical telemetry source must be 'live' or 'benchmark'");
            return std::nullopt;
        }
        out.engineId = RequiredString(root, "engine", error);
        if (!error.isEmpty()) return std::nullopt;
        out.domainId = RequiredString(root, "domain", error);
        if (!error.isEmpty()) return std::nullopt;

        const QJsonObject data = RequiredObject(root, "data", error);
        if (!error.isEmpty()) return std::nullopt;
        const QJsonValue rowsValue = data.value(QStringLiteral("rows"));
        if (rowsValue.isDouble()) {
            const double rows = rowsValue.toDouble();
            if (!std::isfinite(rows) || rows < 0.0 || std::floor(rows) != rows ||
                rows > 9007199254740991.0) {
                error = QStringLiteral("compact data.rows must be an exact non-negative JSON integer");
                return std::nullopt;
            }
            out.rowsCompleted = out.state == QLatin1String("segment_complete")
                ? QString::number(static_cast<qulonglong>(rows))
                : QStringLiteral("NOT EMITTED");
            out.rowsTotal = QString::number(static_cast<qulonglong>(rows));
        } else if (out.state == QLatin1String("running") ||
                   out.state == QLatin1String("segment_start")) {
            error = QStringLiteral("active compact telemetry requires integer data.rows");
            return std::nullopt;
        } else {
            out.rowsCompleted = QStringLiteral("NOT EMITTED");
            out.rowsTotal = QStringLiteral("NOT EMITTED");
        }

        const QJsonObject gpu = RequiredObject(root, "gpu", error);
        if (!error.isEmpty()) return std::nullopt;
        out.gpuUuid = RequiredString(gpu, "uuid", error);
        if (!error.isEmpty()) return std::nullopt;
        out.gpuName = RequiredString(gpu, "name", error);
        if (!error.isEmpty()) return std::nullopt;
        out.gpuSmUtilPercent = OptionalFiniteNumber(gpu, "utilization_pct");
        out.gpuSmUtilP5Percent = OptionalFiniteNumber(gpu, "utilization_p5_pct");
        out.gpuSmUtilMedianPercent = OptionalFiniteNumber(gpu, "utilization_median_pct");
        out.gpuSmUtilP95Percent = OptionalFiniteNumber(gpu, "utilization_p95_pct");
        out.gpuDutyAbove90Fraction = OptionalFiniteNumber(gpu, "duty_ge90_fraction");
        out.gpuSampleWindowSeconds = OptionalFiniteNumber(gpu, "sample_window_seconds");
        out.gpuSampleCount = OptionalFiniteNumber(gpu, "sample_count");
        out.gpuSampleIntervalMedianMs = OptionalFiniteNumber(gpu, "sample_interval_median_ms");
        out.gpuSampleIntervalP95Ms = OptionalFiniteNumber(gpu, "sample_interval_p95_ms");
        out.gpuMemoryUtilPercent = OptionalFiniteNumber(gpu, "memory_utilization_pct");
        out.gpuPowerWatts = OptionalFiniteNumber(gpu, "power_w");
        out.gpuPowerLimitWatts = OptionalFiniteNumber(gpu, "power_limit_w");
        if (!out.gpuPowerLimitWatts) {
            out.gpuPowerLimitWatts = OptionalFiniteNumber(gpu, "power_limit_watts");
        }
        out.gpuTemperatureC = OptionalFiniteNumber(gpu, "temperature_c");
        out.gpuSampleUtc = out.observedUtc;

        const auto mibToBytes = [](const std::optional<double>& mib) -> QString {
            if (!mib || *mib < 0.0 || std::floor(*mib) != *mib) return {};
            constexpr double bytesPerMib = 1024.0 * 1024.0;
            const double bytes = *mib * bytesPerMib;
            if (!std::isfinite(bytes) || bytes > 9007199254740991.0) return {};
            return QString::number(static_cast<qulonglong>(bytes));
        };
        out.gpuVramUsedBytes = mibToBytes(OptionalFiniteNumber(gpu, "memory_used_mib"));
        out.gpuVramTotalBytes = mibToBytes(OptionalFiniteNumber(gpu, "memory_total_mib"));
        // A compute producer is authoritative for its search counters, not for
        // NVML.  Missing board telemetry must remain visibly unqualified, but
        // must not disconnect an otherwise fresh physical run.
        if (out.gpuVramUsedBytes.isEmpty()) out.gpuVramUsedBytes = QStringLiteral("NOT EMITTED");
        if (out.gpuVramTotalBytes.isEmpty()) out.gpuVramTotalBytes = QStringLiteral("NOT EMITTED");

        out.kernelPositionsPerSecond = OptionalFiniteNumber(data, "kernel_positions_s");
        out.e2ePositionsPerSecond = OptionalFiniteNumber(data, "wall_positions_s");
        out.powmPerSecond = OptionalFiniteNumber(data, "powm_s");
        out.gapPairsTestedPerSecond =
            OptionalFiniteNumber(data, "probable_gap_pairs_tested_s");
        const QJsonObject timing = root.value(QStringLiteral("timing")).toObject();
        const auto sieveMs = OptionalFiniteNumber(timing, "sieve_ms");
        const auto compactMs = OptionalFiniteNumber(timing, "compact_ms");
        const auto mrMs = OptionalFiniteNumber(timing, "mr_ms");
        const auto sortMs = OptionalFiniteNumber(timing, "sort_ms");
        const auto gapMs = OptionalFiniteNumber(timing, "gap_ms");
        const auto domainRows = OptionalFiniteNumber(data, "domain_rows");
        const auto probableCount = OptionalFiniteNumber(data, "probable");
        if (sieveMs && compactMs && mrMs && sortMs && gapMs && domainRows) {
            const FrontierEpochRates epoch = FrontierComputeEpochRates(
                *domainRows, {*sieveMs, *compactMs, *mrMs, *sortMs, *gapMs},
                probableCount);
            out.epochPipelinePositionsPerSecond = epoch.positionsPerSecond;
            out.epochGapPairsPerSecond = epoch.adjacentPairsPerSecond;
            if (epoch.adjacentPairs) {
                out.segmentGapPairsTested = QString::number(*epoch.adjacentPairs);
            }
        }
        out.rateRowsPerSecond = out.e2ePositionsPerSecond;
        out.baselineId = OptionalString(data, "baseline_id");
        out.performanceRatio = OptionalFiniteNumber(data, "performance_ratio");
        out.efficiencyPositionsPerJoule = OptionalFiniteNumber(data, "efficiency_positions_per_joule");
        out.efficiencyRatio = OptionalFiniteNumber(data, "efficiency_ratio");
        out.numberBits = OptionalPositiveInt(data, "number_bits");
        if (!out.numberBits) out.numberBits = OptionalPositiveInt(data, "bit_length");
        out.computeShift = OptionalPositiveInt(data, "compute_shift");
        if (!out.efficiencyPositionsPerJoule && out.e2ePositionsPerSecond && out.gpuPowerWatts &&
            *out.gpuPowerWatts > 0.0) {
            out.efficiencyPositionsPerJoule = *out.e2ePositionsPerSecond / *out.gpuPowerWatts;
        }
        QJsonValue survivorsValue = data.value(QStringLiteral("survivors"));
        if (!survivorsValue.isDouble()) survivorsValue = data.value(QStringLiteral("sieve_survivors"));
        if (survivorsValue.isDouble() && std::floor(survivorsValue.toDouble()) == survivorsValue.toDouble()) {
            out.survivors = QString::number(static_cast<qulonglong>(survivorsValue.toDouble()));
        }
        const QJsonValue probableValue = data.value(QStringLiteral("probable"));
        if (probableValue.isDouble() && std::floor(probableValue.toDouble()) == probableValue.toDouble()) {
            out.compactPending = QString::number(static_cast<qulonglong>(probableValue.toDouble()));
        }
        const auto nonNegativeIntegerText = [](const QJsonValue& value) -> QString {
            if (!value.isDouble()) return {};
            const double number = value.toDouble();
            if (!std::isfinite(number) || number < 0.0 || std::floor(number) != number ||
                number > 9007199254740991.0) return {};
            return QString::number(static_cast<qulonglong>(number));
        };
        out.gapCandidates = nonNegativeIntegerText(data.value(QStringLiteral("gap_candidates")));
        out.cumulativeGapCandidates =
            nonNegativeIntegerText(data.value(QStringLiteral("cumulative_gap_candidates")));
        out.cumulativeGapPairsTested = nonNegativeIntegerText(
            data.value(QStringLiteral("cumulative_probable_gap_pairs_tested")));
        const QString explicitSegmentPairs = nonNegativeIntegerText(
            data.value(QStringLiteral("segment_probable_gap_pairs_tested")));
        if (!explicitSegmentPairs.isEmpty()) out.segmentGapPairsTested = explicitSegmentPairs;
        const QString completedSegments = nonNegativeIntegerText(data.value(QStringLiteral("segments")));
        if (!completedSegments.isEmpty()) {
            bool ok = false;
            const qulonglong count = completedSegments.toULongLong(&ok);
            if (ok && count > 0) out.segment = QString::number(count - 1);
        }
        out.leftGlobalIndex = OptionalString(data, "left_global_index");
        out.rightGlobalIndex = OptionalString(data, "right_global_index");
        QJsonValue spanValue = data.value(QStringLiteral("best_span"));
        if (!spanValue.isDouble()) spanValue = data.value(QStringLiteral("best_probable_gap"));
        if (spanValue.isDouble() && std::floor(spanValue.toDouble()) == spanValue.toDouble()) {
            out.bestSpan = QString::number(static_cast<qulonglong>(spanValue.toDouble()));
            out.bestGap = out.bestSpan;
            out.bestStatus = QStringLiteral("probable-base2");
        }
        QJsonValue meritValue = data.value(QStringLiteral("best_merit"));
        if (!meritValue.isDouble()) meritValue = data.value(QStringLiteral("best_probable_merit"));
        if (meritValue.isDouble() && std::isfinite(meritValue.toDouble()) && meritValue.toDouble() > 0.0) {
            out.bestMerit = QString::number(meritValue.toDouble(), 'g', 15);
        }

        out.message = OptionalString(root, "message");
        if (out.message.isEmpty()) {
            out.message = out.sourceMode == QLatin1String("benchmark")
                ? QStringLiteral(
                      "Benchmark source; results are operational telemetry, not scientific evidence.")
                : QStringLiteral(
                      "Physical live source; unexposed search, verifier and certificate fields remain NOT EMITTED.");
        }
        if (out.state == QLatin1String("failed")) {
            out.error = OptionalString(data, "error");
            if (out.error.isEmpty()) out.error = QStringLiteral("physical producer reported failure");
            out.state = QStringLiteral("disconnected");
        }
        const bool producerActive = out.state == QLatin1String("starting") ||
            out.state == QLatin1String("segment_start") ||
            out.state == QLatin1String("running") ||
            out.state == QLatin1String("segment_complete");
        out.producerStatus = producerActive ? QStringLiteral("running") : out.state;
        out.verifierStatus = QStringLiteral("not-emitted");
        out.certificateStatus = QStringLiteral("not-emitted");
        out.terminalSealed = false;
        out.authoritative = out.state != QLatin1String("disconnected");
        return out;
    }

    out.state = RequiredString(root, "state", error);
    if (!error.isEmpty()) return std::nullopt;
    static const QSet<QString> states{
        QStringLiteral("disconnected"), QStringLiteral("running"), QStringLiteral("verifying"),
        QStringLiteral("candidate"), QStringLiteral("exact"), QStringLiteral("rejected")};
    if (!states.contains(out.state)) {
        error = QStringLiteral("invalid telemetry state '%1'").arg(out.state);
        return std::nullopt;
    }
    out.message = RequiredString(root, "message", error);
    if (!error.isEmpty()) return std::nullopt;

    const QJsonObject source = RequiredObject(root, "source", error);
    if (!error.isEmpty()) return std::nullopt;
    out.sourceMode = RequiredString(source, "mode", error);
    if (!error.isEmpty()) return std::nullopt;
    if (out.sourceMode != QLatin1String("live") && out.sourceMode != QLatin1String("replay")) {
        error = QStringLiteral("source.mode must be 'live' or 'replay'");
        return std::nullopt;
    }
    out.artifactPath = OptionalString(source, "artifact_path");
    out.artifactSha256 = OptionalString(source, "artifact_sha256").toLower();
    if (out.sourceMode == QLatin1String("replay")) {
        static const QRegularExpression sha(QStringLiteral("^[0-9a-f]{64}$"));
        if (out.artifactPath.isEmpty() || !sha.match(out.artifactSha256).hasMatch()) {
            error = QStringLiteral("replay source requires artifact_path and lowercase SHA-256");
            return std::nullopt;
        }
    }

    const QJsonObject engine = RequiredObject(root, "engine", error);
    if (!error.isEmpty()) return std::nullopt;
    out.engineId = RequiredString(engine, "id", error);
    if (!error.isEmpty()) return std::nullopt;
    out.engineVersion = OptionalString(engine, "version");
    out.engineProfile = OptionalString(engine, "profile");
    const QJsonValue engineShift = engine.value(QStringLiteral("shift"));
    if (engineShift.isString()) {
        out.engineShift = engineShift.toString();
    } else if (engineShift.isDouble() && std::floor(engineShift.toDouble()) == engineShift.toDouble()) {
        out.engineShift = QString::number(static_cast<qlonglong>(engineShift.toDouble()));
    }
    out.computeShift = OptionalPositiveInt(engine, "shift");

    const QJsonObject domain = RequiredObject(root, "domain", error);
    if (!error.isEmpty()) return std::nullopt;
    out.domainId = RequiredString(domain, "id", error);
    if (!error.isEmpty()) return std::nullopt;
    out.domainStart = RequiredString(domain, "start", error);
    if (!error.isEmpty() || !ValidateDecimalField(out.domainStart, "domain.start", true, error)) return std::nullopt;
    out.domainCurrent = RequiredString(domain, "current", error);
    if (!error.isEmpty() || !ValidateDecimalField(out.domainCurrent, "domain.current", true, error)) return std::nullopt;
    out.domainEnd = RequiredString(domain, "end", error);
    if (!error.isEmpty() || !ValidateDecimalField(out.domainEnd, "domain.end", true, error)) return std::nullopt;
    out.rowsCompleted = RequiredString(domain, "rows_completed", error);
    if (!error.isEmpty() || !ValidateDecimalField(out.rowsCompleted, "domain.rows_completed", false, error)) return std::nullopt;
    out.rowsTotal = RequiredString(domain, "rows_total", error);
    if (!error.isEmpty() || !ValidateDecimalField(out.rowsTotal, "domain.rows_total", false, error)) return std::nullopt;
    out.rateRowsPerSecond = OptionalFiniteNumber(domain, "rate_rows_s");
    if (!out.rateRowsPerSecond || *out.rateRowsPerSecond < 0.0) {
        error = QStringLiteral("domain.rate_rows_s must be a finite non-negative number");
        return std::nullopt;
    }

    const QJsonObject producer = RequiredObject(root, "producer", error);
    if (!error.isEmpty()) return std::nullopt;
    out.producerStatus = RequiredString(producer, "status", error);
    if (!error.isEmpty()) return std::nullopt;
    const QJsonObject verifier = RequiredObject(root, "verifier", error);
    if (!error.isEmpty()) return std::nullopt;
    out.verifierStatus = RequiredString(verifier, "status", error);
    if (!error.isEmpty()) return std::nullopt;
    const QJsonObject certificate = RequiredObject(root, "certificate", error);
    if (!error.isEmpty()) return std::nullopt;
    out.certificateStatus = RequiredString(certificate, "status", error);
    if (!error.isEmpty()) return std::nullopt;
    out.certificateKind = OptionalString(certificate, "kind");
    out.certificateSha256 = OptionalString(certificate, "sha256").toLower();

    if (root.value(QStringLiteral("gpu")).isObject()) {
        const QJsonObject gpu = root.value(QStringLiteral("gpu")).toObject();
        out.gpuUuid = OptionalString(gpu, "uuid");
        out.gpuName = OptionalString(gpu, "name");
        out.gpuSmUtilPercent = OptionalFiniteNumber(gpu, "sm_util_pct");
        out.gpuSmUtilP5Percent = OptionalFiniteNumber(gpu, "sm_util_p5_pct");
        out.gpuSmUtilMedianPercent = OptionalFiniteNumber(gpu, "sm_util_median_pct");
        out.gpuSmUtilP95Percent = OptionalFiniteNumber(gpu, "sm_util_p95_pct");
        out.gpuDutyAbove90Fraction = OptionalFiniteNumber(gpu, "duty_ge90_fraction");
        out.gpuSampleWindowSeconds = OptionalFiniteNumber(gpu, "sample_window_seconds");
        out.gpuSampleCount = OptionalFiniteNumber(gpu, "sample_count");
        out.gpuSampleIntervalMedianMs = OptionalFiniteNumber(gpu, "sample_interval_median_ms");
        out.gpuSampleIntervalP95Ms = OptionalFiniteNumber(gpu, "sample_interval_p95_ms");
        out.gpuMemoryUtilPercent = OptionalFiniteNumber(gpu, "memory_util_pct");
        out.gpuVramUsedBytes = OptionalString(gpu, "vram_used_bytes");
        out.gpuVramTotalBytes = OptionalString(gpu, "vram_total_bytes");
        out.gpuPowerWatts = OptionalFiniteNumber(gpu, "power_w");
        out.gpuPowerLimitWatts = OptionalFiniteNumber(gpu, "power_limit_w");
        if (!out.gpuPowerLimitWatts) {
            out.gpuPowerLimitWatts = OptionalFiniteNumber(gpu, "power_limit_watts");
        }
        out.gpuTemperatureC = OptionalFiniteNumber(gpu, "temp_c");
        const QString sample = OptionalString(gpu, "sample_utc");
        if (!sample.isEmpty()) out.gpuSampleUtc = QDateTime::fromString(sample, Qt::ISODateWithMs).toUTC();
    }
    if (root.value(QStringLiteral("sieve")).isObject()) {
        out.sieveBound = OptionalString(root.value(QStringLiteral("sieve")).toObject(), "bound");
    }
    if (root.value(QStringLiteral("performance")).isObject()) {
        const QJsonObject performance = root.value(QStringLiteral("performance")).toObject();
        out.kernelPositionsPerSecond = OptionalFiniteNumber(performance, "kernel_positions_s");
        out.e2ePositionsPerSecond = OptionalFiniteNumber(performance, "e2e_positions_s");
        out.powmPerSecond = OptionalFiniteNumber(performance, "powm_s");
        out.gapPairsTestedPerSecond =
            OptionalFiniteNumber(performance, "probable_gap_pairs_tested_s");
        out.kernelDutyFraction = OptionalFiniteNumber(performance, "kernel_duty_fraction");
        out.baselineId = OptionalString(performance, "baseline_id");
        out.performanceRatio = OptionalFiniteNumber(performance, "performance_ratio");
        out.efficiencyPositionsPerJoule = OptionalFiniteNumber(performance, "efficiency_positions_per_joule");
        out.efficiencyRatio = OptionalFiniteNumber(performance, "efficiency_ratio");
        if (!out.efficiencyPositionsPerJoule && out.e2ePositionsPerSecond && out.gpuPowerWatts &&
            *out.gpuPowerWatts > 0.0) {
            out.efficiencyPositionsPerJoule = *out.e2ePositionsPerSecond / *out.gpuPowerWatts;
        }
    }
    if (root.value(QStringLiteral("data")).isObject()) {
        const QJsonObject data = root.value(QStringLiteral("data")).toObject();
        out.numberBits = OptionalPositiveInt(data, "number_bits");
        if (!out.numberBits) out.numberBits = OptionalPositiveInt(data, "bit_length");
        if (const auto emittedShift = OptionalPositiveInt(data, "compute_shift")) {
            out.computeShift = emittedShift;
        }
        if (const auto pairRate = OptionalFiniteNumber(data, "probable_gap_pairs_tested_s")) {
            out.gapPairsTestedPerSecond = pairRate;
        }
        out.cumulativeGapPairsTested = NonNegativeIntegerText(
            data.value(QStringLiteral("cumulative_probable_gap_pairs_tested")));
        out.segmentGapPairsTested = NonNegativeIntegerText(
            data.value(QStringLiteral("segment_probable_gap_pairs_tested")));
    }
    if (root.value(QStringLiteral("queue")).isObject()) {
        const QJsonObject queue = root.value(QStringLiteral("queue")).toObject();
        out.compactPending = OptionalString(queue, "compact_pending");
        out.survivors = OptionalString(queue, "survivors");
        out.exactPending = OptionalString(queue, "exact_pending");
    }
    if (root.value(QStringLiteral("best")).isObject()) {
        const QJsonObject best = root.value(QStringLiteral("best")).toObject();
        out.bestSpan = OptionalString(best, "span");
        out.bestStatus = OptionalString(best, "status");
        if (out.bestStatus.isEmpty()) out.bestStatus = OptionalString(best, "proof_state");
        out.bestGap = OptionalString(best, "gap");
        const QJsonValue merit = best.value(QStringLiteral("merit"));
        if (merit.isString()) out.bestMerit = merit.toString();
        else if (merit.isDouble()) out.bestMerit = QString::number(merit.toDouble(), 'g', 12);
        const QJsonValue magnitude = best.value(QStringLiteral("magnitude"));
        if (magnitude.isString()) out.bestMagnitude = magnitude.toString();
        else if (magnitude.isDouble()) out.bestMagnitude = QString::number(magnitude.toDouble(), 'g', 12);
        const QJsonValue logN = best.value(QStringLiteral("logN"));
        if (logN.isString()) out.bestLogN = logN.toString();
        else if (logN.isDouble()) out.bestLogN = QString::number(logN.toDouble(), 'g', 15);
        out.bestCandidateId = OptionalString(best, "candidate_id");
        out.bestRow = OptionalString(best, "row");
        out.bestBlockHeight = OptionalString(best, "block_height");
        out.bestBlockHash = OptionalString(best, "block_hash");
        out.bestEndpointLeft = OptionalString(best, "endpoint_left");
        out.bestEndpointRight = OptionalString(best, "endpoint_right");
    }

    static const QRegularExpression sha256Pattern(QStringLiteral("^[0-9a-f]{64}$"));
    const bool terminalState = out.state == QLatin1String("candidate") ||
        out.state == QLatin1String("exact") || out.state == QLatin1String("rejected");
    out.terminalSealed = terminalState && !out.artifactPath.isEmpty() &&
        sha256Pattern.match(out.artifactSha256).hasMatch();
    out.authoritative = out.state != QLatin1String("disconnected");
    return out;
}

std::optional<FrontierGapEvent>
FrontierTelemetryReader::parseGapEventLine(const QByteArray& line, QString& error) const
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        error = QStringLiteral("gap event is not a JSON object: %1").arg(parseError.errorString());
        return std::nullopt;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("schema")).toString() !=
        QLatin1String("frontier-highbit-gap-candidate-v2")) {
        error = QStringLiteral("unsupported gap event schema");
        return std::nullopt;
    }

    FrontierGapEvent event;
    event.runId = RequiredString(root, "run_id", error);
    if (!error.isEmpty()) return std::nullopt;
    const QJsonValue sequence = root.value(QStringLiteral("sequence"));
    if (!sequence.isDouble() || sequence.toDouble() < 0.0 ||
        std::floor(sequence.toDouble()) != sequence.toDouble() ||
        sequence.toDouble() > 9007199254740991.0) {
        error = QStringLiteral("gap event sequence is not an exact non-negative integer");
        return std::nullopt;
    }
    event.sequence = static_cast<qint64>(sequence.toDouble());
    const QString observed = RequiredString(root, "observed_utc", error);
    if (!error.isEmpty()) return std::nullopt;
    event.observedUtc = QDateTime::fromString(observed, Qt::ISODateWithMs);
    if (!event.observedUtc.isValid()) event.observedUtc = QDateTime::fromString(observed, Qt::ISODate);
    if (!event.observedUtc.isValid()) {
        error = QStringLiteral("gap event observed_utc is invalid");
        return std::nullopt;
    }
    event.observedUtc = event.observedUtc.toUTC();
    event.domainId = OptionalString(root, "domain");
    event.segment = QString::number(static_cast<qulonglong>(
        root.value(QStringLiteral("segment")).toDouble()));
    event.leftGlobalIndex = QString::number(static_cast<qulonglong>(
        root.value(QStringLiteral("left_global_index")).toDouble()));
    event.rightGlobalIndex = QString::number(static_cast<qulonglong>(
        root.value(QStringLiteral("right_global_index")).toDouble()));

    const QJsonValue gap = root.value(QStringLiteral("probable_gap"));
    const QJsonValue merit = root.value(QStringLiteral("merit_probable"));
    if (!gap.isDouble() || gap.toDouble() <= 0.0 || std::floor(gap.toDouble()) != gap.toDouble() ||
        !merit.isDouble() || !std::isfinite(merit.toDouble()) || merit.toDouble() <= 0.0) {
        error = QStringLiteral("gap event has invalid probable_gap or merit_probable");
        return std::nullopt;
    }
    event.gap = QString::number(static_cast<qulonglong>(gap.toDouble()));
    event.merit = QString::number(merit.toDouble(), 'g', 15);
    const QJsonValue exact = root.value(QStringLiteral("exact_gap"));
    if (exact.isDouble() && exact.toDouble() > 0.0 &&
        exact.toDouble() <= 9007199254740991.0 &&
        std::floor(exact.toDouble()) == exact.toDouble()) {
        event.exactGap = QString::number(static_cast<qulonglong>(exact.toDouble()));
    }
    event.meritDecimal = OptionalString(root, "merit_decimal");
    event.epistemicStatus = OptionalString(root, "epistemic_status");
    if (m_strictGapEventsOnly) {
        if (event.exactGap.isEmpty() || event.exactGap != event.gap) {
            error = QStringLiteral("strict gap event exact_gap is absent or differs from probable_gap");
            return std::nullopt;
        }
        if (event.epistemicStatus != QLatin1String("EXACT")) {
            error = QStringLiteral("strict gap event epistemic_status is not EXACT");
            return std::nullopt;
        }
        bool meritDecimalOk = false;
        const double exactMerit = event.meritDecimal.toDouble(&meritDecimalOk);
        // Compare the two producer fields before formatting either one.  The
        // UI's legacy 15-significant-digit QString representation is only for
        // display and must not reject a valid long merit_decimal spelling.
        const double displayedMerit = merit.toDouble();
        if (!meritDecimalOk || !std::isfinite(exactMerit) || exactMerit <= 0.0 ||
            exactMerit != displayedMerit) {
            error = QStringLiteral("strict gap event merit_decimal is absent or inconsistent");
            return std::nullopt;
        }
        // Preserve the producer's higher-precision spelling for tooltips and
        // downstream conversion; graph geometry still uses a finite double.
        event.merit = event.meritDecimal;
    }
    event.proofState = OptionalString(root, "proof_state");
    event.networkOutcome = OptionalString(root, "network_outcome");
    if (event.networkOutcome.isEmpty()) {
        event.networkOutcome = OptionalString(root, "networkOutcome");
    }
    event.candidateId = OptionalString(root, "candidate_id");
    event.endpointLeft = OptionalString(root, "endpoint_left");
    event.endpointRight = OptionalString(root, "endpoint_right");
    event.blockHeight = OptionalString(root, "block_height");
    event.blockHash = OptionalString(root, "block_hash");
    event.certificateKind = OptionalString(root, "certificate_kind");
    event.certificateSha256 = OptionalString(root, "certificate_sha256");
    event.gpuUuid = OptionalString(root, "gpu_uuid");
    event.numberBits = OptionalPositiveInt(root, "number_bits");
    if (!event.numberBits) event.numberBits = OptionalPositiveInt(root, "bit_length");
    event.computeShift = OptionalPositiveInt(root, "compute_shift");
    return event;
}

void FrontierTelemetryReader::pollNow()
{
    if (m_path.isEmpty()) {
        publishError(QStringLiteral("no telemetry source configured"));
        return;
    }

    const QFileInfo info(m_path);
    if (!info.exists() || !info.isFile()) {
        publishError(QStringLiteral("telemetry file is absent: %1").arg(m_path));
        return;
    }
    if (m_lastSize >= 0 && info.size() < m_lastSize) {
        m_lastSize = info.size();
        m_readOffset = -1;
        m_pendingBytes.clear();
        m_runId.clear();
        m_sequence = -1;
        m_gapRunId.clear();
        m_gapSequence = -1;
        m_haveGood = false;
        m_rowsRateWindow.reset();
        m_gapPairsRateWindow.reset();
        publishError(QStringLiteral("telemetry file was truncated; authority withdrawn"));
        return;
    }

    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly)) {
        publishError(QStringLiteral("telemetry file cannot be opened read-only: %1").arg(file.errorString()));
        return;
    }
    const qint64 size = file.size();
    if (m_strictGapEventsOnly && size > InitialTelemetryBackfillBytes) {
        publishError(QStringLiteral("strict gap feed exceeds 32 MiB"));
        return;
    }
    m_lastSize = size;
    bool initialBackfill = false;
    qint64 startOffset = m_readOffset;
    if (startOffset < 0) {
        initialBackfill = true;
        startOffset = m_strictGapEventsOnly
            ? 0 : qMax<qint64>(0, size - InitialTelemetryBackfillBytes);
    }
    if (startOffset > size || !file.seek(startOffset)) {
        publishError(QStringLiteral("telemetry incremental seek failed"));
        return;
    }
    QByteArray incoming = file.readAll();
    m_readOffset = size;
    if (initialBackfill && startOffset > 0) {
        const qsizetype firstNewline = incoming.indexOf('\n');
        if (firstNewline < 0) {
            publishError(QStringLiteral("telemetry backfill contains no complete record"));
            return;
        }
        incoming.remove(0, firstNewline + 1);
    }
    if (incoming.isEmpty()) {
        publishStaleIfNeeded();
        return;
    }
    QByteArray batch = m_pendingBytes + incoming;
    const qsizetype completeEnd = batch.lastIndexOf('\n');
    if (completeEnd < 0) {
        if (batch.size() > MaximumTelemetryLineBytes) {
            m_pendingBytes.clear();
            publishError(QStringLiteral("telemetry record exceeds one MiB"));
        } else {
            m_pendingBytes = batch;
        }
        return;
    }
    m_pendingBytes = batch.mid(completeEnd + 1);
    batch.truncate(completeEnd);

    bool acceptedTelemetry = false;
    const QList<QByteArray> lines = batch.split('\n');
    for (QByteArray line : lines) {
        if (!line.isEmpty() && line.endsWith('\r')) line.chop(1);
        if (line.isEmpty() || line.size() > MaximumTelemetryLineBytes) {
            if (m_strictGapEventsOnly) {
                publishError(QStringLiteral("strict gap feed contains empty or oversized record"));
                return;
            }
            continue;
        }
        QJsonParseError envelopeError;
        const QJsonDocument envelope = QJsonDocument::fromJson(line, &envelopeError);
        if (envelopeError.error != QJsonParseError::NoError || !envelope.isObject()) {
            if (m_strictGapEventsOnly) {
                publishError(QStringLiteral("strict gap feed contains malformed JSON"));
                return;
            }
            continue;
        }
        const QString schema = envelope.object().value(QStringLiteral("schema")).toString();
        if (schema == QLatin1String("frontier-highbit-gap-candidate-v2")) {
            QString eventError;
            const auto event = parseGapEventLine(line, eventError);
            if (!event) {
                publishError(QStringLiteral("gap event rejected: %1").arg(eventError));
                return;
            }
            if (m_strictGapEventsOnly && !m_gapRunId.isEmpty() &&
                event->runId != m_gapRunId) {
                publishError(QStringLiteral("strict gap feed changed run_id"));
                return;
            }
            if (!m_gapRunId.isEmpty() && event->runId == m_gapRunId &&
                event->sequence <= m_gapSequence) {
                publishError(QStringLiteral("gap event sequence duplicate or regression"));
                return;
            }
            m_gapRunId = event->runId;
            m_gapSequence = event->sequence;
            if (onGapEvent) onGapEvent(*event);
            continue;
        }
        if (m_strictGapEventsOnly) {
            publishError(QStringLiteral("strict gap feed contains unsupported schema"));
            return;
        }
        if (schema != QLatin1String("gapcoin-frontier-telemetry-v1")) continue;

        QString parseError;
        auto parsed = parseLine(line, parseError);
        if (!parsed) continue;
        if (!FrontierTelemetryRecordAdvancesRun(m_haveGood ? m_runId.toStdString() : std::string{},
                                                m_haveGood ? m_sequence : -1,
                                                parsed->runId.toStdString(),
                                                parsed->state.toStdString(),
                                                parsed->sequence)) continue;

        parsed->e2eWindowPositionsPerSecond = m_rowsRateWindow.push(
            parsed->runId, parsed->observedUtc.toMSecsSinceEpoch(), parsed->rowsTotal);
        parsed->gapPairsWindowPerSecond = m_gapPairsRateWindow.push(
            parsed->runId, parsed->observedUtc.toMSecsSinceEpoch(),
            parsed->cumulativeGapPairsTested);

        m_runId = parsed->runId;
        m_sequence = parsed->sequence;
        m_lastGood = *parsed;
        m_haveGood = true;
        acceptedTelemetry = true;

        const bool explicitCandidate = parsed->state == QLatin1String("candidate") ||
            parsed->state == QLatin1String("exact");
        // A cumulative candidate count on an ordinary running heartbeat does
        // not describe a new event.  Converting every later heartbeat into a
        // graph point creates thousands of synthetic duplicates during a
        // backlog replay and can monopolize the GUI thread.  Event emission is
        // authoritative only for an explicit event state here; modern miners
        // additionally use the dedicated candidate envelope handled above.
        if (explicitCandidate &&
            !parsed->bestSpan.isEmpty() && !parsed->bestMerit.isEmpty() && onGapEvent) {
            FrontierGapEvent event;
            event.runId = parsed->runId;
            event.sequence = parsed->sequence;
            event.observedUtc = parsed->observedUtc;
            event.domainId = parsed->domainId;
            event.segment = parsed->segment;
            event.candidateId = parsed->bestCandidateId;
            event.gap = parsed->bestGap.isEmpty() ? parsed->bestSpan : parsed->bestGap;
            event.merit = parsed->bestMerit;
            event.proofState = parsed->bestStatus;
            event.networkOutcome = parsed->raw.value(QStringLiteral("network_outcome")).toString();
            if (event.networkOutcome.isEmpty()) {
                event.networkOutcome = parsed->raw.value(QStringLiteral("networkOutcome")).toString();
            }
            event.leftGlobalIndex = parsed->leftGlobalIndex;
            event.rightGlobalIndex = parsed->rightGlobalIndex;
            event.endpointLeft = parsed->bestEndpointLeft;
            event.endpointRight = parsed->bestEndpointRight;
            event.blockHeight = parsed->bestBlockHeight;
            event.blockHash = parsed->bestBlockHash;
            event.certificateKind = parsed->certificateKind;
            event.certificateSha256 = parsed->certificateSha256;
            event.numberBits = parsed->numberBits;
            event.computeShift = parsed->computeShift;
            onGapEvent(event);
        }
    }
    if (!acceptedTelemetry) {
        publishStaleIfNeeded();
        return;
    }

    m_lastPublishedError.clear();
    m_lastPublishedStale = false;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const qint64 observedAge = m_lastGood.observedUtc.msecsTo(now);
    const qint64 fileAge = info.lastModified().toUTC().msecsTo(now);
    if (!m_lastGood.terminalSealed &&
        (observedAge > StaleAfterMilliseconds || fileAge > StaleAfterMilliseconds)) {
        publishError(QStringLiteral("telemetry stale on arrival (sequence %1)").arg(m_lastGood.sequence), true);
        return;
    }
    if (onSnapshot) onSnapshot(m_lastGood);
}

std::optional<FrontierGapEvent> LoadFrontierExactGapReceipt(
    const QString& path,
    QString& error,
    const QStringList& candidateTelemetrySources)
{
    const auto readJson = [&error](const QString& sourcePath) -> std::optional<QJsonObject> {
        QFile file(sourcePath);
        if (!file.open(QIODevice::ReadOnly)) {
            error = QStringLiteral("cannot open exact receipt input: %1").arg(sourcePath);
            return std::nullopt;
        }
        const QByteArray bytes = file.read(MaximumTelemetryLineBytes + 1);
        if (bytes.size() > MaximumTelemetryLineBytes) {
            error = QStringLiteral("exact receipt input exceeds one MiB: %1").arg(sourcePath);
            return std::nullopt;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            error = QStringLiteral("invalid exact receipt JSON: %1").arg(parseError.errorString());
            return std::nullopt;
        }
        return document.object();
    };
    const auto sha256 = [&error](const QString& sourcePath) -> QString {
        QFile file(sourcePath);
        if (!file.open(QIODevice::ReadOnly)) {
            error = QStringLiteral("cannot hash exact receipt input: %1").arg(sourcePath);
            return {};
        }
        QCryptographicHash hash(QCryptographicHash::Sha256);
        while (!file.atEnd()) hash.addData(file.read(1024 * 1024));
        return QString::fromLatin1(hash.result().toHex());
    };

    const auto receipt = readJson(path);
    if (!receipt) return std::nullopt;
    if (receipt->value(QStringLiteral("schema")).toString() !=
            QLatin1String("gapcoin-frontier-exact-gap-receipt-v1") ||
        receipt->value(QStringLiteral("status")).toString() !=
            QLatin1String("EXACT_CONSECUTIVE_PRIME_GAP_LOCAL")) {
        error = QStringLiteral("unsupported or non-exact gap receipt");
        return std::nullopt;
    }

    // Current exact-CPU controller receipt. It binds the verified endpoints
    // to the immutable source candidate line SHA and echoes the source run /
    // sequence. The older transcript receipt remains supported below.
    if (receipt->contains(QStringLiteral("source_candidate_line_sha256"))) {
        static const QSet<QString> requiredKeys{
            QStringLiteral("claim_scope"), QStringLiteral("endpoint_verification"),
            QStringLiteral("gap"), QStringLiteral("input_path"),
            QStringLiteral("input_sha256"), QStringLiteral("left"),
            QStringLiteral("left_global_index"), QStringLiteral("merit"),
            QStringLiteral("observed_utc"), QStringLiteral("pari_transcript_path"),
            QStringLiteral("pari_transcript_sha256"), QStringLiteral("right"),
            QStringLiteral("right_global_index"), QStringLiteral("schema"),
            QStringLiteral("source_candidate_line_sha256"),
            QStringLiteral("source_candidate_path"), QStringLiteral("source_run_id"),
            QStringLiteral("source_sequence"), QStringLiteral("status")};
        if (receipt->size() != requiredKeys.size()) {
            error = QStringLiteral("exact CPU receipt schema keys invalid");
            return std::nullopt;
        }
        for (auto it = receipt->constBegin(); it != receipt->constEnd(); ++it) {
            if (!requiredKeys.contains(it.key())) {
                error = QStringLiteral("exact CPU receipt contains an unknown key");
                return std::nullopt;
            }
        }
        const QJsonObject verification = receipt->value(
            QStringLiteral("endpoint_verification")).toObject();
        static const QSet<QString> verificationKeys{
            QStringLiteral("executable_sha256"), QStringLiteral("left_isprime"),
            QStringLiteral("method"),
            QStringLiteral("nextprime_left_plus_one_equals_right"),
            QStringLiteral("right_isprime")};
        if (verification.size() != verificationKeys.size()) {
            error = QStringLiteral("exact CPU endpoint verification schema invalid");
            return std::nullopt;
        }
        for (auto it = verification.constBegin(); it != verification.constEnd(); ++it) {
            if (!verificationKeys.contains(it.key())) {
                error = QStringLiteral("exact CPU endpoint verification contains an unknown key");
                return std::nullopt;
            }
        }
        static const QRegularExpression shaPattern(QStringLiteral("^[0-9a-f]{64}$"));
        const QString executableSha = verification.value(
            QStringLiteral("executable_sha256")).toString().toLower();
        const QString inputSha = receipt->value(QStringLiteral("input_sha256"))
                                     .toString().toLower();
        const QString sourceSha = receipt->value(
            QStringLiteral("source_candidate_line_sha256")).toString().toLower();
        const QString transcriptSha = receipt->value(
            QStringLiteral("pari_transcript_sha256")).toString().toLower();
        if (!shaPattern.match(executableSha).hasMatch() ||
            !shaPattern.match(inputSha).hasMatch() ||
            !shaPattern.match(sourceSha).hasMatch() ||
            !shaPattern.match(transcriptSha).hasMatch() ||
            verification.value(QStringLiteral("method")).toString() !=
                QLatin1String("PARI_GP_ISPRIME_AND_NEXTPRIME") ||
            !verification.value(QStringLiteral("left_isprime")).toBool() ||
            !verification.value(QStringLiteral("right_isprime")).toBool() ||
            !verification.value(
                QStringLiteral("nextprime_left_plus_one_equals_right")).toBool()) {
            error = QStringLiteral("exact CPU endpoint verification is incomplete");
            return std::nullopt;
        }
        const QJsonValue gapValue = receipt->value(QStringLiteral("gap"));
        const QJsonValue leftIndexValue = receipt->value(QStringLiteral("left_global_index"));
        const QJsonValue rightIndexValue = receipt->value(QStringLiteral("right_global_index"));
        const QJsonValue sequenceValue = receipt->value(QStringLiteral("source_sequence"));
        const auto exactInteger = [](const QJsonValue& value) -> std::optional<qulonglong> {
            if (!value.isDouble()) return std::nullopt;
            const double number = value.toDouble();
            if (!std::isfinite(number) || number < 0.0 || std::floor(number) != number ||
                number > 9007199254740991.0) return std::nullopt;
            return static_cast<qulonglong>(number);
        };
        const auto gap = exactInteger(gapValue);
        const auto leftIndex = exactInteger(leftIndexValue);
        const auto rightIndex = exactInteger(rightIndexValue);
        const auto sequence = exactInteger(sequenceValue);
        const QString left = receipt->value(QStringLiteral("left")).toString();
        const QString right = receipt->value(QStringLiteral("right")).toString();
        const QString runId = receipt->value(QStringLiteral("source_run_id")).toString();
        bool meritOk = false;
        const QString merit = receipt->value(QStringLiteral("merit")).toString();
        const double meritNumber = merit.toDouble(&meritOk);
        QDateTime observed = QDateTime::fromString(
            receipt->value(QStringLiteral("observed_utc")).toString(), Qt::ISODateWithMs);
        if (!observed.isValid()) observed = QDateTime::fromString(
            receipt->value(QStringLiteral("observed_utc")).toString(), Qt::ISODate);
        if (!gap || !leftIndex || !rightIndex || !sequence || runId.isEmpty() ||
            *rightIndex <= *leftIndex || 2ULL * (*rightIndex - *leftIndex) != *gap ||
            !DecimalDifferenceEquals(left, right, *gap) || !meritOk || meritNumber <= 0.0 ||
            !observed.isValid()) {
            error = QStringLiteral("exact CPU receipt mathematical/source binding invalid");
            return std::nullopt;
        }

        const QString sourceCandidatePath = receipt->value(
            QStringLiteral("source_candidate_path")).toString();
        const auto resolved = ResolveCandidateLine(sourceSha, sourceCandidatePath,
                                                   candidateTelemetrySources);
        if (!resolved) {
            error = QStringLiteral(
                "exact CPU receipt source candidate line is unavailable or SHA-mismatched");
            return std::nullopt;
        }
        const QJsonObject& sourceCandidate = resolved->source;
        const QJsonValue candidateSequenceValue = sourceCandidate.value(
            QStringLiteral("sequence"));
        const QJsonValue candidateGapValue = sourceCandidate.value(
            QStringLiteral("probable_gap"));
        const QJsonValue candidateLeftIndexValue = sourceCandidate.value(
            QStringLiteral("left_global_index"));
        const QJsonValue candidateRightIndexValue = sourceCandidate.value(
            QStringLiteral("right_global_index"));
        const auto candidateSequence = exactInteger(candidateSequenceValue);
        const auto candidateGap = exactInteger(candidateGapValue);
        const auto candidateLeftIndex = exactInteger(candidateLeftIndexValue);
        const auto candidateRightIndex = exactInteger(candidateRightIndexValue);
        QDateTime discovered = QDateTime::fromString(
            sourceCandidate.value(QStringLiteral("observed_utc")).toString(),
            Qt::ISODateWithMs);
        if (!discovered.isValid()) discovered = QDateTime::fromString(
            sourceCandidate.value(QStringLiteral("observed_utc")).toString(), Qt::ISODate);
        const QString candidateRunId = sourceCandidate.value(
            QStringLiteral("run_id")).toString();
        if (sourceCandidate.value(QStringLiteral("schema")).toString() !=
                QLatin1String("frontier-highbit-gap-candidate-v2") ||
            !candidateSequence || !candidateGap || !candidateLeftIndex ||
            !candidateRightIndex || !discovered.isValid() ||
            candidateRunId != runId || *candidateSequence != *sequence ||
            *candidateGap != *gap || *candidateLeftIndex != *leftIndex ||
            *candidateRightIndex != *rightIndex) {
            error = QStringLiteral("exact CPU receipt does not match its hash-bound candidate");
            return std::nullopt;
        }

        FrontierGapEvent event;
        event.runId = runId;
        event.sequence = static_cast<qint64>(*sequence);
        event.observedUtc = discovered.toUTC();
        event.verifiedUtc = observed.toUTC();
        event.domainId = sourceCandidate.value(QStringLiteral("domain")).toString();
        event.segment = QString::number(static_cast<qulonglong>(
            sourceCandidate.value(QStringLiteral("segment")).toDouble()));
        event.candidateId = QStringLiteral("candidate-") + sourceSha.left(16);
        if (!error.isEmpty()) return std::nullopt;
        event.gap = QString::number(*gap);
        event.exactGap = event.gap;
        event.merit = merit;
        event.proofState = QStringLiteral("EXACT CONSECUTIVE PRIME GAP / LOCAL SEALED TRANSCRIPT");
        event.leftGlobalIndex = QString::number(*leftIndex);
        event.rightGlobalIndex = QString::number(*rightIndex);
        event.endpointLeft = left;
        event.endpointRight = right;
        event.certificateKind = QStringLiteral("PARI GP ISPRIME + NEXTPRIME TRANSCRIPT");
        event.certificateSha256 = transcriptSha;
        event.numberBits = OptionalPositiveInt(sourceCandidate, "number_bits");
        if (!event.numberBits) event.numberBits = OptionalPositiveInt(
            sourceCandidate, "bit_length");
        event.computeShift = OptionalPositiveInt(sourceCandidate, "compute_shift");
        event.gpuUuid = OptionalString(sourceCandidate, "gpu_uuid");
        if (event.gpuUuid.isEmpty()) event.gpuUuid = resolved->gpuUuid;
        return event;
    }
    const QJsonObject checks = receipt->value(QStringLiteral("checks")).toObject();
    if (!checks.value(QStringLiteral("left_isprime")).toBool() ||
        !checks.value(QStringLiteral("right_isprime")).toBool() ||
        !checks.value(QStringLiteral("nextprime_left_plus_one_equals_right")).toBool() ||
        !checks.value(QStringLiteral("sorted_probable_queue_adjacent")).toBool() ||
        checks.value(QStringLiteral("probable_queue_overflow")).toBool(true)) {
        error = QStringLiteral("exact receipt checks are incomplete or false");
        return std::nullopt;
    }
    const QString sourcePath = receipt->value(QStringLiteral("source_event_path")).toString();
    const QString expectedSourceSha =
        receipt->value(QStringLiteral("source_event_sha256")).toString().toLower();
    if (sourcePath.isEmpty() || expectedSourceSha.size() != 64) {
        error = QStringLiteral("exact receipt source binding is absent");
        return std::nullopt;
    }
    const QString actualSourceSha = sha256(sourcePath);
    if (!error.isEmpty()) return std::nullopt;
    if (actualSourceSha != expectedSourceSha) {
        error = QStringLiteral("exact receipt source SHA-256 mismatch");
        return std::nullopt;
    }
    const auto source = readJson(sourcePath);
    if (!source) return std::nullopt;
    if (source->value(QStringLiteral("schema")).toString() !=
        QLatin1String("gapcoin-frontier-exact-gap-event-v1")) {
        error = QStringLiteral("exact receipt source schema is unsupported");
        return std::nullopt;
    }

    const double gapNumber = receipt->value(QStringLiteral("gap")).toDouble(-1.0);
    if (gapNumber <= 0.0 || std::floor(gapNumber) != gapNumber ||
        checks.value(QStringLiteral("gap_equals_right_minus_left")).toDouble(-2.0) != gapNumber) {
        error = QStringLiteral("exact receipt gap binding is invalid");
        return std::nullopt;
    }
    const QString merit = receipt->value(QStringLiteral("merit")).toString();
    bool meritOk = false;
    if (merit.toDouble(&meritOk) <= 0.0 || !meritOk) {
        error = QStringLiteral("exact receipt merit is invalid");
        return std::nullopt;
    }

    static const QRegularExpression timestampPattern(
        QStringLiteral("(\\d{8}T\\d{9}Z)"));
    const QString timestampText = timestampPattern.match(QFileInfo(path).completeBaseName()).captured(1);
    const QDateTime observed = QDateTime::fromString(timestampText,
                                                     QStringLiteral("yyyyMMdd'T'HHmmsszzz'Z'"));
    if (!observed.isValid()) {
        error = QStringLiteral("exact receipt filename has no millisecond UTC timestamp");
        return std::nullopt;
    }

    FrontierGapEvent event;
    event.runId = source->value(QStringLiteral("source_run_id")).toString();
    event.sequence = static_cast<qint64>(source->value(QStringLiteral("source_sequence")).toDouble(-1));
    event.observedUtc = QDateTime(observed.date(), observed.time(), Qt::UTC);
    event.domainId = source->value(QStringLiteral("domain")).toString();
    event.segment = QString::number(static_cast<qulonglong>(
        source->value(QStringLiteral("segment")).toDouble()));
    event.leftGlobalIndex = QString::number(static_cast<qulonglong>(
        source->value(QStringLiteral("left_global_index")).toDouble()));
    event.rightGlobalIndex = QString::number(static_cast<qulonglong>(
        source->value(QStringLiteral("right_global_index")).toDouble()));
    event.endpointLeft = receipt->value(QStringLiteral("left")).toString();
    event.endpointRight = receipt->value(QStringLiteral("right")).toString();
    event.gap = QString::number(static_cast<qulonglong>(gapNumber));
    event.exactGap = event.gap;
    event.merit = merit;
    event.proofState = QStringLiteral("EXACT CONSECUTIVE PRIME GAP / LOCAL SEALED TRANSCRIPT");
    event.certificateKind =
        QStringLiteral("PARI ISPRIME + NEXTPRIME TRANSCRIPT / NO PORTABLE CERTIFICATE");
    event.certificateSha256 =
        receipt->value(QStringLiteral("pari_transcript_sha256")).toString();
    event.numberBits = OptionalPositiveInt(*source, "number_bits");
    if (!event.numberBits) event.numberBits = OptionalPositiveInt(*source, "bit_length");
    event.computeShift = OptionalPositiveInt(*source, "compute_shift");
    event.gpuUuid = source->value(QStringLiteral("gpu_uuid")).toString();
    const QString receiptSha = sha256(path);
    if (!error.isEmpty()) return std::nullopt;
    event.candidateId = QStringLiteral("receipt-") + receiptSha.left(16);
    return event;
}

FrontierExactReceiptDirectoryIndex::FrontierExactReceiptDirectoryIndex(
    QStringList candidateTelemetrySources)
    : m_candidateTelemetrySources(std::move(candidateTelemetrySources))
{
}

FrontierExactReceiptDirectoryScan FrontierExactReceiptDirectoryIndex::scan(
    const QString& directoryPath)
{
    m_scanDirectory.clear();
    m_scanReceipts.clear();
    m_scanCursor = 0;
    FrontierExactReceiptDirectoryScan total;
    bool complete = false;
    while (!complete) {
        const FrontierExactReceiptDirectoryScan step = scanStep(directoryPath, 4096, &complete);
        total.filesDiscovered = step.filesDiscovered;
        total.inventoryCount = step.inventoryCount;
        total.unchangedFiles += step.unchangedFiles;
        total.hashedFiles += step.hashedFiles;
        total.parsedFiles += step.parsedFiles;
        total.duplicateFiles += step.duplicateFiles;
        total.rejectedFiles += step.rejectedFiles;
        total.added += step.added;
        total.errors += step.errors;
    }
    return total;
}

FrontierExactReceiptDirectoryScan FrontierExactReceiptDirectoryIndex::scanStep(
    const QString& directoryPath, qsizetype maximumEntries, bool* complete)
{
    FrontierExactReceiptDirectoryScan out;
    const QString normalized = QDir::toNativeSeparators(directoryPath);
    if (m_scanDirectory != normalized || m_scanCursor >= m_scanReceipts.size()) {
        m_scanDirectory = normalized;
        m_scanReceipts = QDir(directoryPath).entryInfoList(
            {QStringLiteral("*.receipt.json")}, QDir::Files | QDir::Readable, QDir::Name);
        m_scanCursor = 0;
    }
    out.filesDiscovered = static_cast<qulonglong>(m_scanReceipts.size());
    maximumEntries = std::clamp<qsizetype>(maximumEntries, 1, 4096);
    const qsizetype end = std::min<qsizetype>(
        m_scanReceipts.size(), m_scanCursor + maximumEntries);

    for (; m_scanCursor < end; ++m_scanCursor) {
        const QFileInfo& receipt = m_scanReceipts.at(m_scanCursor);
        const QString path = receipt.absoluteFilePath();
        const QString key = QDir::toNativeSeparators(path).toLower();
        const qint64 size = receipt.size();
        const qint64 modifiedUtcMs = receipt.lastModified().toUTC().toMSecsSinceEpoch();
        const auto previous = m_entries.constFind(key);
        if (previous != m_entries.cend() && previous->size == size &&
            previous->modifiedUtcMs == modifiedUtcMs) {
            ++out.unchangedFiles;
            continue;
        }
        if (previous != m_entries.cend() && previous->accepted) {
            ++out.rejectedFiles;
            out.errors.append(QStringLiteral("accepted create-only receipt changed: %1").arg(path));
            continue;
        }

        Entry entry;
        entry.size = size;
        entry.modifiedUtcMs = modifiedUtcMs;
        entry.fileSha256 = HashFileSha256(path).toLower();
        ++out.hashedFiles;
        if (entry.fileSha256.size() != 64) {
            ++out.rejectedFiles;
            out.errors.append(QStringLiteral("receipt SHA-256 unavailable: %1").arg(path));
            m_entries.insert(key, entry);
            continue;
        }
        if (m_acceptedHashes.contains(entry.fileSha256)) {
            entry.accepted = true;
            ++out.duplicateFiles;
            m_entries.insert(key, entry);
            continue;
        }

        QString error;
        ++out.parsedFiles;
        const auto event = LoadFrontierExactGapReceipt(path, error,
                                                       m_candidateTelemetrySources);
        if (!event) {
            ++out.rejectedFiles;
            out.errors.append(QStringLiteral("%1: %2").arg(path, error));
            m_entries.insert(key, entry);
            continue;
        }

        entry.accepted = true;
        m_entries.insert(key, entry);
        m_acceptedHashes.insert(entry.fileSha256);
        out.added.append({path, entry.fileSha256, *event});
    }
    out.inventoryCount = static_cast<qulonglong>(m_acceptedHashes.size());
    const bool finished = m_scanCursor >= m_scanReceipts.size();
    if (complete) *complete = finished;
    if (finished) {
        m_scanDirectory.clear();
        m_scanReceipts.clear();
        m_scanCursor = 0;
    }
    return out;
}

FrontierResourceTelemetrySnapshot LoadFrontierResourceTelemetry(const QString& path)
{
    FrontierResourceTelemetrySnapshot out;
    out.path = QDir::toNativeSeparators(path);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        out.error = QStringLiteral("resource telemetry unavailable");
        return out;
    }
    const qint64 size = file.size();
    const qint64 take = qMin<qint64>(size, MaximumTelemetryLineBytes + 2);
    if (!file.seek(size - take)) {
        out.error = QStringLiteral("resource telemetry tail seek failed");
        return out;
    }
    const QByteArray tail = file.read(take);
    const qsizetype completeEnd = tail.lastIndexOf('\n');
    const qsizetype previousEnd = completeEnd > 0 ? tail.lastIndexOf('\n', completeEnd - 1) : -1;
    if (completeEnd < 0 || (previousEnd < 0 && size > take)) {
        out.error = QStringLiteral("resource telemetry has no bounded complete record");
        return out;
    }
    QByteArray line = tail.mid(previousEnd + 1, completeEnd - previousEnd - 1);
    if (line.endsWith('\r')) line.chop(1);
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        out.error = QStringLiteral("resource telemetry JSON invalid");
        return out;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("schema")).toString() !=
        QLatin1String("gapcoin-frontier-resource-telemetry-v1")) {
        out.error = QStringLiteral("resource telemetry schema unsupported");
        return out;
    }
    const double sequence = root.value(QStringLiteral("sequence")).toDouble(-1.0);
    if (sequence < 0.0 || std::floor(sequence) != sequence || sequence > 9007199254740991.0) {
        out.error = QStringLiteral("resource telemetry sequence invalid");
        return out;
    }
    out.sequence = static_cast<qint64>(sequence);
    out.observedUtc = QDateTime::fromString(root.value(QStringLiteral("observed_utc")).toString(),
                                            Qt::ISODateWithMs);
    if (!out.observedUtc.isValid()) {
        out.error = QStringLiteral("resource telemetry timestamp invalid");
        return out;
    }
    out.observedUtc = out.observedUtc.toUTC();
    if (root.value(QStringLiteral("sampler")).isObject()) {
        const QJsonObject sampler = root.value(QStringLiteral("sampler")).toObject();
        out.samplerIntervalMs = OptionalFiniteNumber(sampler, "effective_interval_ms");
        out.samplerObservedIntervalMs = OptionalFiniteNumber(sampler, "observed_interval_ms");
        out.samplerCollectWallMs = OptionalFiniteNumber(sampler, "collect_wall_ms");
        out.samplerSelfCpuPercentHost = OptionalFiniteNumber(sampler, "self_cpu_pct_host");
        out.samplerBackoff = sampler.value(QStringLiteral("backoff_active")).toBool(false);
    }
    const QJsonArray devices = root.value(QStringLiteral("devices")).toArray();
    for (const QJsonValue& value : devices) {
        if (!value.isObject()) continue;
        const QJsonObject object = value.toObject();
        FrontierResourceDevice device;
        device.deviceId = object.value(QStringLiteral("device_id")).toString();
        device.kind = object.value(QStringLiteral("kind")).toString().toUpper();
        device.name = object.value(QStringLiteral("name")).toString();
        device.computeProfile = object.value(QStringLiteral("compute_profile")).toString();
        const QJsonValue computeShift = object.value(QStringLiteral("compute_shift"));
        if (computeShift.isString()) {
            device.computeShift = computeShift.toString();
        } else if (computeShift.isDouble() &&
                   std::floor(computeShift.toDouble()) == computeShift.toDouble()) {
            device.computeShift = QString::number(static_cast<qlonglong>(computeShift.toDouble()));
        }
        if (device.deviceId.isEmpty() || device.name.isEmpty() ||
            (device.kind != QLatin1String("GPU") && device.kind != QLatin1String("CPU"))) continue;
        device.utilizationPercent = OptionalFiniteNumber(object, "utilization_pct");
        device.memoryUtilizationPercent = OptionalFiniteNumber(object, "memory_utilization_pct");
        device.memoryUsedBytes = OptionalString(object, "memory_used_bytes");
        device.memoryTotalBytes = OptionalString(object, "memory_total_bytes");
        device.powerWatts = OptionalFiniteNumber(object, "power_w");
        device.powerLimitWatts = OptionalFiniteNumber(object, "power_limit_w");
        if (!device.powerLimitWatts) {
            device.powerLimitWatts = OptionalFiniteNumber(object, "power_limit_watts");
        }
        device.temperatureC = OptionalFiniteNumber(object, "temperature_c");
        device.e2ePositionsPerSecond = OptionalFiniteNumber(object, "e2e_positions_s");
        device.powmPerSecond = OptionalFiniteNumber(object, "powm_s");
        device.efficiencyPositionsPerJoule =
            OptionalFiniteNumber(object, "efficiency_positions_per_joule");
        ParseThrottleStatus(object, device);
        out.devices.append(device);
    }
    out.stale = out.observedUtc.msecsTo(QDateTime::currentDateTimeUtc()) > 2000;
    out.valid = !out.devices.isEmpty();
    if (!out.valid) out.error = QStringLiteral("resource telemetry emitted no valid device");
    return out;
}

FrontierTelemetrySnapshot LoadFrontierExactVerifierTelemetry(const QString& path)
{
    FrontierTelemetrySnapshot out;
    out.telemetryPath = QDir::toNativeSeparators(path);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        out.error = QStringLiteral("exact verifier telemetry unavailable");
        out.state = QStringLiteral("disconnected");
        return out;
    }
    const qint64 take = qMin<qint64>(file.size(), MaximumTelemetryLineBytes + 2);
    if (!file.seek(file.size() - take)) {
        out.error = QStringLiteral("exact verifier telemetry tail seek failed");
        out.state = QStringLiteral("disconnected");
        return out;
    }
    const QByteArray tail = file.read(take);
    qsizetype end = tail.lastIndexOf('\n');
    if (end < 0) end = tail.size();
    qsizetype start = tail.lastIndexOf('\n', end - 1);
    QByteArray line = tail.mid(start + 1, end - start - 1);
    if (line.endsWith('\r')) line.chop(1);
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        out.error = QStringLiteral("exact verifier telemetry JSON invalid");
        out.state = QStringLiteral("disconnected");
        return out;
    }
    const QJsonObject root = document.object();
    const QString schema = root.value(QStringLiteral("schema")).toString();
    QJsonObject queue;
    QString durableSeen;
    QString durableVerified;
    if (schema == QLatin1String("gapcoin-frontier-exact-verifier-telemetry-v1")) {
        static const QSet<QString> rootKeys{
            QStringLiteral("device_id"), QStringLiteral("generation"),
            QStringLiteral("host"), QStringLiteral("message"),
            QStringLiteral("observed_utc"), QStringLiteral("pid"),
            QStringLiteral("queue"), QStringLiteral("schema"),
            QStringLiteral("state"), QStringLiteral("threads")};
        if (root.size() != rootKeys.size()) {
            out.error = QStringLiteral("exact verifier telemetry v1 schema keys invalid");
            out.state = QStringLiteral("disconnected");
            return out;
        }
        for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
            if (!rootKeys.contains(it.key())) {
                out.error = QStringLiteral("exact verifier telemetry v1 unknown key");
                out.state = QStringLiteral("disconnected");
                return out;
            }
        }
        queue = root.value(QStringLiteral("queue")).toObject();
        static const QSet<QString> queueKeys{
            QStringLiteral("claimed"), QStringLiteral("errors"),
            QStringLiteral("exact"), QStringLiteral("seen"), QStringLiteral("verified")};
        if (queue.size() != queueKeys.size()) {
            out.error = QStringLiteral("exact verifier queue v1 schema invalid");
            out.state = QStringLiteral("disconnected");
            return out;
        }
        for (auto it = queue.constBegin(); it != queue.constEnd(); ++it) {
            if (!queueKeys.contains(it.key()) || NonNegativeIntegerText(it.value()).isEmpty()) {
                out.error = QStringLiteral("exact verifier queue v1 counter invalid");
                out.state = QStringLiteral("disconnected");
                return out;
            }
        }
        durableSeen = NonNegativeIntegerText(queue.value(QStringLiteral("seen")));
        durableVerified = NonNegativeIntegerText(queue.value(QStringLiteral("verified")));
    } else if (schema == QLatin1String("gapcoin-frontier-exact-verifier-telemetry-v2")) {
        static const QSet<QString> requiredRootKeys{
            QStringLiteral("caught_up"), QStringLiteral("device_id"),
            QStringLiteral("durable_totals"), QStringLiteral("generation"),
            QStringLiteral("generation_counters"), QStringLiteral("host"),
            QStringLiteral("message"), QStringLiteral("observed_utc"),
            QStringLiteral("pid"), QStringLiteral("schema"),
            QStringLiteral("state"), QStringLiteral("threads")};
        static const QSet<QString> allowedRootKeys = [] {
            QSet<QString> keys = requiredRootKeys;
            keys.insert(QStringLiteral("candidate"));
            return keys;
        }();
        for (const QString& key : requiredRootKeys) {
            if (!root.contains(key)) {
                out.error = QStringLiteral("exact verifier telemetry v2 required key absent");
                out.state = QStringLiteral("disconnected");
                return out;
            }
        }
        for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
            if (!allowedRootKeys.contains(it.key())) {
                out.error = QStringLiteral("exact verifier telemetry v2 unknown key");
                out.state = QStringLiteral("disconnected");
                return out;
            }
        }
        if (!root.value(QStringLiteral("caught_up")).isBool()) {
            out.error = QStringLiteral("exact verifier telemetry v2 caught_up invalid");
            out.state = QStringLiteral("disconnected");
            return out;
        }
        const QJsonObject generationCounters =
            root.value(QStringLiteral("generation_counters")).toObject();
        const QJsonObject durableTotals =
            root.value(QStringLiteral("durable_totals")).toObject();
        static const QSet<QString> generationKeys{
            QStringLiteral("claimed"), QStringLiteral("errors"),
            QStringLiteral("exact"), QStringLiteral("verified")};
        static const QSet<QString> durableKeys{
            QStringLiteral("backlog"), QStringLiteral("inflight"),
            QStringLiteral("outcomes_total"), QStringLiteral("partial_bytes"),
            QStringLiteral("pending"), QStringLiteral("pending_exact_receipts"),
            QStringLiteral("receipts_total"), QStringLiteral("source_seen_total")};
        const auto exactCounterObject = [](const QJsonObject& object,
                                           const QSet<QString>& keys) {
            if (object.size() != keys.size()) return false;
            for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
                if (!keys.contains(it.key()) || NonNegativeIntegerText(it.value()).isEmpty()) {
                    return false;
                }
            }
            return true;
        };
        if (!exactCounterObject(generationCounters, generationKeys) ||
            !exactCounterObject(durableTotals, durableKeys)) {
            out.error = QStringLiteral("exact verifier telemetry v2 counters invalid");
            out.state = QStringLiteral("disconnected");
            return out;
        }
        if (root.contains(QStringLiteral("candidate"))) {
            const QJsonObject candidate = root.value(QStringLiteral("candidate")).toObject();
            static const QSet<QString> candidateKeys{
                QStringLiteral("source_line_sha256"), QStringLiteral("source_run_id"),
                QStringLiteral("source_sequence")};
            const QString sha = candidate.value(QStringLiteral("source_line_sha256"))
                                    .toString().toLower();
            static const QRegularExpression shaPattern(QStringLiteral("^[0-9a-f]{64}$"));
            if (candidate.size() != candidateKeys.size() ||
                candidate.value(QStringLiteral("source_run_id")).toString().isEmpty() ||
                NonNegativeIntegerText(candidate.value(QStringLiteral("source_sequence"))).isEmpty() ||
                !shaPattern.match(sha).hasMatch()) {
                out.error = QStringLiteral("exact verifier telemetry v2 candidate invalid");
                out.state = QStringLiteral("disconnected");
                return out;
            }
        }
        queue.insert(QStringLiteral("claimed"), generationCounters.value(QStringLiteral("claimed")));
        queue.insert(QStringLiteral("errors"), generationCounters.value(QStringLiteral("errors")));
        queue.insert(QStringLiteral("exact"), generationCounters.value(QStringLiteral("exact")));
        queue.insert(QStringLiteral("verified"), generationCounters.value(QStringLiteral("verified")));
        queue.insert(QStringLiteral("seen"), durableTotals.value(QStringLiteral("source_seen_total")));
        durableSeen = NonNegativeIntegerText(
            durableTotals.value(QStringLiteral("source_seen_total")));
        durableVerified = NonNegativeIntegerText(
            durableTotals.value(QStringLiteral("outcomes_total")));
    } else {
        out.error = QStringLiteral("exact verifier telemetry schema unsupported");
        out.state = QStringLiteral("disconnected");
        return out;
    }
    const QString deviceId = root.value(QStringLiteral("device_id")).toString();
    const QString generation = root.value(QStringLiteral("generation")).toString();
    const QString host = root.value(QStringLiteral("host")).toString();
    const QString state = root.value(QStringLiteral("state")).toString().toLower();
    const QString pid = NonNegativeIntegerText(root.value(QStringLiteral("pid")));
    const QString threads = NonNegativeIntegerText(root.value(QStringLiteral("threads")));
    static const QSet<QString> states{
        QStringLiteral("starting"), QStringLiteral("ready"),
        QStringLiteral("running"), QStringLiteral("exact"),
        QStringLiteral("rejected"), QStringLiteral("stopping"),
        QStringLiteral("stopped"), QStringLiteral("error")};
    bool pidOk = false;
    bool threadsOk = false;
    const qulonglong parsedPid = pid.toULongLong(&pidOk);
    const qulonglong parsedThreads = threads.toULongLong(&threadsOk);
    QDateTime observed = QDateTime::fromString(
        root.value(QStringLiteral("observed_utc")).toString(), Qt::ISODateWithMs);
    if (!observed.isValid()) observed = QDateTime::fromString(
        root.value(QStringLiteral("observed_utc")).toString(), Qt::ISODate);
    if (deviceId.isEmpty() || generation.isEmpty() || host.isEmpty() ||
        !states.contains(state) || !pidOk || !threadsOk || !observed.isValid() ||
        ((state != QLatin1String("stopped") && state != QLatin1String("error")) &&
         (parsedPid == 0 || parsedThreads == 0))) {
        out.error = QStringLiteral("exact verifier telemetry identity/state invalid");
        out.state = QStringLiteral("disconnected");
        return out;
    }

    out.authoritative = true;
    out.runId = QStringLiteral("EXACT-VERIFY-") + generation;
    out.observedUtc = observed.toUTC();
    out.sequence = out.observedUtc.toMSecsSinceEpoch();
    out.state = state;
    out.stale = out.observedUtc.msecsTo(QDateTime::currentDateTimeUtc()) > 6000;
    out.terminalSealed = state == QLatin1String("stopped") || state == QLatin1String("error");
    if (out.stale) out.error = QStringLiteral("exact verifier heartbeat stale");
    out.sourceMode = QStringLiteral("live");
    out.engineId = QStringLiteral("frontier-exact-cpu-verifier");
    out.engineProfile = QStringLiteral("PARI GP EXACT");
    out.domainId = QStringLiteral("EXACT CERTIFICATE QUEUE");
    out.gpuUuid = deviceId;
    out.gpuName = QStringLiteral("%1 · %2 THREADS").arg(host, threads);
    out.rowsCompleted = durableVerified;
    out.rowsTotal = durableSeen;
    out.verifierThreads = threads;
    out.verifierProcessId = pid;
    out.verifierQueueSeen = out.rowsTotal;
    out.verifierQueueClaimed = NonNegativeIntegerText(queue.value(QStringLiteral("claimed")));
    out.verifierQueueVerified = NonNegativeIntegerText(queue.value(QStringLiteral("verified")));
    out.verifierQueueExact = NonNegativeIntegerText(queue.value(QStringLiteral("exact")));
    out.verifierQueueErrors = NonNegativeIntegerText(queue.value(QStringLiteral("errors")));
    out.compactPending = out.verifierQueueClaimed;
    out.cumulativeGapCandidates = out.verifierQueueExact;
    out.producerStatus = state;
    out.verifierStatus = state;
    out.message = root.value(QStringLiteral("message")).toString();
    out.raw = root;
    return out;
}

LegacyWalletProbe ProbeLegacyWalletReadOnly()
{
    LegacyWalletProbe probe;
#ifdef Q_OS_WIN
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) {
            do {
                if (QString::fromWCharArray(entry.szExeFile).compare(QStringLiteral("gapcoin-qt.exe"),
                                                                    Qt::CaseInsensitive)
                    == 0) {
                    probe.processDetected = true;
                    probe.processId = entry.th32ProcessID;
                    break;
                }
            } while (Process32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
    }
#endif

    const QString appData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("APPDATA"));
    if (!appData.isEmpty()) {
        probe.debugLogPath = QDir(appData).absoluteFilePath(QStringLiteral("Gapcoin/debug.log"));
        const QFileInfo logInfo(probe.debugLogPath);
        if (logInfo.exists() && logInfo.isFile()) {
            probe.debugLogModifiedUtc = logInfo.lastModified().toUTC();
            const qint64 age = probe.debugLogModifiedUtc.msecsTo(QDateTime::currentDateTimeUtc());
            probe.logRecent = age >= -5000 && age <= 10 * 60 * 1000;
            if (probe.logRecent) probe.observedHeight = TailHeight(probe.debugLogPath);
        }
    }
    return probe;
}
