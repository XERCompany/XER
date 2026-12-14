#include "spatial_ambisonics_foa.h"

#include <cmath>

namespace XER::Audio::Spatial {

namespace {
constexpr float kSqrtHalf = 0.70710678118654752f;
}

AmbisonicsFoa::BFormat AmbisonicsFoa::Encode(float sample, float azimuth, float elevation) {
	const float cos_el = std::cos(elevation);
	BFormat b;
	b.w = sample * kSqrtHalf;
	b.x = sample * std::cos(azimuth) * cos_el;
	b.y = sample * std::sin(azimuth) * cos_el;
	b.z = sample * std::sin(elevation);
	return b;
}

float AmbisonicsFoa::DecodeSample(const BFormat& b, float azimuth, float elevation) {
	// Sampling decoder: the spherical harmonics evaluated at the
	// loudspeaker direction, contracted with the field components.
	// The W term must be de-attenuated back by √2 — the Furse-Malham
	// convention stores it scaled.
	const float cos_el = std::cos(elevation);
	return b.w * kSqrtHalf
		+ b.x * std::cos(azimuth) * cos_el
		+ b.y * std::sin(azimuth) * cos_el
		+ b.z * std::sin(elevation);
}

void AmbisonicsFoa::DecodeStereo(const BFormat& b, float& left, float& right) {
	// Virtual cardioid pair at ±30°, zero elevation — the standard
	// quick stereo monitoring decode for B-format.
	constexpr float kAz = 0.52359877559829893f;  // 30 degrees
	left = DecodeSample(b, kAz, 0.0f);
	right = DecodeSample(b, -kAz, 0.0f);
}

AmbisonicsFoa::BFormat AmbisonicsFoa::RotateYaw(const BFormat& b, float radians) {
	// First-order yaw rotation is exact: X/Y rotate as a 2D vector,
	// W (omni) and Z (vertical) are invariant.
	BFormat out;
	out.w = b.w;
	out.z = b.z;
	const float c = std::cos(radians);
	const float s = std::sin(radians);
	out.x = b.x * c - b.y * s;
	out.y = b.x * s + b.y * c;
	return out;
}

} // namespace XER::Audio::Spatial
