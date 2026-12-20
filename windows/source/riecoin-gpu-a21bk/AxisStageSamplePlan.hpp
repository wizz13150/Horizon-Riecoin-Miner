#pragma once
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace riecoin_axis_timing {
enum class Edge:unsigned{Begin,Roots,Sieve,LargeSieve,Pack,Prepared,Struck,Count};
constexpr unsigned edge_count=unsigned(Edge::Count);
struct Sample{std::uint64_t first,last;unsigned odds,range;};
// Metadata only: this class DOES NOT prove completion of a CUDA operation.
// CUDA elapsed-time queries and the original checked stream drain remain the
// physical proof. One sample per real drain batch, never one overwritten event
// per page and never an additional synchronization in the productive loop.
class Plan{
 bool pending_{},recording_{};unsigned next_{};Sample sample_{};
 std::uint64_t pages_{},completed_{};
public:
 bool begin_page(std::uint64_t first,unsigned odds,unsigned range){
  if(!odds||odds>(1u<<22)||!(first&1)||
     std::uint64_t(odds-1)>(std::numeric_limits<std::uint64_t>::max()-first)/2)
   throw std::logic_error("axis timing page geometry");
  if(recording_)throw std::logic_error("axis timing missing stage before next page");
  ++pages_;
  if(pending_)return false;
  sample_={first,first+2*std::uint64_t(odds-1),odds,range};
  pending_=recording_=true;next_=0;return true;
 }
 bool mark(Edge edge){
  if(!recording_)return false;
  if(unsigned(edge)!=next_||next_>=edge_count)
   throw std::logic_error("axis timing stage order/duplicate");
  ++next_;if(next_==edge_count)recording_=false;return true;
 }
 bool pending()const{return pending_;}
 bool complete()const{return pending_&&!recording_&&next_==edge_count;}
 const Sample& sample()const{
  if(!pending_)throw std::logic_error("axis timing no sample");return sample_;
 }
 void retire_completed_sample(){
  if(!complete())throw std::logic_error("axis timing incomplete retirement");
  pending_=false;++completed_;
 }
 std::uint64_t pages()const{return pages_;}
 std::uint64_t samples()const{return completed_;}
};
}
