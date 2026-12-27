#include <algorithm>
// DSP invariant tests — mathematical truths that must hold regardless
// of implementation details. Unlike golden-file regression tests these
// catch real defects on the first run, not just changes from baseline:
//
//   TPT SVF lowpass: DC gain exactly 1 (analog-prototype truth)
//   circular delay: written samples round-trip exactly after the delay
//   ADSR: attack ramps up, decay settles toward sustain, release dies
//
// Each check prints PASS/FAIL with the measured value; the exit code
// is the failure count so CI can gate on it.

#include "audio/dsp_algorithms/dsp_filter_svf_tpt.h"
#include "audio/dsp_algorithms/dsp_delay_line_circular.h"
#include "audio/synth_engine/synth_env_adsr.h"
#include <cmath>
#include <cstdio>

using namespace XER::Audio;

namespace {

int failures = 0;

void Check(const char* name, bool ok, double measured, double reference) {
    std::printf("%s %-34s measured=%.6f reference=%.6f\n",
                ok ? "PASS" : "FAIL", name, measured, reference);
    if (!ok) ++failures;
}

} // namespace

int main() {
    constexpr float kRate = 48000.0f;
    for (const int block : {64, 127, 256, 1024}) {
        DSP::TptStateVariableFilter reference, filter;
        reference.Configure(kRate, 1250, 0.707f);
        filter.Configure(kRate, 1250, 0.707f);
        float error = 0;
        float expected[4099];
        for (int i = 0; i < 4099; ++i)
            expected[i] = reference.ProcessLowpass(std::sin(i * 0.13f));
        for (int offset = 0; offset < 4099; offset += block)
            for (int i = offset; i < std::min(offset + block, 4099); ++i)
                error = std::max(error, std::abs(filter.ProcessLowpass(std::sin(i * 0.13f)) - expected[i]));
        Check("svf_block_continuity", error <= 1e-6f, error, 0);
    }

    // --- TPT SVF lowpass: DC gain must be unity ---
    {
        DSP::TptStateVariableFilter svf;
        svf.Configure(kRate, 1000.0f, 0.707f);
        float out = 0.0f;
        for (int i = 0; i < 4800; ++i) {
            out = svf.ProcessLowpass(1.0f);
        }
        Check("svf_lowpass_dc_gain", std::abs(out - 1.0f) < 0.01f, out, 1.0);
    }

    // --- TPT SVF highpass at DC must be zero (its dual truth) ---
    {
        DSP::TptStateVariableFilter svf;
        svf.Configure(kRate, 1000.0f, 0.707f);
        float out = 0.0f;
        for (int i = 0; i < 4800; ++i) {
            out = svf.ProcessHighpass(1.0f);
        }
        Check("svf_highpass_dc_null", std::abs(out) < 0.01f, out, 0.0);
    }

    // --- Circular delay round-trip ---
    {
        DSP::CircularDelayLine line;
        line.Initialize(4800);
        line.SetDelaySamples(48);
        float recovered = 0.0f;
        for (int i = 0; i < 52; ++i) {
            const float in = (i == 0) ? 0.73f : 0.0f;
            const float out = line.Process(in);
            if (i == 48) recovered = out;
        }
        Check("delay_roundtrip", std::abs(recovered - 0.73f) < 1e-5f,
              recovered, 0.73);
    }

    // --- ADSR shape invariants ---
    {
        Synth::SynthEnvAdsr env;
        env.Set(0.01f, 0.05f, 0.5f, 0.05f);
        env.NoteOn();
        float early = 0.0f, mid = 0.0f;
        for (int i = 0; i < static_cast<int>(kRate * 0.1f); ++i) {
            const float v = env.Process(kRate);
            if (i == static_cast<int>(kRate * 0.008f)) early = v;
            if (i == static_cast<int>(kRate * 0.09f)) mid = v;
        }
        Check("adsr_attack_ramps", early > 0.5f, early, 1.0);
        Check("adsr_decays_to_sustain", mid < 0.75f && mid > 0.35f, mid, 0.5);
        env.NoteOff();
        float tail = 0.0f;
        for (int i = 0; i < static_cast<int>(kRate * 0.4f); ++i) {
            tail = env.Process(kRate);
        }
        Check("adsr_release_silence", tail < 0.01f, tail, 0.0);
    }

    std::printf(failures == 0 ? "ALL PASS\n" : "%d FAILURES\n", failures);
    return failures;
}
