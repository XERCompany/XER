#pragma once

#include <cstddef>
#include <string>

#include "spatial_panorama_renderer.h"

namespace XER::Audio::Spatial {

// Rack-friendly facade for the proprietary 3D Panorama Audio subsystem.
// Unlike the mono-in/mono-out effects in effects_rack, output is interleaved
// and its channel count is controlled by output_mode().
class FxSpatialPanorama {
public:
	FxSpatialPanorama();

	bool Initialize(float sample_rate, size_t max_block_frames);
	bool ProcessBlock(const float* mono_input, size_t frames, float* interleaved_output);

	void SetPosition(float azimuth_deg, float elevation_deg, float distance_m);
	void SetAzimuth(float degrees);
	void SetElevation(float degrees);
	void SetDistance(float meters);
	void SetOutputMode(PanoramaOutputMode mode);
	void SetDepthMap(const DepthMap& depth_map);
	void SetExternalization(float amount);
	void SetRoomSize(float room_size);
	void Reset();

	size_t output_channels() const { return renderer_.output_channels(); }
	std::string GetReport() const { return renderer_.GetReport(); }

private:
	SpatialCoordinate coordinate_;
	PanoramaRenderer renderer_;
	bool initialized_ = false;
};

}  // namespace XER::Audio::Spatial
