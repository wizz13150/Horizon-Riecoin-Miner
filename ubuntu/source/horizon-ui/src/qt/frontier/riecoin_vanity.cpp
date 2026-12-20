// Riecoin mainnet vanity keys. Descriptor checksum adapted from Core (MIT).
#include "riecoin_vanity.h"

#include <bech32.h>
#include <secp256k1.h>
#include <secp256k1_extrakeys.h>
#include <secp256k1_schnorrsig.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#endif

namespace riecoin::vanity {
namespace {
constexpr std::string_view ALPHABET = "qpzry9x8gf2tvdw0s3jn54khce6mua7l";
constexpr std::string_view HEADER = "HORIZON-RIECOIN-VANITY-1\nnetwork=ric-mainnet\n";
using Bytes = std::array<unsigned char, 32>;

void wipe(void* data, size_t size)
{
    volatile unsigned char* p = static_cast<volatile unsigned char*>(data);
    while (size--) *p++ = 0;
}

#ifdef _WIN32
// Windows caps locked pages at the process's minimum working set (about 200 KB by default).
// Many CPU workers plus the hit verification can reach it (seen 19 Dec 2026 with 12 workers):
// raise the minimum by 1 MiB and let the caller retry the lock once.
bool growLockQuota(size_t need)
{
    static std::mutex quota;
    std::lock_guard lock(quota);
    SIZE_T low = 0, high = 0;
    if (!GetProcessWorkingSetSize(GetCurrentProcess(), &low, &high)) return false;
    const SIZE_T extra = SIZE_T(1) << 20;
    return SetProcessWorkingSetSize(GetCurrentProcess(), low + extra + need, std::max(high, low + extra + need) + extra) != 0;
}
#endif

// Separate locked pages avoid overlapping stack-page lock/unlock lifetimes.
// Allocation/locking/entropy failures fail closed; there is no weak RNG fallback.
class LockedBytes {
public:
    explicit LockedBytes(size_t size) : n(size)
    {
#ifdef _WIN32
        p = static_cast<unsigned char*>(VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (p && !VirtualLock(p, n) && !(GetLastError() == ERROR_WORKING_SET_QUOTA && growLockQuota(n) && VirtualLock(p, n))) {
            VirtualFree(p, 0, MEM_RELEASE); p = nullptr;
        }
#else
        void* ptr = mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (ptr != MAP_FAILED) {
            p = static_cast<unsigned char*>(ptr);
            if (mlock(p, n) != 0) { munmap(p, n); p = nullptr; }
#ifdef MADV_DONTDUMP
            if (p) madvise(p, n, MADV_DONTDUMP);
#endif
        }
#endif
        if (!p) throw std::runtime_error("Secure memory allocation failed; close other searches and retry.");
    }
    ~LockedBytes()
    {
        if (!p) return;
        wipe(p, n);
#ifdef _WIN32
        VirtualUnlock(p, n);
        VirtualFree(p, 0, MEM_RELEASE);
#else
        munlock(p, n);
        munmap(p, n);
#endif
    }
    LockedBytes(const LockedBytes&) = delete;
    LockedBytes& operator=(const LockedBytes&) = delete;
    unsigned char* data() { return p; }
    const unsigned char* data() const { return p; }
    char* chars() { return reinterpret_cast<char*>(p); }
private:
    unsigned char* p{};
    size_t n;
};

void randomBytes(unsigned char* p, size_t n)
{
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, p, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("Operating-system entropy unavailable; search stopped.");
#else
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) throw std::runtime_error("Operating-system entropy unavailable; search stopped.");
    size_t done = 0;
    while (done < n) {
        const ssize_t got = read(fd, p + done, n - done);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) { close(fd); throw std::runtime_error("Operating-system entropy unavailable; search stopped."); }
        done += static_cast<size_t>(got);
    }
    close(fd);
#endif
}

class Context {
public:
    Context() : p(secp256k1_context_create(SECP256K1_CONTEXT_NONE))
    {
        try {
            LockedBytes seed(32);
            randomBytes(seed.data(), 32);
            if (!secp256k1_context_randomize(p, seed.data())) throw std::runtime_error("Curve context initialization failed.");
        } catch (...) { secp256k1_context_destroy(p); throw; }
    }
    ~Context() { secp256k1_context_destroy(p); }
    secp256k1_context* p;
};

QByteArray tapTweak(const Bytes& internal)
{
    static const QByteArray tag = QCryptographicHash::hash(QByteArrayLiteral("TapTweak"), QCryptographicHash::Sha256);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(tag);
    hash.addData(tag);
    hash.addData(QByteArrayView(reinterpret_cast<const char*>(internal.data()), internal.size()));
    return hash.result();
}

// keypair and its secret scalar live in the caller's locked scratch page.
bool derive(const Context& ctx, const unsigned char* secret, KeyType type,
            secp256k1_keypair* pair, Bytes& internal, Bytes& output)
{
    if (!secp256k1_keypair_create(ctx.p, pair, secret)) return false;
    secp256k1_xonly_pubkey x;
    if (!secp256k1_keypair_xonly_pub(ctx.p, &x, nullptr, pair) ||
        !secp256k1_xonly_pubkey_serialize(ctx.p, internal.data(), &x)) return false;
    if (type == KeyType::Tr) {
        const auto tweak = tapTweak(internal);
        if (!secp256k1_keypair_xonly_tweak_add(ctx.p, pair,
                reinterpret_cast<const unsigned char*>(tweak.constData())) ||
            !secp256k1_keypair_xonly_pub(ctx.p, &x, nullptr, pair)) return false;
    }
    return secp256k1_xonly_pubkey_serialize(ctx.p, output.data(), &x) == 1;
}

uint32_t polymod(uint32_t c, unsigned value)
{
    constexpr uint32_t generator[]{0x3b6a57b2, 0x26508e6d, 0x1ea119fa, 0x3d4233dd, 0x2a1462b3};
    const auto top = c >> 25;
    c = ((c & 0x1ffffff) << 5) ^ value;
    for (int i = 0; i < 5; ++i) c ^= (0U - ((top >> i) & 1U)) & generator[i];
    return c;
}

std::array<unsigned char, 58> body(const Bytes& key)
{
    std::array<unsigned char, 58> result{};
    uint32_t c = 1;
    // HRP expansion for ric, followed by witness version 1.
    for (unsigned n : {3, 3, 3, 0, 18, 9, 3, 1}) c = polymod(c, n);
    uint32_t acc = 0;
    int bits = 0, pos = 0;
    for (auto byte : key) {
        acc = (acc << 8) | byte;
        bits += 8;
        while (bits >= 5) { bits -= 5; result[pos++] = (acc >> bits) & 31; }
    }
    result[pos++] = (acc << (5 - bits)) & 31;
    for (int i = 0; i < 52; ++i) c = polymod(c, result[i]);
    for (int i = 0; i < 6; ++i) c = polymod(c, 0);
    c ^= 0x2bc830a3;
    for (int i = 0; i < 6; ++i) result[52 + i] = (c >> (5 * (5 - i))) & 31;
    return result;
}

QString publicDescriptor(KeyType type, const Bytes& internal)
{
    const QByteArray bytes = QByteArray::fromRawData(reinterpret_cast<const char*>(internal.data()), 32);
    const QByteArray desc = (type == KeyType::Tr ? "tr(" : "rawtr(") + bytes.toHex() + ")";
    return QString::fromLatin1(desc) + QLatin1Char('#') + descriptorChecksum(std::string_view(desc.constData(), desc.size()));
}

QString failureText(const std::exception& e)
{
    if (const auto* driver=dynamic_cast<const gpu::DriverError*>(&e))
        return QStringLiteral("CUDA operation failed (driver status %1); no result was released.").arg(driver->code);
    // Only our fixed diagnostic exceptions cross this boundary. Never include
    // exception text from parsers, filenames, file data or a library dependency.
    const std::string_view text(e.what());
    for (const char* safe : {"Secure memory allocation failed; close other searches and retry.",
                             "Operating-system entropy unavailable; search stopped.",
                             "Curve context initialization failed.",
                             "CUDA operation failed; no result was released.",
                             "Selected CUDA device is no longer available.",
                             "CUDA public-vector verification failed; search disabled.",
                             "CUDA hit failed independent CPU verification; no result was released."}) {
        if (text == safe) return QString::fromLatin1(safe);
    }
    return QStringLiteral("Secure operation failed; no result was released.");
}

bool writePrivateFile(const QString& path, const char* data, size_t size)
{
#ifdef _WIN32
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    DWORD needed{};
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    std::vector<unsigned char> user(needed);
    const bool got = GetTokenInformation(token, TokenUser, user.data(), needed, &needed);
    CloseHandle(token);
    if (!got) return false;
    LPWSTR sid{};
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &sid)) return false;
    const std::wstring sddl = std::wstring(L"D:P(A;;FA;;;SY)(A;;FA;;;") + sid + L")";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR sd{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), sd, FALSE};
    std::array<unsigned char, 16> nonce{};
    randomBytes(nonce.data(), nonce.size());
    const QString temporary = path + QStringLiteral(".writing-") +
        QString::fromLatin1(QByteArray::fromRawData(reinterpret_cast<const char*>(nonce.data()), nonce.size()).toHex());
    HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(temporary.utf16()), GENERIC_WRITE, 0, &sa,
                               CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    LocalFree(sd);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written{};
    const bool ok = WriteFile(file, data, static_cast<DWORD>(size), &written, nullptr) && written == size && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(reinterpret_cast<LPCWSTR>(temporary.utf16()),
                         reinterpret_cast<LPCWSTR>(path.utf16()), MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(reinterpret_cast<LPCWSTR>(temporary.utf16())); // only our newly created temporary
    return false;
#else
    const auto name = QFile::encodeName(path);
    int fd = open(name.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < size) {
        ssize_t n = write(fd, data + done, size - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += static_cast<size_t>(n);
    }
    bool ok = done == size && fsync(fd) == 0;
    close(fd);
    if (!ok) unlink(name.constData()); // only the new O_EXCL file
    return ok;
#endif
}
} // namespace

