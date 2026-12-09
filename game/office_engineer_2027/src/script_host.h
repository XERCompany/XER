#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace XER::Games::OfficeEngineer2027 {

struct LoadedScript {
    std::string archiveName;
    std::string extractedPath;
    std::string scriptName;
    std::uint32_t abiVersion = 0;
    void* module = nullptr;
};

class ScriptHost {
public:
    ScriptHost() = default;
    ~ScriptHost();
    ScriptHost(const ScriptHost&) = delete;
    ScriptHost& operator=(const ScriptHost&) = delete;

    bool LoadScriptsResource(const std::string& scriptsResPath, std::string& error);
    const std::vector<LoadedScript>& Loaded() const { return loaded_; }

private:
    std::vector<LoadedScript> loaded_;
};

}  // namespace XER::Games::OfficeEngineer2027
