#include "script_api.h"

using XER::Games::OfficeEngineer2027::OfficeEngineerScriptWorldV1;
using XER::Games::OfficeEngineer2027::kOfficeEngineerScriptAbiVersion;

OFFICE_ENGINEER_SCRIPT_EXPORT std::uint32_t OfficeEngineerScriptAbiVersion() {
    return kOfficeEngineerScriptAbiVersion;
}

OFFICE_ENGINEER_SCRIPT_EXPORT const char* OfficeEngineerScriptName() {
    return "objective.find_lan_cable";
}

OFFICE_ENGINEER_SCRIPT_EXPORT bool OfficeEngineerScriptCanComplete(
    const OfficeEngineerScriptWorldV1* world) {
    return world != nullptr && world->hasLanCable == 0;
}

OFFICE_ENGINEER_SCRIPT_EXPORT void OfficeEngineerScriptApply(
    OfficeEngineerScriptWorldV1* world) {
    if (world != nullptr) {
        world->hasLanCable = 1;
    }
}
