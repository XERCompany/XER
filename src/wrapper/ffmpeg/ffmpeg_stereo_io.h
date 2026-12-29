#pragma once
#include <atomic>
#include <span>
#include <string>
#include <vector>

namespace XER::Bridge::FFmpeg {
// Interleaved float32 stereo in memory. All paths are UTF-8 local files.
// Throws std::runtime_error on decoder, size, cancellation or encoder failure.
std::vector<float> ReadStereo(const std::string& filename, int rate, size_t max_frames,
                              const std::atomic_bool& cancel);
void WriteStereo(const std::string& filename, std::span<const float> samples, int input_rate,
                 int output_rate, int bits, bool flac, const std::atomic_bool& cancel);
}  // namespace XER::Bridge::FFmpeg
