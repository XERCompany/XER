#pragma once

// MegaVisionEye engine facade — one entry point tying every capability
// together: symbology decoding, document scanning, object detection, face
// analysis with mesh/templates/age, and camera-driven live tracking.
//
// Usage pattern for photos: load the image, call Analyze* one-shot methods.
// Usage pattern for cameras: open the camera, pump Frames() in a loop and
// read the tracked overlays. Face tracking activates only while a camera is
// connected, by design.

#include "mve_barcode.h"
#include "mve_camera.h"
#include "mve_detect.h"
#include "mve_document.h"
#include "mve_face.h"
#include "mve_face_template.h"
#include "mve_qr.h"

#include <memory>
#include <string>
#include <vector>

namespace XER::MVE {

struct VisionAnalysis {
    QrResult qr;
    BarcodeResult barcode;
    DocumentQuad document;
    std::vector<Detection> objects;
    std::vector<FaceBox> faces;
    bool objects_enabled = false;
    bool faces_enabled = false;
};

class VisionEngine {
public:
    VisionEngine();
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

    // ---- One-shot image analysis -------------------------------------------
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
    };
    // Grab and analyze one camera frame. Tracking state persists across calls.
    LiveFrame PumpCamera(bool extract_meshes = true, std::string* error_out = nullptr);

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
    // the user color (snapped to edges), tracked face boxes with ids, mesh
    // landmark points, detection boxes.
    void DrawOverlays(LiveFrame& frame) const;

private:
    uint8_t frame_r = 0, frame_g = 230, frame_b = 180;
    ObjectDetector object_detector_;
    FaceDetector face_detector_;
    FaceMesh face_mesh_;
    AgeEstimator age_estimator_;
    FaceTracker tracker_;
    CameraCapture camera_;
};

}  // namespace XER::MVE
