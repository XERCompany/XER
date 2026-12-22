#include "config.h"
#include "mve_camera.h"

#if XER_PLATFORM_WINDOWS

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <windows.h>

#endif

// Media Foundation capture implemented against the raw COM API (no ATL) so
// it builds with llvm-mingw. Frames are requested as RGB32 and repacked.

#include <cstring>

namespace XER::MVE {

#if XER_PLATFORM_WINDOWS

namespace {

struct MfInit {
    bool ok = false;
    bool com = false;
    MfInit() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        com = SUCCEEDED(hr);
        if (com || hr == RPC_E_CHANGED_MODE) {
            ok = SUCCEEDED(MFStartup(MF_VERSION));
        }
    }
    ~MfInit() {
        if (ok) {
            MFShutdown();
        }
        if (com) CoUninitialize();
    }
};

template <typename T>
struct ComPtr {
    T* ptr = nullptr;
    ComPtr() = default;
    ~ComPtr() {
        if (ptr) {
            ptr->Release();
        }
    }
    T** operator&() { return &ptr; }
    void Reset() {
        if (ptr) {
            ptr->Release();
            ptr = nullptr;
        }
    }
    T* operator->() { return ptr; }
    operator T*() { return ptr; }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
};

}  // namespace

std::vector<CameraDeviceInfo> EnumerateCameras() {
    std::vector<CameraDeviceInfo> devices;
    MfInit init;
    if (!init.ok) {
        return devices;
    }
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 1))) {
        return devices;
    }
    attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** raw = nullptr;
    UINT32 count = 0;
    if (FAILED(MFEnumDeviceSources(attrs, &raw, &count))) {
        return devices;
    }
    for (UINT32 i = 0; i < count; ++i) {
        CameraDeviceInfo info;
        info.index = static_cast<int>(i);
        WCHAR* name = nullptr;
        UINT32 len = 0;
        if (SUCCEEDED(raw[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len)) && name) {
            char narrow[256] = {};
            WideCharToMultiByte(CP_UTF8, 0, name, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
            info.name = narrow;
            CoTaskMemFree(name);
        }
        WCHAR* link = nullptr;
        if (SUCCEEDED(raw[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &len)) && link) {
            char narrow[512] = {};
            WideCharToMultiByte(CP_UTF8, 0, link, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
            info.symbolic_link = narrow;
            CoTaskMemFree(link);
        }
        devices.push_back(info);
        raw[i]->Release();
    }
    CoTaskMemFree(raw);
    return devices;
}

struct CameraCapture::Impl {
    ComPtr<IMFMediaSource> source;
    ComPtr<IMFSourceReader> reader;
    bool open = false;
    int width = 0;
    int height = 0;
    std::string name;
    MfInit init;
    LONG stride = 0;
};

CameraCapture::CameraCapture() : impl_(std::make_unique<Impl>()) {}
CameraCapture::~CameraCapture() {
    Close();
}

bool CameraCapture::Open(int device_index, int preferred_width, int preferred_height, std::string* error_out) {
    Close();
    if (device_index < 0 || preferred_width <= 0 || preferred_height <= 0) {
        if (error_out) *error_out = "invalid camera request";
        return false;
    }
    if (!impl_->init.ok) {
        if (error_out) {
            *error_out = "media foundation unavailable";
        }
        return false;
    }
    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 1))) {
        if (error_out) *error_out = "cannot create camera attributes";
        return false;
    }
    attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** raw = nullptr;
    UINT32 count = 0;
    if (FAILED(MFEnumDeviceSources(attrs, &raw, &count)) || device_index >= static_cast<int>(count)) {
        if (raw) {
            for (UINT32 i = 0; i < count; ++i) raw[i]->Release();
            CoTaskMemFree(raw);
        }
        if (error_out) {
            *error_out = "device not found";
        }
        return false;
    }
    HRESULT hr = raw[device_index]->ActivateObject(IID_PPV_ARGS(&impl_->source));
    WCHAR* name = nullptr;
    UINT32 len = 0;
    if (SUCCEEDED(raw[device_index]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len)) && name) {
        char narrow[256] = {};
        WideCharToMultiByte(CP_UTF8, 0, name, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
        impl_->name = narrow;
        CoTaskMemFree(name);
    }
    for (UINT32 i = 0; i < count; ++i) {
        raw[i]->Release();
    }
    CoTaskMemFree(raw);
    if (FAILED(hr)) {
        if (error_out) {
            *error_out = "cannot activate device";
        }
        return false;
    }

    ComPtr<IMFAttributes> reader_attrs;
    if (FAILED(MFCreateAttributes(&reader_attrs, 2))) {
        if (error_out) *error_out = "cannot create reader attributes";
        Close();
        return false;
    }
    reader_attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    hr = MFCreateSourceReaderFromMediaSource(impl_->source, reader_attrs, &impl_->reader);
    if (FAILED(hr)) {
        if (error_out) {
            *error_out = "cannot create source reader";
        }
        return false;
    }

    // Request RGB32 output; MF's video processor converts as needed.
    ComPtr<IMFMediaType> type;
    auto set_format = [&](bool request_size) {
        type.Reset();
        if (FAILED(MFCreateMediaType(&type)) ||
            FAILED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) ||
            FAILED(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32))) return false;
        if (request_size) MFSetAttributeSize(type, MF_MT_FRAME_SIZE, preferred_width, preferred_height);
        return SUCCEEDED(impl_->reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type));
    };
    ComPtr<IMFMediaType> actual;
    UINT32 w = 0, h = 0;
    GUID subtype{};
    if ((!set_format(true) && !set_format(false)) ||
        FAILED(impl_->reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &actual)) ||
        FAILED(actual->GetGUID(MF_MT_SUBTYPE, &subtype)) || subtype != MFVideoFormat_RGB32 ||
        FAILED(MFGetAttributeSize(actual, MF_MT_FRAME_SIZE, &w, &h)) ||
        w == 0 || h == 0 || w > 8192 || h > 8192) {
        if (error_out) *error_out = "camera cannot provide RGB32 frames";
        Close();
        return false;
    }
    impl_->width = static_cast<int>(w);
    impl_->height = static_cast<int>(h);
    UINT32 stride = 0;
    impl_->stride = SUCCEEDED(actual->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))
        ? static_cast<LONG>(stride) : static_cast<LONG>(w * 4);
    impl_->open = true;
    return true;
}

