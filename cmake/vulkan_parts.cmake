include(FetchContent)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
# GLSL -> SPIR-V for the shaders of ncnn (redraw.cmake)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glslang URL https://github.com/KhronosGroup/glslang/archive/refs/tags/16.7.0.tar.gz
                     URL_HASH SHA256=68b6beb0d4575fdac61b0530a46a427993543124f751fd08954048b4bf6ec04e)
# Vulkan Memory Allocator (header only; its CMake project isn't needed)
FetchContent_Declare(vma URL https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/archive/refs/tags/v3.5.0.tar.gz
                     URL_HASH SHA256=c5f3db848fca9cb9726b41f256cc3007773321fa92a86d1e0902e66474e8a9e3 SOURCE_SUBDIR none)
# volk: Vulkan entry points loaded at run time, from the system's libvulkan or (libadrenotools)
# one that loads a GPU driver the user installed; same version as the Vulkan headers in desktop.cmake
FetchContent_Declare(volk URL https://github.com/zeux/volk/archive/refs/tags/vulkan-sdk-1.4.370.0.tar.gz
                     URL_HASH SHA256=95a1baa6c87a59da748f16a8aa96e44e6b2a5ae37d5e4969d6a00f39a0024292 SOURCE_SUBDIR none)
# SPIRV-Tools: makes a shader for one state of the graphics chip out of the common one (gx_pipelines.cpp)
FetchContent_Declare(spirv_headers URL https://github.com/KhronosGroup/SPIRV-Headers/archive/fb1379425b16e58dcbdda7be0f8604a7f5cdce78.tar.gz
                     URL_HASH SHA256=392a1bdee677e72186fa1bebca50231bc66a3c266ea3288a8aec5f2ff61e0074 SOURCE_SUBDIR none)
FetchContent_Declare(spirv_tools URL https://github.com/KhronosGroup/SPIRV-Tools/archive/bae21b0eccf2959ae63addd37723403a30eb1070.tar.gz
                     URL_HASH SHA256=a8dc95612d2d8f75b3b5a71030043f3bfb72e5038c446d6ca49a997b50482521)
FetchContent_MakeAvailable(spirv_headers)
set(SPIRV-Headers_SOURCE_DIR ${spirv_headers_SOURCE_DIR})
set(SKIP_SPIRV_TOOLS_INSTALL ON CACHE BOOL "" FORCE)
set(SPIRV_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
set(SPIRV_WERROR OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(spirv_tools)