QString encodeAddress(const Bytes& key)
{
    const auto symbols = body(key);
    std::array<char, 63> text{};
    std::memcpy(text.data(), "ric1p", 5);
    for (int i = 0; i < 58; ++i) text[5 + i] = ALPHABET[symbols[i]];
    return QString::fromLatin1(text.data(), text.size());
}

bool decodeAddress(const QString& text, Bytes& output)
{
    if (text.size() != 63 || text.toLower() != text) return false;
    const auto decoded = bech32::Decode(text.toStdString());
    if (decoded.encoding != bech32::Encoding::BECH32M || decoded.hrp != "ric" ||
        decoded.data.size() != 53 || decoded.data[0] != 1 || (decoded.data[52] & 15)) return false;
    uint32_t acc = 0;
    int bits = 0, pos = 0;
    for (size_t i = 1; i < decoded.data.size(); ++i) {
        acc = (acc << 5) | decoded.data[i];
        bits += 5;
        if (bits >= 8) { bits -= 8; output[pos++] = (acc >> bits) & 255; }
    }
    secp256k1_xonly_pubkey pub;
    return pos == 32 && secp256k1_xonly_pubkey_parse(secp256k1_context_static, &pub, output.data()) == 1;
}

QString descriptorChecksum(std::string_view desc)
{
    constexpr std::string_view chars = "0123456789()[],'/*abcdefgh@:$%{}IJKLMNOPQRSTUVWXYZ&+-.;<=>?!^_|~ijklmnopqrstuvwxyzABCDEFGH`#\"\\ ";
    const auto step = [](uint64_t c, int v) {
        constexpr uint64_t g[]{0xf5dee51989ULL, 0xa9fdca3312ULL, 0x1bab10e32dULL, 0x3706b1677aULL, 0x644d626ffdULL};
        uint64_t top = c >> 35;
        c = ((c & 0x7ffffffffULL) << 5) ^ v;
        for (int i = 0; i < 5; ++i) if ((top >> i) & 1) c ^= g[i];
        return c;
    };
    uint64_t c = 1;
    int cls = 0, count = 0;
    for (char ch : desc) {
        const auto pos = chars.find(ch);
        if (pos == std::string_view::npos) return {};
        c = step(c, pos & 31);
        cls = cls * 3 + (pos >> 5);
        if (++count == 3) { c = step(c, cls); cls = count = 0; }
    }
    if (count) c = step(c, cls);
    for (int i = 0; i < 8; ++i) c = step(c, 0);
    c ^= 1;
    std::array<char, 8> check{};
    for (int i = 0; i < 8; ++i) check[i] = ALPHABET[(c >> (5 * (7 - i))) & 31];
    return QString::fromLatin1(check.data(), check.size());
}

