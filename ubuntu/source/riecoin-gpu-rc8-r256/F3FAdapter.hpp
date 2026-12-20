#pragma once
#include "BankQ1Lease.hpp"
#include "BankExportTiming.cuh" // exact existing Identity, NOT Rail operations
#include <array>

namespace m157_bank_q1 {
inline bool expected_from_f3f(const std::array<m129_bank_export::Identity,4>& ids,
    std::uint32_t source_capacity,Expected& out){
  if(!source_capacity || source_capacity>MaxInput/4u)return false;
  const auto& first=ids[0];if(!m129_bank_export::valid(first))return false;
  out={};out.job=first.job;out.generation=first.bank_generation;out.lease=first.lease;
  for(unsigned i=0;i<4;++i){const auto& id=ids[i];
    if(!m129_bank_export::valid(id) || !m129_bank_export::same_bank(first,id) ||
        id.sources!=4 || id.ordinal!=i || (i && (ids[i-1].end!=id.origin ||
        ids[i-1].source_sequence==UINT64_MAX || id.source_sequence!=ids[i-1].source_sequence+1)))
      return false;
    out.source[i]={{id.source_generation,id.source_sequence,id.origin,id.source_slot,source_capacity},id.end};
  }
  return true;
}
template<class N40> inline cudaError_t after_q0(Lane& lane,
    const bank::Header* header,const bank::Ticket* tickets,bank::BankView<N40> view,
    const std::uint64_t* stamp,const m129_affine_capture_v1::Receipt* affine,
    const std::uint32_t* guards,std::uint32_t* actual_queue_error,
    std::uint64_t* global_selected_total,
    const std::array<m129_bank_export::Identity,4>& ids,std::uint32_t source_capacity,
    cudaStream_t calculation_stream){
  Expected expected{};
  if(!expected_from_f3f(ids,source_capacity,expected))return cudaErrorInvalidValue;
  // MUST be the actual rlow_tail_host::queue.error, shared by compactor/Q1.
  return lane.enqueue_selection(from_bank(header,tickets,view,stamp,affine,guards,
    actual_queue_error,global_selected_total),expected,calculation_stream);
}
// Q1Consumer is root's REAL integrated device-tail + RNS exact PRP chain.
// Required signature cudaError_t(const Packet&,cudaStream_t). It must enqueue
// through the LAST factor reader (append_q1), not just construct or PRP.
template<class Q1Consumer> inline cudaError_t consume_and_record_last_reader(Lane& lane,
    std::uint64_t generation,cudaStream_t tail_stream,
    std::uint32_t* actual_queue_error,Q1Consumer&& consume){
  Packet p{};auto e=lane.wait_q1(tail_stream,generation,p);if(e!=cudaSuccess)return e;
  if(!actual_queue_error || p.run_error!=actual_queue_error)return cudaErrorInvalidValue;
  e=consume(p,tail_stream);if(e!=cudaSuccess)return e;
  // Leave this SAME generation in LastReaderRecorded. Its next writer (or
  // parent EOF) must install the exact wait+retire before modifying this bank.
  return lane.record_q1_last_reader(tail_stream,generation);
}
// Direct F3F callsite after existing required native/observer/guard consumers:
// after_q0(lanes[index],b.header,b.tickets,b.view,b.job_stamp,b.affine,b.guard3,
//   rlow_tail_host::queue.error,global_selected_total,b.identities,capacity_,calc_stream_).
// No Header.published D2H, Rail export, copy receipt or privateInput D2D.
} // namespace m157_bank_q1
