#include "riecoin_constellation_density.h"
#include "riecoin_science_display.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <sqlite3.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace riecoin_archive {
namespace {
constexpr int SCAN_ROWS = 2048;
struct Sql {
    sqlite3_stmt* p{};
    Sql(sqlite3* db, const char* sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &p, nullptr) != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db));
    }
    ~Sql() { sqlite3_finalize(p); }
    void bind(int n, qint64 value) { sqlite3_bind_int64(p, n, value); }
    void bind(int n, const QString& value) { const auto b = value.toUtf8(); sqlite3_bind_text(p, n, b.constData(), int(b.size()), SQLITE_TRANSIENT); }
    bool next() { const int rc = sqlite3_step(p); if (rc != SQLITE_ROW && rc != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(p))); return rc == SQLITE_ROW; }
    qint64 number(int n) const { return sqlite3_column_int64(p, n); }
    QString text(int n) const { return QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(p, n))); }
    bool null(int n) const { return sqlite3_column_type(p, n) == SQLITE_NULL; }
};
void execute(sqlite3* db, const char* sql) { if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db)); }
QJsonObject decode(const QString& raw) { return QJsonDocument::fromJson(raw.toUtf8()).object(); }
bool sameRect(const DensityRect& a, const DensityRect& b) { return a.left == b.left && a.right == b.right && a.bottom == b.bottom && a.top == b.top; }
}

qint64 DensityBin::total() const { qint64 n = 0; for (auto v : counts) n += v; return n; }
qint64 densityEdge(qint64 low, qint64 high, int edge, int bins) {
    if (high <= low || bins < 1) return low;
    edge = std::clamp(edge, 0, bins);
    const quint64 span = quint64(high) - quint64(low);
    const quint64 offset = (span / quint64(bins)) * quint64(edge) +
        ((span % quint64(bins)) * quint64(edge) + quint64(bins - 1)) / quint64(bins);
    return qint64(quint64(low) + offset);
}
int densityBin(qint64 value, qint64 low, qint64 high, int bins) {
    if (value < low || value >= high || bins < 1) return -1;
    int a = 0, b = bins;
    while (a + 1 < b) { const int m = a + (b - a) / 2; if (value >= densityEdge(low, high, m, bins)) a = m; else b = m; }
    return a;
}
DensityRect densityCell(const DensityFrame& f, int column, int row) {
    return {densityEdge(f.viewport.left, f.viewport.right, column, f.columns), densityEdge(f.viewport.left, f.viewport.right, column + 1, f.columns),
        int(densityEdge(f.viewport.bottom, f.viewport.top, row, f.rows)), int(densityEdge(f.viewport.bottom, f.viewport.top, row + 1, f.rows))};
}
QPair<int, int> densityCellAt(const DensityFrame& f, double xFraction, double yFraction) {
    if (f.columns < 1 || f.rows < 1 || !std::isfinite(xFraction) || !std::isfinite(yFraction) ||
        xFraction < 0 || xFraction > 1 || yFraction < 0 || yFraction > 1) return {-1, -1};
    const long double width = static_cast<long double>(f.viewport.right) - f.viewport.left;
    const qint64 x = xFraction == 1 ? f.viewport.right - 1 : qint64(std::floor(f.viewport.left + width * xFraction));
    const int y = yFraction == 1 ? f.viewport.top - 1 : int(std::floor(f.viewport.bottom + (f.viewport.top - f.viewport.bottom) * yFraction));
    return {densityBin(x, f.viewport.left, f.viewport.right, f.columns), densityBin(y, f.viewport.bottom, f.viewport.top, f.rows)};
}
int candidateBitLength(QString hex) {
    if (hex.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) hex.remove(0, 2);
    if (hex.isEmpty() || hex.size() > 1024) return 0;
    int first = -1, leading = 0;
    for (int i = 0; i < hex.size(); ++i) {
        const int digit = QStringLiteral("0123456789abcdef").indexOf(hex[i].toLower());
        if (digit < 0) return 0;
        if (first < 0 && digit) { first = i; leading = digit; }
    }
    if (first < 0) return 0;
    int highBits = 0; for (; leading; leading >>= 1) ++highBits;
    return (int(hex.size()) - first - 1) * 4 + highBits;
}
bool explicitUtcMilliseconds(const QString& text, qint64* milliseconds) {
    static const QRegularExpression zone(QStringLiteral("(?:Z|[+-][0-9]{2}:[0-9]{2})$"));
    if (text.size() > 64 || !zone.match(text).hasMatch()) return false;
    const auto date = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!date.isValid()) return false;
    *milliseconds = date.toMSecsSinceEpoch(); return true;
}