bool Pattern::compile(const QString& prefixInput, const QString& suffixInput, Pattern& out, QString& error)
{
    Pattern p;
    p.symbols.fill(-1);
    p.prefix = prefixInput;
    p.suffix = suffixInput;
    if (p.prefix.startsWith(QStringLiteral("ric1p"))) p.prefix.remove(0, 5);
    const auto reject = [&](const char* msg) { error = QString::fromLatin1(msg); return false; };
    if (p.prefix.size() > 58 || p.suffix.size() > 58) return reject("At most 58 characters after ric1p (including checksum).");
    for (const QString* part : {&p.prefix, &p.suffix}) {
        for (QChar ch : *part) {
            if (ch.unicode() > 127 || ALPHABET.find(ch.toLatin1()) == std::string_view::npos)
                return reject("Use lowercase Bech32 characters only: qpzry9x8gf2tvdw0s3jn54khce6mua7l. No b, i, o or 1.");
        }
    }
    for (int i = 0; i < p.prefix.size(); ++i) p.symbols[i] = ALPHABET.find(p.prefix[i].toLatin1());
    for (int i = 0; i < p.suffix.size(); ++i) {
        const int at = 58 - p.suffix.size() + i, value = ALPHABET.find(p.suffix[i].toLatin1());
        if (p.symbols[at] >= 0 && p.symbols[at] != value) return reject("Prefix and suffix overlap with different characters.");
        p.symbols[at] = value;
    }
    if (p.symbols[51] >= 0 && (p.symbols[51] & 15)) return reject("The last payload character (before six checksum characters) must be q or s.");
    for (int bit = 0; bit < 256; ++bit) {
        const int symbol = p.symbols[bit / 5];
        if (symbol < 0) continue;
        const unsigned char mask = 1 << (7 - bit % 8);
        p.mask[bit / 8] |= mask;
        if ((symbol >> (4 - bit % 5)) & 1) p.value[bit / 8] |= mask;
    }
    for (int i = 52; i < 58; ++i) p.hasChecksum |= p.symbols[i] >= 0;

    // Treat Bech32m as an affine binary code. Gaussian elimination proves
    // consistency of arbitrary prefix/suffix constraints, even across checksum.
    static const auto zero = body(Bytes{});
    static const auto columns = [] {
        std::array<std::array<unsigned char, 58>, 256> value{};
        for (int bit = 0; bit < 256; ++bit) {
            Bytes unit{};
            unit[bit / 8] = 1 << (7 - bit % 8);
            value[bit] = body(unit);
        }
        return value;
    }();
    struct Equation { std::array<uint64_t, 4> bits{}; bool rhs{}; };
    std::array<Equation, 256> basis{};
    std::array<bool, 256> occupied{};
    for (int symbol = 0; symbol < 58; ++symbol) {
        if (p.symbols[symbol] < 0) continue;
        for (int sbit = 0; sbit < 5; ++sbit) {
            Equation row;
            row.rhs = ((p.symbols[symbol] ^ zero[symbol]) >> sbit) & 1;
            for (int bit = 0; bit < 256; ++bit)
                if (((columns[bit][symbol] ^ zero[symbol]) >> sbit) & 1) row.bits[bit / 64] |= uint64_t(1) << (bit % 64);
            bool inserted = false;
            for (int bit = 0; bit < 256; ++bit) {
                if (!((row.bits[bit / 64] >> (bit % 64)) & 1)) continue;
                if (!occupied[bit]) { basis[bit] = row; occupied[bit] = true; ++p.constrainedBits; inserted = true; break; }
                for (int w = 0; w < 4; ++w) row.bits[w] ^= basis[bit].bits[w];
                row.rhs ^= basis[bit].rhs;
            }
            if (!inserted && row.rhs) return reject("Impossible Bech32m checksum/padding combination.");
        }
    }
    if (p.constrainedBits == 256) {
        std::array<uint64_t, 4> solution{};
        for (int bit = 255; bit >= 0; --bit) {
            bool value = basis[bit].rhs;
            for (int w = 0; w < 4; ++w) value ^= std::popcount(solution[w] & basis[bit].bits[w]) & 1;
            if (value) solution[bit / 64] |= uint64_t(1) << (bit % 64);
        }
        p.mask.fill(255); p.value.fill(0);
        for (int bit = 0; bit < 256; ++bit)
            if ((solution[bit / 64] >> (bit % 64)) & 1) p.value[bit / 8] |= 1 << (7 - bit % 8);
        secp256k1_xonly_pubkey pub;
        if (!secp256k1_xonly_pubkey_parse(secp256k1_context_static, &pub, p.value.data()))
            return reject("The requested payload is not a valid secp256k1 output key.");
    }
    out = p;
    error.clear();
    return true;
}

