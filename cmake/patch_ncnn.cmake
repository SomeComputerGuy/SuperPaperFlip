include(${CMAKE_CURRENT_LIST_DIR}/patch_file.cmake)

# ncnn makes its shaders with the glslang of this project (vulkan_parts.cmake), not with a copy of its own
patch(CMakeLists.txt "    if(NCNN_SYSTEM_GLSLANG)\n        find_package(Threads)" "    if(NOT TARGET glslang)\n        find_package(Threads)")
