#pragma once
#include "M129RangeCount.hpp"

// Completion of an explicitly selected OFFLINE prefix is distinct from
// elapsed-duration completion and exhaustion of its larger source licence.
// Call only AFTER the real detached pipeline returns with joined readers.
// This predicate never replaces downstream exactness/conservation checks.
namespace m129_finite_prefix {
inline bool complete(const m129_range_count::TimedConfig& config,
 const m129_range_count::Plan& licence,std::uint64_t span,
 std::uint64_t actual_positions,std::uint64_t actual_sources,
 unsigned cli_seconds,bool qualifies,bool device_tail,bool range_derived) noexcept {
 if(!licence.valid()||!device_tail||!range_derived||!span||span>UINT32_MAX)return false;
 const bool qualification=config.qualification_sources==32u&&!config.seconds&&
   !config.fixed_sources&&qualifies&&cli_seconds==30u;
 const bool fixed=config.fixed_sources>=32u&&config.fixed_sources<=65512u&&
   !(config.fixed_sources%8u)&&config.seconds==120u&&!config.qualification_sources&&
   !qualifies&&cli_seconds==120u;
 if(qualification==fixed)return false;
 const std::uint64_t requested=qualification?32u:config.fixed_sources;
 if(requested>=licence.sources||actual_sources!=requested)return false;
 // Bounds above imply this multiplication fits u64. Do not accept missing,
 // extra or partly consumed sources, even when a timer has already elapsed.
 return actual_positions==requested*span;
}
}
