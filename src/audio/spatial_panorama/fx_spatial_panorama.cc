#include "fx_spatial_panorama.h"

namespace XER::Audio::Spatial {

FxSpatialPanorama::FxSpatialPanorama() = default;

bool FxSpatialPanorama::Initialize(float sample_rate, size_t max_block_frames) {
	initialized_ = renderer_.Prepare(sample_rate, max_block_frames);
	if (initialized_) {
		renderer_.SetCoordinate(coordinate_);
	}
	return initialized_;
}

bool FxSpatialPanorama::ProcessBlock(const float* mono_input, size_t frames, float* interleaved_output) {
	return initialized_ && renderer_.RenderMonoBlock(mono_input, frames, interleaved_output);
}

void FxSpatialPanorama::SetPosition(float azimuth_deg, float elevation_deg, float distance_m) {
	coordinate_ = NormalizeCoordinate({azimuth_deg, elevation_deg, distance_m});
	renderer_.SetCoordinate(coordinate_);
}

void FxSpatialPanorama::SetAzimuth(float degrees) {
	SetPosition(degrees, coordinate_.elevation_deg, coordinate_.distance_m);
}

void FxSpatialPanorama::SetElevation(float degrees) {
	SetPosition(coordinate_.azimuth_deg, degrees, coordinate_.distance_m);
}

void FxSpatialPanorama::SetDistance(float meters) {
	SetPosition(coordinate_.azimuth_deg, coordinate_.elevation_deg, meters);
}

void FxSpatialPanorama::SetOutputMode(PanoramaOutputMode mode) {
	renderer_.SetOutputMode(mode);
}

void FxSpatialPanorama::SetDepthMap(const DepthMap& depth_map) {
	renderer_.SetDepthMap(depth_map);
}

void FxSpatialPanorama::SetExternalization(float amount) {
	renderer_.SetExternalization(amount);
}

void FxSpatialPanorama::SetRoomSize(float room_size) {
	renderer_.SetRoomSize(room_size);
}

void FxSpatialPanorama::Reset() {
	renderer_.Reset();
}

}  // namespace XER::Audio::Spatial
