# nod (Rust): reads the player's disc image in every container (runtime/src/disc/image.cpp). Cargo builds it
# as a static library from the versions and checksums in its own Cargo.lock; the unpackers it needs are the
# ones the program has anyway. Needs cargo with the standard library for the target (rustup target add).
FetchContent_Declare(nod URL https://github.com/encounter/nod/archive/refs/tags/v2.0.0-alpha.12.tar.gz
                     URL_HASH SHA256=e696c90d37cbf9f1daf9edafca021c2a4006a9b9d7261af6f573f602522aa5cc SOURCE_SUBDIR none
                     PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/patch_nod.cmake)
FetchContent_MakeAvailable(nod)
find_program(CARGO cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin" REQUIRED NO_CMAKE_FIND_ROOT_PATH)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
  set(NOD_TARGET aarch64)
else()
  set(NOD_TARGET x86_64)
endif()
if(ANDROID)
  string(APPEND NOD_TARGET -linux-android)
elseif(WIN32)
  string(APPEND NOD_TARGET -pc-windows-gnullvm)
elseif(APPLE)
  string(APPEND NOD_TARGET -apple-darwin)
else()
  string(APPEND NOD_TARGET -unknown-linux-gnu)
endif()
set(CARGO_FOLDER "$ENV{CARGO_HOME}")
if(NOT CARGO_FOLDER AND CMAKE_HOST_WIN32)
  set(CARGO_FOLDER "$ENV{USERPROFILE}/.cargo")
elseif(NOT CARGO_FOLDER)
  set(CARGO_FOLDER "$ENV{HOME}/.cargo")
endif()
# no paths of the build machine in the program
set(NOD_FLAGS "--remap-path-prefix=${CARGO_FOLDER}=cargo --remap-path-prefix=${nod_SOURCE_DIR}=nod")
if(APPLE)
  set(NOD_ENV MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET})
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)  # cargo's own "cc" may not exist
  string(TOUPPER "${NOD_TARGET}" host)
  string(REPLACE "-" "_" host "${host}")
  list(APPEND NOD_ENV CARGO_TARGET_${host}_LINKER=${CMAKE_C_COMPILER})
endif()
set(NOD_LIBRARY ${CMAKE_BINARY_DIR}/nod/${NOD_TARGET}/release-lto/libnod.a)
add_custom_command(OUTPUT ${NOD_LIBRARY}
  COMMAND ${CMAKE_COMMAND} -E env "RUSTFLAGS=${NOD_FLAGS}" ${NOD_ENV}
          ${CARGO} rustc --locked -p nod-ffi --lib --crate-type staticlib --profile release-lto --target ${NOD_TARGET}
          --target-dir ${CMAKE_BINARY_DIR}/nod --no-default-features --features compress-bzip2,compress-lzma,compress-zlib,compress-zstd,threading
  WORKING_DIRECTORY ${nod_SOURCE_DIR}
  DEPENDS ${nod_SOURCE_DIR}/Cargo.lock ${CMAKE_CURRENT_LIST_FILE}
  COMMENT "nod for ${NOD_TARGET}" VERBATIM)
add_custom_target(nod_build DEPENDS ${NOD_LIBRARY})
add_library(nod INTERFACE)
add_dependencies(nod nod_build)
target_include_directories(nod INTERFACE ${nod_SOURCE_DIR}/nod-ffi/include)
target_link_libraries(nod INTERFACE ${NOD_LIBRARY} zstd_all bz2 liblzma)
if(ANDROID)
  target_link_libraries(nod INTERFACE z)
else()
  target_link_libraries(nod INTERFACE ZLIB::ZLIB ${CMAKE_DL_LIBS})
endif()
if(WIN32)
  target_link_libraries(nod INTERFACE ntdll userenv ws2_32 dbghelp synchronization)
endif()
# the parts the disc reader adds to a program
function(reads_discs target)
  target_link_libraries(${target} PRIVATE nod archive_static)
  target_include_directories(${target} PRIVATE ${libarchive_SOURCE_DIR}/libarchive)
endfunction()
set(DISC_LICENSES
  "nod (disc images) and the Rust libraries in it|MIT, Apache-2.0 and others|${CMAKE_SOURCE_DIR}/licenses/LICENSE-nod.txt"
  "bzip2 (disc images, archives)|bzip2-1.0.6|${bzip2_SOURCE_DIR}/LICENSE")
