# the console below the game (runtime/src/system), tried out without a game (not part of the app): --target system_test
add_executable(system_test EXCLUDE_FROM_ALL runtime/tools/system_test.cpp runtime/src/disc/folder.cpp runtime/src/system/boot.cpp runtime/src/system/settings.cpp
               runtime/src/recomp/program.cpp runtime/src/recomp/missed.cpp runtime/src/guest_memory.cpp runtime/src/crash_info.cpp)
target_include_directories(system_test PRIVATE runtime/include runtime/src)
if(WIN32)
  windows_program(system_test)
  target_sources(system_test PRIVATE runtime/src/platform_windows.cpp)
else()
  target_sources(system_test PRIVATE runtime/src/platform.cpp)
endif()
