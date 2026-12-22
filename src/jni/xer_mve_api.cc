#include "config.h"

#include "content/mve/mve_analysis.h"
#include "content/mve/cuda/mve_cuda.h"
#include "content/mve/mve_qr.h"
#include "content/mve/mve_qr_encode.h"
#include "content/mve/mve_qr_art.h"
#include "image/core/image_buffer.h"
#include "image/core/pixel_format.h"
#include "image/io/image_loader.h"
#include "image/io/image_saver.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <cctype>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {
namespace {

// Validate JSON numbers before conversion to signed dimensions or JNI sizes.
int IntAt(const Json& in, const std::string& key, int fallback = 0) {
    if (!in.Has(key)) return fallback;
    const double value = NumberAt(in, key, -1);
    if (!std::isfinite(value) || value < 0 || value > std::numeric_limits<int>::max() ||
        value != std::floor(value)) return -1;
    return static_cast<int>(value);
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
    *output = MVE::FromImageBuffer(*decoded);
    if (!output->Valid()) {
        if (error) *error = "unsupported MVE image buffer: " + image::PixelFormatName(decoded->Format());
        return false;
    }
    return true;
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
    out["mirrored"] = result.mirrored;
    out["inverted"] = result.inverted;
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
    return Success(QrResultJson(MVE::DecodeQr(gray)));
}

Json DocumentJson(const MVE::DocumentQuad& doc) {
    Json out = Json::MakeObject();
    out["valid"] = doc.valid;
    out["confidence"] = doc.confidence;
    Json corners = Json::MakeArray();
    if (doc.valid) {
        for (const auto& p : doc.corners) corners.Push(Json::Array{p.x, p.y});
    }
    out["corners"] = std::move(corners);
    return out;
}

Json AnalyzeFrame(const MVE::GrayImage& gray, const Json& in, MVE::DocumentCapture* capture = nullptr) {
    if (!gray.Valid()) return Failure("invalid grayscale frame");
    MVE::AnalysisOptions options;
    const int limit = IntAt(in, "qrLimit", 8);
    if (limit < 0 || limit > 16) return Failure("qrLimit must be an integer from 0 to 16");
    options.qr_limit = static_cast<size_t>(limit);
    options.barcode = BoolAt(in, "barcode", true);
    options.document = BoolAt(in, "document", true);
    const auto analysis = MVE::AnalyzeGray(gray, options);
    const auto& q = analysis.quality;
    const auto& b = analysis.barcode;
    Json out = Json::MakeObject();
    out["width"] = gray.width;
    out["height"] = gray.height;
    out["quality"] = Json::Object{
        {"meanLuma", q.mean_luma}, {"contrast", q.contrast},
        {"laplacianVariance", q.laplacian_variance}, {"blurry", q.blurry},
        {"tooDark", q.too_dark}, {"tooBright", q.too_bright},
        {"lowContrast", q.low_contrast}, {"usable", q.Usable()}};
    out["document"] = DocumentJson(analysis.document);
    if (capture) {
        const auto state = capture->Update(analysis, gray.width, gray.height);
        out["stableFrames"] = state.stable_frames;
        out["shouldCapture"] = state.should_capture;
    }
    out["barcode"] = Json::Object{
        {"valid", b.valid}, {"symbology", b.symbology}, {"text", b.text}, {"error", b.error},
        {"centerX", b.center_x}, {"centerY", b.center_y},
        {"halfWidth", b.half_width}, {"vertical", b.vertical}};
    Json codes = Json::MakeArray();
    for (const auto& code : analysis.qr_codes) codes.Push(QrResultJson(code));
    out["qrCodes"] = std::move(codes);
    return Success(std::move(out));
}

Json ScanDocument(const MVE::RgbaImage& rgba, const Json& in) {
    const auto mode_name = Lower(StringAt(in, "mode", "color"));
    MVE::DocumentMode mode;
    if (mode_name == "color") mode = MVE::DocumentMode::Color;
    else if (mode_name == "gray") mode = MVE::DocumentMode::Grayscale;
    else if (mode_name == "binary") mode = MVE::DocumentMode::Binary;
    else return Failure("mode must be color, gray or binary");
    const auto doc = MVE::DetectDocumentQuad(MVE::RgbaToGray(rgba));
    auto result = DocumentJson(doc);
    const auto path = StringAt(in, "outputPath");
    if (!doc.valid || path.empty()) return Success(std::move(result));
    auto page = MVE::PrepareDocument(rgba, doc, mode);
    if (!page.Valid()) return Failure("cannot rectify document");
    image::ImageSaver saver;
    if (!saver.Save(MveRgbaToImageBuffer(page), path, std::clamp(IntAt(in, "quality", 95), 0, 100))) {
        return Failure("image encode failed: " + path);
    }
    result["outputPath"] = path;
    result["width"] = page.width;
    result["height"] = page.height;
    result["mode"] = mode_name;
    return Success(std::move(result));
}

}  // namespace

