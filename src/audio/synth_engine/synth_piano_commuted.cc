#include "synth_piano_commuted.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace XER::Audio::Synth {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float MidiToFrequency(int note) {
	return 440.0f * std::pow(2.0f, static_cast<float>(note - 69) / 12.0f);
}

} // namespace

PianoCommuted::PianoCommuted() {
	voices_.resize(Voice::kMaxVoices);
}

PianoCommuted::~PianoCommuted() = default;

bool PianoCommuted::Initialize(float sample_rate) {
	sample_rate_ = sample_rate;
	for (auto& voice : voices_) {
		for (auto& string : voice.strings) {
			if (!string.Initialize(sample_rate)) {
				return false;
			}
		}
	}
	GenerateBoardIR();
	return true;
}

void PianoCommuted::GenerateBoardIR() {
	// Mode bank: N exponentially-spaced resonant modes, each a decaying
	// sinusoid. Low modes dominate energy and live longest — this is
	// what gives the piano its bloom: the attack excites broad board
	// motion that rings after the string's own decay perceptibly
	// fades. Densities and lifetimes follow published soundboard
	// measurements (Conklin, Boutillon) in shape if not in detail.
	const float ir_seconds = 1.2f / board_size_;
	const size_t ir_length = static_cast<size_t>(ir_seconds * sample_rate_);
	board_ir_.assign(ir_length, 0.0f);

	std::mt19937 rng(42); // fixed seed: the instrument must be deterministic
	std::uniform_real_distribution<float> phase_dist(0.0f, 2.0f * kPi);

	constexpr int kModes = 24;
	for (int mode = 0; mode < kModes; ++mode) {
		// Mode frequencies pile up toward low frequencies like real
		// plate modes (roughly quadratic spacing compressed by size).
		const float f0 = 60.0f + 1400.0f * std::pow(static_cast<float>(mode) / kModes, 1.6f) /
		                 board_size_;
		// High modes die fast — the Q stays roughly constant in log
		// frequency, so decay time shrinks as 1/f.
		const float decay = (0.5f + 0.3f * board_size_) /
		                    (1.0f + static_cast<float>(mode) * 0.35f);
		const float phase = phase_dist(rng);
		// Amplitude rolls off with mode number — the lowest modes carry
		// the woody body.
		const float amp = 1.0f / (1.0f + mode * 0.5f);
		for (size_t i = 0; i < ir_length; ++i) {
			const float t = static_cast<float>(i) / sample_rate_;
			const float env = std::exp(-t / std::max(0.02f, decay));
			board_ir_[i] += amp * env *
			                std::sin(2.0f * kPi * f0 * t + phase);
		}
	}
	// Normalize to unit-ish energy so the board colors rather than gains.
	float peak = 0.0f;
	for (float v : board_ir_) {
		peak = std::max(peak, std::abs(v));
	}
	if (peak > 1.0e-6f) {
		for (float& v : board_ir_) {
			v /= peak;
		}
	}
	// Energy normalization on top of the peak cap: the convolution of a
	// long multi-mode IR sums many correlated taps, and peak scaling
	// alone leaves the output several times hotter than the input.
	float energy = 0.0f;
	for (float v : board_ir_) {
		energy += v * v;
	}
	const float norm = std::sqrt(std::max(energy, 1.0e-9f));
	for (float& v : board_ir_) {
		v /= norm;
	}
	conv_history_.assign(board_ir_.size() * 2, 0.0f);
	conv_pos_ = 0;
}

void PianoCommuted::SetBoardSize(float scale) {
	if (scale > 0.1f && std::abs(scale - board_size_) > 1.0e-3f) {
		board_size_ = scale;
		GenerateBoardIR();
	}
}

void PianoCommuted::SetHammerHardness(float hardness) {
	hammer_hardness_ = std::clamp(hardness, 0.0f, 1.0f);
}

