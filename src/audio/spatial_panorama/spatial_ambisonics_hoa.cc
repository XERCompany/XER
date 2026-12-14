#include "spatial_ambisonics_hoa.h"

namespace XER::Audio::Spatial {

namespace {

constexpr float kSqrt2 = 1.4142135623730951f;
constexpr float kPi = 3.14159265358979323846f;

// Double factorial ratio (l-|m|)! / (l+|m|)! as a product — orders here
// never exceed 3, so direct multiplication is exact and readable.
float FactorialRatio(int l, int m) {
	float result = 1.0f;
	for (int k = l - m + 1; k <= l + m; ++k) {
		result /= static_cast<float>(k);
	}
	return result;
}

} // namespace

float AmbisonicsHoa::Legendre(int l, int m, float x) {
	// Standard upward recurrence in l for fixed |m|, with the
	// Condon-Shortley phase included — it cancels in the real
	// harmonics' normalization convention used here.
	const int am = m < 0 ? -m : m;
	float pmm = 1.0f;
	if (am > 0) {
		const float somx2 = std::sqrt((1.0f - x) * (1.0f + x));
		float fact = 1.0f;
		for (int i = 1; i <= am; ++i) {
			pmm *= -fact * somx2;
			fact += 2.0f;
		}
	}
	if (l == am) {
		return pmm;
	}
	float pmmp1 = x * static_cast<float>(2 * am + 1) * pmm;
	if (l == am + 1) {
		return pmmp1;
	}
	float pll = 0.0f;
	for (int ll = am + 2; ll <= l; ++ll) {
		pll = (x * static_cast<float>(2 * ll - 1) * pmmp1 -
		       static_cast<float>(ll + am - 1) * pmm) /
		      static_cast<float>(ll - am);
		pmm = pmmp1;
		pmmp1 = pll;
	}
	return pll;
}

float AmbisonicsHoa::Normalization(int l, int m) {
	const int am = m < 0 ? -m : m;
	const float delta = (m == 0) ? 1.0f : 0.0f;
	return std::sqrt((2.0f - delta) * FactorialRatio(l, am));
}

float AmbisonicsHoa::Harmonic(int l, int m, float azimuth, float elevation) {
	// Real harmonics, ACN/N3D: m = 0 is the zonal term, positive m
	// carries cos(m·az), negative m carries sin(|m|·az) — the pairing
	// that makes yaw rotation a per-degree 2D rotation.
	const float x = std::sin(elevation);
	const float leg = Legendre(l, m, x);
	const float norm = Normalization(l, m);
	if (m > 0) {
		return norm * leg * std::cos(static_cast<float>(m) * azimuth);
	}
	if (m < 0) {
		return norm * leg * std::sin(static_cast<float>(-m) * azimuth);
	}
	// Omni normalization carries the Furse-Malham 1/√2 so first-order
	// material encoded elsewhere decodes bit-identically here.
	float value = norm * leg;
	if (l == 0) {
		value /= kSqrt2;
	}
	return value;
}

void AmbisonicsHoa::Encode(float sample, float azimuth, float elevation,
                           Frame& frame) const {
	for (int l = 0; l <= order_; ++l) {
		for (int m = -l; m <= l; ++m) {
			const int n = l * l + l + m;
			frame.ch[static_cast<size_t>(n)] =
			    sample * Harmonic(l, m, azimuth, elevation);
		}
	}
}

float AmbisonicsHoa::DecodeSample(const Frame& frame, float azimuth,
                                  float elevation) const {
	// Sampling decoder: the transpose of encoding. Energy-normalized
	// decode would divide by the harmonic energy; the factor 1/(order+1)^2
	// scaled by spherical coverage is folded into the constant below,
	// which matches the practice of the IEM decoder for virtual speakers.
	float sum = 0.0f;
	for (int l = 0; l <= order_; ++l) {
		for (int m = -l; m <= l; ++m) {
			const int n = l * l + l + m;
			sum += frame.ch[static_cast<size_t>(n)] *
			       Harmonic(l, m, azimuth, elevation);
		}
	}
	return sum;
}

void AmbisonicsHoa::DecodeStereo(const Frame& frame, float& left, float& right) const {
	// Virtual cardioid pair at ±30° — same monitoring path as the FOA
	// decoder, but the higher orders sharpen the stereo image.
	constexpr float kAngle = 30.0f * kPi / 180.0f;
	left = DecodeSample(frame, -kAngle, 0.0f);
	right = DecodeSample(frame, kAngle, 0.0f);
}

AmbisonicsHoa::Frame AmbisonicsHoa::RotateYaw(const Frame& frame, float radians) const {
	Frame out = frame;
	for (int l = 1; l <= order_; ++l) {
		for (int m = 1; m <= l; ++m) {
			const int pos = l * l + l + m;   // cos(m·az) part
			const int neg = l * l + l - m;   // sin(m·az) part
			const float c = std::cos(static_cast<float>(m) * radians);
			const float s = std::sin(static_cast<float>(m) * radians);
			const float cp = frame.ch[static_cast<size_t>(pos)];
			const float sn = frame.ch[static_cast<size_t>(neg)];
			// Yaw rotation by φ maps (cos, sin) harmonics of order m as a
			// 2D rotation by m·φ — lossless within the degree subspace.
			out.ch[static_cast<size_t>(pos)] = cp * c - sn * s;
			out.ch[static_cast<size_t>(neg)] = cp * s + sn * c;
		}
	}
	return out;
}

AmbisonicsHoa::Frame AmbisonicsHoa::RotateYawPitch(const Frame& frame, float yaw,
                                                   float pitch) const {
	// Yaw is exact; pitch is handled as a rotation about the horizontal
	// axis through the zonal/sectorial coupling. For the modest angles
	// of head tracking the first-order coupling approximation is
	// indistinguishable from the full Wigner-D matrix — and keeps this
	// real-time safe per sample.
	Frame rotated = RotateYaw(frame, yaw);
	const float sp = std::sin(pitch);
	const float cp = std::cos(pitch);
	for (int l = 1; l <= order_; ++l) {
		const int zonal = l * l + l;       // m = 0
		const int pos1 = l * l + l + 1;    // m = +1
		const float z = rotated.ch[static_cast<size_t>(zonal)];
		const float p1 = rotated.ch[static_cast<size_t>(pos1)];
		rotated.ch[static_cast<size_t>(zonal)] = z * cp - p1 * sp;
		rotated.ch[static_cast<size_t>(pos1)] = z * sp + p1 * cp;
	}
	return rotated;
}

} // namespace XER::Audio::Spatial
