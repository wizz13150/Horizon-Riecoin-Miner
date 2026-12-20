#include "riecoin_lens_data.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <sqlite3.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace riecoin_lens {
namespace {
using u64 = quint64;
using u128 = unsigned __int128;

QVector<int> buildPrimes() {
    QVector<int> primes;
    for (int n = 2; n <= 1021; ++n) {
        bool prime = true;
        for (int d = 2; d * d <= n; ++d) if (n % d == 0) { prime = false; break; }
        if (prime) primes.append(n);
    }
    return primes;
}
QVector<int> buildOffsets() {
    QVector<int> offsets; int total = 0;
    for (int q : lensPrimes()) { offsets.append(total); total += q; }
    offsets.append(total);
    return offsets;
}
const QVector<int>& offsets() { static const QVector<int> table = buildOffsets(); return table; }

// Little-endian 64-bit limbs of a hexadecimal number; empty when it is not one.
std::vector<u64> limbsOf(const QString& text) {
    QString hex = text.startsWith(QLatin1String("0x")) ? text.mid(2) : text;
    while (hex.size() > 1 && hex[0] == QLatin1Char('0')) hex.remove(0, 1);
    if (hex.isEmpty() || hex.size() > 1024) return {};
    std::vector<u64> limbs((hex.size() + 15) / 16, 0);
    for (qsizetype i = 0; i < hex.size(); ++i) {
        const ushort c = hex[hex.size() - 1 - i].unicode();
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return {};
        limbs[i / 16] |= u64(digit) << (4 * (i % 16));
    }
    return limbs;
}
int bitLength(const std::vector<u64>& n) {
    for (size_t i = n.size(); i-- > 0;) if (n[i]) return int(i) * 64 + 64 - __builtin_clzll(n[i]);
    return 0;
}
int residue(const std::vector<u64>& n, int q) {
    u64 r = 0;
    for (size_t i = n.size(); i-- > 0;) r = u64(((u128(r) << 64) | n[i]) % u64(q));
    return int(r);
}

// 2^(n-1) = 1 (mod n), Montgomery form with 64-bit limbs. n odd and > 2.
bool fermatBase2(const std::vector<u64>& n) {
    const size_t L = n.size();
    if (L == 0 || !(n[0] & 1)) return false;
    u64 inverse = 1;
    for (int i = 0; i < 6; ++i) inverse *= 2 - n[0] * inverse;
    const u64 n0 = ~inverse + 1; // -1/n mod 2^64
    const auto reaches = [&](const std::vector<u64>& a, u64 carry) {
        if (carry) return true;
        for (size_t i = L; i-- > 0;) if (a[i] != n[i]) return a[i] > n[i];
        return true;
    };
    const auto subtract = [&](std::vector<u64>& a) {
        u64 borrow = 0;
        for (size_t i = 0; i < L; ++i) {
            const u128 d = u128(a[i]) - n[i] - borrow;
            a[i] = u64(d); borrow = u64(d >> 64) & 1;
        }
    };
    const auto twice = [&](std::vector<u64>& a) {
        u64 carry = 0;
        for (size_t i = 0; i < L; ++i) { const u64 next = a[i] >> 63; a[i] = (a[i] << 1) | carry; carry = next; }
        if (reaches(a, carry)) subtract(a);
    };
    std::vector<u64> one(L, 0); one[0] = 1;
    if (L == 1 && n[0] <= 1) return false;
    for (size_t i = 0; i < 64 * L; ++i) twice(one); // R mod n
    std::vector<u64> x = one, t(L + 2);
    const auto square = [&] {
        std::fill(t.begin(), t.end(), 0);
        for (size_t i = 0; i < L; ++i) {
            u64 carry = 0;
            for (size_t j = 0; j < L; ++j) { const u128 s = u128(x[j]) * x[i] + t[j] + carry; t[j] = u64(s); carry = u64(s >> 64); }
            u128 s = u128(t[L]) + carry; t[L] = u64(s); t[L + 1] = u64(s >> 64);
            const u64 m = t[0] * n0;
            s = u128(m) * n[0] + t[0]; carry = u64(s >> 64);
            for (size_t j = 1; j < L; ++j) { s = u128(m) * n[j] + t[j] + carry; t[j - 1] = u64(s); carry = u64(s >> 64); }
            s = u128(t[L]) + carry; t[L - 1] = u64(s); t[L] = t[L + 1] + u64(s >> 64);
        }
        const u64 top = t[L];
        for (size_t i = 0; i < L; ++i) x[i] = t[i];
        if (reaches(x, top)) subtract(x);
    };
    const int bits = bitLength(n);
    // Exponent n-1: n with its lowest bit cleared. Start after the leading bit: x = 2 in Montgomery form.
    twice(x);
    for (int bit = bits - 2; bit >= 0; --bit) {
        square();
        if (bit > 0 && ((n[bit / 64] >> (bit % 64)) & 1)) twice(x);
    }
    return x == one;
}

struct Statement {
    sqlite3_stmt* s{};
    Statement(sqlite3* db, const char* sql) { if (sqlite3_prepare_v2(db, sql, -1, &s, nullptr) != SQLITE_OK) s = nullptr; }
    ~Statement() { if (s) sqlite3_finalize(s); }
    QString text(int column) const {
        const auto* bytes = sqlite3_column_text(s, column);
        return bytes ? QString::fromUtf8(reinterpret_cast<const char*>(bytes), sqlite3_column_bytes(s, column)) : QString{};
    }
};
} // namespace

