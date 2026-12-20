#pragma once

// Public-point arithmetic only. No private scalar or entropy enters this layer.
// The same implementation is compiled as host code for independent oracle tests
// and as CUDA device code. All field values are canonical modulo 2^256-2^32-977.
#ifdef __CUDACC__
#define RV_HD __host__ __device__ __forceinline__
#else
#define RV_HD inline
#endif

namespace riecoin::vanity::gpu {
using U32 = unsigned int;
using U64 = unsigned long long;
static_assert(sizeof(U32) == 4 && sizeof(U64) == 8);
constexpr int Batch = 64;
constexpr unsigned Threads = 1024;
struct Field { U32 v[8]{}; };
struct Point { Field x{}, y{}; U32 infinity{1}; };
struct Filter { unsigned char mask[32]{}, value[32]{}; int symbols[58]{}; U32 checksum{}; };
struct Hit { U32 found{}, thread{}; U64 offset{}, tested{}; unsigned char x[32]{}; };
static_assert(sizeof(Point) == 68 && sizeof(Hit) == 56 && sizeof(Filter) == 300);

RV_HD Field one() { Field r{}; r.v[0] = 1; return r; }
RV_HD bool equal(const Field& a, const Field& b)
{ U32 d = 0; for (int i = 0; i < 8; ++i) d |= a.v[i] ^ b.v[i]; return d == 0; }
RV_HD bool zero(const Field& a) { return equal(a, Field{}); }
RV_HD U32 primeWord(int i) { return i == 0 ? 0xfffffc2fU : i == 1 ? 0xfffffffeU : 0xffffffffU; }
RV_HD void normalize(Field& r)
{
    bool ge = true;
    for (int i = 7; i >= 0; --i) if (r.v[i] != primeWord(i)) { ge = r.v[i] > primeWord(i); break; }
    if (!ge) return;
    U64 borrow = 0;
    for (int i = 0; i < 8; ++i) {
        const U64 sub = U64(primeWord(i)) + borrow, old = r.v[i];
        r.v[i] = U32(old - sub); borrow = old < sub;
    }
}
RV_HD void fold(Field& r, U64 high)
{
    // 2^256 = 2^32+977. The first high has at most 33 bits; subsequent
    // carries have one bit. At most two additional folds can be required.
    while (high) {
        U64 n = U64(r.v[0]) + high * 977U;
        r.v[0] = U32(n);
        n = U64(r.v[1]) + high + (n >> 32); r.v[1] = U32(n);
        for (int i = 2; i < 8; ++i) { n = U64(r.v[i]) + (n >> 32); r.v[i] = U32(n); }
        high = n >> 32;
    }
    normalize(r);
}
RV_HD Field add(const Field& a, const Field& b)
{
    Field r{}; U64 carry = 0;
    for (int i = 0; i < 8; ++i) { const U64 n = U64(a.v[i]) + b.v[i] + carry; r.v[i] = U32(n); carry = n >> 32; }
    fold(r, carry); return r;
}
RV_HD Field sub(const Field& a, const Field& b)
{
    Field r{}; U64 borrow = 0;
    for (int i = 0; i < 8; ++i) { const U64 n = U64(b.v[i]) + borrow, old = a.v[i]; r.v[i] = U32(old - n); borrow = old < n; }
    if (borrow) {
        U64 carry = 0;
        for (int i = 0; i < 8; ++i) { const U64 n = U64(r.v[i]) + primeWord(i) + carry; r.v[i] = U32(n); carry = n >> 32; }
    }
    return r;
}
RV_HD Field mul(const Field& a, const Field& b)
{
    U32 t[16]{};
    for (int i = 0; i < 8; ++i) {
        U64 carry = 0;
        for (int j = 0; j < 8; ++j) {
            const U64 n = U64(a.v[i]) * b.v[j] + t[i+j] + carry;
            t[i+j] = U32(n); carry = n >> 32;
        }
        t[i+8] = U32(carry);
    }
    Field r{}; U64 carry = 0;
    for (int i = 0; i < 8; ++i) {
        const U64 n = U64(t[i]) + U64(t[i+8]) * 977U + (i ? t[i+7] : 0U) + carry;
        r.v[i] = U32(n); carry = n >> 32;
    }
    fold(r, U64(t[15]) + carry); return r;
}
RV_HD Field square(const Field& a) { return mul(a, a); }
RV_HD Field inverse(const Field& a)
{
    // Fermat inverse; callers handle zero explicitly. Exponent p-2 is public.
    Field r = one();
    for (int bit = 255; bit >= 0; --bit) {
        r = square(r);
        const U32 exponent = bit / 32 == 0 ? 0xfffffc2dU : primeWord(bit / 32);
        if ((exponent >> (bit % 32)) & 1U) r = mul(r, a);
    }
    return r;
}
RV_HD Field fromBytes(const unsigned char* b)
{
    Field r{};
    for (int i = 0; i < 32; ++i) r.v[(31-i)/4] |= U32(b[i]) << (((31-i)%4)*8);
    return r;
}
RV_HD void toBytes(const Field& a, unsigned char* b)
{ for (int i = 0; i < 32; ++i) b[i] = (a.v[(31-i)/4] >> (((31-i)%4)*8)) & 255U; }
RV_HD Point doublePoint(const Point& p)
{
    if (p.infinity || zero(p.y)) return Point{};
    const Field xx = square(p.x), lambda = mul(add(add(xx, xx), xx), inverse(add(p.y, p.y)));
    const Field x = sub(square(lambda), add(p.x, p.x));
    return Point{x, sub(mul(lambda, sub(p.x, x)), p.y), 0};
}
RV_HD Point addPoint(const Point& p, const Point& q)
{
    if (p.infinity) return q;
    if (q.infinity) return p;
    if (equal(p.x, q.x)) return equal(p.y, q.y) ? doublePoint(p) : Point{};
    const Field lambda = mul(sub(q.y, p.y), inverse(sub(q.x, p.x)));
    const Field x = sub(sub(square(lambda), p.x), q.x);
    return Point{x, sub(mul(lambda, sub(p.x, x)), p.y), 0};
}

// One inversion amortized across 64 output keys. Equal-x/infinity paths remain
// exact (including scalar wrap through zero), not probabilistic exclusions.
template<class Visitor>
RV_HD void walkBatch(Point& state, const Point* increments, Visitor& visitor)
{
    const Point p = state;
    if (p.infinity) {
        for (int i = 0; i < Batch; ++i) visitor.visit(i, increments[i].x, true);
        state = increments[Batch-1]; return;
    }
    Field prefix[Batch]; Field product = one();
    for (int i = 0; i < Batch; ++i) {
        prefix[i] = product;
        const Field d = sub(increments[i].x, p.x);
        if (!zero(d)) product = mul(product, d);
    }
    Field inv = inverse(product);
    for (int i = Batch-1; i >= 0; --i) {
        const Point q = increments[i]; const Field d = sub(q.x, p.x);
        if (zero(d)) {
            const Point sum = equal(q.y, p.y) ? doublePoint(p) : Point{};
            visitor.visit(i, sum.x, !sum.infinity);
            if (i == Batch-1) state = sum;
            continue;
        }
        const Field invD = mul(inv, prefix[i]); inv = mul(inv, d);
        const Field lambda = mul(sub(q.y, p.y), invD);
        const Field x = sub(sub(square(lambda), p.x), q.x);
        visitor.visit(i, x, true);
        if (i == Batch-1) state = Point{x, sub(mul(lambda, sub(p.x, x)), p.y), 0};
    }
}
RV_HD U32 polymod(U32 c, unsigned value)
{
    const U32 g[]{0x3b6a57b2U, 0x26508e6dU, 0x1ea119faU, 0x3d4233ddU, 0x2a1462b3U};
    const U32 top = c >> 25; c = ((c & 0x1ffffffU) << 5) ^ value;
    for (int i = 0; i < 5; ++i) c ^= (0U - ((top >> i) & 1U)) & g[i];
    return c;
}
RV_HD bool matches(const Filter& filter, const unsigned char* bytes)
{
    for (int i = 0; i < 32; ++i) if ((bytes[i] & filter.mask[i]) != filter.value[i]) return false;
    if (!filter.checksum) return true;
    U32 c = 1, acc = 0; int bits = 0;
    const unsigned hrp[]{3, 3, 3, 0, 18, 9, 3, 1};
    for (int i = 0; i < 8; ++i) c = polymod(c, hrp[i]);
    for (int i = 0; i < 32; ++i) {
        acc = (acc << 8) | bytes[i]; bits += 8;
        while (bits >= 5) { bits -= 5; c = polymod(c, (acc >> bits) & 31U); }
    }
    c = polymod(c, (acc << (5-bits)) & 31U);
    for (int i = 0; i < 6; ++i) c = polymod(c, 0);
    c ^= 0x2bc830a3U;
    for (int i = 0; i < 6; ++i)
        if (filter.symbols[52+i] >= 0 && U32(filter.symbols[52+i]) != ((c >> (5*(5-i))) & 31U)) return false;
    return true;
}
} // namespace riecoin::vanity::gpu
#undef RV_HD
