#include "feature_support.h"

#include <cstdlib>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#endif

#if defined(OFFICE_ENGINEER_HAS_XBYAK) && OFFICE_ENGINEER_HAS_XBYAK
#include <xbyak/xbyak.h>
#endif

namespace XER::Games::OfficeEngineer2027 {
namespace {

bool EnvPresent(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && value[0] != '\0';
}

bool WindowsModulePresent(const char* moduleName) {
#ifdef _WIN32
    HMODULE module = LoadLibraryA(moduleName);
    if (module == nullptr) {
        return false;
    }
    FreeLibrary(module);
    return true;
#else
    (void)moduleName;
    return false;
#endif
}

#if defined(OFFICE_ENGINEER_HAS_XBYAK) && OFFICE_ENGINEER_HAS_XBYAK
struct XbyakAvailabilityProbe final : Xbyak::CodeGenerator {
    XbyakAvailabilityProbe() {
        mov(eax, 2027);
        ret();
    }

    int Run() const {
        using ProbeFn = int (*)();
        return getCode<ProbeFn>()();
    }
};
#endif

}  // namespace

bool HasXbyakSupport() {
#if defined(OFFICE_ENGINEER_HAS_XBYAK) && OFFICE_ENGINEER_HAS_XBYAK
    XbyakAvailabilityProbe probe;
    return probe.Run() == 2027;
#else
    return false;
#endif
}

std::vector<FeatureSupport> DetectEngineFeatures() {
    std::vector<FeatureSupport> features;
    features.push_back({"XER runtime", true, "core game logic is linked into the XER tree"});

    const bool xbyak = HasXbyakSupport();
    features.push_back({"Xbyak", xbyak,
                        xbyak ? "runtime x86-64 code generation probe passed"
                              : "third_party/xbyak not synced; run BuildOfficeEngineer.ps1"});

#if defined(OFFICE_ENGINEER_HAS_SDL2) && OFFICE_ENGINEER_HAS_SDL2
    features.push_back({"SDL2", true, "window/input renderer compiled"});
#else
    features.push_back({"SDL2", false, "SDL2 CMake package not found; console fallback active"});
#endif

    const bool dlssSdk = EnvPresent("NVIDIA_DLSS_SDK") || EnvPresent("NVIDIA_NGX_SDK");
    const bool dlssRuntime = WindowsModulePresent("nvngx_dlss.dll");
    features.push_back({"DLSS 5", dlssSdk && dlssRuntime,
                        dlssSdk ? (dlssRuntime ? "SDK path configured and NVIDIA NGX runtime found"
                                               : "SDK path configured, but nvngx_dlss.dll is unavailable")
                                : "set NVIDIA_DLSS_SDK/NVIDIA_NGX_SDK and install the licensed NVIDIA runtime"});

    const bool reflexSdk = EnvPresent("NVIDIA_REFLEX_SDK");
    const bool reflexRuntime = WindowsModulePresent("NvAPI64.dll");
    features.push_back({"NVIDIA Reflex", reflexSdk && reflexRuntime,
                        reflexSdk ? (reflexRuntime ? "SDK path configured and NvAPI runtime found"
                                                   : "SDK path configured, but NvAPI64.dll is unavailable")
                                  : "set NVIDIA_REFLEX_SDK and install the licensed NVIDIA runtime"});
    return features;
}

std::string FormatEngineFeatures(const std::vector<FeatureSupport>& features) {
    std::ostringstream output;
    output << "Engine feature probes:\n";
    for (const FeatureSupport& feature : features) {
        output << "  " << feature.name << ": "
               << (feature.available ? "available" : "unavailable")
               << " — " << feature.detail << '\n';
    }
    return output.str();
}

}  // namespace XER::Games::OfficeEngineer2027
