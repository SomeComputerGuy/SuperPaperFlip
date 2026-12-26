# the recompiler, tried out with a small program of its own (not part of the app): cmake --build ... --target recomp_test
set(recomp runtime/src/recomp)
add_executable(recomp_test EXCLUDE_FROM_ALL runtime/tools/recomp_test.cpp ${recomp}/program.cpp ${recomp}/finder.cpp ${recomp}/missed.cpp ${recomp}/decode.cpp ${recomp}/emit.cpp ${recomp}/locals.cpp
               ${recomp}/compile.cpp ${recomp}/codegen.cpp ${recomp}/build_code.cpp ${recomp}/loader.cpp runtime/src/crash_info.cpp runtime/src/guest_memory.cpp runtime/src/espresso_fp.c runtime/src/hardware.cpp runtime/src/gx/pipe.cpp
               runtime/src/disc/crypto.cpp runtime/src/sha256.cpp ${CMAKE_BINARY_DIR}/recomp_data.S)
target_include_directories(recomp_test PRIVATE runtime/include runtime/src ${LLVM_INCLUDE_DIRS} ${CMAKE_BINARY_DIR})
target_compile_definitions(recomp_test PRIVATE ${RECOMP_TARGET_DEFINE})
target_compile_options(recomp_test PRIVATE -ffp-contract=off)
include(cmake/interpreter.cmake)
runs_interpreter(recomp_test)
target_link_libraries(recomp_test PRIVATE ${SUPERPAPERFLIP_LLVM_LIBS} ZLIB::ZLIB ${CMAKE_DL_LIBS})
if(WIN32)
  windows_program(recomp_test)
  target_sources(recomp_test PRIVATE runtime/src/platform_windows.cpp)
  target_link_options(recomp_test PRIVATE "-Wl,--export-all-symbols")
else()
  target_sources(recomp_test PRIVATE runtime/src/platform.cpp)
  set_target_properties(recomp_test PROPERTIES ENABLE_EXPORTS ON)
endif()
