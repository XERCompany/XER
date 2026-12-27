#include "async_io/io_thread_pool.h"
#include "async_io/async_file_reader.h"
#include "async_io/async_file_writer.h"
#ifndef XER_IO_STANDALONE
#include "audio/audio_core/audio_async_manager.h"
#include "audio/file_io_codecs/codec_wav_pcm.h"
#endif
#include <cmath>
#include "media/demuxer/async_data_source.h"
#include "media/demuxer/file_data_source.h"
#ifndef XER_IO_STANDALONE
#include "l2_frame_cache.h"
#endif
#ifdef XER_TEST_FORMATCONV
#include "content/formatconv/batch_converter.h"
#endif

#include "l2_write_queue.h"
#include "ui/widgets/node_viewport.h"
#include "helper/tool_to.h"
#include "helper/path_utils.h"
#ifdef CreateFile
#undef CreateFile
#endif
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <latch>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#undef CreateFile
#endif

namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
using namespace XER::AsyncIO::IO::Async;

#define REQUIRE(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%d: %s failed\n", __LINE__, #expr); \
    std::_Exit(1); } } while (false)

void TestCacheQueue() {
    XER::VideoEditor::detail::L2WriteQueue<int> queue;
    constexpr size_t hd = 1920u * 1080 * 4, cap = 128u << 20;
    REQUIRE(queue.TryPush(0, 8, hd, cap));
    REQUIRE(queue.TryPush(0, 8, hd * 4, cap));
    REQUIRE(!queue.TryPush(0, 8, hd * 16, cap));
    REQUIRE(queue.Bytes() == hd * 5);
    int ignored;
    for (int i = 0; i < 2; ++i) { REQUIRE(queue.Pop(ignored)); queue.Complete(); }
    REQUIRE(queue.Bytes() == 0);
    REQUIRE(queue.TryPush(1, 1));
    REQUIRE(!queue.TryPush(2, 1));
    int item = 0;
    REQUIRE(queue.Pop(item) && item == 1);
    auto first = std::async(std::launch::async, [&] { queue.Flush(); });
    auto second = std::async(std::launch::async, [&] { queue.Flush(); });
    REQUIRE(first.wait_for(20ms) == std::future_status::timeout);
    REQUIRE(second.wait_for(20ms) == std::future_status::timeout);
    REQUIRE(queue.TryPush(3, 1));
    queue.Close();
    REQUIRE(!queue.TryPush(4, 2));
    queue.Complete();
    REQUIRE(queue.Pop(item) && item == 3);
    REQUIRE(first.wait_for(20ms) == std::future_status::timeout);
    queue.Complete();
    first.get();
    second.get();
    REQUIRE(!queue.Pop(item));
}

void TestPool() {
    IOThreadPool pool(1);
    std::latch gate(1), entered(2);
    pool.Enqueue([&] { gate.wait(); });
    auto wait = [&] { entered.count_down(); pool.WaitAll(); };
    auto a = std::async(std::launch::async, wait);
    auto b = std::async(std::launch::async, wait);
    entered.wait();
    REQUIRE(a.wait_for(20ms) == std::future_status::timeout);
    REQUIRE(b.wait_for(20ms) == std::future_status::timeout);
    gate.count_down();
    REQUIRE(a.wait_for(3s) == std::future_status::ready);
    REQUIRE(b.wait_for(3s) == std::future_status::ready);
    a.get();
    b.get();

    std::latch finish(1);
    pool.Enqueue([&] { finish.wait(); });
    auto stop = std::async(std::launch::async, [&] { pool.Stop(); });
    while (pool.IsRunning()) std::this_thread::yield();
    REQUIRE(!pool.TryEnqueue([] {}));
    bool rejected = false;
    try { pool.Enqueue([] {}); } catch (const std::runtime_error&) { rejected = true; }
    REQUIRE(rejected);
    auto second = std::async(std::launch::async, [&] { pool.Stop(); });
    auto drain = std::async(std::launch::async, [&] { pool.WaitAll(); });
    REQUIRE(drain.wait_for(20ms) == std::future_status::timeout);
    finish.count_down();
    stop.get();
    second.get();
    drain.get();
    pool.Start();
    REQUIRE(pool.TryEnqueue([] {}));
    pool.WaitAll();
}