bool Pattern::matches(const Bytes& key) const
{
    for (size_t i = 0; i < key.size(); ++i) if ((key[i] & mask[i]) != value[i]) return false;
    if (!hasChecksum) return true; // no base32 string or checksum on the hot reject path
    const auto encoded = body(key);
    for (int i = 52; i < 58; ++i) if (symbols[i] >= 0 && symbols[i] != encoded[i]) return false;
    return true;
}

struct KeyMaterial::Impl {
    LockedBytes secret{32};
    KeyType type{KeyType::RawTr};
    Bytes internal{}, output{};
    QString address, descriptor;
};

KeyMaterial::KeyMaterial(std::unique_ptr<Impl> impl) : m(std::move(impl)) {}
KeyMaterial::~KeyMaterial() = default;
KeyMaterial::KeyMaterial(KeyMaterial&&) noexcept = default;
KeyMaterial& KeyMaterial::operator=(KeyMaterial&&) noexcept = default;
const QString& KeyMaterial::address() const { return m->address; }
const QString& KeyMaterial::publicDescriptor() const { return m->descriptor; }
KeyType KeyMaterial::type() const { return m->type; }

std::unique_ptr<KeyMaterial> KeyMaterial::fromScalar(std::span<const unsigned char, 32> secret, KeyType type, QString& error)
{
    error.clear();
    try {
        Context ctx;
        auto impl = std::make_unique<Impl>();
        LockedBytes scratch(sizeof(secp256k1_keypair));
        if (!derive(ctx, secret.data(), type, reinterpret_cast<secp256k1_keypair*>(scratch.data()), impl->internal, impl->output)) {
            error = QStringLiteral("Invalid private scalar or Taproot tweak; no key was imported.");
            return {};
        }
        std::memcpy(impl->secret.data(), secret.data(), 32);
        impl->type = type;
        impl->address = encodeAddress(impl->output);
        impl->descriptor = vanity::publicDescriptor(type, impl->internal);
        auto key = std::unique_ptr<KeyMaterial>(new KeyMaterial(std::move(impl)));
        if (!key->verifyOwnership()) { error = QStringLiteral("Independent ownership verification failed."); return {}; }
        return key;
    } catch (const std::exception& e) { error = failureText(e); return {}; }
}

