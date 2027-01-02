# ---- the game's pictures, redrawn larger on the player's device (runtime/src/redraw)
# potrace: an edge of steps as smooth curves
FetchContent_Declare(potrace URL https://potrace.sourceforge.net/download/1.16/potrace-1.16.tar.gz
                     URL_HASH SHA256=be8248a17dedd6ccbaab2fcc45835bb0502d062e40fbded3bc56028ce5eb7acc SOURCE_SUBDIR none)
# stb_truetype: fills curves
FetchContent_Declare(stb_truetype URL https://raw.githubusercontent.com/nothings/stb/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_truetype.h
                     URL_HASH SHA256=428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f DOWNLOAD_NO_EXTRACT ON)
# Basis Universal: packs the results for the graphics chip; only its transcoder has that part
FetchContent_Declare(basisu URL https://github.com/BinomialLLC/basis_universal/archive/refs/tags/v2_50.tar.gz
                     URL_HASH SHA256=216e49e1f4213d4bfa4afaa07527e16bac28533dddd444197d3aa19230ac130c SOURCE_SUBDIR none)
# the network that makes them larger, and ncnn, which runs it on the graphics chip
FetchContent_Declare(realesrgan URL https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-ubuntu.zip
                     URL_HASH SHA256=e5aa6eb131234b87c0c51f82b89390f5e3e642b7b70f2b9bbe95b6a285a40c96 SOURCE_SUBDIR none)
FetchContent_Declare(ncnn URL https://github.com/Tencent/ncnn/archive/refs/tags/20261020.tar.gz
                     URL_HASH SHA256=968d8d8e65ccadc803322f8238736176e0f9c929fcf484895f58a63e6b227127
                     PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/patch_ncnn.cmake EXCLUDE_FROM_ALL)
set(NCNN_VERSION 20261020)
foreach(on NCNN_VULKAN NCNN_SIMPLEVK NCNN_SYSTEM_GLSLANG NCNN_THREADS NCNN_STRING NCNN_STDIO)
  set(${on} ON CACHE BOOL "" FORCE)
endforeach()
foreach(off NCNN_OPENMP NCNN_INSTALL_SDK NCNN_C_API NCNN_PLATFORM_API NCNN_BATCH NCNN_PIXEL NCNN_PIXEL_ROTATE NCNN_PIXEL_AFFINE NCNN_PIXEL_DRAWING NCNN_RUNTIME_CPU
            NCNN_BUILD_BENCHMARK NCNN_BUILD_TOOLS NCNN_BUILD_EXAMPLES NCNN_INT8 NCNN_WEIGHT_QUANT NCNN_BF16 NCNN_DISABLE_RTTI NCNN_DISABLE_EXCEPTION)
  set(${off} OFF CACHE BOOL "" FORCE)
endforeach()
# instructions that not every processor has: without NCNN_RUNTIME_CPU they would be used on all, and the graphics chip does the work
foreach(off ARM82 ARM82DOT ARM82FP16FML ARM84BF16 ARM84I8MM ARM86SVE ARM86SVE2 ARM86SVEBF16 ARM86SVEF32MM ARM86SVEI8MM AVX AVX2 AVX512 AVX512BF16 AVX512FP16 AVX512VNNI
            AVXNECONVERT AVXVNNI AVXVNNIINT16 AVXVNNIINT8 F16C FMA FMA4 XOP)
  set(NCNN_${off} OFF CACHE BOOL "" FORCE)
endforeach()
if(NOT WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
  set(NCNN_ARM82 ON CACHE BOOL "" FORCE)
  set(NCNN_RUNTIME_CPU ON CACHE BOOL "" FORCE)
endif()
if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
  set(NCNN_GNU_INLINE_ASM OFF CACHE BOOL "" FORCE)  # clang can't write Windows' unwind information for it
endif()
FetchContent_MakeAvailable(potrace stb_truetype basisu realesrgan)
FetchContent_GetProperties(ncnn)
if(NOT ncnn_POPULATED)
  FetchContent_Populate(ncnn)
endif()
# only the layers that the network has, and those that ncnn puts between them
file(STRINGS ${ncnn_SOURCE_DIR}/src/CMakeLists.txt layers REGEX "^ncnn_add_layer\\(")
foreach(layer ${layers})
  string(REGEX REPLACE "^ncnn_add_layer\\(([A-Za-z0-9_]+).*" "\\1" layer "${layer}")
  string(TOLOWER ${layer} option)  # an option of its own
  if(NOT layer MATCHES "^(Input|Split|Convolution|PReLU|PixelShuffle|Interp|BinaryOp|Packing|Padding|Cast|Flatten|Crop)$")
    set(WITH_LAYER_${option} OFF CACHE BOOL "" FORCE)
  endif()
endforeach()
function(add_ncnn)
  string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" CMAKE_SYSTEM_PROCESSOR)  # ncnn doesn't know Windows' ARM64 as arm64
  add_subdirectory(${ncnn_SOURCE_DIR} ${ncnn_BINARY_DIR} EXCLUDE_FROM_ALL)
endfunction()
add_ncnn()
target_compile_options(ncnn PRIVATE -w)
# where an installed glslang has this file
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/glslang_installed/glslang/SPIRV/GlslangToSpv.h CONTENT "#include <SPIRV/GlslangToSpv.h>\n")
target_include_directories(ncnn PRIVATE ${CMAKE_BINARY_DIR}/glslang_installed ${glslang_SOURCE_DIR})

