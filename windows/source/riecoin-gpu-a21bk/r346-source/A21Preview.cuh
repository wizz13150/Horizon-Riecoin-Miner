// Inside a16. Called on the producer PTDS *after* the first bundle's seal.
// Prefix ranks are exactly the ones used by a13_group::pack_group.
static_assert(blocks_per_packet==4096,"preview scan scratch");
__global__ void preview(const U* bit,::a20::Preview out,const Number* base,
                        const Number* wheel,U advance) {
  using Scan=cub::BlockScan<U,256>;
  __shared__ typename Scan::TempStorage tmp;
  if(out.prefix[blockIdx.x]>=out.width)return;
  U j=blockIdx.x*blockDim.x+threadIdx.x, bits=bit[j],local=0;
  Scan(tmp).ExclusiveSum(U(__popc(bits)),local);
  U at=out.prefix[blockIdx.x]+local;
  while(bits && at<out.width) {
    U x=j*32+U(__ffs(bits)-1);
    auto dest=reinterpret_cast<Number*>(out.numbers)+at;
    check(!riecoin_rlow_bridge::rlow_pack_candidate(dest,base,wheel,L(advance)+x));
    ++at;
    bits&=bits-1;
  }
}

