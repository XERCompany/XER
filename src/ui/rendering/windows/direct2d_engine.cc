#include "direct2d_engine.h"
#include "d2d_presenter.h"
#include "helper/string_utils.h"
#include "ui/rendering/windows/direct2d_utils.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <wincodec.h>

#ifdef DrawText
#undef DrawText
#endif

namespace XER::UI::Rendering::Windows {
namespace {
using Detail::ThrowIfFailed;
using Detail::NormalizeRect;
using Detail::ToWideString;
using Detail::LruPut;



D2D1_RECT_F ToRect(Layout::Rect rect) {
    return D2D1::RectF(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height);
}





std::string FormatKey(const TextStyle& style) {
    return std::to_string(style.size) + "|" + std::to_string(style.weight) +
           "|" + (style.monospace ? "m" : "p");
}

// Appends a float/int to a cache key without allocating temporaries
// (std::to_string allocates; std::to_chars writes into a stack buffer).
void AppendNumber(std::string& out, float value) {
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof(buf), value);
    out.append(buf, r.ptr);
}
void AppendNumber(std::string& out, int value) {
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof(buf), value);
    out.append(buf, r.ptr);
}

// Same byte layout as FormatKey(), written into `out` without the
// intermediate std::string.
void AppendStyleKey(std::string& out, const TextStyle& style) {
    AppendNumber(out, style.size);
    out.push_back('|');
    AppendNumber(out, style.weight);
    out.push_back('|');
    out.push_back(style.monospace ? 'm' : 'p');
}

// LRU lookup: promotes the hit to the front of `order` (most recent).
// Map value types carry a `lru_it` back-pointer into `order`.
template <typename Map>
typename Map::mapped_type::value_type* LruGet(
    Map& map, std::list<std::string>& order, const std::string& key) {
    const auto it = map.find(key);
    if (it == map.end()) {
        return nullptr;
    }
    order.splice(order.begin(), order, it->second.lru_it);
    return &it->second.value;
}



} // namespace

Direct2DEngine::Direct2DEngine(HWND hwnd)
    : hwnd_(hwnd)
    , dpi_(hwnd != nullptr ? GetDpiForWindow(hwnd) : USER_DEFAULT_SCREEN_DPI) {
    if (dpi_ == 0) {
        dpi_ = USER_DEFAULT_SCREEN_DPI;
    }
    if (const char* env = std::getenv("XER_UI_PRESENT_FULL")) {
        force_full_present_ =
            env[0] != '\0' &&
            !(env[0] == '0' && env[1] == '\0') &&
            !(env[0] == 'o' && env[1] == 'f' && env[2] == 'f');
    }
    ThrowIfFailed(
        DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(write_factory_.GetAddressOf())
        ),
        "DWriteCreateFactory"
    );
    ThrowIfFailed(
        D2D1CreateFactory(
            D2D1_FACTORY_TYPE_SINGLE_THREADED,
            __uuidof(ID2D1Factory1),
            nullptr,
            reinterpret_cast<void**>(d2d_factory_.GetAddressOf())),
        "D2D1CreateFactory"
    );
    if (hwnd_ != nullptr) {
        presenter_ = std::make_unique<D2DPresenter>(hwnd_);
    }
}

Direct2DEngine::~Direct2DEngine() = default;

void Direct2DEngine::SetClearColor(Theme::Color color) {
    clear_color_ = color;
}



void Direct2DEngine::EnsureDevice() {
    if (d3d_device_ != nullptr && dc_ != nullptr) {
        return;
    }
    if (hwnd_ == nullptr || !IsWindow(hwnd_)) {
        throw std::runtime_error("Cannot create a renderer for an invalid HWND");
    }

    static const D3D_FEATURE_LEVEL kLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
    };
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        kLevels, static_cast<UINT>(std::size(kLevels)),
        D3D11_SDK_VERSION, d3d_device_.GetAddressOf(),
        nullptr, d3d_context_.GetAddressOf());
    if (FAILED(hr)) {
        // WARP keeps the UI functional on machines without a usable GPU.
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            kLevels, static_cast<UINT>(std::size(kLevels)),
            D3D11_SDK_VERSION, d3d_device_.GetAddressOf(),
            nullptr, d3d_context_.GetAddressOf());
    }
    ThrowIfFailed(hr, "D3D11CreateDevice");

    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
    ThrowIfFailed(
        d3d_device_->QueryInterface(IID_PPV_ARGS(&dxgi_device)),
        "ID3D11Device::QueryInterface(IDXGIDevice)");

    ThrowIfFailed(
        d2d_factory_->CreateDevice(dxgi_device.Get(),
                                   d2d_device_.GetAddressOf()),
        "ID2D1Factory1::CreateDevice");
    ThrowIfFailed(
        d2d_device_->CreateDeviceContext(
            D2D1_DEVICE_CONTEXT_OPTIONS_NONE, dc_.GetAddressOf()),
        "ID2D1Device::CreateDeviceContext");
    dc_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
}

