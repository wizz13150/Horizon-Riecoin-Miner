#pragma once

#include "../../src/network/riecoin_stratum_protocol.hpp"
#include "cpu_exact_result.hpp"

#include <cstdint>
#include <cctype>
#include <deque>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace riecoin::cpu {

struct BoundExactCpuProof {
  std::string work_id;
  std::uint64_t generation{0};
  ExactResult exact;
};

struct CpuCancellationReceipt {
  std::string work_id;
  std::uint64_t generation{0};
  std::uint64_t invalidated_unsubmitted{0};
  bool producer_stop_confirmed{false};
  bool queue_empty{false};
};

// This class deliberately owns no Stratum logic. It is the minimal fail-closed
// boundary between an exact CPU worker and the existing shared network stack.
class CpuPoolAdapterContract {
 public:
  explicit CpuPoolAdapterContract(std::size_t queue_capacity)
      : queue_capacity_(queue_capacity) {
    if (queue_capacity_ == 0U)
      throw std::invalid_argument("CPU proof queue capacity must be positive");
  }

  void bind(const network::WorkAssignment& work) {
    if (active_) throw std::logic_error("CPU work already active");
    if (!queue_.empty())
      throw std::logic_error("CPU proof queue must drain before new work");
    if (work.work_id.empty() || work.target_hex.empty() || work.generation == 0U)
      throw std::invalid_argument("incomplete CPU work identity");
    active_work_ = work;
    active_target_integer_ = normalize_hex_integer(work.target_hex);
    active_ = true;
    producer_stop_confirmed_ = false;
    seen_nonces_.clear();
  }

  void admit(BoundExactCpuProof proof) {
    if (!active_) throw std::logic_error("CPU proof without active work");
    if (proof.exact.prime_count < 5U)
      throw std::invalid_argument("CPU proof lacks exact tuple qualification");
    if (proof.work_id != active_work_.work_id ||
        proof.generation != active_work_.generation)
      throw std::invalid_argument("stale or mismatched CPU proof");
    if (normalize_hex_integer(proof.exact.target_hex) != active_target_integer_)
      throw std::invalid_argument("CPU proof target mismatch");
    if (queue_.size() >= queue_capacity_)
      throw std::overflow_error("bounded CPU proof queue full");
    if (!seen_nonces_.insert(proof.exact.nonce).second)
      throw std::invalid_argument("duplicate CPU proof nonce");
    queue_.push_back(std::move(proof));
  }

  bool has_proof() const noexcept { return !queue_.empty(); }

  BoundExactCpuProof pop_for_shared_submission() {
    if (queue_.empty()) throw std::logic_error("empty CPU proof queue");
    BoundExactCpuProof proof = std::move(queue_.front());
    queue_.pop_front();
    return proof;
  }

  CpuCancellationReceipt cancel_and_confirm_stop() {
    if (!active_) throw std::logic_error("CPU cancellation without active work");
    const std::uint64_t invalidated = queue_.size();
    queue_.clear();
    producer_stop_confirmed_ = true;
    active_ = false;
    return {active_work_.work_id, active_work_.generation, invalidated,
            producer_stop_confirmed_, queue_.empty()};
  }

  void finish_and_confirm_stop() {
    if (!active_) throw std::logic_error("CPU completion without active work");
    if (!queue_.empty())
      throw std::logic_error("CPU completion with unsubmitted proofs");
    producer_stop_confirmed_ = true;
    active_ = false;
  }

  void verify_clean_shutdown() const {
    if (active_ || !queue_.empty() || !producer_stop_confirmed_)
      throw std::logic_error("unclean CPU adapter shutdown");
  }

  std::size_t queue_size() const noexcept { return queue_.size(); }
  std::size_t queue_capacity() const noexcept { return queue_capacity_; }

 private:
  static std::string normalize_hex_integer(const std::string& input) {
    if (input.empty()) throw std::invalid_argument("empty hexadecimal integer");
    std::string value;
    value.reserve(input.size());
    for (const unsigned char character : input) {
      if (!std::isxdigit(character))
        throw std::invalid_argument("invalid hexadecimal integer");
      value.push_back(static_cast<char>(std::tolower(character)));
    }
    const auto first = value.find_first_not_of('0');
    return first == std::string::npos ? "0" : value.substr(first);
  }

  const std::size_t queue_capacity_;
  network::WorkAssignment active_work_{};
  std::string active_target_integer_;
  std::deque<BoundExactCpuProof> queue_;
  std::set<std::array<std::uint8_t, 32>> seen_nonces_;
  bool active_{false};
  bool producer_stop_confirmed_{false};
};

}  // namespace riecoin::cpu
