#pragma once

// MegaVisionEye engine facade — one entry point tying every capability
// together: symbology decoding, document scanning, object detection, face
// analysis with mesh/templates/age, and camera-driven live tracking.
//
// AnalyzePhoto is stateless. ProcessFrame accepts external video streams.
// ResetTracking between sources or after seeking in a video.

#include "mve_analysis.h"
#include "mve_camera.h"
#include "mve_caption.h"
#include "mve_clip.h"
#include "mve_image_model.h"

#include <optional>

namespace video { class Frame; class FrameSource; }
namespace XER::Content::Video { struct VideoFrame; }
namespace XER::Media { struct DecodedFrame; }

namespace XER::MVE {

// A rejected or failed result must never be used to release a preview.
struct NsfwResult {
    bool allowed = false;
    float score = 0;
    std::string error;
};

struct LiveOptions {
    // Keep continuous scanning lightweight. Opt into codes and OCR as needed.
    AnalysisOptions analysis = [] {
        AnalysisOptions options;
        options.qr_limit = 0;
        options.barcode = options.ocr = false;
        return options;
    }();
    CaptureOptions capture;
    bool extract_meshes = true;
    bool track_objects = true;
};

class VisionEngine {
public:
    VisionEngine();
    explicit VisionEngine(InferenceOptions options);

    // Inspect model-specific registration failures even after a successful fallback.
    ModelProviders Providers() const;
    ~VisionEngine();
    VisionEngine(const VisionEngine&) = delete;
    VisionEngine& operator=(const VisionEngine&) = delete;

    // ---- Model management -------------------------------------------------
    // AI capabilities unlock as models are loaded. All paths are local ONNX
    // files; missing models never break classical features (QR/barcodes/
    // documents work without any AI runtime).
    bool LoadObjectDetector(const std::string& onnx_path, std::string* error_out = nullptr);
    bool LoadFaceDetector(const std::string& onnx_path, std::string* error_out = nullptr);
    bool LoadFaceMesh(const std::string& onnx_path, std::string* error_out = nullptr);
    bool LoadAgeEstimator(const std::string& onnx_path, std::string* error_out = nullptr);

    // Open a separate image-to-image or embedding model with this engine's
    // provider policy. The handle can outlive the engine.
    std::unique_ptr<ImageModel> OpenImageModel(const std::string& path,
        const ImageModelOptions& options = {}, std::string* error_out = nullptr) const;

    // Search photos with natural language or rank user-supplied labels.
    // The handle inherits the engine's provider policy and owns its gallery.
    std::unique_ptr<ClipSearch> OpenClipSearch(const ClipModelFiles& files,
                                               std::string* error_out = nullptr) const;

    // Both models and the dictionary are replaced together on success.
    bool LoadOcr(const std::string& detector, const std::string& recognizer,
                 const std::string& dictionary, std::string* error_out = nullptr);

    // Two-class ViT export, logits in [normal, nsfw] order. Validate the
    // output on a blank image before replacing the previous model.
    bool LoadNsfwFilter(const std::string& path, std::string* error = nullptr);
    NsfwResult CheckNsfw(const RgbaImage& image, float threshold = 0.5f);

    // A failed replacement leaves the previous captioner intact.
    bool LoadCaptioner(const std::string& encoder, const std::string& decoder,
                       const std::string& vocabulary, std::string* error_out = nullptr);

    // Captioning is opt-in and never runs inside the live camera loop.
    CaptionResult DescribeImage(const RgbaImage& image, int max_tokens = 24);

    // ---- One-shot image analysis -------------------------------------------
    // Run only OCR. For a photographed document pass PrepareDocument's result.
    OcrResult ReadText(const RgbaImage& image);
    QrResult ScanQr(const RgbaImage& image);
    BarcodeResult ScanBarcode(const RgbaImage& image);
    DocumentQuad ScanDocument(const RgbaImage& image);
    RgbaImage RectifyDocument(const RgbaImage& image, const DocumentQuad& quad);
    std::vector<Detection> DetectObjects(const RgbaImage& image, std::string* error_out = nullptr);