void CameraCapture::Close() {
    impl_->reader.Reset();
    if (impl_->source) {
        impl_->source->Shutdown();
    }
    impl_->source.Reset();
    impl_->open = false;
    impl_->width = impl_->height = 0;
    impl_->name.clear();
}

bool CameraCapture::IsOpen() const {
    return impl_->open;
}

int CameraCapture::Width() const { return impl_->width; }
int CameraCapture::Height() const { return impl_->height; }
std::string CameraCapture::DeviceName() const { return impl_->name; }

bool CameraCapture::GrabFrame(RgbaImage& out, std::string* error_out) {
    if (!impl_->open) {
        if (error_out) {
            *error_out = "camera not open";
        }
        return false;
    }
    DWORD stream_flags = 0;
    DWORD actual_stream = 0;
    LONGLONG timestamp = 0;
    ComPtr<IMFSample> sample;
    HRESULT hr = impl_->reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &actual_stream,
                                           &stream_flags, &timestamp, &sample);
    if (FAILED(hr)) {
        if (error_out) {
            *error_out = "read failed";
        }
        return false;
    }
    if (stream_flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED |
                        MF_SOURCE_READERF_ERROR)) {
        if (error_out) *error_out = "camera stopped or changed format";
        return false;
    }
    if (!sample) {
        return false;  // no frame yet (end of stream or not ready)
    }
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) {
        return false;
    }
    BYTE* data = nullptr;
    DWORD length = 0;
    if (FAILED(buffer->Lock(&data, nullptr, &length))) {
        return false;
    }
    const int w = impl_->width;
    const int h = impl_->height;
    const auto pitch = static_cast<size_t>(impl_->stride < 0 ? -int64_t(impl_->stride) : impl_->stride);
    if (pitch < static_cast<size_t>(w) * 4 || pitch > length / static_cast<size_t>(h)) {
        buffer->Unlock();
        if (error_out) *error_out = "invalid camera buffer stride";
        return false;
    }
    out = RgbaImage(w, h);
    // RGB32 layout in memory is BGRA (little-endian B,G,R,A byte order).
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t src_idx = (impl_->stride < 0 ? h - y - 1 : y) * pitch + x * 4;
            uint8_t* px = out.Pixel(x, y);
            px[0] = data[src_idx + 2];  // R
            px[1] = data[src_idx + 1];  // G
            px[2] = data[src_idx + 0];  // B
            px[3] = 255;
        }
    }
    buffer->Unlock();
    return true;
}

#elif !XER_PLATFORM_LINUX || !__has_include(<linux/videodev2.h>)

std::vector<CameraDeviceInfo> EnumerateCameras() { return {}; }

struct CameraCapture::Impl {
    bool open = false;
};
CameraCapture::CameraCapture() : impl_(std::make_unique<Impl>()) {}
CameraCapture::~CameraCapture() = default;
bool CameraCapture::Open(int, int, int, std::string* error_out) {
    if (error_out) {
        *error_out = "camera capture unavailable in this build";
    }
    return false;
}
void CameraCapture::Close() {}
bool CameraCapture::IsOpen() const { return false; }
bool CameraCapture::GrabFrame(RgbaImage&, std::string* error_out) {
    if (error_out) {
        *error_out = "camera unavailable";
    }
    return false;
}
int CameraCapture::Width() const { return 0; }
int CameraCapture::Height() const { return 0; }
std::string CameraCapture::DeviceName() const { return {}; }

#endif

}  // namespace XER::MVE
