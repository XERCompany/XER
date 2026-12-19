#include "config.h"

#include "content/mve/mve_image.h"
#include "content/mve/mve_qr.h"
#include "content/mve/mve_qr_encode.h"
#include "content/mve/mve_qr_art.h"
#include "image/core/image_buffer.h"
#include "image/core/pixel_format.h"
#include "image/io/image_loader.h"
#include "image/io/image_saver.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <cctype>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {
namespace {

bool ImageToMveRgba(const image::ImageBuffer& source, XER::MVE::RgbaImage* output, std::string* error) {
    if (!source.IsValid() || output == nullptr) {
        if (error != nullptr) *error = "invalid decoded image";
        return false;
    }
    const int width = source.Width();
    const int height = source.Height();
    XER::MVE::RgbaImage rgba(width, height);
    const size_t pixels = static_cast<size_t>(width) * height;
    const uint8_t* data = source.Data();
    const size_t size = source.DataSize();

    switch (source.Format()) {
        case image::PixelFormat::RGBA8:
            if (size < pixels * 4) break;
            std::memcpy(rgba.pixels.data(), data, pixels * 4);
            *output = std::move(rgba);
            return true;
        case image::PixelFormat::BGRA8:
            if (size < pixels * 4) break;
            for (size_t i = 0; i < pixels; ++i) {
                rgba.pixels[i * 4 + 0] = data[i * 4 + 2];
                rgba.pixels[i * 4 + 1] = data[i * 4 + 1];
                rgba.pixels[i * 4 + 2] = data[i * 4 + 0];
                rgba.pixels[i * 4 + 3] = data[i * 4 + 3];
            }
            *output = std::move(rgba);
            return true;
        case image::PixelFormat::RGB8:
            if (size < pixels * 3) break;
            for (size_t i = 0; i < pixels; ++i) {
                rgba.pixels[i * 4 + 0] = data[i * 3 + 0];
                rgba.pixels[i * 4 + 1] = data[i * 3 + 1];
                rgba.pixels[i * 4 + 2] = data[i * 3 + 2];
                rgba.pixels[i * 4 + 3] = 255;
            }
            *output = std::move(rgba);
            return true;
        case image::PixelFormat::BGR8:
            if (size < pixels * 3) break;
            for (size_t i = 0; i < pixels; ++i) {
                rgba.pixels[i * 4 + 0] = data[i * 3 + 2];
                rgba.pixels[i * 4 + 1] = data[i * 3 + 1];
                rgba.pixels[i * 4 + 2] = data[i * 3 + 0];
                rgba.pixels[i * 4 + 3] = 255;
            }
            *output = std::move(rgba);
            return true;
        case image::PixelFormat::Gray8:
            if (size < pixels) break;
            for (size_t i = 0; i < pixels; ++i) {
                rgba.pixels[i * 4 + 0] = data[i];
                rgba.pixels[i * 4 + 1] = data[i];
                rgba.pixels[i * 4 + 2] = data[i];
                rgba.pixels[i * 4 + 3] = 255;
            }
            *output = std::move(rgba);
            return true;
        default:
            break;
    }
    if (error != nullptr) {
        *error = "unsupported image pixel format for MVE: " + image::PixelFormatName(source.Format());
    }
    return false;
}

struct RgbaColor {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

RgbaColor ParseRgbaColor(std::string value, RgbaColor fallback) {
    if (!value.empty() && value[0] == '#') value.erase(0, 1);
    if (value.size() != 6 && value.size() != 8) return fallback;
    try {
        const unsigned long packed = std::stoul(value, nullptr, 16);
        RgbaColor out;
        if (value.size() == 8) {
            out.a = static_cast<uint8_t>((packed >> 24) & 0xff);
            out.r = static_cast<uint8_t>((packed >> 16) & 0xff);
            out.g = static_cast<uint8_t>((packed >> 8) & 0xff);
            out.b = static_cast<uint8_t>(packed & 0xff);
        } else {
            out.a = 255;
            out.r = static_cast<uint8_t>((packed >> 16) & 0xff);
            out.g = static_cast<uint8_t>((packed >> 8) & 0xff);
            out.b = static_cast<uint8_t>(packed & 0xff);
        }
        return out;
    } catch (...) {
        return fallback;
    }
}

image::ImageBuffer GrayToImageBuffer(const XER::MVE::GrayImage& gray,
                                     RgbaColor foreground = {},
                                     RgbaColor background = {255, 255, 255, 255}) {
    image::ImageBuffer out(gray.width, gray.height, image::PixelFormat::RGBA8);
    for (size_t i = 0; i < static_cast<size_t>(gray.width) * gray.height; ++i) {
        const int brightness = gray.pixels[i];
        const int inverse = 255 - brightness;
        out.Data()[i * 4 + 0] = static_cast<uint8_t>((foreground.r * inverse + background.r * brightness) / 255);
        out.Data()[i * 4 + 1] = static_cast<uint8_t>((foreground.g * inverse + background.g * brightness) / 255);
        out.Data()[i * 4 + 2] = static_cast<uint8_t>((foreground.b * inverse + background.b * brightness) / 255);
        out.Data()[i * 4 + 3] = static_cast<uint8_t>((foreground.a * inverse + background.a * brightness) / 255);
    }
    return out;
}

image::ImageBuffer MveRgbaToImageBuffer(const XER::MVE::RgbaImage& rgba) {
    image::ImageBuffer out(rgba.width, rgba.height, image::PixelFormat::RGBA8);
    const size_t bytes = static_cast<size_t>(rgba.width) * rgba.height * 4;
    if (out.DataSize() >= bytes) std::memcpy(out.Data(), rgba.pixels.data(), bytes);
    return out;
}

bool LoadMveImage(const std::string& path, XER::MVE::RgbaImage* output, std::string* error) {
    if (path.empty()) return true;
    image::ImageLoader loader;
    std::shared_ptr<image::ImageBuffer> decoded = loader.Load(path);
    if (!decoded || !decoded->IsValid()) {
        if (error != nullptr) *error = "image decode failed: " + path;
        return false;
    }
    return ImageToMveRgba(*decoded, output, error);
}

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

Json QrResultJson(const XER::MVE::QrResult& result) {
    Json out = Json::MakeObject();
    out["valid"] = result.valid;
    out["text"] = result.text;
    out["ecLevel"] = result.ec_level;
    out["version"] = result.version;
    out["error"] = result.error;
    Json corners = Json::MakeArray();
    for (const auto& corner : result.corners) {
        Json point = Json::MakeArray();
        point.Push(corner[0]);
        point.Push(corner[1]);
        corners.Push(std::move(point));
    }
    out["corners"] = corners;
    return out;
}

Json DecodeQrGray(const XER::MVE::GrayImage& gray) {
    if (!gray.Valid()) return Failure("invalid grayscale frame");
    XER::MVE::QrResult result = XER::MVE::DecodeQr(gray);
    if (!result.valid) {
        XER::MVE::GrayImage inverted(gray.width, gray.height);
        for (size_t i = 0; i < gray.pixels.size() && i < inverted.pixels.size(); ++i) {
            inverted.pixels[i] = static_cast<uint8_t>(255 - gray.pixels[i]);
        }
        const XER::MVE::QrResult inverted_result = XER::MVE::DecodeQr(inverted);
        if (inverted_result.valid) result = inverted_result;
    }
    return Success(QrResultJson(result));
}

Json DecodeQrImageBuffer(const image::ImageBuffer& image) {
    std::string error;
    XER::MVE::RgbaImage rgba;
    if (!ImageToMveRgba(image, &rgba, &error)) return Failure(error);
    return DecodeQrGray(XER::MVE::RgbaToGray(rgba));
}

}  // namespace

Json InvokeMve(const std::string& op, const Json& in) {
    if (op == "capabilities" || op == "available") {
        Json result = Json::MakeObject();
        result["available"] = true;
        result["qrEncode"] = true;
        result["qrDecode"] = true;
        result["photoImages"] = true;
        result["qrArt"] = true;
        result["qrStyles"] = "square,dots,rounded,liquid,rings";
        result["qrLogo"] = true;
        result["qrBackdrop"] = true;
        result["qrGradient"] = true;
#if XER_PLATFORM_WINDOWS
        result["nativeCamera"] = true;
#else
        result["nativeCamera"] = false;
#endif
        result["androidCamera"] = XER_PLATFORM_ANDROID != 0;
        result["engine"] = "XER MVE";
        return Success(result);
    }

    if (op == "qrEncode") {
        const std::string text = StringAt(in, "text");
        if (text.empty()) return Failure("qrEncode requires text");
        XER::MVE::QrEncodeOptions options;
        const std::string ec_text = StringAt(in, "ecLevel");
        if (!ec_text.empty()) {
            if (ec_text == "L") options.ec_level = 0;
            else if (ec_text == "Q") options.ec_level = 2;
            else if (ec_text == "H") options.ec_level = 3;
            else options.ec_level = 1;
        } else {
            options.ec_level = std::clamp(static_cast<int>(NumberAt(in, "ecLevel", 1.0)), 0, 3);
        }
        options.version = std::clamp(static_cast<int>(NumberAt(in, "version", 0.0)), 0, 40);

        std::vector<uint8_t> modules;
        int dimension = 0;
        std::string error;
        if (!XER::MVE::EncodeQr(text, options, &modules, &dimension, &error)) {
            return Failure(error.empty() ? "QR encode failed" : error);
        }
        const int scale = std::clamp(static_cast<int>(NumberAt(in, "scale", 8.0)), 1, 32);
        const int quiet = std::clamp(static_cast<int>(NumberAt(in, "quiet", 4.0)), 0, 16);
        RgbaColor foreground = ParseRgbaColor(StringAt(in, "foreground"), RgbaColor{0, 0, 0, 255});
        RgbaColor background = ParseRgbaColor(StringAt(in, "background"), RgbaColor{255, 255, 255, 255});
        if (BoolAt(in, "invert", false)) std::swap(foreground, background);

        const std::string output_path = StringAt(in, "outputPath");
        const std::string style = Lower(StringAt(in, "style"));
        const bool has_art = in.Has("style") || in.Has("circularFinders") || in.Has("gradient")
                || in.Has("logoPath") || in.Has("backdropPath") || in.Has("useGradient")
                || in.Has("backdropLighten") || in.Has("logoFraction");
        int width = 0;
        int height = 0;

        if (!output_path.empty()) {
            image::ImageBuffer output;
            if (has_art) {
                XER::MVE::QrArtOptions art;
                art.scale = scale;
                art.quiet_modules = quiet;
                art.fg_r = foreground.r;
                art.fg_g = foreground.g;
                art.fg_b = foreground.b;
                art.bg_r = background.r;
                art.bg_g = background.g;
                art.bg_b = background.b;
                art.use_gradient = BoolAt(in, "useGradient", false);
                const RgbaColor gradient = ParseRgbaColor(StringAt(in, "gradient"), foreground);
                art.grad_r = gradient.r;
                art.grad_g = gradient.g;
                art.grad_b = gradient.b;
                art.circular_finders = BoolAt(in, "circularFinders", true);
                art.logo_fraction = static_cast<float>(std::clamp(NumberAt(in, "logoFraction", 0.22), 0.08, 0.35));
                art.backdrop_lighten = static_cast<float>(std::clamp(NumberAt(in, "backdropLighten", 0.6), 0.0, 1.0));
                if (style == "square" || style == "classic") art.style = XER::MVE::QrArtStyle::kSquare;
                else if (style == "rounded") art.style = XER::MVE::QrArtStyle::kRounded;
                else if (style == "liquid") art.style = XER::MVE::QrArtStyle::kLiquid;
                else if (style == "rings" || style == "ringsonly") art.style = XER::MVE::QrArtStyle::kRingsOnly;
                else art.style = XER::MVE::QrArtStyle::kDots;

                XER::MVE::RgbaImage logo;
                XER::MVE::RgbaImage backdrop;
                std::string load_error;
                const std::string logo_path = StringAt(in, "logoPath");
                const std::string backdrop_path = StringAt(in, "backdropPath");
                if (!logo_path.empty()) {
                    if (!LoadMveImage(logo_path, &logo, &load_error)) return Failure(load_error);
                    art.logo = &logo;
                }
                if (!backdrop_path.empty()) {
                    if (!LoadMveImage(backdrop_path, &backdrop, &load_error)) return Failure(load_error);
                    art.backdrop = &backdrop;
                }
                const XER::MVE::RgbaImage rendered_art = XER::MVE::RenderQrArt(modules, dimension, art);
                width = rendered_art.width;
                height = rendered_art.height;
                output = MveRgbaToImageBuffer(rendered_art);
            } else {
                const XER::MVE::GrayImage rendered = XER::MVE::RenderQrImage(modules, dimension, scale, quiet);
                width = rendered.width;
                height = rendered.height;
                output = GrayToImageBuffer(rendered, foreground, background);
            }
            image::ImageSaver saver;
            if (!saver.Save(output, output_path, static_cast<int>(NumberAt(in, "quality", 95)))) {
                return Failure("image encode failed: " + output_path);
            }
        } else {
            width = (dimension + quiet * 2) * scale;
            height = width;
        }

        Json result = Json::MakeObject();
        result["dimension"] = dimension;
        result["version"] = (dimension - 17) / 4;
        result["ecLevel"] = options.ec_level;
        result["width"] = width;
        result["height"] = height;
        result["outputPath"] = output_path;
        result["scale"] = scale;
        result["quiet"] = quiet;
        result["foreground"] = StringAt(in, "foreground", "#000000");
        result["background"] = StringAt(in, "background", "#FFFFFF");
        result["invert"] = BoolAt(in, "invert", false);
        result["style"] = style.empty() ? "classic" : style;
        result["useGradient"] = BoolAt(in, "useGradient", false);
        result["circularFinders"] = BoolAt(in, "circularFinders", true);
        result["logoFraction"] = NumberAt(in, "logoFraction", 0.22);
        result["backdropLighten"] = NumberAt(in, "backdropLighten", 0.6);
        if (BoolAt(in, "includeMatrix", false) || output_path.empty()) {
            Json matrix = Json::MakeArray();
            for (uint8_t module : modules) matrix.Push(static_cast<int>(module));
            result["modules"] = matrix;
        }
        return Success(result);
    }

    if (op == "qrDecode" || op == "scanPhoto") {
        const std::string path = StringAt(in, "inputPath", StringAt(in, "path"));
        if (path.empty()) return Failure(op + " requires inputPath or path");
        image::ImageLoader loader;
        std::shared_ptr<image::ImageBuffer> decoded = loader.Load(path);
        if (!decoded || !decoded->IsValid()) return Failure("image decode failed: " + path);
        return DecodeQrImageBuffer(*decoded);
    }

    if (op == "scanGray") {
        std::vector<uint8_t> gray;
        std::string error;
        if (!DecodeBase64Bytes(in, "pixelsBase64", &gray, &error)) return Failure(error);
        const int width = static_cast<int>(NumberAt(in, "width"));
        const int height = static_cast<int>(NumberAt(in, "height"));
        if (width <= 0 || height <= 0 || gray.size() < static_cast<size_t>(width) * height) {
            return Failure("scanGray dimensions do not match pixelsBase64");
        }
        XER::MVE::GrayImage image(width, height);
        image.pixels = std::move(gray);
        return DecodeQrGray(image);
    }

    if (op == "qrDecodeGrid") {
        const int dimension = static_cast<int>(NumberAt(in, "dimension"));
        if (dimension < 21 || !in.Has("modules") || !in["modules"].IsArray()) {
            return Failure("qrDecodeGrid requires dimension and modules");
        }
        std::vector<uint8_t> modules;
        for (const Json& value : in["modules"].AsArray()) {
            modules.push_back(static_cast<uint8_t>(value.AsNumber(0.0) != 0.0 ? 1 : 0));
        }
        if (modules.size() < static_cast<size_t>(dimension) * dimension) {
            return Failure("qrDecodeGrid module count is too small");
        }
        return Success(QrResultJson(XER::MVE::DecodeQrGrid(modules, dimension)));
    }

    return Failure("unknown mve operation: " + op);
}

}  // namespace XER::Jni

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_nativesdk_XerVision_nativeScanGray(JNIEnv* env, jclass, jbyteArray pixels,
                                                jint width, jint height) {
    if (pixels == nullptr || width <= 0 || height <= 0) {
        return XER::Jni::ToJString(env, XER::Jni::Failure("invalid grayscale frame").Dump());
    }
    const jsize length = env->GetArrayLength(pixels);
    const size_t required = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (length < static_cast<jsize>(required)) {
        return XER::Jni::ToJString(env, XER::Jni::Failure("gray frame is smaller than width*height").Dump());
    }
    XER::MVE::GrayImage image(width, height);
    env->GetByteArrayRegion(pixels, 0, static_cast<jsize>(required),
                            reinterpret_cast<jbyte*>(image.pixels.data()));
    return XER::Jni::ToJString(env, XER::Jni::Success(
        XER::Jni::QrResultJson(XER::MVE::DecodeQr(image))).Dump());
}
