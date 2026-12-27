/**
 * This file is part of XER, Audio subsystem.
 * Copyright (C) 2026 Yoshi A.
 */
#include "audio/audio_core/audio_cache_manager.h"

#include <sstream>

namespace XER {
namespace Audio {
namespace Core {

AudioCacheManager::AudioCacheManager()
    : cache_manager_(XER::Cache::CacheManager::Instance()) {}

AudioCacheManager& AudioCacheManager::Instance() {
    static AudioCacheManager instance;
    return instance;
}

std::string AudioCacheManager::MetadataCacheKey(const std::string& path) const {
    return "audio_metadata:" + path;
}

std::string AudioCacheManager::PresetCacheKey(const std::string& preset_name) const {
    return "audio_preset:" + preset_name;
}

std::string AudioCacheManager::AnalysisCacheKey(const std::string& analysis_type,
                                               const std::string& audio_hash) const {
    return "audio_analysis:" + analysis_type + ":" + audio_hash;
}

template<typename EntryType>
bool AudioCacheManager::IsEntryExpired(const EntryType& entry) const {
    auto now = std::chrono::system_clock::now();
    auto age = std::chrono::duration_cast<std::chrono::seconds>(now - entry.cached_at);
    return age > entry.ttl;
}

bool AudioCacheManager::SerializeMetadata(const AudioFileMetadata& metadata,
                                         std::vector<uint8_t>* out,
                                         std::string* error) {
    (void)error;
    std::ostringstream oss;
    oss << metadata.sample_rate << " "
        << metadata.channels << " "
        << metadata.bit_depth << " "
        << metadata.duration_samples << " "
        << metadata.duration_seconds << " "
        << metadata.format;
    std::string str = oss.str();
    out->assign(str.begin(), str.end());
    return true;
}

bool AudioCacheManager::DeserializeMetadata(const std::vector<uint8_t>& data,
                                           AudioFileMetadata* out,
                                           std::string* error) {
    (void)error;
    std::string str(data.begin(), data.end());
    std::istringstream iss(str);
    iss >> out->sample_rate
        >> out->channels
        >> out->bit_depth
        >> out->duration_samples
        >> out->duration_seconds
        >> out->format;
    return !iss.fail();
}

bool AudioCacheManager::SerializePreset(const EffectPreset& preset,
                                        std::vector<uint8_t>* out,
                                        std::string* error) {
    (void)error;
    // Simple serialization: store raw parameters
    out->assign(preset.parameters.begin(), preset.parameters.end());
    return true;
}

bool AudioCacheManager::DeserializePreset(const std::vector<uint8_t>& data,
                                          EffectPreset* out,
                                          std::string* error) {
    (void)error;
    out->parameters.assign(data.begin(), data.end());
    return true;
}

bool AudioCacheManager::SerializeAnalysisResult(const AnalysisResultCache& result,
                                                std::vector<uint8_t>* out,
                                                std::string* error) {
    (void)error;
    // Simple serialization: store raw result data
    out->assign(result.result_data.begin(), result.result_data.end());
    return true;
}

bool AudioCacheManager::DeserializeAnalysisResult(const std::vector<uint8_t>& data,
                                                  AnalysisResultCache* out,
                                                  std::string* error) {
    (void)error;
    out->result_data.assign(data.begin(), data.end());
    return true;
}

bool AudioCacheManager::CacheAudioMetadata(const std::string& path,
                                           const AudioFileMetadata& metadata,
                                           std::string* error) {
    std::vector<uint8_t> data;
    if (!SerializeMetadata(metadata, &data, error)) {
        return false;
    }

    const auto ttl = default_metadata_ttl_.count();
    if (ttl <= 0 || ttl > UINT32_MAX) {
        if (error) *error = "Invalid audio cache lifetime";
        return false;
    }
    return cache_manager_.Persistent().WriteBinary(
        XER::Cache::MakeEntryWithTtl("audio", MetadataCacheKey(path), "metadata",
                                     static_cast<uint32_t>(ttl)), data, error);
}

std::optional<AudioFileMetadata> AudioCacheManager::GetCachedMetadata(
    const std::string& path,
    std::string* error) {
    std::vector<uint8_t> data;
    if (!cache_manager_.ReadPersistentBinary(
            "audio", MetadataCacheKey(path), "metadata", &data, error)) {
        return std::nullopt;
    }

    AudioFileMetadata metadata;
    if (!DeserializeMetadata(data, &metadata, error)) {
        return std::nullopt;
    }

    return metadata;
}

void AudioCacheManager::InvalidateMetadata(const std::string& path) {
    cache_manager_.Persistent().Remove(cache_manager_.EntryFor("audio", MetadataCacheKey(path), "metadata"), nullptr);
}

void AudioCacheManager::ClearMetadataCache() {
    cache_manager_.Persistent().ClearNamed("audio", "metadata");
}

bool AudioCacheManager::CacheEffectPreset(const std::string& preset_name,
                                         const EffectPreset& preset,
                                         std::string* error) {
    std::vector<uint8_t> data;
    if (!SerializePreset(preset, &data, error)) {
        return false;
    }

    const auto ttl = default_preset_ttl_.count();
    if (ttl <= 0 || ttl > UINT32_MAX) {
        if (error) *error = "Invalid audio cache lifetime";
        return false;
    }
    return cache_manager_.Persistent().WriteBinary(
        XER::Cache::MakeEntryWithTtl("audio", PresetCacheKey(preset_name), "preset",
                                     static_cast<uint32_t>(ttl)), data, error);
}

std::optional<EffectPreset> AudioCacheManager::GetCachedPreset(
    const std::string& preset_name,
    std::string* error) {
    std::vector<uint8_t> data;
    if (!cache_manager_.ReadPersistentBinary(
            "audio", PresetCacheKey(preset_name), "preset", &data, error)) {
        return std::nullopt;
    }

    EffectPreset preset_out;
    if (!DeserializePreset(data, &preset_out, error)) {
        return std::nullopt;
    }

    preset_out.cached_at = std::chrono::system_clock::now();
    preset_out.ttl = default_preset_ttl_;

    if (IsEntryExpired(preset_out)) {
        InvalidatePreset(preset_name);
        return std::nullopt;
    }

    return preset_out;
}

void AudioCacheManager::InvalidatePreset(const std::string& preset_name) {
    cache_manager_.Persistent().Remove(cache_manager_.EntryFor("audio", PresetCacheKey(preset_name), "preset"), nullptr);
}

void AudioCacheManager::ClearPresetCache() {
    cache_manager_.Persistent().ClearNamed("audio", "preset");
}

bool AudioCacheManager::CacheAnalysisResult(const std::string& analysis_type,
                                            const std::string& audio_hash,
                                            const AnalysisResultCache& result,
                                            std::string* error) {
    std::vector<uint8_t> data;
    if (!SerializeAnalysisResult(result, &data, error)) {
        return false;
    }

    const auto ttl = default_analysis_ttl_.count();
    if (ttl <= 0 || ttl > UINT32_MAX) {
        if (error) *error = "Invalid audio cache lifetime";
        return false;
    }
    return cache_manager_.Persistent().WriteBinary(
        XER::Cache::MakeEntryWithTtl("audio", AnalysisCacheKey(analysis_type, audio_hash), "analysis",
                                     static_cast<uint32_t>(ttl)), data, error);
}

std::optional<AnalysisResultCache> AudioCacheManager::GetCachedAnalysisResult(
    const std::string& analysis_type,
    const std::string& audio_hash,
    std::string* error) {
    std::vector<uint8_t> data;
    if (!cache_manager_.ReadPersistentBinary(
            "audio", AnalysisCacheKey(analysis_type, audio_hash), "analysis", &data, error)) {
        return std::nullopt;
    }

    AnalysisResultCache result_out;
    if (!DeserializeAnalysisResult(data, &result_out, error)) {
        return std::nullopt;
    }

    result_out.cached_at = std::chrono::system_clock::now();
    result_out.ttl = default_analysis_ttl_;

    if (IsEntryExpired(result_out)) {
        InvalidateAnalysisResult(analysis_type, audio_hash);
        return std::nullopt;
    }

    return result_out;
}

void AudioCacheManager::InvalidateAnalysisResult(const std::string& analysis_type,
                                                 const std::string& audio_hash) {
    cache_manager_.Persistent().Remove(cache_manager_.EntryFor("audio", AnalysisCacheKey(analysis_type, audio_hash), "analysis"), nullptr);
}

void AudioCacheManager::ClearAnalysisCache() {
    cache_manager_.Persistent().ClearNamed("audio", "analysis");
}

size_t AudioCacheManager::GetMetadataCount() const {
    return cache_manager_.Persistent().CountNamed("audio", "metadata");
}

size_t AudioCacheManager::GetPresetCount() const {
    return cache_manager_.Persistent().CountNamed("audio", "preset");
}

size_t AudioCacheManager::GetAnalysisCount() const {
    return cache_manager_.Persistent().CountNamed("audio", "analysis");
}

}  // namespace Core
}  // namespace Audio
}  // namespace XER