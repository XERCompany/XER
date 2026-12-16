// ServerAudio — TCP audio processing server built on the XER src/ API.
//
// Line-based text protocol (one command per line, one reply line each,
// replies start with "OK" or "ERR"):
//   load <path>                         -> OK <id> <rate> <channels> <frames>
//   push <rate> <channels> <frames>     -> (header line, then raw f32 LE
//      interleaved bytes, frames*channels*4 of them) -> OK <id>
//   pull <id>                           -> OKBIN <rate> <channels> <frames>
//      (header line, then raw f32 LE interleaved bytes)
//   postprocess <id>                    -> OK <id> peak=<p>  (peak normalize)
//   analyze <id>                        -> OK <id> peak=<p> rms=<r> dc=<d>
//   convert <id> <kbps>                 -> OK <id> bitrate=<k> frames=<n>
//      (lossy mp3 encode/decode roundtrip at the given bitrate)
//   effects                             -> OK <name>,<name>,...
//   scripts                             -> OK <name>,<name>,...  (loaded js)
//   loadscript <name> <bytes>           -> (header, then raw js) -> OK <name>
//   history                             -> OK <count>|<ts@peer>|...
//   pipebegin <rate> <channels>         -> OK <id>
//   pipechunk <id> <frames>             -> (header, then raw f32 LE) -> OK <n>
//   pipeend <id>                        -> OK <id>
//   apply <id> <effect> [node.param=v]  -> OK <id> <effect> peak=<p> rms=<r>
//      (effect may be a built-in preset or a loaded script name)
//   info <id>                           -> OK <id> rate=.. channels=.. ...
//   reset <id>                          -> OK <id>
//   save <id> <path>                    -> OK <path> <bytes>
//   delete <id>                         -> OK <id>
//   list                                -> OK <id>,<id>,...
//   quit                                -> OK bye (closes the connection)
//
// Loaded audio is kept in memory and in the XER persistent cache
// (scope "server_audio", key = id), so ids survive a server restart.
//
// Usage: ServerAudio.exe [--bind <address>] [--port <port>]
//        (default 127.0.0.1:7450; use --bind 0.0.0.0 for network access)
//        [--effects-dir <dir>] — JS effect scripts directory, default
//        ./servering_effects (all *.js files are loaded at startup)
//
// A JS effect script is a JSON-compatible module:
//   module.exports = {
//     "name": "warm_echo",
//     "chain": [
//       { "effect": "<preset>", "params": { "node.param": 0.5 } }
//     ]
//   };
// Everything before the first '{' is ignored (export wrappers etc.).

#include <winsock2.h>
#include <windows.h>
#include <objbase.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio/audio_core/audio_source_loader.h"
#include "audio/effects_rack/custom_effect.h"
#include "audio/effects_rack/custom_effect_invoke.h"
#include "audio/file_io_codecs/codec_ffmpeg_encode_helper.h"
#include "audio/file_io_codecs/codec_file_streamer.h"
#include "audio/file_io_codecs/codec_mp3_lame.h"
#include "audio/file_io_codecs/codec_wav_float.h"
#include "audio/file_io_codecs/codec_wav_pcm.h"
#include "audio/fx_customs/fx_customs_presets.h"
#include "cache/cache_entry.h"
#include "cache/cache_manager.h"
#include "content/network/socket/platform/socket_platform.h"
#include "content/network/socket/socket_server.h"
#include "content/network/socket/tcp_client_socket.h"
#include "helper/jsoncpp_helper.h"
#include "helper/string_utils.h"
#include "js_effects.h"