void Direct2DEngine::ReleaseTargets() {
    canvas_.Reset();
    canvas_mutex_.Reset();
    canvas_tex_.Reset();
    canvas_shared_handle_ = nullptr;
    canvas_valid_ = false;
    canvas_mutex_held_ = false;
    target_size_ = {0, 0};
}

void Direct2DEngine::EnsureTargets(UINT32 width, UINT32 height) {
    if (width == 0 || height == 0) {
        throw std::invalid_argument("Cannot create a zero-size canvas");
    }
    if (target_size_.width == width && target_size_.height == height &&
        canvas_ != nullptr) {
        return;
    }

    ReleaseTargets();

    // Shared keyed-mutex texture: engine writes (key 0 -> 1), the
    // present thread reads (key 1 -> 0). See d2d_presenter.h.
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc = {1, 0};
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags =
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    // KEYEDMUTEX implies shareable — combining it with plain
    // MISC_SHARED is rejected with E_INVALIDARG.
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    ThrowIfFailed(
        d3d_device_->CreateTexture2D(&desc, nullptr,
                                     canvas_tex_.GetAddressOf()),
        "ID3D11Device::CreateTexture2D(canvas)");

    Microsoft::WRL::ComPtr<IDXGIResource> res;
    ThrowIfFailed(
        canvas_tex_.CopyTo(res.GetAddressOf()),
        "canvas texture QueryInterface(IDXGIResource)");
    ThrowIfFailed(
        res->GetSharedHandle(&canvas_shared_handle_),
        "IDXGIResource::GetSharedHandle");
    ThrowIfFailed(
        canvas_tex_.CopyTo(canvas_mutex_.GetAddressOf()),
        "canvas texture QueryInterface(IDXGIKeyedMutex)");

    Microsoft::WRL::ComPtr<IDXGISurface> surface;
    ThrowIfFailed(
        canvas_tex_.CopyTo(surface.GetAddressOf()),
        "canvas texture QueryInterface(IDXGISurface)");
    const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(dpi_), static_cast<float>(dpi_));
    ThrowIfFailed(
        dc_->CreateBitmapFromDxgiSurface(
            surface.Get(), &props, canvas_.GetAddressOf()),
        "ID2D1DeviceContext::CreateBitmapFromDxgiSurface(canvas)");

    canvas_valid_ = false;
    targets_recreated_ = true;
    ++canvas_generation_;
    target_size_ = D2D1::SizeU(width, height);
}

void Direct2DEngine::SetFrameDamage(Layout::Rect damage) {
    pending_damage_ = damage;
    pending_damage_valid_ = damage.width > 0.0f && damage.height > 0.0f;
}