Json InvokeMve(const std::string& op, const Json& in) {
    if (op == "capabilities" || op == "available") {
        Json result = Json::MakeObject();
        result["available"] = true;
        result["qrEncode"] = true;
        result["qrDecode"] = true;
        result["photoImages"] = true;
        result["analyzePhoto"] = true;
        result["analyzeGray"] = true;
        result["scanDocument"] = true;
        result["documentModes"] = Json::Array{"color", "gray", "binary"};
        result["barcodes"] = Json::Array{"EAN-13", "UPC-A", "EAN-8", "Code 128", "Code 39", "ITF-14"};
        result["maxQrCodes"] = 16;
        result["frameQuality"] = true;
        result["stridedLuma"] = true;
        result["cuda"] = MVE::Cuda::Available();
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
            options.ec_level = std::clamp(IntAt(in, "ecLevel", 1), 0, 3);
        }
        options.version = std::clamp(IntAt(in, "version", 0), 0, 40);

        std::vector<uint8_t> modules;
        int dimension = 0;
        std::string error;
        if (!XER::MVE::EncodeQr(text, options, &modules, &dimension, &error)) {
            return Failure(error.empty() ? "QR encode failed" : error);
        }
        const int scale = std::clamp(IntAt(in, "scale", 8), 1, 32);
        const int quiet = std::clamp(IntAt(in, "quiet", 4), 0, 16);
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
            if (!saver.Save(output, output_path, IntAt(in, "quality", 95))) {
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

    if (op == "qrDecode" || op == "scanPhoto" || op == "analyzePhoto" || op == "scanDocument") {
        const std::string path = StringAt(in, "inputPath", StringAt(in, "path"));
        if (path.empty()) return Failure(op + " requires inputPath or path");
        MVE::RgbaImage rgba;
        std::string error;
        if (!LoadMveImage(path, &rgba, &error)) return Failure(error);
        if (op == "scanDocument") return ScanDocument(rgba, in);
        const auto gray = MVE::RgbaToGray(rgba);
        return op == "analyzePhoto" ? AnalyzeFrame(gray, in) : DecodeQrGray(gray);
    }

    if (op == "scanGray" || op == "analyzeGray") {
        std::vector<uint8_t> bytes;
        std::string error;
        if (!DecodeBase64Bytes(in, "pixelsBase64", &bytes, &error)) return Failure(error);
        auto gray = MVE::CopyLumaPlane(bytes, IntAt(in, "width"), IntAt(in, "height"),
                                       IntAt(in, "rowStride"), IntAt(in, "pixelStride", 1));
        if (!gray.Valid()) return Failure(op + " dimensions or strides do not match pixelsBase64");
        return op == "analyzeGray" ? AnalyzeFrame(gray, in) : DecodeQrGray(gray);
    }

    if (op == "qrDecodeGrid") {
        const int dimension = IntAt(in, "dimension");
        if (dimension < 21 || dimension > 177 || dimension % 4 != 1 ||
            !in.Has("modules") || !in["modules"].IsArray() ||
            in["modules"].AsArray().size() != static_cast<size_t>(dimension * dimension)) {
            return Failure("qrDecodeGrid requires a square QR matrix for version 1 to 40");
        }
        std::vector<uint8_t> modules;
        for (const Json& value : in["modules"].AsArray()) {
            modules.push_back(static_cast<uint8_t>(value.AsNumber(0.0) != 0.0 ? 1 : 0));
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
    const size_t required = XER::MVE::ImageArea(width, height);
    if (!required || required > static_cast<size_t>(length)) {
        return XER::Jni::ToJString(env, XER::Jni::Failure("gray frame is smaller than width*height").Dump());
    }
    XER::MVE::GrayImage image(width, height);
    env->GetByteArrayRegion(pixels, 0, static_cast<jsize>(required),
                            reinterpret_cast<jbyte*>(image.pixels.data()));
    if (env->ExceptionCheck()) return nullptr;
    return XER::Jni::ToJString(env, XER::Jni::DecodeQrGray(image).Dump());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_nativesdk_XerVision_nativeAnalyzeGray(JNIEnv* env, jclass, jbyteArray pixels,
                                                   jint width, jint height, jint row_stride, jint pixel_stride) {
    if (!pixels) return XER::Jni::ToJString(env, XER::Jni::Failure("missing Y plane").Dump());
    const auto length = static_cast<size_t>(env->GetArrayLength(pixels));
    jbyte* bytes = env->GetByteArrayElements(pixels, nullptr);
    if (!bytes) return nullptr;
    const auto gray = XER::MVE::CopyLumaPlane(
        {reinterpret_cast<const uint8_t*>(bytes), length}, width, height, row_stride, pixel_stride);
    env->ReleaseByteArrayElements(pixels, bytes, JNI_ABORT);
    return XER::Jni::ToJString(env, XER::Jni::AnalyzeFrame(gray, XER::Jni::EmptyJsonObject()).Dump());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_nativesdk_XerVision_nativeAnalyzeCamera(JNIEnv* env, jclass, jobject luma,
                                                     jint width, jint height, jint row_stride,
                                                     jint pixel_stride, jlong stream_id, jboolean document) {
    // The analyzer thread owns one small stability tracker. Never retain a Java buffer,
    // a native handle or the previous camera frame across calls.
    static thread_local jlong active_stream = 0;
    static thread_local XER::MVE::DocumentCapture capture;
    if (stream_id != active_stream) {
        capture.Reset();
        active_stream = stream_id;
    }
    const auto* data = luma ? static_cast<const uint8_t*>(env->GetDirectBufferAddress(luma)) : nullptr;
    const jlong length = data ? env->GetDirectBufferCapacity(luma) : -1;
    if (length <= 0 || static_cast<uint64_t>(length) > std::numeric_limits<size_t>::max()) {
        capture.Reset();
        return XER::Jni::ToJString(env, XER::Jni::Failure("invalid direct Y plane").Dump());
    }
    const auto gray = XER::MVE::CopyLumaPlane(
        {data, static_cast<size_t>(length)}, width, height, row_stride, pixel_stride);
    if (!gray.Valid()) capture.Reset();
    const XER::Jni::Json options = XER::Jni::Json::Object{
        {"qrLimit", document ? 0 : 8}, {"barcode", !document}, {"document", document != JNI_FALSE}};
    const auto result = XER::Jni::AnalyzeFrame(gray, options, document ? &capture : nullptr);
    return XER::Jni::ToJString(env, result.Dump());
}
