#include "riecoin_result_archive.h"
#include "riecoin_constellation_density.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <sqlite3.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <map>
#include <stdexcept>
#include <thread>
#include <vector>

namespace riecoin_archive {
namespace {
constexpr qint64 MAX_LINE = 64 * 1024;
constexpr qint64 STEP_BYTES = 256 * 1024;
constexpr int STEP_LINES = 128;
QString digest(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
QByteArray json(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
QJsonObject object(const QString& text) { return QJsonDocument::fromJson(text.toUtf8()).object(); }
struct Statement {
    sqlite3_stmt* s{};
    Statement(sqlite3* db, const char* sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &s, nullptr) != SQLITE_OK)
            throw std::runtime_error(sqlite3_errmsg(db));
    }
    ~Statement() { sqlite3_finalize(s); }
    void bind(int n, const QString& v) {
        const auto b = v.toUtf8();
        sqlite3_bind_text(s, n, b.constData(), static_cast<int>(b.size()), SQLITE_TRANSIENT);
    }
    void bind(int n, qint64 v) { sqlite3_bind_int64(s, n, v); }
    bool next() {
        const int rc = sqlite3_step(s);
        if (rc != SQLITE_ROW && rc != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(s)));
        return rc == SQLITE_ROW;
    }
    QString text(int n) const { return QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s, n))); }
    qint64 number(int n) const { return sqlite3_column_int64(s, n); }
};
void exec(sqlite3* db, const char* sql) {
    if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(sqlite3_errmsg(db));
}
QString gpuFromPath(QString path) {
    path.replace('\\', '/');
    const auto parts = path.split('/');
    const auto pos = parts.indexOf(QStringLiteral("devices"));
    if (pos >= 0 && pos + 1 < parts.size()) return parts[pos + 1].toLower();
    return QStringLiteral("unidentified device");
}
QString kindOf(const QString& path) {
    const QFileInfo info(path);
    const auto name = info.fileName();
    if (name == QLatin1String("protocol-events.jsonl")) return QStringLiteral("protocol");
    if (name == QLatin1String("proof-admissions.jsonl")) return QStringLiteral("admission");
    if (name == QLatin1String("exact-results.jsonl") || name == QLatin1String("results.jsonl")) return QStringLiteral("lines");
    if (name == QLatin1String("q0-summary.json")) return QStringLiteral("summary");
    const auto parent = info.dir().dirName();
    if (info.suffix() == QLatin1String("json") && (parent == QLatin1String("archive") || parent == QLatin1String("dispatch"))) return parent;
    return {};
}
// Only public mining/proof fields enter the cache or detail panel. In particular
// no config, connection password, arbitrary log text, or wallet data is ingested.
QJsonObject publicFields(const QJsonObject& input) {
    static const char* keys[] = {"schema", "event", "phase", "work_id", "template_id", "pool_job_id", "job_id",
        "gpu_uuid", "gpu_pci", "gpu_name", "device_uuid", "cpu_uuid", "device_name", "cpu_name", "device_kind", "device_type", "device_color",
        "run_id", "backend_pid", "event_tick_ms", "timestamp_utc", "utc", "started_at_utc",
        "candidate_hex", "offsets", "pattern", "prime_count", "prime_mask", "primality_mask", "all_prime_mask",
        "strict_prefix", "strict_prefix_counts", "prime_count_histogram", "strict_prefix_histogram", "target_bits", "target_offset_bits",
        "difficulty", "difficulty_exact", "bits", "target_hex", "primorial_number", "primorial_hex", "primorial_offset",
        "factor", "nonce_v1_uint256_hex", "proof_state", "proof_scope", "proof_record_sha256", "runtime_sha256", "gpu_identity_sha256",
        "terminal_status", "submission_status", "pool_outcome", "request_id", "reason", "error_class", "stage_complete",
        "height", "generation", "clean_epoch", "factor_origin", "positions", "origin", "nonce", "accepted", "rejected", "stale",
        "interesting_results", "errors", "metrics", "block_hash", "block_height", "block_status",
        "measurement_layer", "gpu", "geometry", "counts", "rates", "rlow", "funnel", "exactness", "window", "conservation", "tuple_operator",
        "r_vector", "q7_strict_r_vector", "r_vector_scope", "q7_exact", "q7_exact_s", "q7_metric_boundary",
        "classifier_counts", "classifier_r_vector", "classifier_scope", "member_tested", "member_prp_passed"};
    QJsonObject out;
    for (const char* key : keys) if (input.contains(QLatin1String(key))) out.insert(QLatin1String(key), input.value(QLatin1String(key)));
    return out;
}
QString utc(const QJsonObject& o) {
    for (const char* k : {"timestamp_utc", "utc", "started_at_utc"}) {
        const auto value = scalar(o, k);
        if (!value.isEmpty()) return value;
    }
    return {};
}
QString hexAdd(QString hex, quint64 amount) {
    if (hex.startsWith(QLatin1String("0x"))) hex.remove(0, 2);
    if (hex.isEmpty() || hex.size() > 1024) return {}; // 4096-bit bridge contract; raw record remains available.
    for (const QChar c : hex) if (!QStringLiteral("0123456789abcdef").contains(c.toLower())) return {};
    hex = hex.toLower();
    for (qsizetype i = hex.size() - 1; i >= 0 && amount; --i) {
        const quint64 sum = QStringLiteral("0123456789abcdef").indexOf(hex[i]) + (amount & 15);
        hex[i] = QStringLiteral("0123456789abcdef")[sum & 15];
        amount = (amount >> 4) + (sum >> 4);
    }
    while (amount) { hex.prepend(QStringLiteral("0123456789abcdef")[amount & 15]); amount >>= 4; }
    return hex;
}
QString decimal(const QString& hex) {
    // Base-1e9 limbs avoid quadratic QString digit editing on the GUI thread.
    std::vector<quint32> limbs(1, 0);
    for (QChar h : hex) {
        quint64 carry = QStringLiteral("0123456789abcdef").indexOf(h);
        for (auto& limb : limbs) {
            const quint64 x = static_cast<quint64>(limb) * 16 + carry;
            limb = x % 1000000000ULL; carry = x / 1000000000ULL;
        }
        if (carry) limbs.push_back(static_cast<quint32>(carry));
    }
    QString out = QString::number(limbs.back());
    for (auto i = limbs.size() - 1; i > 0; --i) out += QString::number(limbs[i - 1]).rightJustified(9, '0');
    return out;
}
} // namespace

