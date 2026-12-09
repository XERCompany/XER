#include "resource_pack.h"

#include <fstream>
#include <limits>

namespace XER::Games::OfficeEngineer2027 {
namespace {

constexpr char kPackMagic[8] = {'X', 'E', 'R', 'R', 'E', 'S', '0', '1'};
constexpr std::uint32_t kPackVersion = 1;

bool ReadBytes(std::ifstream& input, char* dst, std::size_t size) {
    input.read(dst, static_cast<std::streamsize>(size));
    return input.good();
}

template <typename T>
bool ReadLE(std::ifstream& input, T& value) {
    char bytes[sizeof(T)] = {};
    if (!ReadBytes(input, bytes, sizeof(T))) {
        return false;
    }
    value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        value |= static_cast<T>(static_cast<unsigned char>(bytes[i])) << (i * 8);
    }
    return true;
}

}  // namespace

bool InspectResourcePack(const std::string& path,
                         ResourcePackIndex& index,
                         std::string& error) {
    index.entries.clear();
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "cannot open resource pack: " + path;
        return false;
    }

    char magic[8] = {};
    if (!ReadBytes(input, magic, sizeof(magic)) ||
        std::string(magic, sizeof(magic)) != std::string(kPackMagic, sizeof(kPackMagic))) {
        error = "bad resource magic";
        return false;
    }

    std::uint32_t version = 0;
    std::uint32_t count = 0;
    if (!ReadLE(input, version) || !ReadLE(input, count)) {
        error = "truncated resource header";
        return false;
    }
    if (version != kPackVersion) {
        error = "unsupported resource version";
        return false;
    }
    if (count > 100000) {
        error = "unreasonable resource entry count";
        return false;
    }

    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint16_t nameSize = 0;
        std::uint32_t type = 0;
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
        if (!ReadLE(input, nameSize) || !ReadLE(input, type) ||
            !ReadLE(input, offset) || !ReadLE(input, size)) {
            error = "truncated resource entry";
            return false;
        }
        if (nameSize == 0 || nameSize > 1024) {
            error = "invalid resource name length";
            return false;
        }
        std::string name(nameSize, '\0');
        if (!ReadBytes(input, name.data(), name.size())) {
            error = "truncated resource name";
            return false;
        }
        index.entries.push_back({name, static_cast<ResourceType>(type), offset, size});
    }
    return true;
}

const char* ResourceTypeName(ResourceType type) {
    switch (type) {
        case ResourceType::ScriptDll: return "script-dll";
        case ResourceType::Texture: return "texture";
        case ResourceType::Shader: return "shader";
        case ResourceType::LevelMap: return "level-map";
        case ResourceType::Generic: return "generic";
    }
    return "unknown";
}

}  // namespace XER::Games::OfficeEngineer2027
