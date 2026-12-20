#pragma once
#include "native_execution_trace.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

namespace NativeTraceRuntime {
using NativeExecutionTrace::Recorder;
struct State {
 std::string path;
 std::unique_ptr<Recorder> recorder;
 std::uint64_t begin=0,end=0;
 bool exported=false;
 explicit State(){
  const char* p=std::getenv("HORIZON_NATIVE_TIMELINE_PATH");if(!p||!*p)return;
  path=p;if(std::ifstream(path,std::ios::binary).good())throw std::invalid_argument("Timeline output already exists; never overwrite evidence");
  auto param=[](const char* name,unsigned fallback,unsigned maximum){const char* p=std::getenv(name);if(!p)return fallback;char* tail=nullptr;auto n=std::strtoul(p,&tail,10);if(!*p||*tail||n>maximum)throw std::invalid_argument("Bounded timeline parameter");return unsigned(n);};
  auto delay=param("HORIZON_NATIVE_TIMELINE_DELAY_S",20,600),duration=param("HORIZON_NATIVE_TIMELINE_SECONDS",10,15);
  if(!duration)throw std::invalid_argument("Timeline duration must be1..15s");
  recorder.reset(new Recorder());begin=NativeExecutionTrace::clockNs()+std::uint64_t(delay)*1000000000;end=begin+std::uint64_t(duration)*1000000000;recorder->start(begin,end);
 }
};
inline State& state(){static State s;return s;}
inline thread_local Recorder::Writer writer;
inline thread_local std::uint64_t context=UINT64_MAX;
inline void bind(std::uint32_t osThread){auto& s=state();if(s.recorder)writer=s.recorder->writer(osThread);}
inline void setContext(std::uint64_t tag){context=tag;}
inline void event(std::uint32_t kind,std::uint32_t edge,std::uint64_t value=0){writer.record(kind,edge,context,value);}
struct Span {std::uint32_t kind;explicit Span(std::uint32_t k):kind(k){event(kind,0);}~Span(){event(kind,1);}};
// Called by the existing low-frequency telemetry owner. Export only after the
// closed window, with all recorder writers quiescent; never worker phase I/O.
inline void poll(){
 auto& s=state();if(!s.recorder||s.exported||NativeExecutionTrace::clockNs()<s.end)return;
 if(!s.recorder->stop())return;
 const auto snapshot=s.recorder->snapshot();std::ofstream out(s.path,std::ios::binary|std::ios::trunc);
 if(!out){s.exported=true;std::cerr<<"NATIVE_TIMELINE_EXPORT_FAIL cannot open owned output\n";return;}
 out<<"{\"schema\":\"native-execution-event-timeline-v1\",\"clock\":\"steady_clock nanosecond units, actual resolution separately qualified\",\"start_ns\":\""<<snapshot.start_ns<<"\",\"end_ns\":\""<<snapshot.end_ns<<"\",\"registration_overflow\":"<<snapshot.registration_overflow
    <<",\"scope\":\"actual source phase boundaries, not continuous instructions or PRP/s interpolation; open boundary spans and missing channels remain censored\",\"channels\":[";
 bool first=true;for(const auto& channel:snapshot.channels){if(!first)out<<',';first=false;out<<"{\"os_tid\":"<<channel.producer<<",\"overflow\":"<<channel.overflow<<",\"outside_window\":"<<channel.outside_window<<",\"events\":[";bool efirst=true;
  for(const auto& e:channel.events){if(!efirst)out<<',';efirst=false;out<<'['<<(e.timestamp_ns-snapshot.start_ns)<<','<<e.kind<<','<<e.edge<<',';if(e.tag==UINT64_MAX)out<<"null";else out<<e.tag;out<<','<<e.value<<']';}out<<"]}";
 }out<<"]}";out.flush();s.exported=true;if(!out)std::cerr<<"NATIVE_TIMELINE_EXPORT_FAIL partial output retained\n";
}
}
