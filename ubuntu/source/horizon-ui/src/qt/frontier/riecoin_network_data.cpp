#include "riecoin_network_data.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QTcpSocket>
#include <QtEndian>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <random>
#include <thread>

namespace riecoin_lens {
namespace {
using u64 = quint64;
using u128 = unsigned __int128;
using Limbs = std::vector<u64>;
using Clock = std::chrono::steady_clock;

constexpr int HeaderSize = 112;
constexpr qint32 ProtocolVersion = 70016;              // Riecoin Core MIN_PEER_PROTO_VERSION
constexpr quint16 Port = 28333;
constexpr int Settle = 100;                            // blocks kept out of the cache: a reorganisation never reaches them
constexpr int RecentHashes = 4096;
const char MagicBytes[4] = {char(0xfc), char(0xbc), char(0xb2), char(0xdb)};
// Riecoin Core src/chainparamsseeds.h: the BIP155 fixed seeds of the main network.
const char* const Seeds[] = {"148.113.172.23", "51.77.230.223", "51.75.140.26",
                             "2607:5300:205:200::4c01", "2001:41d0:52:700::1c3", "2001:41d0:305:2100::9df1"};
const char CacheMagic[9] = "RNETL003";

QString integer(qint64 v) { return QLocale(QLocale::English).toString(v); }

QByteArray sha256d(const QByteArray& bytes) {
    return QCryptographicHash::hash(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256), QCryptographicHash::Sha256);
}
QByteArray genesisHash() { // Riecoin Core chainparams: consensus.hashGenesisBlock, in internal byte order
    QByteArray h = QByteArray::fromHex("e1ea18d0676ef9899fbc78ef428d1d26a2416d0f0441d46668d33bcb41275740");
    std::reverse(h.begin(), h.end());
    return h;
}
u64 nonceLow(const QByteArray& h) { return qFromLittleEndian<quint64>(h.constData() + 80); }
bool legacyNonce(const QByteArray& h) { const u64 n0 = nonceLow(h); return (n0 & 1) || (n0 & 65535) == 0; }
// CBlockHeader::GetHash: legacy headers are hashed with nTime and nBits swapped.
QByteArray blockHash(const QByteArray& h) {
    if (!legacyNonce(h)) return sha256d(h);
    QByteArray b = h.left(68); b += h.mid(76, 4); b += h.mid(68, 8); b += h.mid(80, 32);
    return sha256d(b);
}

// ---- Little arithmetic on little-endian 64-bit limbs ----------------------------------
void trim(Limbs& a) { while (!a.empty() && !a.back()) a.pop_back(); }
Limbs fromLittleEndian(const char* p, int bytes) {
    Limbs l((bytes + 7) / 8, 0);
    for (int i = 0; i < bytes; ++i) l[i / 8] |= u64(quint8(p[i])) << (8 * (i % 8));
    trim(l); return l;
}
int compare(const Limbs& a, const Limbs& b) { // both trimmed
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (size_t i = a.size(); i-- > 0;) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}
void addTo(Limbs& a, const Limbs& b) {
    if (a.size() < b.size()) a.resize(b.size(), 0);
    u64 carry = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (i >= b.size() && !carry) break;
        const u128 s = u128(a[i]) + (i < b.size() ? b[i] : 0) + carry; a[i] = u64(s); carry = u64(s >> 64);
    }
    if (carry) a.push_back(carry);
}
void subtractFrom(Limbs& a, const Limbs& b) { // a >= b
    u64 borrow = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (i >= b.size() && !borrow) break;
        const u128 d = u128(a[i]) - (i < b.size() ? b[i] : 0) - borrow; a[i] = u64(d); borrow = u64(d >> 64) & 1;
    }
    trim(a);
}
Limbs shiftLeft(const Limbs& a, int bits) {
    if (a.empty()) return {};
    const int w = bits / 64, s = bits % 64;
    Limbs r(a.size() + w + 1, 0);
    for (size_t i = 0; i < a.size(); ++i) { r[i + w] |= a[i] << s; if (s) r[i + w + 1] |= a[i] >> (64 - s); }
    trim(r); return r;
}
Limbs multiply(const Limbs& a, const Limbs& b) {
    if (a.empty() || b.empty()) return {};
    Limbs r(a.size() + b.size(), 0);
    for (size_t i = 0; i < a.size(); ++i) {
        u64 carry = 0;
        for (size_t j = 0; j < b.size(); ++j) { const u128 s = u128(a[i]) * b[j] + r[i + j] + carry; r[i + j] = u64(s); carry = u64(s >> 64); }
        r[i + b.size()] += carry;
    }
    trim(r); return r;
}
// (a * 2^shift) mod m, a bit at a time: m has at most a few thousand bits, a few hundred.
Limbs shiftedMod(const Limbs& a, int shift, const Limbs& m) {
    Limbs r;
    const auto twice = [&](bool bit) {
        u64 carry = bit ? 1 : 0;
        for (auto& x : r) { const u64 next = x >> 63; x = (x << 1) | carry; carry = next; }
        if (carry) r.push_back(carry);
        if (compare(r, m) >= 0) subtractFrom(r, m);
    };
    for (int bit = limbBitLength(a) - 1; bit >= 0; --bit) twice((a[bit / 64] >> (bit % 64)) & 1);
    for (int i = 0; i < shift; ++i) twice(false);
    return r;
}

