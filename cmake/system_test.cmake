# the console below the game (runtime/src/system), tried out without a game (not part of the app): --target system_test
add_executable(system_test EXCLUDE_FROM_ALL runtime/tools/system_test.cpp runtime/tools/system_input_test.cpp runtime/tools/system_save_test.cpp runtime/tools/crash_redact_test.cpp runtime/tools/untrusted_test.cpp runtime/tools/system_sound_test.cpp runtime/tools/system_mods_test.cpp runtime/tools/hud_test.cpp runtime/tools/hud_map_test.cpp runtime/tools/hud_page_test.cpp runtime/tools/hud_rooms_test.cpp runtime/tools/hud_chapter_test.cpp runtime/tools/hud_level_map_test.cpp runtime/src/audio_queue.cpp runtime/src/audio_rate.cpp runtime/src/setup_songs.cpp runtime/third_party/paper-cut/brstm_pc.c ${SYSTEM_SOURCES} ${HUD_SOURCES} ${GX_SOURCES} ${ART_SOURCES} runtime/src/disc/partition.cpp runtime/src/disc/folder.cpp runtime/src/disc/crypto.cpp runtime/src/sha256.cpp runtime/src/hardware.cpp runtime/src/recomp/program.cpp runtime/src/recomp/wii_program.cpp
               runtime/src/recomp/missed.cpp runtime/src/recomp/decode.cpp runtime/src/espresso_fp.c runtime/src/guest_memory.cpp runtime/src/crash_info.cpp)
target_include_directories(system_test PRIVATE runtime/include runtime/src)
target_compile_definitions(system_test PRIVATE SUPERPAPERFLIP_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}")  # the app's texts
target_compile_options(system_test PRIVATE -ffp-contract=off)
runs_interpreter(system_test)
target_link_libraries(system_test PRIVATE zstd_all)
if(WIN32)
  windows_program(system_test)
  target_sources(system_test PRIVATE runtime/src/platform_windows.cpp)
else()
  target_sources(system_test PRIVATE runtime/src/platform.cpp)
endif()
