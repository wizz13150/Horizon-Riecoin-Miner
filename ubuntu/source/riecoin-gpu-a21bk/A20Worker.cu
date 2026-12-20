// Separate TU. The signed A19 kernel publishes 16 answers per completed CTA.
#include "A20Api.cuh"
#include "a20src/integer.hpp"
#include "A20Plan.hpp"
#include "a20src/tensor.cuh"
#include <iostream>
#include <memory>
#include <string>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <cstring>
namespace a20 {
inline void check(cudaError_t e,const char* op) {
    if(e!=cudaSuccess)throw std::runtime_error(std::string("A21 ")+op+": "+cudaGetErrorString(e));
}
__global__ void snapshot(Work w,U stride,const U* input,const U* ref,U lower,Quot qr,Quot* quot) {
    U i=blockDim.x*blockIdx.x+threadIdx.x;
    if(i>=w.count)return;
    const U* row=input+size_t(i)*stride;
    bool valid=(row[0]&1)!=0;
    for(U j=lower;j<stride;++j)valid&=row[j]==ref[j];
    for(U j=0;j<w.words;++j)const_cast<U*>(w.exponent)[j*w.count+i]=valid?row[j]:0;
    w.verdict[i]=0;quot[i]=qr;
}
struct Worker {
    std::mutex lock;
    bool active[3]{},staged=false,verify=false;
    cudaStream_t low{};
    cudaEvent_t idle[3]{},done{};
    L epoch=0,stages=0,probes=0,slices=0,complete=0,discard=0,fences=0,submitted=0;
    U stride=0,remaining=0;
    Plan plan;
    Work w{};
    Preview view{};
    Coeff* c{};
    Quot* qr{};
    U* ref{};
    L* stats{};
    unsigned char* pool=nullptr;
    size_t bytes=0;
    ~Worker(){
        if(low)cudaStreamSynchronize(low);
        for(auto e:idle)if(e)cudaEventDestroy(e);
        if(done)cudaEventDestroy(done);
        if(low)cudaStreamDestroy(low);
        if(pool)cudaFree(pool);


    }
    template<class T> T* take(size_t n) {
        size_t pos=bytes;bytes+=(sizeof(T)*n+255)&~size_t(255);
        return pool?reinterpret_cast<T*>(pool+pos):nullptr;
    }
    void map(){
        bytes=0;
        size_t n=w.count,p=w.p;
        w.fixed=take<Fixed>(p);w.start=take<State>(n*p);
        w.target=take<Target>(n*p);w.exponent=take<U>(n*w.words);
        w.matrix=take<U>(8*p*p);w.out=take<U>(2*n*p);w.verdict=take<U>(2*n+1);
        c=take<Coeff>(p);qr=take<Quot>(n);ref=take<U>(stride);stats=take<L>(5);
        view={take<U>(n*stride),take<U>(4097),w.count};
    }
    template<class T> void upload(const T* dst,const std::vector<T>& src){
        check(cudaMemcpyAsync(const_cast<T*>(dst),src.data(),sizeof(T)*src.size(),
                               cudaMemcpyHostToDevice,low),"tables");
    }
    bool ready(cudaEvent_t e){
        cudaError_t s=cudaEventQuery(e);
        if(s==cudaErrorNotReady)return false;
        check(s,"event query");return true;
    }
    void attempt(){
        if(!staged || !remaining)return;
        ++probes;
        for(int i=0;i<3;i++)if(active[i] || !ready(idle[i]))return;
        if(!ready(done))return;
        if(remaining==w.bits-2){
            snapshot<<<(w.count+127)/128,128,0,low>>>(w,stride,view.numbers,ref,plan.lower,plan.qr,qr);
            check(cudaGetLastError(),"snapshot");
            setup_grid<<<(w.count*w.p+127)/128,128,0,low>>>(w.s,w.p,w.count,w.words,w.fixed,
                w.exponent,c,qr,const_cast<State*>(w.start),const_cast<Target*>(w.target));
            check(cudaGetLastError(),"signed setup");
        }
        // At most one slice. No polling loop, no partial verdict.
        const U end=remaining>128 ? remaining-127 : 1;
        check((w.k==5?launch<5>:w.k==6?launch<6>:launch<0>)(w,remaining,end,low),"signed slice");
        check(cudaEventRecord(done,low),"slice fence");
        remaining=end-1;++slices;
        if(!remaining)++complete;
    }
};
template<int K> int occupancy(const Work& w) {
    cudaFuncAttributes attr{};
    check(cudaFuncGetAttributes(&attr,euler_tensor<K>),"signed properties");
    if(attr.binaryVersion<80 || int(8*w.p)>attr.maxThreadsPerBlock)return 0;
    int resident=0;
    check(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&resident,euler_tensor<K>,
        int(8*w.p),32*(w.p+4)*sizeof(U)),"signed occupancy");
    return resident;
}
Worker* start(const U* base,const U* wheel,U stride,bool verify,bool shadow) {
    auto h=std::make_unique<Worker>();
    h->stride=stride;h->verify=verify;
    int device=0,least=0,greatest=0;
    cudaDeviceProp prop{};
    check(cudaGetDevice(&device),"device");
    check(cudaGetDeviceProperties(&prop,device),"properties");
    Plan& p=h->plan;
    if(prop.major<8 || stride!=40 || !p.build(base,stride))return nullptr;
    auto& w=h->w;
    w.words=p.words;w.bits=p.bits;w.s=p.s;w.p=p.p;w.k=w.p/8;
    if(32*(p.p+4)*sizeof(U)>prop.sharedMemPerBlock)return nullptr;
    int resident=w.k==5?occupancy<5>(w):w.k==6?occupancy<6>(w):occupancy<0>(w);
    if(resident<=0)return nullptr;
    w.count=U(resident)*U(prop.multiProcessorCount)*16;
    h->map();
    auto e=cudaMalloc(reinterpret_cast<void**>(&h->pool),h->bytes);
    if(e==cudaErrorMemoryAllocation){cudaGetLastError();return nullptr;}
    check(e,"private memory");h->map();
    check(cudaDeviceGetStreamPriorityRange(&least,&greatest),"priority limits");
    check(cudaStreamCreateWithPriority(&h->low,cudaStreamNonBlocking,least),"low stream");
    for(auto& ev:h->idle)check(cudaEventCreateWithFlags(&ev,cudaEventDisableTiming),"actor event");
    check(cudaEventCreateWithFlags(&h->done,cudaEventDisableTiming),"generation event");
    h->upload(w.fixed,p.fixed);h->upload(h->c,p.coeff);
    h->upload(w.matrix,p.matrix);h->upload(h->ref,p.reference);
    check(cudaMemsetAsync(h->stats,0,5*sizeof(L),h->low),"stats");
    check(cudaEventRecord(h->done,h->low),"private tables");
    std::cout<<"phase=a21_worker bits="<<w.bits<<" wave="<<w.count
        <<" sms="<<prop.multiProcessorCount<<" cta_sm="<<resident<<" threads="<<8*w.p
        <<" verify="<<verify<<" bytes="<<h->bytes<<std::endl;
    return h.release();
}
Preview buffer(Worker* h){return h->view;}
void enter(Actor a){
    auto h=current;if(!h)return;
    std::lock_guard<std::mutex> guard(h->lock);
    if(h->active[a])throw std::runtime_error("A21 double actor entry");
    h->active[a]=true;
}
void dense_fence(Actor a){
    auto h=current;if(!h)return;
    std::lock_guard<std::mutex> guard(h->lock);
    if(!h->active[a])throw std::runtime_error("A21 unowned dense request");
    // Dense Q0 and tail demand have exclusive precedence over the next
    // slice. Fence the already-admitted slice before any dense dispatch.
    // The producer may already have claimed the ticket while its stream
    // is still waiting. Tail is a different PTDS and needs its own edge.
    if(a!=Consumer && h->slices && !h->ready(h->done)){
        check(cudaStreamWaitEvent(cudaStreamPerThread,h->done,0),"unfinished slice");
        ++h->fences;
    }
}
void leave(Actor a){
    auto h=current;if(!h)return;
    std::lock_guard<std::mutex> guard(h->lock);
    if(!h->active[a])throw std::runtime_error("A21 unmatched actor exit");
    check(cudaEventRecord(h->idle[a],cudaStreamPerThread),"actor drained");
    h->active[a]=false;
}
void probe(){
    auto h=current;if(!h)return;
    std::lock_guard<std::mutex> guard(h->lock);
    h->attempt();
}
void stage(Worker* h,L epoch){
    std::lock_guard<std::mutex> guard(h->lock);
    if(!h->active[Producer] || h->staged || epoch<=h->epoch)
        throw std::runtime_error("A21 duplicate generation");
    h->epoch=epoch;h->staged=true;h->remaining=h->w.bits-2;++h->stages;
}
Ticket claim(Worker* h,L epoch){
    if(!h)return {};
    std::lock_guard<std::mutex> guard(h->lock);
    if(!h->active[Producer])throw std::runtime_error("A21 owner");
    if(!h->staged)return {};
    if(h->epoch!=epoch)throw std::runtime_error("A21 stale generation");
    h->staged=false;
    // dense_fence(Producer) fenced every submitted slice before accessing
    // private storage. Do not expose a single partial coordinate.
    if(h->remaining){++h->discard;return {};}
    ++h->submitted;
    return {h->w.verdict,h->stats,h->w.count,U(h->verify || h->submitted==1),h->view.numbers};
}
void finish(Worker* handle){
    if(!handle)return;
    std::unique_ptr<Worker> h(handle);
    if(h->active[0]||h->active[1]||h->active[2])throw std::runtime_error("A21 missing drain");
    check(cudaStreamSynchronize(h->low),"worker drain");
    L s[4]={};
    check(cudaMemcpy(s,h->stats,sizeof(s),cudaMemcpyDeviceToHost),"stats");
    if(s[3]>s[1] || s[2]*32>s[1] || s[1]>s[0] || s[0]>h->submitted*h->w.count ||
       h->submitted+h->discard+L(h->staged)!=h->stages ||
       h->complete!=h->submitted+L(h->staged && !h->remaining))
        throw std::runtime_error("A21 advisory conservation");
    std::cout<<"phase=a21_worker_done stages="<<h->stages<<" probes="<<h->probes
        <<" slices="<<h->slices<<" fences="<<h->fences<<" complete="<<h->complete
        <<" used="<<h->submitted<<" discarded="<<h->discard<<" pending="<<h->staged
        <<" eligible="<<s[0]<<" hits="<<s[1]<<" full_warps="<<s[2]
        <<" checked="<<s[3]<<" skipped="<<(s[1]-s[3])<<" errors=0"<<std::endl;
}
}