namespace {

namespace AudioCore = XER::Audio::Core;
namespace Codec = XER::Audio::CodecIO;
namespace FX = XER::Audio::FX;
namespace Str = XER::Helper::String;
using XER::Cache::CacheManager;
using XER::Network::Socket::SocketServer;
using XER::Network::Socket::TcpClientSocket;

constexpr char kCacheScope[] = "server_audio";
constexpr char kOriginalName[] = "original.wav";
constexpr char kCurrentName[] = "current.wav";
constexpr char kMetaName[] = "meta.txt";
constexpr std::uint16_t kDefaultPort = 7450;

struct AudioClip {
	std::vector<float> original;  // interleaved
	std::vector<float> current;   // interleaved, effects applied
	int sample_rate = 0;
	int channels = 0;
	std::string source;
	std::vector<std::string> effects;
};

std::mutex g_clips_mutex;
std::map<std::string, std::shared_ptr<AudioClip>> g_clips;

// --- JS effect scripts (loaded from ./servering_effects or via loadscript) --

struct ScriptStep {
	std::string effect;
	std::map<std::string, float> params;
};

struct ScriptEffect {
	std::string name;
	std::string file;    // source file or "(socket)"
	std::string source;  // original js text
	std::vector<ScriptStep> steps;  // JSON-chain fallback format
	bool is_js = false;             // registered in the V8 engine
	std::map<std::string, float> js_params;  // declared params (js path)
};

std::mutex g_scripts_mutex;
std::map<std::string, ScriptEffect> g_scripts;
std::filesystem::path g_effects_dir = "servering_effects";

// --- connection history -----------------------------------------------------

std::mutex g_history_mutex;
std::deque<std::string> g_history;
constexpr size_t kHistoryLimit = 256;

void RecordHistory(const std::string& event) {
	std::time_t now = std::time(nullptr);
	char ts[32] = {};
	std::tm tm_buf{};
	localtime_s(&tm_buf, &now);
	std::strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%S", &tm_buf);
	std::lock_guard lock(g_history_mutex);
	g_history.push_back(std::string(ts) + " " + event);
	while (g_history.size() > kHistoryLimit) g_history.pop_front();
}

// Parses a JSON-chain effect script (fallback format — a JSON object
// possibly wrapped in module boilerplate). Returns false with `error` set
// on malformed content.
bool ParseScriptSource(const std::string& name_hint,
                       const std::string& source, ScriptEffect* out,
                       std::string* error) {
	const size_t open = source.find('{');
	const size_t close = source.rfind('}');
	if (open == std::string::npos || close <= open) {
		*error = "no JSON object in script";
		return false;
	}
	const Json::Value root =
	    XER::Helper::JsonCppHelper::Parse(source.substr(open, close - open + 1));
	if (root.isNull() || !root.isObject()) {
		*error = "script JSON parse failed";
		return false;
	}
	out->name = root.get("name", name_hint).asString();
	if (out->name.empty()) out->name = name_hint;
	const Json::Value chain = root.get("chain", Json::Value());
	if (!chain.isArray() || chain.empty()) {
		*error = "script has no 'chain' array";
		return false;
	}
	for (const Json::Value& step : chain) {
		ScriptStep s;
		s.effect = step.get("effect", "").asString();
		if (s.effect.empty()) {
			*error = "chain step without 'effect'";
			return false;
		}
		if (!FX::Customs::IsFxCustomPresetSupported(s.effect)) {
			*error = "chain step uses unknown effect " + s.effect;
			return false;
		}
		const Json::Value params = step.get("params", Json::Value());
		if (params.isObject()) {
			for (const std::string& key : params.getMemberNames()) {
				s.params[key] = params.get(key, 0.0).asFloat();
			}
		}
		out->steps.push_back(std::move(s));
	}
	out->source = source;
	return true;
}

// Routes one script source: REGISTER_EFFECT scripts go through the V8
// engine, plain JSON manifests fall back to the chain parser.
bool LoadScriptSource(const std::string& name_hint,
                      const std::string& source,
                      const std::string& file, std::string* error) {
	if (source.find("REGISTER_EFFECT") != std::string::npos) {
		if (!ServerAudioJs::Init(error)) return false;
		std::vector<std::string> ids;
		if (!ServerAudioJs::LoadScript(name_hint, source, &ids, error)) {
			return false;
		}
		for (const std::string& js_id : ids) {
			ScriptEffect script;
			script.name = js_id;
			script.file = file;
			script.source = source;
			script.is_js = true;
			ServerAudioJs::EffectMeta meta;
			if (ServerAudioJs::GetMeta(js_id, &meta)) {
				script.name = meta.name;
				script.js_params = meta.params;
			}
			std::lock_guard lock(g_scripts_mutex);
			g_scripts[js_id] = std::move(script);
		}
		return true;
	}
	ScriptEffect script;
	if (!ParseScriptSource(name_hint, source, &script, error)) return false;
	script.file = file;
	std::lock_guard lock(g_scripts_mutex);
	g_scripts[script.name] = std::move(script);
	return true;
}

bool LoadScriptFile(const std::filesystem::path& path, std::string* error) {
	Codec::CodecFileStreamer file;
	if (!file.OpenRead(path.string())) {
		*error = "cannot open " + path.string();
		return false;
	}
	std::error_code ec;
	const auto size = std::filesystem::file_size(path, ec);
	if (ec || size == 0) {
		*error = "cannot size " + path.string();
		return false;
	}
	std::string source(size, '\0');
	file.ReadBytes(reinterpret_cast<std::uint8_t*>(source.data()), size);
	file.Close();
	return LoadScriptSource(path.stem().string(), source,
	                        path.filename().string(), error);
}

void Log(const std::string& text);

size_t ScanEffectsDir() {
	std::error_code ec;
	if (!std::filesystem::is_directory(g_effects_dir, ec)) return 0;
	size_t loaded = 0;
	for (const auto& entry :
	     std::filesystem::directory_iterator(g_effects_dir, ec)) {
		if (!entry.is_regular_file() ||
		    Str::ToLowerAscii(entry.path().extension().string()) != ".js") {
			continue;
		}
		std::string error;
		if (LoadScriptFile(entry.path(), &error)) {
			++loaded;
			Log("script loaded: " + entry.path().filename().string());
		} else {
			Log("script skipped " + entry.path().filename().string() + ": " +
			    error);
		}
	}
	return loaded;
}

void Log(const std::string& text) {
	std::printf("[ServerAudio] %s\n", text.c_str());
	std::fflush(stdout);
}

std::string NewId() {
	GUID guid{};
	if (FAILED(CoCreateGuid(&guid))) return {};
	wchar_t text[64] = {};
	if (StringFromGUID2(guid, text, 64) == 0) return {};
	const std::string id = Str::ToLowerAscii(Str::WideToUtf8(text));
	return Str::ReplaceAll(Str::ReplaceAll(id, "{", ""), "}", "");
}

std::filesystem::path ToPath(const std::string& utf8) {
	return std::filesystem::path(Str::Utf8ToWide(utf8));
}

template <typename T>
bool ParseNumber(std::string_view text, T* out) {
	const auto result =
	    std::from_chars(text.data(), text.data() + text.size(), *out);
	return result.ec == std::errc() && result.ptr == text.data() + text.size();
}

// Interleaved samples are stored as a float WAV payload; rate/channels
// live in meta.txt because WavFloatCodec writes a fixed mono header.
bool PersistSamples(const std::string& id, const char* name,
                    const std::vector<float>& samples, std::string* error) {
	std::vector<std::uint8_t> bytes;
	if (!Codec::WavFloatCodec().Encode32(samples.data(), samples.size(),
	                                     bytes)) {
		*error = "failed to encode cache payload";
		return false;
	}
	return CacheManager::Instance().WritePersistentBinary(kCacheScope, id, name,
	                                                     bytes, error);
}

bool LoadSamples(const std::string& id, const char* name,
                 std::vector<float>* samples, std::string* error) {
	std::vector<std::uint8_t> bytes;
	if (!CacheManager::Instance().ReadPersistentBinary(kCacheScope, id, name,
	                                                  &bytes, error)) {
		return false;
	}
	if (!Codec::WavFloatCodec().Decode32(bytes.data(), bytes.size(),
	                                     *samples)) {
		*error = "cache payload is corrupt";
		return false;
	}
	return true;
}

bool PersistMeta(const std::string& id, const AudioClip& clip,
                 std::string* error) {
	const std::string text =
	    Str::BuildKeyValueLine("sample_rate", std::to_string(clip.sample_rate)) +
	    "\n" + Str::BuildKeyValueLine("channels", std::to_string(clip.channels)) +
	    "\n" + Str::BuildKeyValueLine("source", clip.source) + "\n" +
	    Str::BuildKeyValueLine("effects", Str::Join(clip.effects, ",")) + "\n";
	return CacheManager::Instance().WritePersistentText(kCacheScope, id,
	                                                   kMetaName, text, error);
}

bool PersistCurrent(const std::string& id, const AudioClip& clip,
                    std::string* error) {
	return PersistSamples(id, kCurrentName, clip.current, error) &&
	       PersistMeta(id, clip, error);
}

std::shared_ptr<AudioClip> RestoreFromCache(const std::string& id) {
	std::string meta, error;
	if (!CacheManager::Instance().ReadPersistentText(kCacheScope, id, kMetaName,
	                                                &meta, &error)) {
		return nullptr;
	}
	auto clip = std::make_shared<AudioClip>();
	for (const std::string& line : Str::SplitLines(meta)) {
		const size_t eq = line.find('=');
		if (eq == std::string::npos) continue;
		const std::string key = Str::TrimAsciiWhitespaceCopy(line.substr(0, eq));
		const std::string value =
		    Str::TrimAsciiWhitespaceCopy(line.substr(eq + 1));
		if (key == "sample_rate") ParseNumber(std::string_view(value), &clip->sample_rate);
		if (key == "channels") ParseNumber(std::string_view(value), &clip->channels);
		if (key == "source") clip->source = value;
		if (key == "effects" && !value.empty()) clip->effects = Str::Split(value, ',');
	}
	if (clip->sample_rate <= 0 || clip->channels <= 0 ||
	    !LoadSamples(id, kOriginalName, &clip->original, &error) ||
	    !LoadSamples(id, kCurrentName, &clip->current, &error)) {
		return nullptr;
	}
	return clip;
}

// Caller must hold g_clips_mutex.
std::shared_ptr<AudioClip> FindClipLocked(const std::string& id) {
	const auto it = g_clips.find(id);
	if (it != g_clips.end()) return it->second;
	auto clip = RestoreFromCache(id);
	if (clip) g_clips[id] = clip;
	return clip;
}

size_t FrameCount(const AudioClip& clip) {
	return clip.current.size() / static_cast<size_t>(clip.channels);
}

std::string HandleLoad(const std::string& path) {
	if (path.empty()) return "ERR usage: load <path>";
	AudioCore::AudioSourceLoadOptions options;
	options.input_path = ToPath(path);
	options.target_channels = 0;  // keep the source channel layout
	AudioCore::AudioSourceBuffer buffer;
	std::string error;
	if (!AudioCore::AudioSourceLoader::Load(options, &buffer, &error)) {
		return "ERR " + error;
	}
	// Keep the source sample rate instead of the loader's default.
	if (buffer.original_sample_rate > 0 &&
	    buffer.original_sample_rate != buffer.sample_rate) {
		options.target_sample_rate = buffer.original_sample_rate;
		buffer = {};
		if (!AudioCore::AudioSourceLoader::Load(options, &buffer, &error)) {
			return "ERR " + error;
		}
	}
	if (buffer.samples.empty() || buffer.channels <= 0) {
		return "ERR decoded audio is empty";
	}

	const std::string id = NewId();
	if (id.empty()) return "ERR failed to create id";
	auto clip = std::make_shared<AudioClip>();
	clip->sample_rate = buffer.sample_rate;
	clip->channels = buffer.channels;
	clip->source = path;
	clip->original = std::move(buffer.samples);
	clip->current = clip->original;
	if (!PersistSamples(id, kOriginalName, clip->original, &error) ||
	    !PersistCurrent(id, *clip, &error)) {
		return "ERR cache: " + error;
	}
	{
		std::lock_guard lock(g_clips_mutex);
		g_clips[id] = clip;
	}
	Log("loaded " + path + " -> " + id);
	return "OK " + id + " " + std::to_string(clip->sample_rate) + " " +
	       std::to_string(clip->channels) + " " +
	       std::to_string(FrameCount(*clip));
}

// Runs one effect package on the clip's working buffer. Caller holds
// g_clips_mutex.
bool ApplyPackageToClip(const AudioClip& clip, FX::CustomEffectPackage& package,
                        float* peak, float* rms, std::string* error) {
	std::vector<float> output;
	FX::CustomEffectReport report;
	if (!FX::RunCustomEffectPackageInterleaved(
	        package, static_cast<float>(clip.sample_rate), clip.current,
	        clip.channels, &output, &report, error)) {
		return false;
	}
	const_cast<AudioClip&>(clip).current = std::move(output);
	*peak = report.peak;
	*rms = report.rms;
	return true;
}

bool SetPackageParam(FX::CustomEffectPackage& package,
                     const std::string& kv_text, std::string* error) {
	const std::vector<std::string> kv = Str::Split(kv_text, '=');
	const size_t dot = kv.empty() ? std::string::npos : kv[0].rfind('.');
	float value = 0.0f;
	if (kv.size() != 2 || dot == std::string::npos ||
	    !ParseNumber(std::string_view(kv[1]), &value)) {
		*error = "bad parameter " + kv_text + " (expected node.param=value)";
		return false;
	}
	if (!FX::InvokeCustomEffectParameter(&package, kv[0].substr(0, dot),
	                                     kv[0].substr(dot + 1), value)) {
		*error = "no node " + kv[0].substr(0, dot);
		return false;
	}
	return true;
}

// Applies a loaded script effect. JS (V8) scripts run process() on the
// buffer with `k=v` overrides; JSON-chain scripts run their steps in order.
std::string HandleApplyScript(const std::string& id,
                              const ScriptEffect& script,
                              const std::vector<std::string>& param_args,
                              const std::string& script_key) {
	std::map<std::string, float> overrides;
	for (const std::string& kv_text : param_args) {
		const size_t eq = kv_text.find('=');
		float value = 0.0f;
		if (eq == std::string::npos ||
		    !ParseNumber(std::string_view(kv_text).substr(eq + 1), &value)) {
			return "ERR bad parameter " + kv_text + " (expected name=value)";
		}
		overrides[kv_text.substr(0, eq)] = value;
	}
	if (script.is_js) {
		std::lock_guard lock(g_clips_mutex);
		auto clip = FindClipLocked(id);
		if (!clip) return "ERR unknown id " + id;
		std::string error;
		if (!ServerAudioJs::Run(script_key,
		                        clip->current.data(), clip->current.size(),
		                        clip->channels, clip->sample_rate, overrides,
		                        &error)) {
			return "ERR " + error;
		}
		clip->effects.push_back("script:" + script.name);
		if (!PersistCurrent(id, *clip, &error)) return "ERR cache: " + error;
		Log("applied js script " + script.name + " to " + id);
		return "OK " + id + " " + script.name;
	}
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	float last_peak = 0.0f, last_rms = 0.0f;
	for (const ScriptStep& step : script.steps) {
		FX::CustomEffectPackage package =
		    FX::Customs::BuildFxCustomPreset(step.effect);
		std::string error;
		for (const auto& [key, value] : step.params) {
			if (!FX::InvokeCustomEffectParameter(&package,
				key.substr(0, key.rfind('.')), key.substr(key.rfind('.') + 1),
				value)) {
				return "ERR script " + script.name + ": no node " + key;
			}
		}
		if (!ApplyPackageToClip(*clip, package, &last_peak, &last_rms, &error)) {
			return "ERR script " + script.name + "@" + step.effect + ": " +
			       error;
		}
	}
	clip->effects.push_back("script:" + script.name);
	std::string error;
	if (!PersistCurrent(id, *clip, &error)) return "ERR cache: " + error;
	Log("applied script " + script.name + " to " + id);
	return "OK " + id + " " + script.name + " peak=" +
	       std::to_string(last_peak) + " rms=" + std::to_string(last_rms);
}

std::string HandleApply(const std::vector<std::string>& args) {
	if (args.size() < 3) {
		return "ERR usage: apply <id> <effect> [node.param=value ...]";
	}
	const std::string& id = args[1];
	const std::string& effect = args[2];
	{
		std::lock_guard lock(g_scripts_mutex);
		const auto it = g_scripts.find(effect);
		if (it != g_scripts.end()) {
			const std::vector<std::string> param_args(args.begin() + 3,
			                                          args.end());
			const ScriptEffect script = it->second;
			return HandleApplyScript(id, script, param_args, it->first);
		}
	}
	if (!FX::Customs::IsFxCustomPresetSupported(effect)) {
		return "ERR unknown effect " + effect + " (see: effects, scripts)";
	}

	FX::CustomEffectPackage package = FX::Customs::BuildFxCustomPreset(effect);
	for (size_t i = 3; i < args.size(); ++i) {
		std::string error;
		if (!SetPackageParam(package, args[i], &error)) {
			return "ERR " + error;
		}
	}

	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	float peak = 0.0f, rms = 0.0f;
	std::string error;
	if (!ApplyPackageToClip(*clip, package, &peak, &rms, &error)) {
		return "ERR " + error;
	}
	clip->effects.push_back(effect);
	if (!PersistCurrent(id, *clip, &error)) return "ERR cache: " + error;
	Log("applied " + effect + " to " + id);
	return "OK " + id + " " + effect + " peak=" + std::to_string(peak) +
	       " rms=" + std::to_string(rms);
}

// Binary push: the raw payload lands in `bytes` (frames*channels*4 f32 LE).
std::string HandlePush(int rate, int channels, std::int64_t frames,
                       const std::vector<std::uint8_t>& bytes) {
	if (rate <= 0 || channels <= 0 || frames <= 0 ||
	    bytes.size() < static_cast<size_t>(frames) * channels * sizeof(float)) {
		return "ERR bad push parameters";
	}
	const std::string id = NewId();
	if (id.empty()) return "ERR failed to create id";
	auto clip = std::make_shared<AudioClip>();
	clip->sample_rate = rate;
	clip->channels = channels;
	clip->source = "(socket push)";
	const size_t count = static_cast<size_t>(frames) * channels;
	clip->original.resize(count);
	std::memcpy(clip->original.data(), bytes.data(), count * sizeof(float));
	clip->current = clip->original;
	std::string error;
	if (!PersistSamples(id, kOriginalName, clip->original, &error) ||
	    !PersistCurrent(id, *clip, &error)) {
		return "ERR cache: " + error;
	}
	{
		std::lock_guard lock(g_clips_mutex);
		g_clips[id] = clip;
	}
	Log("pushed " + id);
	return "OK " + id;
}

// Fills `payload` with the raw f32 LE interleaved buffer for `pull`.
std::string HandlePull(const std::string& id,
                       std::vector<std::uint8_t>* payload,
                       int* rate, int* channels) {
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	const size_t count = clip->current.size();
	payload->resize(count * sizeof(float));
	std::memcpy(payload->data(), clip->current.data(), payload->size());
	*rate = clip->sample_rate;
	*channels = clip->channels;
	return "OKBIN " + std::to_string(clip->sample_rate) + " " +
	       std::to_string(clip->channels) + " " +
	       std::to_string(FrameCount(*clip));
}

// Postprocess: peak-normalize the working buffer to 0.98 FS.
std::string HandlePostprocess(const std::string& id) {
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	float peak = 0.0f;
	for (const float v : clip->current) peak = std::max(peak, std::fabs(v));
	const float post_peak = peak > 1e-9f ? 0.98f : peak;
	if (peak > 1e-9f) {
		const float gain = 0.98f / peak;
		for (float& v : clip->current) v *= gain;
	}
	clip->effects.push_back("postprocess");
	std::string error;
	if (!PersistCurrent(id, *clip, &error)) return "ERR cache: " + error;
	return "OK " + id + " peak=" + std::to_string(post_peak);
}

// Analyzer: report peak/rms/dc of the working buffer.
std::string HandleAnalyze(const std::string& id) {
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	double peak = 0.0, sum_sq = 0.0, sum = 0.0;
	for (const float v : clip->current) {
		peak = std::max(peak, static_cast<double>(std::fabs(v)));
		sum_sq += static_cast<double>(v) * v;
		sum += v;
	}
	const double n = static_cast<double>(clip->current.size());
	const double rms = n > 0.0 ? std::sqrt(sum_sq / n) : 0.0;
	const double dc = n > 0.0 ? sum / n : 0.0;
	return "OK " + id + " peak=" + std::to_string(peak) +
	       " rms=" + std::to_string(rms) + " dc=" + std::to_string(dc);
}

// Bitrate conversion: lossy mp3 encode+decode roundtrip at `kbps`.
std::string HandleConvert(const std::string& id, int kbps) {
	if (kbps < 8 || kbps > 640) return "ERR bitrate out of range (8..640 kbps)";
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	const Codec::Mp3LameCodec codec;
	std::vector<std::uint8_t> encoded;
	if (!codec.EncodeInterleavedBitrate(clip->current.data(),
	                                    FrameCount(*clip), clip->sample_rate,
	                                    clip->channels, kbps, encoded)) {
		return "ERR mp3 encode failed";
	}
	std::vector<float> decoded;
	if (!codec.Decode(encoded.data(), encoded.size(), decoded) ||
	    decoded.empty()) {
		return "ERR mp3 decode failed";
	}
	clip->current = std::move(decoded);
	clip->effects.push_back("convert=" + std::to_string(kbps));
	std::string error;
	if (!PersistCurrent(id, *clip, &error)) return "ERR cache: " + error;
	Log("converted " + id + " @ " + std::to_string(kbps) + " kbps");
	return "OK " + id + " bitrate=" + std::to_string(kbps) +
	       " frames=" + std::to_string(FrameCount(*clip));
}

// loadscript <name> <bytes> + raw js payload.
std::string HandleLoadScript(const std::string& name,
                             const std::vector<std::uint8_t>& bytes) {
	if (name.empty() || bytes.empty()) {
		return "ERR usage: loadscript <name> <bytes>";
	}
	std::string error;
	const std::string source(bytes.begin(), bytes.end());
	if (!LoadScriptSource(name, source, "(socket)", &error)) {
		return "ERR " + error;
	}
	Log("script uploaded: " + name);
	return "OK " + name;
}

std::string HandleScripts() {
	std::lock_guard lock(g_scripts_mutex);
	std::vector<std::string> names;
	for (const auto& [name, script] : g_scripts) names.push_back(name);
	return "OK " + Str::Join(names, ",");
}

std::string HandleHistory() {
	std::lock_guard lock(g_history_mutex);
	return "OK " + std::to_string(g_history.size()) + "|" +
	       Str::Join(std::vector<std::string>(g_history.begin(),
	                                          g_history.end()),
	                 "|");
}

// pipebegin <rate> <channels> — creates an empty clip for chunked pushes.
std::string HandlePipeBegin(int rate, int channels) {
	if (rate <= 0 || channels <= 0) {
		return "ERR usage: pipebegin <rate> <channels>";
	}
	const std::string id = NewId();
	if (id.empty()) return "ERR failed to create id";
	auto clip = std::make_shared<AudioClip>();
	clip->sample_rate = rate;
	clip->channels = channels;
	clip->source = "(pipe)";
	std::lock_guard lock(g_clips_mutex);
	g_clips[id] = clip;
	return "OK " + id;
}

// pipechunk <id> <frames> + raw f32 LE — appends to the pipe clip.
std::string HandlePipeChunk(const std::string& id, std::int64_t frames,
                            const std::vector<std::uint8_t>& bytes) {
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip || clip->channels <= 0) return "ERR unknown id " + id;
	const size_t expected =
	    static_cast<size_t>(frames) * clip->channels * sizeof(float);
	if (frames <= 0 || bytes.size() < expected) return "ERR bad pipechunk";
	const size_t count = static_cast<size_t>(frames) * clip->channels;
	const size_t old = clip->current.size();
	clip->current.resize(old + count);
	std::memcpy(clip->current.data() + old, bytes.data(),
	            count * sizeof(float));
	return "OK " + std::to_string(frames);
}