bool KeyMaterial::verifyOwnership() const
{
    try {
        Context ctx;
        LockedBytes scratch(sizeof(secp256k1_keypair) + 64);
        auto* pair = reinterpret_cast<secp256k1_keypair*>(scratch.data());
        Bytes internal{}, output{}, decoded{};
        if (!derive(ctx, m->secret.data(), m->type, pair, internal, output) || output != m->output ||
            !decodeAddress(m->address, decoded) || decoded != output ||
            m->descriptor != vanity::publicDescriptor(m->type, internal)) return false;
        // A fresh challenge and auxiliary randomness. Signature is discarded;
        // only a verified owning key can be exported or released as a result.
        auto* random = scratch.data() + sizeof(secp256k1_keypair);
        randomBytes(random, 64);
        std::array<unsigned char, 64> sig{};
        secp256k1_xonly_pubkey pub;
        return secp256k1_xonly_pubkey_parse(ctx.p, &pub, output.data()) &&
               secp256k1_schnorrsig_sign32(ctx.p, sig.data(), random, pair, random + 32) &&
               secp256k1_schnorrsig_verify(ctx.p, sig.data(), random, 32, &pub);
    } catch (...) { return false; }
}

bool KeyMaterial::exportBackup(const QString& path, QString& error) const
{
    error.clear();
    if (path.isEmpty() || QFileInfo::exists(path)) { error = QStringLiteral("Choose a new file; existing files are never overwritten."); return false; }
    if (!verifyOwnership()) { error = QStringLiteral("Ownership verification failed; export refused."); return false; }
    try {
        LockedBytes buffer(2048);
        size_t used = 0;
        const auto append = [&](std::string_view s) { std::memcpy(buffer.data() + used, s.data(), s.size()); used += s.size(); };
        append(HEADER);
        append("address="); append(m->address.toStdString()); append("\ndescriptor=");
        size_t descStart = used;
        append(m->type == KeyType::Tr ? "tr(prv" : "rawtr(prv");
        constexpr char hex[] = "0123456789abcdef";
        for (int i = 0; i < 32; ++i) { buffer.data()[used++] = hex[m->secret.data()[i] >> 4]; buffer.data()[used++] = hex[m->secret.data()[i] & 15]; }
        append(")");
        const auto check = descriptorChecksum(std::string_view(buffer.chars() + descStart, used - descStart)).toLatin1();
        append("#"); append(std::string_view(check.constData(), check.size()));
        append("\n\nPRIVATE KEY BACKUP - PLAINTEXT - KEEP OFFLINE\n"
               "Riecoin Core descriptor wallet: importdescriptors with the exact descriptor above,\n"
               "timestamp: 0, active: false. Preserve rawtr vs tr exactly; they produce different addresses.\n"
               "Example shape: importdescriptors [{\"desc\":\"<descriptor above>\",\"timestamp\":0,\"active\":false}]\n"
               "Verify the address and wallet backup before depositing funds. This file is not a mnemonic.\n");
        if (!writePrivateFile(QFileInfo(path).absoluteFilePath(), buffer.chars(), used)) {
            error = QStringLiteral("Private backup could not be committed with owner-only access; no existing file was changed."); return false;
        }
        return true;
    } catch (const std::exception& e) { error = failureText(e); return false; }
}

std::unique_ptr<KeyMaterial> KeyMaterial::restoreBackup(const QString& path, QString& error)
{
    error.clear();
    const auto invalid = [&]() -> std::unique_ptr<KeyMaterial> { error = QStringLiteral("Invalid or mismatched Riecoin backup. No key was imported."); return {}; };
    try {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered) || file.size() < 150 || file.size() > 2048) return invalid();
        LockedBytes buffer(2049), scalar(32);
        const auto n = file.read(buffer.chars(), 2048);
        if (n != file.size()) return invalid();
        const std::string_view data(buffer.chars(), static_cast<size_t>(n));
        if (!data.starts_with(HEADER)) return invalid();
        size_t pos = HEADER.size();
        if (data.substr(pos, 8) != "address=") return invalid();
        pos += 8;
        const auto address = data.substr(pos, 63);
        pos += 63;
        if (data.substr(pos, 12) != "\ndescriptor=") return invalid();
        pos += 12;
        const auto end = data.find('\n', pos);
        if (end == std::string_view::npos) return invalid();
        const auto desc = data.substr(pos, end - pos);
        KeyType type;
        size_t hexStart;
        if (desc.starts_with("rawtr(prv")) { type = KeyType::RawTr; hexStart = 9; }
        else if (desc.starts_with("tr(prv")) { type = KeyType::Tr; hexStart = 6; }
        else return invalid();
        if (desc.size() != hexStart + 64 + 10 || desc.substr(hexStart + 64, 2) != ")#") return invalid();
        const auto check = descriptorChecksum(desc.substr(0, desc.size() - 9)).toLatin1();
        if (std::string_view(check.constData(), check.size()) != desc.substr(desc.size() - 8)) return invalid();
        constexpr std::string_view hex = "0123456789abcdef";
        for (size_t i = 0; i < 32; ++i) {
            const auto high = hex.find(desc[hexStart + i * 2]), low = hex.find(desc[hexStart + i * 2 + 1]);
            if (high == std::string_view::npos || low == std::string_view::npos) return invalid();
            scalar.data()[i] = (high << 4) | low;
        }
        auto key = fromScalar(std::span<const unsigned char, 32>(scalar.data(), 32), type, error);
        if (!key || key->address() != QString::fromLatin1(address.data(), address.size())) return invalid();
        return key;
    } catch (const std::exception& e) { error = failureText(e); return {}; }
}

