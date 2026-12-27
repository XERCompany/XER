#include "tool_to.h"
#include "helper/path_utils.h"
#ifdef CreateFile
#undef CreateFile
#endif

#include "async_io/async_file_reader.h"
#include "async_io/async_file_writer.h"

#include <algorithm>
#include <cstdint>

namespace XER::Helper {

bool ToolTo::CopyBinary(const std::filesystem::path& source,
                        const std::filesystem::path& destination,
                        std::string* error_message) {
    std::error_code ec;
    if (std::filesystem::equivalent(source, destination, ec)) {
        if (error_message) *error_message = "Source and destination are the same file";
        return false;
    }
    XER::AsyncIO::IO::Async::AsyncFileReader reader;
    if (!reader.OpenFile(Path::ToUtf8(source))) {
        if (error_message != nullptr) {
            *error_message = "Failed to open source binary: " + Path::ToUtf8(source);
        }
        return false;
    }

    XER::AsyncIO::IO::Async::AsyncFileWriter writer;
    if (!writer.CreateFile(Path::ToUtf8(destination), false)) {
        if (error_message != nullptr) {
            *error_message = "Failed to open destination binary: " + Path::ToUtf8(destination);
        }
        return false;
    }

    constexpr size_t kChunkSize = 256 * 1024;
    const int64_t file_size = reader.GetFileSize();
    if (file_size < 0) {
        if (error_message != nullptr) {
            *error_message = "Failed to query source binary size: " + Path::ToUtf8(source);
        }
        return false;
    }

    size_t remaining = static_cast<size_t>(file_size);
    while (remaining > 0) {
        const size_t read_size = std::min(kChunkSize, remaining);

        std::vector<uint8_t> chunk;
        if (!reader.ReadSync(read_size, chunk)) {
            if (error_message != nullptr) {
                *error_message = "Failed while reading source binary: " + Path::ToUtf8(source);
            }
            return false;
        }

        if (chunk.empty()) {
            if (error_message) *error_message = "Unexpected EOF";
            return false;
        }

        if (!writer.WriteSync(chunk.data(), chunk.size())) {
            if (error_message != nullptr) {
                *error_message = "Failed while writing destination binary: " + Path::ToUtf8(destination);
            }
            return false;
        }

        remaining -= chunk.size();
    }

    return writer.FlushBuffer();
}

std::string ToolTo::ReadTextFile(const std::filesystem::path& path) {
    XER::AsyncIO::IO::Async::AsyncFileReader reader;
    if (!reader.OpenFile(Path::ToUtf8(path))) {
        return std::string();
    }

    const int64_t file_size = reader.GetFileSize();
    if (file_size < 0) {
        return std::string();
    }

    std::vector<uint8_t> bytes;
    if (!reader.ReadSync(static_cast<size_t>(file_size), bytes)) {
        return std::string();
    }

    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

bool ToolTo::WriteTextFile(const std::filesystem::path& path,
                           const std::string& text,
                           bool append,
                           std::string* error_message) {
    XER::AsyncIO::IO::Async::AsyncFileWriter writer;
    if (!writer.CreateFile(Path::ToUtf8(path), append)) {
        if (error_message != nullptr) {
            *error_message = writer.GetLastError();
        }
        return false;
    }

    const auto* data = reinterpret_cast<const uint8_t*>(text.data());
    if (!writer.WriteSync(data, text.size())) {
        if (error_message != nullptr) {
            *error_message = writer.GetLastError();
        }
        return false;
    }

    return writer.FlushBuffer();
}

}