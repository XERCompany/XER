#include "cache/temporary_storage.h"
#include "network/net_client.h"
#include "xer/xer_buffer.h"
#include "check.h"
#include <filesystem>
#include <fstream>

int main() {
    XER::Cache::TemporaryStorage cache;
    const XER::Cache::CacheEntry left{"scope::part", "key", "value"};
    const XER::Cache::CacheEntry right{"scope", "part::key", "value"};
    std::string error;
    std::vector<std::uint8_t> bytes;
    CHECK(cache.WriteBinary(left, {1}, &error));
    CHECK(cache.WriteBinary(right, {2}, &error));
    CHECK(cache.ReadBinary(left, &bytes, &error) && bytes.at(0) == 1);
    CHECK(cache.Remove(left, &error) && cache.Exists(right));
    CHECK(!cache.ReadBinary(left, &bytes, &error) && !error.empty());
    CHECK(cache.ReadBinary(right, &bytes, &error) && error.empty() && bytes.at(0) == 2);

    const std::filesystem::path file = "buffer-test.bin";
    CHECK(Xer::XerBuffer::FromFile(".", &error).empty() && !error.empty());
    std::ofstream(file, std::ios::binary).write("abc", 3);
    auto buffer = Xer::XerBuffer::FromFile(file, &error);
    std::filesystem::remove(file);
    CHECK(error.empty() && buffer.size() == 3);
    buffer.Append(buffer.bytes().data(), buffer.size());
    CHECK(buffer.ToString() == "abcabc");
    bytes = {1, 2, 3, 4};
    CHECK(XER::Helper::Buffer::Copy(bytes, bytes, 0, 1) == 3);
    CHECK(bytes == std::vector<std::uint8_t>{1, 1, 2, 3});

    CHECK(!XER::Network::Fetch("", "example.invalid").ok);
    CHECK(!XER::Network::Get("", 5000).error.empty());
    CHECK(!XER::Network::Get("example.invalid", 0).ok);
}
