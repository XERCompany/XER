# Smart MVE (Mega Vision Eye)

Use [`VisionEngine`](../../../src/content/mve/mve_engine.h) to scan codes,
capture documents and run local vision models on photos or video frames.
The C++ API lives in [`XER::MVE`](../../../src/content/mve). Link
`XER_ContentMve` with `target_link_libraries(my_app PRIVATE XER_ContentMve)`.
Also link `XER_Image` if your application reads files with `image::ImageLoader`.

Scanning, document processing and quality checks work without model weights.
For [captions](#generate-a-local-image-caption),
[photo search](#search-photos-by-text-and-classify-images) and
[background removal](#remove-or-replace-a-background), see [ONNX models](#onnx-models) and
[hardware acceleration](#hardware-acceleration). For the mobile scanner,
see [Android and JNI](#android-and-jni).

## Analyze a photo

```cpp
#include "content/mve/mve_engine.h"
#include "image/core/image_buffer.h"

XER::MVE::VisionAnalysis Analyze(XER::MVE::VisionEngine& engine,
                                 const image::ImageBuffer& decoded) {
    const auto rgba = XER::MVE::FromImageBuffer(decoded);
    XER::MVE::AnalysisOptions options;
    options.qr_limit = 4;
    options.ocr = false;
    return engine.AnalyzePhoto(rgba, options);
}
```

- **Frame quality.** Check `quality.valid` before using the measurements.
  `quality.Usable()` compares mean luma, contrast and Laplacian variance against
  `options.quality`. Low contrast and blur can both indicate a lack of detail.
  Calibrate the sharpness threshold at the resolution you intend to process.
- **QR codes.** `qr_codes` holds up to eight results by default. Set `qr_limit`
  to zero to skip detection or raise it to at most 16. The legacy `qr` field
  holds the first result. Identical payloads at different positions count as
  separate symbols. Corners use source coordinates. The `inverted` and
  `mirrored` flags describe how the decoder read the symbol. Strong perspective
  distortion or obscured finder patterns can prevent decoding.
- **Linear barcodes.** `barcode` holds the winning result from horizontal and
  vertical scan lines. `vertical` identifies the scan axis and `2 * half_width`
  gives the length along it. MVE reads EAN-8, EAN-13, UPC-A, Code 128 A/B/C,
  Code 39 and ITF-14. UPC-A retains the leading EAN zero for compatibility.
  Code 128 supports code set changes, SHIFT and FNC1 separators. FNC2–4 are
  unsupported. Code 39 uses the basic alphabet and retains an optional Mod 43
  check character in the payload. ITF-14 verifies the GTIN check digit.
- **Document geometry.** `document` contains a confidence score and corners
  ordered top left, top right, bottom right, bottom left. Check `document.valid`
  before calling `PrepareDocument` to correct perspective. `DocumentMode::Color`
  preserves color, `Grayscale` converts to gray and `Binary` uses local Sauvola
  thresholding. A full XER build can export the resulting page with
  `ExportScanPagePdf` or combine pages with `ExportScanPdf`.

### Image buffers and camera planes

`FromImageBuffer` accepts Gray8, Gray16, RGB8, BGR8, RGBA8, BGRA8, RGBA16
and RGBA32F. Supply 16-bit samples in native byte order. RGBA32F can use the
`FloatData()` plane or packed floats. Conversion clamps samples to [0, 1].

For NV12, NV21, YUV420P or Android YUV_420_888, pass the Y plane to
`CopyLumaPlane(bytes, width, height, row_stride, pixel_stride)` and call
`AnalyzeGray` on the result. Both strides are in bytes. `FromYuv422` converts
packed YUYV and UYVY using limited-range BT.601. Each row must contain an
even number of pixels.

### Analyze XER video frames

`VisionEngine::ProcessVideoFrame` accepts three kinds of decoded input. Each
uses the same `LiveOptions`, models, trackers and automatic capture as
`ProcessFrame`. The returned `LiveFrame` owns its RGBA pixels, so drawing a
preview leaves the decoder's buffer untouched.

| Input | Pixels | Timing |
| --- | --- | --- |
| `video::Frame` | RGBA8, BGRA8, NV12, YUV420P | `Pts()` in microseconds |
| `XER::Media::DecodedFrame` | BGRA8 video only | `timestamp` in microseconds |
| `XER::Content::Video::VideoFrame` | BGRA8 | `position_seconds` converted to microseconds and `sequence` |

For an open `video::FrameSource`, call `PumpVideo` to read and process one
frame. The caller opens and closes the source and allocates a matching
RGBA8 or BGRA8 preview. Link `XER_Video` and `XER_Image` when constructing
their frame and image buffers.

```cpp
#include "content/mve/mve_engine.h"
#include "image/core/image_buffer.h"
#include "video/frame_source.h"

bool NextPreview(XER::MVE::VisionEngine& engine, video::FrameSource& source,
                 image::ImageBuffer& preview) {
    XER::MVE::LiveOptions options;
    options.analysis.qr_limit = 2;
    auto frame = engine.PumpVideo(source, options);
    if (!frame.valid) return false;
    engine.DrawOverlays(frame);
    return XER::MVE::CopyToImageBuffer(frame.image, preview);
}
```

For a playback session, pass `*frame` to `ProcessVideoFrame` after
`session.PollFrame(&frame)` succeeds. Repeated polls with the same nonzero
sequence return `valid == false` and preserve tracking. Keep the previous
preview until the next frame arrives. Read `source_sequence` and `pts_us`
from valid results. A missing timestamp leaves `pts_us` empty. Zero is a
valid time.

An invalid input, closed source, read error or end of stream clears tracking
and returns an invalid result. A resolution change, decreasing sequence or
backward timestamp starts new tracks on the incoming frame. Call
`ResetTracking()` explicitly when switching sources or seeking forward.

For raw buffers, `FromVideoPixels(bytes, width, height, format)` takes an
`XER::Media::PixelFormat`. Supply exactly one tightly packed RGBA, BGRA,
NV12, I420 or YUY2 frame. YUV uses limited-range BT.601. NV12 and I420
require even dimensions, and YUY2 requires an even width. Invalid sizes
or formats return an empty image. `CopyToImageBuffer` returns false and
leaves the destination unchanged on a size or format mismatch.

## Video and automatic capture

Use one engine per stream. Call `ResetTracking()` after seeking or switching
files. Opening or closing the camera resets tracking automatically. Pass a
`CameraDeviceInfo::index` from `EnumerateCameras()` to `OpenCamera`, then call
`PumpCamera` to process each frame.

Windows uses Media Foundation. Linux requires V4L2 headers and a device that
supports single-plane MMAP streaming in YUYV or UYVY. The index is the N in
`/dev/videoN`. If a Linux device has no new frame yet, the call returns an
invalid frame without an error. On any platform, `ProcessFrame` also accepts
frames from an external decoder or camera.

```cpp
#include "content/mve/mve_engine.h"
#include <utility>

XER::MVE::RgbaImage NextPage(XER::MVE::VisionEngine& engine, XER::MVE::RgbaImage image) {
    XER::MVE::LiveOptions options;
    options.analysis.qr_limit = 2;
    options.analysis.barcode = true;
    options.capture.stable_frames = 4;
    auto frame = engine.ProcessFrame(std::move(image), options);
    if (!frame.valid || !frame.capture.should_capture) return {};
    return XER::MVE::PrepareDocument(frame.image, frame.document, XER::MVE::DocumentMode::Binary);
}
```

Live analysis skips QR codes, linear barcodes and OCR by default. Call
`DrawOverlays(frame)` **after** extracting the page to keep annotations out
of the scan. The application decides when to save the image.

By default, `should_capture` fires once after four usable frames with document
confidence of at least 0.6. Each corner must stay within 1.5% of the frame
diagonal of its position in the first frame. Losing the document, changing
resolution or exceeding the drift limit starts a new sequence. For grayscale
streams, call `DocumentCapture::Update` after `AnalyzeGray`.

### Track objects

With an object detector loaded, `ProcessFrame` and `PumpCamera` assign
`track_id` and `track_hits` to the first 256 objects after non-maximum
suppression (NMS). The tracker predicts motion and compares the intersection
over union (IoU) of boxes of the same class. It keeps tracks for up to three
missed frames. Results include only visible objects and the hit count
includes only successful observations.

IDs can change during occlusion or fast motion. A resolution change, a detector
reload, `ResetTracking()` or `LiveOptions::track_objects = false` clears
associations. Both tracking fields are zero in single-photo results.

### Asynchronous CCTV and optional NSFW filtering

[AI Security](../../../tools/AI_Security/README.md) uses
[`CctvStream`](../../../src/content/mve/mve_cctv.h) for local preview.
See the [development plan](mve-roadmap.md) for planned work.

```cpp
#include "content/mve/mve_cctv.h"

std::unique_ptr<XER::MVE::CctvStream> StartMonitor(
        const std::string& detector, const std::string& filter, std::string& error) {
    XER::MVE::CctvOptions options;
    options.detector_path = detector;
    options.nsfw_path = filter;
    options.nsfw_threshold = 0.5f;
    return XER::MVE::CctvStream::Open(options, &error);
}
```

Check the returned pointer. Opening waits for requested models to load.
Pass owned RGBA frames to `Submit` on a capture thread. Poll `Snapshot()`
from the UI thread. Its immutable `latest` result may be empty at startup.
Display only the returned image when valid. Use a separate stream for each
source. `Stop()` rejects new submissions, drains the last pending frame
and joins the XER AsyncIO worker. Superseded frames count as dropped.
A stream does not retain frame history.

Filter and detector paths default to empty, which disables each model.
For single images call `VisionEngine::LoadNsfwFilter` and check its return
value, then use `CheckNsfw(image, threshold)`. A failed replacement retains
the previous model. Only `allowed` authorizes display. A score at or above
the threshold, invalid input or inference failure leaves it false. Inspect
`error` to distinguish an error from a classification. The monitor guide
lists the required model output, label order and limitations.

## ONNX models

MVE loads local models through `XER::AI::Onnx::Session`. Check the return
value and error string from each `Load*` call. In `VisionAnalysis`,
`objects_enabled`, `faces_enabled` and `ocr_enabled` indicate which stages
ran. Inspect `object_error`, `face_error` and `ocr.error` before treating
an empty result as a successful scan.

### Detect objects and faces

`LoadObjectDetector` expects a square NCHW RGB input normalized to [0, 1].
With `input_size = 0`, MVE uses the model's fixed input size or 640 for
dynamic inputs. Box coordinates must use model-input pixels. Set
`options.detector.labels` for custom classes. The default labels are COCO.
Choose `options.detector.layout` to match the model output.

| DetectionLayout | Output shape | Values |
| --- | --- | --- |
| ChannelsFirst | `[1,4+C,N]` | YOLOv8 center, width, height and class scores |
| Rows | `[1,N,4+C]` | The same values, one box per row |
| Objectness | `[1,N,5+C]` | YOLOv5 with a separate objectness score |
| Xyxy | `[1,N,6]` or `[N,6]` | x0, y0, x1, y1, score, class ID |

For YOLOv9 exports with built-in NMS, the default decoder recognizes `[N,6]`
automatically. `N=0` is a successful empty result. Select
`DetectionLayout::Xyxy` explicitly for `[1,N,6]` to disambiguate six-channel
outputs.

`LoadFaceDetector` accepts SCRFD with strides 8, 16 and 32, one or two anchors
and six or nine outputs. MVE retains five landmarks when keypoint outputs
are available.

### Read documents

`LoadOcr(detector, recognizer, dictionary, &error)` loads a DB detector, a
CTC recognizer and a UTF-8 dictionary with one character per line. The loader
accepts a byte order mark, CRLF line endings and an extra space class. It
replaces the active OCR configuration only after all three files load.

MVE honors fixed input dimensions and pads short lines on the right with
zeros. Dynamic recognition uses a default height of 48 pixels and a maximum
width of 320 pixels. The DB probability map usually covers only the interior
of the text. MVE fits a rotated minimum-area rectangle to each region and
expands it before recognition. If a call exceeds 1,000 candidate regions,
the result includes an error and any fragments already recognized.

Call `engine.ReadText(image)` for OCR alone. To read a photographed document,
first correct the perspective. Coordinates in `result.lines` refer to the
image passed to `ReadText`.

```cpp
#include "content/mve/mve_engine.h"

XER::MVE::OcrResult ReadPage(XER::MVE::VisionEngine& engine,
                              const XER::MVE::RgbaImage& image,
                              const XER::MVE::DocumentQuad& quad) {
    auto page = XER::MVE::PrepareDocument(image, quad);
    return engine.ReadText(page);
}
```

Check `result.error`, then call `result.Layout(0.6f)` to discard fragments
below the specified CTC score. Scores depend on the model. `Layout` groups
fragments whose centers have similar vertical positions. It reads rows from
top to bottom and each row from left to right. For `AnalyzePhoto` results,
use `analysis.ocr.Layout()`.

- `layout.text` joins rows with newlines.
- `layout.rows[i].regions` contains indices into `result.lines`.
- For simple form fields such as `Order: 123456` and `N=10`, the row also
  contains `key` and `value`. Verify these against the source boxes,
  especially on pages with multiple columns.

### Generate a local image caption

`VisionEngine::DescribeImage` generates a short description on demand.
It uses a ViT image encoder and a GPT-2 text decoder. Loading the models
does not add inference to `AnalyzePhoto`, `ProcessFrame` or `PumpCamera`.
Keep the engine loaded for a sequence of photos and request captions
only for the frames you need.

The [tested ViT–GPT-2 export](https://huggingface.co/Xenova/vit-gpt2-image-captioning/tree/077550ae0729f9af280c9d885ea9b0380fc8e815)
uses three local files. Keep the encoder, decoder and vocabulary from
the same checkpoint.

| File | Contract |
| --- | --- |
| `onnx/encoder_model_quantized.onnx` | One RGB input, normalized to [−1, 1]. MVE uses 224×224 for dynamic dimensions. The `last_hidden_state` output has shape `[1,patches,hidden]` |
| `onnx/decoder_model_quantized.onnx` | A decoder with exactly two inputs, int64 `input_ids` of shape `[1,T]` and float32 `encoder_hidden_states`. The `logits` output is `[1,T,V]` or `[1,1,V]` |
| `vocab.json` | GPT-2 byte-level tokens mapped to consecutive integer IDs starting at zero. `<|endoftext|>` starts and stops decoding |

Use the separate decoder without past-key inputs. The merged and
`decoder_with_past` variants have different input contracts. The decoder
receives the generated prefix on each step. XER requests only `logits`
with `Session::RunOutput` and chooses the highest-scoring token in the last
position. The vocabulary must match the final dimension `V`.

```cpp
#include "content/mve/mve_engine.h"

// Call once per engine. The directory must contain vocab.json and onnx/.
bool LoadCaptions(XER::MVE::VisionEngine& engine, const std::string& directory,
                  std::string& error) {
    return engine.LoadCaptioner(directory + "/onnx/encoder_model_quantized.onnx",
                                directory + "/onnx/decoder_model_quantized.onnx",
                                directory + "/vocab.json", &error);
}

XER::MVE::CaptionResult CaptionPhoto(XER::MVE::VisionEngine& engine,
                                     const XER::MVE::RgbaImage& photo) {
    return engine.DescribeImage(photo, 24);
}
```

Check `error` first. `text` is UTF-8, `token_count` excludes the start and
end markers and `truncated` indicates that decoding reached the token limit
before the end marker. The default is 24 tokens and the allowed range is
1–64. MVE drops an incomplete UTF-8 suffix at the limit.

A failed `LoadCaptioner` leaves the previous model pair available. Some
incompatibilities, such as a mismatch between the vocabulary and the number
of scores, become visible only on the first run. Check
`engine.Providers().caption_encoder` and `caption_decoder` separately.
The tested model produces English descriptions. Review generated captions
before publication because the model can invent details.

## Image enhancement, depth and visual search

Use [`OpenImageModel`](../../../src/content/mve/mve_image_model.h) to open a
compatible local model for each task. The handle inherits the engine's
acceleration settings. Inspect `model->Providers()` for the selected provider
and any failures. The application supplies the weights. Reuse each model
across frames on a single thread.

The model must take one float32 RGB input `[1,3,H,W]` up to 4096 pixels per
side. Each channel is normalized as `(RGB / 255 - mean) / stddev`. Defaults
are `mean = {0,0,0}` and `stddev = {1,1,1}`. Except for enhancement, MVE
resizes each fixed axis independently, which can change the aspect ratio.
For `Embed`, set `ImageModelOptions::center_crop` to preserve the aspect
ratio and sample the center of the photo. Other methods use the full frame.
Dynamic axes use the image or tile dimensions by default. For models with a
preferred input resolution, set `ImageModelOptions::dynamic_width` and
`dynamic_height` to values from 1 to 4096. A zero preserves the default on
that axis. Fixed dimensions take precedence. Set `ImageModelOptions::output`
to select a named output. The default is the first float32 output.

| Method | Model output | Result |
| --- | --- | --- |
| `Enhance` | RGB `[1,3,sH,sW]` in [0, 1] | RGBA with the original alpha, integer scale 1–4 and at most 64 megapixels |
| `Segment` | `[1,C,H,W]` with up to 256 channels | Source-sized mask. One channel uses a default threshold of 0.5 for values 0 or 255. Multiple channels yield the winning class index |
| `Matte` | `[1,1,H,W]` opacity in [0, 1] | Source-sized 8-bit alpha mask with soft edges |
| `Depth` | `[H,W]`, `[1,H,W]` or `[1,1,H,W]` | Float map at the model's resolution and scale. Relative depth has no calibration in meters |
| `Embed` | `[D]` or `[1,D]` | Unit vector with up to 65,536 elements |

`Enhance` uses 512×512 tiles by default for dynamic inputs. Fixed dimensions
come from the model. Each tile includes 16 pixels of context on each edge.
Beyond the photo boundary, MVE repeats edge pixels. It crops the context
before joining tiles. Reduce the margin for small inputs. On failure, the
methods return an empty result and populate the error string.

```cpp
#include "content/mve/mve_engine.h"

std::vector<XER::MVE::ImageMatch> FindSimilar(
        XER::MVE::ImageModel& encoder, const XER::MVE::RgbaImage& image,
        const std::vector<std::vector<float>>& gallery, std::string& error) {
    auto query = encoder.Embed(image, &error);
    if (query.empty()) return {};
    return XER::MVE::SearchImages(query, gallery, 5);
}
```

Create the encoder with `engine.OpenImageModel(path, {}, &error)` and check
the pointer before use. Build the gallery with the same encoder and
normalization. Search returns indices in descending order of cosine similarity.
It skips zero vectors, non-finite values and mismatched dimensions.

### Search photos by text and classify images

Use [`ClipSearch`](../../../src/content/mve/mve_clip.h) to find pictures by
description, compare photos or rank your own labels without training a
classifier. The application supplies four local files from one checkpoint.
The example uses [Xenova CLIP ViT-B/32](https://huggingface.co/Xenova/clip-vit-base-patch32/tree/6b7c523703ae26e39be4b03774966f8571c7f523)
and preserves its directory structure.

```cpp
#include "content/mve/mve_engine.h"

std::unique_ptr<XER::MVE::ClipSearch> PrepareGallery(
        XER::MVE::VisionEngine& engine, const std::string& directory,
        const XER::MVE::RgbaImage& pet, const XER::MVE::RgbaImage& receipt,
        std::string& error) {
    XER::MVE::ClipModelFiles files{
        directory + "/onnx/vision_model_quantized.onnx",
        directory + "/onnx/text_model_quantized.onnx",
        directory + "/vocab.json",
        directory + "/merges.txt"};
    auto search = engine.OpenClipSearch(files, &error);
    if (!search || !search->IndexImage("photo-1", pet, &error) ||
        !search->IndexImage("photo-2", receipt, &error)) return {};
    const std::vector<std::string> labels{
        "a photo of a dog", "a printed receipt", "a landscape"};
    if (!search->SetLabels(labels, &error)) return {};
    return search;
}

std::vector<XER::MVE::ClipMatch> FindReceipts(
        XER::MVE::ClipSearch& search, std::string& error) {
    return search.SearchText("a printed invoice with text and numbers", 5, &error);
}
```

Check the returned pointer before querying. Each match contains a `name`
and a cosine `similarity` from −1 to 1. Higher values rank first. A score
is not a probability. Calibrate any acceptance threshold on your own photos.

| Call | Result | Model runs per query |
| --- | --- | --- |
| `SearchText(prompt, k, &error)` | Up to k image IDs | Text encoder once |
| `SearchImage(image, k, &error)` | Up to k image IDs, including exact matches | Vision encoder once |
| `SearchIndexed(id, k, &error)` | Similar image IDs excluding the query ID | None |
| `Classify(image, k, &error)` | Up to k label prompts | Vision encoder once |
| `ClassifyIndexed(id, k, &error)` | Labels for a stored photo | None |

The gallery keeps only IDs and vectors in memory. `IndexImage` replaces an
existing ID after successful inference. `RemoveImage` and `ClearImages`
free entries. Each search scans the vectors and retains only the top matches.
For an application-owned index, `EmbedText` and `EmbedImage` return unit
vectors. Keep indexes separate across checkpoints, even when dimensions match.
Use one thread at a time per handle.

`SetLabels` caches up to 1,024 unique prompts in batches of up to eight.
A failed update preserves the previous labels. An empty list clears them.
A zero limit or empty collection produces no matches. An unknown image ID
or invalid prompt sets the error string.

The vision encoder receives center-cropped RGB with CLIP normalization
and returns `image_embeds`. Dynamic image axes default to 224 pixels.
The text encoder accepts int64 `input_ids` and an optional int64
`attention_mask` of shape `[batch, context]`. Use a dynamic batch or batch
size one. Its `text_embeds` output must have shape `[batch, D]` with the
same width as the image vectors, up to 8,192 elements. Check `VisionProvider()`
and `TextProvider()` separately for CUDA, DirectML or CPU selection.

Use short UTF-8 prompts. The tokenizer rejects prompts that exceed the
context, including the start and end markers. Dynamic context defaults to
77 positions. The limits are 4,096 bytes per prompt and 512 per word.
The byte-level tokenizer handles English contractions and common Latin
and Cyrillic capitals. It does not perform full Unicode normalization.
Start with English for this checkpoint and evaluate other languages on
representative examples.

#### Multilingual text encoders

For search quality in Russian, English and other languages within one
index, use a checkpoint whose text tower belongs to the XLM-Roberta
family, such as [sentence-transformers/clip-ViT-B-32-multilingual-v1](https://huggingface.co/sentence-transformers/clip-ViT-B-32-multilingual-v1).
Export its text encoder to ONNX with `input_ids` and `attention_mask`
inputs and a projected `text_embeds` output, then point `vocabulary` at
the binary SentencePiece `.model` file and leave `merges` empty:

```cpp
XER::MVE::ClipModelFiles files{
    directory + "/onnx/vision_model_quantized.onnx",  // any compatible CLIP vision tower
    directory + "/onnx/text_model_multilingual.onnx",
    directory + "/sentencepiece.bpe.model",
    ""};
```

The vocabulary format selects the tokenizer automatically: JSON is the
English byte-level BPE path, anything else parses as a binary
SentencePiece model in pure protobuf wire format, without a sentencepiece
or protobuf dependency. Only BPE models are accepted. The multilingual
path preserves letter case, pads with `<pad>`, accepts contexts up to 512
positions and groups unknown character runs into one `<unk>` token.
The precompiled NFKC normalizer inside the model is not applied; a light
subset folds fullwidth ASCII variants and Unicode spaces, which covers
Latin and Cyrillic search text in practice. Evaluate other scripts on
representative examples.

### Remove or replace a background

Use `Segment` for class labels and `Matte` for continuous opacity. For a
model such as MODNet, set the dynamic input dimensions to multiples of 32
near the source aspect ratio. `Matte` resizes the opacity map back to the
source dimensions with bilinear interpolation. Keep this map if you want to
try several backgrounds without running the model again.

```cpp
#include "content/mve/mve_engine.h"
#include "content/mve/mve_inpaint.h"

XER::MVE::RgbaImage Cutout(XER::MVE::VisionEngine& engine,
                           const XER::MVE::RgbaImage& photo,
                           const std::string& path, std::string& error) {
    XER::MVE::ImageModelOptions options;
    options.mean.fill(0.5f);
    options.stddev.fill(0.5f);
    options.dynamic_width = 512;
    options.dynamic_height = 416;
    auto model = engine.OpenImageModel(path, options, &error);
    if (!model) return {};
    auto matte = model->Matte(photo, &error);
    if (!matte.Valid()) return {};
    return XER::MVE::ApplyAlphaMatte(photo, matte);
}
```

`ApplyAlphaMatte` requires a mask with the same dimensions as the source.
It multiplies the existing alpha by the mask, retaining the original RGB
channels, including those under transparent pixels. A value of 0 hides
the pixel and 255 preserves its opacity. For a replacement background, use
`XER::MVE::AlphaBlendOver(background, cutout, x, y)`. It clips the layer to
the destination and supports partially transparent backgrounds. Both images
use straight RGBA.

### Compatible model exports

The following exports were tested on CPU with ONNX Runtime. These checks
cover tensor shapes and execution. Evaluate accuracy on representative
images, respect each model's input constraints and check its license before
redistribution.

| Model | Tested settings |
| --- | --- |
| [YOLOv9-C](https://huggingface.co/Xenova/yolov9-c) | `model_quantized.onnx`, `LoadObjectDetector`, 640×640, output `[N,6]` |
| [Swin2SR](https://huggingface.co/Xenova/swin2SR-lightweight-x2-64) | `model.onnx`, `Enhance(image, &error, 64, 8)`, 2× enlargement |
| [MODNet](https://huggingface.co/Xenova/modnet) | `model_quantized.onnx`, 512×256, mean and stddev 0.5 per channel, `Segment` for a thresholded mask. `Matte` was also tested at 512×416 |
| [CLIP ViT-B/32](https://huggingface.co/Xenova/clip-vit-base-patch32) | `vision_model_quantized.onnx` and `text_model_quantized.onnx` with `OpenClipSearch`. Image input 224×224, output `image_embeds`, mean (0.48145466, 0.4578275, 0.40821073), stddev (0.26862954, 0.26130258, 0.27577711) |
| [Depth Anything V2 Small](https://huggingface.co/onnx-community/depth-anything-v2-small) | `model_quantized.onnx`, 518×518, mean (0.485, 0.456, 0.406), stddev (0.229, 0.224, 0.225) |

## Hardware acceleration

Install one official ONNX Runtime distribution into `third_party/prefix`
with `tools/build-deps/onnxruntime`. Choose `cuda` for NVIDIA, `directml`
for DirectML on Windows or `cpu` for processor inference. The installer
supports Windows x64 and Linux x64. CUDA requires compatible CUDA 12 and
cuDNN 9 libraries. DirectML requires DirectX 12. Supply model weights
separately. When changing distributions, configure the application in a
fresh build directory.

The following commands use DirectML on Windows. Set `XER_ORT_VARIANT` to
`cuda` or `cpu` for Linux.

```sh
cmake -S tools/build-deps/onnxruntime -B out/ort -DXER_ORT_VARIANT=directml
cmake --build out/ort --config Release --target onnxruntime
cmake -S tests/mve -B out/mve-ort -DXER_MVE_TEST_ORT=ON -DCMAKE_BUILD_TYPE=Release
cmake --build out/mve-ort --config Release
ctest --test-dir out/mve-ort -C Release --output-on-failure
```

```cpp
#include "content/mve/mve_engine.h"

void LoadModel(const std::string& path) {
    using namespace XER::MVE;
    InferenceOptions options;
    options.provider = InferenceProvider::Auto;
    options.device_id = 0;
    options.allow_cpu_fallback = true;
    VisionEngine engine(options);
    std::string error;
    if (!engine.LoadObjectDetector(path, &error)) return;
    const auto report = engine.Providers().objects;
    // report.selected names the primary provider.
    // report.failures lists earlier attempts and their error messages.
}
```

`Auto` tries CUDA, DirectML and CPU in that order. Explicit `Cuda` or
`DirectML` selection skips the other GPU provider. Set
`allow_cpu_fallback = false` to prevent both a separate CPU retry and
assignment of graph nodes to the CPU provider in an accelerated session.

Settings apply to all models opened by the engine. Each detector, both OCR
networks, the face mesh and the age estimator have separate reports. When
fallback is enabled, some operations can run on CPU. After a model has
loaded, execution errors go directly to the caller without a retry.

To verify a GPU, configure the tests with `-DXER_MVE_TEST_ORT=ON` and either
`-DXER_MVE_REQUIRE_PROVIDER=CUDA` or `-DXER_MVE_REQUIRE_PROVIDER=DirectML`.
The ReLU test graph must run without CPU fallback. Python 3 generates small
graphs in a temporary directory using the standard library. These tests
require no downloaded model weights.

For MVE's own CUDA kernels for resizing, perspective correction and inpainting,
use `-DENABLE_CUDA=ON` with a CUDA Toolkit that includes NVCC. These operations
are independent of the ONNX provider. A CPU path remains available without
a compiler or GPU. See Microsoft's requirements for
[CUDA](https://onnxruntime.ai/docs/execution-providers/CUDA-ExecutionProvider.html)
and [DirectML](https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html).

## Android and JNI

The [operation catalog](../../../src/jni/xer_catalog_api.cc) exposes the
`mve` module. Legacy `qrDecode`, `scanPhoto` and `scanGray` operations return
a single QR code. Use [`XerVision`](../../../tools/native/common-android/src/main/java/com/xer/nativesdk/XerVision.java)
for the Java API. See the [native SDK guide](../../../tools/native/README.md)
for QRCodeVision setup and device tests.

| Operation | Arguments | Result |
| --- | --- | --- |
| `analyzePhoto` | `inputPath` or `path` | `width`, `height`, `quality`, `qrCodes`, `barcode`, `document` |
| `analyzeGray` | `pixelsBase64`, `width`, `height` and optional `rowStride`, `pixelStride` | The same fields for a Y plane |
| `scanDocument` | `inputPath` and optional `outputPath`, `mode`, `quality` | `valid`, `confidence`, `corners` and saved page details |
| `capabilities` | Empty object | Available modes, formats and QR limit |

Both JSON analysis calls accept `qrLimit` from 0 to 16, `barcode` and
`document`. The Java `analyzeGray` method passes a byte array directly.
`XerVision.CameraStream` accepts a direct luma buffer. In document mode,
it maintains capture stability on the analysis thread. Mobile JNI runs
without desktop GPU providers. Model-based C++ APIs require the full MVE
target with ONNX Runtime enabled.

If the scanner cannot find a page, `scanDocument` returns `valid=false` and
leaves the output file untouched. Omit `outputPath` to request geometry only.

```java
JSONObject analysis = XerVision.analyzeGray(yPlane, width, height, rowStride, pixelStride);
JSONObject page = XerVision.scanDocument(inputPath, outputPath, "binary");
```

## Run the tests

From the XER root, use a C++23 compiler, CMake 3.21 or later and Ninja.

```sh
cmake -S tests/mve -B out/build/mve -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/build/mve
ctest --test-dir out/build/mve --output-on-failure
```

The standalone smoke test compiles MVE and XER's ONNX session wrapper without
ONNX Runtime. It checks tensor decoding and the order of image search results.
With `XER_MVE_TEST_ORT=ON`, Python generates small ONNX graphs and a local
CLIP vocabulary to test both encoders, label caching and gallery updates
without downloading model weights. The full build
also provides `XER_Mve_Smoke` with `BUILD_TESTING=ON`. Testing real model
inference, capture devices and GPU execution requires the corresponding
models and hardware.

## References

MVE uses XER's APIs and has no runtime dependency on OpenCV or ZXing.
The following references describe the formats and algorithms.

- [ZXing multi-QR detection](https://github.com/zxing/zxing/blob/master/core/src/main/java/com/google/zxing/multi/qrcode/detector/MultiFinderPatternFinder.java), [EAN-8](https://github.com/zxing/zxing/blob/master/core/src/main/java/com/google/zxing/oned/EAN8Reader.java), [Code 128](https://github.com/zxing/zxing/blob/master/core/src/main/java/com/google/zxing/oned/Code128Reader.java)
- [Wikipedia on Code 128](https://en.wikipedia.org/wiki/Code_128), [EAN-8](https://en.wikipedia.org/wiki/EAN-8), [QR codes](https://en.wikipedia.org/wiki/QR_code) and [Otsu's method](https://en.wikipedia.org/wiki/Otsu%27s_method)
- [scikit-image Sauvola thresholding](https://github.com/scikit-image/scikit-image/blob/v0.25.2/skimage/filters/thresholding.py)
- [YOLOv5](https://github.com/ultralytics/yolov5/blob/master/utils/general.py), [Ultralytics output formats](https://github.com/ultralytics/ultralytics/blob/main/ultralytics/utils/nms.py), [InsightFace landmark decoding](https://github.com/deepinsight/insightface/blob/master/python-package/insightface/model_zoo/retinaface.py)
- [PaddleOCR DB postprocessing](https://github.com/PaddlePaddle/PaddleOCR/blob/main/ppocr/postprocess/db_postprocess.py), [RapidOCR with PP-OCRv4](https://pypi.org/project/rapidocr-onnxruntime/1.4.4/)
- [Linux kernel documentation on V4L2 streaming](https://docs.kernel.org/userspace-api/media/v4l/mmap.html)
