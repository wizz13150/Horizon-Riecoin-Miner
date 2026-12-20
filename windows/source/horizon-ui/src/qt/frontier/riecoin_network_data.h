#pragma once
// Tab 04 · the Riecoin network as a second corpus of the lens ("my data + network").
//
// Every Riecoin block is a certified prime constellation: its header carries the
// offset, and the header hash fixes where the search window starts. The reader
// downloads the block headers from the Riecoin peer-to-peer network (the six
// fixed seed nodes of Riecoin Core, getheaders, 112 bytes per header), checks
// that each one chains to the previous, and recomputes the first member of each
// block's constellation exactly as Riecoin Core's CheckProofOfWork derives it
// (src/pow.cpp, src/primitives/block.cpp). A sample of the blocks is checked
// again here: all seven members of every 1000th block and of the newest blocks
// pass a base-2 Fermat test, or the network data is discarded.
//
// Nothing goes on the network until the user turns network mode on; the choice
// is kept in the network folder. Its files are disposable: headers.bin (the raw
// headers, about 300 MB for the whole chain) and lens-network.bin (the per-block
// facts already computed, up to a settled height).
#include "riecoin_lens_data.h"

#include <QString>
#include <QVector>

#include <memory>

namespace riecoin_lens {

inline constexpr qint32 SeptupletHeight = 1482768; // fork 2: prime septuplets, the two patterns of the lens

struct NetBlock {
    qint64 time{};          // header timestamp (seconds)
    qint32 height{};
    quint32 difficulty{};   // nBits: the difficulty in 1/256 bits
    quint16 bits{};         // bit length of the first member
    quint16 primorial{};    // primorial number the winner used
    quint16 window{};       // bits of the search window 2^window the consensus allows
    quint8 factorBits{};    // bit length of the primorial factor: how far the winner walked
    quint8 pattern{};       // 0 or 1, as patternOffsets()
};

struct NetworkCorpus {
    QVector<NetBlock> blocks;   // septuplet blocks, in height order
    Aggregate aggregate;        // first members: residues, bits, flips between consecutive blocks
    qint64 headers{};           // headers stored = chain height reached
    qint64 peerHeight{};        // height announced by the last peer
    qint64 sextuplets{};        // blocks before fork 2 (sextuplets): stored, not shown
    qint64 rejected{};          // headers the lens could not read as a constellation
    qint64 checked{}, failed{}; // base-2 Fermat checks of the seven members, on a sample
    bool enabled{}, syncing{}, computing{};
    double computed{};          // share of the stored headers already computed (0..1)
    QString state, error;
    quint64 revision{};
};

class NetworkReader final {
public:
    explicit NetworkReader(QString directory);
    ~NetworkReader();
    std::shared_ptr<const NetworkCorpus> snapshot() const;
    void setEnabled(bool on);   // kept on disk; off = no network traffic at all
    bool enabled() const;
    void setActive(bool active);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace riecoin_lens
