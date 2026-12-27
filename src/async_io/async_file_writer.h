#pragma once

#include <memory>
#include <string>
#include <vector>
#include <functional>
#include <cstdint>
#include <mutex>

namespace XER::AsyncIO::IO::Async {

// Write completion callback: (error_code, bytes_written)
using WriteCallback = std::function<void(int, size_t)>;

class AsyncFileWriter {
public:
    AsyncFileWriter();
    ~AsyncFileWriter();
    AsyncFileWriter(const AsyncFileWriter&) = delete;
    AsyncFileWriter& operator=(const AsyncFileWriter&) = delete;

    // File operations
    bool CreateFile(const std::string& filepath, bool append = false);
    bool IsFileOpen() const;
    void CloseFile();

    // Async write
    bool WriteAsync(const uint8_t* data, size_t bytes_to_write, WriteCallback callback);
    
    // Sync write (blocking)
    bool WriteSync(const uint8_t* data, size_t bytes_to_write);

    // Buffer methods
    bool FlushBuffer();
    size_t GetBufferedBytes() const;

    // Status
    bool IsWriting() const;
    int GetPendingOperations() const;
    int64_t GetBytesWritten() const;

    // Error tracking
    std::string GetLastError() const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace XER::AsyncIO::IO::Async
