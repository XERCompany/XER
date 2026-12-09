#pragma once

#include <cstdint>

namespace XER::Games::OfficeEngineer2027 {

struct OfficeEngineerScriptWorldV1 {
    std::uint32_t hasLanCable = 0;
    std::uint32_t cableConnected = 0;
    std::uint32_t connectionVerified = 0;
};

constexpr std::uint32_t kOfficeEngineerScriptAbiVersion = 1;

}  // namespace XER::Games::OfficeEngineer2027

#if defined(_WIN32)
#define OFFICE_ENGINEER_SCRIPT_EXPORT extern "C" __declspec(dllexport)
#else
#define OFFICE_ENGINEER_SCRIPT_EXPORT extern "C" __attribute__((visibility("default")))
#endif
