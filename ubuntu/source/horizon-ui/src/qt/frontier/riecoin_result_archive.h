#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
#include <atomic>
#include <array>

namespace riecoin_archive {
struct DensityQuery;
struct DensityFrame;

struct Query {
    bool currentSession{false}; // Latest journal session per device source, never a claim of liveness.
    int kind{0}; // 0 proofs, 1 submission/proof events, 2 terminal receipts, 3 raw science.
    qint64 before{0}; // Stable keyset pagination, not an ever-growing OFFSET.
    int limit{50};
    int primeCount{}; // Exact reported count, not ACKs or strict-prefix histograms.
    QString gpu, identity; // Optional device source/UUID and exact work/nonce identifiers.
};
struct Row {
    qint64 sequence{};
    QString id, gpu, work, nonce, session, phase, timestamp, source;
    QJsonObject data, metadata;
    QString outcomes;
};
struct Page {
    Query query;
    QVector<Row> rows;
    bool hasOlder{false};
    bool indexing{true};
    quint64 revision{};
    qint64 sources{}, bytesRead{}, invalidRecords{};
    QString error;
    QStringList deviceSources; // bounded suggestions; exact editable filter has no allowlist
    bool moreDeviceSources{};
};

// Owns a disposable SQLite index, never writes source journals. A step has finite
// directory/record/byte budgets. Used only by the worker (or isolated tests).
class Index final {
public:
    Index(QString sourceRoot, QString cachePath, const std::atomic_bool* cancel = nullptr);
    ~Index();
    bool step();
    bool discovering() const;
    Page page(Query query);
    void rescan();
    void setExternalSource(QString verifiedRoot,QString deviceIdentity,QString slot = QStringLiteral("primary"));
    void setCancelFlag(const std::atomic_bool* flag);
    DensityFrame densityStep(int slot, const DensityQuery& query);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

// Two fixed request/result slots: Science and Archive. No unbounded work queue.
class Service final {
public:
    Service(QString sourceRoot, QString cachePath);
    ~Service();
    void request(int slot, Query query);
    Page snapshot(int slot) const;
    void rescan();
    void setExternalSource(QString verifiedRoot,QString deviceIdentity,QString slot = QStringLiteral("primary"));
    void requestDensity(int slot, const DensityQuery& query);
    DensityFrame densitySnapshot(int slot) const;
    std::array<quint64, 2> tableQueryCounts() const; // Diagnostic, not mining telemetry.
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

QString classification(const QJsonObject& proof);
QString details(const Row& row);
QString scalar(const QJsonObject& object, const char* key);
QString recordedDeviceIdentity(const QJsonObject& object, const QString& sourceId);
QString defaultCachePath(const QString& sourceRoot);

} // namespace riecoin_archive
