#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace XER::Audio::Spatial {

// Coordinate convention: azimuth 0 degrees is in front of the listener,
// positive azimuth rotates toward the listener's right, positive elevation is
// above the listener, and distance is in meters.
struct SpatialCoordinate {
	float azimuth_deg = 0.0f;
	float elevation_deg = 0.0f;
	float distance_m = 1.0f;
};

struct CartesianCoordinate {
	float right = 0.0f;
	float front = 1.0f;
	float up = 0.0f;
};

enum class PanoramaOutputMode {
	BinauralStereo,
	Stereo,
	Surround51,
	Surround71,
	AmbisonicsFoa,
};

// One radial depth-map sample. Values are linearly interpolated by distance.
// lowpass_hz models air absorption/occlusion, reflection_send controls early
// reflections, and reverb_send controls the late-field room contribution.
struct DepthMapSample {
	float distance_m = 1.0f;
	float gain = 1.0f;
	float lowpass_hz = 20000.0f;
	float reflection_send = 0.08f;
	float reverb_send = 0.03f;
};

struct DepthMapValue {
	float gain = 1.0f;
	float lowpass_hz = 20000.0f;
	float reflection_send = 0.08f;
	float reverb_send = 0.03f;
};

struct SpeakerDefinition {
	std::string name;
	float azimuth_deg = 0.0f;
	float elevation_deg = 0.0f;
	float gain = 1.0f;
};

constexpr float kSpeedOfSoundMetersPerSecond = 343.0f;
constexpr float kDefaultHeadRadiusMeters = 0.0875f;

SpatialCoordinate NormalizeCoordinate(SpatialCoordinate coordinate);
CartesianCoordinate ToCartesian(SpatialCoordinate coordinate);
size_t OutputChannelCount(PanoramaOutputMode mode);
std::string OutputModeName(PanoramaOutputMode mode);
std::vector<SpeakerDefinition> SpeakerLayout(PanoramaOutputMode mode);

}  // namespace XER::Audio::Spatial