struct DensityIndex::Impl {
    sqlite3* db;
    qint64 cursor{}, coordinateEpoch{}, coordinateGeneration{}, sessionGeneration{};
    quint64 snapshotRevision{};
    struct Scan {
        DensityQuery query;
        DensityFrame frame;
        qint64 lastX{std::numeric_limits<qint64>::min()}, lastSeq{}, epoch{}, generation{}, sessionGeneration{};
        qint64 latestRevision{};
        int slot{};
        bool initialized{}, pickOnly{};
    };
    std::array<Scan, 2> scans;
    explicit Impl(sqlite3* database) : db(database) {
        execute(db,
            "CREATE TABLE IF NOT EXISTS density_points(seq INTEGER PRIMARY KEY,id TEXT UNIQUE,gpu TEXT,work TEXT,nonce TEXT,utc INTEGER,bits INTEGER,prime_count INTEGER,device TEXT DEFAULT '');"
            "CREATE INDEX IF NOT EXISTS density_utc ON density_points(utc,seq);"
            "CREATE INDEX IF NOT EXISTS density_identity ON density_points(gpu,work,nonce);"
            "CREATE TABLE IF NOT EXISTS density_sessions(point INTEGER,session TEXT,event_seq INTEGER,PRIMARY KEY(point,session));"
            "CREATE TABLE IF NOT EXISTS density_dirty(seq INTEGER PRIMARY KEY);"
            "CREATE TABLE IF NOT EXISTS density_summary(gpu TEXT,prime_count INTEGER,timed INTEGER,n INTEGER,lo_seq INTEGER,hi_seq INTEGER,lo_utc INTEGER,hi_utc INTEGER,lo_bits INTEGER,hi_bits INTEGER,PRIMARY KEY(gpu,prime_count,timed));"
            "CREATE TABLE IF NOT EXISTS density_devices(identity TEXT PRIMARY KEY,source_id TEXT,kind TEXT,name TEXT,color TEXT);"
            "CREATE INDEX IF NOT EXISTS density_device_source ON density_devices(source_id,identity);"
            "CREATE TEMP TABLE IF NOT EXISTS density_current(slot INTEGER,gpu TEXT,session TEXT,PRIMARY KEY(slot,gpu));"
            "INSERT OR IGNORE INTO stats VALUES('density_cursor',0);"
            "INSERT OR IGNORE INTO stats VALUES('density_latest_revision',0);"
            "CREATE TEMP TRIGGER IF NOT EXISTS density_latest_insert AFTER INSERT ON main.latest BEGIN UPDATE stats SET value=value+1 WHERE key='density_latest_revision'; END;"
            // Updating the source byte position for the same live session is
            // ordinary telemetry, not a graph-scope change.  The old trigger
            // invalidated and rebuilt the complete constellation graph for
            // every such line, which looked like a permanent reload/flicker.
            "DROP TRIGGER IF EXISTS temp.density_latest_update;"
            "CREATE TEMP TRIGGER density_latest_update AFTER UPDATE OF session ON main.latest WHEN OLD.session IS NOT NEW.session BEGIN UPDATE stats SET value=value+1 WHERE key='density_latest_revision'; END;");
        bool hasDevice = false; { Sql columns(db, "PRAGMA table_info(density_points)"); while (columns.next()) hasDevice |= columns.text(1) == QLatin1String("device"); }
        if (!hasDevice) execute(db, "ALTER TABLE density_points ADD COLUMN device TEXT DEFAULT '';");
        execute(db, "CREATE INDEX IF NOT EXISTS density_device_points ON density_points(device,seq);");
        Sql version(db, "SELECT value FROM stats WHERE key='density_device_schema'");
        if (!version.next() || version.number(0) != 2) {
            // Only rebuild disposable coordinates, never records, sources or
            // source journals. Historical raw records remain the exact oracle.
            execute(db, "BEGIN IMMEDIATE; DELETE FROM density_points; DELETE FROM density_summary; DELETE FROM density_sessions; DELETE FROM density_dirty; DELETE FROM density_devices; UPDATE stats SET value=0 WHERE key='density_cursor'; INSERT OR REPLACE INTO stats VALUES('density_device_schema',2); COMMIT;");
        }
        Sql previous(db, "SELECT value FROM stats WHERE key='density_cursor'"); previous.next(); cursor = previous.number(0);
    }
    void addPoint(qint64 seq, const QString& id, const QString& gpu, const QString& work, const QString& nonce, const QString& raw, bool conflict) {
        ++coordinateGeneration;
        const auto proof = decode(raw);
        const QString device = recordedDeviceIdentity(proof, gpu);
        QString kind = scalar(proof, "device_kind"); if (kind.isEmpty()) kind = scalar(proof, "device_type");
        if (kind.isEmpty() && !scalar(proof, "gpu_uuid").isEmpty()) kind = QStringLiteral("gpu");
        if (kind.isEmpty() && !scalar(proof, "cpu_uuid").isEmpty()) kind = QStringLiteral("cpu");
        QString name; for (const char* key : {"device_name", "gpu_name", "cpu_name"}) { name = scalar(proof, key); if (!name.isEmpty()) break; }
        if (name.isEmpty()) name = gpu;
        Sql identity(db, "INSERT INTO density_devices VALUES(?,?,?,?,?) ON CONFLICT(identity) DO UPDATE SET source_id=excluded.source_id,kind=excluded.kind,name=excluded.name,color=excluded.color");
        identity.bind(1, device); identity.bind(2, gpu); identity.bind(3, kind); identity.bind(4, name); identity.bind(5, scalar(proof, "device_color")); identity.next();
        const int bits = candidateBitLength(scalar(proof, "candidate_hex"));
        int prime = proof.value(QStringLiteral("prime_count")).toInt();
        if (prime < 5 || prime > 7 || !bits || conflict || proof.value(QStringLiteral("offsets")).toArray().size() != 7 ||
            scalar(proof, "proof_state") != QLatin1String("riecoin_v1_min5_exact_32_rounds") || scalar(proof, "terminal_status") != QLatin1String("proof_complete")) prime = 0;
        if(prime==7)prime=riecoinScienceDisplayClass(proof); // display index only; raw proof unchanged
        qint64 utc = 0; bool timed = false;
        for (const char* key : {"timestamp_utc", "utc"}) if (explicitUtcMilliseconds(scalar(proof, key), &utc)) { timed = true; break; }
        Sql old(db, "SELECT coalesce(nullif(device,''),gpu),prime_count,utc FROM density_points WHERE seq=?"); old.bind(1, seq);
        if (old.next()) {
            Sql reduce(db, "UPDATE density_summary SET n=n-1 WHERE gpu=? AND prime_count=? AND timed=?");
            reduce.bind(1, old.text(0)); reduce.bind(2, old.number(1)); reduce.bind(3, old.null(2) ? 0 : 1); reduce.next(); ++coordinateEpoch;
        }
        Sql point(db, "INSERT OR REPLACE INTO density_points VALUES(?,?,?,?,?,?,?,?,?)");
        point.bind(1, seq); point.bind(2, id); point.bind(3, gpu); point.bind(4, work); point.bind(5, nonce);
        if (timed) point.bind(6, utc); else sqlite3_bind_null(point.p, 6);
        point.bind(7, bits); point.bind(8, prime); point.bind(9, device); point.next();
        Sql summary(db, "INSERT INTO density_summary VALUES(?,?,?,1,?,?,?,?,?,?) ON CONFLICT(gpu,prime_count,timed) DO UPDATE SET n=n+1,lo_seq=min(lo_seq,excluded.lo_seq),hi_seq=max(hi_seq,excluded.hi_seq),lo_utc=min(lo_utc,excluded.lo_utc),hi_utc=max(hi_utc,excluded.hi_utc),lo_bits=min(lo_bits,excluded.lo_bits),hi_bits=max(hi_bits,excluded.hi_bits)");
        summary.bind(1, device); summary.bind(2, prime); summary.bind(3, timed ? 1 : 0); summary.bind(4, seq); summary.bind(5, seq);
        summary.bind(6, utc); summary.bind(7, utc); summary.bind(8, bits); summary.bind(9, bits); summary.next();
        Sql links(db, "INSERT INTO density_sessions SELECT ?,session,min(seq) FROM records WHERE gpu=? AND work=? AND nonce=? AND nonce<>'' AND session<>'' GROUP BY session ON CONFLICT(point,session) DO UPDATE SET event_seq=min(event_seq,excluded.event_seq)");
        links.bind(1, seq); links.bind(2, gpu); links.bind(3, work); links.bind(4, nonce); links.next();
    }
    bool sync() {
        Sql any(db, "SELECT EXISTS(SELECT 1 FROM records WHERE seq>? LIMIT 1) OR EXISTS(SELECT 1 FROM density_dirty LIMIT 1)");
        any.bind(1, cursor); any.next(); if (!any.number(0)) return false;
        execute(db, "BEGIN IMMEDIATE");
        int processed = 0;
        try {
            {
                Sql dirty(db, "SELECT r.seq,r.id,r.gpu,r.work,r.nonce,r.raw,r.conflict FROM density_dirty d JOIN records r ON r.seq=d.seq ORDER BY d.seq LIMIT 16");
                QVector<qint64> done;
                while (dirty.next()) { addPoint(dirty.number(0), dirty.text(1), dirty.text(2), dirty.text(3), dirty.text(4), dirty.text(5), dirty.number(6)); done << dirty.number(0); ++processed; }
                for (qint64 seq : done) { Sql erase(db, "DELETE FROM density_dirty WHERE seq=?"); erase.bind(1, seq); erase.next(); }
            }
            Sql rows(db, "SELECT seq,id,kind,gpu,work,nonce,session,CASE WHEN kind=0 THEN raw ELSE '' END,conflict FROM records WHERE seq>? ORDER BY seq LIMIT 64");
            rows.bind(1, cursor);
            while (rows.next()) {
                const qint64 seq = rows.number(0);
                if (rows.number(2) == 0) addPoint(seq, rows.text(1), rows.text(3), rows.text(4), rows.text(5), rows.text(7), rows.number(8));
                else if (!rows.text(5).isEmpty() && !rows.text(6).isEmpty()) {
                    Sql link(db, "INSERT INTO density_sessions SELECT seq,?,? FROM density_points WHERE gpu=? AND work=? AND nonce=? ON CONFLICT(point,session) DO UPDATE SET event_seq=excluded.event_seq WHERE excluded.event_seq<density_sessions.event_seq");
                    link.bind(1, rows.text(6)); link.bind(2, seq); link.bind(3, rows.text(3)); link.bind(4, rows.text(4)); link.bind(5, rows.text(5)); link.next();
                    if (sqlite3_changes(db)) ++sessionGeneration;
                }
                cursor = seq; ++processed;
            }
            Sql save(db, "UPDATE stats SET value=? WHERE key='density_cursor'"); save.bind(1, cursor); save.next();
            execute(db, "COMMIT");
        } catch (...) { execute(db, "ROLLBACK"); throw; }
        return processed != 0;
    }
    qint64 latestRevision() {
        Sql row(db, "SELECT value FROM stats WHERE key='density_latest_revision'"); row.next(); return row.number(0);
    }
    void begin(Scan& scan, const DensityQuery& query, int slot) {
        scan = {}; scan.initialized = true; scan.query = query; scan.epoch = coordinateEpoch;
        scan.slot = slot; scan.latestRevision = latestRevision();
        scan.generation = coordinateGeneration; scan.sessionGeneration = sessionGeneration;
        auto& f = scan.frame; f.token = query.token; f.axis = query.axis; f.recordWatermark = cursor; f.selectedId = query.selectedId;
        f.snapshotRevision = ++snapshotRevision;
        Sql clear(db, "DELETE FROM density_current WHERE slot=?"); clear.bind(1, slot); clear.next();
        if (query.currentSession) { Sql capture(db, "INSERT INTO density_current SELECT ?,gpu,session FROM latest"); capture.bind(1, slot); capture.next(); }
        Sql devices(db, "SELECT identity,source_id,kind,name,color FROM density_devices WHERE ?='' OR identity=? OR source_id=? UNION SELECT gpu,gpu,'',gpu,'' FROM density_summary WHERE n>0 AND (?='' OR gpu=?) AND NOT EXISTS(SELECT 1 FROM density_devices d WHERE d.identity=density_summary.gpu) ORDER BY 1 LIMIT 9");
        for (int i = 1; i <= 5; ++i) devices.bind(i, query.gpu);
        while (devices.next()) {
            if (f.devices.size() == DENSITY_DEVICE_LEGEND) { f.additionalDevices = true; break; }
            f.devices.push_back({devices.text(0), devices.text(1), devices.text(2), devices.text(3), devices.text(4)});
        }
        qint64 low = std::numeric_limits<qint64>::max(), high = std::numeric_limits<qint64>::min();
        int bottom = 4097, top = 0;
        Sql summary(db, "SELECT s.gpu,prime_count,timed,n,lo_seq,hi_seq,lo_utc,hi_utc,lo_bits,hi_bits FROM density_summary s LEFT JOIN density_devices d ON d.identity=s.gpu WHERE n>0 AND (?='' OR s.gpu=? OR d.source_id=?)");
        summary.bind(1, query.gpu); summary.bind(2, query.gpu); summary.bind(3, query.gpu);
        while (summary.next()) {
            if (summary.number(1) == 0) { f.unclassified += summary.number(3); continue; }
            if (summary.number(2)) f.knownUtc += summary.number(3); else f.missingUtc += summary.number(3);
            if (query.axis == DensityAxis::RecordedUtc && !summary.number(2)) continue;
            low = std::min(low, summary.number(query.axis == DensityAxis::RecordedUtc ? 6 : 4));
            high = std::max(high, summary.number(query.axis == DensityAxis::RecordedUtc ? 7 : 5));
            bottom = std::min(bottom, int(summary.number(8))); top = std::max(top, int(summary.number(9)));
        }
        if (query.currentSession && query.fit) {
            // The aggregate summary is deliberately all-history.  A CURRENT
            // RUN viewport must be fitted to the same session predicate used
            // by the scan below, otherwise a small current subset is drawn in
            // the global envelope (typically compressed at the right edge).
            Sql currentBounds(db,
                "SELECT min(p.seq),max(p.seq),min(p.utc),max(p.utc),min(p.bits),max(p.bits) "
                "FROM density_points p WHERE p.prime_count BETWEEN 5 AND 9 "
                "AND (?='' OR p.gpu=? OR p.device=?) "
                "AND p.seq<=? "
                "AND EXISTS(SELECT 1 FROM density_sessions ds JOIN density_current c "
                "ON c.slot=? AND c.gpu=p.gpu AND c.session=ds.session "
                "WHERE ds.point=p.seq AND ds.event_seq<=?) "
                "AND (?=0 OR p.utc IS NOT NULL)");
            currentBounds.bind(1, query.gpu); currentBounds.bind(2, query.gpu); currentBounds.bind(3, query.gpu);
            currentBounds.bind(4, cursor); currentBounds.bind(5, slot); currentBounds.bind(6, cursor);
            currentBounds.bind(7, query.axis == DensityAxis::RecordedUtc ? 1 : 0);
            const int minCoordinate = query.axis == DensityAxis::RecordedUtc ? 2 : 0;
            const int maxCoordinate = query.axis == DensityAxis::RecordedUtc ? 3 : 1;
            if (currentBounds.next() && !currentBounds.null(minCoordinate) && !currentBounds.null(maxCoordinate) &&
                !currentBounds.null(4) && !currentBounds.null(5)) {
                low = currentBounds.number(minCoordinate); high = currentBounds.number(maxCoordinate);
                bottom = int(currentBounds.number(4)); top = int(currentBounds.number(5));
            } else {
                low = high = 0; bottom = 0; top = 0;
            }
        }
        if (low > high) { low = 0; high = 0; bottom = 0; top = 1; }
        if (high == std::numeric_limits<qint64>::max()) --high;
        f.viewport = query.fit ? DensityRect{low, high + 1, bottom, top + 1} : query.viewport;
        if (f.viewport.right <= f.viewport.left) f.viewport = {0, 1, 0, 1};
        f.viewport.bottom = std::clamp(f.viewport.bottom, 0, 4096);
        f.viewport.top = std::clamp(f.viewport.top, f.viewport.bottom + 1, 4097);
        f.columns = int(std::min<quint64>(std::clamp(query.columns, 1, 96), quint64(f.viewport.right) - quint64(f.viewport.left)));
        f.rows = std::clamp(std::min(query.rows, f.viewport.top - f.viewport.bottom), 1, 48);
        f.bins.resize(f.columns * f.rows);
        scan.lastX = f.viewport.left; scan.lastSeq = -1;
    }
    void selected(Scan& scan) {
        auto& f = scan.frame;
        if (scan.query.selectedId.isEmpty()) return;
        Sql row(db, "SELECT r.seq,r.id,r.gpu,r.work,r.nonce,r.session,r.phase,r.utc,r.raw,s.path,coalesce(w.raw,'{}'),p.utc,p.bits FROM records r JOIN sources s ON s.id=r.source LEFT JOIN work w ON w.gpu=r.gpu AND w.work=r.work LEFT JOIN density_points p ON p.seq=r.seq WHERE r.id=? LIMIT 1");
        row.bind(1, scan.query.selectedId);
        if (!row.next()) return;
        Row result; result.sequence = row.number(0); result.id = row.text(1); result.gpu = row.text(2); result.work = row.text(3); result.nonce = row.text(4);
        result.session = row.text(5); result.phase = row.text(6); result.timestamp = row.text(7); result.data = decode(row.text(8)); result.source = row.text(9); result.metadata = decode(row.text(10));
        result.outcomes = QStringLiteral("See Archive for explicit submission/ACK history; tuple class is independent");
        if (!row.null(11)) result.timestamp = QDateTime::fromMSecsSinceEpoch(row.number(11), Qt::UTC).toString(Qt::ISODateWithMs);
        f.selected = std::move(result); f.selectedFound = true;
        const bool validAxis = scan.query.axis != DensityAxis::RecordedUtc || !row.null(11);
        bool validScope = scan.query.gpu.isEmpty() || scan.query.gpu == row.text(2) || scan.query.gpu == recordedDeviceIdentity(f.selected.data, f.selected.gpu);
        if (scan.query.currentSession) {
            Sql link(db, "SELECT EXISTS(SELECT 1 FROM density_sessions ds JOIN density_current c ON c.slot=? AND c.gpu=? AND c.session=ds.session WHERE ds.point=? AND ds.event_seq<=?)");
            link.bind(1, scan.slot); link.bind(2, row.text(2)); link.bind(3, row.number(0)); link.bind(4, f.recordWatermark); link.next(); validScope = validScope && link.number(0);
        }
        f.selectedInside = validAxis && validScope && f.viewport.contains(scan.query.axis == DensityAxis::RecordedUtc ? row.number(11) : row.number(0), int(row.number(12)));
    }
    DensityFrame step(int slot, const DensityQuery& query) {
        auto& scan = scans[std::clamp(slot, 0, 1)];
        if (!query.active) { scan = {}; return {}; }
        // Completed frames are immutable even when an existing point changes.
        // Signal newerData and let the consumer request an atomic replacement.
        // Restart only an unfinished scan, whose accumulated bins are invalid.
        if (!scan.initialized || scan.query.token != query.token ||
            (scan.epoch != coordinateEpoch && !scan.frame.complete)) {
            const bool sameBase = scan.initialized && scan.epoch == coordinateEpoch && scan.frame.complete &&
                scan.generation == coordinateGeneration && (!query.currentSession || scan.sessionGeneration == sessionGeneration) &&
                (!query.currentSession || scan.latestRevision == latestRevision()) &&
                scan.query.axis == query.axis && ((scan.query.fit == query.fit && sameRect(scan.query.viewport, query.viewport)) ||
                    (!query.fit && sameRect(scan.frame.viewport, query.viewport))) &&
                scan.query.gpu == query.gpu && scan.query.currentSession == query.currentSession && scan.query.columns == query.columns && scan.query.rows == query.rows;
            const bool selectionOnly = sameBase && scan.query.selectedId != query.selectedId && scan.query.pick == query.pick &&
                scan.query.pickBefore == query.pickBefore && sameRect(scan.query.pickArea, query.pickArea);
            if (selectionOnly) {
                scan.query = query; scan.frame.token = query.token; scan.frame.selectedId = query.selectedId;
                scan.frame.selectedFound = false; selected(scan);
            } else if (sameBase && query.pick) {
                scan.query = query; scan.frame.token = query.token; scan.frame.selectedId = query.selectedId;
                scan.frame.pickRows.clear(); scan.frame.pickTotal = 0;
                scan.frame.pickHasOlder = false; scan.frame.pickComplete = false; scan.pickOnly = true;
                scan.lastX = query.pickArea.left; scan.lastSeq = -1; selected(scan);
            } else { begin(scan, query, std::clamp(slot, 0, 1)); selected(scan); }
        }
        auto& f = scan.frame;
        f.coordinateIndexPending = false;
        Sql pending(db, "SELECT EXISTS(SELECT 1 FROM records WHERE seq>? LIMIT 1)"); pending.bind(1, cursor); pending.next(); f.coordinateIndexPending = pending.number(0);
        f.newerData = scan.epoch != coordinateEpoch || scan.generation != coordinateGeneration || (query.currentSession && (scan.sessionGeneration != sessionGeneration || scan.latestRevision != latestRevision()));
        if (f.complete && !scan.pickOnly) return f;
        const DensityRect scanArea = scan.pickOnly ? query.pickArea : f.viewport;
        const QString x = query.axis == DensityAxis::RecordedUtc ? QStringLiteral("p.utc") : QStringLiteral("p.seq");
        // One authoritative lower seek bound. SQLite can implement row-value
        // cursors by re-scanning equal leading keys; split UTC into an equality
        // seek on (utc,seq) and a later-UTC range. Even a million identical UTC
        // values then have bounded work, not merely bounded returned rows.
        const bool utcAxis = query.axis == DensityAxis::RecordedUtc;
        int visited = 0;
        f.lastQueryVmSteps = 0;
        const auto chunk = [&](bool sameUtc) {
        const QString seek = !utcAxis ? QStringLiteral("p.seq>=? AND p.seq<? AND p.seq<=?") : sameUtc ?
            QStringLiteral("p.utc=? AND p.seq>? AND p.utc<?") : QStringLiteral("p.utc>? AND p.utc<?");
        const QString sql = QStringLiteral(
            "WITH chunk AS (SELECT p.seq,p.id,p.gpu,p.work,p.nonce,p.utc,p.bits,p.prime_count,p.device FROM density_points p WHERE %2 ORDER BY %1,p.seq LIMIT 2048) "
            "SELECT p.seq,p.id,p.gpu,p.utc,p.bits,p.prime_count,EXISTS(SELECT 1 FROM density_sessions ds JOIN density_current c ON c.slot=? AND c.gpu=p.gpu AND c.session=ds.session WHERE ds.point=p.seq AND ds.event_seq<=?),coalesce(nullif(p.device,''),p.gpu) FROM chunk p ORDER BY %1,p.seq").arg(x, seek);
        Sql rows(db, sql.toUtf8().constData()); int parameter = 1;
        if (utcAxis) { rows.bind(parameter++, scan.lastX); if (sameUtc) rows.bind(parameter++, scan.lastSeq); }
        else rows.bind(parameter++, std::max(scanArea.left, scan.lastSeq + 1));
        rows.bind(parameter++, scanArea.right); if (!utcAxis) rows.bind(parameter++, f.recordWatermark);
        rows.bind(parameter++, scan.slot); rows.bind(parameter++, f.recordWatermark);
        while (rows.next()) {
            ++visited; if (!scan.pickOnly) ++f.visited;
            const qint64 seq = rows.number(0), coordinate = query.axis == DensityAxis::RecordedUtc ? rows.number(3) : seq;
            scan.lastX = coordinate; scan.lastSeq = seq;
            const int bits = int(rows.number(4)), prime = int(rows.number(5));
            const QString device = rows.text(7);
            if (seq > f.recordWatermark || (!query.gpu.isEmpty() && rows.text(2) != query.gpu && device != query.gpu) || (query.currentSession && !rows.number(6)) || prime < 5 || prime > 9 || !f.viewport.contains(coordinate, bits)) continue;
            const int bx = densityBin(coordinate, f.viewport.left, f.viewport.right, f.columns), by = densityBin(bits, f.viewport.bottom, f.viewport.top, f.rows);
            if (bx < 0 || by < 0) continue;
            if (!scan.pickOnly) {
                auto& bin = f.bins[by * f.columns + bx];
                if (bin.total() == 0) { bin.singleSequence = seq; bin.singleX = coordinate; bin.singleBits = bits; bin.singleDevice = device; } else { bin.singleSequence = 0; bin.singleDevice.clear(); }
                int lane = DENSITY_DEVICE_LEGEND;
                for (int i = 0; i < f.devices.size(); ++i) if (f.devices[i].identity == device) { lane = i; break; }
                ++bin.counts[lane * DENSITY_CLASS_COUNT + prime - 5]; ++f.matched;
            }
            if (query.pick && query.pickArea.contains(coordinate, bits)) {
                ++f.pickTotal;
                if ((!query.pickBefore || seq < query.pickBefore)) {
                    Row item; item.id = rows.text(1); item.sequence = seq; item.gpu = rows.text(2);
                    item.data.insert(QStringLiteral("prime_count"), std::min(prime,7)); item.metadata.insert(QStringLiteral("candidate_bits"), bits);
                    if(prime>7)item.metadata.insert(QStringLiteral("strict_science_length"),prime);
                    item.metadata.insert(QStringLiteral("device_identity"), device);
                    if (!rows.null(3)) item.timestamp = QDateTime::fromMSecsSinceEpoch(rows.number(3), Qt::UTC).toString(Qt::ISODateWithMs);
                    f.pickRows.push_back(item);
                }
            }
        }
        f.lastQueryVmSteps += sqlite3_stmt_status(rows.p, SQLITE_STMTSTATUS_VM_STEP, 0);
        };
        bool sameUtcOnly = false;
        if (utcAxis) { chunk(true); sameUtcOnly = visited > 0; if (!visited) chunk(false); }
        else chunk(false);
        f.maxQueryVmSteps = std::max(f.maxQueryVmSteps, f.lastQueryVmSteps);
        std::sort(f.pickRows.begin(), f.pickRows.end(), [](const Row& a, const Row& b) { return a.sequence > b.sequence; });
        if (f.pickRows.size() > 50) { f.pickRows.resize(50); f.pickHasOlder = true; }
        if (!sameUtcOnly && visited < SCAN_ROWS) { f.complete = true; f.pickComplete = query.pick; scan.pickOnly = false; }
        return f;
    }
};

DensityIndex::DensityIndex(sqlite3* db) : d(std::make_unique<Impl>(db)) {}
DensityIndex::~DensityIndex() = default;
bool DensityIndex::syncStep() { return d->sync(); }
DensityFrame DensityIndex::step(int slot, const DensityQuery& query) { return d->step(slot, query); }
} // namespace riecoin_archive
