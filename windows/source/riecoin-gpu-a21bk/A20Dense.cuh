// Included after the scalar TU. Same grid and exact evaluation as A16.
// One atomic integer is the entire message. The scalar owns flags, always.
#include "A20Api.cuh"
namespace {
__global__ void a20_advised(const cgbn_mem_t<kStorageBits>* candidates,
    std::uint8_t* flags,const unsigned* slots,const unsigned* total,unsigned capacity,
    a20::Ticket t) {
    unsigned i=blockDim.x*blockIdx.x+threadIdx.x,n=*total;
    if(n>capacity)asm volatile("trap;");
    if(i>=n)return;
    unsigned slot=slots[i];
    if(slot!=i)asm volatile("trap;");
    unsigned begin=0,code=0;
    if(i>=begin && i-begin<t.width) {
        code=atomicAdd(t.ready+(i-begin),0u);
        if(code>2)asm volatile("trap;");
        // Cache identity is the entire 1280-bit modulus. No hash alias.
        if(code) {
            for(unsigned j=0;j<40;++j)
                if(candidates[i]._limbs[j]!=t.proof[40*i+j])asm volatile("trap;");
        }
        const unsigned mask=__activemask(),hits=__ballot_sync(mask,code!=0);
        if((threadIdx.x&31)==unsigned(__ffs(mask)-1)){
            atomicAdd(t.stats,static_cast<unsigned long long>(__popc(mask)));
            atomicAdd(t.stats+1,static_cast<unsigned long long>(__popc(hits)));
            if(hits==0xffffffffu)atomicAdd(t.stats+2,1ull);
            if(t.verify)atomicAdd(t.stats+3,static_cast<unsigned long long>(__popc(hits)));
        }
    }
    unsigned answer=code?code-1:0;
    if(!code || t.verify) {
        unsigned exact=evaluate(candidates,slot)?1:0;
        if(code && answer!=exact)asm volatile("trap;");
        answer=exact;
    }
    flags[slot]=std::uint8_t(answer);
}
}
namespace a20 {
cudaError_t A20_ENTRY(const void* input,std::uint8_t* flags,const unsigned* slots,
        const unsigned* total,unsigned capacity,cudaStream_t stream,Ticket t) {
    static_assert(kBlockThreads==128 && kStorageBits==1280,"A16 scalar layout");
    a20_advised<<<(capacity+127u)/128u,128,0,stream>>>(
        static_cast<const cgbn_mem_t<kStorageBits>*>(input),flags,slots,total,capacity,t);
    return cudaGetLastError();
}
}
#undef A20_ENTRY
