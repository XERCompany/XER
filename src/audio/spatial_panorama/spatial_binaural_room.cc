#include "spatial_binaural_room.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace XER::Audio::Spatial {

namespace {

constexpr float kPi = 3.14159265358979323846f;

struct Vec3 {
	float x, y, z;
};

float Distance(const Vec3& a, const Vec3& b) {
	const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
	return std::sqrt(dx * dx + dy * dy + dz * dz);
}

} // namespace

BinauralRoom::BinauralRoom() = default;
BinauralRoom::~BinauralRoom() = default;

bool BinauralRoom::Initialize(float sample_rate) {
	sample_rate_ = sample_rate;
	history_.assign(static_cast<size_t>(sample_rate_ * 0.2f) + 8, 0.0f);
	Recompute();
	return true;
}

void BinauralRoom::SetDimensions(float width, float depth, float height) {
	width_ = std::max(1.0f, width);
	depth_ = std::max(1.0f, depth);
	height_ = std::max(1.0f, height);
	Recompute();
}

void BinauralRoom::SetAbsorption(float absorption) {
	absorption_ = std::clamp(absorption, 0.0f, 1.0f);
	Recompute();
}

void BinauralRoom::SetSource(float x, float y, float z) {
	sx_ = x; sy_ = y; sz_ = z;
	Recompute();
}

void BinauralRoom::SetListener(float x, float y, float z, float yaw) {
	lx_ = x; ly_ = y; lz_ = z; yaw_ = yaw;
	Recompute();
}

void BinauralRoom::Recompute() {
	// Ear positions from head yaw: ears ±9cm left/right of the head
	// center. Facing +z at yaw 0.
	const float cos_y = std::cos(yaw_);
	const float sin_y = std::sin(yaw_);
	const Vec3 ear_l{lx_ - kEarHalfSpacing * cos_y, ly_,
	                 lz_ + kEarHalfSpacing * sin_y};
	const Vec3 ear_r{lx_ + kEarHalfSpacing * cos_y, ly_,
	                 lz_ - kEarHalfSpacing * sin_y};
	const Vec3 src{sx_, sy_, sz_};

	early_taps_.clear();
	const float refl = 1.0f - absorption_;

	// The direct path is a tap too — gain by inverse distance, no
	// reflection loss.
	const float d_direct_l = Distance(src, ear_l);
	const float d_direct_r = Distance(src, ear_r);
	early_taps_.push_back({
		d_direct_l / kSpeedOfSound * sample_rate_,
		d_direct_r / kSpeedOfSound * sample_rate_,
		1.0f / std::max(0.3f, d_direct_l),
		1.0f / std::max(0.3f, d_direct_r),
	});

	// Image sources: mirror across each of the six walls. X walls at
	// x=0/x=width etc; y is up (floor y=0, ceiling y=height), z depth.
	const Vec3 walls[6] = {
		{-src.x, src.y, src.z},                         // x=0 wall
		{2.0f * width_ - src.x, src.y, src.z},          // x=width
		{src.x, -src.y, src.z},                         // floor
		{src.x, 2.0f * height_ - src.y, src.z},         // ceiling
		{src.x, src.y, -src.z},                         // z=0 wall
		{src.x, src.y, 2.0f * depth_ - src.z},          // z=depth
	};
	for (const Vec3& img : walls) {
		const float dl = Distance(img, ear_l);
		const float dr = Distance(img, ear_r);
		// One reflection: inverse-distance gain times the wall
		// reflection coefficient.
		early_taps_.push_back({
			dl / kSpeedOfSound * sample_rate_,
			dr / kSpeedOfSound * sample_rate_,
			refl / std::max(0.3f, dl),
			refl / std::max(0.3f, dr),
		});
	}

	GenerateTails();
}

