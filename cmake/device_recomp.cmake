find_package(LLVM REQUIRED CONFIG PATHS ${SUPERPAPERFLIP_LLVM_DIR}/lib/cmake/llvm NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
if(NOT LLVM_PACKAGE_VERSION STREQUAL "23.1.8")
  message(FATAL_ERROR "on-device recompiler needs LLVM 23.1.8 (tools/android/build-llvm.sh), found ${LLVM_PACKAGE_VERSION}")
endif()
message(STATUS "on-device recompiler: LLVM ${LLVM_PACKAGE_VERSION} from ${SUPERPAPERFLIP_LLVM_DIR}")
include(cmake/recomp_inputs.cmake)
set(OPS_CLANG ${CMAKE_C_COMPILER})
if(NOT APPLE AND SUPERPAPERFLIP_OPS_CLANG)  # one of a fixed version: with another one every player has to prepare the game again
  set(OPS_CLANG ${SUPERPAPERFLIP_OPS_CLANG})
  execute_process(COMMAND ${OPS_CLANG} --version OUTPUT_VARIABLE version COMMAND_ERROR_IS_FATAL ANY)
  if(NOT version MATCHES "clang version ([0-9.]+)")
    message(FATAL_ERROR "no clang: ${OPS_CLANG}")
  endif()
  string(REPLACE "clang ${CMAKE_C_COMPILER_VERSION}" "clang ${CMAKE_MATCH_1}" RECOMP_VERSION_EXTRA "${RECOMP_VERSION_EXTRA}")
endif()
if(APPLE)
  superpaperflip_macos_recomp()
elseif(NOT ANDROID)
  if(WIN32)
    set(RECOMP_SYSTEM "w64-windows-gnu")
  else()
    set(RECOMP_SYSTEM "linux-gnu")
  endif()
  string(REPLACE "linux-android30" "${RECOMP_SYSTEM}" RECOMP_OPS_FLAGS "${RECOMP_OPS_FLAGS}")
  string(REPLACE "linux-android30" "${RECOMP_SYSTEM}" RECOMP_VERSION_EXTRA "${RECOMP_VERSION_EXTRA}")
endif()
set(SUPERPAPERFLIP_LLVM_COMPONENTS core bitreader bitwriter passes ${RECOMP_LLVM_TARGET} target mc
    orcjit jitlink orcshared orctargetprocess executionengine)
llvm_map_components_to_libnames(SUPERPAPERFLIP_LLVM_LIBS ${SUPERPAPERFLIP_LLVM_COMPONENTS})
target_sources(superpaperflip PRIVATE runtime/src/recomp/emit.cpp runtime/src/recomp/locals.cpp runtime/src/recomp/compile.cpp
                            runtime/src/recomp/codegen.cpp runtime/src/recomp/build_code.cpp runtime/src/recomp/plan.cpp ${CMAKE_BINARY_DIR}/recomp_data.S)
set_source_files_properties(runtime/src/recomp/emit.cpp runtime/src/recomp/locals.cpp runtime/src/recomp/compile.cpp
                            runtime/src/recomp/codegen.cpp runtime/src/update.cpp PROPERTIES
                            INCLUDE_DIRECTORIES "${LLVM_INCLUDE_DIRS}")
target_compile_definitions(superpaperflip PRIVATE ${RECOMP_TARGET_DEFINE})
include(cmake/interpreter.cmake)
runs_interpreter(superpaperflip)
target_link_libraries(superpaperflip PRIVATE ${SUPERPAPERFLIP_LLVM_LIBS})
list(APPEND LIC_PARTS "LLVM (the on-device recompiler) and libc++|Apache-2.0 with LLVM Exceptions|${SUPERPAPERFLIP_LLVM_DIR}/LICENSE.TXT")
set(OPS_BC ${CMAKE_BINARY_DIR}/ops.bc)
add_custom_command(OUTPUT ${OPS_BC}
  # relative paths: the bitcode records the source file name as given (embedded in the app)
  COMMAND ${OPS_CLANG} ${RECOMP_OPS_FLAGS} -ffile-compilation-dir=. -emit-llvm
          -c runtime/src/recomp/ops.c -Iruntime/include -o ${OPS_BC}
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  DEPENDS runtime/src/recomp/ops.c runtime/src/recomp/ops_memory.h runtime/include/ppc.h runtime/include/ppc_nan.h VERBATIM)
set(recomp_data_s
"    .section ${RODATA_SECTION}
    .balign 16
    .global ${SYMBOL_PREFIX}superpaperflip_ops_bc, ${SYMBOL_PREFIX}superpaperflip_ops_bc_end
${SYMBOL_PREFIX}superpaperflip_ops_bc: .incbin \"${OPS_BC}\"
${SYMBOL_PREFIX}superpaperflip_ops_bc_end:
")
file(WRITE ${CMAKE_BINARY_DIR}/recomp_data.S "${recomp_data_s}")
set_source_files_properties(${CMAKE_BINARY_DIR}/recomp_data.S PROPERTIES OBJECT_DEPENDS ${OPS_BC})

target_sources(superpaperflip PRIVATE runtime/src/recomp/loader.cpp)
# the code cache's version: the recompiler's sources, the instruction semantics (ops.c, the
# Cpu layout in ppc.h) and LLVM
set(RECOMP_VERSION_DEPENDS ${RECOMP_MARK_FILES})
list(TRANSFORM RECOMP_VERSION_DEPENDS PREPEND ${CMAKE_SOURCE_DIR}/)
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/recomp_version.h
  COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_BINARY_DIR}/recomp_version.h -DSRC=${CMAKE_SOURCE_DIR} "-DEXTRA=${RECOMP_VERSION_EXTRA}"
          -P ${CMAKE_SOURCE_DIR}/cmake/recomp_version.cmake
  DEPENDS ${RECOMP_VERSION_DEPENDS} ${CMAKE_SOURCE_DIR}/cmake/recomp_version.cmake ${CMAKE_SOURCE_DIR}/cmake/recomp_inputs.cmake VERBATIM)
set_source_files_properties(runtime/src/recomp/loader.cpp PROPERTIES
  INCLUDE_DIRECTORIES "${LLVM_INCLUDE_DIRS};${CMAKE_BINARY_DIR}" OBJECT_DEPENDS ${CMAKE_BINARY_DIR}/recomp_version.h)