// pipeend <id> — seals the clip (copies to original, persists, ready for ops).
std::string HandlePipeEnd(const std::string& id) {
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	clip->original = clip->current;
	std::string error;
	if (!PersistSamples(id, kOriginalName, clip->original, &error) ||
	    !PersistCurrent(id, *clip, &error)) {
		return "ERR cache: " + error;
	}
	Log("pipe sealed " + id);
	return "OK " + id;
}

std::string HandleInfo(const std::string& id) {
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	const size_t frames = FrameCount(*clip);
	return "OK " + id + " rate=" + std::to_string(clip->sample_rate) +
	       " channels=" + std::to_string(clip->channels) +
	       " frames=" + std::to_string(frames) + " seconds=" +
	       std::to_string(static_cast<double>(frames) / clip->sample_rate) +
	       " effects=" + Str::DefaultString(Str::Join(clip->effects, ","), "-") +
	       " source=" + clip->source;
}

std::string HandleReset(const std::string& id) {
	std::lock_guard lock(g_clips_mutex);
	auto clip = FindClipLocked(id);
	if (!clip) return "ERR unknown id " + id;
	clip->current = clip->original;
	clip->effects.clear();
	std::string error;
	if (!PersistCurrent(id, *clip, &error)) return "ERR cache: " + error;
	return "OK " + id;
}

