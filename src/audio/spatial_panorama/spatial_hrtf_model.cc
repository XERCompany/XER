#include "spatial_hrtf_model.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace XER::Audio::Spatial {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float DbToLinear(float db) {
	return std::pow(10.0f, db / 20.0f);
}

}  // namespace

HrtfDirectionalModel::HrtfDirectionalModel() = default;

bool HrtfDirectionalModel::Prepare(float sample_rate, float head_radius_m) {
	if (sample_rate <= 1000.0f || head_radius_m <= 0.01f) return false;
	sample_rate_ = sample_rate;
	head_radius_m_ = head_radius_m;
	return true;
}

HrtfCoefficients HrtfDirectionalModel::Evaluate(const SpatialCoordinate& input) const {
	const SpatialCoordinate coordinate = NormalizeCoordinate(input);
	const float azimuth = coordinate.azimuth_deg * kPi / 180.0f;
	const float elevation = coordinate.elevation_deg * kPi / 180.0f;
	const float signed_lateral = std::sin(azimuth);
	const float lateral = std::abs(signed_lateral);
	const float rear = std::max(0.0f, -std::cos(azimuth));
	const float front = std::max(0.0f, std::cos(azimuth));
	const float elevation_cos = std::max(0.15f, std::cos(elevation));

	// Woodworth-style spherical-head delay. The theta term is important at
	// lateral angles because sound travels around the head rather than through
	// a flat stereo plane. Elevation shortens the horizontal path difference.
	const float head_time = head_radius_m_ / kSpeedOfSoundMetersPerSecond;
	const float signed_itd = std::clamp((signed_lateral + azimuth) * head_time * elevation_cos,
	                                   -0.00082f, 0.00082f);

	// Nearby sources produce stronger interaural level differences (parallax),
	// especially below one head diameter. This is a perceptually useful
	// approximation of the near-field correction used by binaural renderers.
	const float near_field = std::clamp(1.0f / std::max(0.18f, coordinate.distance_m), 0.65f, 2.1f);
	const float base_shadow_db = (2.0f + 9.0f * lateral * lateral + 3.0f * rear) * near_field;
	const float rear_shadow_db = rear * (2.0f + 2.5f * std::abs(coordinate.elevation_deg) / 90.0f);

	HrtfCoefficients result;
	result.left_delay_samples = std::max(0.0f, signed_itd) * sample_rate_;
	result.right_delay_samples = std::max(0.0f, -signed_itd) * sample_rate_;
	const float left_shadow_db = signed_lateral > 0.0f ? base_shadow_db : base_shadow_db * 0.08f;
	const float right_shadow_db = signed_lateral < 0.0f ? base_shadow_db : base_shadow_db * 0.08f;
	result.left_gain = DbToLinear(-left_shadow_db);
	result.right_gain = DbToLinear(-right_shadow_db);
	result.rear_shadow_db = rear_shadow_db;

	// The shadowed ear loses high frequencies first. Rear sources are slightly
	// darker at both ears; overhead sources keep a bright but tilted spectrum.
	const float elevation_dim = 1.0f - 0.20f * std::abs(coordinate.elevation_deg) / 90.0f;
	const float rear_dim = 1.0f - 0.32f * rear;
	const auto lowpass_for = [&](float shadow_db) {
		const float ratio = std::clamp(1.0f - shadow_db / 28.0f, 0.24f, 1.0f);
		return std::clamp(20000.0f * ratio * elevation_dim * rear_dim, 2600.0f, 20000.0f);
	};
	result.left_lowpass_hz = lowpass_for(left_shadow_db);
	result.right_lowpass_hz = lowpass_for(right_shadow_db);

	// Direction-dependent pinna cue: above-front sources move the notch upward,
	// rear/low sources move it downward. The renderer uses this for a narrow
	// presence/notch band rather than a static equalization curve.
	result.pinna_notch_hz = std::clamp(7600.0f + coordinate.elevation_deg * 38.0f - rear * 1100.0f,
	                                  4300.0f, 12500.0f);
	result.frontal_presence_db = front * (1.0f - lateral * 0.45f) * 1.7f;
	return result;
}

std::string HrtfDirectionalModel::Describe() const {
	std::ostringstream out;
	out << "hrtf_model=parametric_spherical_head sample_rate=" << sample_rate_
	    << " head_radius_m=" << head_radius_m_
	    << " cues=itd,ild,head_shadow,pinna_notch,rear_shadow,near_field_parallax";
	return out.str();
}

}  // namespace XER::Audio::Spatial