struct Search::Impl {
    mutable std::mutex mutex;
    std::vector<std::thread> workers;
    std::unique_ptr<Context> context;
    std::unique_ptr<KeyMaterial> result;
    std::atomic<bool> stop{false}, found{false};
    std::atomic<unsigned> active{0};
    std::atomic<uint64_t> tested{0};
    std::chrono::steady_clock::time_point started{}, ended{};
    QString error;
    bool hasStarted{false};
    bool cuda{false};
    struct Meter { QString uuid; std::atomic<uint64_t> tested{0}; std::atomic<bool> verified{false}; };
    std::vector<std::unique_ptr<Meter>> meters;
    std::atomic<unsigned> verified{0};
    void join() { for (auto& t : workers) if (t.joinable()) t.join(); workers.clear(); }
};

Search::Search() : m(std::make_unique<Impl>()) {}
Search::~Search() { cancel(); m->join(); }

bool Search::start(const QString& prefix, const QString& suffix, KeyType type, unsigned threads, QString& error)
{
    if (m->active.load() != 0) { error = QStringLiteral("A search is already running."); return false; }
    Pattern pattern;
    if (!Pattern::compile(prefix, suffix, pattern, error)) return false;
    if (threads < 1 || threads > 32) { error = QStringLiteral("Choose between 1 and 32 CPU workers."); return false; }
    m->join();
    m->result.reset();
    m->found = false; m->stop = false; m->tested = 0; m->error.clear();
    m->hasStarted = false;
    m->cuda = false; m->meters.clear(); m->verified = 0;
    m->started = std::chrono::steady_clock::now(); // includes context setup and worker launch
    try { m->context = std::make_unique<Context>(); }
    catch (const std::exception& e) { error = failureText(e); return false; }
    m->hasStarted = true;
    m->active = threads; // reserve all workers before any can finish
    unsigned launched = 0;
    try {
        for (; launched < threads; ++launched) m->workers.emplace_back([this, pattern, type] {
            uint64_t pending = 0;
            try {
                constexpr size_t batch = 128;
                LockedBytes randomness(batch * 32), scratch(sizeof(secp256k1_keypair));
                auto* pair = reinterpret_cast<secp256k1_keypair*>(scratch.data());
                while (!m->stop.load(std::memory_order_relaxed)) {
                    randomBytes(randomness.data(), batch * 32);
                    for (size_t i = 0; i < batch && !m->stop.load(std::memory_order_relaxed); ++i) {
                        Bytes internal{}, output{};
                        const auto* scalar = randomness.data() + i * 32;
                        if (!derive(*m->context, scalar, type, pair, internal, output)) continue;
                        ++pending;
                        if (pattern.matches(output)) {
                            // Re-derive, decode with Core and prove a Schnorr signature
                            // before publishing. A failed verifier never becomes a hit.
                            QString failure;
                            auto key = KeyMaterial::fromScalar(std::span<const unsigned char, 32>(scalar, 32), type, failure);
                            if (!key) throw std::runtime_error(failure.isEmpty() ? std::string("hit verification") : failure.toStdString());
                            if (key->address() != encodeAddress(output)) throw std::runtime_error("hit verification");
                            std::lock_guard lock(m->mutex);
                            if (!m->result) { m->result = std::move(key); m->found = true; m->stop = true; }
                            break;
                        }
                        if (pending == 64) { m->tested.fetch_add(pending, std::memory_order_relaxed); pending = 0; }
                    }
                }
            } catch (const std::exception& e) {
                std::lock_guard lock(m->mutex);
                m->error = failureText(e);
                m->stop = true;
            }
            m->tested.fetch_add(pending, std::memory_order_relaxed);
            std::lock_guard lock(m->mutex);
            if (m->active.fetch_sub(1) == 1) m->ended = std::chrono::steady_clock::now();
        });
    } catch (...) {
        m->stop = true;
        { std::lock_guard lock(m->mutex); if (m->active.fetch_sub(threads - launched) == threads - launched) m->ended = std::chrono::steady_clock::now(); }
        m->join();
        error = QStringLiteral("Could not start CPU workers; no search is running.");
        return false;
    }
    return true;
}