bool EncodeForPath(const AudioClip& clip, const std::string& path,
                   std::vector<std::uint8_t>* bytes, std::string* error) {
	const std::string ext = Str::ToLowerAscii(ToPath(path).extension().string());
	const size_t frames = FrameCount(clip);
	const float* data = clip.current.data();
	if (ext == ".wav") {
		if (Codec::WavPcmCodec().Encode16(data, frames, *bytes, clip.sample_rate,
		                                  clip.channels)) {
			return true;
		}
		*error = "wav encode failed";
		return false;
	}
	if (ext == ".mp3") {
		if (Codec::Mp3LameCodec().EncodeInterleaved(data, frames, clip.sample_rate,
		                                            clip.channels, *bytes)) {
			return true;
		}
		*error = "mp3 encode failed";
		return false;
	}
	static const std::map<std::string, std::string> kFfmpegCodecs = {
	    {".flac", "flac"}, {".ogg", "libvorbis"}, {".opus", "libopus"},
	    {".m4a", "aac"},   {".aac", "aac"}};
	const auto codec = kFfmpegCodecs.find(ext);
	if (codec == kFfmpegCodecs.end()) {
		*error = "unsupported output format '" + ext +
		         "' (wav, mp3, flac, ogg, opus, m4a, aac)";
		return false;
	}
	return Codec::detail::EncodeInterleavedAudioBufferWithFfmpeg(
	    data, frames, clip.sample_rate, clip.channels, ext, codec->second, bytes,
	    error);
}

