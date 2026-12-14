#pragma once

// Face template extraction, encrypted serialization (.csonf), and comparison.
//
// The template distills a dense face mesh (468+ landmarks) into a compact
// pose/scale-invariant geometric signature: normalized inter-landmark
// distances and angles over stable reference triangles. Serialization:
//
//   mesh landmarks -> geometric features -> JSON -> AES-256-CBC encrypt with
//   PBKDF2-derived key -> .csonf container (magic + salt + iv + tag + payload)
//
// Comparison decrypts a .csonf and scores each feature dimension against a
// live template, producing a per-feature breakdown plus a total similarity.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace XER::MVE {

struct FaceLandmark {
    float x = 0.0f;  // image coordinates or normalized [0,1]
    float y = 0.0f;
    float z = 0.0f;
};

struct FaceTemplate {
    // Named geometric features (key = feature name, value = normalized
    // measurement). Names are stable across versions, e.g. "eye_aspect_l",
    // "nose_bridge_ratio", "jaw_width_ratio".
    std::map<std::string, float> features;
    int source_landmark_count = 0;
    bool valid = false;
};

// Extract the geometric template from 468-point MediaPipe-style landmarks.
// Indices follow the canonical mesh topology (nose tip 1, eye corners
// 33/263/133/362, mouth 61/291/13/14, jawline 152, forehead 10, chin 152...).
// Pose variation is normalized out by scaling all distances relative to the
// inter-ocular distance.
FaceTemplate ExtractFaceTemplate(const std::vector<FaceLandmark>& landmarks);

// JSON serialization of the plaintext template.
std::string TemplateToJson(const FaceTemplate& tpl);
bool TemplateFromJson(const std::string& json, FaceTemplate& out);

// .csonf container: "XCSONF01" magic || salt(16) || iv(16) || sha256 tag(32)
// of plaintext || AES-256-CBC ciphertext of the JSON.
// The key is derived with PBKDF2-HMAC-SHA256 (100k iterations).
bool SaveFaceTemplateCsonf(const FaceTemplate& tpl, const std::string& password,
                           const std::string& path);
bool LoadFaceTemplateCsonf(const std::string& path, const std::string& password,
                           FaceTemplate& out);

// In-memory encode/decode (same format, no filesystem).
std::vector<uint8_t> EncodeFaceTemplateCsonf(const FaceTemplate& tpl, const std::string& password);
bool DecodeFaceTemplateCsonf(const std::vector<uint8_t>& blob, const std::string& password,
                             FaceTemplate& out);

struct FaceComparison {
    float similarity = 0.0f;  // 0..1, 1 = identical geometry
    bool likely_same_person = false;
    // Per-feature deviation: key -> |a-b| normalized. Populated for the
    // dimensions that differ most, worst first.
    std::vector<std::pair<std::string, float>> worst_deviations;
};

// Compare two templates feature by feature. `threshold` is the similarity
// above which likely_same_person is set (typical 0.85).
FaceComparison CompareFaceTemplates(const FaceTemplate& a, const FaceTemplate& b,
                                    float threshold = 0.85f);

}  // namespace XER::MVE