struct Primorials {
    std::vector<u64> primes;
    std::vector<Limbs> products{Limbs{1}};
    Primorials() {
        for (u64 n = 2; primes.size() < 2000; ++n) {
            bool prime = true;
            for (u64 p : primes) { if (p * p > n) break; if (n % p == 0) { prime = false; break; } }
            if (prime) primes.push_back(n);
        }
    }
    const Limbs* of(int count) {
        if (count < 0 || count > int(primes.size())) return nullptr;
        while (int(products.size()) <= count) { products.push_back(multiply(products.back(), Limbs{primes[products.size() - 1]})); }
        return &products[count];
    }
};

struct Derived { Limbs n; quint16 window{}, primorial{}; quint8 factorBits{}, pattern{}; };
// Riecoin Core src/pow.cpp, CheckProofOfWorkImpl with PoW version 1 (every block from fork 2).
bool derive(const QByteArray& h, Primorials& table, Derived* out) {
    const u64 n0 = nonceLow(h);
    if ((n0 & 31) != 2) return false;
    const u64 nBits = qFromLittleEndian<quint32>(h.constData() + 76);
    if (nBits < 600 * 256) return false;
    u64 offsetBits = 0;
    if ((n0 & 65535) != 2) { offsetBits = (n0 & 65504) << 8; if (nBits + offsetBits > 4294967295ULL) offsetBits = 4294967295ULL - nBits; }
    const u64 nb = nBits + offsetBits;
    const qint64 trailing = qint64(nb >> 8) + 1 - 265;
    if (trailing < 0 || trailing > 60000) return false;
    const u64 df = nb & 255;
    const u64 leading = 256 + ((10 * df * df * df + 7383 * df * df + 5840720 * df + 3997440) >> 23);
    const QByteArray hash = sha256d(h.left(80)); // GetHashForPoW: version, previous, merkle root, time, bits
    Limbs a = fromLittleEndian(hash.constData(), 32); a.resize(5, 0); a[4] = leading; trim(a);
    const int primorialNumber = qFromLittleEndian<quint16>(h.constData() + 80 + 30);
    const Limbs* primorial = table.of(primorialNumber);
    if (!primorial || limbBitLength(*primorial) > trailing + 1) return false;
    const Limbs remainder = shiftedMod(a, int(trailing), *primorial);
    const Limbs factor = fromLittleEndian(h.constData() + 80 + 14, 16), primorialOffset = fromLittleEndian(h.constData() + 80 + 2, 12);
    Limbs offset = *primorial; subtractFrom(offset, remainder);
    addTo(offset, multiply(factor, *primorial)); addTo(offset, primorialOffset); trim(offset);
    if (limbBitLength(offset) > trailing) return false; // offset < 2^trailing
    Limbs n = shiftLeft(a, int(trailing)); addTo(n, offset); trim(n);
    const int r5 = limbResidue(n, 5);
    if (r5 != 1 && r5 != 4) return false; // neither septuplet pattern is admissible
    out->n = std::move(n); out->window = quint16(trailing); out->primorial = quint16(primorialNumber);
    out->factorBits = quint8(limbBitLength(factor)); out->pattern = r5 == 1 ? 0 : 1;
    return true;
}