void TestLargeFile(const fs::path& path) {
    constexpr std::int64_t offset = 3LL << 30;
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    DWORD n = 0;
    if (!DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr)) {
        CloseHandle(file);
        std::puts("SKIP sparse file unsupported");
        return;
    }
    LARGE_INTEGER position{};
    position.QuadPart = offset;
    REQUIRE(SetFilePointerEx(file, position, nullptr, FILE_BEGIN));
    REQUIRE(WriteFile(file, "Z", 1, &n, nullptr) && n == 1);
    CloseHandle(file);
#else
    {
        std::ofstream out(path, std::ios::binary);
        REQUIRE(out.seekp(offset).put('Z'));
    }
#endif
    auto source = XER::Media::FileDataSource::Open(path.string(), nullptr);
    REQUIRE(source && source->size() == offset + 1);
    std::uint8_t byte = 0;
    std::size_t count = 0;
    using Status = XER::Media::DataSource::Status;
    REQUIRE(source->ReadAt(offset, &byte, 1, &count) == Status::kOk);
    REQUIRE(byte == 'Z' && count == 1);
    REQUIRE(source->ReadAt(offset + 1, &byte, 1, &count) == Status::kEos);
    REQUIRE(count == 0);
    const auto empty = path.parent_path() / "empty";
    std::ofstream(empty).close();
    auto zero = XER::Media::FileDataSource::Open(empty.string(), nullptr);
    REQUIRE(zero && zero->size() == 0);
    REQUIRE(zero->ReadAt(0, &byte, 1, &count) == Status::kEos && count == 0);
}

void TestFiles(const fs::path& dir) {
    auto& pool = IOThreadPool::GetSharedInstance();
#ifndef XER_IO_STANDALONE
    auto& audio = XER::Audio::Core::AudioAsyncManager::Instance();
#endif
    const auto input = (dir / "input").string();
    std::ofstream(input) << "abc";
    std::latch release(1);
    for (size_t i = 0; i < pool.GetThreadCount(); ++i)
        pool.Enqueue([&] { release.wait(); });

#ifndef XER_IO_STANDALONE
    audio.Stop();
    REQUIRE(pool.IsRunning() && !audio.IsRunning());
    audio.Start();
#endif
    auto source = XER::Media::AsyncDataSource::Open(input, nullptr);
    REQUIRE(source);
    auto future = source->ReadAtAsync(1, 1);
    source.reset();
    auto reader = std::make_unique<AsyncFileReader>();
    REQUIRE(reader->OpenFile(input));
    std::promise<bool> read;
    REQUIRE(reader->ReadAsync(1, [&](int error, size_t n, const uint8_t* data) {
        reader.reset();
        read.set_value(!error && n == 1 && data[0] == 'a');
    }));
    const uint8_t value = 42;
    AsyncFileWriter writer;
    REQUIRE(writer.CreateFile((dir / "old").string()));
    std::promise<int> written;
    REQUIRE(writer.WriteAsync(&value, 1, [&](int error, size_t) { written.set_value(error); }));
    REQUIRE(writer.CreateFile((dir / "new").string()));
    std::promise<int> cancelled;
    {
        AsyncFileWriter temporary;
        REQUIRE(temporary.CreateFile((dir / "temporary").string()));
        REQUIRE(temporary.WriteAsync(&value, 1, [&](int error, size_t) {
            cancelled.set_value(error);
        }));
    }
    release.count_down();
    REQUIRE(cancelled.get_future().get() != 0);
    REQUIRE(future.get() == std::vector<uint8_t>{'b'});
    REQUIRE(read.get_future().get());
    REQUIRE(written.get_future().get() != 0);
    pool.WaitAll();
    REQUIRE(writer.GetBytesWritten() == 0 && fs::file_size(dir / "new") == 0);
    REQUIRE(writer.WriteAsync(&value, 1, [](int, size_t) { throw std::runtime_error("callback"); }));
    pool.WaitAll();
    REQUIRE(!writer.IsWriting() && writer.GetBytesWritten() == 1);
    AsyncFileReader throwing;
    REQUIRE(throwing.OpenFile(input));
    REQUIRE(throwing.ReadAsync(1, [](int, size_t, const uint8_t*) {
        throw std::runtime_error("read callback");
    }));
    pool.WaitAll();
    REQUIRE(!throwing.IsReading());
    REQUIRE(throwing.ReadAsync(1, {}));
    pool.WaitAll();
    AsyncFileReader missing;
    const auto transient = dir / "removed";
    std::ofstream(transient) << "test";
    REQUIRE(missing.OpenFile(transient.string()));
    REQUIRE(fs::remove(transient));
    std::latch start(2);
    auto observer = std::async(std::launch::async, [&] {
        start.arrive_and_wait();
        for (int i = 0; i < 100; ++i) (void)missing.GetLastError();
    });
    start.arrive_and_wait();
    std::vector<uint8_t> bytes;
    for (int i = 0; i < 100; ++i) REQUIRE(!missing.ReadSync(1, bytes));
    observer.get();
    REQUIRE(!missing.GetLastError().empty());
    pool.Stop();
    REQUIRE(!writer.WriteAsync(&value, 1, {}));
    REQUIRE(!writer.IsWriting());
    source = XER::Media::AsyncDataSource::Open(input, nullptr);
    REQUIRE(source && source->ReadAtAsync(0, 1).get().empty());
    REQUIRE(source->pending_reads() == 0);
    pool.Start();
}

