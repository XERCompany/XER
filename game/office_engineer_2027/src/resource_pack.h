#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace XER::Games::OfficeEngineer2027 {

enum class ResourceType : std::uint32_t {
    Generic = 0,
    ScriptDll = 1,
    Texture = 2,
    Shader = 3,
    LevelMap = 4,
};

struct ResourceEntry {
    std::string name;
    ResourceType type = ResourceType::Generic;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

struct ResourcePackIndex {
    std::vector<ResourceEntry> entries;
};

bool InspectResourcePack(const std::string& path,
                         ResourcePackIndex& index,
                         std::string& error);

const char* ResourceTypeName(ResourceType type);

}  // namespace XER::Games::OfficeEngineer2027
