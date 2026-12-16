cmake_minimum_required(VERSION 3.20)
# Hand-written build for the sqlite3 amalgamation (overlay, like x264/lame):
# compiles sqlite3.c into the static sqlite3.lib and installs headers.
project(sqlite3 C)

add_library(sqlite3 STATIC sqlite3.c)
target_include_directories(sqlite3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(sqlite3 PRIVATE
    SQLITE_ENABLE_FTS5 SQLITE_ENABLE_JSON1 SQLITE_ENABLE_RTREE
    SQLITE_ENABLE_COLUMN_METADATA SQLITE_DQS=0)
set_target_properties(sqlite3 PROPERTIES OUTPUT_NAME sqlite3)

install(TARGETS sqlite3 ARCHIVE DESTINATION lib)
install(FILES sqlite3.h sqlite3ext.h DESTINATION include)
