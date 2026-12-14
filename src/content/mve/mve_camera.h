#pragma once

// Camera capture for MVE (Windows Media Foundation).
//
// Enumerates webcams/photocameras and captures frames as RGBA images for the
// analysis pipelines. Face/document tracking is only active while a camera
// is connected and streaming — per the MVE design, photo analysis is a
// one-shot operation, live tracking requires the live source.

#include "mve_image.h"

#include <memory>
#include <string>
#include <vector>

namespace XER::MVE {

struct CameraDeviceInfo {
    std::string name;
    std::string symbolic_link;  // MF device id
    int index = 0;
};

// Enumerate video capture devices. Empty when none connected.
std::vector<CameraDeviceInfo> EnumerateCameras();

class CameraCapture {
public:
    CameraCapture();
    ~CameraCapture();
    CameraCapture(const CameraCapture&) = delete;
    CameraCapture& operator=(const CameraCapture&) = delete;

    // Open a device by index (into EnumerateCameras) with preferred resolution.
    bool Open(int device_index, int preferred_width = 1280, int preferred_height = 720,
              std::string* error_out = nullptr);
    void Close();
    bool IsOpen() const;

    // Grab the latest frame. Returns false when no new frame is available
    // yet (non-blocking) or the stream ended.
    bool GrabFrame(RgbaImage& out, std::string* error_out = nullptr);

    int Width() const;
    int Height() const;
    std::string DeviceName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::MVE
