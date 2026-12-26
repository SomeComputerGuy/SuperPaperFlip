# plays recordings of the graphics commands through the renderer, without the game (not part of the app): --target gx_replay
add_executable(gx_replay EXCLUDE_FROM_ALL runtime/tools/gx_replay.cpp runtime/tools/device_report.cpp runtime/tools/fifo_recording.cpp ${GX_SOURCES} ${VK_SOURCES} ${volk_SOURCE_DIR}/volk.c ${SPV_INCS}
               runtime/src/core.cpp runtime/src/platform.cpp runtime/src/crash_info.cpp runtime/src/frame_log.cpp runtime/src/disc/crypto.cpp)
get_target_property(app_includes superpaperflip INCLUDE_DIRECTORIES)
get_target_property(app_definitions superpaperflip COMPILE_DEFINITIONS)
target_include_directories(gx_replay PRIVATE ${app_includes})
target_compile_definitions(gx_replay PRIVATE ${app_definitions})
target_compile_options(gx_replay PRIVATE -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-private-field -Wno-nullability-completeness -ffp-contract=off)
target_link_libraries(gx_replay PRIVATE glslang glslang-default-resource-limits SPIRV SPIRV-Tools-opt SPIRV-Tools-static ${CMAKE_DL_LIBS})
if(ANDROID)  # one file for /data/local/tmp, started from `adb shell`
  target_link_libraries(gx_replay PRIVATE ${ADRENOTOOLS} android nativewindow log z)
  target_link_options(gx_replay PRIVATE "-Wl,-z,max-page-size=16384")
else()
  target_sources(gx_replay PRIVATE runtime/src/desktop/refresh_clock.cpp)
  target_link_libraries(gx_replay PRIVATE ZLIB::ZLIB)
endif()
