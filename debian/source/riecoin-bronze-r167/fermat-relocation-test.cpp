#include <cstdint>
#include <iostream>
#include <vector>
#include <gmpxx.h>
#include "external/rieminer-6f20343f/ispc/fermat.h"

// Closed AVX2 regression for the two RIP-relative constant references. The
// independent GMP exponentiation decides each verdict; no pool or UI involved.
// Each SIMD batch shares one bit length, as required by the common
// normalization shift in the setup ABI and by the production dispatcher.
int main() {
    __builtin_cpu_init();
    if(!__builtin_cpu_supports("avx2")){std::cout<<"SKIP: AVX2 unavailable\n";return 77;}
    unsigned checked=0;
    for(const int words : {6,8,16,24,35}) {
        constexpr int count=32;
        std::vector<std::uint32_t> input(words*count), actual(count), expected(count);
        for(int i=0;i<count;++i) {
            mpz_class n=1,base=2,result;
            n <<= words*32-3;
            n += 2*i+12345;
            if(i%4==0)mpz_nextprime(n.get_mpz_t(),n.get_mpz_t());
            else n+=2*mpz_fdiv_ui(n.get_mpz_t(),3);
            const mpz_class exponent=n-1;
            mpz_powm(result.get_mpz_t(),base.get_mpz_t(),exponent.get_mpz_t(),n.get_mpz_t());
            expected[i]=(result==1);
            size_t written=0;
            mpz_export(input.data()+i*words,&written,-1,4,0,0,n.get_mpz_t());
            if(written>static_cast<size_t>(words))return 2;
        }
        fermatTest(words,count,input.data(),actual.data(),false);
        for(int i=0;i<count;++i){if((actual[i]!=0)!=(expected[i]!=0)){std::cerr<<"Mismatch words="<<words<<" case="<<i<<'\n';return 1;}++checked;}
    }
    std::cout<<"PASS: "<<checked<<" AVX2/GMP verdicts, 192..1120 bits\n";
}
