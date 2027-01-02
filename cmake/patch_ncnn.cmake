include(${CMAKE_CURRENT_LIST_DIR}/patch_file.cmake)

# ncnn makes its shaders with the glslang of this project (vulkan_parts.cmake), not with a copy of its own
patch(CMakeLists.txt "    if(NCNN_SYSTEM_GLSLANG)\n        find_package(Threads)" "    if(NOT TARGET glslang)\n        find_package(Threads)")

# Android: the driver may be one that the app brings, which only libadrenotools can load (runtime/src/redraw/enlarge.h)
patch(src/simplevk.cpp "static void* g_libvulkan = 0;\n#if defined __ANDROID__\n\nstruct" "static void* g_libvulkan = 0;\n#if defined __ANDROID__\nextern \"C\" { void* (*superpaperflip_vulkan)() = 0; }\n\nstruct")
patch(src/simplevk.cpp "\"libvulkan.so\";\n#endif\n\n    void* libvulkan = dlopen(libpath, RTLD_LOCAL | RTLD_NOW);" "\"libvulkan.so\";\n#endif\n\n    void* libvulkan = 0;\n#if defined __ANDROID__\n    if (superpaperflip_vulkan) libvulkan = superpaperflip_vulkan();\n#endif\n    if (!libvulkan) libvulkan = dlopen(libpath, RTLD_LOCAL | RTLD_NOW);")

patch(src/command.cpp "    //     NCNN_LOGE(\"record_pipeline %p\", pipeline);\n" "    if (!pipeline->pipeline()) return;\n")
patch(src/platform.h.in "#define NCNN_LOGE(...) do { \\\n    fprintf(stderr, ##__VA_ARGS__); fprintf(stderr, \"\\n\"); } while(0)" "extern \"C\" void superpaperflip_ncnn_log(const char* format, ...);\n#define NCNN_LOGE(...) superpaperflip_ncnn_log(__VA_ARGS__)")

patch(src/gpu.cpp "size candidates\n    std::vector<VkCooperativeMatrixPropertiesKHR> mnk_properties;" "size candidates\n    uint32_t usual_size = d->querySubgroupProperties.subgroupSize;\n    const VkPhysicalDeviceSubgroupSizeControlPropertiesEXT& sizes = d->querySubgroupSizeControlProperties;\n    const bool pinned = d->physicalDeviceProperties.vendorID == 0x1010 && usual_size > 64 && support_subgroup_size_control() && (sizes.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) && sizes.minSubgroupSize <= 64 && sizes.maxSubgroupSize >= 64;\n    if (pinned) usual_size = 64;\n    std::vector<VkCooperativeMatrixPropertiesKHR> mnk_properties;")
patch(src/gpu.cpp "&& cmp.CType == acctype && cmp.ResultType == acctype\n                    && cmp.MGranularity" "&& cmp.CType == acctype && cmp.ResultType == acctype\n                    && (!pinned || d->queryCooperativeMatrixSubProperties2EXTSubgroupSizes[i] == 64)\n                    && cmp.MGranularity")
patch(src/gpu.cpp "                mnk_properties.push_back(cmp);\n                mnk_subgroup_sizes.push_back(d->querySubgroupProperties.subgroupSize);" "                mnk_properties.push_back(cmp);\n                mnk_subgroup_sizes.push_back(usual_size);")
