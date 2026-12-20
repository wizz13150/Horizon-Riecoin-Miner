#pragma once
// Own exact sparse-event container. Fixed 16KiB slabs are recycled globally,
// not grown/copied independently for every future segment. No dropped events.
#include <cstdint>
#include <memory>
#include <vector>
#include <stdexcept>
class NativeHitBuckets {
 struct Block {Block* next=nullptr;uint32_t used=0;uint64_t hits[2048];};
 std::vector<Block*> heads,tails;
 std::vector<std::unique_ptr<Block>> owned;
 Block* freeHead=nullptr;
 uint64_t reused=0;
 Block* take(){
  Block* b;
  if(freeHead){b=freeHead;freeHead=b->next;++reused;}
  else {owned.emplace_back(new Block);b=owned.back().get();}
  b->next=nullptr;b->used=0;return b;
 }
 void recycle(Block* b){b->next=freeHead;freeHead=b;}
 void recycleChain(Block* b){while(b){auto next=b->next;recycle(b);b=next;}}
 public:
 void resize(size_t n){clear();heads.assign(n,nullptr);tails.assign(n,nullptr);}
 void clear(){for(auto b:heads)recycleChain(b);for(auto& b:heads)b=nullptr;for(auto& b:tails)b=nullptr;}
 void push(size_t segment,uint32_t root,uint32_t prime){
  if(segment>=heads.size())throw std::runtime_error("Sparse hit segment out of range");
  auto b=tails[segment];
  if(!b || b->used==2048){auto next=take();if(b)b->next=next;else heads[segment]=next;tails[segment]=b=next;}
  b->hits[b->used++]=uint64_t(root)|(uint64_t(prime)<<32);
 }
 template<class Visitor> bool drain(size_t segment,Visitor visit){
  auto b=heads.at(segment);heads[segment]=tails[segment]=nullptr;
  while(b){auto next=b->next;
   for(uint32_t i=0;i<b->used;++i){const auto hit=b->hits[i];
    if(!visit(uint32_t(hit),uint32_t(hit>>32))){recycle(b);recycleChain(next);return false;}
   }
   recycle(b);b=next;
  }
  return true;
 }
 size_t bytes()const{return owned.size()*sizeof(Block);}
 uint64_t reuseCount()const{return reused;}
};
