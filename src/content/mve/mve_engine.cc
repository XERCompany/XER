#include "mve_engine.h"
#include "mve_preprocess.h"

namespace XER::MVE {

VisionEngine::VisionEngine() = default;
VisionEngine::~VisionEngine() = default;

bool VisionEngine::LoadObjectDetector(const std::string& onnx_path, std::string* error_out) {
    return object_detector_.Load(onnx_path, error_out);
}

bool VisionEngine::LoadFaceDetector(const std::string& onnx_path, std::string* error_out) {
    return face_detector_.Load(onnx_path, error_out);
}

bool VisionEngine::LoadFaceMesh(const std::string& onnx_path, std::string* error_out) {
    return face_mesh_.Load(onnx_path, error_out);
}

bool VisionEngine::LoadAgeEstimator(const std::string& onnx_path, std::string* error_out) {
    return age_estimator_.Load(onnx_path, error_out);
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

VisionAnalysis VisionEngine::AnalyzePhoto(const RgbaImage& image) {
    VisionAnalysis analysis;
    const GrayImage gray = RgbaToGray(image);
    analysis.qr = DecodeQr(gray);
    analysis.barcode = DecodeBarcode(gray);
    analysis.document = DetectDocumentQuad(gray);
    if (object_detector_.IsLoaded()) {
        analysis.objects = object_detector_.Detect(image);
        analysis.objects_enabled = true;
    }
    if (face_detector_.IsLoaded()) {
        analysis.faces = face_detector_.Detect(image);
        analysis.faces_enabled = true;
    }
    return analysis;
}

bool VisionEngine::OpenCamera(int device_index, std::string* error_out) {
    return camera_.Open(device_index, 1280, 720, error_out);
}

void VisionEngine::CloseCamera() {
    camera_.Close();
    tracker_.Reset();
}

bool VisionEngine::CameraOpen() const {
    return camera_.IsOpen();
}

VisionEngine::LiveFrame VisionEngine::PumpCamera(bool extract_meshes, std::string* error_out) {
    LiveFrame frame;
    if (!camera_.GrabFrame(frame.image, error_out)) {
        return frame;
    }
    frame.valid = true;
    if (face_detector_.IsLoaded()) {
        const std::vector<FaceBox> detections = face_detector_.Detect(frame.image, 0.5f, nullptr);
        frame.tracked_faces = tracker_.Update(detections);
        if (extract_meshes && face_mesh_.IsLoaded()) {
            for (const TrackedFace& track : frame.tracked_faces) {
                if (track.frames_since_seen == 0) {
                    frame.meshes.push_back(face_mesh_.Extract(frame.image, track.box, nullptr));
                }
            }
        }
    }
    // Document detection on live frames is cheap enough at 720p.
    frame.document = DetectDocumentQuad(RgbaToGray(frame.image));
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