void Direct2DEngine::BeginFrame(Layout::Rect bounds) {
    if (frame_started_) {
        throw std::logic_error("A Direct2D frame is already active");
    }
    if (bounds.width < 0.0f || bounds.height < 0.0f) {
        throw std::invalid_argument("Frame bounds cannot have negative dimensions");
    }

    counters_ = {};
    active_damage_ = pending_damage_;
    active_damage_valid_ = pending_damage_valid_;
    pending_damage_ = {};
    pending_damage_valid_ = false;

    targets_recreated_ = false;
    EnsureDevice();
    RECT client_rect{};
    if (!GetClientRect(hwnd_, &client_rect)) {
        throw std::runtime_error("GetClientRect failed while beginning a frame");
    }
    const UINT32 pixel_width =
        static_cast<UINT32>(std::max<LONG>(1, client_rect.right));
    const UINT32 pixel_height =
        static_cast<UINT32>(std::max<LONG>(1, client_rect.bottom));
    EnsureTargets(pixel_width, pixel_height);

    // Acquire the write side of the shared canvas. The presenter holds
    // it only for a sub-millisecond GPU copy, so a long timeout means it
    // is wedged: rebuild the hand-off once, then accept the race — a
    // dead present thread must not take the UI down with it.
    canvas_mutex_held_ = false;
    if (canvas_mutex_ != nullptr) {
        HRESULT hr = canvas_mutex_->AcquireSync(0, 32);
        if (FAILED(hr)) {
            presenter_.reset();
            presenter_ = std::make_unique<D2DPresenter>(hwnd_);
            hr = canvas_mutex_->AcquireSync(0, 8);
        }
        canvas_mutex_held_ = SUCCEEDED(hr);
    }

    dc_->BeginDraw();
    dc_->SetTarget(canvas_.Get());
    if (!canvas_valid_) {
        dc_->Clear(ToColor(clear_color_));
    }
    frame_started_ = true;
}

void Direct2DEngine::EndFrame() {
    RequireFrame();
    frame_started_ = false;

    const float dip_to_px = static_cast<float>(dpi_) / 96.0f;
    auto dip_to_px_rect = [&](const Layout::Rect& r) {
        RECT rc{
            static_cast<LONG>(std::floor(r.x * dip_to_px)) - 1,
            static_cast<LONG>(std::floor(r.y * dip_to_px)) - 1,
            static_cast<LONG>(std::ceil((r.x + r.width) * dip_to_px)) + 1,
            static_cast<LONG>(std::ceil((r.y + r.height) * dip_to_px)) + 1,
        };
        rc.left = std::max<LONG>(rc.left, 0);
        rc.top = std::max<LONG>(rc.top, 0);
        rc.right = std::min<LONG>(
            rc.right, static_cast<LONG>(target_size_.width));
        rc.bottom = std::min<LONG>(
            rc.bottom, static_cast<LONG>(target_size_.height));
        return rc;
    };

    RECT damage_px{};
    if (active_damage_valid_) {
        damage_px = dip_to_px_rect(active_damage_);
    }
    const bool damage_empty = !active_damage_valid_ ||
        damage_px.right <= damage_px.left ||
        damage_px.bottom <= damage_px.top;
    const bool damage_covers_all =
        active_damage_valid_ && damage_px.left <= 0 && damage_px.top <= 0 &&
        damage_px.right >= static_cast<LONG>(target_size_.width) &&
        damage_px.bottom >= static_cast<LONG>(target_size_.height);
    const bool full_present = force_full_present_ || targets_recreated_ ||
        !canvas_valid_ || damage_covers_all;

    const auto result = dc_->EndDraw();
    if (FAILED(result)) {
        if (canvas_mutex_held_) {
            canvas_mutex_->ReleaseSync(1);
            canvas_mutex_held_ = false;
        }
        if (result == D2DERR_RECREATE_TARGET) {
            DropDeviceState();
            return;  // next frame rebuilds device; this frame is dropped
        }
        ThrowIfFailed(result, "ID2D1DeviceContext::EndDraw");
    }
    canvas_valid_ = true;

    // Hand the finished frame to the present thread. GPU ordering is
    // completed by the keyed-mutex release; Submit only passes metadata.
    if (canvas_mutex_held_) {
        canvas_mutex_->ReleaseSync(1);
        canvas_mutex_held_ = false;
        // ReleaseSync only queues on the immediate context — without an
        // explicit flush the presenter waits out its AcquireSync timeout
        // and drops the frame (losing its damage to the screen).
        if (d3d_context_ != nullptr) {
            d3d_context_->Flush();
        }
    }
    if (presenter_ != nullptr && canvas_shared_handle_ != nullptr) {
        D2DPresenter::Frame job{};
        job.shared_handle = canvas_shared_handle_;
        job.generation = canvas_generation_;
        job.pixel_width = target_size_.width;
        job.pixel_height = target_size_.height;
        if (!full_present && !damage_empty) {
            job.dirty[job.dirty_count++] = damage_px;
        }
        // The HUD lives on the present thread (transient backbuffer
        // overlay — drawing it into the retained canvas would leave a
        // permanent ghost under damage culling).
        if (hud_enabled_ && FormatPerfHud(job.hud_text,
                                          sizeof(job.hud_text))) {
            const float hud_y = std::max(
                0.0f, static_cast<float>(target_size_.height) - 21.0f);
            job.hud_rect = RECT{6, static_cast<LONG>(hud_y),
                6 + 470, static_cast<LONG>(hud_y) + 17};
            job.has_hud = true;
        }
        presenter_->Submit(job);
    }
}

