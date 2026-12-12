#pragma once

#include <string>

#include "spatial_panorama_types.h"

namespace XER::Audio::Spatial {

struct HrtfCoefficients {
	float left_delay_samples = 0.0f;
	float right_delay_samples = 0.0f;
	float left_gain = 1.0f;
	float right_gain = 1.0f;
	float left_lowpass_hz = 20000.0f;
	float right_lowpass_hz = 20000.0f;
	float pinna_notch_hz = 8000.0f;
	float frontal_presence_db = 0.0f;
	float rear_shadow_db = 0.0f;
};

// Parametric HRTF-inspired model. It intentionally exposes the psychoacoustic
// primitives instead of pretending to be a measured personal HRTF: spherical-
// head ITD, direction-dependent ILD/head shadow, elevation/pinna spectral cue,
// rear shadowing, and near-field parallax correction. The renderer combines
// these coefficients with XER fractional delays and biquad filters.
class HrtfDirectionalModel {
public:
	HrtfDirectionalModel();

	bool Prepare(float sample_rate, float head_radius_m = kDefaultHeadRadiusMeters);
	HrtfCoefficients Evaluate(const SpatialCoordinate& coordinate) const;
	float sample_rate() const { return sample_rate_; }
	float head_radius_m() const { return head_radius_m_; }
	std::string Describe() const;

private:
	float sample_rate_ = 48000.0f;
	float head_radius_m_ = kDefaultHeadRadiusMeters;
};

}  // namespace XER::Audio::Spatial
