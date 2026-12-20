#pragma once
namespace riecoin_continuous {
// Same original sparse physical slots as prepare_dense_q0; no global mutable
// worklist. Every packet owns its list and verdicts through the real last reader.
__global__ void prepare_owned_q0_slots(std::uint8_t* verdicts,
    const std::uint32_t* counts,std::uint32_t* slots,
    const std::uint32_t* total,std::uint32_t macros,
    std::uint32_t macro_capacity,std::uint32_t physical_capacity) {
  const auto m=blockIdx.x;if(m>=macros)return;
  __shared__ std::uint32_t begin,count;
  if(!threadIdx.x) {
    if(macros>64u || macro_capacity>4096u ||
       static_cast<std::uint64_t>(macros)*macro_capacity!=physical_capacity)
      asm volatile("trap;");
    std::uint32_t sum=0,prefix=0;
    for(std::uint32_t j=0;j<macros;++j) {
      const auto n=counts[j];if(n>macro_capacity)asm volatile("trap;");
      if(j<m)prefix+=n;sum+=n;
    }
    if(sum!=*total || sum>physical_capacity)asm volatile("trap;");
    begin=prefix;count=counts[m];
  }
  __syncthreads();
  for(std::uint32_t j=threadIdx.x;j<macro_capacity;j+=blockDim.x) {
    const auto physical=m*macro_capacity+j;verdicts[physical]=0;
    if(j<count)slots[begin+j]=physical;
  }
}
}
