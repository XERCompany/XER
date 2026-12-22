#include "mve_cctv.h"

#include "async_io/io_thread_pool.h"

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <future>
#include <mutex>
#include <utility>

namespace XER::MVE {
namespace {

class Analyzer {
public:
    explicit Analyzer(const CctvOptions& options) : engine(options.inference), options_(options) {}

    void Process(RgbaImage image, CctvFrame& frame) {
        if (!options_.nsfw_path.empty()) {
            frame.moderation = engine.CheckNsfw(image, options_.nsfw_threshold);
            if (!frame.moderation->allowed) {
                frame.error = frame.moderation->error;
                Reset();
                return;
            }
        }
        if (!options_.detector_path.empty()) {
            frame.objects = engine.DetectObjects(image, &frame.error);
            if (!frame.error.empty()) {
                frame.objects.clear();
                Reset();
                return;
            }
            tracker_.Update(frame.objects, image.width, image.height);
        }

        auto luma = RgbaToGray(ResizeBilinear(image, 64, 36));
        if (previous_.Valid() && width_ == image.width && height_ == image.height) {
            size_t changed = 0;
            for (size_t i = 0; i < luma.pixels.size(); ++i)
                if (std::abs(int(luma.pixels[i]) - previous_.pixels[i]) >= 24) ++changed;
            frame.changed_fraction = static_cast<float>(changed) / static_cast<float>(luma.pixels.size());
            frame.motion = frame.changed_fraction >= options_.motion_threshold;
        }
        previous_ = std::move(luma);
        width_ = image.width;
        height_ = image.height;
        frame.image = std::move(image);
    }

    void Reset() {
        previous_ = {};
        tracker_.Reset();
    }

    VisionEngine engine;

private:
    CctvOptions options_;
    ObjectTracker tracker_;
    GrayImage previous_;
    int width_ = 0, height_ = 0;
};

}  // namespace

struct CctvStream::Impl {
    std::mutex mutex;
    std::condition_variable available;
    std::once_flag stop;
    bool closing = false;
    RgbaImage pending;
    CctvSnapshot state;
    ModelProviders reports;
    AsyncIO::IO::Async::IOThreadPool pool{1};

    void Run(const CctvOptions& options, std::promise<std::string> ready) {
        Analyzer analyzer(options);
        std::string error;
        if ((!options.nsfw_path.empty() && !analyzer.engine.LoadNsfwFilter(options.nsfw_path, &error)) ||
            (!options.detector_path.empty() && !analyzer.engine.LoadObjectDetector(options.detector_path, &error))) {
            ready.set_value(error.empty() ? "failed to load CCTV model" : error);
            return;
        }
        reports = analyzer.engine.Providers();
        ready.set_value({});
        for (;;) {
            RgbaImage input;
            auto frame = std::make_shared<CctvFrame>();
            {
                std::unique_lock lock(mutex);
                available.wait(lock, [&] { return closing || pending.Valid(); });
                if (!pending.Valid()) break;
                input = std::exchange(pending, {});
                frame->sequence = state.submitted;
            }
            const auto start = std::chrono::steady_clock::now();
            try {
                analyzer.Process(std::move(input), *frame);
            } catch (...) {
                analyzer.Reset();
                frame->objects.clear();
                frame->image = {};
                frame->error = "CCTV frame analysis failed";
            }
            frame->processing_ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - start).count();
            std::lock_guard lock(mutex);
            ++state.processed;
            if (!frame->error.empty()) ++state.failures;
            else if (frame->moderation && !frame->moderation->allowed) ++state.blocked;
            state.latest = std::move(frame);
        }
    }
};

CctvStream::CctvStream() : impl_(std::make_unique<Impl>()) {}
CctvStream::~CctvStream() { Stop(); }

std::unique_ptr<CctvStream> CctvStream::Open(CctvOptions options, std::string* error) {
    if (error) error->clear();
    if (!(options.nsfw_threshold > 0 && options.nsfw_threshold <= 1 &&
          options.motion_threshold > 0 && options.motion_threshold <= 1)) {
        if (error) *error = "CCTV thresholds must be in (0,1]";
        return {};
    }
    std::unique_ptr<CctvStream> stream(new CctvStream);
    auto* impl = stream->impl_.get();
    std::promise<std::string> ready;
    auto loaded = ready.get_future();
    impl->pool.Enqueue([impl, options = std::move(options), ready = std::move(ready)]() mutable {
        impl->Run(options, std::move(ready));
    });
    try {
        auto message = loaded.get();
        if (message.empty()) return stream;
        if (error) *error = std::move(message);
    } catch (const std::future_error&) {
        if (error) *error = "CCTV worker failed to initialize";
    }
    return {};
}

bool CctvStream::Submit(RgbaImage image) {
    if (!image.Valid()) return false;
    {
        std::lock_guard lock(impl_->mutex);
        if (impl_->closing) return false;
        ++impl_->state.submitted;
        if (impl_->pending.Valid()) ++impl_->state.dropped;
        impl_->pending = std::move(image);
    }
    impl_->available.notify_one();
    return true;
}

CctvSnapshot CctvStream::Snapshot() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->state;
}

const ModelProviders& CctvStream::Providers() const { return impl_->reports; }

void CctvStream::Stop() {
    std::call_once(impl_->stop, [this] {
        {
            std::lock_guard lock(impl_->mutex);
            impl_->closing = true;
        }
        impl_->available.notify_one();
        impl_->pool.Stop();
    });
}

}  // namespace XER::MVE
