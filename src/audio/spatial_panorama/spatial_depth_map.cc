#include "spatial_depth_map.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace XER::Audio::Spatial {
namespace {

float ClampPositive(float value, float fallback) {
	return value > 0.0f ? value : fallback;
}

}  // namespace

namespace {

std::vector<DepthMapSample> MakeInverseDistanceSamples() {
	std::vector<DepthMapSample> result;
	for (float distance : {0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 25.0f, 60.0f}) {
		const float reference_gain = std::clamp(1.0f / std::max(0.25f, distance), 0.05f, 4.0f);
		const float absorption = std::exp(-std::max(0.0f, distance - 1.0f) * 0.075f);
		const float lowpass = ClampPositive(2000.0f + 18000.0f * absorption, 2000.0f);
		const float reflection = std::clamp(0.05f + distance * 0.018f, 0.05f, 0.48f);
		const float reverb = std::clamp(0.025f + distance * 0.014f, 0.025f, 0.42f);
		result.push_back({distance, reference_gain, lowpass, reflection, reverb});
	}
	return result;
}

}  // namespace

DepthMap::DepthMap() {
	SetSamples(MakeInverseDistanceSamples());
}

void DepthMap::Clear() {
	samples_.clear();
}

bool DepthMap::AddSample(DepthMapSample sample) {
	if (sample.distance_m <= 0.0f || sample.gain < 0.0f || sample.lowpass_hz <= 0.0f) {
		return false;
	}
	samples_.push_back(sample);
	std::sort(samples_.begin(), samples_.end(), [](const auto& a, const auto& b) {
		return a.distance_m < b.distance_m;
	});
	return true;
}

bool DepthMap::SetSamples(std::vector<DepthMapSample> samples) {
	Clear();
	for (const auto& sample : samples) {
		if (!AddSample(sample)) return false;
	}
	return !samples_.empty();
}

DepthMapValue DepthMap::Evaluate(float distance_m) const {
	if (samples_.empty()) {
		return {};
	}
	distance_m = std::max(0.01f, distance_m);
	if (distance_m <= samples_.front().distance_m) {
		const auto& s = samples_.front();
		return {s.gain, s.lowpass_hz, s.reflection_send, s.reverb_send};
	}
	if (distance_m >= samples_.back().distance_m) {
		const auto& s = samples_.back();
		return {s.gain, s.lowpass_hz, s.reflection_send, s.reverb_send};
	}
	for (size_t index = 1; index < samples_.size(); ++index) {
		const auto& upper = samples_[index];
		if (distance_m > upper.distance_m) continue;
		const auto& lower = samples_[index - 1];
		const float span = std::max(0.0001f, upper.distance_m - lower.distance_m);
		const float t = (distance_m - lower.distance_m) / span;
		auto lerp = [t](float a, float b) { return a + (b - a) * t; };
		return {
			lerp(lower.gain, upper.gain),
			lerp(lower.lowpass_hz, upper.lowpass_hz),
			lerp(lower.reflection_send, upper.reflection_send),
			lerp(lower.reverb_send, upper.reverb_send),
		};
	}
	const auto& s = samples_.back();
	return {s.gain, s.lowpass_hz, s.reflection_send, s.reverb_send};
}

std::string DepthMap::Describe() const {
	std::ostringstream out;
	out << "depth_map_samples=" << samples_.size();
	for (const auto& sample : samples_) {
		out << " [" << sample.distance_m << "m:g=" << sample.gain
		    << ",lp=" << sample.lowpass_hz
		    << ",er=" << sample.reflection_send
		    << ",rv=" << sample.reverb_send << "]";
	}
	return out.str();
}

DepthMap DepthMap::InverseDistance(float sample_rate_hz) {
	(void)sample_rate_hz;
	DepthMap map;
	map.SetSamples(MakeInverseDistanceSamples());
	return map;
}

}  // namespace XER::Audio::Spatial
