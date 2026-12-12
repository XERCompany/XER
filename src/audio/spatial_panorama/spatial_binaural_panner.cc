#include "spatial_binaural_panner.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace XER::Audio::Spatial {
namespace {

float DbToLinear(float db) {
	return std::pow(10.0f, db / 20.0f);
}

}  // namespace

BinauralPanner::BinauralPanner() = default;

bool BinauralPanner::Prepare(float sample_rate, size_t max_block_frames) {
	if (sample_rate <= 1000.0f || max_block_frames == 0) return false;
	sample_rate_ = sample_rate;
	max_block_frames_ = max_block_frames;
	if (!hrtf_.Prepare(sample_rate_)) return false;
	const size_t max_delay = std::max<size_t>(256u, static_cast<size_t>(sample_rate_ * 0.004f));
	if (!left_itd_.Initialize(max_delay) || !right_itd_.Initialize(max_delay)) return false;
	const size_t reverb_delay = static_cast<size_t>(sample_rate_ * 1.5f);
	if (!left_room_.Initialize(sample_rate_, reverb_delay) || !right_room_.Initialize(sample_rate_, reverb_delay)) return false;
	left_room_.SetMix(1.0f);
	right_room_.SetMix(1.0f);
	left_reverb_input_.assign(max_block_frames_, 0.0f);
	right_reverb_input_.assign(max_block_frames_, 0.0f);
	left_reverb_output_.assign(max_block_frames_, 0.0f);
	right_reverb_output_.assign(max_block_frames_, 0.0f);
	Reset();
	return true;
}

void BinauralPanner::SetCoordinate(const SpatialCoordinate& coordinate) {
	coordinate_ = NormalizeCoordinate(coordinate);
}

void BinauralPanner::SetDepthMap(const DepthMap& depth_map) {
	depth_map_ = depth_map;
}

void BinauralPanner::SetHeadRadius(float head_radius_m) {
	hrtf_.Prepare(sample_rate_, head_radius_m);
}

void BinauralPanner::SetRoomSize(float room_size) {
	room_size_ = std::clamp(room_size, 0.0f, 1.0f);
}

void BinauralPanner::SetExternalization(float amount) {
	externalization_ = std::clamp(amount, 0.0f, 1.0f);
}

void BinauralPanner::Reset() {
	left_itd_.Reset();
	right_itd_.Reset();
	left_lowpass_.Reset();
	right_lowpass_.Reset();
	left_pinna_notch_.Reset();
	right_pinna_notch_.Reset();
}

bool BinauralPanner::ProcessBlock(const float* input, size_t frames, float* left_output, float* right_output) {
	if (input == nullptr || left_output == nullptr || right_output == nullptr || frames == 0) return false;
	if (frames > max_block_frames_) return false;

	const DepthMapValue depth = depth_map_.Evaluate(coordinate_.distance_m);
	const HrtfCoefficients cues = hrtf_.Evaluate(coordinate_);
	left_lowpass_.Configure(XER::Audio::DSP::BiquadType::LowPass, sample_rate_,
	                        std::min(cues.left_lowpass_hz, depth.lowpass_hz), 0.707f);
	right_lowpass_.Configure(XER::Audio::DSP::BiquadType::LowPass, sample_rate_,
	                         std::min(cues.right_lowpass_hz, depth.lowpass_hz), 0.707f);
	left_pinna_notch_.Configure(XER::Audio::DSP::BiquadType::Notch, sample_rate_, cues.pinna_notch_hz, 1.25f);
	right_pinna_notch_.Configure(XER::Audio::DSP::BiquadType::Notch, sample_rate_, cues.pinna_notch_hz * 0.97f, 1.25f);

	left_room_.SetRoomSize(std::clamp(room_size_ + depth.reverb_send * 0.35f, 0.0f, 1.0f));
	right_room_.SetRoomSize(std::clamp(room_size_ * 0.96f + depth.reverb_send * 0.35f, 0.0f, 1.0f));
	left_room_.SetDamping(std::clamp(0.25f + coordinate_.distance_m * 0.012f, 0.2f, 0.82f));
	right_room_.SetDamping(std::clamp(0.28f + coordinate_.distance_m * 0.011f, 0.2f, 0.82f));

	const float room_send = std::clamp((depth.reflection_send * 0.68f + depth.reverb_send * 0.82f) * externalization_, 0.0f, 1.0f);
	for (size_t frame = 0; frame < frames; ++frame) {
		left_reverb_input_[frame] = input[frame] * room_send;
		right_reverb_input_[frame] = input[frame] * room_send * 0.96f;
	}
	if (!left_room_.ProcessBlock(left_reverb_input_.data(), frames, left_reverb_output_.data()) ||
	    !right_room_.ProcessBlock(right_reverb_input_.data(), frames, right_reverb_output_.data())) {
		return false;
	}

	const float rear_gain = DbToLinear(-cues.rear_shadow_db);
	const float presence_gain = DbToLinear(cues.frontal_presence_db);
	const float direct_scale = depth.gain * (0.72f + externalization_ * 0.28f);
	for (size_t frame = 0; frame < frames; ++frame) {
		const float dry = input[frame] * direct_scale;
		float left = left_itd_.ProcessFractional(dry, cues.left_delay_samples);
		float right = right_itd_.ProcessFractional(dry, cues.right_delay_samples);
		left = left_lowpass_.ProcessSample(left);
		right = right_lowpass_.ProcessSample(right);
		left = left_pinna_notch_.ProcessSample(left);
		right = right_pinna_notch_.ProcessSample(right);
		left *= cues.left_gain * rear_gain * presence_gain;
		right *= cues.right_gain * rear_gain * presence_gain;

		// Room contribution stays externalized but is not allowed to dominate
		// the direct HRTF cue. A small cross-bleed imitates acoustic crosstalk.
		const float room_scale = externalization_ * 0.52f;
		const float wet_left = left_reverb_output_[frame] * room_scale;
		const float wet_right = right_reverb_output_[frame] * room_scale;
		left_output[frame] = std::tanh(left + wet_left + wet_right * 0.055f);
		right_output[frame] = std::tanh(right + wet_right + wet_left * 0.055f);
	}
	return true;
}

std::string BinauralPanner::GetReport() const {
	std::ostringstream out;
	out << "BinauralPanner: az=" << coordinate_.azimuth_deg
	    << " el=" << coordinate_.elevation_deg
	    << " dist=" << coordinate_.distance_m
	    << " room=" << room_size_
	    << " externalization=" << externalization_
	    << "; " << hrtf_.Describe()
	    << "; " << depth_map_.Describe();
	return out.str();
}

}  // namespace XER::Audio::Spatial
