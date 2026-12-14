#pragma once

// First-order Ambisonics (FOA / B-format) encoder and decoder.
//
// Ambisonics is the scene-based counterpart of channel-based spatial
// audio: instead of panning to loudspeaker feeds directly, a source
// is encoded into a spherical-harmonic decomposition of the sound
// field (B-format: W omnidirectional, X/Y/Z figure-of-eight) which
// can then be rotated as a scene, mixed with other encoded sources,
// and decoded to ANY loudspeaker layout or headphones at the end of
// the chain. This is the format behind VR/360-video audio (YouTube's
// ambisonic tracks are exactly this first-order format).
//
// Real-valued spherical harmonics, ACN channel ordering, N3D-ish
// normalization with the classic Furse-Malham W attenuation of 1/√2
// (the widespread B-format convention):
//   W = s/√2
//   X = s·cos(az)·cos(el)   (front)
//   Y = s·sin(az)·cos(el)   (left)
//   Z = s·sin(el)           (up)
//
// The decoder is a sampling decoder: each output channel takes the
// spherical harmonics evaluated at its direction — the transpose of
// encoding — with energy normalization.

#include <cstddef>

namespace XER::Audio::Spatial {

class AmbisonicsFoa {
public:
	struct BFormat {
		float w = 0.0f;
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	// Encode one mono sample into B-format for a source at azimuth
	// (radians, 0 = front, positive counter-clockwise) and elevation
	// (radians, positive up).
	static BFormat Encode(float sample, float azimuth, float elevation);

	// Decode B-format to a virtual loudspeaker direction — the basic
	// sampling decoder. Multiply-accumulate form: the caller sums over
	// all output channels.
	static float DecodeSample(const BFormat& b, float azimuth, float elevation);

	// Stereo decode: a cardioid-ish virtual pair at ±30° — the classic
	// quick monitoring path for B-format material.
	static void DecodeStereo(const BFormat& b, float& left, float& right);

	// Scene rotation: rotate the encoded field around the vertical
	// axis (yaw) — the rotation matrix for first order is exact and
	// lossless, one of the format's core strengths.
	static BFormat RotateYaw(const BFormat& b, float radians);
};

} // namespace XER::Audio::Spatial
