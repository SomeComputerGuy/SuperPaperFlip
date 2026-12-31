add_executable(menu_test EXCLUDE_FROM_ALL runtime/tools/menu_test.cpp runtime/src/desktop/pad_map.cpp)
target_include_directories(menu_test PRIVATE runtime/src)
target_link_libraries(menu_test PRIVATE SDL3::Headers)
