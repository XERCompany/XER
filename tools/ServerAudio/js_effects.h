// ServerAudio JS effect engine — V8-backed execution of effect scripts.
//
// Script format (see ./servering_effects/*.js):
//   REGISTER_EFFECT({
//       name: "warm echo",
//       id: "warm_echo",
//       parameters: [{ name: "wet", default: 0.5 }, ...],
//       process(buffer, parameters) {
//           buffer.mergeApplyFromIndex(3, buffer.lerp(1, buffer.readSample(3) * 4.2));
//           return buffer;
//       }
//   });
//
// `buffer` wraps the clip's interleaved f32 samples; methods:
//   length, channels, sampleRate          — properties
//   readSample(i) / writeSample(i, v)     — interleaved access
//   read(ch, frame) / write(ch, frame, v) — per-channel access
//   lerp(a, b[, t])      — a + (b - a) * t (t defaults to 0.5)
//   mergeApplyFromIndex(i, v) — buffer[i] += v (additive merge)
//   fill(v)              — constant fill
//   getChannelData(ch)   — Float32Array copy of one channel
//   toArray()            — plain Array copy
// `parameters` is a plain object {name: value} built from the declared
// parameter defaults overlaid with `k=v` overrides from `apply`.
//
// Compiled only under ENABLE_V8 (XER_SERVERAUDIO_V8); without V8 every
// entry point reports unavailability.
#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace ServerAudioJs {

bool Available();

// Lazily spins up the V8 platform + isolate + context.
bool Init(std::string* error);

// Evaluates `source`; every REGISTER_EFFECT({...}) call inside registers an
// effect under its `id`. Returns the registered ids.
bool LoadScript(const std::string& name_hint,
                const std::string& source,
                std::vector<std::string>* ids,
                std::string* error);

bool HasEffect(const std::string& id);
std::vector<std::string> ListIds();

struct EffectMeta {
	std::string id;
	std::string name;
	std::map<std::string, float> params;  // declared name -> default
};

bool GetMeta(const std::string& id, EffectMeta* out);

// Runs the effect's process(buffer, parameters) on interleaved samples
// in place. `overrides` are plain "name" -> value pairs (apply args).
bool Run(const std::string& id,
         float* samples, size_t count,
         int channels, int sample_rate,
         const std::map<std::string, float>& overrides,
         std::string* error);

void Shutdown();

}  // namespace ServerAudioJs
