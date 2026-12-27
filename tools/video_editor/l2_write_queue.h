#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <utility>

namespace XER::VideoEditor::detail {

// A dequeued write remains pending until the disk writer calls Complete().
template<class Item>
class L2WriteQueue {
public:
    bool TryPush(Item&& item, std::size_t capacity, std::size_t bytes = 0,
                 std::size_t limit = static_cast<std::size_t>(-1)) {
        std::lock_guard lock(mutex_);
        if (closed_ || queue_.size() >= capacity || bytes > limit || bytes_ > limit - bytes) return false;
        queue_.emplace_back(std::move(item), bytes);
        bytes_ += bytes;
        ++pending_;
        ready_.notify_one();
        return true;
    }

    bool Pop(Item& item) {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [&] { return closed_ || !queue_.empty(); });
        if (queue_.empty()) return false;
        item = std::move(queue_.front().first);
        bytes_ -= queue_.front().second;
        queue_.pop_front();
        return true;
    }

    std::size_t Bytes() {
        std::lock_guard lock(mutex_);
        return bytes_;
    }

    void Complete() {
        std::lock_guard lock(mutex_);
        if (--pending_ == 0) idle_.notify_all();
    }

    void Flush() {
        std::unique_lock lock(mutex_);
        idle_.wait(lock, [&] { return pending_ == 0; });
    }

    void Close() {
        std::lock_guard lock(mutex_);
        closed_ = true;
        ready_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable ready_, idle_;
    std::deque<std::pair<Item, std::size_t>> queue_;
    std::size_t bytes_ = 0;
    std::size_t pending_ = 0;
    bool closed_ = false;
};

}  // namespace XER::VideoEditor::detail
