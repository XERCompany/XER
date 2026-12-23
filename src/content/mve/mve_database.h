// mve_database.h — canonical database location for the vision subsystem.
//
// The project keeps its vision databases in the root folder of the project,
// next to the library system — not scattered across per-app data dirs.
// Resolution order for the root:
//   1. XER_PROJECT_ROOT environment variable (deployed/embedded layouts)
//   2. Upward walk from the working directory looking for project markers
//      (CMakeLists.txt + src/content/mve + third_party) — the dev layout
//   3. The working directory itself as a last resort
// XER_MVE_DB_PATH overrides the full file path of the gallery database.
#pragma once

#include <string>

namespace xer::mve {

// Project root discovery as described above. Never empty.
std::string ProjectRoot();

// Directory holding the vision databases — the project root itself.
// Created when missing so SQLite never fails on a fresh checkout.
std::string DatabaseDirectory();

// Full path of the gallery database file (xer_mve_gallery.db in the root).
std::string GalleryDatabasePath();

}  // namespace xer::mve
