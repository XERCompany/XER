#include "async_io/async_task_queue.h"
#include "async_io/io_buffer_pool.h"
#include "async_io/io_cache_manager.h"
#include "async_io/io_thread_pool.h"
#include "content/network/transport/transport_io_buffer.h"
#include "check.h"
#include <atomic>
#include <future>

using namespace XER::AsyncIO::IO::Async;

int main() {
    IOBufferPool::BufferPtr live;
    {
        IOBufferPool pool(3, 10, 1);
        pool.Acquire(6).reset();
        CHECK(pool.Acquire(10)->capacity() >= 10);
        live = pool.Acquire(5);
        live->push_back(42);
        pool.Clear();
    }
    CHECK(live->at(0) == 42);
    live.reset();

    XER::Network::Transport::IOBuffer buffer(4097);
    buffer.data()[4096] = 23;
    const auto copy = buffer;
    CHECK(copy.size() == 4097 && copy.end()[-1] == 23);

    IOCacheManager cache(3);
    cache.Put("a", {1});
    cache.Put("b", {2, 3});
    cache.Put("a", {1, 2, 3, 4});
    std::vector<std::uint8_t> bytes;
    CHECK(!cache.Get("a", bytes) && cache.Get("b", bytes));
    CHECK(cache.GetSizeBytes() == 2 && bytes[1] == 3);

    AsyncTaskQueue queue(0);
    auto id = queue.EnqueueTask([] {});
    CHECK(id && queue.CancelTask(id));
    QueuedTask next(nullptr, nullptr, 0, 0);
    CHECK(!queue.WaitAndDequeue(next, 0));
    CHECK(queue.IsEmpty() && queue.GetCancelledCount() == 0);
    CHECK(queue.TryEnqueueTask([] {}));
    auto blocked = std::async(std::launch::async, [&] { return queue.EnqueueTask([] {}); });
    queue.Shutdown();
    CHECK(blocked.get() == 0 && !queue.WaitAndDequeue(next, -1));

    IOThreadPool workers(2);
    std::atomic<int> count = 0;
    workers.Enqueue([] { throw 1; });
    workers.Enqueue([&] { workers.Stop(); });
    for (int i = 0; i < 100; ++i) workers.Enqueue([&] { ++count; });
    auto waiter = std::async(std::launch::async, [&] { workers.WaitAll(); });
    auto stopper = std::async(std::launch::async, [&] { workers.Stop(); });
    workers.Stop();
    stopper.get();
    waiter.get();
    CHECK(count == 100 && !workers.IsRunning());
    std::promise<void> pending;
    auto result = pending.get_future();
    workers.Enqueue([p = std::move(pending)]() mutable { p.set_value(); });
    CHECK(result.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
    CHECK(!workers.TryEnqueue([] {}) && workers.GetPendingTaskCount() == 0);
    workers.Start();
    workers.Enqueue([&] { ++count; });
    workers.WaitAll();
    CHECK(count == 101);
}
