#include "mve_database.h"

#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace xer::mve {
namespace {

bool IsProjectRoot(const std::filesystem::path& dir) {
    std::error_code ec;
    // The library system root: top-level CMake plus the vision sources plus
    // the deps prefix folder. Any checkout or worktree matches all three.
    return std::filesystem::exists(dir / "CMakeLists.txt", ec) &&
           std::filesystem::exists(dir / "src" / "content" / "mve", ec) &&
           std::filesystem::exists(dir / "third_party", ec);
}

std::string EnvValue(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string();
}

}  // namespace

std::string ProjectRoot() {
    const std::string override_root = EnvValue("XER_PROJECT_ROOT");
    if (!override_root.empty()) return override_root;
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::current_path(ec);
    if (ec) return ".";
    for (int depth = 0; depth < 12 && !dir.empty(); ++depth) {
        if (IsProjectRoot(dir)) return dir.lexically_normal().string();
        const std::filesystem::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    // Never fail: tests and embedded callers run outside any checkout.
    return std::filesystem::current_path(ec).string();
}

std::string DatabaseDirectory() {
    return ProjectRoot();
}

std::string GalleryDatabasePath() {
    const std::string override_path = EnvValue("XER_MVE_DB_PATH");
    if (!override_path.empty()) return override_path;
    std::filesystem::path path = std::filesystem::path(DatabaseDirectory()) / "xer_mve_gallery.db";
    return path.lexically_normal().string();
}

}  // namespace xer::mve
