#include "io_thread_pool.h"

#include "helper/env_utils.h"

#include <algorithm>
#include <string>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#endif

namespace XER::AsyncIO::IO::Async {

namespace {
thread_local IOThreadPool* current_pool = nullptr;
}

// Returns the thread count to use for the shared instance.
// Respects ENGINE_ASYNC_IO_WORKERS (first choice) and ENGINE_MAX_CPU_THREADS (fallback).
static size_t ResolveSharedThreadCount() {
    auto read_env_positive = [](const char* key) -> size_t {
        const std::string raw = XER::Helper::GetEnv(key);
        if (raw.empty()) return 0;
        try {
            const int v = std::stoi(raw);
            return v > 0 ? static_cast<size_t>(v) : 0;
        } catch (...) {
            return 0;
        }
    };

    size_t n = read_env_positive("ENGINE_ASYNC_IO_WORKERS");
    if (n == 0) n = read_env_positive("ENGINE_MAX_CPU_THREADS");
    if (n == 0) n = std::max<size_t>(2, std::thread::hardware_concurrency());
    return n;
}

#if defined(__linux__)
// Parse "0,1,2,3" into a cpu_set_t. Returns false if string is empty or invalid.
static bool ParseCpuAffinity(const std::string& spec, cpu_set_t* out) {
    CPU_ZERO(out);
    if (spec.empty()) return false;
    std::string token;
    for (char c : spec + ",") {
        if (c == ',') {
            if (!token.empty()) {
                try {
                    const int core = std::stoi(token);
                    if (core >= 0 && core < CPU_SETSIZE) CPU_SET(core, out);
                } catch (...) {}
                token.clear();
            }
        } else {
            token += c;
        }
    }
    return CPU_COUNT(out) > 0;
}
#endif

// Apply affinity + nice-priority to the calling thread.
static void ApplyThreadSettings() {
#if defined(__linux__)
    // CPU affinity
    const char* aff_env = std::getenv("ENGINE_CPU_AFFINITY");
    if (aff_env != nullptr && aff_env[0] != '\0') {
        cpu_set_t mask;
        if (ParseCpuAffinity(aff_env, &mask)) {
#if defined(__ANDROID__)
            // Bionic does not expose pthread_setaffinity_np; pid zero selects
            // the calling thread through the Linux sched syscall wrapper.
            sched_setaffinity(0, sizeof(cpu_set_t), &mask);
#else
            pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &mask);
#endif
        }
    }

    // Thread nice-priority (relative to current).
    const char* pri_env = std::getenv("ENGINE_THREAD_PRIORITY");
    if (pri_env != nullptr && pri_env[0] != '\0') {
        try {
            const int delta = std::stoi(pri_env);
            if (delta != 0) {
                const int current = getpriority(PRIO_PROCESS, 0);
                setpriority(PRIO_PROCESS, 0, current + delta);
            }
        } catch (...) {}
    }
#endif
}

IOThreadPool& IOThreadPool::GetSharedInstance() {
    static IOThreadPool instance(ResolveSharedThreadCount());
    return instance;
}

IOThreadPool::IOThreadPool(size_t threadCount)
    : configured_thread_count_(threadCount == 0 ? 1 : threadCount) {
    Start();
}

IOThreadPool::~IOThreadPool() {
    Stop();
}

void IOThreadPool::Start() {
    std::unique_lock lock(mutex_);
    if (started_) {
        return;
    }

    stopping_ = false;
    workers_.reserve(configured_thread_count_);
    started_ = true;
    try {
        for (size_t i = 0; i < configured_thread_count_; ++i) {
            workers_.emplace_back(&IOThreadPool::WorkerLoop, this);
        }
    } catch (...) {
        // A partially constructed pool must not destroy joinable threads.
        stopping_ = true;
        lock.unlock();
        cv_.notify_all();
        for (auto& worker : workers_) worker.join();
        lock.lock();
        workers_.clear();
        started_ = stopping_ = false;
        idle_cv_.notify_all();
        throw;
    }
}

void IOThreadPool::Stop() {
    // A pool worker cannot join itself or wait for a concurrent join.
    if (current_pool == this) return;
    {
        std::unique_lock lock(mutex_);
        if (stopping_) {
            idle_cv_.wait(lock, [this] { return !stopping_; });
            return;
        }
        if (!started_) return;
        stopping_ = true;
    }
    cv_.notify_all();

    for (auto &worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    {
        std::lock_guard lock(mutex_);
        workers_.clear();
        stopping_ = false;
        started_ = false;
        while (!tasks_.empty()) {
            tasks_.pop();
        }
        active_tasks_ = 0;
    }
    idle_cv_.notify_all();
}

void IOThreadPool::Enqueue(std::function<void()> task) {
    // Release rejected work immediately so futures observe broken_promise
    // instead of waiting forever or running unexpectedly after a restart.
    TryEnqueue(std::move(task));
}

bool IOThreadPool::TryEnqueue(std::function<void()> task, size_t max_pending) {
    {
        std::lock_guard lock(mutex_);
        if (!started_ || stopping_) return false;
        if (max_pending > 0 && tasks_.size() >= max_pending) return false;
        tasks_.push(std::move(task));
    }
    cv_.notify_one();
    return true;
}

void IOThreadPool::WaitAll() {
    std::unique_lock lock(mutex_);
    idle_cv_.wait(lock, [this] {
        return tasks_.empty() && active_tasks_ == 0;
    });
}

size_t IOThreadPool::GetThreadCount() const {
    std::lock_guard lock(mutex_);
    return workers_.size();
}

size_t IOThreadPool::GetPendingTaskCount() const {
    std::lock_guard lock(mutex_);
    return tasks_.size();
}

bool IOThreadPool::IsRunning() const {
    std::lock_guard lock(mutex_);
    return started_ && !stopping_;
}

void IOThreadPool::WorkerLoop() {
    current_pool = this;
    ApplyThreadSettings();
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || !tasks_.empty(); });
            if (stopping_ && tasks_.empty()) {
                return;
            }
            task = std::move(tasks_.front());
            tasks_.pop();
            ++active_tasks_;
        }
        // Execute the task out of the lock. A throwing task must NOT kill
        // the worker thread: we swallow the exception and continue, so one
        // bad task doesn't permanently shrink the pool.
        if (task) {
            try {
                task();
            } catch (...) {
                // Intentionally swallow. Callers that need to observe task
                // failures should propagate errors through their own
                // completion callbacks, not via exceptions.
            }
        }
        {
            std::lock_guard lock(mutex_);
            --active_tasks_;
            if (active_tasks_ == 0 && tasks_.empty()) idle_cv_.notify_all();
        }
    }
}

} // namespace XER::AsyncIO::IO::Async