// ---- Peer-to-peer messages ------------------------------------------------------------
QByteArray varInt(u64 n) {
    QByteArray b;
    if (n < 0xfd) b.append(char(n));
    else if (n <= 0xffff) { b.append(char(0xfd)); char x[2]; qToLittleEndian<quint16>(quint16(n), x); b.append(x, 2); }
    else { b.append(char(0xfe)); char x[4]; qToLittleEndian<quint32>(quint32(n), x); b.append(x, 4); }
    return b;
}
bool readVarInt(const QByteArray& b, qsizetype* at, u64* value) {
    if (*at >= b.size()) return false;
    const quint8 c = quint8(b[*at]);
    const int width = c < 0xfd ? 0 : c == 0xfd ? 2 : c == 0xfe ? 4 : 8;
    if (*at + 1 + width > b.size()) return false;
    *value = width == 0 ? c : width == 2 ? qFromLittleEndian<quint16>(b.constData() + *at + 1) : width == 4 ? qFromLittleEndian<quint32>(b.constData() + *at + 1) : qFromLittleEndian<quint64>(b.constData() + *at + 1);
    *at += 1 + width; return true;
}
template <typename T> void putLE(QByteArray& b, T v) { char x[sizeof(T)]; qToLittleEndian<T>(v, x); b.append(x, sizeof(T)); }
QByteArray message(const char* command, const QByteArray& payload) {
    QByteArray m(MagicBytes, 4);
    m += QByteArray(command).leftJustified(12, '\0', true);
    putLE<quint32>(m, quint32(payload.size())); m += sha256d(payload).left(4); m += payload;
    return m;
}
QByteArray versionPayload() {
    QByteArray p; putLE<qint32>(p, ProtocolVersion); putLE<quint64>(p, 0); putLE<qint64>(p, qint64(std::time(nullptr)));
    QByteArray address(26, '\0'); address[18] = char(0xff); address[19] = char(0xff); // services 0, ::ffff:0.0.0.0, port 0
    p += address; p += address;
    putLE<quint64>(p, std::random_device{}() * 4294967296ULL + std::random_device{}());
    const QByteArray agent("/horizon-riecoin-lens:1/"); p += varInt(agent.size()); p += agent;
    putLE<qint32>(p, 0); p.append(char(0)); // start height, no transaction relay
    return p;
}

class Peer {
public:
    explicit Peer(const std::atomic_bool& cancel) : m_cancel(cancel) {}
    bool open(const QString& host, qint64* height) {
        m_socket.connectToHost(host, Port);
        if (!m_socket.waitForConnected(8000)) return false;
        if (!send(message("version", versionPayload()))) return false;
        bool versionSeen = false, verackSeen = false;
        for (int i = 0; i < 40 && !(versionSeen && verackSeen); ++i) {
            QByteArray command, payload;
            if (!read(&command, &payload, 20000)) return false;
            if (command == "version") {
                if (payload.size() < 85) return false;
                if (qFromLittleEndian<qint32>(payload.constData()) < ProtocolVersion) return false;
                *height = qFromLittleEndian<qint32>(payload.constData() + payload.size() - 5);
                versionSeen = true;
                if (!send(message("verack", {}))) return false;
            } else if (command == "verack") verackSeen = true;
            else if (command == "ping" && !send(message("pong", payload))) return false;
        }
        return versionSeen && verackSeen;
    }
    bool headers(const QByteArray& locatorPayload, QByteArray* payload) {
        if (!send(message("getheaders", locatorPayload))) return false;
        for (int i = 0; i < 200; ++i) {
            QByteArray command;
            if (!read(&command, payload, 60000)) return false;
            if (command == "headers") return true;
            if (command == "ping" && !send(message("pong", *payload))) return false;
        }
        return false;
    }
private:
    bool send(const QByteArray& bytes) { m_socket.write(bytes); return m_socket.waitForBytesWritten(15000); }
    bool read(QByteArray* command, QByteArray* payload, int timeoutMs) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
        for (;;) {
            if (m_buffer.size() >= 24) {
                if (std::memcmp(m_buffer.constData(), MagicBytes, 4) != 0) return false;
                const quint32 length = qFromLittleEndian<quint32>(m_buffer.constData() + 16);
                if (length > 8u * 1024 * 1024) return false;
                if (m_buffer.size() >= qsizetype(24 + length)) {
                    *command = m_buffer.mid(4, 12); command->truncate(command->indexOf('\0') < 0 ? 12 : command->indexOf('\0'));
                    *payload = m_buffer.mid(24, length);
                    const bool sound = sha256d(*payload).left(4) == m_buffer.mid(20, 4);
                    m_buffer.remove(0, 24 + length);
                    return sound;
                }
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (left <= 0 || m_cancel.load()) return false;
            if (!m_socket.waitForReadyRead(int(std::min<qint64>(left, 1000)))) {
                if (m_socket.state() != QAbstractSocket::ConnectedState) return false;
                continue;
            }
            m_buffer += m_socket.readAll();
        }
    }
    const std::atomic_bool& m_cancel;
    QTcpSocket m_socket;
    QByteArray m_buffer;
};
} // namespace