    // ---- Face analysis -------------------------------------------------------
    std::vector<FaceBox> DetectFaces(const RgbaImage& image, std::string* error_out = nullptr);
    FaceMeshResult ExtractFaceMesh(const RgbaImage& image, const FaceBox& face,
                                   std::string* error_out = nullptr);
    float EstimateAge(const RgbaImage& image, const FaceBox& face, std::string* error_out = nullptr);
    // Convenience: detect -> mesh -> template in one call. Empty template
    // (valid=false) when no face or models missing.
    FaceTemplate EnrollFace(const RgbaImage& image, std::string* error_out = nullptr);
    // Compare a live image against a stored .csonf template.
    FaceComparison VerifyFace(const RgbaImage& image, const std::string& csonf_path,
                              const std::string& password, std::string* error_out = nullptr);

    // Everything at once for a photo.
    VisionAnalysis AnalyzePhoto(const RgbaImage& image);

    VisionAnalysis AnalyzePhoto(const RgbaImage& image, const AnalysisOptions& options);

    // ---- Live camera ----------------------------------------------------------
    bool OpenCamera(int device_index, std::string* error_out = nullptr);
    void CloseCamera();
    bool CameraOpen() const;

    struct LiveFrame {
        RgbaImage image;
        std::vector<TrackedFace> tracked_faces;
        std::vector<FaceMeshResult> meshes;  // parallel to tracked_faces where extracted
        DocumentQuad document;
        bool valid = false;
        FrameQuality quality;
        CaptureState capture;
        std::vector<QrResult> qr_codes;
        BarcodeResult barcode;
        std::vector<Detection> objects;
        OcrResult ocr;
        std::string object_error;
        std::string face_error;
        // Video inputs only. A missing timestamp is distinct from time zero.
        std::optional<int64_t> pts_us;
        std::optional<uint64_t> source_sequence;
    };
    // Grab and analyze one camera frame. Tracking state persists across calls.
    LiveFrame PumpCamera(bool extract_meshes = true, std::string* error_out = nullptr);

    LiveFrame PumpCamera(const LiveOptions& options, std::string* error_out = nullptr);
    LiveFrame ProcessFrame(RgbaImage image, const LiveOptions& options = {});
    // These calls never mutate a decoder's pixels. Use one engine per stream
    // and reset it when changing sources or seeking forward.
    LiveFrame ProcessVideoFrame(const video::Frame& frame, const LiveOptions& options = {});
    // Repeated VideoSession polls (same nonzero sequence) return an invalid
    // LiveFrame without advancing or clearing tracking.
    LiveFrame ProcessVideoFrame(const Content::Video::VideoFrame& frame, const LiveOptions& options = {});
    LiveFrame ProcessVideoFrame(const Media::DecodedFrame& frame, const LiveOptions& options = {});
    // Pull one frame from an open source. EOF, read failure or invalid input
    // returns an invalid LiveFrame and clears the tracking history.
    LiveFrame PumpVideo(video::FrameSource& source, const LiveOptions& options = {});
    void ResetTracking();

    // ---- Preview overlays -------------------------------------------------
    // User-selected document frame color (default cyan-green). Per the MVE
    // spec the user picks the frame color; the camera pipeline snaps the
    // frame to the detected sheet and renders it with these colors.
    void SetDocumentFrameColor(uint8_t r, uint8_t g, uint8_t b) {
        frame_r = r; frame_g = g; frame_b = b;
    }
    // Snap a user-dragged document frame to the nearest strong edges in the
    // image — the camera/photo flow where the user roughly positions the
    // colored frame and the system fits it precisely to the sheet.
    DocumentQuad SnapUserQuad(const RgbaImage& image, const DocumentQuad& user_quad) const;

    // Draw all overlays for a live frame into its image: document frame in
    // the user color (snapped to edges), tracked face boxes, mesh
    // landmark points, detection boxes.
    void DrawOverlays(LiveFrame& frame) const;

private:
    LiveFrame ProcessTimedFrame(RgbaImage image, const LiveOptions& options,
                                std::optional<int64_t> pts, std::optional<uint64_t> sequence);
    std::optional<int64_t> last_pts_;
    std::optional<uint64_t> last_sequence_;
    int last_width_ = 0, last_height_ = 0;
    uint8_t frame_r = 0, frame_g = 230, frame_b = 180;
    InferenceOptions inference_;
    ObjectDetector object_detector_;
    FaceDetector face_detector_;
    FaceMesh face_mesh_;
    AgeEstimator age_estimator_;
    FaceTracker tracker_;
    ObjectTracker object_tracker_;
    CameraCapture camera_;
    DocumentCapture capture_;
    std::unique_ptr<OcrEngine> ocr_;
    std::unique_ptr<ImageCaptioner> captioner_;
    std::unique_ptr<ImageModel> nsfw_;
};

}  // namespace XER::MVE
