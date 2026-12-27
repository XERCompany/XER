#include "hdr_manager.h"
#include <stdexcept>
#include <vector>
#include <dxgi1_6.h>
#include <wrl/client.h>
#pragma comment(lib, "dxgi.lib")

// Windows HDR API (Windows 10 1803+)
// Requires linking with dxgi.lib

namespace XER::UI::ColorSpace {

// Private implementation
class HDRManager::Impl {
public:
    Impl() = default;

    bool Initialize() {
        RefreshDisplay(nullptr);
        return metadata_.support != HdrSupport::Unknown;
    }

    HdrSupport RefreshDisplay(HWND hwnd) {
        metadata_ = {};
        hdr_enabled_ = hdr_capable_ = false;
        HMONITOR monitor = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONULL)
                                : MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!monitor || !GetMonitorInfoW(monitor, &info)) return metadata_.support;
        using Microsoft::WRL::ComPtr;
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return metadata_.support;
        for (UINT i = 0; ; ++i) {
            ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(i, &adapter))) break;
            for (UINT j = 0; ; ++j) {
                ComPtr<IDXGIOutput> output;
                if (FAILED(adapter->EnumOutputs(j, &output))) break;
                ComPtr<IDXGIOutput6> display;
                DXGI_OUTPUT_DESC1 desc{};
                if (FAILED(output.As(&display)) || FAILED(display->GetDesc1(&desc)) ||
                    desc.Monitor != monitor) continue;
                metadata_.max_luminance = desc.MaxLuminance;
                metadata_.min_luminance = desc.MinLuminance;
                metadata_.max_frame_average = desc.MaxFullFrameLuminance;
                if (desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) {
                    hdr_capable_ = metadata_.supports_hdr = true;
                    return metadata_.support = HdrSupport::Supported;
                }
            }
        }
        // SDR alone cannot distinguish disabled HDR from unavailable HDR.
        UINT32 n = 0, m = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &n, &m) != ERROR_SUCCESS)
            return metadata_.support;
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(n);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(m);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &n, paths.data(), &m,
                               modes.data(), nullptr) != ERROR_SUCCESS) return metadata_.support;
        for (UINT32 i = 0; i < n; ++i) {
            const auto& path = paths[i];
            DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
            source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source),
                             path.sourceInfo.adapterId, path.sourceInfo.id};
            if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS ||
                wcscmp(source.viewGdiDeviceName, info.szDevice)) continue;
            DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
            color.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof(color),
                            path.targetInfo.adapterId, path.targetInfo.id};
            if (DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS &&
                !color.advancedColorSupported) return metadata_.support = HdrSupport::Unsupported;
        }
        return metadata_.support;
    }

    bool IsHDRCapable() const {
        return hdr_capable_;
    }

    bool IsHDREnabled() const {
        return hdr_enabled_;
    }

    HDRMetadata GetHDRMetadata() const {
        return metadata_;
    }

    ColorSpace GetPreferredColorSpace() const {
        if (hdr_enabled_ && hdr_capable_) {
            return ColorSpace::Rec2100_PQ;  // Default to PQ for HDR
        }
        return ColorSpace::sRGB;
    }

    bool EnableHDR(HWND hwnd) {
        if (!hwnd || RefreshDisplay(hwnd) != HdrSupport::Supported) {
            return false;
        }

        // Enable HDR for the window using Windows HDR API
        // This would call:
        // - IDXGIOutput::SetHDRMetadata
        // - Set window composition mode

        // Simplified implementation
        hdr_enabled_ = true;
        return true;
    }

    bool DisableHDR(HWND hwnd) {
        if (!hwnd) {
            return false;
        }

        // Disable HDR for the window
        hdr_enabled_ = false;
        return true;
    }

    void SetHDRParameters(
        float max_luminance,
        float min_luminance,
        float max_frame_average
    ) {
        metadata_.max_luminance = max_luminance;
        metadata_.min_luminance = min_luminance;
        metadata_.max_frame_average = max_frame_average;
    }

private:
    bool hdr_capable_ = false;
    bool hdr_enabled_ = false;
    HDRMetadata metadata_;
};

// HDRManager implementation
HDRManager::HDRManager() : impl_(std::make_unique<Impl>()) {}

HDRManager::~HDRManager() = default;

HDRManager& HDRManager::Instance() {
    static HDRManager instance;
    return instance;
}

bool HDRManager::Initialize() {
    return impl_->Initialize();
}

HdrSupport HDRManager::RefreshDisplay(HWND hwnd) {
    return impl_->RefreshDisplay(hwnd);
}

bool HDRManager::IsHDRCapable() const {
    return impl_->IsHDRCapable();
}

bool HDRManager::IsHDREnabled() const {
    return impl_->IsHDREnabled();
}

HDRMetadata HDRManager::GetHDRMetadata() const {
    return impl_->GetHDRMetadata();
}

ColorSpace HDRManager::GetPreferredColorSpace() const {
    return impl_->GetPreferredColorSpace();
}

bool HDRManager::EnableHDR(HWND hwnd) {
    return impl_->EnableHDR(hwnd);
}

bool HDRManager::DisableHDR(HWND hwnd) {
    return impl_->DisableHDR(hwnd);
}

void HDRManager::SetHDRParameters(
    float max_luminance,
    float min_luminance,
    float max_frame_average
) {
    impl_->SetHDRParameters(max_luminance, min_luminance, max_frame_average);
}

} // namespace XER::UI::ColorSpace