struct NetworkReader::Impl {
    QString dir;
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::shared_ptr<const NetworkCorpus> published{std::make_shared<NetworkCorpus>()};
    std::atomic_bool stop{false}, active{false}, enabled{false}, abort{false};
    std::thread thread;

    // Worker state.
    NetworkCorpus corpus;
    Primorials table;
    Limbs previous;                 // first member of the last computed block, for the bit flips
    qint64 stored{}, computedHeight{}, cachedHeight{};
    qint64 recentBase{};            // height of recent.front(); genesis is height 0
    std::deque<QByteArray> recent;  // hashes of the newest headers, recent.back() is the tip
    Clock::time_point nextSync{}, lastPublish{};
    bool loaded{false};

    QString headersPath() const { return dir + QStringLiteral("/headers.bin"); }
    QString cachePath() const { return dir + QStringLiteral("/lens-network.bin"); }
    QString flagPath() const { return dir + QStringLiteral("/network-mode-on"); }

    void publish() {
        corpus.enabled = enabled.load(); corpus.headers = stored; ++corpus.revision;
        // Progress over the septuplet blocks only: the sextuplet era before them is counted at once.
        corpus.computed = stored >= SeptupletHeight ? std::clamp(double(computedHeight - SeptupletHeight + 1) / double(stored - SeptupletHeight + 1), 0.0, 1.0) : 0;
        auto copy = std::make_shared<NetworkCorpus>(corpus);
        std::lock_guard lock(mutex); published = std::move(copy);
    }
    void state(const QString& text) { corpus.state = text; publish(); }

