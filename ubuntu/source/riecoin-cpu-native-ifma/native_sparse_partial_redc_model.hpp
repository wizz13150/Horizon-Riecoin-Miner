#pragma once

// Closed GMP arithmetic model only. No native dispatch, SIMD, timing or mining.
// N = H0*2^Z + L = H*R + L, R=2^k, 0<k<=Z, 0<L<R, L odd.
// Z is supplied verified geometry, NEVER inferred from v2(N) or v2(target).
// q*L<N is a sufficient per-operation one-correction guard, not necessary
// for every particular v. Rejected inputs need a separate exact fallback.
#include <gmpxx.h>
#include <cstdint>
#include <limits>
#include <stdexcept>

inline unsigned nativeSparsePartialBalancedBits(unsigned nBits,
                                                unsigned lowBits,
                                                unsigned radixBits=52) {
    if (!nBits || !lowBits || !radixBits)
        throw std::invalid_argument("invalid balanced split widths");
    const uint64_t half=(uint64_t(nBits)+lowBits+1)/2;
    const uint64_t rounded=((half+radixBits-1)/radixBits)*radixBits;
    if (rounded>std::numeric_limits<unsigned>::max())
        throw std::overflow_error("balanced split width overflow");
    return static_cast<unsigned>(rounded);
}

struct NativeSparsePartialRedcStep {
    mpz_class tLow,tMid,tHigh,m,c,q,highRemainder,u,v,canonical;
    int correction=0; // +1: add N; -1: subtract N; 0: neither.
};

class NativeSparsePartialRedcModel {
public:
    // Explicit lab resource bound; not a mathematical or production limit.
    static constexpr unsigned maxGeometryBits=4096;
    NativeSparsePartialRedcModel(const mpz_class& modulus,
                                unsigned zeroShift,unsigned splitBits)
        : n_(modulus),z_(zeroShift),k_(splitBits) {
        if (n_<=1 || !z_ || !k_ || k_>z_ || z_>maxGeometryBits)
            throw std::invalid_argument("invalid partial REDC geometry");
        mpz_fdiv_q_2exp(h0_.get_mpz_t(),n_.get_mpz_t(),z_);
        if (h0_<=0)
            throw std::invalid_argument("zero high coefficient");
        mpz_fdiv_r_2exp(l_.get_mpz_t(),n_.get_mpz_t(),z_);
        mpz_setbit(r_.get_mpz_t(),k_);
        if (l_<=0 || l_>=r_ || mpz_even_p(l_.get_mpz_t()))
            throw std::invalid_argument("L must be odd and strictly between 0 and R");
        mpz_mul_2exp(h_.get_mpz_t(),h0_.get_mpz_t(),z_-k_);
        if (h_*r_+l_!=n_)
            throw std::logic_error("unverified zero band");
        if (!mpz_invert(inverseL_.get_mpz_t(),l_.get_mpz_t(),r_.get_mpz_t()))
            throw std::logic_error("L inverse missing");
    }

    const mpz_class& modulus() const { return n_; }
    const mpz_class& radix() const { return r_; }
    const mpz_class& low() const { return l_; }
    const mpz_class& high() const { return h_; }
    const mpz_class& leading() const { return h0_; }
    unsigned splitBits() const { return k_; }
    unsigned zeroShift() const { return z_; }

    // Exact worst-case q over all 0<=x,y<alpha*N. This also covers canonical
    // window products (alpha=1), or explicitly bounded noncanonical inputs.
    mpz_class maximumQuotient(unsigned alpha=1) const {
        if (!alpha) throw std::invalid_argument("zero magnitude");
        const mpz_class largest=n_*alpha-1;
        mpz_class highT;
        const mpz_class largestT=largest*largest;
        mpz_fdiv_q_2exp(highT.get_mpz_t(),largestT.get_mpz_t(),2*k_);
        return quotientBySharedLeading(highT);
    }
    bool supportsMagnitude(unsigned alpha=1) const {
        return maximumQuotient(alpha)*l_<n_;
    }
    bool quotientProductFitsRadix(unsigned alpha=1) const {
        return maximumQuotient(alpha)*l_<r_;
    }

