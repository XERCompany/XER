#pragma once

// Camera capture through Windows Media Foundation or Linux V4L2.
// External decoders and mobile camera APIs can supply frames to ProcessFrame.

#include "mve_image.h"

#include <memory>
#include <string>
#include <vector>

namespace XER::MVE {

struct CameraDeviceInfo {
    std::string name;
    std::string symbolic_link;  // MF device id or Linux /dev/videoN path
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

    // Use CameraDeviceInfo::index from EnumerateCameras. On Linux this is
    // the device suffix N in /dev/videoN, which can be non-contiguous.
    bool Open(int device_index, int preferred_width = 1280, int preferred_height = 720,
              std::string* error_out = nullptr);
    void Close();
    bool IsOpen() const;

    // Grab the latest frame. Returns false when no new frame is available
    // yet or the stream ended. Linux uses non-blocking dequeue.
    bool GrabFrame(RgbaImage& out, std::string* error_out = nullptr);

    int Width() const;
    int Height() const;
    std::string DeviceName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::MVE