#ifdef XER_TEST_FORMATCONV
void TestConversion(const fs::path& dir) {
    using namespace XER::Content::FormatConv;
    ConvertOptions opts;
    opts.target_format = "ply";
    opts.output_dir = dir.string();
    const auto first = (dir / "a" / "mesh.obj").string();
    fs::create_directory(dir / "a");
    std::ofstream(first) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    const auto target = dir / "mesh.ply";
    auto both = BatchConverter::ConvertFiles({first, (dir / "b" / "mesh.obj").string()}, opts);
    REQUIRE(both.size() == 2 && both[0].error.starts_with("duplicate output"));
    REQUIRE(both[1].error == both[0].error && !fs::exists(target));
    auto& pool = IOThreadPool::GetSharedInstance();
    std::latch gate(1);
    // Leave one worker for the conversion. The nested invocation below
    // must make progress even when no additional worker is available.
    for (size_t i = 1; i < pool.GetThreadCount(); ++i)
        pool.Enqueue([&] { gate.wait(); });
    auto conversion = std::async(std::launch::async, [&] {
        return BatchConverter::ConvertFiles({first}, opts);
    });
    REQUIRE(conversion.wait_for(5s) == std::future_status::ready);
    REQUIRE(conversion.get().at(0).ok && fs::file_size(target) > 0);
    opts.overwrite = true;
    std::promise<bool> nested;
    pool.Enqueue([&] {
        nested.set_value(BatchConverter::ConvertFiles({first}, opts).at(0).ok);
    });
    REQUIRE(nested.get_future().get());
    gate.count_down();
    auto overlap = BatchConverter::ConvertFiles({target.string()}, opts);
    REQUIRE(overlap[0].error.starts_with("output overlaps input"));
    pool.WaitAll();
}
#endif

#ifndef XER_IO_STANDALONE
void TestAudio(const fs::path& dir) {
    auto& audio = XER::Audio::Core::AudioAsyncManager::Instance();
    std::vector<float> stereo{0, 1, 0, -1};
    std::vector<float> copied(4);
    auto copy = audio.ProcessAudioAsync(stereo.data(), copied.data(), 2, 2);
    auto analysis = audio.AnalyzeAudioAsync(stereo.data(), stereo.size());
    stereo.assign(4, 0);
    copy.get();
    REQUIRE(copied == std::vector<float>({0, 1, 0, -1}));
    auto metrics = analysis.get().data;
    REQUIRE(metrics.size() == 2 && metrics[0] == 1);
    REQUIRE(std::abs(metrics[1] - std::sqrt(0.5f)) < 0.0001f);
    REQUIRE(audio.AnalyzeAudioAsync(stereo.data(), 4).get().data == std::vector<float>({0, 0}));
    constexpr size_t frames = 2048;
    for (const int channels : {1, 2}) {
        const int rate = channels == 1 ? 44100 : 32000;
        std::vector<float> source(frames * channels, 0.0f);
        source[0] = 0.25f;
        source.back() = -0.25f;
        std::vector<uint8_t> wav;
        REQUIRE(XER::Audio::CodecIO::WavPcmCodec{}.Encode16(
            source.data(), frames, wav, rate, channels));
        auto file = dir / "signal.wav";
        std::ofstream(file, std::ios::binary).write(
            reinterpret_cast<const char*>(wav.data()), static_cast<std::streamsize>(wav.size()));
        auto decoded = audio.LoadAudioFileAsync(file.string()).get();
        REQUIRE(decoded.sample_rate == rate && decoded.channels == channels);
        REQUIRE(decoded.frame_count == frames && decoded.data.size() == source.size());
        REQUIRE(std::abs(decoded.data.front() - 0.25f) < 0.001f);
        REQUIRE(std::abs(decoded.data.back() + 0.25f) < 0.001f);
        std::vector<float> output(source.size(), 0);
        audio.ProcessEffectAsync("EQ", decoded.data.data(), output.data(),
                                 frames, channels, rate).get();
        REQUIRE(output != decoded.data);
        REQUIRE(std::abs(output.front()) > 0.01f && std::abs(output.back()) > 0.01f);
        bool rejected = false;
        try {
            audio.ProcessEffectAsync("not-a-preset", source.data(), output.data(), frames).get();
        } catch (const std::invalid_argument&) { rejected = true; }
        REQUIRE(rejected);
    }
    bool failed = false;
    try { audio.LoadAudioFileAsync((dir / "missing.wav").string()).get(); }
    catch (const std::runtime_error&) { failed = true; }
    REQUIRE(failed);
}

