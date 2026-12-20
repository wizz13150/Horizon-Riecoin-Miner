#pragma once

#include <QString>
#include <QStringList>
#include "riecoin_vanity_cuda.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace riecoin::vanity {

// Both are native Riecoin Core descriptors and use mainnet ric1p/Bech32m.
// RawTr owns the output key directly; Tr applies the BIP341 no-script tweak.
enum class KeyType { RawTr, Tr };

struct Pattern {
    std::array<unsigned char, 32> mask{}, value{};
    std::array<int, 58> symbols{}; // after ric1p, including the six checksum symbols
    int constrainedBits{0};
    bool hasChecksum{false};
    QString prefix, suffix;

    // Rejects character, length, overlap, padding and affine checksum conflicts.
    // Prefix may include ric1p; suffix is the actual end of the address.
    static bool compile(const QString& prefix, const QString& suffix,
                        Pattern& out, QString& error);
    bool matches(const std::array<unsigned char, 32>& outputKey) const;
};

QString encodeAddress(const std::array<unsigned char, 32>& outputKey);
bool decodeAddress(const QString& address, std::array<unsigned char, 32>& outputKey);
QString descriptorChecksum(std::string_view descriptor);

class KeyMaterial final {
public:
    ~KeyMaterial();
    KeyMaterial(KeyMaterial&&) noexcept;
    KeyMaterial& operator=(KeyMaterial&&) noexcept;
    KeyMaterial(const KeyMaterial&) = delete;
    KeyMaterial& operator=(const KeyMaterial&) = delete;

    static std::unique_ptr<KeyMaterial> fromScalar(std::span<const unsigned char, 32>,
                                                  KeyType, QString& error);
    // Trust boundary for public-point accelerators. Reconstructs only in locked
    // CPU memory and independently verifies output, pattern and Schnorr ownership.
    static std::unique_ptr<KeyMaterial> fromCudaHit(std::span<const unsigned char,32> seed,
        uint64_t offset, const std::array<unsigned char,32>& reportedOutput,
        const Pattern&, QString& error);
    static std::unique_ptr<KeyMaterial> restoreBackup(const QString& path, QString& error);
    // Plaintext secret export is deliberately explicit. Refuses existing targets;
    // owner-only ACL/mode is applied at creation, before any secret bytes are written.
    bool exportBackup(const QString& newPath, QString& error) const;
    bool verifyOwnership() const;
    const QString& address() const;
    const QString& publicDescriptor() const;
    KeyType type() const;

private:
    struct Impl;
    explicit KeyMaterial(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> m;
};

struct Snapshot {
    bool running{false};
    bool found{false};
    bool cancelled{false};
    uint64_t tested{0};
    double elapsedSeconds{0};
    double addressesPerSecond{0};
    QString error; // fixed diagnostics only; never keys, descriptors or input files
    bool cuda{false};
    struct DeviceProgress { QString uuid; uint64_t tested{}; bool verified{}; };
    std::vector<DeviceProgress> devices;
};

// No Qt callbacks from workers, network, wallet, settings or logs. UI polls at
// 5 Hz. CPU cancellation: each candidate; CUDA: each finite 64-point/lane batch.
class Search final {
public:
    Search();
    ~Search();
    Search(const Search&) = delete;
    Search& operator=(const Search&) = delete;
    bool start(const QString& prefix, const QString& suffix, KeyType,
               unsigned threads, QString& error);
    // CUDA is explicitly rawtr only. UUIDs are stable inventory identities, never
    // device ordinals; each selected GPU gets independent OS-random locked seeds.
    bool startCuda(const QString& prefix, const QString& suffix,
                   const QStringList& uuids, QString& error);
    void cancel();
    Snapshot snapshot() const;
    std::unique_ptr<KeyMaterial> takeResult(); // only after running == false

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace riecoin::vanity
