#pragma once

// Artistic QR rendering for MVE — the "искусство" layer over EncodeQr.
// Styles mirror the popular artistic-QR aesthetics while keeping the symbol
// decodable: modules render as dots/rounded squares/circles rather than
// blocks, finder patterns as ringed circles, optional center logo (covered
// area survives through error correction — use H), color or gradient fills,
// optional background image tinting where dark modules sample darker.
//
// Every style keeps the structural guarantee verified in tests: the
// rendered image must still decode with DecodeQr.

#include "mve_image.h"

#include <cstdint>
#include <string>
#include <vector>

namespace XER::MVE {

enum class QrArtStyle {
    kSquare,        // classic blocks (baseline)
    kDots,          // circular modules at ~70% size
    kRounded,       // rounded squares
    kLiquid,        // large overlapping circles (~95%) — organic blobs
    kRingsOnly,     // modules as small rings
};

struct QrArtOptions {
    QrArtStyle style = QrArtStyle::kDots;
    int scale = 16;             // pixels per module
    int quiet_modules = 4;
    // Foreground color (dark modules) and background.
    uint8_t fg_r = 20, fg_g = 20, fg_b = 20;
    uint8_t bg_r = 255, bg_g = 255, bg_b = 255;
    // Vertical gradient for the foreground (top -> bottom); disabled when
    // gradient equals fg.
    uint8_t grad_r = 0, grad_g = 0, grad_b = 0;
    bool use_gradient = false;
    // Center logo: RGBA image alpha-blended over the rendered symbol,
    // scaled to cover ~22% of the symbol width (within H-level correction
    // budget). A white rounded backing plate is drawn first.
    const RgbaImage* logo = nullptr;
    float logo_fraction = 0.22f;
    // Circular finder rings instead of square finders (the Instagram-art
    // look). Data modules still follow `style`.
    bool circular_finders = true;
    // Artwork backdrop (the gold-luxury / illustrated-QR look): the image
    // is scaled behind the symbol; light modules render as the backdrop
    // brightened toward bg color (keeping decode contrast) and dark
    // modules draw in fg over it. Null keeps the flat background.
    const RgbaImage* backdrop = nullptr;
    // How strongly light modules blend toward bg (0 = raw backdrop,
    // 1 = flat bg). 0.5-0.7 keeps both art visibility and scan margin.
    float backdrop_lighten = 0.6f;
};

// Render modules artistically into an RGBA image.
RgbaImage RenderQrArt(const std::vector<uint8_t>& modules, int dimension,
                      const QrArtOptions& options);

// One-shot: encode text and render with the given style. Uses ec_level H by
// default when a logo is present (the covered center must be correctable).
RgbaImage EncodeQrArt(const std::string& text, const QrArtOptions& options,
                      std::string* error_out = nullptr);

}  // namespace XER::MVE
