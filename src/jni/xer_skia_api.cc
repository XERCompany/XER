#include "wrapper/skia/skia_engine_bridge.h"
#include <cstdint>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

std::vector<std::uint8_t> PixelsToBytes(const std::vector<uint32_t>& pixels) {
    std::vector<std::uint8_t> out(pixels.size() * 4);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>(pixels[i] & 0xff);
        out[i * 4 + 1] = static_cast<std::uint8_t>((pixels[i] >> 8) & 0xff);
        out[i * 4 + 2] = static_cast<std::uint8_t>((pixels[i] >> 16) & 0xff);
        out[i * 4 + 3] = static_cast<std::uint8_t>((pixels[i] >> 24) & 0xff);
    }
    return out;
}

bool PixelsFromJson(const Json& in, std::vector<uint32_t>* pixels, int* width, int* height, std::string* error) {
    std::vector<std::uint8_t> bytes;
    if (!DecodeBase64Bytes(in, "pixelsBase64", &bytes, error)) return false;
    if (bytes.size() % 4 != 0) {
        *error = "pixelsBase64 length is not divisible by 4";
        return false;
    }
    *width = static_cast<int>(NumberAt(in, "width"));
    *height = static_cast<int>(NumberAt(in, "height"));
    if (*width <= 0 || *height <= 0 || static_cast<std::size_t>(*width) * static_cast<std::size_t>(*height) * 4 != bytes.size()) {
        *error = "width/height do not match pixelsBase64 length";
        return false;
    }
    pixels->resize(bytes.size() / 4);
    for (std::size_t i = 0; i < pixels->size(); ++i) {
        (*pixels)[i] = static_cast<uint32_t>(bytes[i * 4]) |
                       (static_cast<uint32_t>(bytes[i * 4 + 1]) << 8) |
                       (static_cast<uint32_t>(bytes[i * 4 + 2]) << 16) |
                       (static_cast<uint32_t>(bytes[i * 4 + 3]) << 24);
    }
    return true;
}

Json PixelsResultJson(const std::vector<uint32_t>& pixels, int width, int height) {
    Json out = Json::MakeObject();
    out["width"] = width;
    out["height"] = height;
    out["pixelsBase64"] = BytesToBase64(PixelsToBytes(pixels));
    return out;
}

uint32_t ColorFromJson(const Json& in, const std::string& key, uint32_t fallback = 0) {
    const std::string value = StringAt(in, key);
    uint32_t color = fallback;
    if (!value.empty() && XER::Bridge::Skia::ParseColorHex(value, &color)) return color;
    return static_cast<uint32_t>(NumberAt(in, key, fallback));
}

