#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace riecoin_continuous {
// Actual recorded event windows, never an active-SM/occupancy estimate.
// Overlap is charged once on a shared device event clock. Producer/consumer
// windows may include scheduler interference; don't sum them as wall time.
struct EventWindow {
  std::uint64_t sequence{},origin{},entered{};
  double producer_begin{},producer_end{},ready{},consumer_begin{},
         prp_begin{},prp_end{},consumer_end{};
};
struct TimelineSummary {
  std::uint64_t frames{},entered{};
  double span_ms{},producer_union_ms{},consumer_union_ms{},prp_union_ms{},
         producer_consumer_overlap_ms{},no_producer_or_consumer_window_ms{},
         ready_to_consumer_sum_ms{},ready_to_consumer_max_ms{};
};
inline double covered(std::vector<std::pair<double,double>> intervals) {
  if(intervals.empty())return 0;
  std::sort(intervals.begin(),intervals.end());
  double total=0,begin=intervals[0].first,end=intervals[0].second;
  for(std::size_t i=1;i<intervals.size();++i) {
    if(intervals[i].first<=end)end=std::max(end,intervals[i].second);
    else {total+=end-begin;begin=intervals[i].first;end=intervals[i].second;}
  }
  return total+end-begin;
}
inline TimelineSummary summarize(const std::vector<EventWindow>& windows) {
  TimelineSummary s;
  std::vector<std::pair<double,double>> producer,consumer,prp,both;
  double begin=INFINITY,end=0;
  std::uint64_t previous_sequence=0;
  for(const auto& w:windows) {
    for(auto v:{w.producer_begin,w.producer_end,w.ready,w.consumer_begin,
                w.prp_begin,w.prp_end,w.consumer_end})
      if(!std::isfinite(v)||v<0)throw std::runtime_error("invalid GPU event timestamp");
    if(w.sequence<=previous_sequence || w.producer_begin>w.producer_end ||
       w.producer_end>w.ready || w.ready>w.consumer_begin ||
       w.consumer_begin>w.prp_begin || w.prp_begin>w.prp_end ||
       w.prp_end>w.consumer_end || UINT64_MAX-s.entered<w.entered)
      throw std::runtime_error("GPU event chronology or count violated");
    previous_sequence=w.sequence;
    ++s.frames;s.entered+=w.entered;
    producer.emplace_back(w.producer_begin,w.producer_end);
    consumer.emplace_back(w.consumer_begin,w.consumer_end);
    prp.emplace_back(w.prp_begin,w.prp_end);
    both.emplace_back(w.producer_begin,w.producer_end);
    both.emplace_back(w.consumer_begin,w.consumer_end);
    begin=std::min(begin,w.producer_begin);end=std::max(end,w.consumer_end);
    const auto residence=w.consumer_begin-w.ready;
    s.ready_to_consumer_sum_ms+=residence;
    s.ready_to_consumer_max_ms=std::max(s.ready_to_consumer_max_ms,residence);
  }
  if(windows.empty())return s;
  s.span_ms=end-begin;
  s.producer_union_ms=covered(producer);
  s.consumer_union_ms=covered(consumer);
  s.prp_union_ms=covered(prp);
  const auto united=covered(both);
  s.producer_consumer_overlap_ms=std::max(0.0,s.producer_union_ms+s.consumer_union_ms-united);
  s.no_producer_or_consumer_window_ms=std::max(0.0,s.span_ms-united);
  return s;
}
}
