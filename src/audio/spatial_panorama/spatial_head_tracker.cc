#include "spatial_head_tracker.h"

#include <algorithm>

namespace XER::Audio::Spatial {

void HeadTracker::FeedQuaternion(float w, float x, float y, float z) {
	// Normalize defensively — real IMU streams drift off the unit
	// sphere, and the yaw/pitch extraction assumes unit length.
	const float norm = std::sqrt(w * w + x * x + y * y + z * z);
	if (norm < 1.0e-6f) {
		return;
	}
	w /= norm; x /= norm; y /= norm; z /= norm;

	// Extract yaw (rotation about vertical) and pitch from the
	// quaternion using the standard aerospace decomposition; roll is
	// discarded — it matters least for hearing.
	const float sin_yaw = 2.0f * (w * y + x * z);
	const float cos_yaw = 1.0f - 2.0f * (y * y + z * z);
	const float yaw = std::atan2(sin_yaw, cos_yaw);
	const float sin_pitch = 2.0f * (w * z - y * x);
	const float pitch = std::asin(std::clamp(sin_pitch, -1.0f, 1.0f));
	FeedYawPitch(yaw, pitch);
}

void HeadTracker::FeedYawPitch(float yaw, float pitch) {
	target_yaw_ = yaw;
	target_pitch_ = std::clamp(pitch, -1.45f, 1.45f);
}

void HeadTracker::Nudge(float delta_yaw, float delta_pitch) {
	target_yaw_ = WrapAngle(target_yaw_ + delta_yaw);
	target_pitch_ = std::clamp(target_pitch_ + delta_pitch, -1.45f, 1.45f);
}

void HeadTracker::Update(double dt_seconds) {
	// Critically-damped-ish exponential approach at ~50ms: fast enough
	// to stay under the latency budget, slow enough to kill sensor
	// jitter. Angle interpolation must respect the wrap — a head turn
	// through ±π must take the short way around.
	const double rate = 1.0 - std::exp(-dt_seconds / 0.050);
	yaw_ = WrapAngle(yaw_ + WrapAngle(target_yaw_ - yaw_) * static_cast<float>(rate));
	pitch_ += (target_pitch_ - pitch_) * static_cast<float>(rate);
}

void HeadTracker::Reset() {
	yaw_ = pitch_ = target_yaw_ = target_pitch_ = 0.0f;
}

} // namespace XER::Audio::Spatial
