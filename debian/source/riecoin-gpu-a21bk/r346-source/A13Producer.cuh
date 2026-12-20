#pragma once
// Included inside rlow_batch_producer. R259 retains its two physical banks
// and R270 its eight submissions per future bank. The first bank of each
// eight-front group builds one full front per quantum. Other banks copy an
// already filtered slice, without ever aliasing a consumer's bank.
namespace a13_producer {
using namespace a13_rows;

static void dense_v0(U* dest,U positions,const U* primes,const U* roots,
    U dense,U words,cudaStream_t stream) {
  if (a16_small())
    a13_v0_strike<128><<<dim3(kA13V0Planes,kMacros),128,words*4u,stream>>>(
      private_planes,positions,primes,roots,origin_remainders,dense);
  else a13_v0_strike<kA13V0Threads><<<dim3(kA13V0Planes,kMacros),kA13V0Threads,words*4u,stream>>>(
      private_planes,positions,primes,roots,origin_remainders,dense);
  a13_v0_reduce<<<dim3(configured_chunks,kMacros),256u,0,stream>>>(
      dest,private_planes,words,positions);
}

// A12 common<false>: the old R178 interval is indispensable. Regenerate
// all hits per front from immutable roots, without a mutable phase table.
__global__ void common_1b(U* bits,const U* occupied,const U* primes,const U* roots,
    U dense,U count,U begin,L origin,U* error) {
  const U i=begin+blockIdx.x*blockDim.x+threadIdx.x;
  if (i>=count) return;
  namespace roots_api=riecoin_compressed_root_storage;
  if (roots_api::dense_count(roots)!=dense || roots_api::total_count(roots)!=count) {
    atomicOr(error,8u); return;
  }
  const U p=primes[i];
  const U v=roots_api::sparse_inverses(roots)[i-dense];
  const U z=roots_api::sparse_roots0(roots)[i-dense];
  if (p<=packet || p>1000000000u || !v || v>=p || z>=p) {
    atomicOr(error,64u); return;
  }
  U r=r174::first(z,p,origin);
#pragma unroll
  for (U m=0;m<7;++m) {
    if (m) r=roots_api::advance_for_gap(r,r62_policy::offset(m)-r62_policy::offset(m-1),v,p);
    if (r>=p) { atomicOr(error,128u); return; }
    // x+p < 2^28+10^9, so no wrap.
    for (U x=r;x<F;x+=p) {
      const U w=x>>5;
      if ((occupied[w>>5]>>(w&31))&1u) atomicAnd(bits+w,~(1u<<(x&31)));
    }
  }
}

static void build_prefix(Cache& c,U frame,const U* primes,const U* roots,
    U dense,U count,U planes,cudaStream_t stream) {
  constexpr U positions=1u<<19, words=positions/32;
  const U width=a16_small()?128u:256u;
  U* frame_bits=c.bits->p+frame*(F/32);
  U* error=c.error->p;
  const L origin=c.origin+L(frame)*F;
  static_assert(F==astra8j::frame && packet*8u==F,"C8J frame");
  const bool joined=astra8j::run(frame_bits,primes,roots,dense,count,origin,error,
      {origin_remainders,private_planes},allocated_primes,(frame+1)*8u<=c.packets,stream);
  astra8j::mark(1,stream);
  for (U part=0;part<8;++part) {
    U* dest=frame_bits+part*(packet/32);
    if (8*frame+part>=c.packets) {
      ck(cudaMemsetAsync(dest,0,packet/8,stream),"A13 zero unused final packet");
      continue;
    }
    const L next=origin+L(part)*packet;
    astra8j::mark(2+2*part,stream);
    if (!joined) {
      prepare_remainders<<<(dense+255u)/256u,256u,0,stream>>>(
          primes,dense,next,positions,origin_remainders,error);
      if (a13_v0_enabled) dense_v0(dest,positions,primes,roots,dense,words,stream);
      else {
        root_planes<<<dim3(planes,kMacros),claude_root_plane_threads(),words*4u,stream>>>(
            private_planes,positions,primes,roots,dense*7u,origin_remainders,dense);
        word_owner<<<dim3(configured_chunks,kMacros),256u,0,stream>>>(
            dest,private_planes,words,planes,positions);
      }
    }
    astra8j::mark(3+2*part,stream);
    U* mask=nullptr;
    if (claude_middle_occupancy()) {
      mask=frontier_occupied+part*(packet/1024);
      frontier_occupancy<<<packet/32/256,256,0,stream>>>(dest,mask,packet/32,nullptr);
    }
    frontier_scatter<<<(frontier_middle-dense+width-1)/width,width,0,stream>>>(
        dest,mask,primes,roots,dense,count,dense,frontier_middle,next,packet,error);
    ck(cudaGetLastError(),"A13 dense and medium packet");
  }
  frontier_occupancy<<<F/32/256,256,0,stream>>>(frame_bits,frontier_occupied,F/32,nullptr);
  common_1b<<<(count-frontier_middle+width-1)/width,width,0,stream>>>(
      frame_bits,frontier_occupied,primes,roots,dense,count,frontier_middle,origin,error);
  ck(cudaGetLastError(),"A13 absolute common prefix through 1B");
  astra8j::end(stream);
  ++c.built;
}

static void build(L origin,L span,const U* primes,const U* roots,U dense,U count,
    U planes,cudaStream_t stream,bool quantum) {
  auto& c=*state;
  if (kMacros!=macros_per_packet || span!=packet || frontier_cached_groups!=per_front || frontier_cutover!=packet ||
      frontier_middle<=dense || frontier_middle>=count || frontier_audit || frontier_diagnostic ||
      r273_style!=1 || !r259_enabled || !r270_quantized || !r100_enabled || claude_group_batch ||
      !r217::enabled || origin!=r217::next_origin || origin!=r212::phase_origin ||
      origin<c.start || origin>=r259_limit || origin>UINT64_MAX-F ||
      (origin-c.start)%F || (r259_limit-c.start)%packet)
    throw std::runtime_error("ROWS requires the native consumer packet, contiguous style-1 R100 and whole packets");
  const U lane=U(((origin-c.start)/F)%8);
  const U slice=quantum?r270_build_slice:0;
  if (!lane && !slice) {
    if (!c.primes) { c.primes=primes; c.roots=roots; }
    if (c.packed_recorded) {
      ck(cudaStreamWaitEvent(stream,c.packed,0),"A13 recycle after final bitmap reader");
      c.packed_recorded=false;
    } else if (c.packets) throw std::runtime_error("A13 unconsumed bitmap generation");
    c.origin=origin;
    const L left=(r259_limit-origin)/packet;
    c.packets=left>shape.packets()?shape.packets():U(left);
  }
  if (c.primes!=primes || c.roots!=roots || c.origin+L(lane)*F!=origin || 8*lane>=c.packets)
    throw std::runtime_error("A13 job, roots or bitmap generation mismatch");
  if (!lane) {
    for (U frame=slice;frame<(quantum?slice+1:shape.fronts);++frame) {
      if (frame*8>=c.packets) continue;
      build_prefix(c,frame,primes,roots,dense,count,planes,stream);
      filter_frame(c,frame,stream);
    }
  }
  if (quantum && slice!=7) return;
  ck(cudaMemcpyAsync(frontier_bits,c.bits->p+lane*(F/32),F/8,
                     cudaMemcpyDeviceToDevice,stream),"A13 publish into R259 bank");
  ck(cudaMemcpyAsync(frontier_status,c.error->p,4,cudaMemcpyDeviceToDevice,stream),
     "A13 publish sticky guard");
  r217::next_origin=origin+F; ++r217::steps;
  r212::phase_origin=origin+F; ++r212::calls;
  ++c.published;
  ++rlow_sparse_event_sieve::scatter_launches;
}
} // namespace a13_producer
