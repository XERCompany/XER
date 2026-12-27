#include "async_file_writer.h"

#include "io_thread_pool.h"
#include "helper/path_utils.h"
#ifdef CreateFile
#undef CreateFile
#endif

#include <fstream>

namespace XER::AsyncIO::IO::Async {

struct AsyncFileWriter::State {
    std::mutex mutex;
    std::shared_ptr<std::ofstream> file;
    int64_t bytes_written = 0;
    bool writing = false;
    std::string error;
};

AsyncFileWriter::AsyncFileWriter() : state_(std::make_shared<State>()) {}

AsyncFileWriter::~AsyncFileWriter() {
    CloseFile();
}

bool AsyncFileWriter::CreateFile(const std::string& filepath, bool append) {
    std::scoped_lock lock(state_->mutex);
    if (state_->file) state_->file->close();
    state_->file.reset();
    try {
        auto file = std::make_shared<std::ofstream>(
            XER::Helper::Path::FromUtf8(filepath), std::ios::binary | (append ? std::ios::app : std::ios::trunc));
        if (!file->is_open()) {
            state_->error = "Failed to create file: " + filepath;
            return false;
        }
        state_->file = std::move(file);
        state_->bytes_written = 0;
        return true;
    } catch (const std::exception& e) {
        state_->error = std::string("Create exception: ") + e.what();
        return false;
    }
}

bool AsyncFileWriter::IsFileOpen() const {
    std::scoped_lock lock(state_->mutex);
    return state_->file != nullptr;
}

void AsyncFileWriter::CloseFile() {
    std::scoped_lock lock(state_->mutex);
    if (state_->file) state_->file->close();
    state_->file.reset();
}

bool AsyncFileWriter::WriteAsync(const uint8_t* data, size_t bytes_to_write, WriteCallback callback) {
    std::scoped_lock lock(state_->mutex);
    if (!state_->file || state_->writing || (!data && bytes_to_write)) {
        state_->error = !state_->file ? "File not open" :
                        state_->writing ? "Write already in progress" : "Invalid buffer";
        return false;
    }
    std::vector<uint8_t> copy;
    if (bytes_to_write) copy.assign(data, data + bytes_to_write);
    // Keep the original stream identity alive across close/reopen.
    auto job = [state = state_, file = state_->file, bytes = std::move(copy),
                callback = std::move(callback)] {
        int error = 1;
        {
            std::scoped_lock guard(state->mutex);
            if (state->file == file) {
                if (!bytes.empty()) {
                    file->write(reinterpret_cast<const char*>(bytes.data()),
                                static_cast<std::streamsize>(bytes.size()));
                }
                error = file->fail();
                if (!error) state->bytes_written += static_cast<int64_t>(bytes.size());
            }
            state->writing = false;
        }
        if (callback) callback(error, error ? 0 : bytes.size());
    };
    if (!IOThreadPool::GetSharedInstance().TryEnqueue(std::move(job))) {
        state_->error = "I/O pool stopped";
        return false;
    }
    state_->writing = true;
    return true;
}

bool AsyncFileWriter::WriteSync(const uint8_t* data, size_t bytes_to_write) {
    std::scoped_lock lock(state_->mutex);
    try {
        if (!state_->file) {
            state_->error = "File not open";
            return false;
        }

        auto& file = state_->file;
        file->write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(bytes_to_write));
        
        if (!file->fail()) {
            state_->bytes_written += static_cast<int64_t>(bytes_to_write);
            return true;
        }
        
        state_->error = "Write failed";
        return false;
    } catch (const std::exception& e) {
        state_->error = std::string("Write exception: ") + e.what();
        return false;
    }
}

bool AsyncFileWriter::FlushBuffer() {
    std::scoped_lock lock(state_->mutex);
    try {
        if (!state_->file) {
            return false;
        }

        auto& file = state_->file;
        file->flush();
        return !file->fail();
    } catch (...) {
        state_->error = "Flush failed";
        return false;
    }
}

size_t AsyncFileWriter::GetBufferedBytes() const {
    return 0;  // No separate application-level write buffer.
}

bool AsyncFileWriter::IsWriting() const {
    std::scoped_lock lock(state_->mutex);
    return state_->writing;
}

int AsyncFileWriter::GetPendingOperations() const {
    std::scoped_lock lock(state_->mutex);
    return state_->writing ? 1 : 0;
}

int64_t AsyncFileWriter::GetBytesWritten() const {
    std::scoped_lock lock(state_->mutex);
    return state_->bytes_written;
}

std::string AsyncFileWriter::GetLastError() const {
    std::scoped_lock lock(state_->mutex);
    return state_->error;
}

}  // namespace XER::AsyncIO::IO::Async