void BinauralRoom::GenerateTails() {
	// RT60-ish estimate from volume/absorption — Sabine in spirit:
	// bigger rooms and harder walls ring longer.
	const float volume = width_ * depth_ * height_;
	const float rt60 = std::clamp(
	    0.16f * volume / std::max(0.05f, absorption_) * 0.02f,
	    0.15f, 2.5f);
	const float tail_seconds = std::min(rt60, 1.2f);
	const size_t len = static_cast<size_t>(tail_seconds * sample_rate_);
	tail_l_.assign(len, 0.0f);
	tail_r_.assign(len, 0.0f);

	std::mt19937 rng_l(1234), rng_r(5678);
	std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
	for (size_t i = 0; i < len; ++i) {
		const float t = static_cast<float>(i) / sample_rate_;
		// The late field cannot precede the direct sound — physically
		// it builds up only after the first reflections arrive. Keep
		// the IR silent through the early window (40ms), then ramp in
		// over 20ms; an instantaneous onset would also double-count
		// energy the image sources already carry.
		constexpr float kLateOnset = 0.04f;
		const float env = std::exp(-6.91f * t / rt60);
		const float ramp = t < kLateOnset
		    ? 0.0f
		    : std::min(1.0f, (t - kLateOnset) / 0.02f);
		tail_l_[i] = noise(rng_l) * env * ramp;
		tail_r_[i] = noise(rng_r) * env * ramp;
	}
	const float scale = 0.2f * (1.0f - absorption_ * 0.7f);
	for (float& v : tail_l_) v *= scale;
	for (float& v : tail_r_) v *= scale;
	tail_hist_l_.assign(len * 2, 0.0f);
	tail_hist_r_.assign(len * 2, 0.0f);
	tail_pos_l_ = tail_pos_r_ = 0;
}

void BinauralRoom::ProcessSample(float input, float& left, float& right) {
	// Early reflections through the circular history.
	history_[hist_pos_] = input;
	float el = 0.0f, er = 0.0f;
	const size_t hlen = history_.size();
	for (const Tap& tap : early_taps_) {
		const size_t back_l = static_cast<size_t>(tap.delay_l) % hlen;
		const size_t back_r = static_cast<size_t>(tap.delay_r) % hlen;
		const size_t idx_l = (hist_pos_ + hlen - back_l) % hlen;
		const size_t idx_r = (hist_pos_ + hlen - back_r) % hlen;
		el += tap.gain_l * history_[idx_l];
		er += tap.gain_r * history_[idx_r];
	}
	hist_pos_ = (hist_pos_ + 1) % hlen;

	// Late tail convolution — direct form on the doubled history, same
	// dual-write trick as the piano board. Truncate taps for cost:
	// the tail beyond 250ms contributes little to spaciousness.
	float tl = 0.0f, tr = 0.0f;
	const size_t n = tail_l_.size();
	if (n > 0) {
		tail_hist_l_[tail_pos_l_] = input;
		tail_hist_l_[tail_pos_l_ + n] = input;
		tail_hist_r_[tail_pos_r_] = input;
		tail_hist_r_[tail_pos_r_ + n] = input;
		// Sparse convolution: the tail IR is noise, and noise has no
		// phase structure worth preserving at sample density — taking
		// every kStride-th tap keeps the decorrelation and decay shape
		// while cutting the per-sample cost from thousands of MACs to
		// hundreds. Full-density convolution belongs in the partitioned
		// engine; this path is the always-affordable one.
		constexpr size_t kStride = 8;
		const size_t tap_count =
		    std::min(n / kStride, static_cast<size_t>(sample_rate_ * 0.25f / kStride));
		const float* hl = tail_hist_l_.data() + tail_pos_l_ + n;
		const float* hr = tail_hist_r_.data() + tail_pos_r_ + n;
		for (size_t t = 0; t < tap_count; ++t) {
			const ptrdiff_t back = static_cast<ptrdiff_t>(t * kStride);
			tl += tail_l_[t * kStride] * hl[0 - back];
			tr += tail_r_[t * kStride] * hr[0 - back];
		}
		// Sparse sampling of the output side lowers the effective
		// density — compensate the energy by the stride's square root.
		tl *= std::sqrt(static_cast<float>(kStride));
		tr *= std::sqrt(static_cast<float>(kStride));
		tail_pos_l_ = (tail_pos_l_ + 1) % n;
		tail_pos_r_ = (tail_pos_r_ + 1) % n;
	}

	left = el + tl;
	right = er + tr;
}

void BinauralRoom::Reset() {
	std::fill(history_.begin(), history_.end(), 0.0f);
	std::fill(tail_hist_l_.begin(), tail_hist_l_.end(), 0.0f);
	std::fill(tail_hist_r_.begin(), tail_hist_r_.end(), 0.0f);
	hist_pos_ = tail_pos_l_ = tail_pos_r_ = 0;
}

} // namespace XER::Audio::Spatial
