add_executable(menu_test EXCLUDE_FROM_ALL runtime/tools/menu_test.cpp runtime/tools/menu_controls_test.cpp runtime/tools/frame_test.cpp runtime/tools/browse_test.cpp runtime/tools/errands_test.cpp runtime/tools/texts_test.cpp runtime/src/ui/texts.cpp runtime/src/desktop/errands.cpp runtime/src/desktop/frame.cpp runtime/src/desktop/pad_map.cpp runtime/src/desktop/controls.cpp
               runtime/src/desktop/button_names.cpp runtime/src/desktop/teach.cpp runtime/src/desktop/browse.cpp runtime/src/desktop/network_drives.cpp runtime/src/disc/files.cpp runtime/src/folders.cpp runtime/src/system/save_file.cpp runtime/src/input/controls.cpp)
target_include_directories(menu_test PRIVATE runtime/include runtime/src ${vma_SOURCE_DIR}/include ${volk_SOURCE_DIR} ${vulkan_headers_SOURCE_DIR}/include)
target_compile_definitions(menu_test PRIVATE VK_NO_PROTOTYPES TEXTS_OF_ANDROID="${CMAKE_SOURCE_DIR}/android/app/src/main/res/" TEXTS_OF_COMPUTERS="${CMAKE_SOURCE_DIR}/runtime/src/ui/res/")
target_link_libraries(menu_test PRIVATE SDL3::SDL3)
if(WIN32)
  windows_program(menu_test)
  target_sources(menu_test PRIVATE runtime/src/platform_windows.cpp runtime/src/crash_info.cpp)
endif()