void Direct2DEngine::DropDeviceState() {
    // Transient GPU reset (TDR etc.): drop all GPU state; the next
    // BeginFrame recreates device and canvas lazily. Cached bitmaps are
    // device resources and die with the device.
    image_cache_.clear();
    frame_bitmap_.Reset();
    frame_bitmap_size_ = {0, 0};
    resource_cache_.clear();
    video_stages_.clear();
    blur_bitmap_.Reset();
    blur_bitmap_size_ = {0, 0};
    ReleaseTargets();
    d3d_context_.Reset();
    d3d_device_.Reset();
    d2d_device_.Reset();
    dc_.Reset();
    brush_.Reset();
}



void Direct2DEngine::PopClip() {
    RequireFrame();
    dc_->PopAxisAlignedClip();
}











void Direct2DEngine::RequireFrame() const {
    if (!frame_started_ || dc_ == nullptr) {
        throw std::logic_error("Direct2D drawing requires an active frame");
    }
}





D2D1_COLOR_F Direct2DEngine::ToColor(Theme::Color color) const {
    return D2D1::ColorF(
        std::clamp(color.r, 0.0f, 1.0f),
        std::clamp(color.g, 0.0f, 1.0f),
        std::clamp(color.b, 0.0f, 1.0f),
        std::clamp(color.a, 0.0f, 1.0f)
    );
}









void Direct2DEngine::PushLayer(float opacity,
                                 std::uint32_t blend_mode, float blur) {
    RequireFrame();
    // Blend modes beyond source-over need composition effects; blur
    // inside a layer needs an ID2D1Effect chain — both are accepted
    // and currently fall back to a plain opacity layer.
    (void)blend_mode;
    (void)blur;
    const D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(
        D2D1::InfiniteRect(), nullptr,
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::IdentityMatrix(),
        std::clamp(opacity, 0.0f, 1.0f), nullptr,
        D2D1_LAYER_OPTIONS_NONE);
    dc_->PushLayer(params, nullptr);
    ++layer_depth_;
}

void Direct2DEngine::PopLayer() {
    RequireFrame();
    if (layer_depth_ == 0) {
        return;
    }
    dc_->PopLayer();
    --layer_depth_;
}

void Direct2DEngine::SetTransform(float a, float b, float c, float d,
                                    float tx, float ty) {
    RequireFrame();
    dc_->SetTransform(D2D1::Matrix3x2F(a, b, c, d, tx, ty));
}

void Direct2DEngine::ResetTransform() {
    RequireFrame();
    dc_->SetTransform(D2D1::IdentityMatrix());
}

