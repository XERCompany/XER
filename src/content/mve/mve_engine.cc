#include "mve_engine.h"
#include "mve_preprocess.h"

#include <cmath>
#include <utility>

namespace XER::MVE {

VisionEngine::VisionEngine() = default;
VisionEngine::VisionEngine(InferenceOptions options) : inference_(options) {}
VisionEngine::~VisionEngine() = default;

ModelProviders VisionEngine::Providers() const {
    ModelProviders result;
    result.objects = object_detector_.Providers();
    result.faces = face_detector_.Providers();
    result.mesh = face_mesh_.Providers();
    result.age = age_estimator_.Providers();
    if (nsfw_) result.nsfw = nsfw_->Providers();
    if (captioner_) {
        result.caption_encoder = captioner_->EncoderProvider();
        result.caption_decoder = captioner_->DecoderProvider();
    }
    if (ocr_) {
        result.text_detector = ocr_->DetectorProviders();
        result.text_recognizer = ocr_->RecognizerProviders();
    }
    return result;
}

bool VisionEngine::LoadObjectDetector(const std::string& onnx_path, std::string* error_out) {
    object_tracker_.Reset();
    return object_detector_.Load(onnx_path, error_out, inference_);
}

bool VisionEngine::LoadFaceDetector(const std::string& onnx_path, std::string* error_out) {
    return face_detector_.Load(onnx_path, error_out, inference_);
}

bool VisionEngine::LoadFaceMesh(const std::string& onnx_path, std::string* error_out) {
    return face_mesh_.Load(onnx_path, error_out, inference_);
}

bool VisionEngine::LoadAgeEstimator(const std::string& onnx_path, std::string* error_out) {
    return age_estimator_.Load(onnx_path, error_out, inference_);
}

bool VisionEngine::LoadNsfwFilter(const std::string& path, std::string* error) {
    if (error) error->clear();
    auto candidate = std::make_unique<ImageModel>();
    ImageModelOptions options;
    options.mean.fill(0.5f);
    options.stddev.fill(0.5f);
    options.output = "logits";
    options.dynamic_width = options.dynamic_height = 224;
    if (!candidate->Load(path, inference_, options, error)) return false;
    AI::Onnx::TensorView output;
    if (!candidate->Run(RgbaImage(224, 224), output, error)) return false;
    if (output.dims != std::vector<int64_t>{1, 2}) {
        if (error) *error = "expected [1,2] NSFW logits in normal, nsfw order";
        return false;
    }
    nsfw_ = std::move(candidate);
    return true;
}

NsfwResult VisionEngine::CheckNsfw(const RgbaImage& image, float threshold) {
    NsfwResult result;
    if (!nsfw_) result.error = "NSFW filter not loaded";
    else if (!(threshold > 0 && threshold <= 1)) result.error = "invalid NSFW threshold";
    if (!result.error.empty()) return result;
    AI::Onnx::TensorView output;
    if (!nsfw_->Run(image, output, &result.error)) return result;
    if (output.dims != std::vector<int64_t>{1, 2}) {
        result.error = "unexpected NSFW logits";
        return result;
    }
    // Stable two-class softmax, including for large finite logits.
    const double delta = static_cast<double>(output.data[1]) - output.data[0];
    const double e = std::exp(-std::abs(delta));
    result.score = static_cast<float>((delta >= 0 ? 1.0 : e) / (1.0 + e));
    result.allowed = result.score < threshold;
    return result;
}

bool VisionEngine::LoadCaptioner(const std::string& encoder, const std::string& decoder,
                                  const std::string& vocabulary, std::string* error_out) {
    auto model = ImageCaptioner::Open(encoder, decoder, vocabulary, inference_, error_out);
    if (!model) return false;
    captioner_ = std::move(model);
    return true;
}

CaptionResult VisionEngine::DescribeImage(const RgbaImage& image, int max_tokens) {
    if (!captioner_) return CaptionResult::Failure("caption models not loaded");
    return captioner_->Describe(image, max_tokens);
}

OcrResult VisionEngine::ReadText(const RgbaImage& image) {
    if (!ocr_ || !ocr_->Ready()) return {{}, "ocr models not loaded"};
    return ocr_->Recognize(image);
}

QrResult VisionEngine::ScanQr(const RgbaImage& image) {
    return DecodeQr(RgbaToGray(image));
}

BarcodeResult VisionEngine::ScanBarcode(const RgbaImage& image) {
    return DecodeBarcode(RgbaToGray(image));
}

DocumentQuad VisionEngine::ScanDocument(const RgbaImage& image) {
    return DetectDocumentQuad(RgbaToGray(image));
}

RgbaImage VisionEngine::RectifyDocument(const RgbaImage& image, const DocumentQuad& quad) {
    return ExtractDocument(image, quad);
}

std::vector<Detection> VisionEngine::DetectObjects(const RgbaImage& image, std::string* error_out) {
    if (!object_detector_.IsLoaded()) {
        if (error_out) {
            *error_out = "object detector model not loaded";
        }
        return {};
    }
    return object_detector_.Detect(image, {}, error_out);
}

std::vector<FaceBox> VisionEngine::DetectFaces(const RgbaImage& image, std::string* error_out) {
    if (!face_detector_.IsLoaded()) {
        if (error_out) {
            *error_out = "face detector model not loaded";
        }
        return {};
    }
    return face_detector_.Detect(image, 0.5f, error_out);
}

FaceMeshResult VisionEngine::ExtractFaceMesh(const RgbaImage& image, const FaceBox& face,
                                             std::string* error_out) {
    if (!face_mesh_.IsLoaded()) {
        if (error_out) {
            *error_out = "face mesh model not loaded";
        }
        return {};
    }
    return face_mesh_.Extract(image, face, error_out);
}

float VisionEngine::EstimateAge(const RgbaImage& image, const FaceBox& face, std::string* error_out) {
    if (!age_estimator_.IsLoaded()) {
        if (error_out) {
            *error_out = "age estimator model not loaded";
        }
        return -1.0f;
    }
    return age_estimator_.EstimateAge(image, face, error_out);
}

FaceTemplate VisionEngine::EnrollFace(const RgbaImage& image, std::string* error_out) {
    const std::vector<FaceBox> faces = DetectFaces(image, error_out);
    if (faces.empty()) {
        return {};
    }
    // Enroll the largest (most prominent) face.
    const FaceBox* biggest = &faces[0];
    float biggest_area = 0.0f;
    for (const FaceBox& f : faces) {
        const float area = (f.x1 - f.x0) * (f.y1 - f.y0);
        if (area > biggest_area) {
            biggest_area = area;
            biggest = &f;
        }
    }
    const FaceMeshResult mesh = ExtractFaceMesh(image, *biggest, error_out);
    if (!mesh.valid) {
        return {};
    }
    return ExtractFaceTemplate(mesh.landmarks);
}

FaceComparison VisionEngine::VerifyFace(const RgbaImage& image, const std::string& csonf_path,
                                        const std::string& password, std::string* error_out) {
    FaceComparison result;
    FaceTemplate stored;
    if (!LoadFaceTemplateCsonf(csonf_path, password, stored)) {
        if (error_out) {
            *error_out = "cannot decrypt template (wrong password or corrupted file)";
        }
        return result;
    }
    const FaceTemplate live = EnrollFace(image, error_out);
    if (!live.valid) {
        return result;
    }
    return CompareFaceTemplates(live, stored);
}

std::unique_ptr<ImageModel> VisionEngine::OpenImageModel(const std::string& path,
        const ImageModelOptions& options, std::string* error_out) const {
    auto model = std::make_unique<ImageModel>();
    if (!model->Load(path, inference_, options, error_out)) return {};
    return model;
}

std::unique_ptr<ClipSearch> VisionEngine::OpenClipSearch(const ClipModelFiles& files,
                                                          std::string* error_out) const {
    return ClipSearch::Open(files, inference_, error_out);
}

bool VisionEngine::LoadOcr(const std::string& detector, const std::string& recognizer,
                           const std::string& dictionary, std::string* error_out) {
    auto engine = std::make_unique<OcrEngine>();
    if (!engine->LoadDetector(detector, error_out, inference_) ||
        !engine->LoadRecognizer(recognizer, dictionary, error_out, inference_)) return false;
    ocr_ = std::move(engine);
    return true;
}

VisionAnalysis VisionEngine::AnalyzePhoto(const RgbaImage& image) {
    return AnalyzePhoto(image, {});
}

VisionAnalysis VisionEngine::AnalyzePhoto(const RgbaImage& image, const AnalysisOptions& options) {
    auto analysis = AnalyzeGray(RgbaToGray(image), options);
    if (!analysis.quality.valid) return analysis;
    if (options.objects && object_detector_.IsLoaded()) {
        analysis.objects_enabled = true;
        analysis.objects = object_detector_.Detect(image, options.detector, &analysis.object_error);
    }
    if (options.faces && face_detector_.IsLoaded()) {
        analysis.faces_enabled = true;
        analysis.faces = face_detector_.Detect(image, 0.5f, &analysis.face_error);
    }
    if (options.ocr && ocr_ && ocr_->Ready()) {
        analysis.ocr_enabled = true;
        analysis.ocr = ReadText(image);
    }
    return analysis;
}

bool VisionEngine::OpenCamera(int device_index, std::string* error_out) {
    ResetTracking();
    return camera_.Open(device_index, 1280, 720, error_out);
}

void VisionEngine::CloseCamera() {
    camera_.Close();
    ResetTracking();
}

void VisionEngine::ResetTracking() {
    last_pts_.reset();
    last_sequence_.reset();
    last_width_ = last_height_ = 0;
    capture_.Reset();
    object_tracker_.Reset();
    tracker_.Reset();
}

bool VisionEngine::CameraOpen() const {
    return camera_.IsOpen();
}

VisionEngine::LiveFrame VisionEngine::PumpCamera(bool extract_meshes, std::string* error_out) {
    LiveOptions options;
    options.extract_meshes = extract_meshes;
    return PumpCamera(options, error_out);
}

VisionEngine::LiveFrame VisionEngine::PumpCamera(const LiveOptions& options, std::string* error_out) {
    RgbaImage image;
    if (!camera_.GrabFrame(image, error_out)) return {};
    return ProcessFrame(std::move(image), options);
}

VisionEngine::LiveFrame VisionEngine::ProcessFrame(RgbaImage image, const LiveOptions& options) {
    return ProcessTimedFrame(std::move(image), options, {}, {});
}

VisionEngine::LiveFrame VisionEngine::ProcessTimedFrame(RgbaImage image, const LiveOptions& options,
                                                       std::optional<int64_t> pts,
                                                       std::optional<uint64_t> sequence) {
    LiveFrame frame;
    if (!image.Valid()) {
        ResetTracking();
        return frame;
    }
    if (image.width != last_width_ || image.height != last_height_ ||
        (pts && last_pts_ && *pts < *last_pts_) ||
        (sequence && last_sequence_ && *sequence < *last_sequence_)) {
        ResetTracking();
    } else if (sequence && *sequence != 0 && sequence == last_sequence_) {
        // PollFrame can return the same published frame more than once.
        // Never count it toward automatic capture or discard the track.
        return frame;
    }
    last_width_ = image.width;
    last_height_ = image.height;
    // Compare against the last known time even across an untimestamped frame.
    if (pts) last_pts_ = pts;
    last_sequence_ = sequence;
    frame.pts_us = pts;
    frame.source_sequence = sequence;
    auto analysis = AnalyzePhoto(image, options.analysis);
    frame.valid = true;
    frame.quality = analysis.quality;
    frame.capture = capture_.Update(analysis, image.width, image.height, options.capture);
    frame.document = analysis.document;
    frame.qr_codes = std::move(analysis.qr_codes);
    frame.barcode = std::move(analysis.barcode);
    frame.objects = std::move(analysis.objects);
    frame.ocr = std::move(analysis.ocr);
    frame.object_error = std::move(analysis.object_error);
    frame.face_error = std::move(analysis.face_error);
    if (options.track_objects && analysis.objects_enabled && frame.object_error.empty()) {
        object_tracker_.Update(frame.objects, image.width, image.height);
    } else {
        object_tracker_.Reset();
    }
    if (analysis.faces_enabled) {
        frame.tracked_faces = tracker_.Update(analysis.faces);
        if (options.extract_meshes && face_mesh_.IsLoaded()) {
            for (const TrackedFace& track : frame.tracked_faces) {
                frame.meshes.push_back(track.frames_since_seen == 0
                    ? face_mesh_.Extract(image, track.box, nullptr) : FaceMeshResult{});
            }
        }
    } else {
        tracker_.Reset();
    }
    frame.image = std::move(image);
    return frame;
}

DocumentQuad VisionEngine::SnapUserQuad(const RgbaImage& image, const DocumentQuad& user_quad) const {
    if (!image.Valid() || !user_quad.valid) {
        return user_quad;
    }
    const GrayImage gray = RgbaToGray(image);
    const GrayImage blurred = GaussianBlur(gray, 1.2f);
    const GrayImage edges = CannyEdges(blurred, 40.0f, 100.0f);
    return SnapQuadToEdges(edges, user_quad, 32.0f);
}

void VisionEngine::DrawOverlays(LiveFrame& frame) const {
    if (!frame.valid) {
        return;
    }
    if (frame.document.valid) {
        DrawDocumentFrame(frame.image, frame.document, frame_r, frame_g, frame_b, 2, true);
    }
    for (const auto& code : frame.qr_codes) {
        DrawPolyline(frame.image, code.corners, 4, true, 255, 210, 0, 2);
    }
    for (const auto& line : frame.ocr.lines) {
        DrawPolyline(frame.image, line.corners, 4, true, 100, 230, 60);
    }
    for (const auto& object : frame.objects) {
        const float box[][2] = {{object.x0, object.y0}, {object.x1, object.y0},
                                {object.x1, object.y1}, {object.x0, object.y1}};
        DrawPolyline(frame.image, box, 4, true, 230, 90, 165);
    }
    if (frame.barcode.valid) {
        const auto& b = frame.barcode;
        const float dx = b.vertical ? 0 : b.half_width, dy = b.vertical ? b.half_width : 0;
        const float axis[][2] = {{b.center_x - dx, b.center_y - dy}, {b.center_x + dx, b.center_y + dy}};
        DrawPolyline(frame.image, axis, 2, false, 255, 210, 0, 2);
    }
    for (const TrackedFace& face : frame.tracked_faces) {
        float box[4][2] = {{face.box.x0, face.box.y0}, {face.box.x1, face.box.y0},
                           {face.box.x1, face.box.y1}, {face.box.x0, face.box.y1}};
        DrawPolyline(frame.image, box, 4, true, 60, 160, 255, 1);
    }
    for (const FaceMeshResult& mesh : frame.meshes) {
        for (const FaceLandmark& lm : mesh.landmarks) {
            const int x = static_cast<int>(lm.x);
            const int y = static_cast<int>(lm.y);
            if (x >= 0 && y >= 0 && x < frame.image.width && y < frame.image.height) {
                uint8_t* p = frame.image.Pixel(x, y);
                p[0] = 255;
                p[1] = 120;
                p[2] = 40;
            }
        }
    }
}

}  // namespace XER::MVE
