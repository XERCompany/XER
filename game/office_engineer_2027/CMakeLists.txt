# Office Engineer 2027 — Windows-first game prototype inside the XER tree.

option(XER_BUILD_OFFICE_ENGINEER "Build Office Engineer 2027" ON)

if(XER_BUILD_OFFICE_ENGINEER)
    add_library(OfficeEngineer2027Core STATIC
        src/objectives.cc
        src/resource_pack.cc
        src/script_host.cc
        src/feature_support.cc
    )
    target_include_directories(OfficeEngineer2027Core
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/src
            ${CMAKE_SOURCE_DIR}/src
    )
    target_compile_features(OfficeEngineer2027Core PUBLIC cxx_std_23)
    target_link_libraries(OfficeEngineer2027Core PUBLIC XER_Helper)

    if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/xbyak/xbyak/xbyak.h")
        target_include_directories(OfficeEngineer2027Core PRIVATE
            "${CMAKE_SOURCE_DIR}/third_party/xbyak")
        target_compile_definitions(OfficeEngineer2027Core PRIVATE
            OFFICE_ENGINEER_HAS_XBYAK=1)
    else()
        target_compile_definitions(OfficeEngineer2027Core PRIVATE
            OFFICE_ENGINEER_HAS_XBYAK=0)
    endif()

    add_executable(office_engineer_2027 src/main.cc)
    target_link_libraries(office_engineer_2027 PRIVATE OfficeEngineer2027Core)
    target_compile_features(office_engineer_2027 PRIVATE cxx_std_23)

    # SDL2 is an optional external windowing/input library. It is synced as
    # source through xer_sync_dev and discovered as a package when the
    # Windows toolchain provides it; without it the same mission remains
    # available in console mode.
    find_package(SDL2 CONFIG QUIET)
    if(TARGET SDL2::SDL2)
        target_sources(office_engineer_2027 PRIVATE src/sdl_game.cc)
        target_compile_definitions(OfficeEngineer2027Core PUBLIC
            OFFICE_ENGINEER_HAS_SDL2=1)
        target_link_libraries(office_engineer_2027 PRIVATE SDL2::SDL2)
    else()
        target_compile_definitions(OfficeEngineer2027Core PUBLIC
            OFFICE_ENGINEER_HAS_SDL2=0)
        message(STATUS "office_engineer_2027: SDL2 not found — console mode only")
    endif()
    set_target_properties(office_engineer_2027 PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

    if(COMMAND xer_link_msys2_static)
        xer_link_msys2_static(office_engineer_2027)
    endif()

    if(BUILD_TESTING)
        add_test(NAME office_engineer_2027_selftest
                 COMMAND office_engineer_2027 --selftest)
    endif()
endif()
