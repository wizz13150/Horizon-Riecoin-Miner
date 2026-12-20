#include "OwnedFrontierRing.hpp"
#include <array>
#include <atomic>
#include <iostream>
#include <limits>
#include <set>

struct Backend {
  struct Packet {
    std::size_t slot{};
    std::uint64_t origin{}, generation{};
    std::array<std::uint64_t,32> identities{};
    std::atomic<bool> last_reads_complete{true};
  };
  std::array<Packet,64> packets;
  std::atomic<std::uint64_t> writes{0},reads{0},fences{0};
  std::uint64_t fail_at=UINT64_MAX;
  std::uint64_t next=1000;
  Backend(){for(std::size_t i=0;i<packets.size();++i)packets[i].slot=i;}
  void thread_enter(){}
  void thread_drain(){}
  void produce(std::size_t i,std::uint64_t origin,std::uint64_t span) {
    if(origin==fail_at)throw std::runtime_error("injected native producer failure");
    auto& p=packets[i];
    if(!p.last_reads_complete.load(std::memory_order_acquire))
      throw std::runtime_error("overwrote a buffer with live last readers");
    if(origin!=next || span!=32)throw std::runtime_error("noncontiguous producer");
    next+=span;p.origin=origin;++p.generation;
    for(std::size_t j=0;j<32;++j)p.identities[j]=origin+j;
    ++writes;
  }
  Packet& wait_ready(std::size_t i,std::uint64_t origin,std::uint64_t) {
    auto& p=packets[i];
    if(p.origin!=origin)throw std::runtime_error("stale generation admitted");
    p.last_reads_complete.store(false,std::memory_order_release);++reads;
    return p;
  }
  std::size_t index(Packet& p)const {
    if(p.slot>=64 || &p!=&packets[p.slot])throw std::runtime_error("foreign packet");
    return p.slot;
  }
  void return_after_reads(Packet& p){p.last_reads_complete.store(true,std::memory_order_release);++fences;}
};
std::uint64_t checks=0,refusals=0;
void require(bool ok){++checks;if(!ok)throw std::runtime_error("conservation assertion");}
template<class F>void refused(F fn){bool rejected=false;try{fn();}catch(const std::runtime_error&){rejected=true;}require(rejected);++refusals;}
int main(){try{
  using Ring=riecoin_continuous::OwnedFrontierRing<Backend>;
  for(auto slots:{2u,4u,8u,16u,32u,64u}) {
    Backend b;
    constexpr std::uint64_t packets=4096;
    Ring ring(b,slots,1000,1000+packets*32,32);
    refused([&]{ring.take(999);}); // refusal must not consume the rightful head
    std::uint64_t sum=0;
    for(std::uint64_t i=0;i<packets;++i) {
      auto& p=ring.take(1000+i*32);
      require(p.origin==1000+i*32);
      for(std::size_t j=0;j<32;++j){require(p.identities[j]==1000+i*32+j);sum+=p.identities[j];}
      ring.give_back(p);
    }
    auto m=ring.finish();
    require(m.produced==packets && m.borrowed==packets && m.returned==packets && m.discarded==0);
    require(b.writes==packets && b.reads==packets && b.fences==packets);
    require(m.highwater<=slots && m.highwater>0);
    const std::uint64_t n=packets*32;
    require(sum==n*1000+n*(n-1)/2);
  }
  for(auto slots:{2u,8u,64u}) {
    Backend b;Ring ring(b,slots,1000,1000+10000*32,32);
    for(std::uint64_t i=0;i<29;++i){auto& p=ring.take(1000+i*32);ring.give_back(p);}
    const auto m=ring.finish();
    require(m.borrowed==29 && m.returned==29 && m.produced==m.returned+m.discarded);
    require(m.discarded<=slots);
  }
  {
    Backend b;Ring ring(b,2,1000,1000+320,32);
    auto& p=ring.take(1000);ring.give_back(p);
    // First return enables the producer; use a deliberately foreign packet,
    // rather than a reused slot whose ownership could legitimately have changed.
    Backend::Packet foreign;foreign.slot=63;
    refused([&]{ring.give_back(foreign);});ring.finish();
  }
  {
    Backend b;b.fail_at=1032;Ring ring(b,4,1000,1320,32);
    auto& p=ring.take(1000);ring.give_back(p);
    refused([&]{ring.take(1032);});
    refused([&]{ring.finish();});
  }
  for(auto slots:{0u,1u,65u}){Backend b;refused([&]{Ring ring(b,slots,1000,1320,32);});}
  {Backend b;refused([&]{Ring ring(b,2,1000,1321,32);});}
  {Backend b;refused([&]{Ring ring(b,2,1000,1320,0);});}
  {Backend b;refused([&]{Ring ring(b,2,1320,1000,32);});}
  std::cout<<"{\"state\":\"PASS\",\"checks\":"<<checks
    <<",\"refusals\":"<<refusals
    <<",\"physical_identities_checked\":786432,\"GPU_execution\":false"
    <<",\"boundary\":\"host ownership/conservation only; CUDA concurrency and miner performance unpaid\"}\n";
  return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
