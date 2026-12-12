#include "spatial_panorama_types.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::Spatial {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float WrapDegrees(float degrees) {
	while (degrees > 180.0f) degrees -= 360.0f;
	while (degrees <= -180.0f) degrees += 360.0f;
	return degrees;
}

float DegreesToRadians(float degrees) {
	return degrees * kPi / 180.0f;
}

}  // namespace

SpatialCoordinate NormalizeCoordinate(SpatialCoordinate coordinate) {
	coordinate.azimuth_deg = WrapDegrees(coordinate.azimuth_deg);
	coordinate.elevation_deg = std::clamp(coordinate.elevation_deg, -90.0f, 90.0f);
	coordinate.distance_m = std::clamp(coordinate.distance_m, 0.05f, 1000.0f);
	return coordinate;
}

CartesianCoordinate ToCartesian(SpatialCoordinate coordinate) {
	coordinate = NormalizeCoordinate(coordinate);
	const float azimuth = DegreesToRadians(coordinate.azimuth_deg);
	const float elevation = DegreesToRadians(coordinate.elevation_deg);
	const float horizontal = std::cos(elevation);
	return {
		std::sin(azimuth) * horizontal,
		std::cos(azimuth) * horizontal,
		std::sin(elevation),
	};
}

size_t OutputChannelCount(PanoramaOutputMode mode) {
	switch (mode) {
		case PanoramaOutputMode::BinauralStereo:
		case PanoramaOutputMode::Stereo:
			return 2u;
		case PanoramaOutputMode::Surround51:
			return 6u;
		case PanoramaOutputMode::Surround71:
			return 8u;
		case PanoramaOutputMode::AmbisonicsFoa:
			return 4u;
	}
	return 2u;
}

std::string OutputModeName(PanoramaOutputMode mode) {
	switch (mode) {
		case PanoramaOutputMode::BinauralStereo: return "binaural_stereo";
		case PanoramaOutputMode::Stereo: return "stereo";
		case PanoramaOutputMode::Surround51: return "surround_5_1";
		case PanoramaOutputMode::Surround71: return "surround_7_1";
		case PanoramaOutputMode::AmbisonicsFoa: return "ambisonics_foa_acn_sn3d";
	}
	return "unknown";
}

std::vector<SpeakerDefinition> SpeakerLayout(PanoramaOutputMode mode) {
	if (mode == PanoramaOutputMode::Stereo || mode == PanoramaOutputMode::BinauralStereo) {
		return {{"L", -30.0f, 0.0f, 1.0f}, {"R", 30.0f, 0.0f, 1.0f}};
	}
	if (mode == PanoramaOutputMode::Surround51) {
		// Channel order: L, R, C, LFE, LS, RS.
		return {
			{"L", -30.0f, 0.0f, 1.0f},
			{"R", 30.0f, 0.0f, 1.0f},
			{"C", 0.0f, 0.0f, 1.0f},
			{"LFE", 0.0f, 0.0f, 0.0f},
			{"LS", -110.0f, 0.0f, 1.0f},
			{"RS", 110.0f, 0.0f, 1.0f},
		};
	}
	if (mode == PanoramaOutputMode::Surround71) {
		// Channel order: L, R, C, LFE, LS, RS, BL, BR.
		return {
			{"L", -30.0f, 0.0f, 1.0f},
			{"R", 30.0f, 0.0f, 1.0f},
			{"C", 0.0f, 0.0f, 1.0f},
			{"LFE", 0.0f, 0.0f, 0.0f},
			{"LS", -100.0f, 0.0f, 1.0f},
			{"RS", 100.0f, 0.0f, 1.0f},
			{"BL", -145.0f, 0.0f, 1.0f},
			{"BR", 145.0f, 0.0f, 1.0f},
		};
	}
	return {};
}

}  // namespace XER::Audio::Spatial