std::string HandleSave(const std::string& id, const std::string& path) {
	if (id.empty() || path.empty()) return "ERR usage: save <id> <path>";
	std::vector<std::uint8_t> bytes;
	std::string error;
	{
		std::lock_guard lock(g_clips_mutex);
		auto clip = FindClipLocked(id);
		if (!clip) return "ERR unknown id " + id;
		if (!EncodeForPath(*clip, path, &bytes, &error)) return "ERR " + error;
	}
	Codec::CodecFileStreamer file;
	if (!file.OpenWrite(path)) return "ERR cannot open " + path;
	const size_t written = file.WriteBytes(bytes.data(), bytes.size());
	file.Close();
	if (written != bytes.size()) return "ERR short write to " + path;
	Log("saved " + id + " -> " + path);
	return "OK " + path + " " + std::to_string(bytes.size());
}

std::string HandleDelete(const std::string& id) {
	if (id.empty()) return "ERR usage: delete <id>";
	{
		std::lock_guard lock(g_clips_mutex);
		g_clips.erase(id);
	}
	auto& persistent = CacheManager::Instance().Persistent();
	bool removed = false;
	for (const char* name : {kOriginalName, kCurrentName, kMetaName}) {
		std::string error;
		const auto entry = XER::Cache::MakeEntry(kCacheScope, id, name);
		if (persistent.Exists(entry) && persistent.Remove(entry, &error)) {
			removed = true;
		}
	}
	return removed ? "OK " + id : "ERR unknown id " + id;
}