void Direct2DEngine::DrawBitmapRounded(ID2D1Bitmap* bitmap,
                                       Layout::Rect dst, float opacity,
                                       float corner_radius) {
    const auto bounds = ToRect(dst);
    const D2D1_RECT_F src = D2D1::RectF(
        0.0f, 0.0f,
        static_cast<float>(bitmap->GetPixelSize().width),
        static_cast<float>(bitmap->GetPixelSize().height));
    const float radius = std::clamp(
        corner_radius, 0.0f, std::min(dst.width, dst.height) / 2.0f);
    if (radius <= 0.0f) {
        dc_->DrawBitmap(
            bitmap, &bounds, std::clamp(opacity, 0.0f, 1.0f),
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
        return;
    }
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> mask;
    const auto rounded = D2D1::RoundedRect(bounds, radius, radius);
    if (FAILED(d2d_factory_->CreateRoundedRectangleGeometry(
            rounded, mask.GetAddressOf()))) {
        return;
    }
    const D2D1_LAYER_PARAMETERS params = D2D1::LayerParameters(
        D2D1::InfiniteRect(), mask.Get(),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
        D2D1::IdentityMatrix(), 1.0f, nullptr,
        D2D1_LAYER_OPTIONS_NONE);
    dc_->PushLayer(params, nullptr);
    dc_->DrawBitmap(
        bitmap, &bounds, std::clamp(opacity, 0.0f, 1.0f),
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &src);
    dc_->PopLayer();
}

bool Direct2DEngine::DrawResourcePixels(
    const void* bgra, std::uint32_t id, int width, int height,
    Layout::Rect dst, float opacity, float corner_radius) {
    RequireFrame();
    dst = NormalizeRect(dst);
    if (bgra == nullptr || width <= 0 || height <= 0 ||
        dst.width <= 0.0f || dst.height <= 0.0f ||
        !(opacity > 0.0f)) {
        return false;
    }
    auto& bitmap = resource_cache_[id];
    if (bitmap == nullptr) {
        if (resource_cache_.size() >= 256) {
            resource_cache_.clear();  // crude bound; host frees via ids
        }
        const HRESULT hr = dc_->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(width),
                        static_cast<UINT32>(height)),
            bgra, static_cast<UINT32>(width) * 4u,
            D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                  D2D1_ALPHA_MODE_PREMULTIPLIED),
                static_cast<float>(dpi_), static_cast<float>(dpi_)),
            bitmap.GetAddressOf());
        if (FAILED(hr) || bitmap == nullptr) {
            return false;
        }
    }
    DrawBitmapRounded(bitmap.Get(), dst, opacity, corner_radius);
    ++counters_.image_calls;
    return true;
}

bool Direct2DEngine::DrawVideoPixels(
    const void* bgra, std::uint32_t id, int width, int height,
    Layout::Rect dst, float opacity, float corner_radius) {
    RequireFrame();
    dst = NormalizeRect(dst);
    if (bgra == nullptr || width <= 0 || height <= 0 ||
        dst.width <= 0.0f || dst.height <= 0.0f ||
        !(opacity > 0.0f)) {
        return false;
    }
    auto& stage = video_stages_[id];
    if (stage.bitmap == nullptr ||
        stage.size.width != static_cast<UINT32>(width) ||
        stage.size.height != static_cast<UINT32>(height)) {
        stage.bitmap.Reset();
        const HRESULT hr = dc_->CreateBitmap(
            D2D1::SizeU(static_cast<UINT32>(width),
                        static_cast<UINT32>(height)),
            nullptr, 0,
            D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                  D2D1_ALPHA_MODE_PREMULTIPLIED),
                static_cast<float>(dpi_), static_cast<float>(dpi_)),
            stage.bitmap.GetAddressOf());
        if (FAILED(hr) || stage.bitmap == nullptr) {
            return false;
        }
        stage.size = D2D1::SizeU(static_cast<UINT32>(width),
                                 static_cast<uint32_t>(height));
    }
    if (FAILED(stage.bitmap->CopyFromMemory(
            nullptr, bgra, static_cast<UINT32>(width) * 4u))) {
        return false;
    }
    DrawBitmapRounded(stage.bitmap.Get(), dst, opacity, corner_radius);
    ++counters_.image_calls;
    return true;
}

void Direct2DEngine::FreeResource(std::uint32_t id) {
    resource_cache_.erase(id);
    video_stages_.erase(id);
}

Direct2DEngine::FrameCounters Direct2DEngine::TakeFrameCounters() {
    const FrameCounters out = counters_;
    counters_ = {};
    return out;
}

void Direct2DEngine::SetPerfHud(const PerfHudInfo* info) {
    hud_enabled_ = info != nullptr;
    if (info != nullptr) {
        hud_ = *info;
    }
}

bool Direct2DEngine::FormatPerfHud(char* out, std::size_t cap) const {
    const int len = std::snprintf(
        out, cap,
        " %.1fms avg%.1f | dmg %.0f%% | draw %u txt %u img %u | wdg %u/%u",
        hud_.frame_ms, hud_.avg_frame_ms,
        static_cast<double>(hud_.damage_pct), hud_.draw_calls,
        hud_.text_calls, hud_.image_calls, hud_.widgets_painted,
        hud_.widgets_culled);
    return len > 0 && static_cast<std::size_t>(len) < cap;
}

#define D2D_CLASS Direct2DEngine
#include "ui/rendering/windows/direct2d_primitives.inc"
#undef D2D_CLASS

} // namespace XER::UI::Rendering::Windows
