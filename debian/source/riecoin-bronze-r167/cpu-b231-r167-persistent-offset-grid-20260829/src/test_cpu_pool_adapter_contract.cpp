#include "cpu_pool_adapter_contract.hpp"

#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void check(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

template <class Exception, class Function>
void rejects(Function&& function, const char* message) {
  try {
    function();
  } catch (const Exception&) {
    return;
  }
  throw std::runtime_error(message);
}

riecoin::network::WorkAssignment work(std::uint64_t generation,
                                      const std::string& suffix) {
  riecoin::network::WorkAssignment value;
  value.work_id = "cpu-work-" + suffix;
  value.template_id = "template-" + suffix;
  value.pool_job_id = "pool-job-" + suffix;
  value.target_hex = "01";
  value.generation = generation;
  return value;
}

riecoin::cpu::BoundExactCpuProof proof(
    const riecoin::network::WorkAssignment& work, std::uint8_t digit) {
  riecoin::cpu::ExactResult exact;
  exact.prime_count = 7U;
  exact.target_hex = "1";  // Numeric identity of WorkAssignment target "01".
  exact.nonce.fill(digit);
  return {work.work_id, work.generation, std::move(exact)};
}

}  // namespace

int main() {
  using riecoin::cpu::CpuPoolAdapterContract;
  CpuPoolAdapterContract adapter(2U);
  const auto first = work(1U, "one");
  const auto second = work(2U, "two");

  rejects<std::invalid_argument>([&] {
    auto incomplete = first;
    incomplete.target_hex.clear();
    adapter.bind(incomplete);
  }, "incomplete work accepted");

  adapter.bind(first);
  rejects<std::logic_error>([&] { adapter.bind(second); },
                            "overlapping work accepted");
  adapter.admit(proof(first, 0xaaU));
  rejects<std::invalid_argument>([&] { adapter.admit(proof(first, 0xaaU)); },
                                 "duplicate nonce accepted");
  auto stale = proof(second, 0xbbU);
  rejects<std::invalid_argument>([&] { adapter.admit(stale); },
                                 "stale generation accepted");
  auto inexact = proof(first, 0xccU);
  inexact.exact.prime_count = 4U;
  rejects<std::invalid_argument>([&] { adapter.admit(inexact); },
                                 "inexact proof accepted");
  auto wrong_target = proof(first, 0xc1U);
  wrong_target.exact.target_hex = "2";
  rejects<std::invalid_argument>([&] { adapter.admit(wrong_target); },
                                 "wrong target accepted");
  adapter.admit(proof(first, 0xddU));
  rejects<std::overflow_error>([&] { adapter.admit(proof(first, 0xeeU)); },
                               "proof queue overflow accepted");
  const auto popped = adapter.pop_for_shared_submission();
  check(popped.work_id == first.work_id && popped.generation == 1U,
        "submission binding changed");
  const auto cancelled = adapter.cancel_and_confirm_stop();
  check(cancelled.work_id == first.work_id && cancelled.generation == 1U &&
            cancelled.invalidated_unsubmitted == 1U &&
            cancelled.producer_stop_confirmed && cancelled.queue_empty,
        "cancellation receipt mismatch");
  adapter.verify_clean_shutdown();

  adapter.bind(second);
  adapter.admit(proof(second, 0xffU));
  const auto submitted = adapter.pop_for_shared_submission();
  check(submitted.work_id == second.work_id && submitted.generation == 2U,
        "second epoch binding mismatch");
  adapter.finish_and_confirm_stop();
  adapter.verify_clean_shutdown();

  std::cout << "{\"schema\":\"riecoin-cpu-pool-adapter-contract-test-v1\","
               "\"tests\":14,\"queue_capacity\":2,"
               "\"terminal_status\":\"pass\"}\n";
  return 0;
}
