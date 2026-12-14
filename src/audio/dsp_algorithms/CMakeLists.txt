# XER Audio DSP Algorithms CMake Configuration

# Collect DSP sources
file(GLOB_RECURSE DSP_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cc"
)
if(APPLE)
    file(GLOB_RECURSE _xer_apple_mm "${CMAKE_CURRENT_SOURCE_DIR}/*.mm")
    list(APPEND DSP_SOURCES ${_xer_apple_mm})
endif()

file(GLOB_RECURSE DSP_HEADERS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)

# Create DSP library
add_library(XER_AudioDSP STATIC ${DSP_SOURCES} ${DSP_HEADERS})

target_include_directories(XER_AudioDSP
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
)

# Link with vcpkg libraries
target_link_libraries(XER_AudioDSP
    PUBLIC
        absl::strings
        unofficial::pthreadpool
        unofficial::fxdiv::fxdiv
)

# Intel MKL accelerates the DFTI backend when present (vcpkg on Windows,
# intel-mkl on Linux); no system package exists on macOS/MSYS2.
if(TARGET MKL::MKL)
    target_link_libraries(XER_AudioDSP PUBLIC MKL::MKL)
endif()

# FFTW float backend. This was linked into the umbrella audio library
# but the compile definition that actually SELECTS the backend in
# dsp_fft_engine.cc was never set anywhere, so every FFT consumer
# (STFT, spectral processing, pitch) silently ran the O(N^2) naive DFT
# fallback — orders of magnitude slower than real time for any useful
# transform size. Link the dependency here where the backend lives and
# define the selection macro.
if(TARGET FFTW3::fftw3f)
    target_link_libraries(XER_AudioDSP PUBLIC FFTW3::fftw3f)
    target_compile_definitions(XER_AudioDSP PRIVATE ENGINE_HAS_FFTW3F=1)
endif()

# C++ standard
target_compile_features(XER_AudioDSP PUBLIC cxx_std_23)

# Compiler flags with SIMD optimization
if(MSVC)
    target_compile_options(XER_AudioDSP PRIVATE /W4 /WX- /O2 /arch:AVX2)
else()
    target_compile_options(XER_AudioDSP PRIVATE -Wall -Wextra -Wpedantic -O3 -march=native -msse2 -mavx2)
endif()