namespace {
gpu::Point publicPoint(const Context& ctx, const unsigned char* scalar)
{
    secp256k1_pubkey pub;
    if (!secp256k1_ec_pubkey_create(ctx.p,&pub,scalar)) return {};
    unsigned char bytes[65]{}; size_t length = sizeof(bytes);
    if (!secp256k1_ec_pubkey_serialize(ctx.p,bytes,&length,&pub,SECP256K1_EC_UNCOMPRESSED))
        throw std::runtime_error("public point serialization");
    return {gpu::fromBytes(bytes+1),gpu::fromBytes(bytes+33),0};
}
gpu::Filter gpuFilter(const Pattern& p)
{
    gpu::Filter f;
    std::copy(p.mask.begin(),p.mask.end(),f.mask); std::copy(p.value.begin(),p.value.end(),f.value);
    std::copy(p.symbols.begin(),p.symbols.end(),f.symbols); f.checksum = p.hasChecksum;
    return f;
}
Bytes offsetBytes(uint64_t offset)
{
    Bytes r{}; for (int i = 31; i >= 24; --i) { r[i] = offset & 255; offset >>= 8; } return r;
}
void verifyCudaDevice(gpu::Session& session, const Context& ctx, const gpu::Point* increments)
{
    // Deliberately PUBLIC, fixed test scalars. None can ever become user keys.
    // Cover equal-x addition, infinity, group-order wrap and high-limb carries.
    std::array<Bytes,8> scalars{};
    scalars[0][31]=1; scalars[1][31]=63; scalars[2][31]=64;
    scalars[3].fill(0x55); scalars[4].fill(0x80); scalars[5].fill(0xa5);
    const auto order = QByteArray::fromHex("fffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364141");
    std::copy_n(reinterpret_cast<const unsigned char*>(order.constData()),32,scalars[6].begin());
    scalars[7]=scalars[6]; scalars[6][31]-=64; --scalars[7][31];
    std::vector<gpu::Point> points;
    for (const auto& scalar : scalars) points.push_back(publicPoint(ctx,scalar.data()));
    Bytes target{}; gpu::toBytes(increments[17].x,target.data());
    Pattern pattern; QString error;
    if (!Pattern::compile(encodeAddress(target),{},pattern,error)) throw std::runtime_error("public filter");
    session.initialize(points,increments,gpuFilter(pattern));
    for (unsigned round=0;round<2;++round) {
    std::vector<unsigned char> oracle; const auto hit = session.run(round*gpu::Batch,&oracle);
    uint64_t expectedCount=0;
    bool expectedHit=false;
    for (size_t t=0;t<scalars.size();++t) for (int i=0;i<gpu::Batch;++i) {
        Bytes scalar=scalars[t]; const auto delta=offsetBytes(round*gpu::Batch+i+1);
        const bool valid=secp256k1_ec_seckey_tweak_add(ctx.p,scalar.data(),delta.data());
        const auto* observed=oracle.data()+(t*gpu::Batch+i)*33;
        if (observed[0]!=unsigned(valid)) throw std::runtime_error("CUDA public-vector verification failed; search disabled.");
        if (!valid) continue;
        ++expectedCount; Bytes x{}; gpu::toBytes(publicPoint(ctx,scalar.data()).x,x.data());
        if (std::memcmp(observed+1,x.data(),32)) throw std::runtime_error("CUDA public-vector verification failed; search disabled.");
        if (hit.found && hit.thread==t && hit.offset==round*gpu::Batch+unsigned(i+1) && pattern.matches(x) &&
            std::memcmp(hit.x,x.data(),32)==0) expectedHit=true;
    }
    if (hit.tested!=expectedCount || !expectedHit)
        throw std::runtime_error("CUDA public-vector verification failed; search disabled.");
    }
}
}

std::unique_ptr<KeyMaterial> KeyMaterial::fromCudaHit(std::span<const unsigned char,32> seed,
    uint64_t offset, const Bytes& reported, const Pattern& pattern, QString& error)
{
    const auto reject=[&]() -> std::unique_ptr<KeyMaterial> {
        error=QStringLiteral("CUDA hit failed independent CPU verification; no result was released.");return {};
    };
    if(!offset || offset>(uint64_t(1)<<32))return reject();
    try {
        Context ctx; LockedBytes scalar(32);
        std::memcpy(scalar.data(),seed.data(),32);
        if(!secp256k1_ec_seckey_verify(ctx.p,scalar.data()))return reject();
        const auto delta=offsetBytes(offset);
        if(!secp256k1_ec_seckey_tweak_add(ctx.p,scalar.data(),delta.data()))return reject();
        QString failure;
        auto key=fromScalar(std::span<const unsigned char,32>(scalar.data(),32),KeyType::RawTr,failure);
        Bytes actual{};
        if(!key || !decodeAddress(key->address(),actual) || actual!=reported || !pattern.matches(actual))return reject();
        error.clear();return key;
    } catch (const std::exception& e) { error=failureText(e);return {}; }
}

