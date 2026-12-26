include(${CMAKE_CURRENT_LIST_DIR}/patch_file.cmake)

set(NS lib/linkernsbypass/android_linker_ns.cpp)
patch(${NS} "bool linkernsbypass_load_status() {\n    return lib_loaded" "static void resolve_linker_symbols();\n\nbool linkernsbypass_load_status() {\n    static bool once{(resolve_linker_symbols(), true)};\n    return once && lib_loaded")
patch(${NS} "__attribute__((constructor)) static void resolve_linker_symbols() {" "static void resolve_linker_symbols() {")
patch(${NS} "    mprotect(align_ptr(reinterpret_cast<void *>(&loader_dlopen)), getpagesize(), PROT_WRITE | PROT_READ | PROT_EXEC)"
            "    if (mprotect(align_ptr(reinterpret_cast<void *>(loader_dlopen)), getpagesize(), PROT_WRITE | PROT_READ | PROT_EXEC) != 0)\n        return")
patch(src/hook/hook_impl.cpp "void init_hook_param(const void *param) {\n    hook_params" "void init_hook_param(const void *param) {\n    linkernsbypass_load_status();\n    hook_params")