std::string HandleList() {
	std::lock_guard lock(g_clips_mutex);
	std::vector<std::string> ids;
	for (const auto& [id, clip] : g_clips) ids.push_back(id);
	return "OK " + Str::Join(ids, ",");
}

// Rest of `line` after `count` space-separated words (keeps spaces in paths).
std::string RestAfterWords(const std::string& line, int count) {
	size_t pos = 0;
	for (int i = 0; i < count && pos != std::string::npos; ++i) {
		pos = line.find(' ', pos);
		if (pos != std::string::npos) pos = line.find_first_not_of(' ', pos);
	}
	return pos == std::string::npos
	           ? std::string()
	           : Str::TrimAsciiWhitespaceCopy(line.substr(pos));
}

std::string HandleCommand(const std::string& line, bool* quit) {
	std::vector<std::string> args;
	for (std::string& word : Str::Split(line, ' ')) {
		if (!word.empty()) args.push_back(std::move(word));
	}
	if (args.empty()) return "ERR empty command";
	const std::string command = Str::ToLowerAscii(args[0]);
	const std::string arg1 = args.size() > 1 ? args[1] : std::string();
	if (command == "load") return HandleLoad(RestAfterWords(line, 1));
	if (command == "effects") {
		std::vector<std::string> names =
		    FX::Customs::ListFxCustomPresetNames();
		std::lock_guard lock(g_scripts_mutex);
		for (const auto& [name, script] : g_scripts) names.push_back(name);
		return "OK " + Str::Join(names, ",");
	}
	if (command == "scripts") return HandleScripts();
	if (command == "history") return HandleHistory();
	if (command == "convert") {
		int kbps = 0;
		if (args.size() != 3 ||
		    !ParseNumber(std::string_view(args[2]), &kbps)) {
			return "ERR usage: convert <id> <kbps>";
		}
		return HandleConvert(arg1, kbps);
	}
	if (command == "pipebegin") {
		int rate = 0, channels = 0;
		if (args.size() != 3 ||
		    !ParseNumber(std::string_view(args[1]), &rate) ||
		    !ParseNumber(std::string_view(args[2]), &channels)) {
			return "ERR usage: pipebegin <rate> <channels>";
		}
		return HandlePipeBegin(rate, channels);
	}
	if (command == "pipeend") return HandlePipeEnd(arg1);
	if (command == "apply") return HandleApply(args);
	if (command == "info") return HandleInfo(arg1);
	if (command == "reset") return HandleReset(arg1);
	if (command == "save") return HandleSave(arg1, RestAfterWords(line, 2));
	if (command == "delete") return HandleDelete(arg1);
	if (command == "list") return HandleList();
	if (command == "quit" || command == "exit") {
		*quit = true;
		return "OK bye";
	}
	return "ERR unknown command " + args[0] +
	       " (load, push, pull, postprocess, analyze, convert, effects, "
	       "scripts, loadscript, history, pipebegin, pipechunk, pipeend, "
	       "apply, info, reset, save, delete, list, quit)";
}

