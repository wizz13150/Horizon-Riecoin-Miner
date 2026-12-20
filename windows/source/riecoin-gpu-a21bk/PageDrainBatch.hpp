#pragma once
#include "PageEffort.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace riecoin_r223_axis {
// Host metadata only. One CUDA stream orders all page-buffer uses already.
// The caller's real stream drain MUST succeed before any page is receipted.
// https://docs.nvidia.com/cuda/archive/12.8.1/cuda-c-programming-guide/index.html#streams
class PageDrainBatch {
  struct Page{std::uint64_t first;unsigned odds;};
  std::array<Page,64> pages_{};
  unsigned cadence_,count_{};
public:
  static unsigned parse(const char* value){
    if(!value)return 1;
    if(!*value||*value=='0')throw std::invalid_argument("R223 drain cadence canonical1..64");
    unsigned n=0;
    for(const char* p=value;*p;++p){
      if(*p<'0'||*p>'9'||n>64)throw std::invalid_argument("R223 drain cadence digits");
      n=n*10+unsigned(*p-'0');if(n>64)throw std::invalid_argument("R223 drain cadence max64");
    }
    return n;
  }
  explicit PageDrainBatch(unsigned cadence):cadence_(cadence){
    if(!cadence||cadence>64)throw std::invalid_argument("R223 drain cadence range");
  }
  void append(std::uint64_t first,unsigned odds){
    if(!odds||!(first&1)||count_>=cadence_||
       std::uint64_t(odds-1)>(std::numeric_limits<std::uint64_t>::max()-first)/2)
      throw std::invalid_argument("R223 queued page geometry");
    if(count_){const auto last=pages_[count_-1];
      if(last.first>std::numeric_limits<std::uint64_t>::max()-2*std::uint64_t(last.odds)||
         first!=last.first+2*std::uint64_t(last.odds))
        throw std::invalid_argument("R223 queued page discontinuity");
    }
    pages_[count_++]={first,odds};
  }
  bool full()const{return count_==cadence_;}
  unsigned pending()const{return count_;}
  template<class Drain,class Elapsed>
  bool finish(riecoin_r213::PageEffort& effort,Drain drain,Elapsed elapsed){
    if(!count_)return false;
    drain(); // Must be the actual checked cudaStreamSynchronize(stream_).
    const double actual_elapsed_ms=elapsed();
    bool stop=false;
    for(unsigned i=0;i<count_;++i)
      stop=effort.completed(pages_[i].first,pages_[i].odds,actual_elapsed_ms)||stop;
    // Even if the first completed page crossed the time budget, every queued
    // page has really completed. Account the ENTIRE batch, never drop effort.
    count_=0;
    return stop;
  }
};
}