    NativeSparsePartialRedcStep reduceSquare(const mpz_class& x,
                                           unsigned alpha=1) const {
        return reduceProduct(x,x,alpha);
    }
    NativeSparsePartialRedcStep reduceProduct(const mpz_class& x,
                                            const mpz_class& y,
                                            unsigned alpha=1) const {
        if (!alpha) throw std::invalid_argument("zero magnitude");
        const mpz_class limit=n_*alpha;
        if (x<0 || y<0 || x>=limit || y>=limit)
            throw std::invalid_argument("operand outside explicit magnitude bound");
        const mpz_class t=x*y;
        NativeSparsePartialRedcStep s;
        mpz_fdiv_r_2exp(s.tLow.get_mpz_t(),t.get_mpz_t(),k_);
        mpz_class tShift;
        mpz_fdiv_q_2exp(tShift.get_mpz_t(),t.get_mpz_t(),k_);
        mpz_fdiv_r_2exp(s.tMid.get_mpz_t(),tShift.get_mpz_t(),k_);
        mpz_fdiv_q_2exp(s.tHigh.get_mpz_t(),tShift.get_mpz_t(),k_);
        const mpz_class negativeProduct=-s.tLow*inverseL_;
        mpz_fdiv_r_2exp(s.m.get_mpz_t(),negativeProduct.get_mpz_t(),k_);
        const mpz_class lowSum=s.tLow+s.m*l_;
        if (!mpz_divisible_2exp_p(lowSum.get_mpz_t(),k_))
            throw std::logic_error("low cancellation failed");
        mpz_fdiv_q_2exp(s.c.get_mpz_t(),lowSum.get_mpz_t(),k_);
        s.q=quotientBySharedLeading(s.tHigh);
        const mpz_class ql=s.q*l_;
        if (ql>=n_)
            throw std::range_error("q*L<N one-correction guard failed");
        s.highRemainder=s.tHigh-s.q*h_;
        s.u=s.tHigh*r_+s.tMid+s.m*h_+s.c;
        s.v=s.highRemainder*r_+s.tMid+s.m*h_+s.c-ql;
        if (s.highRemainder<0 || s.highRemainder>=h_ || s.c<0 || s.c>l_ ||
            s.v<=-n_ || s.v>=2*n_ || s.v!=s.u-s.q*n_)
            throw std::logic_error("partial REDC invariant failed");
        s.canonical=s.v;
        if (s.canonical<0) { s.canonical+=n_;s.correction=1; }
        else if (s.canonical>=n_) { s.canonical-=n_;s.correction=-1; }
        if (s.canonical<0 || s.canonical>=n_)
            throw std::logic_error("one correction did not canonicalize");
        return s;
    }

private:
    mpz_class quotientBySharedLeading(const mpz_class& highT) const {
        // floor(highT/(H0*2^(Z-k))) = floor((highT>>(Z-k))/H0).
        // H0 is shared per job; the DIVIDEND may still be much wider than H0.
        mpz_class shifted,q;
        mpz_fdiv_q_2exp(shifted.get_mpz_t(),highT.get_mpz_t(),z_-k_);
        mpz_fdiv_q(q.get_mpz_t(),shifted.get_mpz_t(),h0_.get_mpz_t());
        return q;
    }
    mpz_class n_,r_,l_,h_,h0_,inverseL_;
    unsigned z_,k_;
};

// Proof: 0<=m<R, 0<=c<=L, 0<=highRemainder<H and 0<=tMid<R imply
// v <= (H-1)R+(R-1)+(R-1)H+L-qL <2N. Also v>=-qL>-N when guarded.
// u=(T+mN)/R, v=u-qN, hence canonical(v)=T*R^-1 mod N.
// No q division by the full N, no giant-product modulus and no performance
// claim. Computing m, mH, qL, the shared-leading division, shifts and carries
// remain real costs. This GMP implementation does NOT save native operations.
