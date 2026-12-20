#include "riecoin_vanity_gpu_math.h"
using namespace riecoin::vanity::gpu;

struct SearchVisitor {
    const Filter* filter; Hit* hit; unsigned char* oracle;
    U32 thread; U64 base, tested{};
    __device__ void visit(int i, const Field& x, bool valid) {
        unsigned char bytes[32]; toBytes(x, bytes);
        if (oracle) {
            unsigned char* target = oracle + (thread * Batch + i) * 33;
            target[0] = valid;
            for (int j = 0; j < 32; ++j) target[j+1] = bytes[j];
        }
        if (!valid) return;
        ++tested;
        if (matches(*filter, bytes) && atomicCAS(&hit->found, 0U, 1U) == 0U) {
            hit->thread = thread; hit->offset = base + i + 1;
            for (int j = 0; j < 32; ++j) hit->x[j] = bytes[j];
        }
    }
};
extern "C" __global__ void riecoin_vanity_walk(Point* states, const Point* increments,
    const Filter* filter, Hit* hit, U32 count, U64 base, unsigned char* oracle)
{
    const U32 id = blockIdx.x * blockDim.x + threadIdx.x;
    if (id >= count) return;
    Point p = states[id]; SearchVisitor visitor{filter, hit, oracle, id, base};
    walkBatch(p, increments, visitor); states[id] = p;
    atomicAdd(&hit->tested, visitor.tested);
}