Json InvokeSkia(const std::string& op, const Json& in) {
    namespace SK = XER::Bridge::Skia;
    std::string error;
    if (op == "summary") return Success(SK::Summary());
    if (op == "version") return Success(SK::Version());
    if (op == "available") return Success(SK::IsAvailable());
    if (op == "capabilities") {
        Json out = Json::MakeObject();
        out["available"] = SK::IsAvailable();
        out["nativeIncludes"] = SK::HasNativeIncludes();
        out["nativeRaster"] = SK::HasNativeRaster();
        out["functions"] = StringsToJson(SK::ExportedFunctionNames());
        return Success(out);
    }
    if (op == "parseColor") {
        uint32_t color = 0;
        if (!SK::ParseColorHex(StringAt(in, "color"), &color)) return Failure("invalid color hex");
        return Success(static_cast<uint64_t>(color));
    }
    if (op == "colorToHex") {
        return Success(SK::ColorToHex(ColorFromJson(in, "color"), BoolAt(in, "includeAlpha", true)));
    }
    if (op == "decodeFile") {
        std::string bytes;
        if (!ReadFileBytes(StringAt(in, "path"), &bytes, &error)) return Failure(error);
        int width = 0;
        int height = 0;
        std::vector<uint32_t> pixels;
        std::vector<std::uint8_t> input(bytes.begin(), bytes.end());
        if (!SK::DecodeImage(input, &width, &height, &pixels)) return Failure("Skia image decode failed");
        return Success(PixelsResultJson(pixels, width, height));
    }
    if (op == "encodePngFile" || op == "encodeJpegFile") {
        int width = 0;
        int height = 0;
        std::vector<uint32_t> pixels;
        if (!PixelsFromJson(in, &pixels, &width, &height, &error)) return Failure(error);
        std::vector<std::uint8_t> encoded;
        const bool ok = op == "encodePngFile"
            ? SK::EncodeImagePNG(pixels, width, height, &encoded)
            : SK::EncodeImageJPEG(pixels, width, height, static_cast<int>(NumberAt(in, "quality", 90)), &encoded);
        if (!ok) return Failure("Skia image encode failed");
        if (!WriteFileBytes(StringAt(in, "outputPath"), std::string(reinterpret_cast<const char*>(encoded.data()), encoded.size()), false, &error)) return Failure(error);
        return Success(true);
    }

    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;
    if (!PixelsFromJson(in, &pixels, &width, &height, &error)) return Failure(error);
    std::vector<uint32_t> out;
    bool ok = false;
    int out_width = width;
    int out_height = height;
    if (op == "scale") {
        out_width = static_cast<int>(NumberAt(in, "newWidth"));
        out_height = static_cast<int>(NumberAt(in, "newHeight"));
        ok = SK::ImageScale(pixels, width, height, out_width, out_height, &out, !BoolAt(in, "nearest"));
    } else if (op == "crop") {
        out_width = static_cast<int>(NumberAt(in, "cropWidth"));
        out_height = static_cast<int>(NumberAt(in, "cropHeight"));
        ok = SK::ImageCrop(pixels, width, height,
            static_cast<int>(NumberAt(in, "x")), static_cast<int>(NumberAt(in, "y")), out_width, out_height, &out);
    } else if (op == "flipHorizontal") {
        ok = SK::ImageFlipH(pixels, width, height, &out);
    } else if (op == "flipVertical") {
        ok = SK::ImageFlipV(pixels, width, height, &out);
    } else if (op == "rotate") {
        ok = SK::ImageRotate(pixels, width, height, NumberAt(in, "degrees"), ColorFromJson(in, "background"), &out, &out_width, &out_height);
    } else if (op == "composite") {
        int src_width = 0;
        int src_height = 0;
        std::vector<uint32_t> src;
        if (!PixelsFromJson(in["source"], &src, &src_width, &src_height, &error)) return Failure(error);
        out = pixels;
        ok = SK::ImageComposite(&out, width, height, src, src_width, src_height,
            static_cast<int>(NumberAt(in, "dx")), static_cast<int>(NumberAt(in, "dy")),
            StringAt(in, "blendMode", "srcOver"), static_cast<float>(NumberAt(in, "alpha", 1.0)));
    } else if (op == "adjustBrightnessContrast") {
        out = pixels;
        ok = SK::AdjustBrightnessContrast(&out, width, height,
            static_cast<int>(NumberAt(in, "brightness")), static_cast<int>(NumberAt(in, "contrast")));
    } else if (op == "adjustHsl") {
        out = pixels;
        ok = SK::AdjustHSL(&out, width, height, NumberAt(in, "hue"), NumberAt(in, "saturation"), NumberAt(in, "lightness"));
    } else if (op == "adjustExposure") {
        out = pixels;
        ok = SK::AdjustExposure(&out, width, height, NumberAt(in, "exposure"), NumberAt(in, "gamma", 1.0));
    } else {
        return Failure("unknown skia operation: " + op);
    }
    if (!ok) return Failure("Skia operation failed: " + op);
    return Success(PixelsResultJson(out, out_width, out_height));
}

}  // namespace XER::Jni
