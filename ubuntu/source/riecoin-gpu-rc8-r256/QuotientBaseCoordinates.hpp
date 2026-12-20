#pragma once
#include <cstdint>

// Private bounded coordinate transform, not native-active. Original B/P
// remain immutable; unusable coordinates require the original producer.
namespace riecoin_r223_quotient {
using u64=std::uint64_t;
constexpr unsigned max_words=40;
#ifdef __CUDACC__
#define R223_Q_HD __host__ __device__
#else
#define R223_Q_HD
#endif
struct Coordinates {
  std::uint32_t quotient[max_words]{};
  u64 remainder{};
  unsigned words{},usable{};
};
static_assert(sizeof(Coordinates)==176,"CPU/device coordinate ABI");
// Independent reconstruction, with 32x32->64 carry arithmetic only.
R223_Q_HD inline bool reconstructs(const Coordinates& c,const std::uint32_t* B,
 unsigned bw,const std::uint32_t* P,unsigned pw) {
  if(!c.usable||!B||!P||!bw||bw>max_words||!pw||pw>max_words||c.words>max_words)return false;
  if(c.words&&!c.quotient[c.words-1])return false;
  for(unsigned j=c.words;j<max_words;++j)if(c.quotient[j])return false;
  std::uint32_t product[2*max_words+1]{};
  for(unsigned i=0;i<pw;++i){u64 carry=0;
    for(unsigned j=0;j<c.words;++j){
      const u64 v=u64(P[i])*c.quotient[j]+product[i+j]+carry;
      product[i+j]=std::uint32_t(v);carry=v>>32;
    }
    product[i+c.words]=std::uint32_t(carry);
  }
  u64 carry=0;
  for(unsigned i=0;i<2*max_words+1;++i){
    const u64 add=i<2?std::uint32_t(c.remainder>>(32*i)):0;
    const u64 v=u64(product[i])+add+carry;product[i]=std::uint32_t(v);carry=v>>32;
  }
  if(carry)return false;
  for(unsigned i=0;i<2*max_words+1;++i)if(product[i]!=(i<bw?B[i]:0))return false;
  return true;
}
R223_Q_HD inline Coordinates decompose(const std::uint32_t* B,unsigned bw,
 const std::uint32_t* P,unsigned pw) {
  Coordinates out{};
  if(!B||!P||!bw||bw>max_words||!pw||pw>max_words)return out;
  while(pw&&!P[pw-1])--pw;if(!pw)return out;
  std::uint32_t rem[max_words+1]{};
  for(unsigned bit=bw*32;bit;){--bit;
    unsigned carry=(B[bit/32]>>(bit%32))&1u;
    for(unsigned j=0;j<=pw;++j){const unsigned high=rem[j]>>31;rem[j]=(rem[j]<<1)|carry;carry=high;}
    bool ge=true;
    for(unsigned j=pw+1;j;){--j;const auto divisor=j<pw?P[j]:0u;
      if(rem[j]!=divisor){ge=rem[j]>divisor;break;}
    }
    if(ge){u64 borrow=0;
      for(unsigned j=0;j<=pw;++j){const u64 a=rem[j],b=u64(j<pw?P[j]:0u)+borrow;
        rem[j]=std::uint32_t(a-b);borrow=a<b;
      }
      if(borrow)return Coordinates{};
      out.quotient[bit/32]|=std::uint32_t(1u)<<(bit%32);
    }
  }
  for(unsigned j=2;j<=pw;++j)if(rem[j])return out; // Original fallback, not truncation.
  out.remainder=u64(rem[0])|(u64(rem[1])<<32);
  out.words=bw;while(out.words&&!out.quotient[out.words-1])--out.words;
  out.usable=1;
  if(!reconstructs(out,B,bw,P,pw))out.usable=0;
  return out;
}
#undef R223_Q_HD
}
