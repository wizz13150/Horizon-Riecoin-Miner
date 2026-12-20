#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

// Finite mandatory0/1 admission only. This owns NO prime/inverse table and NO
// optional certificate plane. The borrowed uint32 prime array must remain
// immutable/alive until completion/reset. Each initial root is normalized mod p.
// Caller proves primality, P invertibility, N>p and the root's exact N identity.
// Producer binding and seal finish before sequential consumption. This helper
// makes no concurrent producer/consumer or publication/rollback claim.
// Selection is external, never automatic: logical storage=16*primeCount+4*I.
// If every p>=F there is at most one hit/member/domain, so flat4-byte hits cost
// <=8*primeCount and this calendar is usually the worse representation. Require
// substantial repeated hits/resident-list pressure; charge init/seal/link traffic
// and job cancellation of unconsumed future segments before claiming any gain.
class NativeMin5DeepCalendar {
  static constexpr uint32_t nil=UINT32_MAX;
  struct Node { uint32_t root=nil,link=nil; };
  static_assert(sizeof(Node)==8,"Two compact words per mandatory progression");
  enum class Phase { binding,ready,canceled,complete };
  std::vector<Node> nodes_;
  std::vector<uint32_t> heads_;
  const uint32_t* primes_=nullptr;
  uint64_t primeCount_=0,domain_=0,pending_=0,cursor_=0;
  uint32_t segmentSize_=0;
  Phase phase_=Phase::canceled;
  static void need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
public:
  // Invalid/failed reset invalidates the old generation as well. Reset can reuse
  // vector capacities; residentBytes(), not logical node count, reports storage.
  void reset(const uint32_t* primes,uint64_t count,uint64_t F,uint32_t S){
    phase_=Phase::canceled;
    need(F<=(uint64_t(1)<<32)&&S>=64&&S<=(1U<<25)&&!(S&63)&&F%S==0,
        "Deep calendar finite/segment geometry");
    need(count<=uint64_t(nil)/2&&(!count||primes),"Deep calendar node/index binding");
    nodes_.assign(size_t(count*2),Node{});
    heads_.assign(size_t(F/S),nil);
    primes_=primes;primeCount_=count;domain_=F;segmentSize_=S;
    pending_=0;cursor_=0;phase_=Phase::binding;
  }
  void bind(uint64_t primeIndex,unsigned member,uint32_t root){
    need(phase_==Phase::binding&&primeIndex<primeCount_&&member<2,
        "Deep calendar producer phase/index/member");
    const uint32_t p=primes_[primeIndex];
    need(p>=2&&root<p,"Deep calendar unnormalized root/period");
    auto& node=nodes_[size_t(primeIndex*2+member)];
    // Initial normalized roots cannot equal UINT32_MAX for uint32 p, even
    // though a later absolute scheduled hit CAN equal UINT32_MAX at F=2^32.
    need(node.root==nil,"Deep calendar duplicate root binding");
    node.root=root;
  }
  void seal(){
    need(phase_==Phase::binding,"Deep calendar seal phase");
    try{
      for(size_t id=0;id<nodes_.size();++id){auto& node=nodes_[id];
        need(node.root!=nil,"Deep calendar missing mandatory root");
        if(uint64_t(node.root)<domain_){const size_t bucket=node.root/segmentSize_;
          node.link=heads_[bucket];heads_[bucket]=uint32_t(id);++pending_;
        }
      }
      phase_=heads_.empty()?Phase::complete:Phase::ready;
    }catch(...){phase_=Phase::canceled;throw;}
  }
  void cancel()noexcept{phase_=Phase::canceled;}
  bool canceled()const noexcept{return phase_==Phase::canceled;}
  bool complete()const noexcept{return phase_==Phase::complete;}
  uint64_t nextSegment()const noexcept{return cursor_;}
  uint64_t pendingNodes()const noexcept{return pending_;}
  uint64_t residentBytes()const noexcept{
    return uint64_t(nodes_.capacity())*sizeof(Node)+uint64_t(heads_.capacity())*sizeof(uint32_t);
  }
  // reject is exactly CURRENT min5 rejection: 1=rejected, 0=live. It may grow
  // synchronously via emit; pending caller cache writes are not assumed visible.
  // emit(local,index,mandatoryMember) may OR mandatory rejection, never optional
  // certificates. Flush it before candidate packing/publication. Its exceptions,
  // or stop(), invalidate this generation; partial output must NOT be published.
  // Caller keeps optional planes, buffers and work identity alive through consume.
  template<class Emit,class Stop>
  bool consume(uint64_t segment,const uint64_t* reject,Emit emit,Stop stop){
    if(phase_==Phase::canceled)return false;
    need(phase_==Phase::ready&&segment==cursor_&&segment<heads_.size()&&reject,
        "Deep calendar sequential consumer binding");
    try{
      const auto stopped=[&]{return phase_==Phase::canceled||stop();};
      if(stopped()){cancel();return false;}
      const uint64_t begin=segment*uint64_t(segmentSize_),end=begin+segmentSize_;
      uint32_t id=heads_[size_t(segment)];heads_[size_t(segment)]=nil;
      while(id!=nil){
        if(stopped()){cancel();return false;}
        need(size_t(id)<nodes_.size(),"Deep calendar corrupted link");
        auto& node=nodes_[id];const uint32_t following=node.link;
        const uint64_t index=uint64_t(id)/2,p=primes_[index];
        uint64_t hit=node.root;
        need(p>=2&&hit>=begin&&hit<end,"Deep calendar bucket/root identity");
        while(hit<end){
          if(stopped()){cancel();return false;}
          const uint32_t local=uint32_t(hit-begin);
          if(!((reject[local>>6]>>(local&63))&1ULL))emit(local,index,unsigned(id&1));
          hit+=p; // <=(2^32-1)+(2^32-1), intentionally uint64, not root32
        }
        if(stopped()){cancel();return false;}
        node.link=nil;
        if(hit<domain_){
          node.root=uint32_t(hit);const size_t bucket=size_t(hit/segmentSize_);
          need(bucket>segment&&bucket<heads_.size(),"Deep calendar successor outside domain");
          node.link=heads_[bucket];heads_[bucket]=id;
        }else --pending_;
        id=following;
      }
      ++cursor_;
      if(cursor_==heads_.size()){
        need(pending_==0,"Deep calendar unfinished finite domain");phase_=Phase::complete;
      }
      return true;
    }catch(...){cancel();throw;}
  }
};
