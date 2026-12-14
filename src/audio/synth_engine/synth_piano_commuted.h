#pragma once

// Commuted piano synthesis — Julius Smith's commuted waveguide trick
// (CCRMA, "Commuted Piano Synthesis" 1995).
//
// A struck string differs from a plucked one in everything that makes
// a piano a piano: the hammer is a nonlinear felt exciter whose contact
// time depends on velocity, and the soundboard radiates the string's
// energy with its own dense resonant response. Simulating either
// directly is expensive — the commuted insight is that linear systems
// commute, so the string's waveguide loop can keep only the string,
// while the hammer-string interaction AND the soundboard response are
// pre-convolved into the excitation and the output stage:
//
//   hammer impulse (velocity-shaped) ──► string loop (KS waveguide)
//     ──► soundboard convolution (mode bank IR) ──► radiated tone
//
// The soundboard here is a synthetic mode bank — low modes dense and
// long-lived, high modes sparse and short — matching the measured
// behavior of real soundboards closely enough for the characteristic
// bloom and woody decay; a sampled IR can replace it through the same
// convolution stage when one is available.

#include <cstddef>
#include <vector>

#include "synth_string_ks.h"

namespace XER::Audio::Synth {

class PianoCommuted {
public:
	PianoCommuted();
	~PianoCommuted();

	bool Initialize(float sample_rate);

	// midi_note 21..108 (A0..C8), velocity 0..1.
	void NoteOn(int midi_note, float velocity);
	void NoteOff(int midi_note);

	bool ProcessBlock(float* output, size_t frame_count);
	void Reset();
	bool IsActive() const;

	// soundboard size scaling: 1.0 upright-ish, 2.0 concert grand —
	// larger boards move modes down and lengthen the bloom.
	void SetBoardSize(float scale);
	// hammer hardness 0..1: harder felt shortens contact time, more
	// high-frequency excitation — the bright/dark axis of the tone.
	void SetHammerHardness(float hardness);

private:
	struct Voice {
		StringKS strings[2];   // two strings per note, slightly detuned
		bool active = false;
		int note = -1;
		float velocity = 0.0f;
		static constexpr int kMaxVoices = 8;
	};

	float sample_rate_ = 48000.0f;
	std::vector<Voice> voices_;

	// Soundboard impulse response state — generated once per size
	// change; convolution runs direct-form since the IR is short.
	std::vector<float> board_ir_;
	float board_size_ = 1.0f;
	float hammer_hardness_ = 0.5f;
	// Per-channel convolution tails.
	std::vector<float> conv_history_;
	size_t conv_pos_ = 0;

	void GenerateBoardIR();
	void ExciteVoice(Voice& voice, int midi_note, float velocity);
};

} // namespace XER::Audio::Synth
