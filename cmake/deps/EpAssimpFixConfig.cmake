# Post-install fixup for the assimp superbuild EP: assimp objects were
# compiled against the shared-prefix pugixml headers (whose pugiconfig.hpp
# does not define PUGIXML_HEADER_ONLY, unlike the contrib copy assimp
# normally uses), so assimp-vc143-mt.lib references the external pugixml
# library. Append it to the imported target's link interface.
# Runs with -DCONF=<prefix>/lib/cmake/assimp-5.4/assimpConfig.cmake.

file(READ "${CONF}" _cfg)
if(_cfg MATCHES "pugixml::pugixml")
    return()
endif()
file(APPEND "${CONF}" [=[

# XER deps: assimp objects reference external pugixml symbols (the prefix
# pugiconfig.hpp does not define PUGIXML_HEADER_ONLY) — link it transitively.
if(TARGET assimp::assimp)
    find_package(pugixml CONFIG QUIET)
    if(TARGET pugixml::pugixml)
        set_property(TARGET assimp::assimp APPEND PROPERTY
            INTERFACE_LINK_LIBRARIES pugixml::pugixml)
    endif()
endif()
]=])
