#include "config.h"

#if XER_PLATFORM_LINUX && __has_include(<linux/videodev2.h>)

#include "mve_camera.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace XER::MVE {
namespace {

bool Control(int fd, unsigned long request, void* arg) {
    int status;
    do {
        status = ioctl(fd, request, arg);
    } while (status < 0 && errno == EINTR);
    return status >= 0;
}

bool QueryDevice(int fd, std::string& name) {
    v4l2_capability info{};
    if (!Control(fd, VIDIOC_QUERYCAP, &info)) return false;
    const auto caps = (info.capabilities & V4L2_CAP_DEVICE_CAPS) ? info.device_caps : info.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING)) return false;
    const auto* card = reinterpret_cast<const char*>(info.card);
    name.assign(card, strnlen(card, sizeof(info.card)));
    return true;
}

constexpr auto kCapture = V4L2_BUF_TYPE_VIDEO_CAPTURE;

v4l2_buffer Buffer(unsigned int index) {
    v4l2_buffer buf{};
    buf.type = kCapture;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = index;
    return buf;
}

}  // namespace

std::vector<CameraDeviceInfo> EnumerateCameras() {
    std::vector<CameraDeviceInfo> result;
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator("/dev", ec);
         !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
        const auto filename = it->path().filename().string();
        if (!filename.starts_with("video")) continue;
        int index = -1;
        const char* end = filename.data() + filename.size();
        const auto parsed = std::from_chars(filename.data() + 5, end, index);
        if (parsed.ec != std::errc{} || parsed.ptr != end || index < 0) continue;
        const int fd = open(it->path().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        std::string name;
        const bool usable = QueryDevice(fd, name);
        close(fd);
        if (usable) result.push_back({name, it->path().string(), index});
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.index < b.index; });
    return result;
}

struct CameraCapture::Impl {
    struct Mapping {
        void* address;
        size_t length;
    };
    int fd = -1;
    int width = 0, height = 0, stride = 0;
    bool streaming = false;
    Yuv422Order order = Yuv422Order::Yuyv;
    std::string name;
    std::vector<Mapping> buffers;

    void Stop() {
        if (streaming) {
            auto type = kCapture;
            Control(fd, VIDIOC_STREAMOFF, &type);
        }
        for (const auto& buffer : buffers) munmap(buffer.address, buffer.length);
        buffers.clear();
        if (fd >= 0) close(fd);
        fd = -1;
        streaming = false;
        name.clear();
        width = height = stride = 0;
    }
    ~Impl() { Stop(); }
};

CameraCapture::CameraCapture() : impl_(std::make_unique<Impl>()) {}
CameraCapture::~CameraCapture() = default;

bool CameraCapture::Open(int device_index, int preferred_width, int preferred_height, std::string* error_out) {
    Close();
    if (error_out) error_out->clear();
    auto fail = [&](const std::string& message) {
        if (error_out) *error_out = "V4L2: " + message;
        Close();
        return false;
    };
    if (device_index < 0 || preferred_width <= 0 || preferred_height <= 0) return fail("invalid camera request");
    const auto path = "/dev/video" + std::to_string(device_index);
    const int fd = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return fail(path + ": " + std::strerror(errno));
    impl_->fd = fd;
    if (!QueryDevice(fd, impl_->name)) return fail("single-plane streaming unavailable");

    // Accept both common packed YUV orders. Drivers may substitute a
    // compressed format or change row pitch, even on a successful S_FMT.
    for (auto fourcc : {V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_UYVY}) {
        v4l2_format fmt{};
        fmt.type = kCapture;
        auto& pix = fmt.fmt.pix;
        pix.width = preferred_width;
        pix.height = preferred_height;
        pix.pixelformat = fourcc;
        pix.field = V4L2_FIELD_ANY;
        if (!Control(fd, VIDIOC_S_FMT, &fmt) ||
            (pix.pixelformat != V4L2_PIX_FMT_YUYV && pix.pixelformat != V4L2_PIX_FMT_UYVY)) continue;
        if (!pix.width || !pix.height || pix.width % 2 || pix.width > 16384 || pix.height > 16384 ||
            pix.bytesperline > 0x7fffffffU) return fail("invalid frame geometry");
        impl_->width = static_cast<int>(pix.width);
        impl_->height = static_cast<int>(pix.height);
        impl_->stride = static_cast<int>(pix.bytesperline);
        impl_->order = pix.pixelformat == V4L2_PIX_FMT_YUYV ? Yuv422Order::Yuyv : Yuv422Order::Uyvy;
        break;
    }
    if (!impl_->width) return fail("device does not support YUYV or UYVY");
    v4l2_requestbuffers req{};
    req.type = kCapture;
    req.memory = V4L2_MEMORY_MMAP;
    req.count = 4;
    if (!Control(fd, VIDIOC_REQBUFS, &req) || !req.count) return fail("cannot allocate streaming buffers");
    impl_->buffers.reserve(req.count);
    for (unsigned int i = 0; i < req.count; ++i) {
        auto buf = Buffer(i);
        if (!Control(fd, VIDIOC_QUERYBUF, &buf)) return fail("cannot query streaming buffer");
        void* address = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buf.m.offset);
        if (address == MAP_FAILED) return fail("cannot map streaming buffer");
        impl_->buffers.push_back({address, buf.length});
        if (!Control(fd, VIDIOC_QBUF, &buf)) return fail("cannot enqueue streaming buffer");
    }
    auto type = kCapture;
    if (!Control(fd, VIDIOC_STREAMON, &type)) return fail("cannot start streaming");
    impl_->streaming = true;
    return true;
}

void CameraCapture::Close() { impl_->Stop(); }
bool CameraCapture::IsOpen() const { return impl_->streaming; }
int CameraCapture::Width() const { return impl_->width; }
int CameraCapture::Height() const { return impl_->height; }
std::string CameraCapture::DeviceName() const { return impl_->name; }

bool CameraCapture::GrabFrame(RgbaImage& out, std::string* error_out) {
    if (error_out) error_out->clear();
    if (!IsOpen()) {
        if (error_out) *error_out = "camera not open";
        return false;
    }
    auto buf = Buffer(0);
    if (!Control(impl_->fd, VIDIOC_DQBUF, &buf)) {
        if (errno == EAGAIN) return false;
        if (error_out) *error_out = "V4L2: dequeue failed";
        Close();
        return false;
    }
    RgbaImage frame;
    if (buf.index < impl_->buffers.size() && !(buf.flags & V4L2_BUF_FLAG_ERROR)) {
        const auto& mapping = impl_->buffers[buf.index];
        if (buf.bytesused <= mapping.length) {
            frame = FromYuv422({static_cast<const uint8_t*>(mapping.address), buf.bytesused},
                               Width(), Height(), impl_->stride, impl_->order);
        }
    }
    if (!Control(impl_->fd, VIDIOC_QBUF, &buf)) {
        if (error_out) *error_out = "V4L2: cannot return streaming buffer";
        Close();
        return false;
    }
    if (!frame.Valid()) {
        if (error_out) *error_out = "V4L2: incomplete camera frame";
        return false;
    }
    out = std::move(frame);
    return true;
}

}  // namespace XER::MVE

#endif
