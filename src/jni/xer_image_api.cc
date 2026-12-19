#include "image/core/image_descriptor.h"
#include "image/core/pixel_format.h"
#include "image/io/image_loader.h"
#include "image/io/image_saver.h"
#include "image/tools/crop_tool.h"
#include "image/tools/transform_tool.h"
#include <memory>

#include "xer_jni_common.h"

namespace XER::Jni {

std::shared_ptr<image::ImageBuffer> LoadImageOrNull(const Json& in, image::ImageDescriptor* desc) {
    image::ImageLoader loader;
    return loader.Load(StringAt(in, "inputPath", StringAt(in, "path")), *desc);
}

Json ImageMetadataJson(const image::ImageBuffer& img, const image::ImageDescriptor& desc) {
    Json out = Json::MakeObject();
    out["width"] = img.Width();
    out["height"] = img.Height();
    out["format"] = image::PixelFormatName(img.Format());
    out["formatName"] = desc.format_name;
    out["channels"] = desc.channels;
    out["depth"] = desc.depth;
    out["pageCount"] = desc.page_count;
    out["hasAlpha"] = desc.has_alpha;
    out["hdr"] = desc.is_hdr;
    out["dataSize"] = static_cast<uint64_t>(img.DataSize());
    Json metadata = Json::MakeObject();
    for (const auto& [key, value] : desc.metadata) metadata[key] = value;
    out["metadata"] = metadata;
    return out;
}

bool SaveImageOrFalse(const image::ImageBuffer& img, const Json& in) {
    image::ImageSaver saver;
    return saver.Save(img, StringAt(in, "outputPath"), static_cast<int>(NumberAt(in, "quality", 90)));
}

Json InvokeImage(const std::string& op, const Json& in) {
    image::ImageDescriptor desc;
    auto img = LoadImageOrNull(in, &desc);
    if (!img || !img->IsValid()) return Failure("image decode failed: " + StringAt(in, "inputPath", StringAt(in, "path")));
    if (op == "probe") return Success(ImageMetadataJson(*img, desc));

    image::ImageBuffer transformed;
    const image::ImageBuffer* output = img.get();
    if (op == "convert") {
        // No pixel transform: decode through XER decoders and encode through XER savers.
    } else if (op == "resize") {
        transformed = image::TransformTool::Resize(*img, static_cast<int>(NumberAt(in, "width")), static_cast<int>(NumberAt(in, "height")));
        output = &transformed;
    } else if (op == "resizeNearest") {
        transformed = image::TransformTool::ResizeNN(*img, static_cast<int>(NumberAt(in, "width")), static_cast<int>(NumberAt(in, "height")));
        output = &transformed;
    } else if (op == "fit") {
        transformed = image::TransformTool::FitInto(*img, static_cast<int>(NumberAt(in, "maxWidth")), static_cast<int>(NumberAt(in, "maxHeight")));
        output = &transformed;
    } else if (op == "crop") {
        transformed = image::TransformTool::Crop(*img,
            static_cast<int>(NumberAt(in, "x")), static_cast<int>(NumberAt(in, "y")),
            static_cast<int>(NumberAt(in, "width")), static_cast<int>(NumberAt(in, "height")));
        output = &transformed;
    } else if (op == "rotate90") {
        transformed = image::TransformTool::Rotate90(*img);
        output = &transformed;
    } else if (op == "rotate180") {
        transformed = image::TransformTool::Rotate180(*img);
        output = &transformed;
    } else if (op == "rotate270") {
        transformed = image::TransformTool::Rotate270(*img);
        output = &transformed;
    } else if (op == "flipHorizontal") {
        transformed = image::TransformTool::FlipHorizontal(*img);
        output = &transformed;
    } else if (op == "flipVertical") {
        transformed = image::CropTool::FlipV(*img);
        output = &transformed;
    } else if (op == "straighten") {
        transformed = image::TransformTool::Straighten(*img, static_cast<float>(NumberAt(in, "degrees")));
        output = &transformed;
    } else {
        return Failure("unknown image operation: " + op);
    }

    if (!output->IsValid()) return Failure("image transform produced invalid output");
    if (!SaveImageOrFalse(*output, in)) return Failure("image encode failed: " + StringAt(in, "outputPath"));
    Json result = ImageMetadataJson(*output, desc);
    result["outputPath"] = StringAt(in, "outputPath");
    return Success(result);
}

}  // namespace XER::Jni