bool SendLine(TcpClientSocket& client, const std::string& text) {
	const std::string line = text + "\n";
	size_t sent = 0;
	std::string error;
	while (sent < line.size()) {
		const int n = client.Write(
		    reinterpret_cast<const std::uint8_t*>(line.data()) + sent,
		    line.size() - sent, &error);
		if (n <= 0) return false;
		sent += static_cast<size_t>(n);
	}
	return true;
}

bool SendBytes(TcpClientSocket& client, const std::vector<std::uint8_t>& data) {
	size_t sent = 0;
	std::string error;
	while (sent < data.size()) {
		const int n = client.Write(data.data() + sent, data.size() - sent, &error);
		if (n <= 0) return false;
		sent += static_cast<size_t>(n);
	}
	return true;
}

void ServeClient(std::unique_ptr<TcpClientSocket> client) {
	const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	SendLine(*client, "OK ServerAudio ready");
	{  // connection history: "<ts> connect <peer>"
		sockaddr_in peer{};
		int peer_len = sizeof(peer);
		char peer_text[64] = "?";
		if (getpeername(client->GetFd(), reinterpret_cast<sockaddr*>(&peer),
		                &peer_len) == 0) {
			inet_ntop(AF_INET, &peer.sin_addr, peer_text, sizeof(peer_text));
			const size_t at = std::string(peer_text).size();
			snprintf(peer_text + at, sizeof(peer_text) - at, ":%u",
			         static_cast<unsigned>(ntohs(peer.sin_port)));
		}
		RecordHistory(std::string("connect ") + peer_text);
	}
	std::string pending, error;
	std::uint8_t buffer[4096];
	bool quit = false;
	// Binary payload state: once a binary header line arrives we wait for
	// exactly `expect_bytes` payload bytes before dispatching.
	int64_t expect_bytes = 0;
	while (!quit) {
		const int n = client->Read(buffer, sizeof(buffer), &error);
		if (n <= 0) break;
		pending.append(reinterpret_cast<const char*>(buffer),
		               static_cast<size_t>(n));
		size_t newline;
		while (!quit && (newline = pending.find('\n')) != std::string::npos) {
			const std::string line =
			    Str::TrimAsciiWhitespaceCopy(pending.substr(0, newline));
			pending.erase(0, newline + 1);
			if (line.empty()) continue;

			// Commands with a counted binary payload right after the header:
			//   push <rate> <channels> <frames>   (frames*channels*4 bytes)
			//   pipechunk <id> <frames>           (frames*clip.channels*4)
			//   loadscript <name> <bytes>         (<bytes>)
			const bool is_push = line.rfind("push ", 0) == 0;
			const bool is_pipechunk = line.rfind("pipechunk ", 0) == 0;
			const bool is_loadscript = line.rfind("loadscript ", 0) == 0;
			if (is_push || is_pipechunk || is_loadscript) {
				std::vector<std::string> args;
				for (std::string& w : Str::Split(line, ' ')) {
					if (!w.empty()) args.push_back(std::move(w));
				}
				bool bad = false;
				if (is_push) {
					int rate = 0, channels = 0;
					int64_t frames = 0;
					if (args.size() != 4 ||
					    !ParseNumber(std::string_view(args[1]), &rate) ||
					    !ParseNumber(std::string_view(args[2]), &channels) ||
					    !ParseNumber(std::string_view(args[3]), &frames) ||
					    rate <= 0 || channels <= 0 || frames <= 0) {
						bad = true;
					} else {
						expect_bytes = frames * channels * 4;
					}
				} else if (is_pipechunk) {
					int64_t frames = 0;
					if (args.size() != 3 ||
					    !ParseNumber(std::string_view(args[2]), &frames) ||
					    frames <= 0) {
						bad = true;
					} else {
						int channels = 0;
						{
							std::lock_guard lock(g_clips_mutex);
							auto clip = FindClipLocked(args[1]);
							if (clip) channels = clip->channels;
						}
						if (channels <= 0) {
							if (!SendLine(*client, "ERR unknown id " + args[1]))
								quit = true;
							continue;
						}
						expect_bytes = frames * channels * 4;
					}
				} else {
					if (args.size() != 3 ||
					    !ParseNumber(std::string_view(args[2]), &expect_bytes) ||
					    expect_bytes <= 0 || expect_bytes > (16 << 20)) {
						bad = true;
					}
				}
				if (bad) {
					if (!SendLine(*client,
					              "ERR bad binary header: " + line))
						quit = true;
					continue;
				}
				if (pending.size() < static_cast<size_t>(expect_bytes))
					break;  // wait for more payload bytes
				std::vector<std::uint8_t> payload(
				    pending.begin(),
				    pending.begin() + static_cast<size_t>(expect_bytes));
				pending.erase(0, static_cast<size_t>(expect_bytes));
				expect_bytes = 0;
				std::string reply;
				if (is_push) {
					int rate, channels;
					int64_t frames;
					ParseNumber(std::string_view(args[1]), &rate);
					ParseNumber(std::string_view(args[2]), &channels);
					ParseNumber(std::string_view(args[3]), &frames);
					reply = HandlePush(rate, channels, frames, payload);
				} else if (is_pipechunk) {
					int64_t frames;
					ParseNumber(std::string_view(args[2]), &frames);
					reply = HandlePipeChunk(args[1], frames, payload);
				} else {
					reply = HandleLoadScript(args[1], payload);
				}
				if (!SendLine(*client, reply)) quit = true;
				continue;
			}

			// `pull` replies with a header line followed by the raw buffer.
			if (line.rfind("pull ", 0) == 0) {
				const std::string id = Str::TrimAsciiWhitespaceCopy(line.substr(5));
				std::vector<std::uint8_t> payload;
				int rate = 0, channels = 0;
				const std::string head = HandlePull(id, &payload, &rate, &channels);
				if (!SendLine(*client, head) ||
				    (head.rfind("OKBIN", 0) == 0 &&
				     !SendBytes(*client, payload))) {
					quit = true;
				}
				continue;
			}

			const std::string cmd = Str::ToLowerAscii(
			    line.substr(0, line.find(' ')));
			if (cmd == "postprocess" || cmd == "analyze") {
				const std::string id = Str::TrimAsciiWhitespaceCopy(
				    line.substr(line.find(' ') + 1));
				const std::string reply = cmd == "postprocess"
				                              ? HandlePostprocess(id)
				                              : HandleAnalyze(id);
				if (!SendLine(*client, reply)) quit = true;
				continue;
			}

			if (!SendLine(*client, HandleCommand(line, &quit))) quit = true;
		}
	}
	client->Disconnect();
	if (SUCCEEDED(com)) CoUninitialize();
}

}  // namespace

