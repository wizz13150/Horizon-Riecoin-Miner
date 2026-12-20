#pragma once
// Include INSIDE the existing stage namespace after counted tail_host and
// DeviceTailCounted.cuh. Ledger/Enqueue/DeviceCountView are GLOBAL includes.
// This is the concrete adapter, not a replacement or approximation PRP.
#include "NativeTailPrp.cuh"
#include "MemberCertificate.hpp"
#include "OptionalCertificateTail.cuh"
namespace m157_continuous_tail {
struct ActiveTailBodies {
  rlow_q1_tail::DeviceQueue queue{};
  rlow_q1_tail::DeviceCounters counters{};
  m157_counted_tail::AppendBuffers buffers{};
  const cgbn_mem_t<1280u>* base{};
  const cgbn_mem_t<1280u>* primorial{};
  const unsigned* member_offsets{};
  std::uint64_t factor_anchor{};
  unsigned q1_offset{};
  m169_native_tail::Context* native_prp{};
  m168_certificate_tail::Context* certificate_tail{};

  unsigned* queue_count() const {return queue.count;}
  unsigned* accepted_count() const {return buffers.accepted;}
  unsigned* upstream_error() const {return queue.error;}
  const unsigned long long* q1_certified_skips() const {
    return certificate_tail?certificate_tail->device_skips():nullptr;
  }

