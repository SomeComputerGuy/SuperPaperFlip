# the reader of the graphics commands, tried out with small streams of its own (not part of the app): --target gx_test
add_executable(gx_test EXCLUDE_FROM_ALL runtime/tools/gx_test.cpp runtime/tools/gx_frame_test.cpp runtime/tools/gx_texture_test.cpp runtime/tools/gx_layer_test.cpp runtime/tools/fifo_recording.cpp ${GX_SOURCES})
target_include_directories(gx_test PRIVATE runtime/src)
target_compile_options(gx_test PRIVATE -Wall -Wextra)
find_package(Threads REQUIRED)
target_link_libraries(gx_test PRIVATE Threads::Threads)
if(WIN32)
  target_link_options(gx_test PRIVATE -static)
endif()
