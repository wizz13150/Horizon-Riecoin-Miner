// Included once in the real r251_miner.cu TU, in rlow_batch_producer::a16.
// Build from RiecoinClaude: A16-moteur\construire-a16.cmd
struct Dest {
  Number* numbers;
  L* factors;
  U *slots,*counts,*receipt;  // [count, overflow, invalid, base overflow]
  std::uint8_t* flags;
  L origin,sequence;
  U slot;
};
struct Bundle { Dest out[8]; U size,first,slots; };
struct Ledger { L tickets,entered,evaluated,groups,stamp[8]; };

__device__ __forceinline__ void check(bool valid) {
  if (!valid) asm volatile("trap;");
}

// Map the interval endpoints in the exact ordered scan to the original
// 64 x 4096 segmented format. Each CTA owns one entire macro, even if empty.
// Recompute N from the current packet bundle base, compare all limbs, and
// clear even unused flags: compact_q0_passes scans the full physical array.
__global__ void publish(View v,Bundle batch,const Number* base,const Number* wheel,
    const Ledger* ledger,const U* cold_counts) {
  const U k=blockIdx.y,m=blockIdx.x;
  const Dest d=batch.out[k];
  const U packet_index=batch.first+k;
  const U i=packet_index*blocks_per_packet;
  const U off=i+m*blocks_per_macro;
  const U begin=v.prefix[i],end=v.prefix[i+blocks_per_packet];
  const U a=v.prefix[off],b=v.prefix[off+blocks_per_macro];
  const U total=v.prefix[v.packets*blocks_per_packet];
  check(packet_index<v.packets && begin<=a && a<=b && b<=end && end<=total &&
        total<=v.total && b-a<=kMacroCapacity && end-begin<=kCapacity &&
        d.origin==v.origin+L(packet_index)*packet && d.sequence==ledger->tickets+k+1 &&
        batch.slots>=2 && batch.slots<=8 && d.slot==(d.sequence-1)%batch.slots &&
        ledger->stamp[d.slot]==(d.sequence>batch.slots?d.sequence-batch.slots:0));
  const bool cold=d.sequence==1;
  if (!threadIdx.x) {
    if (cold) check(cold_counts[m]==b-a);
    d.counts[m]=b-a;
    if (!m) {
      if (cold) check(d.receipt[0]==end-begin);
      d.receipt[0]=end-begin;
      d.receipt[1]=d.receipt[2]=d.receipt[3]=0; // failures trap before publication
    }
  }
  for (U j=threadIdx.x;j<kMacroCapacity;j+=blockDim.x) {
    const U dest=m*kMacroCapacity+j;
    if (j>=b-a) { d.flags[dest]=0; continue; }
    const U row=a+j,x=v.keys[row];
    check(x/(packet/kMacros)==packet_index*kMacros+m && (!j || v.keys[row-1]<x) &&
          v.slots[row]==row && v.verdicts[row]<=1u && v.origin<=UINT64_MAX-x);
    const L factor=v.origin+x;
    const U rel=x-batch.first*packet;
    Number value;
    check(!riecoin_rlow_bridge::rlow_pack_candidate(&value,base,wheel,rel));
    if (cold) check(d.factors[dest]==factor);
    for (U l=0;l<40;++l) {
      check(value._limbs[l]==v.numbers[row]._limbs[l]);
      if (cold) check(d.numbers[dest]._limbs[l]==value._limbs[l]);
    }
    d.numbers[dest]=value;
    d.factors[dest]=factor;
    d.slots[row-begin]=dest;
    d.flags[dest]=v.verdicts[row];
  }
}

// Executed after every writer in publish. A single carry chain advances the
// base by the exact number of packets (also on stop and partial final groups).
__global__ void seal(View v,Bundle batch,Number* base,const Number* wheel,
    Ledger* ledger,unsigned long long* producer_entered) {
  U sum=0;
  for (U k=0;k<batch.size;++k) {
    const Dest d=batch.out[k];
    U n=0;
    for (U m=0;m<kMacros;++m) n+=d.counts[m];
    check(n==d.receipt[0] && n<=kCapacity && !(d.receipt[1]|d.receipt[2]|d.receipt[3]));
    ledger->stamp[d.slot]=d.sequence;
    sum+=n;
  }
  check(sum==v.prefix[(batch.first+batch.size)*blocks_per_packet]-
             v.prefix[batch.first*blocks_per_packet]);
  if (!batch.first) {
    ledger->evaluated+=v.prefix[v.packets*blocks_per_packet];
    ++ledger->groups;
  }
  Number next;
  check(!riecoin_rlow_bridge::rlow_pack_candidate(&next,base,wheel,L(batch.size)*packet));
  *base=next;
  ledger->tickets+=batch.size;
  ledger->entered+=sum;
  *producer_entered+=sum;
  check(ledger->entered==*producer_entered && ledger->entered<=ledger->evaluated);
}

