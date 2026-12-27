#include "hardware_integration.h"
#include "../../async_io/hardware_abstraction/gpu_info.h"
#include "../../async_io/hardware_abstraction/cpu_info.h"
#include "../../async_io/hardware_abstraction/memory_monitor.h"
#include <algorithm>
#include <chrono>
#include <limits>
#include <unordered_map>
#include <vector>
#include <stdexcept>
#ifdef XER_OPENAI_CUDART
#include <cuda_runtime_api.h>
#endif
#include <cstdlib>
#include <mutex>
#include <sstream>

namespace Content::OpenAI::Hardware {

class HardwareManager::Impl {
public:
    Impl()
        : gpu_info_(std::make_unique<XER::AsyncIO::IO::Hardware::GPUInfoProvider>()),
          memory_monitor_(std::make_unique<XER::AsyncIO::IO::Hardware::MemoryMonitor>()),
          initialized_(false),
          gpu_acceleration_enabled_(true),
          max_memory_usage_(0.8),
          monitoring_active_(false) {
    }

    void* allocation_ = nullptr;
    size_t allocated_mb_ = 0;
    ~Impl() {
#ifdef XER_OPENAI_CUDART
        if (allocation_) cudaFree(allocation_);
#endif
    }

    std::unique_ptr<XER::AsyncIO::IO::Hardware::GPUInfoProvider> gpu_info_;
    std::unique_ptr<XER::AsyncIO::IO::Hardware::MemoryMonitor> memory_monitor_;
    bool initialized_;
    bool gpu_acceleration_enabled_;
    double max_memory_usage_;
    bool monitoring_active_;
    ResourceWarningCallback warning_callback_;
    mutable std::mutex mutex_;
};

HardwareManager::HardwareManager()
    : impl_(std::make_unique<Impl>()) {
}

HardwareManager::~HardwareManager() = default;

bool HardwareManager::Initialize() {
    std::lock_guard<std::mutex> lock(impl_->mutex_);

    if (!impl_->gpu_info_->Initialize()) {
        return false;
    }

    impl_->initialized_ = true;
    return true;
}

bool HardwareManager::IsInitialized() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return impl_->initialized_;
}

HardwareResources HardwareManager::GetResources() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);

    HardwareResources resources;
    resources.gpu_device_count = impl_->gpu_info_->GetDeviceCount();
    resources.has_cuda = impl_->gpu_info_->SupportsCUDA();
    resources.has_opencl = impl_->gpu_info_->SupportsOpenCL();
    resources.has_hip = impl_->gpu_info_->SupportsHIP();
    resources.has_vulkan = impl_->gpu_info_->SupportsVulkan();

    if (resources.gpu_device_count > 0) {
        auto devices = impl_->gpu_info_->GetDevices();
        if (!devices.empty()) {
            resources.total_memory_mb = devices[0].total_memory_mb;
            resources.free_memory_mb = devices[0].free_memory_mb;
            resources.gpu_backend = devices[0].backend;
        }
    }

    return resources;
}

std::string HardwareManager::GetHardwareReport() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);

    std::stringstream ss;
    ss << "Hardware Report:\n";
    ss << "GPU Devices: " << impl_->gpu_info_->GetDeviceCount() << "\n";
    ss << "CUDA Support: " << (impl_->gpu_info_->SupportsCUDA() ? "Yes" : "No") << "\n";
    ss << "OpenCL Support: " << (impl_->gpu_info_->SupportsOpenCL() ? "Yes" : "No") << "\n";
    ss << "HIP Support: " << (impl_->gpu_info_->SupportsHIP() ? "Yes" : "No") << "\n";
    ss << "Vulkan Support: " << (impl_->gpu_info_->SupportsVulkan() ? "Yes" : "No") << "\n";

    auto devices = impl_->gpu_info_->GetDevices();
    for (const auto& device : devices) {
        ss << "GPU " << device.device_id << ": " << device.name << "\n";
        ss << "  Memory: " << device.total_memory_mb << " MB\n";
        ss << "  Free: " << device.free_memory_mb << " MB\n";
    }

    return ss.str();
}

bool HardwareManager::SelectGPU(int device_id) {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return impl_->gpu_info_->SetCurrentDevice(device_id);
}

int HardwareManager::GetSelectedGPU() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return impl_->gpu_info_->GetCurrentDevice();
}

uint64_t HardwareManager::GetGPUMemory(int device_id) const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return impl_->gpu_info_->GetTotalMemory(device_id);
}

bool HardwareManager::AllocateMemory(size_t size_mb) {
    std::lock_guard<std::mutex> lock(impl_->mutex_);

#ifdef XER_OPENAI_CUDART
    if (!impl_->gpu_acceleration_enabled_ || impl_->allocation_ || !size_mb ||
        size_mb > SIZE_MAX / 1048576) return false;
    size_t free_bytes = 0, total = 0;
    const size_t bytes = size_mb * 1048576;
    if (cudaMemGetInfo(&free_bytes, &total) != cudaSuccess ||
        bytes > free_bytes || bytes > total * impl_->max_memory_usage_ ||
        cudaMalloc(&impl_->allocation_, bytes) != cudaSuccess) return false;
    impl_->allocated_mb_ = size_mb;
    return true;
#else
    (void)size_mb;
    return false;
#endif
}

void HardwareManager::FreeMemory() {
    std::lock_guard lock(impl_->mutex_);
#ifdef XER_OPENAI_CUDART
    if (impl_->allocation_ && cudaFree(impl_->allocation_) == cudaSuccess) {
        impl_->allocation_ = nullptr;
        impl_->allocated_mb_ = 0;
    }
#endif
}

size_t HardwareManager::GetAllocatedMemory() const {
    std::lock_guard lock(impl_->mutex_);
    return impl_->allocated_mb_;
}

