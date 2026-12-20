#pragma once
#include <cuda_runtime.h>
#include <cstdint>
namespace a20 {
struct Ticket {
    unsigned *ready;
    unsigned long long *stats;
    unsigned width,verify;
    const unsigned *proof;
};
struct Worker;
Worker* start(const unsigned*,const unsigned*,unsigned,bool,bool);
void finish(Worker*);
struct Preview {
    unsigned *numbers,*prefix,width;
};
Preview buffer(Worker*);
void stage(Worker*,unsigned long long);
Ticket claim(Worker*,unsigned long long);
enum Actor : unsigned { Producer, Consumer, Tail };
void enter(Actor);
void leave(Actor);
void dense_fence(Actor);
void probe();
using Dispatch=cudaError_t(*)(const void*,std::uint8_t*,const unsigned*,const unsigned*,unsigned,cudaStream_t,Ticket);
#define A20_DECL(fn) cudaError_t fn(const void*,std::uint8_t*,const unsigned*,const unsigned*,unsigned,cudaStream_t,Ticket)
A20_DECL(dense36);
A20_DECL(dense38);
A20_DECL(dense40);
A20_DECL(dense20);
A20_DECL(dense22);
A20_DECL(dense24);
A20_DECL(dense26);
A20_DECL(dense28);
A20_DECL(dense30);
A20_DECL(dense32);
A20_DECL(dense34);
#undef A20_DECL
// Same single current job as rlow_batch_producer::a16::pipe.
inline Worker* current=nullptr;
inline bool shadow=false;
struct Session {
    Session(const unsigned* base,const unsigned* wheel,unsigned stride,bool verify,bool passive) {
        shadow=passive;
        if(base)current=start(base,wheel,stride,verify,passive);
    }
    void close() {
        auto* p=current;
        current=nullptr;
        shadow=false;
        if(p)finish(p);
    }
    ~Session() {
        // Only reached with an active worker on exceptional engine unwind.
        // No success receipt is used from such a run.
        if(current)try { close(); } catch(...) {}
    }
};
}