void TestFlush(const fs::path& dir) {
    using namespace XER::VideoEditor;
    L2FrameCache cache(dir, 1 << 20);
    video::Frame frame(8, 8, video::PixelFormat::BGRA8);
    EffectFrameCache::Key key{"clip", 1000, 1};
    for (int i = 0; i < 100; ++i) {
        cache.Store(key, frame);
        cache.Flush();
    }
    video::Frame result;
    REQUIRE(cache.Lookup(key, &result) && result.Width() == 8);
}
#endif
}  // namespace

int main() {
    const auto dir = fs::temp_directory_path() /
        ("xer-io-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    REQUIRE(fs::create_directory(dir));
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::puts("Pool");
    const auto unicode = dir / fs::path(u8"\u0442\u0435\u0441\u0442-\u4e2d\U0001f600");
    REQUIRE(fs::create_directory(unicode));
    const auto input = unicode / "in";
    const auto output = unicode / "out";
    std::string error;
    REQUIRE(XER::Helper::ToolTo::WriteTextFile(input, "abc", false, &error));
    REQUIRE(XER::Helper::ToolTo::CopyBinary(input, output, &error));
    REQUIRE(!XER::Helper::ToolTo::CopyBinary(input, input, &error));
    REQUIRE(XER::Helper::ToolTo::ReadTextFile(output) == "abc");
    auto media = XER::Media::AsyncDataSource::Open(XER::Helper::Path::ToUtf8(output), &error);
    REQUIRE(media && media->ReadAtAsync(0, 3).get().size() == 3);
    media.reset();
    for (const int nodes : {100, 1000}) {
        namespace viewport = XER::UI::Widgets::NodeViewport;
        int visible = 0, hit = 0;
        const auto start = std::chrono::steady_clock::now();
        for (int step = 0; step < 500; ++step) {
            const double pan = step * 0.5;
            for (int i = 0; i < nodes; ++i) {
                const double x = i%10 * 200 - pan, y = i/10 * 150;
                visible += viewport::Visible(x, y, 180, 120, 1200, 720);
                if (viewport::Contains(x, y, 180, 120, 450-pan, 175)) {
                    REQUIRE(i == 12);
                    ++hit;
                }
            }
        }
        REQUIRE(hit == 500 && visible > 0 && visible < 500*nodes);
        std::printf("viewport nodes=%d visible=%d ns/pan=%.1f\n", nodes, visible,
            std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/500);
    }
    TestCacheQueue();
    TestPool();
    std::puts("LargeFile");
    TestLargeFile(dir / "large");
    std::puts("Files");
    TestFiles(dir);
#ifndef XER_IO_STANDALONE
    std::puts("Audio");
    TestAudio(dir);
#endif
#ifdef XER_TEST_FORMATCONV
    std::puts("Conversion");
    TestConversion(dir);
#endif
#ifndef XER_IO_STANDALONE
    std::puts("Flush");
    TestFlush(dir);
#endif
    fs::remove_all(dir);
    std::puts("Async I/O regression checks passed");
}
