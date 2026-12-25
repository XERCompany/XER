#include "cef_media.h"

#include "../content/mve/mve_barcode.h"
#include "../content/mve/mve_image.h"
#include "../content/mve/mve_qr.h"
#include "../content/mve/mve_datamatrix.h"

namespace XER::Cef {

VideoScanner::VideoScanner(std::function<void(const ScannedCode&)> on_code)
    : on_code_(std::move(on_code)) {}

void VideoScanner::PushFrame(const uint8_t* bgra, int width, int height) {
    ScanFrame(bgra, width, height, false);
}

void VideoScanner::PushFrameRGBA(const uint8_t* rgba, int width, int height) {
    ScanFrame(rgba, width, height, true);
}

void VideoScanner::ScanFrame(const uint8_t* frame, int width, int height,
                             bool rgba_order) {
    ++frame_index_;
    if (!enabled_ || !frame || width < 8 || height < 8) {
        ++frames_dropped_;
        return;
    }
    ++frames_scanned_;

    // BT.601 luma straight from the packed pixel — one pass, no
    // intermediate image. Byte order picks which channel sits where.
    XER::MVE::GrayImage gray(width, height);
    const size_t px = static_cast<size_t>(width) * height;
    const int ro = rgba_order ? 0 : 2;   // red channel offset
    const int bo = rgba_order ? 2 : 0;   // blue channel offset
    for (size_t i = 0; i < px; ++i) {
        const uint8_t r = frame[i * 4 + ro];
        const uint8_t g = frame[i * 4 + 1];
        const uint8_t b = frame[i * 4 + bo];
        gray.pixels[i] = static_cast<uint8_t>((77 * r + 150 * g + 29 * b) >> 8);
    }

    std::vector<ScannedCode> now;
    for (const auto& qr : XER::MVE::DecodeQrMulti(gray)) {
        if (!qr.valid || qr.text.empty()) continue;
        ScannedCode code;
        code.text = qr.text;
        code.format = "QR";
        for (int c = 0; c < 4; ++c) {
            code.corners[c][0] = qr.corners[c][0];
            code.corners[c][1] = qr.corners[c][1];
        }
        code.frame_index = frame_index_;
        now.push_back(std::move(code));
    }
    const auto bar = XER::MVE::DecodeBarcode(gray);
    if (bar.valid && !bar.text.empty()) {
        ScannedCode code;
        code.text = bar.text;
        code.format = bar.symbology;
        const float cx = bar.center_x, cy = bar.center_y, hw = bar.half_width;
        if (bar.vertical) {
            code.corners[0][0] = cx - 6; code.corners[0][1] = cy - hw;
            code.corners[1][0] = cx + 6; code.corners[1][1] = cy - hw;
            code.corners[2][0] = cx + 6; code.corners[2][1] = cy + hw;
            code.corners[3][0] = cx - 6; code.corners[3][1] = cy + hw;
        } else {
            code.corners[0][0] = cx - hw; code.corners[0][1] = cy - 6;
            code.corners[1][0] = cx + hw; code.corners[1][1] = cy - 6;
            code.corners[2][0] = cx + hw; code.corners[2][1] = cy + 6;
            code.corners[3][0] = cx - hw; code.corners[3][1] = cy + 6;
        }
        code.frame_index = frame_index_;
        now.push_back(std::move(code));
    }
    const auto dm = XER::MVE::DecodeDataMatrix(gray);
    if (dm.valid && !dm.text.empty()) {
        ScannedCode code;
        code.text = dm.text;
        code.format = "DataMatrix";
        for (int c = 0; c < 4; ++c) {
            code.corners[c][0] = dm.corners[c][0];
            code.corners[c][1] = dm.corners[c][1];
        }
        code.frame_index = frame_index_;
        now.push_back(std::move(code));
    }

    // Re-arm countdown: payloads unseen for kRearmFrames frames may be
    // announced again; everything still visible resets its countdown.
    for (auto it = active_.begin(); it != active_.end();) {
        if (++it->second > kRearmFrames) it = active_.erase(it);
        else ++it;
    }
    for (const auto& code : now) {
        const auto [it, fresh] = active_.emplace(code.text, 0);
        it->second = 0;
        if (fresh && on_code_) on_code_(code);
    }
    visible_ = std::move(now);
}

std::vector<ScannedCode> VideoScanner::Visible() const { return visible_; }

}  // namespace XER::Cef
