#pragma once
// Restricted, independent alternative for native (4B,8B] all-seven calendars.
// Exact finite rotation cells replace repeated seven-phase reconstruction.
// Prime/inverse certification, GPU lease and full bitmap gate remain external.
#include <cstdint>
#ifdef __CUDACC__
#define R64_HD __host__ __device__
#else
#define R64_HD
#endif
namespace riecoin_cyclic_affine_carrier {
constexpr std::uint64_t span=std::uint64_t(1)<<28,mask=span-1,minimum_prime=4000000000ull,maximum_prime=8000000000ull;
constexpr unsigned maximum_tag=0x0fffffffu;
struct Payload{std::uint64_t lo{},hi{};};
static_assert(sizeof(Payload)==16,"One exact cyclic carrier, unchanged physical payload");
struct View{std::uint64_t prime{},inverse{},hit{},step{};unsigned member{},tag{},cell{},direction{};};
struct Step{Payload next{};std::uint64_t hits[7]{};unsigned mask{},delay{};};
inline constexpr unsigned char host_numerator[17]={0,1,1,1,1,1,1,2,1,2,3,1,3,2,3,4,1};
#ifdef __CUDACC__
static __device__ __constant__ unsigned char device_numerator[17]={0,1,1,1,1,1,1,2,1,2,3,1,3,2,3,4,1};
#endif
inline constexpr unsigned char host_denominator[17]={1,10,9,8,7,6,5,9,4,7,10,3,8,5,7,9,2};
#ifdef __CUDACC__
static __device__ __constant__ unsigned char device_denominator[17]={1,10,9,8,7,6,5,9,4,7,10,3,8,5,7,9,2};
#endif
inline constexpr unsigned char host_coefficients[7]={0,1,3,4,6,9,10};
#ifdef __CUDACC__
static __device__ __constant__ unsigned char device_coefficients[7]={0,1,3,4,6,9,10};
#endif
inline constexpr unsigned char host_next_member[16][7]={{1,2,3,4,5,6,0},{6,2,3,4,5,0,1},{5,6,3,4,0,1,2},{1,5,3,4,0,6,2},{1,5,6,4,0,2,3},{4,2,5,6,1,3,0},{6,4,3,5,2,0,1},{5,6,3,0,2,1,4},{3,5,0,1,6,4,2},{3,5,6,1,2,4,0},{6,5,0,1,2,4,3},{2,3,4,6,5,1,0},{2,5,4,6,1,3,0},{6,4,1,5,3,0,2},{2,4,6,5,3,0,1},{5,6,1,0,3,2,4}};
#ifdef __CUDACC__
static __device__ __constant__ unsigned char device_next_member[16][7]={{1,2,3,4,5,6,0},{6,2,3,4,5,0,1},{5,6,3,4,0,1,2},{1,5,3,4,0,6,2},{1,5,6,4,0,2,3},{4,2,5,6,1,3,0},{6,4,3,5,2,0,1},{5,6,3,0,2,1,4},{3,5,0,1,6,4,2},{3,5,6,1,2,4,0},{6,5,0,1,2,4,3},{2,3,4,6,5,1,0},{2,5,4,6,1,3,0},{6,4,1,5,3,0,2},{2,4,6,5,3,0,1},{5,6,1,0,3,2,4}};
#endif
inline constexpr unsigned char host_previous_member[16][7]={{6,0,1,2,3,4,5},{5,6,1,2,3,4,0},{4,5,6,2,3,0,1},{4,0,6,2,3,1,5},{4,0,5,6,3,1,2},{6,4,1,5,0,2,3},{5,6,4,2,1,3,0},{3,5,4,2,6,0,1},{2,3,6,0,5,1,4},{6,3,4,0,5,1,2},{2,3,4,6,5,1,0},{6,5,0,1,2,4,3},{6,4,0,5,2,1,3},{5,2,6,4,1,3,0},{5,6,0,4,1,3,2},{3,2,5,4,6,0,1}};
#ifdef __CUDACC__
static __device__ __constant__ unsigned char device_previous_member[16][7]={{6,0,1,2,3,4,5},{5,6,1,2,3,4,0},{4,5,6,2,3,0,1},{4,0,6,2,3,1,5},{4,0,5,6,3,1,2},{6,4,1,5,0,2,3},{5,6,4,2,1,3,0},{3,5,4,2,6,0,1},{2,3,6,0,5,1,4},{6,3,4,0,5,1,2},{2,3,4,6,5,1,0},{6,5,0,1,2,4,3},{6,4,0,5,2,1,3},{5,2,6,4,1,3,0},{5,6,0,4,1,3,2},{3,2,5,4,6,0,1}};
#endif
inline constexpr unsigned char host_quotient[16][11]={{0,0,0,0,0,0,0,0,0,0,0},{0,0,0,0,0,0,0,0,0,0,1},{0,0,0,0,0,0,0,0,0,1,1},{0,0,0,0,0,0,0,0,1,1,1},{0,0,0,0,0,0,0,1,1,1,1},{0,0,0,0,0,0,1,1,1,1,1},{0,0,0,0,0,1,1,1,1,1,2},{0,0,0,0,0,1,1,1,1,2,2},{0,0,0,0,1,1,1,1,2,2,2},{0,0,0,0,1,1,1,2,2,2,2},{0,0,0,0,1,1,1,2,2,2,3},{0,0,0,1,1,1,2,2,2,3,3},{0,0,0,1,1,1,2,2,3,3,3},{0,0,0,1,1,2,2,2,3,3,4},{0,0,0,1,1,2,2,3,3,3,4},{0,0,0,1,1,2,2,3,3,4,4}};
#ifdef __CUDACC__
static __device__ __constant__ unsigned char device_quotient[16][11]={{0,0,0,0,0,0,0,0,0,0,0},{0,0,0,0,0,0,0,0,0,0,1},{0,0,0,0,0,0,0,0,0,1,1},{0,0,0,0,0,0,0,0,1,1,1},{0,0,0,0,0,0,0,1,1,1,1},{0,0,0,0,0,0,1,1,1,1,1},{0,0,0,0,0,1,1,1,1,1,2},{0,0,0,0,0,1,1,1,1,2,2},{0,0,0,0,1,1,1,1,2,2,2},{0,0,0,0,1,1,1,2,2,2,2},{0,0,0,0,1,1,1,2,2,2,3},{0,0,0,1,1,1,2,2,2,3,3},{0,0,0,1,1,1,2,2,3,3,3},{0,0,0,1,1,2,2,2,3,3,4},{0,0,0,1,1,2,2,3,3,3,4},{0,0,0,1,1,2,2,3,3,4,4}};
#endif
R64_HD inline unsigned coefficient(unsigned j){
#if defined(__CUDA_ARCH__)
 return device_coefficients[j];
#else
 return host_coefficients[j];
#endif
}
R64_HD inline unsigned boundary(unsigned i,bool denominator){
#if defined(__CUDA_ARCH__)
 return denominator?device_denominator[i]:device_numerator[i];
#else
 return denominator?host_denominator[i]:host_numerator[i];
#endif
}
R64_HD inline unsigned successor(unsigned cell,unsigned member,bool forward){
#if defined(__CUDA_ARCH__)
 return forward?device_next_member[cell][member]:device_previous_member[cell][member];
#else
 return forward?host_next_member[cell][member]:host_previous_member[cell][member];
#endif
}
R64_HD inline unsigned quotient(unsigned cell,unsigned delta){
#if defined(__CUDA_ARCH__)
 return device_quotient[cell][delta];
#else
 return host_quotient[cell][delta];
#endif
}
R64_HD inline bool in_cell(std::uint64_t v,std::uint64_t p,unsigned cell){
 return cell<16 && v*boundary(cell,true)>p*boundary(cell,false)
   && v*boundary(cell+1,true)<p*boundary(cell+1,false);
}
R64_HD inline bool classify(std::uint64_t v,std::uint64_t p,unsigned&cell){
 unsigned lo=0,hi=16;
 while(lo+1<hi){const unsigned mid=(lo+hi)/2;if(v*boundary(mid,true)>p*boundary(mid,false))lo=mid;else hi=mid;}
 if(!in_cell(v,p,lo))return false;cell=lo;return true;
}
R64_HD inline std::uint64_t add(std::uint64_t a,std::uint64_t b,std::uint64_t p){const auto s=a+b;return s>=p?s-p:s;}
R64_HD inline std::uint64_t sub(std::uint64_t a,std::uint64_t b,std::uint64_t p){return a>=b?a-b:a+p-b;}
R64_HD inline unsigned gap(unsigned j){return j==1||j==3||j==6?2:j==5?6:4;}
R64_HD inline std::uint64_t gap_step(unsigned j,std::uint64_t iv,std::uint64_t p){const auto d2=add(iv,iv,p);if(gap(j)==2)return d2;const auto d4=add(d2,d2,p);return gap(j)==4?d4:add(d2,d4,p);}
R64_HD inline bool pack(std::uint64_t p,std::uint64_t iv,std::uint64_t hit,unsigned member,unsigned tag,Payload&out){
 if(p<=minimum_prime||p>maximum_prime||!(p&1)||!iv||iv>=p||hit>=span||member>=7||tag>maximum_tag)return false;
 const auto u=add(iv,iv,p);const bool direction=u>p/2;const auto v=direction?p-u:u;unsigned cell=0;
 if(!v||v>p/2||v>0xffffffffull||!classify(v,p,cell))return false;
 Payload t;t.lo=(p-minimum_prime)|(v<<32);t.hi=hit|(std::uint64_t(member)<<28)|(std::uint64_t(direction)<<31)|(std::uint64_t(cell)<<32)|(std::uint64_t(tag)<<36);
 out=t;return true;
}
R64_HD inline bool unpack(Payload payload,unsigned tag,View&out){
 View v;v.prime=minimum_prime+(payload.lo&0xffffffffull);v.step=payload.lo>>32;v.hit=payload.hi&mask;
 v.member=unsigned((payload.hi>>28)&7);v.direction=unsigned((payload.hi>>31)&1);v.cell=unsigned((payload.hi>>32)&15);v.tag=unsigned(payload.hi>>36);
 if(v.prime<=minimum_prime||v.prime>maximum_prime||!(v.prime&1)||!v.step||v.step>v.prime/2||v.member>=7||v.tag!=tag||tag>maximum_tag||!in_cell(v.step,v.prime,v.cell))return false;
 const auto u=v.direction?v.prime-v.step:v.step;v.inverse=(u&1)?(u+v.prime)/2:u/2;
 out=v;return true;
}
R64_HD inline bool seed(std::uint64_t p,std::uint64_t iv,std::uint64_t phase0,unsigned tag,Payload&out,unsigned&delay){
 if(phase0>=p)return false;Payload probe;if(!pack(p,iv,0,0,tag,probe))return false;
 auto phase=phase0,nearest=phase0;unsigned selected=0;
 for(unsigned j=1;j<7;++j){phase=sub(phase,gap_step(j,iv,p),p);if(phase<nearest){nearest=phase;selected=j;}}
 const unsigned skip=unsigned(nearest>>28);if(skip>=30)return false;
 // Preserve the validated immutable p/step/cell/direction/tag bits.
 Payload value=probe;value.hi=(probe.hi&~std::uint64_t(0x7fffffffu))|(nearest&mask)|(std::uint64_t(selected)<<28);
 out=value;delay=skip;return true;
}
R64_HD inline bool advance(Payload payload,unsigned expected_tag,Step&out){
 View v;if(!unpack(payload,expected_tag,v))return false;
 Step r;unsigned member=v.member,nextMember=v.member;std::uint64_t at=v.hit,nextAt=0;bool found=false;
 // Each of the seven phases is visited once in increasing order. Only the
 // gap multiplication is needed: quotient is constant inside the open cell.
 for(unsigned k=0;k<7;++k){
  r.hits[member]=at;if(at<span)r.mask|=1u<<member;else if(!found){found=true;nextAt=at;nextMember=member;}
  const unsigned next=successor(v.cell,member,v.direction!=0);
  const int delta=v.direction?int(coefficient(next))-int(coefficient(member)):int(coefficient(member))-int(coefficient(next));
  const unsigned magnitude=unsigned(delta<0?-delta:delta);
  if(!magnitude||magnitude>10)return false;
  const auto product=std::uint64_t(magnitude)*v.step;
  const auto q=std::uint64_t(quotient(v.cell,magnitude))*v.prime;
  if(product<=q||product-q>=v.prime)return false;
  const auto positive=product-q,spacing=delta<0?v.prime-positive:positive;
  at+=spacing;member=next;
  // A forged non-nearest state is rejected instead of silently reordered.
  if(k<6&&at>=v.prime)return false;
 }
 if(member!=v.member||at!=v.hit+v.prime||!r.mask)return false;
 if(!found){nextAt=at;nextMember=v.member;}
 r.delay=unsigned(nextAt>>28);if(!r.delay||r.delay>30)return false;
 r.next=payload;r.next.hi=(payload.hi&~std::uint64_t(0x7fffffffu))|(nextAt&mask)|(std::uint64_t(nextMember)<<28);
 out=r;return true;
}
}
#undef R64_HD

