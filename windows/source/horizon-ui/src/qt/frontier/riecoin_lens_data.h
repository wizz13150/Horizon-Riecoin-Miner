#pragma once
// Tab 04 · the corpus of the Riecoin lens.
//
// Real data only: the exact tuples the engines journaled, as the science tab's
// own disposable index already holds them (records of kind 0, plus the
// share_submitted events for their arrival ticks). The reader opens that index
// read-only on its own connection and thread; it never writes a journal or the
// index. Its only file is <index>.lens-fermat beside the index, as disposable as
// the index: the Fermat verdicts already computed, so a long history is tested once.
//
// Two things are COMPUTED here from the recorded candidates, and labelled as
// such in the views: a base-2 Fermat test of each of the seven members (the
// journal records only how many are prime, not which), and the residues and
// bits of each candidate.
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <vector>

namespace riecoin_lens {

struct Tuple {
    qint64 seq{};          // discovery order in the index
    qint64 tickMs{-1};     // backend uptime tick of its share_submitted event; -1 = not recorded
    quint64 factor{};      // the recorded "factor" (position along the swept number line)
    qint32 device{}, work{}, session{-1};
    quint16 bits{};        // bit length of the candidate
    quint16 primorial{};   // recorded primorial number
    quint8 primeCount{};   // recorded by the engine (5, 6 or 7)
    quint8 pattern{};      // 0 or 1
    quint8 fermat{};       // bit i set = member i passes the base-2 Fermat test computed here
    bool factorKnown{};
};

// Per device: counts of candidate mod q for every prime q of lensPrimes(), and
// how often each bit (counted from the leading one) is set.
struct Aggregate {
    QVector<quint32> residues; // concatenated: residueOffset(i) .. +q
    QVector<quint32> bitOnes, bitSeen;
    // For each bit position: how often it differs between two consecutive tuples of the same job, out of `pairs`.
    QVector<quint32> bitFlips;
    quint32 pairs{};
    quint32 tuples{};
    quint8 patternMask{}; // bit p set = pattern p seen
    quint16 primorialMax{}; // largest primorial number used: every prime it covers is fixed by construction
};

struct NetworkCorpus; // riecoin_network_data.h: the Riecoin chain, in "my data + network" mode

struct Corpus {
    QVector<Tuple> tuples;
    QStringList devices, works;
    QVector<Aggregate> aggregates; // one per device
    quint64 revision{};
    qint64 skipped{};      // records without a usable candidate or seven offsets
    int fermatDisagree{};  // tuples whose computed count differs from the recorded prime_count
    bool opened{false}, caughtUp{false}, capped{false};
    QString error;
    // Network mode only: the chain's blocks, and the index of the device that stands for them (-1 = none).
    std::shared_ptr<const NetworkCorpus> network;
    int networkDevice{-1};
};

inline constexpr int MaxTuples = 400000;
const QVector<int>& lensPrimes();     // the primes up to 1021
int residueOffset(int primeIndex);    // start of prime i in Aggregate::residues
int residueTotal();
const int* patternOffsets(int pattern); // seven offsets
// Shared with the network reader: little-endian 64-bit limbs.
// Pattern 1 (0,2,8,12,14,18,20) is the mirror of pattern 0: its tuples are tallied as -(n+20) mod q, so that both
// patterns share one set of forbidden remainders (those of pattern 0).
inline int tallyResidue(int r, int q, int pattern) { return pattern == 1 ? (q - (r + 20) % q) % q : r; }
int limbBitLength(const std::vector<quint64>& n);
int limbResidue(const std::vector<quint64>& n, int q);
bool limbFermatBase2(const std::vector<quint64>& n); // 2^(n-1) = 1 (mod n)

class Reader final {
public:
    explicit Reader(QString indexPath);
    ~Reader();
    std::shared_ptr<const Corpus> snapshot() const;
    void setActive(bool active); // the lens is on screen: read promptly
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace riecoin_lens
