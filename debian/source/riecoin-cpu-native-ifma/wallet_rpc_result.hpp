#pragma once
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>

namespace WalletRpc {
enum class SubmissionOutcome { Accepted, Rejected, Unknown };
// Bitcoin/Riecoin CompactSize: the width marker precedes little-endian bytes.
inline std::string compactSizeHex(std::uint64_t count) {
 const unsigned bytes=count<253?1:count<=0xffff?2:count<=0xffffffffULL?4:8;
 std::string result=bytes==1?"":bytes==2?"fd":bytes==4?"fe":"ff";
 constexpr char hex[]="0123456789abcdef";
 for(unsigned i=0;i<bytes;++i){const unsigned byte=(count>>(8*i))&255;result+=hex[byte>>4];result+=hex[byte&15];}
 return result;
}
// The transport has already matched the response ID. JSON-RPC2 success may
// omit error; neither an empty object nor a missing result confirms a block.
inline SubmissionOutcome classifySubmission(const nlohmann::json& reply) {
 if(!reply.is_object())return SubmissionOutcome::Unknown;
 if(reply.contains("error")&&!reply["error"].is_null()) {
  if(reply.value("jsonrpc",nlohmann::json())=="2.0"&&reply.contains("result"))return SubmissionOutcome::Unknown;
  if(reply.contains("result")&&!reply["result"].is_null())return SubmissionOutcome::Unknown;
  const auto& error=reply["error"];
  return error.is_object()&&error.contains("code")&&error["code"].is_number_integer()&&
   error.contains("message")&&error["message"].is_string() ?
   SubmissionOutcome::Rejected:SubmissionOutcome::Unknown;
 }
 if(!reply.contains("result"))return SubmissionOutcome::Unknown;
 if(reply["result"].is_null())return SubmissionOutcome::Accepted;
 return reply["result"].is_string()?SubmissionOutcome::Rejected:SubmissionOutcome::Unknown;
}
}
