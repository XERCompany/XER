#include "resource_guard.h"
#include <windows.h>
#include <cstdio>

int main() {
    if (!ResourceGuard::CurrentRssMib()) return 1;
    std::string error;
    // This test owns its process. A job limit lasts until process exit.
    for (int mib : {1024, 512, 1024}) {
        if (!ApplyProcessMemoryLimits(mib, &error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 2;
        }
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    if (!QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation,
                                   &info, sizeof(info), nullptr)) return 3;
    if (!(info.BasicLimitInformation.LimitFlags & JOB_OBJECT_LIMIT_PROCESS_MEMORY)) return 4;
    return info.ProcessMemoryLimit == 512ULL * 1024 * 1024 ? 0 : 5;
}