QString scalar(const QJsonObject& o, const char* key) {
    const auto v = o.value(QLatin1String(key));
    if (v.isUndefined() || v.isNull()) return {};
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    if (v.isObject()) return QString::fromUtf8(json(v.toObject()));
    return v.toVariant().toString();
}
QString recordedDeviceIdentity(const QJsonObject& o, const QString& sourceId) {
    for (const char* key : {"device_uuid", "gpu_uuid", "cpu_uuid"}) {
        const QString id = scalar(o, key).trimmed().toLower();
        if (!id.isEmpty()) return id;
    }
    return sourceId.trimmed().toLower();
}
QString classification(const QJsonObject& o) {
    const int n = o.value(QStringLiteral("prime_count")).toInt(-1);
    const bool validated = scalar(o, "proof_state") == QLatin1String("riecoin_v1_min5_exact_32_rounds") &&
        scalar(o, "terminal_status") == QLatin1String("proof_complete");
    if (n == 7 && o.value(QStringLiteral("offsets")).toArray().size() == 7 && validated)
        return QStringLiteral("7/7 reported · strict Q7 / block candidate (not block confirmation)");
    if (n == 7) return QStringLiteral("7/7 reported · proof contract unrecognized; Q7 unverified");
    if (n == 5 || n == 6)
        return QStringLiteral("%1/7 min5-with-holes · strict length unknown (at least 2 if validated)").arg(n);
    return QStringLiteral("tuple order / individual primality unknown");
}
QString details(const Row& r) {
    QStringList lines{r.phase == QLatin1String("exact_constellation") ? classification(r.data) : QStringLiteral("RECORDED EVENT / SCIENCE · %1").arg(r.phase), QStringLiteral("Pool outcome: %1").arg(r.outcomes),
        QStringLiteral("Device source: %1\nWork: %2\nBackend session: %3\nUTC: %4\nSource: %5")
            .arg(r.gpu, r.work, r.session.isEmpty() ? QStringLiteral("not recorded / see associated events") : r.session,
                 r.timestamp.isEmpty() ? QStringLiteral("NOT RECORDED (uptime tick/file mtime is not UTC)") : r.timestamp, r.source),
        QStringLiteral("D: %1   target bits: %2").arg(scalar(r.metadata, "difficulty").isEmpty() ? QStringLiteral("not recorded; not inferred from bits") : scalar(r.metadata, "difficulty"),
            scalar(r.metadata, "target_bits").isEmpty() ? QStringLiteral("not recorded") : scalar(r.metadata, "target_bits"))};
    const QJsonObject rlow = r.data.value(QStringLiteral("rlow")).toObject();
    const QString prefix = scalar(r.data, "strict_prefix_counts").isEmpty() ? scalar(rlow, "strict_prefix_counts") : scalar(r.data, "strict_prefix_counts");
    if (!prefix.isEmpty()) lines << QStringLiteral("STRICT PREFIX raw [entered,Q0,…,Q6/all-seven]: %1\nThis is not the histogram of min5 shares, and ACK is not Q7.").arg(prefix);
    const QString ratios = scalar(r.data, "r_vector").isEmpty() ? scalar(rlow, "r_vector") : scalar(r.data, "r_vector");
    if (!ratios.isEmpty()) lines << QStringLiteral("Measured strict-prefix r0…r6 (null stays unknown): %1\nNo shared-r extrapolation or block-time forecast is applied.").arg(ratios);
    const auto base = hexAdd(scalar(r.data, "candidate_hex"), 0);
    const auto offsets = r.data.value(QStringLiteral("offsets")).toArray();
    if (!base.isEmpty() && offsets.size() == 7) {
        lines << QStringLiteral("\nTESTED MEMBERS = candidate + recorded offset (exact integer reconstruction).\nPRP verdict deductions below use only the recorded min5/32-round proof contract, not a new primality test.");
        const bool validatedMin5 = scalar(r.data, "proof_state") == QLatin1String("riecoin_v1_min5_exact_32_rounds") &&
            scalar(r.data, "terminal_status") == QLatin1String("proof_complete") && offsets.size() == 7 &&
            r.data.value(QStringLiteral("prime_count")).toInt() >= 5 && r.data.value(QStringLiteral("prime_count")).toInt() <= 7;
        for (qsizetype i = 0; i < offsets.size(); ++i) {
            bool ok = false;
            const QString offsetText = offsets[i].toVariant().toString();
            const quint64 offset = offsetText.toULongLong(&ok);
            if (!ok) { lines << QStringLiteral("member %1: invalid/missing offset").arg(i); continue; }
            const auto member = hexAdd(base, offset);
            const QString verdict = validatedMin5 && (i < 2 || r.data.value(QStringLiteral("prime_count")).toInt() == 7)
                ? QStringLiteral("PRP32 validated by recorded min5 contract%1").arg(i < 2 ? QStringLiteral(" (first two)") : QStringLiteral(" (7/7)"))
                : QStringLiteral("UNKNOWN: no individual verdict/mask interpreted");
            lines << QStringLiteral("member %1  offset +%2  verdict: %3\n%4\nhex: %5").arg(i).arg(offset).arg(verdict, decimal(member), member);
        }
    } else if (r.phase == QLatin1String("exact_constellation")) {
        lines << QStringLiteral("Member derivation unavailable: requires a ≤4096-bit candidate and exactly seven recorded offsets. Original fields remain below.");
    }
    lines << QStringLiteral("\nRECORDED PUBLIC FIELDS (journal claims, not a new proof replay)")
          << QString::fromUtf8(QJsonDocument(r.data).toJson(QJsonDocument::Indented));
    if (!r.metadata.isEmpty()) lines << QStringLiteral("ASSOCIATED WORK METADATA") << QString::fromUtf8(QJsonDocument(r.metadata).toJson(QJsonDocument::Indented));
    return lines.join('\n');
}
QString defaultCachePath(const QString& root) {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(
        QStringLiteral("riecoin-proof-index-v1/%1.sqlite").arg(digest(QDir(root).absolutePath().toUtf8()).left(24)));
}