const QVector<int>& lensPrimes() { static const QVector<int> primes = buildPrimes(); return primes; }
int residueOffset(int primeIndex) { return offsets().at(primeIndex); }
int residueTotal() { return offsets().last(); }
int limbBitLength(const std::vector<quint64>& n) { return bitLength(n); }
int limbResidue(const std::vector<quint64>& n, int q) { return residue(n, q); }
bool limbFermatBase2(const std::vector<quint64>& n) { return fermatBase2(n); }
const int* patternOffsets(int pattern) {
    static const int a[7] = {0, 2, 6, 8, 12, 18, 20}, b[7] = {0, 2, 8, 12, 14, 18, 20};
    return pattern == 1 ? b : a;
}

struct Reader::Impl {
    QString path;
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::shared_ptr<const Corpus> published{std::make_shared<Corpus>()};
    std::atomic_bool stop{false}, active{false};
    std::thread thread;

    // Worker state.
    sqlite3* db{};
    Corpus corpus;
    qint64 tupleCursor{}, eventCursor{}, conflicts{-1};
    QHash<QString, int> deviceIndex, workIndex, sessionIndex, tupleByKey;
    // The Fermat verdicts already computed, by proof identity: a disposable file beside the index, so that a
    // long history is tested once and not at every start. Losing it only costs the time to compute it again.
    QHash<quint64, quint8> verdicts;
    QByteArray unsavedVerdicts;
    bool verdictsLoaded{false};
    static constexpr char VerdictMagic[9] = "RLENSF01";
    QString verdictPath() const { return path + QStringLiteral(".lens-fermat"); }
    static quint64 identityKey(const QString& id) {
        const QByteArray digest = QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha1);
        quint64 key = 0; for (int i = 0; i < 8; ++i) key = (key << 8) | quint8(digest[i]);
        return key;
    }
    void loadVerdicts() {
        if (verdictsLoaded) return;
        verdictsLoaded = true;
        QFile file(verdictPath());
        if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024 * 1024) return;
        const QByteArray bytes = file.readAll();
        if (!bytes.startsWith(QByteArray(VerdictMagic, 8))) return;
        for (qsizetype at = 8; at + 9 <= bytes.size(); at += 9) {
            quint64 key = 0; for (int i = 0; i < 8; ++i) key = (key << 8) | quint8(bytes[at + i]);
            verdicts.insert(key, quint8(bytes[at + 8]));
        }
    }
    void saveVerdicts() {
        if (unsavedVerdicts.isEmpty()) return;
        QFile file(verdictPath());
        const bool fresh = !file.exists() || file.size() < 8;
        if (!file.open(fresh ? QIODevice::WriteOnly : (QIODevice::WriteOnly | QIODevice::Append))) { unsavedVerdicts.clear(); return; }
        if (fresh) file.write(VerdictMagic, 8);
        file.write(unsavedVerdicts); unsavedVerdicts.clear();
    }
    struct Tick { qint64 ms; int session; };
    QHash<QString, Tick> waitingTicks; // events read before their tuple
    struct Last { int bits{}; std::vector<quint64> limbs; };
    QHash<quint64, Last> lastCandidate; // per device and job, for the bit changes

    void publish() {
        ++corpus.revision;
        auto copy = std::make_shared<Corpus>(corpus);
        std::lock_guard lock(mutex);
        published = std::move(copy);
    }
    void reset() {
        const quint64 revision = corpus.revision;
        corpus = {}; corpus.revision = revision; corpus.opened = true;
        tupleCursor = eventCursor = 0;
        deviceIndex.clear(); workIndex.clear(); sessionIndex.clear(); tupleByKey.clear(); waitingTicks.clear(); lastCandidate.clear();
    }
    static int indexOf(QHash<QString, int>& table, QStringList* names, const QString& name) {
        const auto found = table.constFind(name);
        if (found != table.constEnd()) return *found;
        const int index = table.size(); table.insert(name, index);
        if (names) names->append(name);
        return index;
    }
    bool open() {
        if (db) return true;
        if (sqlite3_open_v2(path.toUtf8().constData(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
            if (db) sqlite3_close(db);
            db = nullptr; return false;
        }
        sqlite3_busy_timeout(db, 500);
        corpus.opened = true;
        return true;
    }
    // One bounded step. Returns true when it read something.
    bool step() {
        if (!open()) return false;
        loadVerdicts();
        {   // A proof found twice with different content is withdrawn by the index: start again without it.
            Statement count(db, "SELECT count(*) FROM records WHERE kind=0 AND conflict=1");
            if (!count.s) return false; // the index has not created its tables yet
            if (sqlite3_step(count.s) != SQLITE_ROW) return false;
            const qint64 now = sqlite3_column_int64(count.s, 0);
            if (conflicts >= 0 && now != conflicts) reset();
            conflicts = now;
        }
        bool progressed = false;
        if (corpus.tuples.size() < MaxTuples) {
            Statement rows(db, "SELECT seq,gpu,work,nonce,raw,conflict,id FROM records WHERE kind=0 AND seq>? ORDER BY seq LIMIT 160");
            if (!rows.s) return false;
            sqlite3_bind_int64(rows.s, 1, tupleCursor);
            while (!stop.load() && sqlite3_step(rows.s) == SQLITE_ROW) {
                progressed = true;
                tupleCursor = sqlite3_column_int64(rows.s, 0);
                if (sqlite3_column_int(rows.s, 5)) continue;
                const QString source = rows.text(1), work = rows.text(2), nonce = rows.text(3);
                const auto o = QJsonDocument::fromJson(rows.text(4).toUtf8()).object();
                const auto recorded = o.value(QStringLiteral("offsets")).toArray();
                const int count = o.value(QStringLiteral("prime_count")).toInt(-1);
                const int pattern = o.value(QStringLiteral("pattern")).toInt(-1);
                auto base = limbsOf(o.value(QStringLiteral("candidate_hex")).toString());
                bool usable = !base.empty() && recorded.size() == 7 && count >= 5 && count <= 7 && (pattern == 0 || pattern == 1) && (base[0] & 1);
                const int* expected = patternOffsets(pattern);
                for (int i = 0; usable && i < 7; ++i) usable = recorded[i].toInt(-1) == expected[i];
                if (!usable) { ++corpus.skipped; continue; }
                if (corpus.tuples.size() >= MaxTuples) { corpus.capped = true; break; }
                Tuple t;
                t.seq = tupleCursor; t.primeCount = quint8(count); t.pattern = quint8(pattern);
                t.bits = quint16(bitLength(base)); t.primorial = quint16(o.value(QStringLiteral("primorial_number")).toInt());
                t.factor = o.value(QStringLiteral("factor")).toVariant().toString().toULongLong(&t.factorKnown);
                QString identity;
                for (const char* key : {"device_uuid", "gpu_uuid", "cpu_uuid"}) {
                    identity = o.value(QLatin1String(key)).toString().trimmed().toLower();
                    if (!identity.isEmpty()) break;
                }
                if (identity.isEmpty()) identity = source;
                t.device = indexOf(deviceIndex, &corpus.devices, identity);
                t.work = indexOf(workIndex, &corpus.works, work);
                if (corpus.aggregates.size() <= t.device) {
                    corpus.aggregates.resize(t.device + 1);
                    auto& fresh = corpus.aggregates[t.device];
                    fresh.residues.fill(0, residueTotal()); fresh.bitOnes.fill(0, 4096); fresh.bitSeen.fill(0, 4096); fresh.bitFlips.fill(0, 4096);
                }
                auto& aggregate = corpus.aggregates[t.device];
                ++aggregate.tuples; aggregate.patternMask |= quint8(1u << t.pattern); aggregate.primorialMax = std::max(aggregate.primorialMax, t.primorial);
                const auto& primes = lensPrimes();
                for (int i = 0; i < primes.size(); ++i) ++aggregate.residues[residueOffset(i) + tallyResidue(residue(base, primes[i]), primes[i], t.pattern)];
                for (int position = 0; position < t.bits && position < 4096; ++position) {
                    const int bit = t.bits - 1 - position;
                    ++aggregate.bitSeen[position];
                    if ((base[bit / 64] >> (bit % 64)) & 1) ++aggregate.bitOnes[position];
                }
                {
                    auto& last = lastCandidate[(quint64(quint32(t.device)) << 32) | quint32(t.work)];
                    if (last.bits == t.bits && last.limbs.size() == base.size()) {
                        ++aggregate.pairs;
                        for (int position = 0; position < t.bits && position < 4096; ++position) {
                            const int bit = t.bits - 1 - position;
                            if (((last.limbs[bit / 64] ^ base[bit / 64]) >> (bit % 64)) & 1) ++aggregate.bitFlips[position];
                        }
                    }
                    last.bits = t.bits; last.limbs.assign(base.begin(), base.end());
                }
                // Which members are probable primes: computed, the journal has only the count.
                int passed = 0;
                const quint64 verdictKey = identityKey(rows.text(6));
                const auto known = verdicts.constFind(verdictKey);
                if (known != verdicts.constEnd()) { t.fermat = *known & 0x7f; for (int i = 0; i < 7; ++i) passed += (t.fermat >> i) & 1; }
                else for (int i = 0; i < 7; ++i) {
                    // The members are walked in order: base advances to candidate + offset[i].
                    u64 carry = u64(expected[i] - (i ? expected[i - 1] : 0));
                    for (size_t limb = 0; limb < base.size() && carry; ++limb) { const u64 sum = base[limb] + carry; carry = sum < base[limb] ? 1 : 0; base[limb] = sum; }
                    if (carry) base.push_back(carry);
                    if (fermatBase2(base)) { t.fermat |= quint8(1u << i); ++passed; }
                }
                if (known == verdicts.constEnd()) {
                    verdicts.insert(verdictKey, t.fermat);
                    for (int i = 7; i >= 0; --i) unsavedVerdicts.append(char((verdictKey >> (8 * i)) & 0xff));
                    unsavedVerdicts.append(char(t.fermat));
                }
                if (passed != count) ++corpus.fermatDisagree;
                const QString key = work + QLatin1Char('|') + nonce;
                if (!nonce.isEmpty()) {
                    const auto tick = waitingTicks.constFind(key);
                    if (tick != waitingTicks.constEnd()) { t.tickMs = tick->ms; t.session = tick->session; waitingTicks.erase(tick); }
                    else tupleByKey.insert(key, corpus.tuples.size());
                }
                corpus.tuples.append(t);
            }
        } else corpus.capped = true;
        saveVerdicts();
        {
            Statement events(db, "SELECT seq,gpu,work,nonce,raw FROM records WHERE kind=1 AND phase='share_submitted' AND seq>? ORDER BY seq LIMIT 600");
            if (!events.s) return progressed;
            sqlite3_bind_int64(events.s, 1, eventCursor);
            while (!stop.load() && sqlite3_step(events.s) == SQLITE_ROW) {
                progressed = true;
                eventCursor = sqlite3_column_int64(events.s, 0);
                const QString nonce = events.text(3);
                if (nonce.isEmpty()) continue;
                const auto o = QJsonDocument::fromJson(events.text(4).toUtf8()).object();
                if (!o.contains(QStringLiteral("event_tick_ms"))) continue;
                const qint64 ms = qint64(o.value(QStringLiteral("event_tick_ms")).toDouble(-1));
                if (ms < 0) continue;
                const int session = indexOf(sessionIndex, nullptr, events.text(1) + QLatin1Char('|') + o.value(QStringLiteral("backend_pid")).toVariant().toString());
                const QString key = events.text(2) + QLatin1Char('|') + nonce;
                const auto found = tupleByKey.constFind(key);
                if (found != tupleByKey.constEnd()) {
                    auto& t = corpus.tuples[*found];
                    if (t.tickMs < 0) { t.tickMs = ms; t.session = session; }
                    tupleByKey.erase(found);
                } else if (waitingTicks.size() < 200000 && !waitingTicks.contains(key)) waitingTicks.insert(key, {ms, session});
            }
        }
        return progressed;
    }
    void run() {
        while (!stop.load()) {
            bool progressed = false;
            try { progressed = step(); } catch (...) { corpus.error = QStringLiteral("The lens could not read the index."); }
            const bool caughtUp = corpus.opened && !progressed;
            if (progressed || caughtUp != corpus.caughtUp || (corpus.opened && published->revision == 0)) { corpus.caughtUp = caughtUp; publish(); }
            std::unique_lock lock(mutex);
            if (progressed) continue;
            wake.wait_for(lock, std::chrono::milliseconds(active.load() ? 1500 : 6000), [this] { return stop.load(); });
        }
        if (db) sqlite3_close(db);
    }
};

Reader::Reader(QString indexPath) : d(std::make_unique<Impl>()) {
    d->path = std::move(indexPath);
    d->thread = std::thread([this] { d->run(); });
}
Reader::~Reader() {
    d->stop.store(true);
    d->wake.notify_all();
    if (d->thread.joinable()) d->thread.join();
}
std::shared_ptr<const Corpus> Reader::snapshot() const { std::lock_guard lock(d->mutex); return d->published; }
void Reader::setActive(bool active) { d->active.store(active); if (active) d->wake.notify_all(); }

} // namespace riecoin_lens
