#pragma once
#include <cstdint>
#include <limits>
#ifdef __CUDACC__
#define R105_HD __host__ __device__
#else
#define R105_HD
#endif

// Private fixed1153 lab bridge, not a mixed-width production fallback.
// A single stream owns each bank. reserve -> gather -> commit are DISTINCT
// ordered kernels; a CTA's thread0 is not a global gather-completion barrier.
// The source's old read_done lease stays pinned through scatter AND old tails.
namespace riecoin_owned_bank {
enum class State : std::uint32_t { empty, filling, sealed, retired, failed };
struct Header {
  std::uint64_t generation{}, lease{};
  std::uint32_t capacity{}, reserved{}, published{}, sources{}, pending{};
  State state{State::empty};
};
struct SourceTag {
  std::uint64_t generation{}, sequence{}, origin{};
  std::uint32_t slot{}, capacity{};
};
struct Identity {
  SourceTag source{};
  std::uint32_t physical{};
};
struct Ticket {
  std::uint64_t bank_generation{}, lease{};
  SourceTag source{};
  std::uint32_t offset{}, count{}, committed{};
};
template<class N40> struct SourceView {
  const N40* candidates{};
  const std::uint64_t* factors{};
  const std::uint32_t* slots{};
  const std::uint64_t* device_generation{};
  std::uint8_t* verdicts{};
  // Claude : 1 = banque testee par le noyau dense toutes largeurs ; le controle 1153 bits fige ne s'applique plus.
  std::uint32_t any_width{};
};
template<class N40> struct BankView {
  N40* candidates{};
  std::uint64_t* factors{};
  Identity* identities{};
  std::uint32_t* slots{};
  std::uint8_t* verdicts{};
};
R105_HD inline bool same_source(const SourceTag& a,const SourceTag& b) {
  return a.generation==b.generation && a.sequence==b.sequence &&
    a.origin==b.origin && a.slot==b.slot && a.capacity==b.capacity;
}
R105_HD inline bool begin(Header& h,std::uint64_t generation,
                          std::uint64_t lease,std::uint32_t capacity) {
  if((h.state!=State::empty && h.state!=State::retired) || !generation ||
      generation<=h.generation || !lease || !capacity)return false;
  h={generation,lease,capacity,0,0,0,0,State::filling};return true;
}
R105_HD inline bool reserve(Header& h,Ticket& t,SourceTag source,
    std::uint64_t observed_generation,std::uint32_t count,
    std::uint32_t overflow,std::uint32_t bad_prime,std::uint32_t base_overflow) {
  if(h.state!=State::filling || !h.generation || !h.lease || h.pending ||
      h.reserved!=h.published || h.published>h.capacity ||
      !source.generation || !source.sequence || !source.capacity ||
      source.generation!=observed_generation || count>source.capacity ||
      count>h.capacity-h.published || overflow || bad_prime || base_overflow)
    return false;
  // Exactly one in-flight ticket per source generation is a caller invariant.
  // Old ticket storage is reusable only after that source's actual last reader.
  t={h.generation,h.lease,source,h.published,count,0};
  h.reserved+=count;h.pending=1;return true;
}
R105_HD inline bool ticket_in_bank(const Header& h,const Ticket& t) {
  return h.generation==t.bank_generation && h.lease==t.lease &&
    t.offset<=h.capacity && t.count<=h.capacity-t.offset;
}
template<class N40>
R105_HD inline bool whole1153_domain(const N40& n) {
  static_assert(sizeof(N40)==160,"Native N40 storage must be exactly160 bytes");
  return (n._limbs[0]&1u) && n._limbs[36]==1u &&
    !(n._limbs[37]|n._limbs[38]|n._limbs[39]);
}
template<class N40>
R105_HD inline bool gather_word(const Header& h,const Ticket& t,
    const SourceView<N40>& source,const BankView<N40>& bank,std::uint64_t word) {
  if(h.state!=State::filling || h.pending!=1 || t.committed ||
      !ticket_in_bank(h,t) || t.offset!=h.published ||
      h.reserved!=t.offset+t.count || word/40u>=t.count ||
      !source.device_generation || *source.device_generation!=t.source.generation)
    return false;
  const auto row=static_cast<std::uint32_t>(word/40u);
  const auto limb=static_cast<std::uint32_t>(word%40u);
  const auto physical=source.slots[row],destination=t.offset+row;
  // The row's limb0 worker validates the domain once, not40 times. Complete
  // launch coverage and terminal stream success are mandatory before verdicts.
  if(physical>=t.source.capacity || (!limb && !(source.any_width?(source.candidates[physical]._limbs[0]&1u)!=0u:whole1153_domain(source.candidates[physical]))))
    return false; // Unsupported input fails the WHOLE lab, never composite.
  bank.candidates[destination]._limbs[limb]=source.candidates[physical]._limbs[limb];
  if(!limb) {
    bank.factors[destination]=source.factors[physical];
    bank.identities[destination]={t.source,physical};
    bank.slots[destination]=destination;
    bank.verdicts[destination]=0; // Prefill is NOT a computed verdict.
  }
  return true;
}
R105_HD inline bool commit_after_all_gather_readers(Header& h,Ticket& t) {
  if(h.state!=State::filling || h.pending!=1 || t.committed ||
      !ticket_in_bank(h,t) || t.offset!=h.published ||
      h.reserved!=t.offset+t.count)return false;
  h.published=h.reserved;h.pending=0;++h.sources;t.committed=1;return true;
}
R105_HD inline bool seal(Header& h) {
  if(h.state!=State::filling || h.pending || h.reserved!=h.published ||
      h.published>h.capacity || !h.sources)return false;
  h.state=State::sealed;return true;
}
template<class N40>
R105_HD inline bool scatter_row(const Header& h,const Ticket& t,
    const SourceView<N40>& source,const BankView<N40>& bank,std::uint32_t row) {
  // Caller must order this AFTER successful native execution in the same stream.
  // This helper cannot turn a merely prefilled bank into a terminal receipt.
  if(h.state!=State::sealed || !ticket_in_bank(h,t) || !t.committed ||
      row>=t.count || t.offset>h.published || t.count>h.published-t.offset ||
      !source.device_generation || *source.device_generation!=t.source.generation)
    return false;
  const auto dense=t.offset+row;
  const auto identity=bank.identities[dense];
  if(!same_source(identity.source,t.source) || identity.physical>=t.source.capacity ||
      source.slots[row]!=identity.physical || bank.slots[dense]!=dense ||
      bank.factors[dense]!=source.factors[identity.physical] || bank.verdicts[dense]>1u)
    return false;
  source.verdicts[identity.physical]=bank.verdicts[dense];return true;
}
R105_HD inline bool retire_after_last_bank_reader(Header& h,
    std::uint64_t generation,std::uint64_t lease) {
  if(h.state!=State::sealed || h.generation!=generation || h.lease!=lease)return false;
  h.state=State::retired;return true;
}
R105_HD inline void invalidate(Header& h){h.state=State::failed;}
}
#undef R105_HD
