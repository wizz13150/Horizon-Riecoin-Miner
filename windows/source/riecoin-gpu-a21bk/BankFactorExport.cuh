#pragma once
#include "BankExportTiming.cuh"
#include "HostContinuityProbe.hpp"
#include "StableOnePassSnapshot.cuh"
#include <cstddef>
#include <exception>
namespace m129_bank_export {
enum class CompactMode { ParallelFiveKernel, StableOnePass };
struct ExportWorkspace {
  std::uint64_t* factors{};
  m129_factor_snapshot::Receipt* receipt{};
  std::uint32_t* chunks{};
  std::uint32_t* offsets{};
  std::uint32_t* guard2{};
  std::uint32_t capacity{};
  cudaStream_t stream{};
  const unsigned long long* source_prefix_entries{};
};
// Bind host timing/export identity to the ACTUAL device-compacted source.
__global__ void bound_rail_guard(const m129_factor_snapshot::Receipt* receipt,
    const std::uint32_t* captured3,std::uint32_t* owned2,
    const m129_factor_snapshot::r105::Header* bank,Identity expected) {
  if(threadIdx.x || blockIdx.x)return;
  const bool mismatch=!bank || bank->sources!=expected.sources ||
    receipt->bank_generation!=expected.bank_generation || receipt->lease!=expected.lease ||
    receipt->job_epoch!=expected.job || receipt->source_sequence!=expected.source_sequence ||
    receipt->source_generation!=expected.source_generation || receipt->source_slot!=expected.source_slot ||
    receipt->source_origin!=expected.origin;
  owned2[0]=captured3[0] | captured3[2] | receipt->error |
    static_cast<std::uint32_t>(receipt->state!=m129_factor_snapshot::Complete || mismatch);
  owned2[1]=captured3[1];
}
// Called ONLY by the separate snapshotter, never producer/PRP submitter.
// phase0..4 already recorded at their ORIGINAL operation boundaries on explicit
// streams; each transfer between streams must carry its real predecessor event.
// copy_done belongs to THIS bank generation, not a shared rerecorded event.
template<class Rail,class Frame>
void export_segment(Rail& rail,Identity id,TimingCapsule& phases,
    cudaEvent_t native_begin,cudaEvent_t native_end,
    m129_factor_snapshot::Input input,const std::uint32_t* captured_guard3,
    ExportWorkspace ws,cudaEvent_t copy_done,std::uint64_t begin,std::uint64_t end,
    Frame frame,bool publish,const std::array<double,5>& producer_ms,
    CompactMode mode,m129_host_probe::Probe* snapshot_probe=nullptr) {
  need(valid(id) && explicit_stream(ws.stream) && copy_done && ws.guard2 &&
    captured_guard3 && ws.receipt && ws.factors && ws.capacity && ws.source_prefix_entries && begin<end,
    "bank segment export arguments");
  need(input.generation==id.bank_generation && input.lease==id.lease &&
    input.job_epoch==id.job && begin==id.origin && end==id.end,"snapshot/job/frame identity");
  input.expected_origin=id.origin;input.expected_end=id.end;
  check(cudaStreamWaitEvent(ws.stream,phases.phase(4),0),"snapshot after actual Q0 completion");
  if(mode==CompactMode::StableOnePass)
    check(m129_factor_snapshot::launch_one_pass(input,ws.receipt,ws.factors,
      ws.capacity,ws.stream),"one-pass stable factor snapshot launch");
  else {
    need(mode==CompactMode::ParallelFiveKernel && ws.chunks && ws.offsets,"snapshot mode/scratch");
    check(m129_factor_snapshot::launch(input,ws.receipt,ws.chunks,ws.offsets,
      ws.factors,ws.capacity,ws.stream),"parallel stable factor snapshot launch");
  }
  bound_rail_guard<<<1,1,0,ws.stream>>>(ws.receipt,captured_guard3,ws.guard2,input.bank,id);
  check(cudaGetLastError(),"bank snapshot fatal guard launch");
  phases.record(5,ws.stream); // pass compact, not later Rail-credit wait
  phases.record(6,ws.stream); // no tuple kernel here: original deferred Rail meaning
  const auto timing=phases.harvest(id,native_begin,native_end);
  rail.note_q0_completed(timing);
  // Critically AFTER real Q0/compaction, not an event-acquisition prerequisite.
  Reservation token{};
  {m129_host_probe::Scope scope(snapshot_probe,{m129_host_probe::Kind::RailAcquire,
    id.source_sequence,id.bank_generation,id.job});token=rail.acquire_bank_export(id);}
  bool published=false;
  try {
    const auto* count=reinterpret_cast<const std::uint32_t*>(
      reinterpret_cast<const unsigned char*>(ws.receipt)+offsetof(m129_factor_snapshot::Receipt,count));
    {m129_host_probe::Scope scope(snapshot_probe,{m129_host_probe::Kind::RailExportEnqueue,
      id.source_sequence,id.bank_generation,id.job});
      rail.submit_bank_async_on(token,ws.stream,ws.factors,count,begin,end,frame,publish,
        ws.guard2,producer_ms,timing,ws.source_prefix_entries);}
    published=true;
    check(cudaEventRecord(copy_done,ws.stream),"bank generation last factor read");
    phases.release_after_sample_copied(); // Rail stores values, NO event handles
  } catch(...) {
    const auto first=std::current_exception();
    // If already published, never retry/abort the queued frame. Parent fails
    // the run and drains Rail + all workers. Preserve the FIRST exception.
    try {
      if(!published)rail.abort_bank_reservation_after_drain(token,ws.stream);
      else check(cudaStreamSynchronize(ws.stream),"published export error drain");
    }catch(...){}
    std::rethrow_exception(first);
  }
}
} // namespace m129_bank_export
