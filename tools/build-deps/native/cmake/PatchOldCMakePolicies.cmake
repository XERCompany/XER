# Replace explicit OLD policy behavior rejected by CMake 4.x in legacy projects.
# Required definitions: SOURCE_DIR.
if(NOT SOURCE_DIR)
    message(FATAL_ERROR "PatchOldCMakePolicies: missing SOURCE_DIR")
endif()
set(_file "${SOURCE_DIR}/CMakeLists.txt")
if(NOT EXISTS "${_file}")
    message(FATAL_ERROR "PatchOldCMakePolicies: ${_file} does not exist")
endif()
file(READ "${_file}" _content)
string(REPLACE "cmake_policy(SET CMP0025 OLD)" "cmake_policy(SET CMP0025 NEW)" _content "${_content}")
string(REPLACE "cmake_policy(SET CMP0054 OLD)" "cmake_policy(SET CMP0054 NEW)" _content "${_content}")
string(REPLACE "list(APPEND PLIBLIST \"-l\${LIB}\")" "if(LIB MATCHES \"^-l\")\n            list(APPEND PLIBLIST \"\${LIB}\")\n        else()\n            list(APPEND PLIBLIST \"-l\${LIB}\")\n        endif()" _content "${_content}")
file(WRITE "${_file}" "${_content}")
