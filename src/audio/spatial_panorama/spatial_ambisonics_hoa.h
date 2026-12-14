#pragma once

// Higher-order Ambisonics (HOA) — orders 2 and 3 on top of the FOA base.
//
// First order captures the sound field with four channels and localizes
// sources within a small sweet spot the size of a head; every added
// order sharpens the directional resolution roughly like adding
// harmonics sharpens a Fourier series — order 3 (16 channels) is the
// widely accepted "immersive" tier of VR/360 production and the format
// of the IEM/SPARTA plugin suites this implementation follows.
//
// Conventions: real-valued spherical harmonics, ACN channel ordering
// (channel n = l² + l + m for degree l, order m), N3D normalization
// with the Furse-Malham 1/√2 on the omni channel so FOA material
// transfers unchanged.
//
// Encoding one mono source at (azimuth, elevation) yields (order+1)²
// per-sample gains; decoding evaluates the same harmonics at each
// loudspeaker direction — the sampling decoder, exact in the limit of
// many speakers and correct-in-energy for few.

#include <array>
#include <cmath>
#include <cstddef>

namespace XER::Audio::Spatial {

class AmbisonicsHoa {
public:
	static constexpr int kMaxOrder = 3;
	static constexpr int kMaxChannels = (kMaxOrder + 1) * (kMaxOrder + 1); // 16

	struct Frame {
		// ACN ordering: index l²+l+m. Unused tail channels stay zero for
		// orders below kMaxOrder.
		std::array<float, kMaxChannels> ch{};
	};

	explicit AmbisonicsHoa(int order = 2)
		: order_(order < 1 ? 1 : (order > kMaxOrder ? kMaxOrder : order)) {}

	int Order() const { return order_; }
	int ChannelCount() const { return (order_ + 1) * (order_ + 1); }

	// Per-sample encode: writes gains into frame.ch[0..ChannelCount).
	void Encode(float sample, float azimuth, float elevation, Frame& frame) const;

	// Per-sample decode for a virtual loudspeaker direction.
	float DecodeSample(const Frame& frame, float azimuth, float elevation) const;

	// Stereo monitoring decode: virtual cardioid pair at ±30°.
	void DecodeStereo(const Frame& frame, float& left, float& right) const;

	// Scene yaw rotation — exact within each degree subspace:
	// the m-positive and m-negative harmonics of one degree rotate as a
	// 2D vector per |m|, which is why ambisonic rotation is lossless.
	Frame RotateYaw(const Frame& frame, float radians) const;

	// Head-oriented rotation: yaw then pitch (the two dominant head
	// axes). Pitch uses the rotation-matrix-free small-angle harmonic
	// rotation — sufficient for head tracking where angles stay modest.
	Frame RotateYawPitch(const Frame& frame, float yaw, float pitch) const;

	// Real spherical harmonic value, N3D-normalized, for degree l
	// order m at (azimuth, elevation). Static so tests and external
	// decoders can share exactly this definition.
	static float Harmonic(int l, int m, float azimuth, float elevation);

private:
	int order_;

	// Associated Legendre P_l^|m|(x) by the standard recurrence.
	static float Legendre(int l, int m, float x);
	// N3D normalization factor sqrt((2-δ)(l-|m|)!/(l+|m|)!).
	static float Normalization(int l, int m);
};

} // namespace XER::Audio::Spatial
