# Toolchain file: HypeAI OS x86_64 (freestanding, XER_HYPEAICORE).
#
#   cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/platforms/hypeai-x64.cmake ...
#
# HypeAI OS has no POSIX layer and no syscall interface: userland talks
# to the kernel through the proprietary service-gate channel ABI
# (int 0xF0). XER binaries for HypeAI OS are built freestanding against
# the HypeAICore runtime port; LLVM/Clang from XERCompany/llvm-hypeai
# predefines __hypeai__ for the x86_64-unknown-hypeai triple.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER   clang   CACHE FILEPATH "C compiler"   FORCE)
set(CMAKE_CXX_COMPILER clang++ CACHE FILEPATH "C++ compiler" FORCE)

set(XER_HYPEAI_TRIPLE x86_64-unknown-hypeai)
set(CMAKE_C_COMPILER_TARGET   ${XER_HYPEAI_TRIPLE})
set(CMAKE_CXX_COMPILER_TARGET ${XER_HYPEAI_TRIPLE})

set(XER_HYPEAI_FLAGS
    "-ffreestanding -fno-builtin -fno-exceptions -fno-rtti -mno-red-zone")
set(CMAKE_C_FLAGS_INIT   "${XER_HYPEAI_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${XER_HYPEAI_FLAGS}")

# Freestanding: no host OS libraries exist to link against.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
