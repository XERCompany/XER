#include "image_manager.h"
#include "../io/image_loader.h"
#include <mutex>

namespace image {
namespace {
std::mutex cache_mutex;
}

ImageManager& ImageManager::Instance() {
    static ImageManager inst;
    return inst;
}

std::shared_ptr<ImageBuffer> ImageManager::Load(const std::string& path) {
    ImageDescriptor desc;
    return Load(path, desc);
}

std::shared_ptr<ImageBuffer> ImageManager::Load(const std::string& path,
                                                ImageDescriptor& out_desc) {
    {
        std::lock_guard lock(cache_mutex);
        if (const auto it = cache_.find(path); it != cache_.end()) {
            out_desc = it->second.descriptor;
            return it->second.buffer;
        }
    }
    // Decode outside the lock. A concurrent reload takes priority.
    ImageDescriptor desc;
    auto buffer = ImageLoader{}.Load(path, desc);
    if (!buffer) {
        out_desc = {};
        return nullptr;
    }
    std::lock_guard lock(cache_mutex);
    const auto it = cache_.try_emplace(path, Entry{buffer, std::move(desc)}).first;
    out_desc = it->second.descriptor;
    return it->second.buffer;
}

std::shared_ptr<ImageBuffer> ImageManager::Reload(const std::string& path) {
    ImageLoader loader;
    ImageDescriptor desc;
    auto buf = loader.Load(path, desc);
    if (buf) {
        std::lock_guard lock(cache_mutex);
        cache_.insert_or_assign(path, Entry{buf, std::move(desc)});
    }
    return buf;
}

void ImageManager::Evict(const std::string& path) {
    std::lock_guard lock(cache_mutex);
    cache_.erase(path);
}

void ImageManager::ClearCache() {
    std::lock_guard lock(cache_mutex);
    cache_.clear();
}

std::size_t ImageManager::CacheSize() const {
    std::lock_guard lock(cache_mutex);
    return cache_.size();
}

}  // namespace image
