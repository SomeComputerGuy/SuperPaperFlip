if(APPLE)
  set(OLDEST_CLANG 17)
else()
  set(OLDEST_CLANG 18)
endif()
if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS OLDEST_CLANG)
  message(FATAL_ERROR "clang ${OLDEST_CLANG} or newer is needed: older ones break functions that return a value with preserve_most")
endif()
include(cmake/vulkan_parts.cmake NO_POLICY_SCOPE)
FetchContent_Declare(vulkan_headers URL https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.370.0.tar.gz
                     URL_HASH SHA256=e5c30210ffe513138552c12f5e3cc98224c9982df6ed93a4b7c76e7a8524ac1e SOURCE_SUBDIR none)
FetchContent_MakeAvailable(glslang vma volk vulkan_headers)
option(SUPERPAPERFLIP_SYSTEM_SDL "use the system's SDL3 instead of building it" OFF)
if(SUPERPAPERFLIP_SYSTEM_SDL)
  find_package(SDL3 3.4 REQUIRED CONFIG)
else()
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  foreach(o SDL_TEST_LIBRARY SDL_TESTS SDL_EXAMPLES SDL_INSTALL SDL_CAMERA)
    set(${o} OFF CACHE BOOL "" FORCE)
  endforeach()
  FetchContent_Declare(SDL3 URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
                       URL_HASH SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
                       PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/patch_sdl.cmake)
  FetchContent_MakeAvailable(SDL3)
  set(SDL_LICENSE "SDL|Zlib|${SDL3_SOURCE_DIR}/LICENSE.txt")
endif()
if(WIN32)
  enable_language(RC)
  include(cmake/windows.cmake NO_POLICY_SCOPE)
else()
  find_package(ZLIB REQUIRED)
endif()
include(cmake/archives.cmake NO_POLICY_SCOPE)
include(cmake/disc.cmake NO_POLICY_SCOPE)
include(cmake/redraw.cmake NO_POLICY_SCOPE)
find_program(GLSLC glslc REQUIRED NO_CMAKE_FIND_ROOT_PATH)
include(cmake/own_shaders.cmake)

