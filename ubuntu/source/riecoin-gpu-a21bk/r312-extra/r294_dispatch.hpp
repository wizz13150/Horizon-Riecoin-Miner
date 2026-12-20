#pragma once
#include "r347_width.hpp"
#include "r289_sos_launch.hpp"
#include "r294_sos_launch.hpp"
extern "C" cudaError_t riecoin_a99b_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
namespace r294 {inline bool enabled=true;}
// Claude : test du premier membre sur 36 mots (claude36/claude36-kernel.cu), choisi par travail quand la borne tient en 1148 bits.
namespace claude36 {inline bool requested=false;inline bool dense=false;inline bool members=false;}
// Claude : noyaux a largeur exacte 38 et 40 mots (claude38/, claude40/). dense et members valent 0 (aucun), 38 ou 40.
// choose(bits) : auto = Codex 38 mots jusqu a 1184 bits, claude38 jusqu a 1212, claude40 jusqu a 1276 ;
// c38 / c40 = forcer ce noyau des que le nombre y tient (preuves d exactitude et mesures).
namespace claudew {inline unsigned dense=0u;inline unsigned members=0u;
inline unsigned choose(unsigned bits){const char* e=std::getenv("ASTRA_CLAUDE_TEST_WORDS");if(!e)return 0u;
 if(!std::strcmp(e,"c40"))return bits<=1276u?40u:0u;
 if(!std::strcmp(e,"c38"))return bits<=1212u?38u:0u;
 if(!std::strcmp(e,"auto")){if(bits<=636u)return 20u;if(bits<=700u)return 22u;if(bits<=764u)return 24u;if(bits<=828u)return 26u;if(bits<=892u)return 28u;if(bits<=956u)return 30u;if(bits<=1020u)return 32u;if(bits<=1084u)return 34u;return bits<=1148u?0u:(bits<=1184u?0u:(bits<=1212u?38u:(bits<=1276u?40u:0u)));}
 return 0u;}}
extern "C" cudaError_t riecoin_claude38_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude38_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude40_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude40_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude36_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude36_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude20_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude20_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude22_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude22_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude24_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude24_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude26_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude26_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude28_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude28_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude30_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude30_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude32_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude32_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude34_launch_oracle(const void*,std::uint8_t*,std::uint32_t*,std::uint32_t,cudaStream_t);
extern "C" cudaError_t riecoin_claude34_launch_dense(const void*,std::uint8_t*,
    const std::uint32_t*,const std::uint32_t*,std::uint32_t,cudaStream_t);
inline cudaError_t r294_dense_dispatch(const void* candidates,std::uint8_t* verdicts,
    const std::uint32_t* slots,const std::uint32_t* total,std::uint32_t capacity,cudaStream_t stream){
  if(claudew::dense==40u)return riecoin_claude40_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==20u)return riecoin_claude20_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==22u)return riecoin_claude22_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==24u)return riecoin_claude24_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==26u)return riecoin_claude26_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==28u)return riecoin_claude28_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==30u)return riecoin_claude30_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==32u)return riecoin_claude32_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==34u)return riecoin_claude34_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  if(claudew::dense==38u)return riecoin_claude38_launch_dense(candidates,verdicts,slots,total,capacity,stream);
#ifdef RIECOIN_R347_WIDTH_LAB
  if(r347::dense_wide)return riecoin_r347_launch_dense(candidates,verdicts,slots,total,capacity,stream);
#endif
  if(claude36::dense)return riecoin_claude36_launch_dense(candidates,verdicts,slots,total,capacity,stream);
  return r294::enabled?riecoin_r294_launch_dense(candidates,verdicts,slots,total,capacity,stream):
    riecoin_r289_launch_dense(candidates,verdicts,slots,total,capacity,stream);
}
inline cudaError_t r294_member_dispatch(const void* candidates,std::uint8_t* verdicts,
    std::uint32_t* residues,std::uint32_t count,cudaStream_t stream){
  if(claudew::members==40u)return riecoin_claude40_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==20u)return riecoin_claude20_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==22u)return riecoin_claude22_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==24u)return riecoin_claude24_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==26u)return riecoin_claude26_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==28u)return riecoin_claude28_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==30u)return riecoin_claude30_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==32u)return riecoin_claude32_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==34u)return riecoin_claude34_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claudew::members==38u)return riecoin_claude38_launch_oracle(candidates,verdicts,residues,count,stream);
  if(claude36::dense&&claude36::members)return riecoin_claude36_launch_oracle(candidates,verdicts,residues,count,stream);
  return r294::enabled?riecoin_r294_launch_oracle(candidates,verdicts,residues,count,stream):
    riecoin_a99b_launch_oracle(candidates,verdicts,residues,count,stream);
}
