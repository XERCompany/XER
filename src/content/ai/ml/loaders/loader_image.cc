#include "loader_image.h"

#include "helper/string_utils.h"
#include "image/decoding/decoder_factory.h"
#include "image/core/image_buffer.h"
#include "image/core/image_descriptor.h"

#include <absl/strings/str_format.h>
#include <absl/strings/string_view.h>
#include <range/v3/view.hpp>

// tinyexr: HDR EXR loading.
#if __has_include(<tinyexr.h>)
#  include <tinyexr.h>
#  define LOADER_IMAGE_HAS_TINYEXR 1
#endif

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>

namespace XER::ML::Loaders {

#ifdef LOADER_IMAGE_HAS_TINYEXR
static bool IsExrPath(const std::string& path) {
    const std::string ext = XER::Helper::String::ToLowerAscii(
        std::filesystem::path(path).extension().string());
    return ext == ".exr";
}
#endif

Dataset LoaderImage::Load(const std::string& path) {
#ifdef LOADER_IMAGE_HAS_TINYEXR
    if (IsExrPath(path)) {
        Dataset cached;
        if (TryLoadCachedDataset(Name(), path, &cached)) {
            return cached;
        }

        float* pixels = nullptr;
        int width = 0, height = 0;
        const char* err = nullptr;
        const int status = LoadEXR(&pixels, &width, &height,
                                   path.c_str(), &err);
        if (status != TINYEXR_SUCCESS || !pixels || width <= 0 || height <= 0) {
            const std::string msg =
                err ? err : "tinyexr decode failed";
            if (err) FreeEXRErrorMessage(err);
            if (pixels) std::free(pixels);
            throw std::runtime_error("ImageLoader: " + msg + " (" + path + ")");
        }

        // tinyexr returns RGBA float32; flatten to a single feature row.
        const size_t total =
            static_cast<size_t>(width) * static_cast<size_t>(height) * 4U;
        Dataset ds{{{std::vector<float>(pixels, pixels + total)}}, {}};
        std::free(pixels);
        StoreCachedDataset(Name(), path, ds);
        return ds;
    }
#endif

    // Project-native decoding: the image pipeline's DecoderFactory
    // handles png/jpeg/webp/tiff/gif/heif/psd/svg/raw by extension and
    // magic bytes — opencv was removed project-wide and is no longer
    // needed here.
    Dataset cached;
    if (TryLoadCachedDataset(Name(), path, &cached)) {
        return cached;
    }

    image::ImageDescriptor desc;
    const auto img =
        image::DecoderFactory::Instance().Decode(path, desc);
    if (!img || !img->IsValid()) {
        throw std::runtime_error("ImageLoader: cannot read " + path);
    }

    // Flatten HxWxC into a single feature row, normalized to [0,1].
    // Prefer the HDR float plane when the decoder produced one;
    // otherwise convert the packed RGBA8 bytes.
    std::vector<float> row;
    if (!img->FloatData().empty()) {
        row = img->FloatData();
    } else {
        const std::size_t total = img->DataSize();
        row.resize(total);
        const uint8_t* src = img->Data();
        for (std::size_t i = 0; i < total; ++i) {
            row[i] = static_cast<float>(src[i]) * (1.0f / 255.0f);
        }
    }

    Dataset ds{{{std::move(row)}}, {}};
    StoreCachedDataset(Name(), path, ds);
    return ds;
}

}  // namespace XER::ML::Loaders
