#include "mve_face_template.h"

#include "mve_crypto.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace XER::MVE {

namespace {

float Dist(const FaceLandmark& a, const FaceLandmark& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

// MediaPipe canonical landmark indices used for the geometric signature.
// These are specification facts of the public mesh topology.
constexpr int kNoseTip = 1;
constexpr int kForehead = 10;
constexpr int kLeftEyeOuter = 33;
constexpr int kLeftEyeInner = 133;
constexpr int kRightEyeInner = 362;
constexpr int kRightEyeOuter = 263;
constexpr int kLeftEyeTop = 159;
constexpr int kLeftEyeBottom = 145;
constexpr int kRightEyeTop = 386;
constexpr int kRightEyeBottom = 374;
constexpr int kMouthLeft = 61;
constexpr int kMouthRight = 291;
constexpr int kMouthTop = 13;
constexpr int kMouthBottom = 14;
constexpr int kChin = 152;
constexpr int kLeftCheek = 234;
constexpr int kRightCheek = 454;
constexpr int kNoseBridge = 6;
constexpr int kLeftBrowInner = 107;
constexpr int kRightBrowInner = 336;
constexpr int kLeftBrowOuter = 70;
constexpr int kRightBrowOuter = 300;
constexpr int kNoseLeft = 98;
constexpr int kNoseRight = 327;

}  // namespace

FaceTemplate ExtractFaceTemplate(const std::vector<FaceLandmark>& landmarks) {
    FaceTemplate tpl;
    if (landmarks.size() < 455) {
        return tpl;
    }
    auto at = [&](int i) -> const FaceLandmark& { return landmarks[static_cast<size_t>(i)]; };

    // Inter-ocular distance is the normalization reference: invariant to
    // camera distance and roughly invariant to expression.
    const float iod = Dist(at(kLeftEyeInner), at(kRightEyeInner));
    if (iod < 1e-6f) {
        return tpl;
    }
    auto ratio = [&](int i, int j) {
        return Dist(at(i), at(j)) / iod;
    };
    auto& f = tpl.features;
    // Eye geometry.
    f["eye_width_l"] = ratio(kLeftEyeOuter, kLeftEyeInner);
    f["eye_width_r"] = ratio(kRightEyeOuter, kRightEyeInner);
    f["eye_aspect_l"] = Dist(at(kLeftEyeTop), at(kLeftEyeBottom)) /
                        std::max(1e-6f, Dist(at(kLeftEyeOuter), at(kLeftEyeInner)));
    f["eye_aspect_r"] = Dist(at(kRightEyeTop), at(kRightEyeBottom)) /
                        std::max(1e-6f, Dist(at(kRightEyeOuter), at(kRightEyeInner)));
    // Nose geometry.
    f["nose_length"] = ratio(kNoseBridge, kNoseTip);
    f["nose_width"] = ratio(kNoseLeft, kNoseRight);
    f["nose_to_mouth"] = ratio(kNoseTip, kMouthTop);
    // Mouth geometry.
    f["mouth_width"] = ratio(kMouthLeft, kMouthRight);
    f["mouth_aspect"] = Dist(at(kMouthTop), at(kMouthBottom)) /
                        std::max(1e-6f, Dist(at(kMouthLeft), at(kMouthRight)));
    // Jaw and face outline.
    f["jaw_width"] = ratio(kLeftCheek, kRightCheek);
    f["face_length"] = ratio(kForehead, kChin);
    f["chin_to_mouth"] = ratio(kMouthBottom, kChin);
    // Brows.
    f["brow_span"] = ratio(kLeftBrowInner, kRightBrowInner);
    f["brow_width_l"] = ratio(kLeftBrowOuter, kLeftBrowInner);
    f["brow_width_r"] = ratio(kRightBrowOuter, kRightBrowInner);
    f["brow_eye_gap_l"] = ratio(kLeftBrowInner, kLeftEyeTop);
    f["brow_eye_gap_r"] = ratio(kRightBrowInner, kRightEyeTop);
    // Cross-face proportions (expression-invariant structure).
    f["eye_to_eye_mouth_ratio"] = ratio(kLeftEyeInner, kMouthTop) / std::max(1e-6f, ratio(kRightEyeInner, kMouthTop));
    f["nose_eye_vertical"] = ratio(kNoseTip, kLeftEyeInner) / std::max(1e-6f, ratio(kNoseTip, kRightEyeInner));

    tpl.source_landmark_count = static_cast<int>(landmarks.size());
    tpl.valid = true;
    return tpl;
}

std::string TemplateToJson(const FaceTemplate& tpl) {
    std::string json = "{\"mve_face_template\":1,\"landmarks\":" + std::to_string(tpl.source_landmark_count) +
                       ",\"features\":{";
    bool first = true;
    for (const auto& [key, value] : tpl.features) {
        if (!first) {
            json += ",";
        }
        first = false;
        char buf[64];
        std::snprintf(buf, sizeof(buf), "\"%s\":%.6f", key.c_str(), value);
        json += buf;
    }
    json += "}}";
    return json;
}

bool TemplateFromJson(const std::string& json, FaceTemplate& out) {
    // Minimal parser: extract "key":value pairs inside the features object.
    const size_t features_pos = json.find("\"features\":{");
    if (features_pos == std::string::npos) {
        return false;
    }
    size_t pos = features_pos + 12;
    const size_t end = json.find('}', pos);
    if (end == std::string::npos) {
        return false;
    }
    FaceTemplate tpl;
    while (pos < end) {
        const size_t key_start = json.find('"', pos);
        if (key_start == std::string::npos || key_start >= end) {
            break;
        }
        const size_t key_end = json.find('"', key_start + 1);
        const size_t colon = json.find(':', key_end);
        if (key_end == std::string::npos || colon == std::string::npos || colon >= end) {
            break;
        }
        const std::string key = json.substr(key_start + 1, key_end - key_start - 1);
        const float value = std::strtof(json.c_str() + colon + 1, nullptr);
        tpl.features[key] = value;
        pos = colon + 1;
    }
    tpl.valid = !tpl.features.empty();
    if (tpl.valid) {
        out = std::move(tpl);
    }
    return tpl.valid;
}

std::vector<uint8_t> EncodeFaceTemplateCsonf(const FaceTemplate& tpl, const std::string& password) {
    const std::string json = TemplateToJson(tpl);
    const std::vector<uint8_t> plaintext(json.begin(), json.end());

    const std::vector<uint8_t> salt = RandomBytes(16);
    const std::vector<uint8_t> iv = RandomBytes(16);
    const std::vector<uint8_t> key = Pbkdf2Sha256(password, salt, 100000, 32);
    const std::vector<uint8_t> tag = Sha256(plaintext);
    const std::vector<uint8_t> cipher = Aes256CbcEncrypt(key.data(), iv.data(), plaintext);

    std::vector<uint8_t> blob;
    const char magic[] = "XCSONF01";
    blob.insert(blob.end(), magic, magic + 8);
    blob.insert(blob.end(), salt.begin(), salt.end());
    blob.insert(blob.end(), iv.begin(), iv.end());
    blob.insert(blob.end(), tag.begin(), tag.end());
    blob.insert(blob.end(), cipher.begin(), cipher.end());
    return blob;
}

bool DecodeFaceTemplateCsonf(const std::vector<uint8_t>& blob, const std::string& password,
                             FaceTemplate& out) {
    if (blob.size() < 8 + 16 + 16 + 32 + 16) {
        return false;
    }
    const char magic[] = "XCSONF01";
    if (std::memcmp(blob.data(), magic, 8) != 0) {
        return false;
    }
    const uint8_t* salt = blob.data() + 8;
    const uint8_t* iv = blob.data() + 24;
    const uint8_t* tag = blob.data() + 40;
    const std::vector<uint8_t> cipher(blob.begin() + 72, blob.end());

    const std::vector<uint8_t> key =
        Pbkdf2Sha256(password, std::vector<uint8_t>(salt, salt + 16), 100000, 32);
    std::vector<uint8_t> plaintext;
    if (!Aes256CbcDecrypt(key.data(), iv, cipher, plaintext)) {
        return false;  // wrong password or corrupted payload
    }
    const std::vector<uint8_t> verify = Sha256(plaintext);
    if (!SecureEqual(verify, std::vector<uint8_t>(tag, tag + 32))) {
        return false;  // integrity failure
    }
    const std::string json(plaintext.begin(), plaintext.end());
    return TemplateFromJson(json, out);
}

bool SaveFaceTemplateCsonf(const FaceTemplate& tpl, const std::string& password,
                           const std::string& path) {
    const std::vector<uint8_t> blob = EncodeFaceTemplateCsonf(tpl, password);
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    file.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
    return file.good();
}

bool LoadFaceTemplateCsonf(const std::string& path, const std::string& password,
                           FaceTemplate& out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    const std::vector<uint8_t> blob((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return DecodeFaceTemplateCsonf(blob, password, out);
}

FaceComparison CompareFaceTemplates(const FaceTemplate& a, const FaceTemplate& b, float threshold) {
    FaceComparison result;
    if (!a.valid || !b.valid || a.features.empty() || b.features.empty()) {
        return result;
    }
    // Score each shared feature dimension: deviation relative to the feature
    // magnitude, converted to a per-feature similarity in (0,1].
    float sum = 0.0f;
    int count = 0;
    std::vector<std::pair<std::string, float>> deviations;
    for (const auto& [key, va] : a.features) {
        const auto it = b.features.find(key);
        if (it == b.features.end()) {
            continue;
        }
        const float vb = it->second;
        const float scale = std::max(std::abs(va), 0.05f);
        const float deviation = std::abs(va - vb) / scale;
        deviations.emplace_back(key, deviation);
        // Gaussian-ish falloff: deviation 0 -> 1, deviation 0.2 -> ~0.37.
        sum += std::exp(-deviation * deviation * 8.0f);
        ++count;
    }
    if (count == 0) {
        return result;
    }
    result.similarity = sum / count;
    result.likely_same_person = result.similarity >= threshold;
    std::sort(deviations.begin(), deviations.end(),
              [](const auto& x, const auto& y) { return x.second > y.second; });
    const size_t keep = std::min(deviations.size(), static_cast<size_t>(5));
    result.worst_deviations.assign(deviations.begin(), deviations.begin() + static_cast<long>(keep));
    return result;
}

}  // namespace XER::MVE
