#pragma once

// Head tracking input for spatial audio — the orientation source that
// makes binaural and ambisonic rendering head-relative instead of
// world-locked.
//
// Without tracking, turning your head does nothing to the sound field
// and the brain rejects the illusion within minutes; with even a rough
// orientation stream the same render suddenly externalizes. This class
// is the input-side half: it ingests orientation updates from any
// provider (XR runtime, webcam face tracking, phone sensors over OSC,
// mouse-drag emulation for desktop testing), converts to yaw/pitch,
// and smooths the stream — raw sensor input at 60-240Hz is too noisy
// to feed rotation directly, but heavy smoothing adds the latency that
// causes simulator sickness. The literature consensus is that total
// motion-to-photon (here motion-to-sound) latency must stay under
// ~50-80ms, so smoothing uses a critically-damped one-pole with a
// small time constant plus prediction-free passthrough of large fast
// rotations.

#include <cmath>

namespace XER::Audio::Spatial {

class HeadTracker {
public:
	HeadTracker() = default;

	// Feed an orientation update as a unit quaternion (w,x,y,z) — the
	// universal interchange format of XR runtimes and IMU fusion
	// output. Non-unit input is normalized defensively.
	void FeedQuaternion(float w, float x, float y, float z);
	// Convenience for providers that already decompose: radians.
	void FeedYawPitch(float yaw, float pitch);
	// Mouse-emulation nudge for desktop testing: small deltas in
	// radians accumulate into the target orientation.
	void Nudge(float delta_yaw, float delta_pitch);

	// Smoothed current orientation. Call once per audio block; the
	// smoothing converges exponentially toward the latest target.
	void Update(double dt_seconds);
	float Yaw() const { return yaw_; }
	float Pitch() const { return pitch_; }

	// Forward rotation to a hooked renderer — convenience that applies
	// the current orientation to an HOA frame. Templated-free design:
	// the caller does the rotation with the values above; this class
	// deliberately has no dependency on the ambisonics types.

	void Reset();

private:
	// Target from the latest sensor update; smoothed current values.
	float target_yaw_ = 0.0f, target_pitch_ = 0.0f;
	float yaw_ = 0.0f, pitch_ = 0.0f;

	// Angular-wrap-aware interpolation helper.
	static float WrapAngle(float a) {
		const float two_pi = 6.283185307179586f;
		while (a > 3.14159265358979f) a -= two_pi;
		while (a < -3.14159265358979f) a += two_pi;
		return a;
	}
};

} // namespace XER::Audio::Spatial