int main(int argc, char** argv) {
	std::string bind = "127.0.0.1";
	std::uint16_t port = kDefaultPort;
	for (int i = 1; i < argc; i += 2) {
		const std::string flag = argv[i];
		const bool has_value = i + 1 < argc;
		if (flag == "--bind" && has_value) {
			bind = argv[i + 1];
		} else if (flag == "--effects-dir" && has_value) {
			g_effects_dir = argv[i + 1];
		} else if (!(flag == "--port" && has_value &&
		             ParseNumber(std::string_view(argv[i + 1]), &port))) {
			std::fprintf(stderr,
			             "usage: ServerAudio.exe [--bind <address>] [--port <port>]\n"
			             "       [--effects-dir <dir>]  (default ./servering_effects)\n");
			return 2;
		}
	}

	// Load JS effect scripts from the effects directory.
	const size_t scripts = ScanEffectsDir();
	if (scripts > 0) {
		Log("loaded " + std::to_string(scripts) + " script(s) from " +
		    g_effects_dir.string());
	}

	std::string error;
	auto& platform =
	    XER::Network::Socket::Platform::SocketPlatform::GetInstance();
	if (!platform.Initialize(&error)) {
		std::fprintf(stderr, "socket init failed: %s\n", error.c_str());
		return 1;
	}
	SocketServer server;
	if (!server.Listen(bind, port, SOMAXCONN, &error)) {
		std::fprintf(stderr, "listen %s:%u failed: %s\n", bind.c_str(),
		             static_cast<unsigned>(port), error.c_str());
		return 1;
	}
	Log("listening on " + bind + ":" + std::to_string(port) + ", cache " +
	    CacheManager::Instance().DirectoryFor(kCacheScope, "").string());

	while (server.IsListening()) {
		auto client = server.Accept(&error);
		if (!client) {
			Log("accept failed: " + error);
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			continue;
		}
		std::thread(ServeClient, std::move(client)).detach();
	}
	platform.Shutdown();
	return 0;
}
