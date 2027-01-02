include(${CMAKE_CURRENT_LIST_DIR}/patch_file.cmake)

# ncnn makes its shaders with the glslang of this project (vulkan_parts.cmake), not with a copy of its own
patch(CMakeLists.txt "    if(NCNN_SYSTEM_GLSLANG)\n        find_package(Threads)" "    if(NOT TARGET glslang)\n        find_package(Threads)")

# Android: the driver may be one that the app brings, which only libadrenotools can load (runtime/src/redraw/enlarge.h)
patch(src/simplevk.cpp "static void* g_libvulkan = 0;\n#if defined __ANDROID__\n\nstruct" "static void* g_libvulkan = 0;\n#if defined __ANDROID__\nextern \"C\" { void* (*superpaperflip_vulkan)() = 0; }\n\nstruct")
patch(src/simplevk.cpp "\"libvulkan.so\";\n#endif\n\n    void* libvulkan = dlopen(libpath, RTLD_LOCAL | RTLD_NOW);" "\"libvulkan.so\";\n#endif\n\n    void* libvulkan = 0;\n#if defined __ANDROID__\n    if (superpaperflip_vulkan) libvulkan = superpaperflip_vulkan();\n#endif\n    if (!libvulkan) libvulkan = dlopen(libpath, RTLD_LOCAL | RTLD_NOW);")

patch(src/command.cpp "    //     NCNN_LOGE(\"record_pipeline %p\", pipeline);\n" "    if (!pipeline->pipeline()) return;\n")
patch(src/platform.h.in "#define NCNN_LOGE(...) do { \\\n    fprintf(stderr, ##__VA_ARGS__); fprintf(stderr, \"\\n\"); } while(0)" "extern \"C\" void superpaperflip_ncnn_log(const char* format, ...);\n#define NCNN_LOGE(...) superpaperflip_ncnn_log(__VA_ARGS__)")
