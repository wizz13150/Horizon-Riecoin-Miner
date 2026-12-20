#include "riecoin_vanity_cuda.h"
#include <QLibrary>
#include <QDir>
#include <QFile>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define RV_CALL __stdcall
#else
#define RV_CALL
#endif
#ifdef RIECOIN_VANITY_PTX_EMBEDDED
static void initializeVanityCudaResource() {
    static const bool initialized=[] { Q_INIT_RESOURCE(riecoin_vanity_kernel);return true; }();
    (void)initialized;
}
#endif

namespace riecoin::vanity {
namespace {
// Minimal CUDA Driver API ABI. No CUDA runtime or toolkit DLL is required.
// Function signatures are the versioned public API from the CUDA cuda.h header.
using Result = int; using Device = int; using Handle = void*; using Pointer = unsigned long long;
struct Uuid { char bytes[16]; };
constexpr Result NotReady = 600;
[[noreturn]] void fail() { throw std::runtime_error("CUDA operation failed; no result was released."); }
void check(Result result) { if (result != 0) throw gpu::DriverError(result); }
struct Driver {
    QLibrary library;
    Result (RV_CALL *init)(unsigned){};
    Result (RV_CALL *count)(int*){};
    Result (RV_CALL *device)(Device*,int){};
    Result (RV_CALL *name)(char*,int,Device){};
    Result (RV_CALL *uuid)(Uuid*,Device){};
    Result (RV_CALL *capability)(int*,int*,Device){};
    Result (RV_CALL *createContext)(Handle*,unsigned,Device){};
    Result (RV_CALL *destroyContext)(Handle){};
    Result (RV_CALL *loadModule)(Handle*,const void*){};
    Result (RV_CALL *unloadModule)(Handle){};
    Result (RV_CALL *function)(Handle*,Handle,const char*){};
    Result (RV_CALL *allocate)(Pointer*,size_t){};
    Result (RV_CALL *release)(Pointer){};
    Result (RV_CALL *upload)(Pointer,const void*,size_t){};
    Result (RV_CALL *download)(void*,Pointer,size_t){};
    Result (RV_CALL *createStream)(Handle*,unsigned){};
    Result (RV_CALL *destroyStream)(Handle){};
    Result (RV_CALL *queryStream)(Handle){};
    Result (RV_CALL *launch)(Handle,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,Handle,void**,void**){};
    template<class T> void bind(T& target, const char* symbol) {
        target = reinterpret_cast<T>(library.resolve(symbol)); if (!target) fail();
    }
    Driver() {
#ifdef _WIN32
        wchar_t directory[MAX_PATH+1]{};
        const unsigned n = GetSystemDirectoryW(directory, MAX_PATH);
        if (!n || n >= MAX_PATH) fail();
        library.setFileName(QDir(QString::fromWCharArray(directory)).filePath(QStringLiteral("nvcuda.dll")));
#else
        library.setFileName(QStringLiteral("libcuda.so.1"));
#endif
        if (!library.load()) fail();
        bind(init,"cuInit"); bind(count,"cuDeviceGetCount"); bind(device,"cuDeviceGet");
        bind(name,"cuDeviceGetName");
        uuid = reinterpret_cast<decltype(uuid)>(library.resolve("cuDeviceGetUuid_v2"));
        if (!uuid) bind(uuid,"cuDeviceGetUuid");
        bind(capability,"cuDeviceComputeCapability");
        bind(createContext,"cuCtxCreate_v2"); bind(destroyContext,"cuCtxDestroy_v2");
        bind(loadModule,"cuModuleLoadData"); bind(unloadModule,"cuModuleUnload"); bind(function,"cuModuleGetFunction");
        bind(allocate,"cuMemAlloc_v2"); bind(release,"cuMemFree_v2");
        bind(upload,"cuMemcpyHtoD_v2"); bind(download,"cuMemcpyDtoH_v2");
        bind(createStream,"cuStreamCreate"); bind(destroyStream,"cuStreamDestroy_v2");
        bind(queryStream,"cuStreamQuery"); bind(launch,"cuLaunchKernel");
        check(init(0));
    }
};
QString deviceUuid(Driver& d, Device dev)
{
    Uuid u{}; check(d.uuid(&u,dev));
    const auto h = QByteArray(u.bytes,16).toHex();
    return QStringLiteral("GPU-%1-%2-%3-%4-%5").arg(QString::fromLatin1(h.mid(0,8)),
        QString::fromLatin1(h.mid(8,4)),QString::fromLatin1(h.mid(12,4)),
        QString::fromLatin1(h.mid(16,4)),QString::fromLatin1(h.mid(20,12)));
}
std::vector<std::pair<Device,CudaDevice>> inventory(Driver& d)
{
    int n{}; check(d.count(&n));
    if (n < 0 || n > 256) fail(); // fail closed on corrupt driver inventory
    std::vector<std::pair<Device,CudaDevice>> out;
    for (int i = 0; i < n; ++i) {
        Device dev{}; check(d.device(&dev,i)); CudaDevice info;
        info.uuid = deviceUuid(d,dev); char name[256]{};
        check(d.name(name,255,dev)); info.name = QString::fromUtf8(name);
        check(d.capability(&info.major,&info.minor,dev));
        if (info.major > 7 || (info.major == 7 && info.minor >= 5)) out.emplace_back(dev,info);
    }
    return out;
}
}
bool cudaKernelEmbedded()
{
#ifdef RIECOIN_VANITY_PTX_EMBEDDED
    return true;
#else
    return false;
#endif
}
std::vector<CudaDevice> availableCudaDevices(QString& error)
{
    error.clear();
    if (!cudaKernelEmbedded()) { error = QStringLiteral("This build has no CUDA vanity kernel. CPU mode remains available."); return {}; }
    try {
        Driver d; std::vector<CudaDevice> out;
        for (const auto& entry : inventory(d)) out.push_back(entry.second);
        if (out.empty()) error = QStringLiteral("No supported NVIDIA CUDA GPU (compute capability 7.5+) was detected.");
        return out;
    } catch (...) { error = QStringLiteral("CUDA discovery failed. Install a compatible NVIDIA driver, or use CPU mode."); return {}; }
}
namespace gpu {
struct Session::Impl {
    Driver driver;
    Handle context{}, module{}, kernel{}, stream{};
    Pointer points{}, increments{}, filter{}, hit{}, oracle{};
    unsigned count{};
    ~Impl() {
        // Only public points, counters and pattern data ever occupied these buffers.
        if (oracle) driver.release(oracle);
        if (hit) driver.release(hit);
        if (filter) driver.release(filter);
        if (increments) driver.release(increments);
        if (points) driver.release(points);
        if (stream) driver.destroyStream(stream);
        if (module) driver.unloadModule(module);
        if (context) driver.destroyContext(context);
    }
};
Session::Session(const QString& wanted) : m(std::make_unique<Impl>())
{
    if (!cudaKernelEmbedded()) fail();
    bool found = false;
    for (const auto& [device,info] : inventory(m->driver)) if (info.uuid.compare(wanted,Qt::CaseInsensitive)==0) {
        // Dedicated context, blocking host scheduling; never modifies a miner's
        // context, power/clocks, persistence mode or exclusive-compute settings.
        check(m->driver.createContext(&m->context,4U,device)); found = true; break;
    }
    if (!found) throw std::runtime_error("Selected CUDA device is no longer available.");
#ifdef RIECOIN_VANITY_PTX_EMBEDDED
    initializeVanityCudaResource();
    QFile kernel(QStringLiteral(":/riecoin/vanity/kernel.bin"));
    if (!kernel.open(QIODevice::ReadOnly) || kernel.size() > 16*1024*1024) fail();
    const auto image = kernel.readAll(); if (image.isEmpty()) fail();
    check(m->driver.loadModule(&m->module, image.constData()));
#endif
    check(m->driver.function(&m->kernel,m->module,"riecoin_vanity_walk"));
    check(m->driver.createStream(&m->stream,1U));
    check(m->driver.allocate(&m->points,Threads*sizeof(Point)));
    check(m->driver.allocate(&m->increments,Batch*sizeof(Point)));
    check(m->driver.allocate(&m->filter,sizeof(Filter)));
    check(m->driver.allocate(&m->hit,sizeof(Hit)));
}
Session::~Session() = default;
void Session::initialize(const std::vector<Point>& points, const Point* increments, const Filter& filter)
{
    if (points.empty() || points.size() > Threads) fail();
    m->count = unsigned(points.size());
    check(m->driver.upload(m->points,points.data(),points.size()*sizeof(Point)));
    check(m->driver.upload(m->increments,increments,Batch*sizeof(Point)));
    check(m->driver.upload(m->filter,&filter,sizeof(Filter)));
}
Hit Session::run(U64 base, std::vector<unsigned char>* publicOracle)
{
    if (!m->count) fail();
    Hit hit{}; check(m->driver.upload(m->hit,&hit,sizeof(hit)));
    const size_t oracleSize = size_t(m->count)*Batch*33;
    if (publicOracle && !m->oracle) check(m->driver.allocate(&m->oracle,Threads*Batch*33));
    Pointer oracle = publicOracle ? m->oracle : 0;
    void* args[]{&m->points,&m->increments,&m->filter,&m->hit,&m->count,&base,&oracle};
    check(m->driver.launch(m->kernel,(m->count+63)/64,1,1,64,1,1,0,m->stream,args,nullptr));
    // No synchronizing wait on the UI thread. A single kernel is one finite
    // 64-point batch per lane; cancellation prevents the next launch.
    while (true) {
        const Result state = m->driver.queryStream(m->stream);
        if (state == 0) break;
        if (state != NotReady) fail();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(m->driver.download(&hit,m->hit,sizeof(hit)));
    if (hit.found > 1 || hit.tested > U64(m->count)*Batch ||
        (hit.found && (hit.thread >= m->count || hit.offset <= base || hit.offset > base+Batch))) fail();
    if (publicOracle) {
        publicOracle->resize(oracleSize);
        check(m->driver.download(publicOracle->data(),m->oracle,oracleSize));
    }
    return hit;
}
} // namespace gpu
} // namespace riecoin::vanity
#undef RV_CALL