enable_language(ASM)
set(model ${realesrgan_SOURCE_DIR}/models/realesr-animevideov3-x4)
if(APPLE)
  set(section ".const_data")
  set(prefix "_")
elseif(WIN32)
  set(section ".section .rdata,\"dr\"")
  set(prefix "")
else()
  set(section ".section .rodata")
  set(prefix "")
endif()
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/redraw_model.S @ONLY CONTENT "    @section@
    .globl @prefix@redraw_param, @prefix@redraw_param_end, @prefix@redraw_model
@prefix@redraw_param: .incbin \"@model@.param\"
@prefix@redraw_param_end:
    .balign 16
@prefix@redraw_model: .incbin \"@model@.bin\"
")
set(potrace_parts curve decompose potracelib trace)
list(TRANSFORM potrace_parts PREPEND ${potrace_SOURCE_DIR}/src/)
list(TRANSFORM potrace_parts APPEND .c)
add_library(redraw_parts STATIC ${potrace_parts} ${basisu_SOURCE_DIR}/transcoder/basisu_transcoder.cpp ${CMAKE_BINARY_DIR}/redraw_model.S
            runtime/src/redraw/enlarge.cpp)  # here, as ncnn has headers with the same names as ours
target_include_directories(redraw_parts SYSTEM PUBLIC ${potrace_SOURCE_DIR}/src ${basisu_SOURCE_DIR}/transcoder)
target_compile_definitions(redraw_parts PRIVATE HAVE_INTTYPES_H VERSION="1.16" PUBLIC BASISD_SUPPORT_KTX2=0)
target_compile_options(redraw_parts PRIVATE -w -O2 -ffunction-sections -fdata-sections)
target_link_libraries(redraw_parts PRIVATE ncnn)
file(GLOB REDRAW_SOURCES CONFIGURE_DEPENDS runtime/src/redraw/*.cpp)
list(FILTER REDRAW_SOURCES EXCLUDE REGEX "/enlarge\\.cpp$")

# only to read them, and what is painted while the game runs
set(REDRAWN_SOURCES runtime/src/redraw/pictures.cpp runtime/src/redraw/packed.cpp runtime/src/redraw/buttons.cpp runtime/src/redraw/painted.cpp)
function(redraws target)
  target_sources(${target} PRIVATE ${REDRAW_SOURCES})
  target_include_directories(${target} PRIVATE ${stb_truetype_SOURCE_DIR})
  target_link_libraries(${target} PRIVATE redraw_parts)
endfunction()
set(REDRAW_LICENSES
  "potrace (the edges of the redrawn pictures)|GPL-2.0-or-later (here under the license of this project)|"
  "stb_truetype|MIT or Public domain (notice in stb_truetype.h)|"
  "ncnn (runs the network that makes pictures larger)|BSD-3-Clause|${ncnn_SOURCE_DIR}/LICENSE.txt"
  "Real-ESRGAN (that network, realesr-animevideov3)|BSD-3-Clause|${CMAKE_SOURCE_DIR}/licenses/LICENSE-realesrgan.txt"
  "Basis Universal (packs pictures for the graphics chip)|Apache-2.0|${basisu_SOURCE_DIR}/LICENSE")

function(redraws_alone target)
  add_executable(${target} EXCLUDE_FROM_ALL runtime/tools/${target}.cpp ${REDRAW_SOURCES} runtime/src/art/picture.cpp runtime/src/gx/texture_decode.cpp
                 runtime/src/disc/partition.cpp runtime/src/disc/folder.cpp runtime/src/disc/crypto.cpp runtime/src/sha256.cpp runtime/src/recomp/program.cpp runtime/src/recomp/wii_program.cpp runtime/src/core.cpp runtime/src/crash_info.cpp)
  target_include_directories(${target} PRIVATE runtime/include runtime/src ${stb_truetype_SOURCE_DIR})
  target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
  target_link_libraries(${target} PRIVATE redraw_parts zstd_all ${CMAKE_DL_LIBS})
  if(WIN32)
    windows_program(${target})
    target_sources(${target} PRIVATE runtime/src/platform_windows.cpp)
  else()
    target_sources(${target} PRIVATE runtime/src/platform.cpp)
  endif()
  if(ANDROID)
    target_link_libraries(${target} PRIVATE log)
  endif()
endfunction()
# redraws the pictures of one file, to look at them and measure the time (not part of the app): --target redraw_pictures
redraws_alone(redraw_pictures)
# tries the redrawing with pictures of its own (not part of the app): --target redraw_test
redraws_alone(redraw_test)
