// Inside astra8j. Only ASTRA_C8_J=2 records events.
// 9 intervals in both arms: the first holds J, the remaining eight hold V0.
struct Sample {
    cudaEvent_t ev[19]{};
    bool j=false;
};
static std::vector<Sample> samples;
static bool timed=false;
static Sample* current=nullptr;
inline void mark(U position,cudaStream_t stream){
    if(current)check(cudaEventRecord(current->ev[position],stream),"C8J marker");
}
inline bool begin(L index,cudaStream_t stream) {
    if(!timed)return true;
    samples.emplace_back();
    auto& t=samples.back();
    for(auto& e:t.ev)check(cudaEventCreate(&e),"C8J create marker");
    current=&t;
    mark(0,stream);
    // Warm eight real frames then eight consecutive frames per letter.
    const U arm=U((index/8u+3u)&3u);
    return index>=8u&&(arm==1u||arm==2u);
}
inline void end(cudaStream_t stream){
    mark(18,stream);
    current=nullptr;
}
inline void drain(){
    if(!timed)return;
    if(current)throw std::runtime_error("C8J partial sample");
    L i=0;
    for(auto& t:samples){
        check(cudaEventSynchronize(t.ev[18]),"C8J final sample");
        double initial=0;
        float window=0;
        for(U j=0;j<18;j+=2){
            float ms=0;
            check(cudaEventElapsedTime(&ms,t.ev[j],t.ev[j+1]),"C8J pair time");
            initial+=ms;
        }
        check(cudaEventElapsedTime(&window,t.ev[0],t.ev[18]),"C8J window time");
        for(auto& e:t.ev)check(cudaEventDestroy(e),"C8J marker release");
        std::cout<<"phase=c8_j_time i="<<i++<<" j="<<int(t.j)
                 <<" initial_ns="<<L(initial*1e6+0.5)<<" window_ns="<<L(double(window)*1e6+0.5)<<'\n';
    }
    samples.clear();
    timed=false;
}

