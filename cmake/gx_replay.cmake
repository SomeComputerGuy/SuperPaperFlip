# plays recordings of the graphics commands through the renderer, without the game (not part of the app): --target gx_replay
add_executable(gx_replay EXCLUDE_FROM_ALL runtime/tools/gx_replay.cpp runtime/tools/device_report.cpp)
# the renderer's pictures, tried out with small streams of its own (not part of the app): --target gx_picture_test
add_executable(gx_picture_test EXCLUDE_FROM_ALL runtime/tools/gx_picture_test.cpp)
get_target_property(app_includes superpaperflip INCLUDE_DIRECTORIES)
get_target_property(app_definitions superpaperflip COMPILE_DEFINITIONS)
foreach(tool gx_replay gx_picture_test)
  target_sources(${tool} PRIVATE runtime/tools/fifo_recording.cpp ${GX_SOURCES} ${VK_SOURCES} ${volk_SOURCE_DIR}/volk.c ${SPV_INCS}
                 runtime/src/core.cpp runtime/src/platform.cpp runtime/src/crash_info.cpp runtime/src/frame_log.cpp runtime/src/disc/crypto.cpp ${REDRAWN_SOURCES})
  target_include_directories(${tool} PRIVATE ${app_includes})
  target_compile_definitions(${tool} PRIVATE ${app_definitions})
  target_compile_options(${tool} PRIVATE -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-private-field -Wno-nullability-completeness -ffp-contract=off)
  target_link_libraries(${tool} PRIVATE glslang glslang-default-resource-limits SPIRV SPIRV-Tools-opt SPIRV-Tools-static zstd_all redraw_parts ${CMAKE_DL_LIBS})
  if(ANDROID)  # one file for /data/local/tmp, started from `adb shell`
    target_link_libraries(${tool} PRIVATE ${ADRENOTOOLS} android nativewindow log z)
    target_link_options(${tool} PRIVATE "-Wl,-z,max-page-size=16384")
  else()
    target_sources(${tool} PRIVATE runtime/src/desktop/refresh_clock.cpp)
    target_link_libraries(${tool} PRIVATE ZLIB::ZLIB)
  endif()
endforeach()

# headless (headless.cmake) with the app's graphics thread and renderer (not part of the app): --target live
if(TARGET headless)
  get_target_property(sources headless SOURCES)
  add_executable(live EXCLUDE_FROM_ALL ${sources} runtime/src/live.cpp runtime/src/states.cpp runtime/src/best_settings.cpp runtime/src/slow_play.cpp runtime/src/core.cpp runtime/src/frame_log.cpp ${REDRAWN_SOURCES} ${VK_SOURCES} ${volk_SOURCE_DIR}/volk.c ${SPV_INCS})
  foreach(property INCLUDE_DIRECTORIES COMPILE_DEFINITIONS LINK_LIBRARIES)
    foreach(from gx_replay headless)
      get_target_property(values ${from} ${property})
      if(values)  # not every target has all of them
        set_property(TARGET live APPEND PROPERTY ${property} ${values})
      endif()
    endforeach()
  endforeach()
  target_compile_definitions(live PRIVATE HEADLESS_DRAWS)
  target_compile_options(live PRIVATE -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-private-field -Wno-nullability-completeness -ffp-contract=off)
  target_sources(live PRIVATE runtime/src/desktop/refresh_clock.cpp)
  target_link_options(live PRIVATE "-Wl,--dynamic-list=${CMAKE_SOURCE_DIR}/cmake/desktop_exports.txt" "-Wl,--exclude-libs,ALL")  # as the app: a driver may bring its own LLVM
endif()