bool Search::startCuda(const QString& prefix, const QString& suffix, const QStringList& uuids, QString& error)
{
    if (m->active.load()) { error=QStringLiteral("A search is already running."); return false; }
    Pattern pattern;
    if (!Pattern::compile(prefix,suffix,pattern,error)) return false;
    const QRegularExpression uuidPattern(QStringLiteral("^GPU-[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    QSet<QString> seen;
    for (const auto& uuid : uuids) {
        if (!uuidPattern.match(uuid).hasMatch() || seen.contains(uuid.toLower())) {
            error=QStringLiteral("Select distinct, valid CUDA device UUIDs."); return false;
        }
        seen.insert(uuid.toLower());
    }
    if (uuids.empty() || uuids.size()>256) { error=QStringLiteral("Select one or more detected CUDA GPUs."); return false; }
    if (!cudaKernelEmbedded()) { error=QStringLiteral("This build has no CUDA vanity kernel. CPU mode remains available."); return false; }
    m->join(); m->result.reset(); m->meters.clear();
    m->found=false; m->stop=false; m->tested=0; m->verified=0; m->error.clear();
    m->cuda=true; m->hasStarted=false; m->started=std::chrono::steady_clock::now();
    try {
        m->context=std::make_unique<Context>();
        for (const auto& uuid : uuids) { auto meter=std::make_unique<Impl::Meter>(); meter->uuid=uuid; m->meters.push_back(std::move(meter)); }
    } catch (const std::exception& e) { error=failureText(e); return false; }
    const unsigned count=unsigned(uuids.size());
    m->hasStarted=true; m->active=count;
    unsigned launched=0;
    try {
        for (;launched<count;++launched) m->workers.emplace_back([this,pattern,id=launched,count] {
            try {
                const auto work=[&] {
                    if (m->stop) return;
                    gpu::Session session(m->meters[id]->uuid);
                    std::array<gpu::Point,gpu::Batch> increments{};
                    for (int i=0;i<gpu::Batch;++i) { const auto scalar=offsetBytes(i+1); increments[i]=publicPoint(*m->context,scalar.data()); }
                    verifyCudaDevice(session,*m->context,increments.data());
                    m->meters[id]->verified=true; m->verified.fetch_add(1);
                    // All selected devices must pass before any user search begins.
                    while (!m->stop && m->verified.load()!=count) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    LockedBytes seeds(gpu::Threads*32);
                    std::vector<gpu::Point> points(gpu::Threads);
                    while (!m->stop) {
                        randomBytes(seeds.data(),gpu::Threads*32);
                        for (unsigned t=0;t<gpu::Threads;++t) {
                            if (m->stop) return;
                            auto* scalar=seeds.data()+t*32;
                            while (!secp256k1_ec_seckey_verify(m->context->p,scalar)) randomBytes(scalar,32);
                            points[t]=publicPoint(*m->context,scalar);
                        }
                        session.initialize(points,increments.data(),gpuFilter(pattern));
                        // Finite 32-bit walk per fresh 256-bit seed; never reuse a
                        // seed across searches/devices or expose it to CUDA.
                        for (uint64_t base=0;base<(uint64_t(1)<<32) && !m->stop;base+=gpu::Batch) {
                            const auto hit=session.run(base);
                            m->tested.fetch_add(hit.tested); m->meters[id]->tested.fetch_add(hit.tested);
                            if (!hit.found || m->stop) continue;
                            Bytes reported{};std::copy_n(hit.x,32,reported.begin());QString failure;
                            auto key=KeyMaterial::fromCudaHit(std::span<const unsigned char,32>(seeds.data()+hit.thread*32,32),
                                hit.offset,reported,pattern,failure);
                            if (!key)
                                throw std::runtime_error("CUDA hit failed independent CPU verification; no result was released.");
                            std::lock_guard lock(m->mutex);
                            if (!m->stop && !m->result) { m->result=std::move(key); m->found=true; m->stop=true; }
                        }
                    }
                };
                work();
            } catch (const std::exception& e) {
                std::lock_guard lock(m->mutex); m->error=failureText(e); m->stop=true; m->result.reset(); m->found=false;
            }
            std::lock_guard lock(m->mutex);
            if (m->active.fetch_sub(1)==1) m->ended=std::chrono::steady_clock::now();
        });
    } catch (...) {
        m->stop=true;
        { std::lock_guard lock(m->mutex); if (m->active.fetch_sub(count-launched)==count-launched) m->ended=std::chrono::steady_clock::now(); }
        m->join(); error=QStringLiteral("Could not start CUDA workers; no search is running."); return false;
    }
    error.clear(); return true;
}

void Search::cancel() { m->stop = true; }
Snapshot Search::snapshot() const
{
    std::lock_guard lock(m->mutex);
    Snapshot s;
    s.running = m->active.load() != 0;
    s.found = m->found;
    s.cancelled = m->hasStarted && !s.running && m->stop && !s.found;
    s.tested = m->tested;
    s.error = m->error;
    s.cuda = m->cuda;
    for (const auto& meter : m->meters) s.devices.push_back({meter->uuid,meter->tested.load(),meter->verified.load()});
    if (m->hasStarted) s.elapsedSeconds = std::chrono::duration<double>((s.running ? std::chrono::steady_clock::now() : m->ended) - m->started).count();
    if (s.elapsedSeconds > 0) s.addressesPerSecond = s.tested / s.elapsedSeconds;
    return s;
}
std::unique_ptr<KeyMaterial> Search::takeResult()
{
    if (m->active.load()) return {};
    m->join();
    std::lock_guard lock(m->mutex);
    return std::move(m->result);
}
} // namespace riecoin::vanity
