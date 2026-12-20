#pragma once
#include "AffineCaptureGuard.cuh"
#include "EarlyQuorumBound.hpp"
namespace riecoin_r168_bank {
struct Counts {unsigned long long input{},certified{},physical_euler{},divisions{},launches{},oracle_euler{},early_unreachable{},early_raw_positive{};};
// Storage retirement ONLY. The host must hold Snapshot::DurableProof and have
// completed every D2H read before issuing this NEW transition. No Euler/tail
// result, phase4, input-completed count or legacy completion ACK is fabricated.
__global__ void retire_captured_storage(riecoin_owned_bank::Header* h,
 const m129_affine_capture_v1::Receipt* receipts,const std::uint64_t* job_stamp,
 std::uint64_t generation,std::uint64_t lease,std::uint64_t job,unsigned rows){
 if(blockIdx.x||threadIdx.x)return;
 namespace original=m129_affine_capture_v1;namespace bank=riecoin_owned_bank;
 bool ok=h->state==bank::State::sealed&&h->generation==generation&&h->lease==lease&&
  h->pending==0&&h->published==rows&&h->reserved==rows&&h->sources==4&&*job_stamp==job;
 std::uint64_t count=0;
 for(unsigned i=0;i<4;++i){const auto r=receipts[i];
  ok=ok&&r.state==original::FullChecked&&r.mode==unsigned(original::Mode::FullDestinationQualification)&&
   !r.error&&r.job_epoch==job&&r.bank_generation==generation&&r.lease==lease&&
   r.rows==r.count&&r.destination_rows==r.count&&r.words==std::uint64_t(r.count)*40;
  count+=r.count;
 }
 if(!ok||count!=rows){asm volatile("trap;");return;}
 h->state=bank::State::retired;
}
__global__ void compare_with_certified_filter(const riecoin_owned_bank::Header* h,
 const std::uint8_t* flags,const std::uint8_t* oracle,const std::uint8_t* composite,
 const std::uint64_t* divisor,unsigned* mismatches,unsigned long long* compared){
 const unsigned row=blockIdx.x*blockDim.x+threadIdx.x;if(row>=h->published)return;
 // An old Euler pseudoprime may be rejected ONLY with a separately verified
 // proper divisor. All other rows must match the unchanged native oracle.
 const auto expected=composite[row]?0u:unsigned(oracle[row]);
 if(flags[row]>1||oracle[row]>1||flags[row]!=expected||
    (composite[row]&&!divisor[row]))atomicAdd(mismatches,1u);
 atomicAdd(compared,1ull);
}
__global__ void commit_completed_counts(const riecoin_owned_bank::Header* h,
 const unsigned* actual_native_count,const unsigned long long* filter_stats,
 bool qualification,Counts* out){
 if(blockIdx.x||threadIdx.x)return;
 const auto selected=*actual_native_count;
 const auto certified=filter_stats[1];
 if(!riecoin_r220::valid_work_partition(h->published,selected,certified,filter_stats[0],
    filter_stats[2],filter_stats[3],qualification)){asm volatile("trap;");return;}
 out->input+=h->published;out->certified+=certified;out->physical_euler+=selected;
 out->divisions+=filter_stats[0];++out->launches;
 out->early_unreachable+=filter_stats[2];out->early_raw_positive+=filter_stats[3];
 if(qualification)out->oracle_euler+=h->published;
}
} // namespace riecoin_r168_bank
