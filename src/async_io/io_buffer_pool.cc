#include "io_buffer_pool.h"

#include <algorithm>
#include <cassert>

namespace XER::AsyncIO::IO::Async {

IOBufferPool &IOBufferPool::Instance() {
    static IOBufferPool instance;
    return instance;
}

IOBufferPool::IOBufferPool(size_t minBucketSize, size_t maxBucketSize, size_t maxPerBucket)
    : minBucketSize_(std::max<size_t>(1, minBucketSize)),
      maxBucketSize_(std::max(minBucketSize_, maxBucketSize)),
      maxPerBucket_(maxPerBucket) {
    size_t bucketSize = minBucketSize_;
    while (bucketSize <= maxBucketSize_) {
        buckets_.push_back(std::make_shared<Bucket>());
        buckets_.back()->size = bucketSize;
        if (bucketSize > (SIZE_MAX / 2)) {
            break;
        }
        bucketSize <<= 1;
    }
}

size_t IOBufferPool::GetMinBucketSize() const noexcept {
    return minBucketSize_;
}

size_t IOBufferPool::GetMaxBucketSize() const noexcept {
    return maxBucketSize_;
}

size_t IOBufferPool::RoundUpToBucket(size_t size) const noexcept {
    if (size <= minBucketSize_) {
        return minBucketSize_;
    }
    size_t result = minBucketSize_;
    while (result < size && result < maxBucketSize_) {
        if (result > maxBucketSize_ / 2) return size;
        result <<= 1;
    }
    if (result < size) {
        result = size;
    }
    return result;
}

size_t IOBufferPool::BucketIndexForSize(size_t size) const noexcept {
    size = RoundUpToBucket(size);
    size_t index = 0;
    size_t bucketSize = minBucketSize_;
    while (index + 1 < buckets_.size() && bucketSize < size) {
        bucketSize <<= 1;
        ++index;
    }

    if (bucketSize < size) {
        index = buckets_.size() - 1;
    }

    return index;
}

IOBufferPool::BufferPtr IOBufferPool::Acquire(size_t minSize) {
    const size_t targetSize = RoundUpToBucket(minSize);
    auto bucket = buckets_[BucketIndexForSize(targetSize)];
    std::unique_ptr<Buffer> buffer;
    if (targetSize <= bucket->size) {
        std::lock_guard guard(bucket->lock);
        if (!bucket->freeList.empty()) {
            buffer = std::move(bucket->freeList.back());
            bucket->freeList.pop_back();
        }
    } else {
        // Oversized allocations must never borrow an undersized bucket.
        bucket.reset();
    }
    if (!buffer) buffer = std::make_unique<Buffer>();
    buffer->reserve(targetSize);
    // Buffers may outlive a non-singleton pool. Keep the bucket alive
    // only for the duration of recycling, never capture a raw pool pointer.
    return BufferPtr(buffer.release(),
        [weak = std::weak_ptr<Bucket>(bucket), limit = maxPerBucket_](Buffer* p) noexcept {
            Recycle(weak.lock(), limit, p);
        });
}

void IOBufferPool::Recycle(const std::shared_ptr<Bucket>& bucket, size_t limit,
                           Buffer* buffer) noexcept {
    std::unique_ptr<Buffer> owned(buffer);
    if (!bucket || buffer->capacity() > bucket->size) return;
    std::lock_guard guard(bucket->lock);
    if (bucket->freeList.size() >= limit) return;
    owned->clear();
    try {
        bucket->freeList.push_back(std::move(owned));
    } catch (const std::bad_alloc&) {
        // Recycling is optional when the free list cannot grow.
    }
}

void IOBufferPool::Release(Buffer* buffer) noexcept {
    if (buffer) Recycle(buckets_[BucketIndexForSize(buffer->capacity())], maxPerBucket_, buffer);
}

void IOBufferPool::Clear() noexcept {
    for (const auto& bucket : buckets_) {
        std::lock_guard guard(bucket->lock);
        bucket->freeList.clear();
    }
}

} // namespace XER::AsyncIO::IO::Async