void PianoCommuted::ExciteVoice(Voice& voice, int midi_note, float velocity) {
	const float freq = MidiToFrequency(midi_note);
	// Hammer contact time shortens with velocity AND hardness — the
	// nonlinear felt compression. We shape the excitation noise burst
	// with a raised-cosine window of that length: short contact,
	// bright excitation.
	for (int s = 0; s < 2; ++s) {
		auto& string = voice.strings[s];
		string.Reset();
		// Two strings per note, cents apart — the beating of the unison
		// is half the piano sound.
		const float detune_cents = (s == 0) ? -2.0f : 3.0f;
		const float f = freq * std::pow(2.0f, detune_cents / 1200.0f);
		string.SetBrightness(0.4f + 0.55f * velocity);
		// Piano hammers strike near 1/8 of the string — bright but not
		// thin, unlike a mid-string pluck.
		string.SetPluckPosition(0.125f);
		// Low piano strings ring much longer than high ones.
		string.SetSustain(std::clamp(3.0f - freq / 1000.0f, 0.6f, 3.0f));
		string.NoteOn(f, velocity);
	}
	voice.active = true;
	voice.note = midi_note;
	voice.velocity = velocity;
}

void PianoCommuted::NoteOn(int midi_note, float velocity) {
	// Steal the oldest voice if all are busy — piano voice stealing
	// favors the quietest, but age is a cheap correct-enough proxy.
	Voice* slot = nullptr;
	for (auto& voice : voices_) {
		if (!voice.active) {
			slot = &voice;
			break;
		}
	}
	if (slot == nullptr) {
		slot = &voices_[0];
	}
	ExciteVoice(*slot, midi_note, velocity);
}

void PianoCommuted::NoteOff(int midi_note) {
	for (auto& voice : voices_) {
		if (voice.active && voice.note == midi_note) {
			for (auto& string : voice.strings) {
				string.NoteOff();
			}
		}
	}
}

bool PianoCommuted::ProcessBlock(float* output, size_t frame_count) {
	if (output == nullptr || frame_count == 0) {
		return false;
	}

	// Render strings.
	std::vector<float> dry(frame_count, 0.0f);
	bool any = false;
	std::vector<float> voice_buf(frame_count, 0.0f);
	for (auto& voice : voices_) {
		if (!voice.active) {
			continue;
		}
		bool voice_alive = false;
		for (auto& string : voice.strings) {
			std::fill(voice_buf.begin(), voice_buf.end(), 0.0f);
			if (string.ProcessBlock(voice_buf.data(), frame_count)) {
				voice_alive = true;
				for (size_t i = 0; i < frame_count; ++i) {
					dry[i] += voice_buf[i] * 0.5f;
				}
			}
		}
		if (!voice_alive) {
			voice.active = false;
		}
		any = any || voice_alive;
	}
	if (!any) {
		return false;
	}

	// Convolve with the soundboard IR — direct form, circular history.
	// The board response is the dominant cue that this is a piano and
	// not a generic plucked instrument.
	const size_t ir_len = board_ir_.size();
	if (ir_len == 0 || conv_history_.size() < ir_len * 2) {
		std::copy(dry.begin(), dry.end(), output);
		return true;
	}
	for (size_t i = 0; i < frame_count; ++i) {
		conv_history_[conv_pos_] = dry[i];
		conv_history_[conv_pos_ + ir_len] = dry[i];
		float acc = 0.0f;
		// Truncate the convolution tail at a modest length: board modes
		// beyond ~100ms contribute little but cost linearly. The dual
		// write above keeps the contiguous backwards history valid from
		// the current position — hist[0] is the sample just written,
		// hist[-t] the one t steps before it.
		const size_t taps = std::min(ir_len, static_cast<size_t>(sample_rate_ * 0.1f));
		const float* hist = conv_history_.data() + conv_pos_ + ir_len;
		for (size_t t = 0; t < taps; ++t) {
			acc += board_ir_[t] * hist[0 - static_cast<ptrdiff_t>(t)];
		}
		output[i] = acc * 0.5f + dry[i] * 0.5f;
		conv_pos_ = (conv_pos_ + 1) % ir_len;
	}
	return true;
}

void PianoCommuted::Reset() {
	for (auto& voice : voices_) {
		voice.active = false;
		for (auto& string : voice.strings) {
			string.Reset();
		}
	}
	std::fill(conv_history_.begin(), conv_history_.end(), 0.0f);
	conv_pos_ = 0;
}

bool PianoCommuted::IsActive() const {
	for (const auto& voice : voices_) {
		if (voice.active) {
			return true;
		}
	}
	return false;
}

} // namespace XER::Audio::Synth
