#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

// One immutable job per ring. Backend owns device streams, buffers and fences.
// Ready is not permission to overwrite: return_after_reads records a device
// last-reader fence, which produce must wait on before reusing that packet.
namespace riecoin_continuous {
template<class Backend> class OwnedFrontierRing {
public:
  using Packet = typename Backend::Packet;
  struct Metrics {
    std::uint64_t produced{}, borrowed{}, returned{}, discarded{}, highwater{};
    double producer_no_credit_ms{}, consumer_no_ready_ms{},first_gate_ms{},after_publish_ms{};
    std::uint64_t nonblocking_borrowed{},nonblocking_empty{};
    std::uint64_t publication_groups{},maximum_publication_size{};
  };
private:
  enum class State { free, filling, ready, borrowed };
  Backend& backend_;
  std::vector<State> state_;
  std::vector<std::size_t> ready_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::thread worker_;
  std::exception_ptr error_;
  std::uint64_t first_, end_, span_, next_, head_{}, tail_{};
  bool stop_{}, exhausted_{}, first_returned_{};
  std::size_t scan_cursor_{};
  Metrics metrics_{};
  std::function<void()> after_publish_;
  std::size_t publication_quantum_=1;
  bool require_first_return_=true;
  std::function<void(const std::vector<std::size_t>&)> submit_group_;
  // Claude : mode 'un lot par groupe' (vides = comportement d'origine).
  std::function<void(std::size_t)> claude_prepare_;
  std::function<void()> claude_flush_;
  static double ms(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-start).count();
  }
  std::size_t free_slot() const {
    for(std::size_t j=0;j<state_.size();++j) {
      const auto i=(scan_cursor_+j)%state_.size();
      if(state_[i]==State::free) return i;
    }
    return state_.size();
  }
  void run() noexcept {
    try {
      backend_.thread_enter();
      std::vector<std::size_t> pending;
      pending.reserve(publication_quantum_);
      bool reached_end=false;
      const auto publish_pending=[&] {
        if(pending.empty())return;
        // The backend MUST issue every same-generation completion event here,
        // before any member becomes host-visible. Merely reserving an event
        // is not publication. This callback need not wait for GPU completion.
        if(submit_group_)submit_group_(pending);
        {
          std::lock_guard<std::mutex> lock(mutex_);
          for(const auto slot:pending) {
            if(state_[slot]!=State::filling)
              throw std::runtime_error("publication lost source ownership");
            state_[slot]=State::ready;
            ready_[tail_++%state_.size()]=slot;
          }
          ++metrics_.publication_groups;
          if(pending.size()>metrics_.maximum_publication_size)
            metrics_.maximum_publication_size=pending.size();
          const auto depth=tail_-head_;
          if(depth>metrics_.highwater)metrics_.highwater=depth;
        }
        pending.clear();changed_.notify_all();
      };
      // Claude : un lot par groupe. Ordre : attendre un groupe entier de voies libres, faire leurs attentes de
      // reutilisation, PUIS lancer le test du groupe precedent (publication), PUIS mettre en file le crible du groupe,
      // PUIS un seul envoi. Le test et le crible partent ainsi dans le meme lot et tournent ensemble sur la carte.
      while(claude_prepare_ && claude_flush_) {
        std::vector<std::size_t> group;std::vector<std::uint64_t> origins;
        {
          std::unique_lock<std::mutex> lock(mutex_);
          const auto wait=std::chrono::steady_clock::now();
          const auto free_count=[&]{std::size_t n=0;for(const auto s:state_)if(s==State::free)++n;return n;};
          changed_.wait(lock,[&]{return stop_ || next_==end_ || free_count()>=publication_quantum_;});
          metrics_.producer_no_credit_ms+=ms(wait);
          if(stop_)break;
          if(next_==end_){reached_end=true;break;}
          while(group.size()<publication_quantum_ && next_!=end_) {
            const auto slot=free_slot();state_[slot]=State::filling;
            scan_cursor_=(slot+1)%state_.size();
            group.push_back(slot);origins.push_back(next_);next_+=span_;
          }
        }
        for(const auto slot:group)claude_prepare_(slot);
        publish_pending();
        for(std::size_t i=0;i<group.size();++i) {
          backend_.produce(group[i],origins[i],span_);
          {std::lock_guard<std::mutex> lock(mutex_);++metrics_.produced;}
          pending.push_back(group[i]);
          if(after_publish_) {
            const auto started=std::chrono::steady_clock::now();
            after_publish_();
            metrics_.after_publish_ms+=ms(started);
          }
        }
        claude_flush_();
      }
      if(!(claude_prepare_ && claude_flush_))
      for(;;) {
        std::size_t slot;
        std::uint64_t origin;
        {
          std::unique_lock<std::mutex> lock(mutex_);
          const auto wait=std::chrono::steady_clock::now();
          const bool first_gate=require_first_return_ && metrics_.produced!=0 && !first_returned_;
          changed_.wait(lock,[&]{return stop_ ||
              next_==end_ ||
              (free_slot()!=state_.size() &&
               (!require_first_return_ || first_returned_ || metrics_.produced==0));});
          if(first_gate)metrics_.first_gate_ms+=ms(wait);
          else metrics_.producer_no_credit_ms+=ms(wait);
          if(stop_) break;
          if(next_==end_) { reached_end=true;break; }
          slot=free_slot(); state_[slot]=State::filling;
          scan_cursor_=(slot+1)%state_.size();
          origin=next_; next_+=span_;
        }
        backend_.produce(slot,origin,span_);
        {
          std::lock_guard<std::mutex> lock(mutex_);
          ++metrics_.produced;
        }
        pending.push_back(slot);
        if(pending.size()==publication_quantum_)publish_pending();
        // Source-side future work must be independent of group PRP. A backend
        // with a hidden wait on an unsubmitted group is not admissible here.
        if(after_publish_) {
          const auto started=std::chrono::steady_clock::now();
          after_publish_();
          metrics_.after_publish_ms+=ms(started);
        }
      }
      // A final partial group is real work, never discarded by a size rule.
      // On explicit stop it remains visible as physically produced speculative
      // work and is charged in discarded; the backend still drains it.
      publish_pending();
      backend_.thread_drain();
      {std::lock_guard<std::mutex> lock(mutex_);exhausted_=reached_end;}
      changed_.notify_all();
    } catch(...) {
      // A failed native producer may have queued writes before it threw.
      // Drain that thread's stream before publishing the error or freeing data.
      try { backend_.thread_drain(); } catch(...) {}
      { std::lock_guard<std::mutex> lock(mutex_);error_=std::current_exception(); }
      changed_.notify_all();
    }
  }
public:
  OwnedFrontierRing(Backend& backend,std::size_t slots,
      std::uint64_t first,std::uint64_t end,std::uint64_t span,
      std::function<void()> after_publish={},
      bool require_first_return=true,std::size_t publication_quantum=1,
      std::function<void(const std::vector<std::size_t>&)> submit_group={},
      std::function<void(std::size_t)> claude_prepare={},std::function<void()> claude_flush={})
      :backend_(backend),state_(slots,State::free),ready_(slots),
       first_(first),end_(end),span_(span),next_(first),
       after_publish_(std::move(after_publish)),publication_quantum_(publication_quantum),
       require_first_return_(require_first_return),submit_group_(std::move(submit_group)),
       claude_prepare_(std::move(claude_prepare)),claude_flush_(std::move(claude_flush)) {
    if((claude_prepare_ || claude_flush_) && (!claude_prepare_ || !claude_flush_ || publication_quantum_<2 ||
        publication_quantum_*2>slots || require_first_return_ || !submit_group_))
      throw std::runtime_error("Claude group batch needs both hooks, a group submitter and two groups of slots");
    if(slots<2 || slots>64 || !span || first>=end || (end-first)%span)
      throw std::runtime_error("continuous ring invalid owned domain");
    if(!publication_quantum_ || publication_quantum_>slots ||
       (publication_quantum_>1 && (require_first_return_ || !submit_group_)))
      throw std::runtime_error("group publication would deadlock or lack submitted events");
    worker_=std::thread([this]{run();});
  }
  OwnedFrontierRing(const OwnedFrontierRing&)=delete;
  ~OwnedFrontierRing(){try{finish();}catch(...){}}
  Packet& take(std::uint64_t expected) {
    std::size_t slot;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      const auto wait=std::chrono::steady_clock::now();
      changed_.wait(lock,[&]{return error_ || head_!=tail_ || exhausted_ || stop_;});
      metrics_.consumer_no_ready_ms+=ms(wait);
      if(error_)std::rethrow_exception(error_);
      if(head_==tail_)throw std::runtime_error("continuous ring exhausted or stopped");
      slot=ready_[head_%state_.size()];
      if(state_[slot]!=State::ready || expected!=first_+metrics_.borrowed*span_)
        throw std::runtime_error("continuous ring wrong prefix or ownership");
      ++head_;
      state_[slot]=State::borrowed; ++metrics_.borrowed;
    }
    return backend_.wait_ready(slot,expected,span_);
  }
  Packet* try_take(std::uint64_t expected) {
    std::size_t slot;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if(error_)std::rethrow_exception(error_);
      if(expected!=first_+metrics_.borrowed*span_)
        throw std::runtime_error("continuous opportunistic borrow wrong prefix");
      if(head_==tail_){++metrics_.nonblocking_empty;return nullptr;}
      slot=ready_[head_%state_.size()];
      if(state_[slot]!=State::ready)
        throw std::runtime_error("continuous opportunistic borrow wrong ownership");
      ++head_;state_[slot]=State::borrowed;
      ++metrics_.borrowed;++metrics_.nonblocking_borrowed;
    }
    // Backend contract: publication supplies a valid submitted handle.
    // wait_ready owns the device dependency; host receipt completion is NOT
    // required here. Actual last-reader completion still governs slot reuse.
    return &backend_.wait_ready(slot,expected,span_);
  }
  void give_back(Packet& packet) {
    // No ring lock while calling CUDA/backend; slot is still borrowed.
    const auto slot=backend_.index(packet);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if(slot>=state_.size() || state_[slot]!=State::borrowed)
        throw std::runtime_error("continuous ring duplicate/unowned return");
    }
    backend_.return_after_reads(packet);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      state_[slot]=State::free; ++metrics_.returned; first_returned_=true;
    }
    changed_.notify_all();
  }
  Metrics finish() {
    {std::lock_guard<std::mutex> lock(mutex_);stop_=true;}
    changed_.notify_all();
    if(worker_.joinable())worker_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    if(error_)std::rethrow_exception(error_);
    if(metrics_.borrowed!=metrics_.returned)
      throw std::runtime_error("continuous ring borrower did not close read ownership");
    metrics_.discarded=metrics_.produced-metrics_.returned;
    return metrics_;
  }
};
}
