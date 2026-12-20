#pragma once
// Include inside the SAME existing stage namespace as F3FAdapter.hpp and
// ActiveTailBodies.cuh. No independently redefined bank/receipt/identity ABI.
namespace m157_continuous_tail {
class BankTailConsumer {
  using Runner=::m183_q1_reservoir::ChoiceRunner<ActiveTailBodies>;
  Runner& runner_;ActiveTailBodies& bodies_;
  std::uint64_t epoch_,lease_;
public:
  BankTailConsumer(Runner& runner,ActiveTailBodies& bodies,std::uint64_t epoch,std::uint64_t lease)
    :runner_(runner),bodies_(bodies),epoch_(epoch),lease_(lease){}
  cudaError_t operator()(const m157_bank_q1::Packet& p,cudaStream_t stream) {
    if(stream!=runner_.stream()||p.job!=epoch_||p.lease!=lease_||!p.generation||
      !p.first_source_sequence||((p.first_source_sequence-1u)%4u)!=0u||
      !p.factors||!p.count||!p.selection_error||p.run_error!=bodies_.upstream_error()||
      p.begin>=p.end||!p.capacity||p.capacity>bodies_.queue.capacity)return cudaErrorInvalidValue;
    // One bank=FOUR contiguous sources. This is not2048 independent Q1 frames.
    const auto sequence=(p.first_source_sequence-1u)/4u+1u;
    const ::m157_device_tail::InputLoan input{
      {p.job,sequence,p.begin,p.end,p.capacity},p.factors,p.count,p.selection_error};
    return runner_.append_after_ready(input);
  }
};
} // namespace m157_continuous_tail
