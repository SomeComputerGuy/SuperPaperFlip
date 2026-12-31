# the disc reader and the program loader, tried out with files the test makes itself (not part of the app)
add_executable(loader_test EXCLUDE_FROM_ALL runtime/tools/loader_test.cpp runtime/src/recomp/program.cpp runtime/src/recomp/finder.cpp runtime/src/recomp/missed.cpp runtime/src/recomp/decode.cpp
               runtime/src/recomp/wii_program.cpp runtime/src/disc/partition.cpp runtime/src/disc/image.cpp runtime/src/disc/folder.cpp runtime/src/disc/game_source.cpp runtime/src/disc/crypto.cpp
               runtime/src/android/unpack.cpp runtime/src/sha256.cpp)
target_include_directories(loader_test PRIVATE runtime/include runtime/src)
reads_discs(loader_test)
if(WIN32)
  windows_program(loader_test)
  target_sources(loader_test PRIVATE runtime/src/platform_windows.cpp runtime/src/crash_info.cpp)
endif()
