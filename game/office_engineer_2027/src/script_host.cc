#include "script_host.h"

#include <filesystem>
#include <fstream>

#include "resource_pack.h"
#include "script_api.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace XER::Games::OfficeEngineer2027 {
namespace {

#ifdef _WIN32
bool ReadEntryData(const std::string& packPath, const ResourceEntry& entry, std::string& data) {
    if (entry.size > 64 * 1024 * 1024) {
        return false;
    }
    std::ifstream input(packPath, std::ios::binary);
    if (!input) {
        return false;
    }
    input.seekg(static_cast<std::streamoff>(entry.offset), std::ios::beg);
    if (!input) {
        return false;
    }
    data.resize(static_cast<std::size_t>(entry.size));
    input.read(data.data(), static_cast<std::streamsize>(data.size()));
    return input.good();
}
#endif

}  // namespace

ScriptHost::~ScriptHost() {
#ifdef _WIN32
    for (LoadedScript& script : loaded_) {
        if (script.module != nullptr) {
            FreeLibrary(static_cast<HMODULE>(script.module));
            script.module = nullptr;
        }
    }
#endif
}

bool ScriptHost::LoadScriptsResource(const std::string& scriptsResPath, std::string& error) {
#ifndef _WIN32
    (void)scriptsResPath;
    error = "script DLL loading is Windows-only";
    return false;
#else
    ResourcePackIndex index;
    if (!InspectResourcePack(scriptsResPath, index, error)) {
        return false;
    }

    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "office_engineer_2027_scripts";
    std::error_code ec;
    std::filesystem::create_directories(tempRoot, ec);
    if (ec) {
        error = "cannot create script extraction directory: " + ec.message();
        return false;
    }

    for (const ResourceEntry& entry : index.entries) {
        if (entry.type != ResourceType::ScriptDll) {
            continue;
        }
        std::string data;
        if (!ReadEntryData(scriptsResPath, entry, data)) {
            error = "cannot read script entry: " + entry.name;
            return false;
        }
        const std::filesystem::path output =
            tempRoot / std::filesystem::path(entry.name).filename();
        {
            std::ofstream target(output, std::ios::binary | std::ios::trunc);
            target.write(data.data(), static_cast<std::streamsize>(data.size()));
            if (!target) {
                error = "cannot extract script DLL: " + output.string();
                return false;
            }
        }

        HMODULE module = LoadLibraryA(output.string().c_str());
        if (module == nullptr) {
            error = "LoadLibrary failed for " + output.string();
            return false;
        }

        using AbiVersionFn = std::uint32_t (*)();
        using ScriptNameFn = const char* (*)();
        auto abiVersion = reinterpret_cast<AbiVersionFn>(
            GetProcAddress(module, "OfficeEngineerScriptAbiVersion"));
        auto scriptName = reinterpret_cast<ScriptNameFn>(
            GetProcAddress(module, "OfficeEngineerScriptName"));
        if (abiVersion == nullptr || scriptName == nullptr) {
            FreeLibrary(module);
            error = "script DLL misses required exports: " + entry.name;
            return false;
        }
        if (abiVersion() != kOfficeEngineerScriptAbiVersion) {
            FreeLibrary(module);
            error = "script ABI mismatch: " + entry.name;
            return false;
        }

        loaded_.push_back({entry.name, output.string(), scriptName(), abiVersion(), module});
    }

    if (loaded_.empty()) {
        error = "scripts.res contains no script-dll entries";
        return false;
    }
    return true;
#endif
}

}  // namespace XER::Games::OfficeEngineer2027