    void freshAggregate() {
        corpus.blocks.clear(); corpus.aggregate = Aggregate{};
        corpus.aggregate.residues.fill(0, residueTotal()); corpus.aggregate.bitOnes.fill(0, 4096);
        corpus.aggregate.bitSeen.fill(0, 4096); corpus.aggregate.bitFlips.fill(0, 4096);
        corpus.sextuplets = corpus.rejected = corpus.checked = corpus.failed = 0; corpus.error.clear();
        previous.clear(); computedHeight = 0;
    }
    // The settled part of the computation, kept between starts.
    void loadCache() {
        freshAggregate(); cachedHeight = 0;
        QFile file(cachePath());
        if (!file.open(QIODevice::ReadOnly)) return;
        const QByteArray b = file.readAll();
        qsizetype at = 0;
        const auto take = [&](void* to, qsizetype n) { if (at + n > b.size()) return false; std::memcpy(to, b.constData() + at, size_t(n)); at += n; return true; };
        char magic[8]; qint64 height{}, counts[4]{}; quint32 blocks{};
        if (!take(magic, 8) || std::memcmp(magic, CacheMagic, 8) != 0 || !take(&height, 8) || !take(counts, sizeof counts) || !take(&blocks, 4)) return;
        if (height > stored || blocks > 20000000u) return;
        corpus.blocks.resize(blocks);
        auto& g = corpus.aggregate; quint32 limbCount{};
        bool ok = take(corpus.blocks.data(), qsizetype(blocks) * qsizetype(sizeof(NetBlock))) && take(&g.tuples, 4) && take(&g.pairs, 4) && take(&g.patternMask, 1) && take(&g.primorialMax, 2)
            && take(g.residues.data(), qsizetype(g.residues.size()) * 4) && take(g.bitOnes.data(), 4096 * 4) && take(g.bitSeen.data(), 4096 * 4) && take(g.bitFlips.data(), 4096 * 4)
            && take(&limbCount, 4) && limbCount < 1024;
        if (ok) { previous.resize(limbCount); ok = take(previous.data(), qsizetype(limbCount) * 8); }
        if (!ok) { freshAggregate(); return; }
        corpus.sextuplets = counts[0]; corpus.rejected = counts[1]; corpus.checked = counts[2]; corpus.failed = counts[3];
        computedHeight = cachedHeight = height;
    }
    void saveCache() {
        QByteArray b(CacheMagic, 8);
        const qint64 counts[4] = {corpus.sextuplets, corpus.rejected, corpus.checked, corpus.failed};
        const auto& g = corpus.aggregate; const quint32 blocks = quint32(corpus.blocks.size()), limbCount = quint32(previous.size());
        b.append(reinterpret_cast<const char*>(&computedHeight), 8); b.append(reinterpret_cast<const char*>(counts), sizeof counts);
        b.append(reinterpret_cast<const char*>(&blocks), 4); b.append(reinterpret_cast<const char*>(corpus.blocks.constData()), qsizetype(blocks) * qsizetype(sizeof(NetBlock)));
        b.append(reinterpret_cast<const char*>(&g.tuples), 4); b.append(reinterpret_cast<const char*>(&g.pairs), 4); b.append(reinterpret_cast<const char*>(&g.patternMask), 1); b.append(reinterpret_cast<const char*>(&g.primorialMax), 2);
        b.append(reinterpret_cast<const char*>(g.residues.constData()), qsizetype(g.residues.size()) * 4);
        for (const auto* v : {&g.bitOnes, &g.bitSeen, &g.bitFlips}) b.append(reinterpret_cast<const char*>(v->constData()), 4096 * 4);
        b.append(reinterpret_cast<const char*>(&limbCount), 4); b.append(reinterpret_cast<const char*>(previous.data()), qsizetype(limbCount) * 8);
        QFile file(cachePath() + QStringLiteral(".part"));
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(b) != b.size()) return;
        file.close(); QFile::remove(cachePath());
        if (QFile::rename(cachePath() + QStringLiteral(".part"), cachePath())) cachedHeight = computedHeight;
    }

    void loadHeaders() {
        QDir().mkpath(dir);
        QFile file(headersPath());
        stored = file.exists() ? file.size() / HeaderSize : 0;
        if (file.exists() && file.size() != stored * HeaderSize) file.resize(stored * HeaderSize);
        recent.clear(); recentBase = 0;
        const qint64 first = std::max<qint64>(1, stored - RecentHashes + 1);
        if (first == 1) recent.push_back(genesisHash()); else recentBase = first;
        if (stored > 0 && file.open(QIODevice::ReadOnly)) {
            file.seek((first - 1) * HeaderSize);
            const QByteArray tail = file.read((stored - first + 1) * HeaderSize);
            for (qsizetype at = 0; at + HeaderSize <= tail.size(); at += HeaderSize) recent.push_back(blockHash(tail.mid(at, HeaderSize)));
        }
    }

    // Compute up to `until` (inclusive), reading the stored headers in slices.
    void compute(qint64 until) {
        QFile file(headersPath());
        if (!file.open(QIODevice::ReadOnly)) return;
        auto& g = corpus.aggregate; const auto& primes = lensPrimes();
        while (computedHeight < until && !stop.load() && enabled.load()) {
            const qint64 from = computedHeight + 1;
            if (from < SeptupletHeight) { // the sextuplet era is counted, not drawn
                const qint64 last = std::min<qint64>(until, SeptupletHeight - 1);
                corpus.sextuplets += last - from + 1; computedHeight = last; continue;
            }
            const qint64 last = std::min<qint64>(until, from + 4999);
            file.seek((from - 1) * HeaderSize);
            const QByteArray slice = file.read((last - from + 1) * HeaderSize);
            for (qint64 height = from; height <= last; ++height) {
                const QByteArray h = slice.mid((height - from) * HeaderSize, HeaderSize);
                Derived block;
                if (h.size() != HeaderSize || !derive(h, table, &block)) { ++corpus.rejected; continue; }
                // The sample checked here: every 1000th block and the newest ones, all seven members.
                if (height % 1000 == 0 || height > stored - 5) {
                    ++corpus.checked; Limbs member = block.n; const int* offsets = patternOffsets(block.pattern); bool all = true;
                    for (int i = 0; i < 7 && all; ++i) { if (i) addTo(member, Limbs{u64(offsets[i] - offsets[i - 1])}); all = limbFermatBase2(member); }
                    if (!all) { ++corpus.failed; corpus.error = QStringLiteral("Block %1 failed the primality check: the network data is not shown.").arg(integer(height)); }
                }
                NetBlock b;
                b.height = qint32(height); b.time = qFromLittleEndian<qint64>(h.constData() + 68); b.difficulty = qFromLittleEndian<quint32>(h.constData() + 76);
                b.bits = quint16(limbBitLength(block.n)); b.primorial = block.primorial; b.window = block.window; b.factorBits = block.factorBits; b.pattern = block.pattern;
                corpus.blocks.append(b);
                ++g.tuples; g.patternMask |= quint8(1u << b.pattern); g.primorialMax = std::max(g.primorialMax, b.primorial);
                for (int i = 0; i < primes.size(); ++i) ++g.residues[residueOffset(i) + tallyResidue(limbResidue(block.n, primes[i]), primes[i], b.pattern)];
                for (int position = 0; position < b.bits && position < 4096; ++position) {
                    const int bit = b.bits - 1 - position;
                    ++g.bitSeen[position];
                    if ((block.n[bit / 64] >> (bit % 64)) & 1) ++g.bitOnes[position];
                }
                if (limbBitLength(previous) == b.bits) {
                    ++g.pairs;
                    for (int position = 0; position < b.bits && position < 4096; ++position) {
                        const int bit = b.bits - 1 - position;
                        if (((previous[bit / 64] ^ block.n[bit / 64]) >> (bit % 64)) & 1) ++g.bitFlips[position];
                    }
                }
                previous = std::move(block.n);
            }
            computedHeight = last;
            corpus.computing = computedHeight < stored;
            if (Clock::now() - lastPublish < std::chrono::seconds(2)) continue;
            lastPublish = Clock::now();
            state(QStringLiteral("Computing the constellations of the chain: %1 %").arg(int(100.0 * std::clamp(double(computedHeight - SeptupletHeight + 1) / double(std::max<qint64>(1, stored - SeptupletHeight + 1)), 0.0, 1.0))));
        }
    }
    void computeStored() {
        const qint64 settled = stored - Settle;
        if (settled > computedHeight && settled >= cachedHeight + 1000) { compute(settled); if (computedHeight == settled) saveCache(); }
        compute(stored);
        if (corpus.computing) { corpus.computing = false; publish(); }
    }

    QByteArray locator() const {
        QByteArray p; putLE<qint32>(p, ProtocolVersion);
        QVector<QByteArray> hashes; qint64 step = 1;
        for (qint64 i = qint64(recent.size()) - 1; i >= 0; i -= step) { hashes.append(recent[size_t(i)]); if (hashes.size() >= 10) step *= 2; }
        if (recentBase > 0) hashes.append(genesisHash());
        p += varInt(hashes.size()); for (const auto& h : hashes) p += h;
        p += QByteArray(32, '\0');
        return p;
    }
    // Appends a batch; false when it does not chain to what is stored (the peer is then left).
    bool apply(const QByteArray& payload, qint64* count) {
        qsizetype at = 0; u64 n = 0;
        if (!readVarInt(payload, &at, &n) || n > 2000) return false;
        *count = qint64(n);
        if (n == 0) return true;
        if (at + HeaderSize > payload.size()) return false;
        const QByteArray firstPrevious = payload.mid(at + 4, 32);
        // A reorganisation: the batch continues an older block of the stored chain.
        if (recent.back() != firstPrevious) {
            qint64 back = -1;
            for (qint64 i = qint64(recent.size()) - 2; i >= 0; --i) if (recent[size_t(i)] == firstPrevious) { back = i; break; }
            if (back < 0) return false;
            const qint64 keep = recentBase + back;
            recent.resize(size_t(back + 1)); stored = keep;
            QFile(headersPath()).resize(stored * HeaderSize);
            if (computedHeight > stored) { if (cachedHeight > stored) QFile::remove(cachePath()); loadCache(); }
        }
        QFile file(headersPath());
        if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return false;
        QByteArray out; out.reserve(qsizetype(n) * HeaderSize);
        for (u64 i = 0; i < n; ++i) {
            if (at + HeaderSize > payload.size()) return false;
            const QByteArray h = payload.mid(at, HeaderSize); at += HeaderSize;
            u64 transactions = 0; if (!readVarInt(payload, &at, &transactions)) return false;
            if (h.mid(4, 32) != recent.back()) { file.write(out); stored += qint64(i); return false; }
            out += h; recent.push_back(blockHash(h));
            if (recent.size() > size_t(RecentHashes)) { recent.pop_front(); ++recentBase; }
        }
        if (file.write(out) != out.size()) return false;
        stored += qint64(n);
        return true;
    }
    bool sync() {
        QStringList hosts; for (const char* s : Seeds) hosts << QString::fromLatin1(s);
        std::shuffle(hosts.begin(), hosts.end(), std::mt19937{std::random_device{}()});
        for (const auto& host : hosts) {
            if (stop.load() || !enabled.load()) return false;
            state(QStringLiteral("Connecting to the Riecoin network (%1)…").arg(host));
            Peer peer(abort);
            qint64 height = 0;
            if (!peer.open(host, &height)) continue;
            corpus.peerHeight = height; corpus.syncing = true;
            bool good = true;
            for (;;) {
                if (stop.load() || !enabled.load()) { corpus.syncing = false; return false; }
                QByteArray payload; qint64 count = 0;
                if (!peer.headers(locator(), &payload) || !apply(payload, &count)) { good = false; break; }
                if (count == 0) break;
                corpus.peerHeight = std::max(corpus.peerHeight, stored);
                state(QStringLiteral("Downloading block headers: %1 of %2").arg(integer(stored), integer(corpus.peerHeight)));
            }
            corpus.syncing = false;
            if (good) return true;
        }
        return false;
    }

    void run() {
        while (!stop.load()) {
            if (enabled.load()) {
                if (!loaded) { loadHeaders(); loadCache(); loaded = true; }
                computeStored();
                if (Clock::now() >= nextSync && !stop.load() && enabled.load()) {
                    const bool synced = sync();
                    computeStored();
                    nextSync = Clock::now() + std::chrono::seconds(synced ? 120 : 30);
                    state(synced ? QStringLiteral("Up to date with the Riecoin network: block %1").arg(integer(stored))
                                 : QStringLiteral("No Riecoin node answered; %1 headers kept, trying again in 30 s").arg(integer(stored)));
                }
            } else if (corpus.enabled || corpus.revision == 0) state(QStringLiteral("Network mode is off: nothing is downloaded."));
            std::unique_lock lock(mutex);
            wake.wait_for(lock, std::chrono::seconds(active.load() ? 5 : 30), [this] { return stop.load(); });
            if (!active.load() && enabled.load() && Clock::now() >= nextSync) nextSync = Clock::now() + std::chrono::minutes(10);
        }
    }
};

NetworkReader::NetworkReader(QString directory) : d(std::make_unique<Impl>()) {
    d->dir = std::move(directory);
    d->enabled.store(QFile::exists(d->flagPath()));
    d->thread = std::thread([this] { d->run(); });
}
NetworkReader::~NetworkReader() {
    d->stop.store(true); d->abort.store(true);
    d->wake.notify_all();
    if (d->thread.joinable()) d->thread.join();
}
std::shared_ptr<const NetworkCorpus> NetworkReader::snapshot() const { std::lock_guard lock(d->mutex); return d->published; }
bool NetworkReader::enabled() const { return d->enabled.load(); }
void NetworkReader::setEnabled(bool on) {
    QDir().mkpath(d->dir);
    if (on) { QFile flag(d->flagPath()); if (flag.open(QIODevice::WriteOnly)) flag.write("on\n"); }
    else QFile::remove(d->flagPath());
    d->enabled.store(on); d->abort.store(!on);
    if (on) d->nextSync = Clock::time_point{};
    d->wake.notify_all();
}
void NetworkReader::setActive(bool active) { d->active.store(active); if (active) d->wake.notify_all(); }

} // namespace riecoin_lens
