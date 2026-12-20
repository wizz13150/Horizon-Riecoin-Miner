#pragma once
#include "QuotientBaseCoordinates.hpp"
#include <cstddef>
#include <gmp.h>

namespace riecoin_r223_quotient {
// Use the miner's existing GMP implementation ONCE per immutable base,
// rather than adding a multiword division to each prime's GPU work.
inline Coordinates from_host_gmp(const std::uint32_t* B,unsigned bw,
 const std::uint32_t* P,unsigned pw) {
  Coordinates out{};
  if(!B||!P||!bw||bw>max_words||!pw||pw>max_words)return out;
  mpz_t b,p,q,r;mpz_inits(b,p,q,r,nullptr);
  mpz_import(b,bw,-1,sizeof(B[0]),0,0,B);
  mpz_import(p,pw,-1,sizeof(P[0]),0,0,P);
  if(mpz_sgn(p)>0){
    mpz_fdiv_qr(q,r,b,p);
    if(mpz_sizeinbase(r,2)<=64&&mpz_sizeinbase(q,2)<=32*max_words){
      std::size_t n=0,rem_words=0;
      mpz_export(out.quotient,&n,-1,sizeof(out.quotient[0]),0,0,q);
      mpz_export(&out.remainder,&rem_words,-1,sizeof(out.remainder),0,0,r);
      out.words=unsigned(n);out.usable=n<=max_words&&rem_words<=1;
      if(out.usable&&!reconstructs(out,B,bw,P,pw))out.usable=0;
    }
  }
  mpz_clears(b,p,q,r,nullptr);return out;
}
}
