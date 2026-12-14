#include "fx_amp_guitar.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxAmpGuitar::FxAmpGuitar() = default;
FxAmpGuitar::~FxAmpGuitar() = default;

bool FxAmpGuitar::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	ConfigureToneStack();
	// Anti-alias bracket around the nonlinear core: band-limit what
	// enters the clipper and what leaves it. This is the cheap-defense
	// approximation — full quality needs true polyphase oversampling,
	// which the convolution/oversampling infrastructure can add later;
	// even so, band-limiting at 0.35 Nyquist removes the worst foldback.
	aa_pre_.Configure(DSP::BiquadType::LowPass, sample_rate_, sample_rate_ * 0.35f, 0.7071f);
	aa_post_.Configure(DSP::BiquadType::LowPass, sample_rate_, sample_rate_ * 0.35f, 0.7071f);
	oversampler_ready_ = oversampler_.Initialize(4, sample_rate);
	return true;
}

void FxAmpGuitar::SetGain(float gain) { gain_ = std::clamp(gain, 0.0f, 1.0f); }
void FxAmpGuitar::SetToneBass(float v) { bass_ = std::clamp(v, -1.0f, 1.0f); ConfigureToneStack(); }
void FxAmpGuitar::SetToneMid(float v) { mid_ = std::clamp(v, -1.0f, 1.0f); ConfigureToneStack(); }
void FxAmpGuitar::SetToneTreble(float v) { treble_ = std::clamp(v, -1.0f, 1.0f); ConfigureToneStack(); }
void FxAmpGuitar::SetPresence(float v) { presence_ = std::clamp(v, -1.0f, 1.0f); ConfigureToneStack(); }
void FxAmpGuitar::SetOutputLevel(float v) { output_level_ = std::clamp(v, 0.0f, 1.0f); }
void FxAmpGuitar::SetMix(float wet) { mix_ = std::clamp(wet, 0.0f, 1.0f); }

// The tone stack approximation: fixed-frequency shelving/peaking
// sections at the classic frequencies. The real passive FMV stack is
// interactive (turning bass changes the mids), but the independent-band
// approximation covers the usable range of the original.
void FxAmpGuitar::ConfigureToneStack() {
	// BiquadProcessor has no shelf type — approximate the shelves with
	// low/high-pass-weighted peak behavior using band-passed boosts in
	// the process loop instead. Here configure only what exists:
	mid_peak_.Configure(DSP::BiquadType::BandPass, sample_rate_, 650.0f, 0.8f);
	presence_peak_.Configure(DSP::BiquadType::BandPass, sample_rate_, 4200.0f, 0.9f);
}

// One preamp stage: tanh clip into a one-pole low-pass. The interstage
// filtering is what separates amp modeling from a plain waveshaper —
// tube stages lose bandwidth as gain rises.
float FxAmpGuitar::PreampStage::Process(float x, float drive, float lp_coeff) {
	const float clipped = std::tanh(x * drive) / std::tanh(drive);
	lp_state += lp_coeff * (clipped - lp_state);
	return lp_state;
}

bool FxAmpGuitar::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	// Drive maps 0..1 onto 1..30 — the useful span from cleanish to lead.
	const float drive = 1.0f + gain_ * 29.0f;
	// Higher gain -> darker interstage filters, like the real circuits.
	const float stage_lp = 0.5f - gain_ * 0.3f;
	const float dry = 1.0f - mix_;

	// The preamp cascade is the nonlinear part — it runs inside the
	// oversampler (4x). The tone stack is linear and stays at base
	// rate. One-pole coefficient rescaled for the os rate so the
	// interstage bandwidths keep their time constants:
	// c_os = 1 - (1-c)^(1/factor).
	const bool os = oversampler_ready_;
	const float stage_lp_os = os
		? 1.0f - std::pow(1.0f - stage_lp, 0.25f)
		: stage_lp;

	for (size_t i = 0; i < frame_count; ++i) {
		float x;
		if (os) {
			x = oversampler_.Process(input[i], [&](float v) {
				for (auto& stage : stages_) {
					v = stage.Process(v, drive, stage_lp_os);
				}
				return v;
			});
		} else {
			x = aa_pre_.ProcessSample(input[i]);
			for (auto& stage : stages_) {
				x = stage.Process(x, drive, stage_lp);
			}
			x = aa_post_.ProcessSample(x);
		}

		// Tone shaping: parallel band extraction, additive boost/cut.
		// The band-passed part scaled by the control is added to the
		// signal — positive settings emphasize, negative attenuate.
		const float mid_band = mid_peak_.ProcessSample(x);
		const float pres_band = presence_peak_.ProcessSample(x);
		x += mid_band * mid_ * 1.5f + pres_band * (treble_ * 0.7f + presence_ * 0.9f);
		// Bass approximated by subtracting the high content scaled by
		// the bass control inverse — the simple shelving trick.
		x += (x - pres_band - mid_band) * bass_ * 0.6f;

		output[i] = input[i] * dry + x * output_level_ * mix_;
	}
	return true;
}

void FxAmpGuitar::Reset() {
	for (auto& stage : stages_) {
		stage.Reset();
	}
	bass_shelf_.Reset();
	mid_peak_.Reset();
	treble_shelf_.Reset();
	presence_peak_.Reset();
	aa_pre_.Reset();
	aa_post_.Reset();
	oversampler_.Reset();
}

std::string FxAmpGuitar::GetReport() const {
	return "GuitarAmp: gain=" + std::to_string(gain_) +
		" b/m/t=" + std::to_string(bass_) + "/" + std::to_string(mid_) +
		"/" + std::to_string(treble_);
}

}  // namespace XER::Audio::FX