  cudaError_t exact_prp(const cgbn_mem_t<1280u>* n,std::uint8_t* flags,
      ::m157_device_count::CountView view,unsigned capacity,cudaStream_t stream) const {
    if(native_prp)return native_prp->launch(n,flags,view,capacity,stream);
    // OFF preserves the original count-aware dispatch.
    return rlow_tail_host::launch_member_prp_counted(n,flags,view,capacity,stream);
  }
  auto prp_launcher() const {
    return [this](const cgbn_mem_t<1280u>* n,std::uint8_t* flags,
      ::m157_device_count::CountView view,unsigned capacity,cudaStream_t stream){
      return exact_prp(n,flags,view,capacity,stream);
    };
  }
  cudaError_t append(cudaStream_t stream,::m157_device_tail::State* state,
      const ::m157_device_tail::InputLoan& input) const {
    auto b=buffers;b.factors=input.factors;
    const ::m157_device_count::CountView view{&state->append_count,&state->error,queue.error};
    if(certificate_tail)return certificate_tail->append(b,view,input.frame.capacity,
      &state->append_before,{input.frame.begin,input.frame.end},queue,counters,
      base,primorial,factor_anchor,q1_offset,stream,prp_launcher());
    return m157_counted_tail::enqueue_append_body(b,view,input.frame.capacity,
      &state->append_before,{input.frame.begin,input.frame.end},queue,counters,
      base,primorial,factor_anchor,q1_offset,stream,prp_launcher());
  }
  cudaError_t append_reservoir(cudaStream_t stream,::m157_device_tail::State* scratch,
      ::m183_q1_reservoir::State* pool,const std::uint64_t* owned_factors,
      std::uint64_t first,std::uint64_t end,unsigned capacity) const {
    auto b=buffers;b.factors=owned_factors;
    const ::m157_device_count::CountView view{&pool->prepared_count,&pool->error,queue.error};
    if(certificate_tail)return certificate_tail->append(b,view,capacity,
      &scratch->append_before,{first,end},queue,counters,base,primorial,
      factor_anchor,q1_offset,stream,prp_launcher());
    return m157_counted_tail::enqueue_append_body(b,view,capacity,
      &scratch->append_before,{first,end},queue,counters,
      base,primorial,factor_anchor,q1_offset,stream,prp_launcher());
  }
  cudaError_t drain(cudaStream_t stream,::m157_device_tail::State* state) const {
    const ::m157_device_count::CountView rows{&state->drain_count,&state->error,queue.error};
    const ::m157_device_count::CountView physical{&state->drain_prps,&state->error,queue.error};
    if(certificate_tail)return certificate_tail->drain(rows,physical,queue,counters,
      buffers.workspace,buffers.flags,base,primorial,factor_anchor,member_offsets,stream,prp_launcher());
    return m157_counted_tail::enqueue_drain_body(rows,physical,queue,counters,
      buffers.workspace,buffers.flags,base,primorial,factor_anchor,member_offsets,stream,prp_launcher());
  }
};

inline cudaError_t bind_active_tail(bool actual_observation_enabled,ActiveTailBodies& out) {
  // Existing M158 hooks consume host counts; silently dropping them is illegal.
  // This first new path is admitted only with observation explicitly OFF.
  if(actual_observation_enabled)return cudaErrorNotSupported;
  ActiveTailBodies fresh;
  fresh.queue=rlow_tail_host::queue;fresh.counters=rlow_tail_host::counters;
  fresh.buffers={nullptr,rlow_tail_host::workspace,rlow_tail_host::verdicts,
    rlow_tail_host::prefixes,rlow_tail_host::chunks,rlow_tail_host::offsets,
    rlow_tail_host::accepted_count};
  fresh.base=rlow_tail_host::immutable_base;
  fresh.primorial=rlow_tail_host::immutable_primorial;
  fresh.member_offsets=rlow_tail_host::member_offsets;
  fresh.factor_anchor=rlow_tail_host::binding.factor_anchor;
  fresh.q1_offset=rlow_tail_host::q1_offset;
  if(!fresh.queue.factors||!fresh.queue.count||!fresh.queue.error||!fresh.queue.capacity||
    fresh.queue.capacity>UINT32_MAX/5u||!fresh.buffers.workspace||!fresh.buffers.flags||
    !fresh.buffers.prefixes||!fresh.buffers.chunks||!fresh.buffers.offsets||
    !fresh.buffers.accepted||!fresh.base||!fresh.primorial||!fresh.member_offsets||
    !fresh.counters.tested||!fresh.counters.observed_pass)return cudaErrorInvalidValue;
  out=fresh;return cudaSuccess;
}

// Terminal transfer ONLY. Pinned host snapshot and device packet are allocated
// once during setup and remain alive; the stage owns final error reporting.
inline cudaError_t collect_terminal_after_seal(const ::m157_device_tail::State* state,
    const ActiveTailBodies& body,::m157_device_tail::TerminalSnapshot* device_packet,
    ::m157_device_tail::TerminalSnapshot* pinned_host_packet,cudaStream_t stream,
    bool* host_snapshot_ready=nullptr) {
  if(host_snapshot_ready)*host_snapshot_ready=false;
  if(!state||!device_packet||!pinned_host_packet||!stream||stream==cudaStreamLegacy)
    return cudaErrorInvalidValue;
  ::m157_device_tail::pack_terminal_kernel<<<1,1,0,stream>>>(state,
    body.counters.observed_pass,body.counters.tested,device_packet,
    body.certificate_tail?body.certificate_tail->device_skips():nullptr,
    body.certificate_tail?body.certificate_tail->device_quorum():nullptr);
  auto e=cudaGetLastError();if(e!=cudaSuccess)return e;
  e=cudaMemcpyAsync(pinned_host_packet,device_packet,sizeof(*device_packet),cudaMemcpyDeviceToHost,stream);
  if(e!=cudaSuccess)return e;
  // The ONE terminal barrier is deliberate, NOT an interstage feedback edge.
  e=cudaStreamSynchronize(stream);if(e!=cudaSuccess)return e;
  if(host_snapshot_ready)*host_snapshot_ready=true;
  if(!::m157_device_tail::validate_terminal(*pinned_host_packet)) {
    // Already copied and synchronized: preserve the actual failed witness,
    // without another GPU read or fabricating counters/unknown verdicts.
    const auto& s=*pinned_host_packet;
    std::cerr<<"phase=m157_terminal_software_guard error="<<s.ledger.error
      <<" state="<<static_cast<unsigned>(s.ledger.phase)
      <<" entered="<<s.ledger.entered<<" accepted="<<s.ledger.accepted
      <<" drained="<<s.ledger.drained<<" pending="<<s.ledger.pending
      <<" cursor="<<s.ledger.cursor<<" end="<<s.ledger.end
      <<" q1_passed="<<s.q1_passed<<" quorum_rows="<<s.quorum_rows;
    for(unsigned i=0;i<6;++i)std::cerr<<" tested"<<i+1u<<"="<<s.physical_tail[i]
      <<" certified_skip"<<i+1u<<"="<<s.certified_skip[i];
    std::cerr<<" extra_GPU_reads=0\n";
    return cudaErrorUnknown;
  }
  return cudaSuccess;
}
} // namespace m157_continuous_tail
