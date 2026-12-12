#pragma once

#include <string>
#include <vector>

#include "spatial_panorama_types.h"

namespace XER::Audio::Spatial {

// Radial depth map for distance-dependent loudness, high-frequency air
// absorption, early reflections and late reverberation. Applications may use
// the physically motivated default or provide a measured/custom grid.
class DepthMap {
public:
	DepthMap();

	void Clear();
	bool AddSample(DepthMapSample sample);
	bool SetSamples(std::vector<DepthMapSample> samples);
	DepthMapValue Evaluate(float distance_m) const;
	size_t SampleCount() const { return samples_.size(); }
	std::string Describe() const;

	static DepthMap InverseDistance(float sample_rate_hz = 48000.0f);

private:
	std::vector<DepthMapSample> samples_;
};

}  // namespace XER::Audio::Spatial