void HardwareManager::StartMonitoring() {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    impl_->monitoring_active_ = true;
}

void HardwareManager::StopMonitoring() {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    impl_->monitoring_active_ = false;
}

double HardwareManager::GetCPUUsage() const {
    // TODO: Implement using CPUInfo
    return std::numeric_limits<double>::quiet_NaN();
}

double HardwareManager::GetMemoryUsage() const {
    auto resources = GetResources();
    if (resources.total_memory_mb > 0) {
        return 1.0 - (static_cast<double>(resources.free_memory_mb) / resources.total_memory_mb);
    }
    return std::numeric_limits<double>::quiet_NaN();
}

double HardwareManager::GetGPUUsage() const {
    // TODO: Implement GPU usage monitoring
    return std::numeric_limits<double>::quiet_NaN();
}

void HardwareManager::EnableGPUAcceleration(bool enable) {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    impl_->gpu_acceleration_enabled_ = enable;
}

bool HardwareManager::IsGPUAccelerationEnabled() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return impl_->gpu_acceleration_enabled_;
}

void HardwareManager::SetMaxMemoryUsage(double percentage) {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    impl_->max_memory_usage_ = std::clamp(percentage, 0.1, 1.0);
}

void HardwareManager::OnResourceWarning(ResourceWarningCallback callback) {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    impl_->warning_callback_ = callback;
}

// GPUImageProcessor implementation
class GPUImageProcessor::Impl {
public:
    Impl()
        : hw_manager_(nullptr),
          initialized_(false),
          last_operation_time_(0.0) {
    }

    std::shared_ptr<HardwareManager> hw_manager_;
    bool initialized_;
    double last_operation_time_;
};

GPUImageProcessor::GPUImageProcessor()
    : impl_(std::make_unique<Impl>()) {
}

GPUImageProcessor::~GPUImageProcessor() = default;

bool GPUImageProcessor::Initialize(std::shared_ptr<HardwareManager> hw_manager) {
    impl_->hw_manager_ = hw_manager;
    impl_->initialized_ = true;
    return true;
}

bool GPUImageProcessor::IsInitialized() const {
    return impl_->initialized_;
}

bool GPUImageProcessor::ResizeImage(uint8_t* data, int width, int height, int new_width, int new_height) {
    if (!impl_->initialized_ || !data || width <= 0 || height <= 0 ||
        new_width <= 0 || new_height <= 0 || new_width > width || new_height > height ||
        size_t(width) > SIZE_MAX / 4 / height) return false;
    const auto start = std::chrono::steady_clock::now();
    // In-place nearest neighbour downsampling. Each source lies at or after its destination.
    for (int y = 0; y < new_height; ++y) {
        const auto sy = size_t(y) * height / new_height;
        for (int x = 0; x < new_width; ++x) {
            const auto sx = size_t(x) * width / new_width;
            for (int c = 0; c < 4; ++c)
                data[(size_t(y) * new_width + x) * 4 + c] = data[(sy * width + sx) * 4 + c];
        }
    }
    impl_->last_operation_time_ = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    return true;
}

bool GPUImageProcessor::ApplyFilter(uint8_t*, int, int, const std::string&) { return false; }
bool GPUImageProcessor::ConvertFormat(uint8_t*, int, int, const std::string&) { return false; }

double GPUImageProcessor::GetLastOperationTime() const {
    return impl_->last_operation_time_;
}

std::string GPUImageProcessor::GetPerformanceReport() const {
    return "Resize backend CPU, RGBA8 nearest, ms " + std::to_string(impl_->last_operation_time_);
}

// MemoryPool implementation
class MemoryPool::Impl {
public:
    Impl(size_t pool_size_mb)
        : pool_size_mb_(pool_size_mb),
          used_memory_(0) {
        if (pool_size_mb > SIZE_MAX / 1048576) throw std::overflow_error("MemoryPool capacity");
    }

    size_t pool_size_mb_;
    std::unordered_map<void*, size_t> sizes_;
    size_t used_memory_;
    std::mutex mutex_;
};

MemoryPool::MemoryPool(size_t pool_size_mb)
    : impl_(std::make_unique<Impl>(pool_size_mb)) {
}

MemoryPool::~MemoryPool() { Clear(); }

void* MemoryPool::Allocate(size_t size) {
    std::lock_guard<std::mutex> lock(impl_->mutex_);

    if (!size || size > impl_->pool_size_mb_ * 1048576 - impl_->used_memory_) {
        return nullptr;
    }

    void* ptr = malloc(size);
    if (ptr) {
        try { impl_->sizes_.emplace(ptr, size); }
        catch (...) { free(ptr); throw; }
        impl_->used_memory_ += size;
    }

    return ptr;
}

void MemoryPool::Free(void* ptr) {
    std::lock_guard<std::mutex> lock(impl_->mutex_);

    if (auto it = impl_->sizes_.find(ptr); it != impl_->sizes_.end()) {
        impl_->used_memory_ -= it->second;
        impl_->sizes_.erase(it);
        free(ptr);
    }
}

void MemoryPool::Clear() {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    for (const auto& item : impl_->sizes_) free(item.first);
    impl_->sizes_.clear();
    impl_->used_memory_ = 0;
}

size_t MemoryPool::GetUsedMemory() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return impl_->used_memory_;
}

size_t MemoryPool::GetFreeMemory() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return (impl_->pool_size_mb_ * 1024 * 1024) - impl_->used_memory_;
}

size_t MemoryPool::GetTotalMemory() const {
    std::lock_guard<std::mutex> lock(impl_->mutex_);
    return impl_->pool_size_mb_ * 1024 * 1024;
}

}  // namespace Content::OpenAI::Hardware
