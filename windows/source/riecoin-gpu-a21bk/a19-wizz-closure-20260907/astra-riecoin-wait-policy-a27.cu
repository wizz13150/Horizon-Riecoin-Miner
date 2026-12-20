// One binary, runtime-selectable host wait policy; unchanged A25 device code.
#include <cuda_runtime.h>
#include <cstdlib>
#include <cstring>
#include <iostream>

static cudaError_t astra_a27_set_device(int device) {
    const cudaError_t selected=::cudaSetDevice(device);
    if(selected!=cudaSuccess)return selected;
    const char* mode=std::getenv("ASTRA_CUDA_WAIT_POLICY");
    if(!mode || std::strcmp(mode,"auto")==0)return cudaSuccess;
    unsigned int schedule=0;
    if(std::strcmp(mode,"block")==0)schedule=cudaDeviceScheduleBlockingSync;
    else if(std::strcmp(mode,"yield")==0)schedule=cudaDeviceScheduleYield;
    else return cudaErrorInvalidValue;
    unsigned int flags=0;
    const cudaError_t got=::cudaGetDeviceFlags(&flags);
    if(got!=cudaSuccess)return got;
    // CUDA 12.8 permits changing the initialized current device's flags.
    // Preserve all non-scheduler flags; allocations, queues and kernels are unchanged.
    const cudaError_t changed=::cudaSetDeviceFlags((flags&~cudaDeviceScheduleMask)|schedule);
    if(changed==cudaSuccess)std::cout<<"phase=host_wait_policy mode="<<mode<<" device="<<device<<std::endl;
    return changed;
}
#define cudaSetDevice astra_a27_set_device
#include "astra-riecoin-blocking-ready-a25.cu"
#undef cudaSetDevice
