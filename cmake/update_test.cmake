add_executable(update_test EXCLUDE_FROM_ALL runtime/tools/update_test.cpp runtime/src/desktop/update_install.cpp runtime/src/desktop/update_load.cpp runtime/src/desktop/web.cpp runtime/src/update.cpp
               runtime/src/sha256.cpp runtime/src/folders.cpp runtime/src/system/save_file.cpp runtime/src/crash_info.cpp
               $<IF:$<BOOL:${WIN32}>,runtime/src/platform_windows.cpp,runtime/src/platform.cpp>)
target_include_directories(update_test PRIVATE runtime/include runtime/src ${libarchive_SOURCE_DIR}/libarchive ${LLVM_INCLUDE_DIRS})
target_link_libraries(update_test PRIVATE archive_static ${SUPERPAPERFLIP_LLVM_LIBS} ZLIB::ZLIB ${CMAKE_DL_LIBS})
if(WIN32)
  windows_program(update_test)
  file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/update_test.rc CONTENT "1 24 \"${CMAKE_SOURCE_DIR}/runtime/src/windows/superpaperflip.manifest\"\n" @ONLY)
  target_sources(update_test PRIVATE ${CMAKE_BINARY_DIR}/update_test.rc)
endif()
