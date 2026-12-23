// cef_media.h — media component of the XBrowser library: video-frame
// code detection.
//
// VideoScanner implements the browser's "find codes in playing video"
// feature: frames captured from the page (any source — the render-process
// xer-bridge canvas pipeline, OSR paint callbacks, or test fixtures) are
// pushed in as BGRA, converted to grayscale, and scanned with the MVE
// machine-vision API: multi-QR (DecodeQrMulti) plus 1D barcodes
// (DecodeBarcode — EAN-13/UPC-A/EAN-8/Code128/Code39/ITF-14). Results are
// reported once per distinct payload with frame-accurate corners for
// overlay rendering.
//
// The feature is user-toggleable: SetEnabled(false) short-circuits the
// scan pump entirely — frames are dropped, no CPU is burned, matching the
// browser-settings checkbox contract. Dedup state persists across toggles
// so re-enabling does not re-report codes already announced.
//
// Threading: PushFrame is serialized by the caller (CEF UI thread or the
// bridge marshaler). Callbacks fire synchronously inside PushFrame.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace XER::Cef {

struct ScannedCode {
    std::string text;        // decoded payload — the scan-to-text contract
    std::string format;      // "QR" | "EAN-13" | "UPC-A" | "Code 128" | ...
    float corners[4][2]{};   // image-space outline for overlay rendering
    int frame_index = 0;     // monotonically increasing pushed-frame number
};

class VideoScanner final {
public:
    // on_code fires once per distinct payload (re-armed only after the
    // payload disappears for kRearmFrames consecutive frames, so a code
    // lingering in the video is announced exactly once).
    explicit VideoScanner(std::function<void(const ScannedCode&)> on_code = {});

    void SetEnabled(bool enabled) { enabled_ = enabled; }
    bool Enabled() const { return enabled_; }

    // One video frame, BGRA premultiplied as delivered by CEF/canvas —
    // stride width*4. Frames arriving while disabled are dropped (counted).
    void PushFrame(const uint8_t* bgra, int width, int height);

    // Same frame in RGBA byte order — what HTML canvas getImageData()
    // produces inside the renderer. The luma pass reads the correct
    // channels; scanning is identical otherwise.
    void PushFrameRGBA(const uint8_t* rgba, int width, int height);

    // Everything currently visible — for "copy link" UX without waiting
    // for a fresh detection edge.
    std::vector<ScannedCode> Visible() const;

    int FramesScanned() const { return frames_scanned_; }
    int FramesDropped() const { return frames_dropped_; }

    static constexpr int kRearmFrames = 30;  // ~1s of video at 30fps

private:
    void ScanFrame(const uint8_t* px, int width, int height, bool rgba_order);
    std::function<void(const ScannedCode&)> on_code_;
    bool enabled_ = true;
    int frames_scanned_ = 0;
    int frames_dropped_ = 0;
    int frame_index_ = 0;
    // payload -> frames since last seen (re-arm countdown)
    std::unordered_map<std::string, int> active_;
    std::vector<ScannedCode> visible_;
};

}  // namespace XER::Cef
