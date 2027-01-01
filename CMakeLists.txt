cmake_minimum_required(VERSION 3.20)
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET 13.3 CACHE STRING "oldest macOS")
endif()
project(superpaperflip C CXX ASM)
if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "The recompiled game requires Clang (musttail support); select clang/clang++")
endif()

# no paths of the build machine in the binaries (__FILE__ in checks, debug info, the ops.c bitcode):
# file names are relative to the repository
add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}/=" "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=build/")
# Linux and Android on arm64: plain char is unsigned in that ABI, but signed on x86-64 and Apple
# arm64, where the runtime was written and tested (original project 2a54901)
if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
  add_compile_options(-fsigned-char)
elseif(ANDROID_ABI STREQUAL "x86_64" OR CMAKE_SYSTEM_NAME MATCHES "^(Linux|Windows)$" OR (APPLE AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"))
  add_compile_options(-fno-strict-float-cast-overflow)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# ---- vendored zstd 1.6.0 (BSD): archives and disc images, save states
set(ZSTD_DIR ${CMAKE_SOURCE_DIR}/runtime/third_party/zstd/lib)
file(GLOB ZSTD_SOURCES CONFIGURE_DEPENDS ${ZSTD_DIR}/common/*.c ${ZSTD_DIR}/decompress/*.c ${ZSTD_DIR}/compress/*.c)
add_library(zstd_all STATIC ${ZSTD_SOURCES})
target_include_directories(zstd_all PUBLIC ${ZSTD_DIR})
target_compile_definitions(zstd_all PRIVATE ZSTD_DISABLE_ASM ZSTD_LEGACY_SUPPORT=0)
target_compile_options(zstd_all PRIVATE -w -O2)

set(SUPERPAPERFLIP_VERSION "" CACHE STRING "release version shown in reports and logs (default: from git describe)")
set(SUPERPAPERFLIP_COMMIT "" CACHE STRING "commit reported by the build (default: from git, -dirty with local changes)")
set(SUPERPAPERFLIP_BUILD_INFO ${CMAKE_BINARY_DIR}/generated/build_info.cpp)
add_custom_target(superpaperflip_build_info
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${SUPERPAPERFLIP_BUILD_INFO} "-DVERSION=${SUPERPAPERFLIP_VERSION}" "-DCOMMIT=${SUPERPAPERFLIP_COMMIT}"
          -P ${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake
  BYPRODUCTS ${SUPERPAPERFLIP_BUILD_INFO}
  COMMENT "Build info (version, commit)" VERBATIM)

# ---- runtime sources shared by both platforms
file(GLOB RUNTIME_SOURCES CONFIGURE_DEPENDS runtime/src/*.cpp runtime/src/*.c runtime/src/disc/*.cpp)
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "audio_(out_(aaudio|sdl)|queue)\\.cpp$")
set(SYMBOL_PREFIX)
if(WIN32)
  list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/platform\\.cpp$")
  set(RODATA_SECTION ".rdata,\"dr\"")
else()
  list(FILTER RUNTIME_SOURCES EXCLUDE REGEX "/platform_windows\\.cpp$")
  set(RODATA_SECTION .rodata)
endif()
if(APPLE)
  set(RODATA_SECTION __TEXT,__const)
  set(SYMBOL_PREFIX _)
endif()
file(GLOB GX_SOURCES CONFIGURE_DEPENDS runtime/src/gx/*.cpp)
file(GLOB ART_SOURCES CONFIGURE_DEPENDS runtime/src/art/*.cpp)
file(GLOB SYSTEM_SOURCES CONFIGURE_DEPENDS runtime/src/system/*.cpp runtime/src/input/*.cpp)
file(GLOB HUD_SOURCES CONFIGURE_DEPENDS runtime/src/hud/*.cpp)
# where each program has the functions and variables that ours use (console::map_of)
file(GLOB PROGRAM_MAPS CONFIGURE_DEPENDS runtime/src/system/maps/*.map)
file(GLOB HUD_MAPS CONFIGURE_DEPENDS runtime/src/hud/maps/*.map)
set(maps)
foreach(map ${PROGRAM_MAPS})
  file(READ ${map} text)
  # What only the second screen reads is kept apart: the prepared code doesn't depend on it, so it is not part of a release's code mark (RECOMP_MARK_FILES).
  get_filename_component(name ${map} NAME)
  file(READ runtime/src/hud/maps/${name} more)
  string(APPEND maps "R\"map(${text}${more})map\",\n")
endforeach()
file(READ runtime/src/hud/maps/us2.map more)
string(REGEX MATCHALL "[A-Za-z_0-9]+ (func|data)" more "${more}")
foreach(source natives remote mods)
  file(READ runtime/src/system/${source}.cpp text)
  foreach(name ${more})
    string(REGEX REPLACE " .*" "" name ${name})
    string(FIND "${text}" "\"${name}\"" at)
    if(NOT at EQUAL -1)
      message(FATAL_ERROR "${source}.cpp uses ${name}: it belongs in runtime/src/system/maps")
    endif()
  endforeach()
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/maps/maps.inc CONTENT "${maps}" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROGRAM_MAPS} ${HUD_MAPS} runtime/src/system/natives.cpp runtime/src/system/remote.cpp runtime/src/system/mods.cpp)
set_source_files_properties(runtime/src/system/natives.cpp PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_BINARY_DIR}/maps)
list(APPEND RUNTIME_SOURCES runtime/third_party/paper-cut/brstm_pc.c ${SUPERPAPERFLIP_BUILD_INFO} ${GX_SOURCES} ${ART_SOURCES} ${SYSTEM_SOURCES} ${HUD_SOURCES})

if(ANDROID)
  include(cmake/vulkan_parts.cmake NO_POLICY_SCOPE)
  FetchContent_Declare(adrenotools GIT_REPOSITORY https://github.com/bylaws/libadrenotools.git
                       GIT_TAG 8fae8ce254dfc1344527e05301e43f37dea2df80 GIT_SUBMODULES_RECURSE TRUE
                       PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/patch_adrenotools.cmake)
  if(NOT CMAKE_ANDROID_ARCH_ABI)
    set(CMAKE_ANDROID_ARCH_ABI ${ANDROID_ABI})  # libadrenotools checks it
  endif()
  FetchContent_MakeAvailable(glslang vma volk)
  if(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    FetchContent_MakeAvailable(adrenotools)
    set(ADRENOTOOLS adrenotools)
  endif()
  include(cmake/archives.cmake NO_POLICY_SCOPE)
  include(cmake/disc.cmake NO_POLICY_SCOPE)
  include(cmake/redraw.cmake NO_POLICY_SCOPE)

  file(GLOB VK_SOURCES CONFIGURE_DEPENDS runtime/src/vk/*.cpp)
  file(GLOB ANDROID_SOURCES CONFIGURE_DEPENDS runtime/src/android/*.cpp)

  # the runtime's own shaders (runtime/shaders), compiled to SPIR-V here with the NDK's glslc: the
  # sources include the words as numbers ("<name>.inc"), so no shader is compiled at start
  file(GLOB GLSLC_DIRS LIST_DIRECTORIES true "${ANDROID_NDK}/shader-tools/*")
  find_program(GLSLC glslc HINTS ${GLSLC_DIRS} NO_CMAKE_FIND_ROOT_PATH REQUIRED)
  include(cmake/own_shaders.cmake)

  add_library(superpaperflip SHARED ${RUNTIME_SOURCES} runtime/src/audio_out_aaudio.cpp runtime/src/audio_queue.cpp ${VK_SOURCES} ${ANDROID_SOURCES}
                          ${volk_SOURCE_DIR}/volk.c ${SPV_INCS}
                          runtime/src/recomp/program.cpp runtime/src/recomp/decode.cpp runtime/src/recomp/wii_program.cpp
                           runtime/src/recomp/finder.cpp runtime/src/recomp/missed.cpp)
  add_dependencies(superpaperflip superpaperflip_build_info)
  redraws(superpaperflip)
  target_include_directories(superpaperflip PRIVATE runtime/include runtime/src ${vma_SOURCE_DIR}/include ${glslang_SOURCE_DIR}
                                          ${volk_SOURCE_DIR} ${CMAKE_BINARY_DIR}/shaders)
  # no Vulkan prototypes: every vk* call goes through volk's function pointers
  target_compile_definitions(superpaperflip PRIVATE VK_NO_PROTOTYPES VK_USE_PLATFORM_ANDROID_KHR VMA_STATIC_VULKAN_FUNCTIONS=0
                                      VMA_DYNAMIC_VULKAN_FUNCTIONS=1 VMA_VULKAN_VERSION=1001000)  # Vulkan 1.1 entry points only
  target_compile_options(superpaperflip PRIVATE -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-private-field
                                      -Wno-nullability-completeness -Wno-mismatched-tags -ffp-contract=off)
  # 16 KiB page devices (Android 15+); -Bsymbolic: calls between the recompiled functions bind
  # directly instead of through the PLT (their names stay exported for backtraces)
  target_link_options(superpaperflip PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,-Bsymbolic" "-Wl,--exclude-libs,ALL" "-Wl,--gc-sections")
  target_link_libraries(superpaperflip PRIVATE glslang glslang-default-resource-limits SPIRV SPIRV-Tools-opt SPIRV-Tools-static
                                     ${ADRENOTOOLS} android jnigraphics nativewindow log aaudio z dl)
  reads_discs(superpaperflip)
  if(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    add_dependencies(superpaperflip main_hook hook_impl)
    foreach(t main_hook hook_impl)
      target_link_options(${t} PRIVATE "-Wl,-z,max-page-size=16384")
    endforeach()
  endif()

  add_custom_command(TARGET superpaperflip POST_BUILD COMMAND bash ${CMAKE_SOURCE_DIR}/tools/android/audit_page_size.sh $<TARGET_FILE:superpaperflip> VERBATIM)
  if(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    add_custom_command(TARGET superpaperflip POST_BUILD COMMAND bash ${CMAKE_SOURCE_DIR}/tools/android/audit_page_size.sh $<TARGET_FILE:main_hook> $<TARGET_FILE:hook_impl> VERBATIM)
  endif()

  # ---- the licenses of everything in the APK, shown in the app (About and licenses)
  if(ADRENOTOOLS)
    set(ADRENOTOOLS_LICENSE "libadrenotools|BSD-2-Clause|${adrenotools_SOURCE_DIR}/LICENSE")
    set(LINKERNSBYPASS_LICENSE "linkernsbypass (part of libadrenotools)|BSD-2-Clause|${adrenotools_SOURCE_DIR}/lib/linkernsbypass/LICENSE")
  endif()
  set(LIC_PARTS
    "This project|GPL-3.0-or-later|${CMAKE_SOURCE_DIR}/LICENSE"
    "Paint Splash, ZeldaWWHDRecomp and this project's own files that say so|MPL-2.0|${CMAKE_SOURCE_DIR}/licenses/LICENSE-MPL-2.0.txt"
    "Dolphin (the sound mixer, in runtime/src/system/sound_mixer.cpp and sound_weights.inc, Copyright 2008 Dolphin Emulator Project)|GPL-2.0-or-later (here under the license of this project)|"
    "The Conduit Recomp (parts of the console below the game, in runtime/src/system)|MIT|${CMAKE_SOURCE_DIR}/licenses/LICENSE-conduit.txt"
    "aurora (how the Wii Remote's library calculates, in runtime/src/system/remote.cpp)|MIT|${CMAKE_SOURCE_DIR}/licenses/LICENSE-aurora.txt"
    "noclip.website (how the game's figures are stored and move, in runtime/src/art/figure.cpp)|MIT|${CMAKE_SOURCE_DIR}/licenses/LICENSE-noclip.txt"
    "Rounded M+ (the kanji of the game's letters, in runtime/src/vk/kanji.inc, Copyright 2016 The Rounded M+ Project Authors)|OFL-1.1|${CMAKE_SOURCE_DIR}/licenses/LICENSE-mplus.txt"
    "GamepadMotionHelpers (a controller's sensors)|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/GamepadMotionHelpers/LICENSE"
    "Paper Cut (the music of the preparing page)|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/paper-cut/LICENSE"
    "SMAA (edge smoothing)|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/smaa/LICENSE.txt"
    "AMD FidelityFX Super Resolution 1|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/fsr1/LICENSE.txt"
    "Cemu (the reciprocal estimate tables, in runtime/src/espresso_fp.c)|MPL-2.0 (text below)|"
    "Zstandard (zstd: archives, disc images, save states)|BSD-3-Clause|${CMAKE_SOURCE_DIR}/runtime/third_party/zstd/LICENSE"
    "glslang|BSD-3-Clause and others|${glslang_SOURCE_DIR}/LICENSE.txt"
    "SPIRV-Tools|Apache-2.0|${spirv_tools_SOURCE_DIR}/LICENSE"
    "SPIRV-Headers|MIT|${spirv_headers_SOURCE_DIR}/LICENSE"
    "Vulkan Memory Allocator|MIT|${vma_SOURCE_DIR}/LICENSE.txt"
    "volk|MIT|${volk_SOURCE_DIR}/LICENSE.md"
    ${ADRENOTOOLS_LICENSE}
    "libarchive (archives)|BSD-2-Clause|${libarchive_SOURCE_DIR}/COPYING"
    "liblzma from XZ Utils (archives, disc images)|0BSD|${xz_SOURCE_DIR}/COPYING.0BSD"
    ${DISC_LICENSES}
    ${REDRAW_LICENSES}
    ${LINKERNSBYPASS_LICENSE})
  if(SUPERPAPERFLIP_BUNDLED_TURNIP)
    list(APPEND LIC_PARTS "Mesa Turnip (the bundled GPU driver)|MIT|${CMAKE_SOURCE_DIR}/runtime/third_party/mesa-turnip/LICENSE")
  endif()
  if(CMAKE_ANDROID_ARCH_ABI STREQUAL "x86_64")
    set(SUPERPAPERFLIP_RECOMP_TARGET x86_64)
    set(LLVM_BUILD llvm-x86_64)
  else()
    set(SUPERPAPERFLIP_RECOMP_TARGET aarch64)
    set(LLVM_BUILD llvm)
  endif()
  set(SUPERPAPERFLIP_LLVM_DIR ${CMAKE_SOURCE_DIR}/build/${LLVM_BUILD}/install CACHE PATH "LLVM built for Android (tools/android/build-llvm.sh)")
  if(NOT EXISTS ${SUPERPAPERFLIP_LLVM_DIR}/lib/cmake/llvm/LLVMConfig.cmake)
    message(FATAL_ERROR "no LLVM in ${SUPERPAPERFLIP_LLVM_DIR} (tools/android/build-llvm.sh)")
  endif()
  include(cmake/device_recomp.cmake)

  include(cmake/gx_replay.cmake)
  include(cmake/licenses.cmake)

elseif(WIN32 OR APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
  include(cmake/desktop.cmake NO_POLICY_SCOPE)

else()
  message(FATAL_ERROR "supported targets: Android, Linux, macOS and Windows (Vulkan); see README.md")
endif()
target_link_libraries(superpaperflip PRIVATE zstd_all)

option(SUPERPAPERFLIP_LTO "Release builds: optimize the program across its source files (ThinLTO)" ON)
if(SUPERPAPERFLIP_LTO AND CMAKE_BUILD_TYPE STREQUAL "Release")
  target_compile_options(superpaperflip PRIVATE $<$<COMPILE_LANGUAGE:C,CXX>:-flto=thin>)
  target_link_options(superpaperflip PRIVATE -flto=thin)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")  # elsewhere the compiler's own linker is one that can do it
    string(REGEX MATCH "^[0-9]+" clang_major "${CMAKE_CXX_COMPILER_VERSION}")
    get_filename_component(clang_folder "${CMAKE_CXX_COMPILER}" DIRECTORY)
    find_program(SUPERPAPERFLIP_LLD NAMES ld.lld-${clang_major} ld.lld HINTS "${clang_folder}")
    if(NOT SUPERPAPERFLIP_LLD)
      message(FATAL_ERROR "ld.lld is missing: install lld for clang ${clang_major}, or build with -DSUPERPAPERFLIP_LTO=OFF")
    endif()
    target_link_options(superpaperflip PRIVATE -fuse-ld=${SUPERPAPERFLIP_LLD})
  endif()
endif()
