#pragma once
#include "riecoin_vanity_gpu_math.h"
#include <QString>
#include <atomic>
#include <memory>
#include <exception>
#include <vector>

namespace riecoin::vanity {
struct CudaDevice { QString uuid, name; int major{}, minor{}; };
// Explicit discovery only. Loading/initializing the driver never launches a
// kernel. A context is created solely by a user-requested search or GPU test.
std::vector<CudaDevice> availableCudaDevices(QString& error);
bool cudaKernelEmbedded();
namespace gpu {
class DriverError final : public std::exception {
public:
    explicit DriverError(int value) : code(value) {}
    const char* what() const noexcept override { return "CUDA driver operation failed"; }
    int code; // public numeric driver status; never untrusted driver strings
};
class Session final {
public:
    explicit Session(const QString& uuid);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    void initialize(const std::vector<Point>& points, const Point* increments, const Filter&);
    Hit run(U64 base, std::vector<unsigned char>* publicOracle = nullptr);
private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
} // namespace gpu
} // namespace riecoin::vanity