struct Index::Impl {
    QString root, error;
    std::map<QString,std::pair<QString,QString>> externalSources;
    sqlite3* db{};
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> dbOwner{nullptr, sqlite3_close};
    std::unique_ptr<DensityIndex> density;
    std::unique_ptr<QDirIterator> scan;
    std::map<QString,std::unique_ptr<QDirIterator>> externalScans;
    size_t externalCursor{};
    std::unique_ptr<QDirIterator> deviceScan, bridgeScan;
    QElapsedTimer scanAge;
    QElapsedTimer hotAge;
    qint64 sourceCursor{}, hotCursor{}, bytes{}, invalid{};
    quint64 revision{1};
    bool pending{true};

    Impl(QString source, const QString& cache, const std::atomic_bool* cancel) : root(QDir(source).absolutePath()) {
        QDir().mkpath(QFileInfo(cache).absolutePath());
        const int opened = sqlite3_open_v2(cache.toUtf8().constData(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
        dbOwner.reset(db);
        if (opened != SQLITE_OK)
            throw std::runtime_error("Cannot open Riecoin proof cache");
        sqlite3_busy_timeout(db, 1000);
        if (cancel) sqlite3_progress_handler(db, 4096, [](void* p) {
            return static_cast<const std::atomic_bool*>(p)->load() ? 1 : 0;
        }, const_cast<std::atomic_bool*>(cancel));
        exec(db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA cache_size=-4096; PRAGMA temp_store=FILE;"
            "CREATE TABLE IF NOT EXISTS sources(id INTEGER PRIMARY KEY,path TEXT UNIQUE,kind TEXT,gpu TEXT,pos INTEGER DEFAULT 0,size INTEGER DEFAULT 0,mtime INTEGER DEFAULT 0,generation INTEGER DEFAULT 0,epoch INTEGER DEFAULT 0,pid TEXT DEFAULT '',head TEXT DEFAULT '',discard INTEGER DEFAULT 0,dirty INTEGER DEFAULT 1,pending INTEGER DEFAULT 1);"
            "CREATE INDEX IF NOT EXISTS source_dirty ON sources(dirty,id);"
            "CREATE INDEX IF NOT EXISTS source_pending ON sources(pending,id);"
            "CREATE INDEX IF NOT EXISTS source_kind_time ON sources(kind,mtime);"
            "CREATE INDEX IF NOT EXISTS source_kind_id ON sources(kind,id);"
            "CREATE TABLE IF NOT EXISTS source_devices(source_id TEXT PRIMARY KEY);"
            "CREATE TABLE IF NOT EXISTS records(seq INTEGER PRIMARY KEY,id TEXT UNIQUE,kind INTEGER,gpu TEXT,work TEXT,nonce TEXT,request TEXT,session TEXT,phase TEXT,utc TEXT,raw TEXT,source INTEGER,position INTEGER,conflict INTEGER DEFAULT 0);"
            "CREATE INDEX IF NOT EXISTS record_page ON records(kind,seq);"
            "CREATE INDEX IF NOT EXISTS record_prime ON records(kind,CAST(json_extract(raw,'$.prime_count') AS INTEGER),seq);"
            "CREATE INDEX IF NOT EXISTS record_gpu_page ON records(kind,gpu,seq);"
            "CREATE INDEX IF NOT EXISTS record_work_page ON records(work,kind,seq);"
            "CREATE INDEX IF NOT EXISTS record_nonce_page ON records(nonce,kind,seq);"
            "CREATE INDEX IF NOT EXISTS record_identity ON records(gpu,work,nonce);"
            "CREATE INDEX IF NOT EXISTS record_request ON records(gpu,work,session,request);"
            "CREATE INDEX IF NOT EXISTS record_session ON records(gpu,session,work);"
            "CREATE TABLE IF NOT EXISTS work(gpu TEXT,work TEXT,raw TEXT,PRIMARY KEY(gpu,work));"
            "CREATE TABLE IF NOT EXISTS latest(gpu TEXT PRIMARY KEY,session TEXT,mtime INTEGER,source INTEGER,position INTEGER);"
            "CREATE TABLE IF NOT EXISTS stats(key TEXT PRIMARY KEY,value INTEGER);"
            "INSERT OR IGNORE INTO stats VALUES('invalid',0);");
        Statement bad(db, "SELECT value FROM stats WHERE key='invalid'"); bad.next(); invalid = bad.number(0);
        density = std::make_unique<DensityIndex>(db);
        hotAge.start(); rescan();
    }
    ~Impl() = default;
    void rescan() {
        if (!scan) scan = std::make_unique<QDirIterator>(root, QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDirIterator::Subdirectories);
        if (!deviceScan && !bridgeScan) deviceScan = std::make_unique<QDirIterator>(QDir(root).filePath(QStringLiteral("devices")), QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        scanAge.restart(); pending = true;
        for(const auto& [slot,source]:externalSources)
            if(!externalScans.count(slot))externalScans[slot]=std::make_unique<QDirIterator>(source.first,QDir::Files|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDirIterator::Subdirectories);
    }
    QString externalIdentity(const QString& canonical) const {
        for(const auto& [slot,source]:externalSources)
            if(canonical.startsWith(source.first+'/',Qt::CaseInsensitive))return source.second;
        return {};
    }
    bool sourceAllowed(const QString& path) const {
        const QFileInfo info(path);const QString canonical=info.canonicalFilePath();
        if(canonical.isEmpty() || info.isSymLink())return false;
        if(canonical.startsWith(root+'/',Qt::CaseInsensitive))return true;
        return !externalIdentity(canonical).isEmpty() &&
            QDir::cleanPath(info.absoluteFilePath()).compare(canonical,Qt::CaseInsensitive)==0;
    }
    void setExternalSource(QString candidate,QString gpu,const QString& slot) {
        const QFileInfo info(candidate);
        if(candidate.isEmpty() || !info.isAbsolute() || !info.isDir() || info.isSymLink() ||
           QDir::cleanPath(info.absoluteFilePath()).compare(info.canonicalFilePath(),Qt::CaseInsensitive)!=0 ||
           !gpu.startsWith("GPU-",Qt::CaseInsensitive)) {candidate.clear();gpu.clear();}
        else {candidate=info.canonicalFilePath();gpu=gpu.toLower();}
        for(const auto& [other,source]:externalSources)
            if(other!=slot && !candidate.isEmpty() &&
               (candidate.compare(source.first,Qt::CaseInsensitive)==0 ||
                candidate.startsWith(source.first+'/',Qt::CaseInsensitive) ||
                source.first.startsWith(candidate+'/',Qt::CaseInsensitive))) {candidate.clear();gpu.clear();break;}
        const auto previous=externalSources.find(slot);
        if(previous==externalSources.end() && candidate.isEmpty())return;
        if(previous!=externalSources.end() && previous->second==std::make_pair(candidate,gpu))return;
        externalScans.erase(slot);
        if(candidate.isEmpty())externalSources.erase(slot);
        else externalSources[slot]={candidate,gpu};
        // Revoke reading, not the accumulated exact archive. Cache rows retain
        // provenance and deduplicate when the next authorized backend repeats them.
        Statement revoke(db,"UPDATE sources SET dirty=0,pending=0 WHERE substr(lower(path),1,length(?))<>lower(?)");
        revoke.bind(1,root+'/');revoke.bind(2,root+'/');revoke.next();
        rescan();++revision;
    }
    void registerSource(const QString& path) {
        const QString kind = kindOf(path);
        if (kind.isEmpty()) return;
        const QFileInfo info(path);
        const QString canonical = info.canonicalFilePath();
        if (!sourceAllowed(path)) return;
        const auto externalGpu=externalIdentity(canonical);
        const QString sourceGpu=externalGpu.isEmpty()?gpuFromPath(path):externalGpu;
        Statement add(db, "INSERT OR IGNORE INTO sources(path,kind,gpu) VALUES(?,?,?)");
        add.bind(1, path); add.bind(2, kind); add.bind(3, sourceGpu); add.next();
        Statement device(db, "INSERT OR IGNORE INTO source_devices VALUES(?)"); device.bind(1, sourceGpu); device.next();
        Statement dirty(db, "UPDATE sources SET dirty=1,pending=1 WHERE path=? AND (size<>? OR mtime<>? OR pos<size)");
        dirty.bind(1, path); dirty.bind(2, info.size()); dirty.bind(3, info.lastModified().toMSecsSinceEpoch()); dirty.next();
    }
    void discover() {
        if (hotAge.elapsed() > 500) {
            Statement hot(db, "SELECT id,path FROM sources WHERE kind='protocol' AND id>? ORDER BY id LIMIT 16"); hot.bind(1, hotCursor);
            QStringList paths; while (hot.next()) { hotCursor = hot.number(0); paths << hot.text(1); }
            if (paths.isEmpty()) hotCursor = 0;
            for (const QString& path : paths) registerSource(path);
            hotAge.restart();
        }
        if (!scan && scanAge.elapsed() > 3000) rescan();
        // Shallow discovery of arbitrary device/bridge directories precedes the
        // historical walk, sharing the same finite entry budget. No allowlist.
        for (int n = 0; n < 64; ++n) {
            if(!externalScans.empty() && (n%2==0 || !scan)) {
                auto external=externalScans.begin();std::advance(external,externalCursor++%externalScans.size());
                if(external->second->hasNext()){registerSource(external->second->next());continue;}
                externalScans.erase(external);
            }
            if (bridgeScan) {
                if (bridgeScan->hasNext()) { registerSource(QDir(bridgeScan->next()).filePath(QStringLiteral("protocol-events.jsonl"))); continue; }
                bridgeScan.reset();
            }
            if (deviceScan) {
                if (deviceScan->hasNext()) {
                    const QString devicePath = deviceScan->next(); registerSource(QDir(devicePath).filePath(QStringLiteral("protocol-events.jsonl")));
                    bridgeScan = std::make_unique<QDirIterator>(devicePath, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks); continue;
                }
                deviceScan.reset();
            }
            if (!scan) break;
            if (!scan->hasNext()) { scan.reset(); break; }
            const QString path = scan->next();
            registerSource(path);
        }
    }
    void record(QJsonObject o, qint64 source, qint64 position, const QString& kind, const QString& gpu, const QString& session) {
        o = publicFields(o);
        QString phase = scalar(o, "phase");
        if (phase.isEmpty()) phase = scalar(o, "event");
        const bool proof = phase == QLatin1String("exact_constellation");
        const bool receipt = kind == QLatin1String("archive") || (!scalar(o, "metrics").isEmpty() && !scalar(o, "terminal_status").isEmpty());
        const bool science = kind == QLatin1String("summary") || kind == QLatin1String("dispatch") || phase == QLatin1String("work_dispatched") || phase == QLatin1String("q0_measure_progress") || phase == QLatin1String("stage_complete");
        if (phase.isEmpty()) phase = kind;
        const bool outcome = phase.startsWith(QLatin1String("share_")) || phase == QLatin1String("outcomes_unknown");
        const QString work = scalar(o, "work_id");
        if (work.isEmpty() && !receipt && !science) return;
        if (!work.isEmpty() && (science || phase == QLatin1String("stage_started") || proof)) {
            QJsonObject metadata;
            Statement previous(db, "SELECT raw FROM work WHERE gpu=? AND work=?");
            previous.bind(1, gpu); previous.bind(2, work);
            if (previous.next()) metadata = object(previous.text(0));
            const auto geometry = o.value(QStringLiteral("geometry")).toObject();
            for (const char* k : {"target_bits", "pattern", "primorial_number"})
                if (geometry.contains(QLatin1String(k))) metadata.insert(QLatin1String(k), geometry.value(QLatin1String(k)));
            for (const char* k : {"template_id", "pool_job_id", "gpu_uuid", "gpu_pci", "target_bits", "target_offset_bits", "difficulty", "bits", "height", "pattern", "primorial_number", "strict_prefix_counts", "prime_count_histogram", "strict_prefix", "timestamp_utc", "run_id"})
                if (o.contains(QLatin1String(k))) metadata.insert(QLatin1String(k), o.value(QLatin1String(k)));
            Statement put(db, "INSERT INTO work VALUES(?,?,?) ON CONFLICT(gpu,work) DO UPDATE SET raw=excluded.raw");
            put.bind(1, gpu); put.bind(2, work); put.bind(3, QString::fromUtf8(json(metadata))); put.next();
        }
        if (!proof && !receipt && !science && !outcome && phase != QLatin1String("stage_started")) return;
        // Progress snapshots are retained as raw science, never translated to ACK or strict tuple orders.
        const int type = proof ? 0 : receipt ? 2 : science ? 3 : 1;
        const QString nonce = scalar(o, "nonce_v1_uint256_hex").toLower();
        QString identity;
        if (proof && !nonce.isEmpty() && !work.isEmpty()) identity = QStringLiteral("proof|%1|%2|%3").arg(
            recordedDeviceIdentity(o, gpu), work, nonce);
        else identity = QStringLiteral("record|%1|%2").arg(gpu, digest(json(o)));
        Statement add(db, "INSERT OR IGNORE INTO records(id,kind,gpu,work,nonce,request,session,phase,utc,raw,source,position) VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
        add.bind(1, identity); add.bind(2, type); add.bind(3, gpu); add.bind(4, work); add.bind(5, nonce);
        add.bind(6, scalar(o, "request_id")); add.bind(7, session); add.bind(8, proof ? QStringLiteral("exact_constellation") : phase);
        add.bind(9, utc(o)); add.bind(10, QString::fromUtf8(json(o))); add.bind(11, source); add.bind(12, position); add.next();
        if (proof && sqlite3_changes(db) == 0) {
            bool coordinatesChanged = false;
            if (gpu != QLatin1String("unidentified device")) {
                Statement locate(db, "UPDATE records SET gpu=?,source=?,position=? WHERE id=? AND gpu IN ('unidentified GPU','unidentified device')");
                locate.bind(1, gpu); locate.bind(2, source); locate.bind(3, position); locate.bind(4, identity); locate.next();
                coordinatesChanged = sqlite3_changes(db) != 0;
            }
            Statement conflict(db, "UPDATE records SET conflict=1 WHERE id=? AND conflict=0 AND (json_extract(raw,'$.candidate_hex') IS NOT json_extract(?,'$.candidate_hex') OR json_extract(raw,'$.offsets') IS NOT json_extract(?,'$.offsets') OR json_extract(raw,'$.prime_count') IS NOT json_extract(?,'$.prime_count'))");
            conflict.bind(1, identity); const auto encoded = QString::fromUtf8(json(o));
            conflict.bind(2, encoded); conflict.bind(3, encoded); conflict.bind(4, encoded); conflict.next();
            coordinatesChanged = coordinatesChanged || sqlite3_changes(db) != 0;
            // Journals may repeat a proof or discover it in another source.
            // Equal proof bytes are not new coordinates. Preserve the complete
            // snapshot; only a changed identity or a newly found conflict dirties it.
            if (coordinatesChanged) {
                Statement dirty(db, "INSERT OR IGNORE INTO density_dirty SELECT seq FROM records WHERE id=?");
                dirty.bind(1, identity); dirty.next();
            }
        }
        ++revision;
    }
    bool ingest() {
        Statement next(db, "SELECT id,path,kind,gpu,pos,size,mtime,generation,epoch,pid,head,discard FROM sources WHERE dirty=1 AND id>? ORDER BY id LIMIT 1");
        next.bind(1, sourceCursor);
        if (!next.next()) { sourceCursor = 0; return false; }
        const qint64 source = next.number(0); sourceCursor = source;
        const QString path = next.text(1), kind = next.text(2), gpu = next.text(3);
        qint64 pos = next.number(4), generation = next.number(7), epoch = next.number(8);
        QString pid = next.text(9), head = next.text(10);
        bool discard = next.number(11) != 0;
        const QFileInfo info(path);
        if(!sourceAllowed(path)) {
            Statement ignored(db,"UPDATE sources SET dirty=0,pending=0 WHERE id=?");ignored.bind(1,source);ignored.next();return true;
        }
        QFile file(path);
        if (!info.exists() || !file.open(QIODevice::ReadOnly)) {
            Statement ignored(db, "UPDATE sources SET dirty=0 WHERE id=?"); ignored.bind(1, source); ignored.next();
            if (info.exists()) { error = QStringLiteral("Unreadable source: %1").arg(path); ++revision; }
            return true;
        }
        const qint64 size = file.size(), mtime = info.lastModified().toMSecsSinceEpoch();
        // Fixed prefix catches ordinary replace/rotate even when new files are longer.
        const QString prefix = digest(file.read(qMin<qint64>(256, qMin(size, pos))));
        const bool changedPrefix = pos > 0 && !head.isEmpty() && prefix != head;
        if (size < pos || changedPrefix || (size == next.number(5) && mtime != next.number(6) && kind != QLatin1String("protocol") && !path.endsWith(QLatin1String(".jsonl")))) {
            pos = 0; ++generation; epoch = 0; pid.clear(); discard = false;
        }
        file.seek(pos);
        const qint64 initialPos = pos;
        exec(db, "BEGIN IMMEDIATE");
        try {
            qint64 consumed = 0;
            for (int line = 0; line < STEP_LINES && consumed < STEP_BYTES && !file.atEnd(); ++line) {
                const qint64 start = file.pos();
                const bool single = !path.endsWith(QLatin1String(".jsonl"));
                QByteArray encoded = single ? file.read(MAX_LINE + 1) : file.readLine(MAX_LINE + 1);
                consumed += encoded.size(); bytes += encoded.size();
                if (discard) { discard = !encoded.endsWith('\n'); pos = file.pos(); continue; }
                if (encoded.size() > MAX_LINE || (!single && encoded.size() >= MAX_LINE && !encoded.endsWith('\n')) || (single && !file.atEnd())) {
                    ++invalid; discard = !single && !encoded.endsWith('\n'); pos = single ? size : file.pos(); break;
                }
                if (!single && !encoded.endsWith('\n')) break; // writer still owns a partial record
                QJsonParseError parse;
                const QJsonDocument parsed = QJsonDocument::fromJson(encoded, &parse);
                if (parse.error != QJsonParseError::NoError || !parsed.isObject()) {
                    if (!encoded.trimmed().isEmpty()) ++invalid;
                    pos = file.pos(); continue;
                }
                const QJsonObject o = parsed.object();
                const QString newPid = scalar(o, "backend_pid");
                const QString phase = scalar(o, "phase");
                if (kind == QLatin1String("protocol") && ((!newPid.isEmpty() && newPid != pid) || phase == QLatin1String("connected"))) {
                    ++epoch; pid = newPid;
                }
                const QString session = kind == QLatin1String("protocol") ?
                    QStringLiteral("%1:%2:%3:pid=%4").arg(QFileInfo(path).dir().dirName()).arg(generation).arg(epoch).arg(pid) : QString{};
                if (!session.isEmpty()) {
                    Statement latest(db, "INSERT INTO latest VALUES(?,?,?,?,?) ON CONFLICT(gpu) DO UPDATE SET session=excluded.session,mtime=excluded.mtime,source=excluded.source,position=excluded.position WHERE excluded.mtime>latest.mtime OR (excluded.mtime=latest.mtime AND (excluded.source>latest.source OR (excluded.source=latest.source AND excluded.position>=latest.position)))");
                    latest.bind(1, gpu); latest.bind(2, session); latest.bind(3, mtime); latest.bind(4, source); latest.bind(5, start); latest.next();
                    const QString workId = scalar(o, "work_id");
                    if (!workId.isEmpty() && workId.size() < 180 && !workId.contains("..") &&
                        std::all_of(workId.cbegin(), workId.cend(), [](QChar c) { return c.isLetterOrNumber() || c == '-' || c == '_' || c == '.'; })) {
                        const QDir bridge = QFileInfo(path).dir();
                        for (const char* name : {"results.jsonl", "proof-admissions.jsonl", "q0-summary.json"}) {
                            const auto runPath = bridge.filePath(QStringLiteral("runs/%1/%2").arg(workId, QString::fromLatin1(name)));
                            if (QFileInfo::exists(runPath)) registerSource(runPath);
                        }
                        const auto dispatch = bridge.filePath(QStringLiteral("dispatch/%1.json").arg(workId));
                        if (QFileInfo::exists(dispatch)) registerSource(dispatch);
                    }
                }
                record(o, source, start, kind, gpu, session);
                pos = file.pos();
            }
            file.seek(0); const QString newHead = digest(file.read(qMin<qint64>(256, pos)));
            Statement update(db, "UPDATE sources SET pos=?,size=?,mtime=?,generation=?,epoch=?,pid=?,head=?,discard=?,dirty=?,pending=? WHERE id=?");
            update.bind(1, pos); update.bind(2, size); update.bind(3, mtime); update.bind(4, generation);
            update.bind(5, epoch); update.bind(6, pid); update.bind(7, newHead); update.bind(8, discard ? 1 : 0);
            update.bind(9, pos < size && pos > initialPos ? 1 : 0); update.bind(10, pos < size ? 1 : 0); update.bind(11, source); update.next();
            Statement bad(db, "UPDATE stats SET value=? WHERE key='invalid'"); bad.bind(1, invalid); bad.next();
            exec(db, "COMMIT");
        } catch (...) { exec(db, "ROLLBACK"); throw; }
        return true;
    }
    QString outcomes(const Row& proof) {
        Statement events(db,
            "SELECT DISTINCT e.phase FROM records e WHERE e.kind=1 AND e.gpu=? AND e.work=? AND ("
            "(e.nonce<>'' AND e.nonce=?) OR (e.request<>'' AND EXISTS(SELECT 1 FROM records s WHERE s.phase='share_submitted' AND s.gpu=e.gpu AND s.work=e.work AND s.session=e.session AND s.request=e.request AND s.nonce=?) "
            "AND NOT EXISTS(SELECT 1 FROM records x WHERE x.phase='share_submitted' AND x.gpu=e.gpu AND x.work=e.work AND x.session=e.session AND x.request=e.request AND x.nonce<>'' AND x.nonce<>?))) LIMIT 24");
        events.bind(1, proof.gpu); events.bind(2, proof.work); events.bind(3, proof.nonce); events.bind(4, proof.nonce); events.bind(5, proof.nonce);
        QStringList phases;
        while (events.next()) phases << events.text(0);
        QStringList states;
        if (phases.contains(QStringLiteral("share_proof_admitted"))) states << QStringLiteral("proof admitted");
        if (phases.contains(QStringLiteral("share_submitted"))) states << QStringLiteral("submitted");
        if (phases.contains(QStringLiteral("share_accepted"))) states << QStringLiteral("ACK");
        if (phases.contains(QStringLiteral("share_rejected"))) states << QStringLiteral("REJECTED (retained)");
        if (phases.contains(QStringLiteral("share_stale"))) states << QStringLiteral("STALE (retained)");
        if (phases.contains(QStringLiteral("outcomes_unknown"))) states << QStringLiteral("UNKNOWN outcome event (retained)");
        if (phases.contains(QStringLiteral("share_obsolete_unsubmitted"))) states << QStringLiteral("obsolete / never sent");
        if (!phases.contains(QStringLiteral("share_accepted")) && !phases.contains(QStringLiteral("share_rejected")) && !phases.contains(QStringLiteral("share_stale")))
            states << QStringLiteral("pool outcome UNKNOWN / not linked");
        return states.join(QStringLiteral(" · "));
    }
    Page page(Query query) {
        Page result; result.query = query; result.revision = revision; result.bytesRead = bytes; result.invalidRecords = invalid; result.error = error;
        Statement count(db, "SELECT (SELECT count(*) FROM sources),(SELECT count(*) FROM sources WHERE pending=1)+(SELECT count(*) FROM sources WHERE dirty=1)+EXISTS(SELECT 1 FROM records WHERE seq>(SELECT value FROM stats WHERE key='density_cursor') LIMIT 1)");
        count.next(); result.sources = count.number(0); result.indexing = bool(scan) || !externalScans.empty() || bool(deviceScan) || bool(bridgeScan) || count.number(1) > 0;
        Statement devices(db, "SELECT source_id FROM source_devices ORDER BY source_id LIMIT 65");
        while (devices.next()) { if (result.deviceSources.size() == 64) { result.moreDeviceSources = true; break; } result.deviceSources << devices.text(0); }
        query.limit = std::clamp(query.limit, 1, 50);
        QString sql = QStringLiteral("SELECT r.seq,r.id,r.gpu,r.work,r.nonce,r.session,r.phase,r.utc,r.raw,s.path,r.conflict,coalesce(w.raw,'{}') FROM records r JOIN sources s ON s.id=r.source LEFT JOIN work w ON w.gpu=r.gpu AND w.work=r.work WHERE r.kind=? AND (?=0 OR r.seq<?)");
        if (query.primeCount) sql += QStringLiteral(" AND CAST(json_extract(r.raw,'$.prime_count') AS INTEGER)=?");
        if (!query.gpu.isEmpty()) sql += QStringLiteral(" AND (r.gpu=? OR (r.kind=0 AND r.seq IN (SELECT seq FROM density_points WHERE device=?)) OR (r.kind<>0 AND r.gpu IN (SELECT source_id FROM density_devices WHERE identity=?)))");
        if (!query.identity.isEmpty()) sql += QStringLiteral(" AND (r.work=? OR r.nonce=?)");
        if (query.currentSession) sql += QStringLiteral(
            " AND ((r.session<>'' AND EXISTS(SELECT 1 FROM latest l WHERE l.gpu=r.gpu AND l.session=r.session)) OR "
            "(r.session='' AND EXISTS(SELECT 1 FROM records e JOIN latest l ON l.gpu=e.gpu AND l.session=e.session WHERE e.gpu=r.gpu AND e.work=r.work AND e.session<>'' AND (r.kind<>0 OR (r.nonce<>'' AND e.nonce=r.nonce)))))");
        sql += QStringLiteral(" ORDER BY r.seq DESC LIMIT ?");
        Statement rows(db, sql.toUtf8().constData());
        rows.bind(1, query.kind); rows.bind(2, query.before); rows.bind(3, query.before);
        int bind = 4;
        if (query.primeCount) rows.bind(bind++, query.primeCount);
        if (!query.gpu.isEmpty()) { rows.bind(bind++, query.gpu); rows.bind(bind++, query.gpu); rows.bind(bind++, query.gpu); }
        if (!query.identity.isEmpty()) { rows.bind(bind++, query.identity); rows.bind(bind++, query.identity.toLower()); }
        rows.bind(bind, query.limit + 1);
        while (rows.next()) {
            if (result.rows.size() == query.limit) { result.hasOlder = true; break; }
            Row row; row.sequence = rows.number(0); row.id = rows.text(1); row.gpu = rows.text(2); row.work = rows.text(3);
            row.nonce = rows.text(4); row.session = rows.text(5); row.phase = rows.text(6); row.timestamp = rows.text(7);
            row.data = object(rows.text(8)); row.source = rows.text(9); row.metadata = object(rows.text(11));
            row.outcomes = query.kind == 0 && !row.nonce.isEmpty() ? outcomes(row) : row.phase;
            if (rows.number(10)) row.outcomes.prepend(QStringLiteral("CONFLICTING PROOF RECORDS · "));
            result.rows.push_back(std::move(row));
        }
        return result;
    }
};

Index::Index(QString root, QString cache, const std::atomic_bool* cancel) : d(std::make_unique<Impl>(std::move(root), cache, cancel)) {}
Index::~Index() = default;
bool Index::step() { d->discover(); const bool input = d->ingest(); return d->density->syncStep() || input; }
bool Index::discovering() const { return bool(d->scan) || bool(d->deviceScan) || bool(d->bridgeScan) || !d->externalScans.empty(); }
void Index::rescan() { d->rescan(); }
void Index::setExternalSource(QString root,QString identity,QString slot){d->setExternalSource(std::move(root),std::move(identity),slot);}
Page Index::page(Query q) { return d->page(q); }
DensityFrame Index::densityStep(int slot, const DensityQuery& query) {
    auto frame = d->density->step(slot, query);
    Statement pending(d->db, "SELECT EXISTS(SELECT 1 FROM sources WHERE pending=1 LIMIT 1) OR EXISTS(SELECT 1 FROM sources WHERE dirty=1 LIMIT 1)");
    pending.next(); frame.sourceHistoryPending = bool(d->scan) || bool(d->deviceScan) || bool(d->bridgeScan) || pending.number(0);
    if (frame.selectedFound) frame.selected.outcomes = d->outcomes(frame.selected);
    return frame;
}
void Index::setCancelFlag(const std::atomic_bool* flag) {
    sqlite3_progress_handler(d->db, 4096, [](void* p) {
        return static_cast<const std::atomic_bool*>(p)->load() ? 1 : 0;
    }, const_cast<std::atomic_bool*>(flag));
}

struct Service::Impl {
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::array<Query, 2> queries;
    std::array<Page, 2> pages;
    std::array<quint64, 2> tableQueries{};
    std::array<DensityQuery, 2> densityQueries;
    std::array<DensityFrame, 2> densityPages;
    std::atomic_bool stop{false};
    bool scan{}, changed{true};
    std::map<QString,std::pair<QString,QString>> externalSources,externalChanges;
    std::thread thread;
    Impl(QString root, QString cache) {
        thread = std::thread([this, root = std::move(root), cache = std::move(cache)] {
            try {
                Index index(root, cache, &stop);
                QElapsedTimer publish; publish.start();
                std::array<Page, 2> cachedTables;
                std::array<bool, 2> tableDirty{true, true};
                const auto sameQuery = [](const Query& a, const Query& b) {
                    return a.currentSession == b.currentSession && a.kind == b.kind &&
                        a.before == b.before && a.limit == b.limit && a.primeCount == b.primeCount &&
                        a.gpu == b.gpu && a.identity == b.identity;
                };
                while (true) {
                    std::array<Query, 2> requests;
                    std::array<DensityQuery, 2> graphRequests;
                    bool refresh = false, urgent = false;
                    std::map<QString,std::pair<QString,QString>> attachments;
                    { std::lock_guard lock(mutex); if (stop) return; requests = queries; graphRequests = densityQueries; refresh = scan; scan = false; urgent = changed; changed = false;
                        attachments.swap(externalChanges); }
                    for(const auto& [slot,source]:attachments)index.setExternalSource(source.first,source.second,slot);
                    if (refresh) index.rescan();
                    if (refresh || !attachments.empty()) tableDirty.fill(true);
                    const bool wasDiscovering = index.discovering();
                    bool more = index.step();
                    // Ingestion and density-index synchronization can affect rows,
                    // metadata, ACKs or device filters. Graph-query progress alone
                    // cannot. Do not use record revision as the sole invalidator:
                    // a session/source/status change may have no new proof record.
                    if (more || wasDiscovering != index.discovering()) tableDirty.fill(true);
                    for (int slot = 0; slot < 2; ++slot)
                        if (!sameQuery(requests[slot], cachedTables[slot].query)) tableDirty[slot] = true;
                    std::array<DensityFrame, 2> graphs;
                    for (int slot = 0; slot < 2; ++slot) if (graphRequests[slot].active) {
                        graphs[slot] = index.densityStep(slot, graphRequests[slot]);
                        more = more || !graphs[slot].complete || (graphRequests[slot].pick && !graphs[slot].pickComplete);
                    }
                    if (urgent || publish.elapsed() >= 250) {
                        std::array<bool, 2> queried{};
                        for (int slot = 0; slot < 2; ++slot) if (tableDirty[slot]) {
                            cachedTables[slot] = index.page(requests[slot]);
                            queried[slot] = true;
                        }
                        { std::lock_guard lock(mutex);
                            for (int slot = 0; slot < 2; ++slot) if (queried[slot]) ++tableQueries[slot];
                            if (!changed) {
                                for (int slot = 0; slot < 2; ++slot) if (queried[slot]) pages[slot] = cachedTables[slot];
                                densityPages = std::move(graphs);
                                tableDirty.fill(false);
                            }
                        }
                        publish.restart();
                    }
                    std::unique_lock lock(mutex);
                    wake.wait_for(lock, std::chrono::milliseconds(more ? 1 : 150), [this] { return stop || changed || scan || !externalChanges.empty(); });
                }
            } catch (const std::exception& e) {
                std::lock_guard lock(mutex);
                for (auto& p : pages) { p.error = QString::fromUtf8(e.what()); p.indexing = false; ++p.revision; }
                for (auto& p : densityPages) { p.error = QString::fromUtf8(e.what()); p.complete = true; }
            }
        });
    }
    ~Impl() { { std::lock_guard lock(mutex); stop = true; } wake.notify_one(); thread.join(); }
};
Service::Service(QString root, QString cache) : d(std::make_unique<Impl>(std::move(root), std::move(cache))) {}
Service::~Service() = default;
void Service::request(int slot, Query q) {
    if (slot < 0 || slot > 1) return;
    { std::lock_guard lock(d->mutex); d->queries[slot] = q; d->changed = true; }
    d->wake.notify_one();
}
Page Service::snapshot(int slot) const { std::lock_guard lock(d->mutex); return d->pages[std::clamp(slot, 0, 1)]; }
std::array<quint64, 2> Service::tableQueryCounts() const { std::lock_guard lock(d->mutex); return d->tableQueries; }
void Service::rescan() { { std::lock_guard lock(d->mutex); d->scan = true; } d->wake.notify_one(); }
void Service::setExternalSource(QString root,QString identity,QString slot) {
    { std::lock_guard lock(d->mutex);const auto value=std::make_pair(root,identity);
        if(d->externalSources.count(slot) && d->externalSources[slot]==value)return;
        d->externalSources[slot]=value;d->externalChanges[slot]=value;d->changed=true; }
    d->wake.notify_one();
}
void Service::requestDensity(int slot, const DensityQuery& query) {
    if (slot < 0 || slot > 1) return;
    { std::lock_guard lock(d->mutex); d->densityQueries[slot] = query; d->changed = true; }
    d->wake.notify_one();
}
DensityFrame Service::densitySnapshot(int slot) const { std::lock_guard lock(d->mutex); return d->densityPages[std::clamp(slot, 0, 1)]; }

} // namespace riecoin_archive