file(GLOB VK_SOURCES CONFIGURE_DEPENDS runtime/src/vk/*.cpp)
list(FILTER VK_SOURCES EXCLUDE REGEX "/vk_vsync\\.cpp$")
file(GLOB DESKTOP_SOURCES CONFIGURE_DEPENDS runtime/src/desktop/*.cpp)
list(APPEND DESKTOP_SOURCES runtime/src/android/unpack.cpp)
add_executable(superpaperflip ${RUNTIME_SOURCES} runtime/src/audio_out_sdl.cpp runtime/src/audio_queue.cpp ${VK_SOURCES}
                           ${DESKTOP_SOURCES} ${volk_SOURCE_DIR}/volk.c ${SPV_INCS}
                           runtime/src/recomp/program.cpp runtime/src/recomp/decode.cpp runtime/src/recomp/wii_program.cpp
                           runtime/src/recomp/finder.cpp runtime/src/recomp/missed.cpp)
add_dependencies(superpaperflip superpaperflip_build_info)
redraws(superpaperflip)
target_include_directories(superpaperflip PRIVATE runtime/include runtime/src ${vma_SOURCE_DIR}/include ${glslang_SOURCE_DIR}
                           ${volk_SOURCE_DIR} ${vulkan_headers_SOURCE_DIR}/include ${CMAKE_BINARY_DIR}/shaders)
reads_discs(superpaperflip)
target_compile_definitions(superpaperflip PRIVATE VK_NO_PROTOTYPES VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1 VMA_VULKAN_VERSION=1001000)
target_compile_options(superpaperflip PRIVATE -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-private-field -Wno-nullability-completeness
                       -Wno-mismatched-tags -ffp-contract=off)
if(WIN32)
  superpaperflip_windows(superpaperflip)
elseif(APPLE)
  include(cmake/macos.cmake)
  superpaperflip_macos(superpaperflip)
else()
  target_link_options(superpaperflip PRIVATE "-Wl,--dynamic-list=${CMAKE_SOURCE_DIR}/cmake/desktop_exports.txt" "-Wl,--exclude-libs,ALL" "-Wl,-z,noexecstack")
  set_target_properties(superpaperflip PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/cmake/desktop_exports.txt)
endif()
option(SUPERPAPERFLIP_UPDATES "a published release: it can look for newer ones and install them" OFF)
if(SUPERPAPERFLIP_UPDATES)
  set_source_files_properties(runtime/src/desktop/updater.cpp PROPERTIES COMPILE_DEFINITIONS SUPERPAPERFLIP_UPDATES)
endif()
target_link_libraries(superpaperflip PRIVATE glslang glslang-default-resource-limits SPIRV SPIRV-Tools-opt SPIRV-Tools-static SDL3::SDL3 ZLIB::ZLIB ${CMAKE_DL_LIBS})
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  set(SUPERPAPERFLIP_RECOMP_TARGET x86_64)
else()
  set(SUPERPAPERFLIP_RECOMP_TARGET aarch64)
endif()
if(WIN32)
  set(ZLIB_LICENSE "zlib|Zlib|${zlib_SOURCE_DIR}/LICENSE" "mingw-w64 runtime (with winpthreads)|MIT and others|${LLVM_MINGW}/${WINDOWS_ARCH}-w64-mingw32/share/mingw32/COPYING.MinGW-w64-runtime.txt")
endif()
set(LIC_PARTS
  "This project|GPL-3.0-or-later|${CMAKE_SOURCE_DIR}/LICENSE"
  "Paint Splash, ZeldaWWHDRecomp and this project's own files that say so|MPL-2.0|${CMAKE_SOURCE_DIR}/licenses/LICENSE-MPL-2.0.txt"
  "Dolphin (the sound mixer, in runtime/src/system/sound_mixer.cpp and sound_weights.inc, Copyright 2008 Dolphin Emulator Project)|GPL-2.0-or-later (here under the license of this project)|"
  "The Conduit Recomp (parts of the console below the game, in runtime/src/system)|MIT|${CMAKE_SOURCE_DIR}/licenses/LICENSE-conduit.txt"
  "aurora (how the Wii Remote's library calculates, in runtime/src/system/remote.cpp)|MIT|${CMAKE_SOURCE_DIR}/licenses/LICENSE-aurora.txt"
  "Rounded M+ (the kanji of the game's letters, in runtime/src/vk/kanji.inc, Copyright 2016 The Rounded M+ Project Authors)|OFL-1.1|${CMAKE_SOURCE_DIR}/licenses/LICENSE-mplus.txt"
  "GamepadMotionHelpers (a controller's sensors)|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/GamepadMotionHelpers/LICENSE"
  "Paper Cut (the music of the preparing page)|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/paper-cut/LICENSE"
  "SMAA (edge smoothing)|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/smaa/LICENSE.txt"
  "AMD FidelityFX Super Resolution 1|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/fsr1/LICENSE.txt"
  "Cemu (the reciprocal estimate tables, in runtime/src/espresso_fp.c)|MPL-2.0 (text below)|"
  ${SDL_LICENSE}
  "Zstandard (zstd: archives, disc images, save states)|BSD-3-Clause|${CMAKE_SOURCE_DIR}/runtime/third_party/zstd/LICENSE"
  "glslang|BSD-3-Clause and others|${glslang_SOURCE_DIR}/LICENSE.txt"
  "SPIRV-Tools|Apache-2.0|${spirv_tools_SOURCE_DIR}/LICENSE"
  "SPIRV-Headers|MIT|${spirv_headers_SOURCE_DIR}/LICENSE"
  "Vulkan Memory Allocator|MIT|${vma_SOURCE_DIR}/LICENSE.txt"
  "volk|MIT|${volk_SOURCE_DIR}/LICENSE.md"
  ${MOLTENVK_LICENSE}
  "noclip.website (how the game's figures are stored and move, in runtime/src/art/figure.cpp)|MIT|${CMAKE_SOURCE_DIR}/licenses/LICENSE-noclip.txt"
  "stb_image|MIT or Public domain (notice in stb_image.h)|"
  ${REDRAW_LICENSES}
  ${DISC_LICENSES}
  "libarchive (archives)|BSD-2-Clause|${libarchive_SOURCE_DIR}/COPYING"
  ${ZLIB_LICENSE}
  "liblzma from XZ Utils (archives, disc images)|0BSD|${xz_SOURCE_DIR}/COPYING.0BSD")
if(WIN32)
  set(SUPERPAPERFLIP_LLVM_DIR ${CMAKE_SOURCE_DIR}/build/llvm-windows/install CACHE PATH "LLVM (tools/windows/build-llvm.sh)")
elseif(APPLE)
  set(SUPERPAPERFLIP_LLVM_DIR ${CMAKE_SOURCE_DIR}/build/llvm-macos/install CACHE PATH "LLVM (tools/linux/build-llvm.sh)")
else()
  set(SUPERPAPERFLIP_LLVM_DIR ${CMAKE_SOURCE_DIR}/build/llvm-linux/install CACHE PATH "LLVM (tools/linux/build-llvm.sh)")
endif()
include(cmake/device_recomp.cmake)
include(cmake/recomp_test.cmake)
include(cmake/gx_test.cmake)
include(cmake/loader_test.cmake)
include(cmake/system_test.cmake)
include(cmake/backup_test.cmake)
include(cmake/update_test.cmake)
include(cmake/menu_test.cmake)
include(cmake/best_test.cmake)
include(cmake/headless.cmake)
if(NOT WIN32 AND NOT APPLE)
  include(cmake/gx_replay.cmake)
endif()
include(cmake/ui_assets.cmake)
include(cmake/licenses.cmake)
