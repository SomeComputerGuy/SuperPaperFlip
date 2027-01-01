set(RECOMP_VERSION_FILES runtime/src/guest_map.h runtime/src/recomp/codegen.cpp
    runtime/src/recomp/codegen.h runtime/src/recomp/decode.cpp runtime/src/recomp/decode.h runtime/src/recomp/emit.cpp
    runtime/src/recomp/emit.h runtime/src/recomp/finder.cpp runtime/src/recomp/locals.cpp runtime/src/recomp/locals.h runtime/src/recomp/ops.c runtime/src/recomp/ops_memory.h
    runtime/src/recomp/program.cpp runtime/src/recomp/program.h runtime/src/recomp/wii_program.cpp runtime/src/recomp/wii_program.h
    runtime/include/ppc.h runtime/include/ppc_nan.h runtime/include/recomp_table.h
    runtime/src/recomp/target.h)
# what else makes the code be prepared again: a release's code mark covers it too
set(RECOMP_MARK_FILES ${RECOMP_VERSION_FILES} runtime/src/recomp/known_functions.inc runtime/src/recomp/compile.cpp
    runtime/src/recomp/loader.cpp runtime/src/recomp/missed.cpp runtime/src/system/natives.cpp runtime/src/system/mods.cpp runtime/src/system/rate.cpp runtime/src/system/rate_places.inc
    runtime/src/system/maps/eu0.map runtime/src/system/maps/jp0.map runtime/src/system/maps/jp1.map runtime/src/system/maps/kr0.map
    runtime/src/system/maps/us0.map runtime/src/system/maps/us1.map runtime/src/system/maps/us2.map)
set(RECOMP_CODEGEN_FILES runtime/src/recomp/codegen.cpp runtime/src/recomp/codegen.h runtime/src/recomp/locals.cpp
    runtime/src/recomp/locals.h runtime/src/recomp/target.h runtime/include/ppc.h runtime/include/ppc_nan.h)
if(SUPERPAPERFLIP_RECOMP_TARGET STREQUAL "x86_64")
  set(RECOMP_LLVM_TARGET x86codegen x86desc x86info)
  set(RECOMP_TARGET_DEFINE SUPERPAPERFLIP_TARGET_X86_64=1)
  set(RECOMP_OPS_FLAGS --target=x86_64-linux-android30 -march=x86-64-v2)
else()
  set(RECOMP_LLVM_TARGET aarch64codegen aarch64desc aarch64info)
  set(RECOMP_TARGET_DEFINE)
  set(RECOMP_OPS_FLAGS --target=aarch64-linux-android30)
endif()
list(APPEND RECOMP_OPS_FLAGS -O2 -ffp-contract=off -fno-strict-aliasing -fwrapv)
list(JOIN RECOMP_OPS_FLAGS " " ops_flags)
set(RECOMP_VERSION_EXTRA "LLVM ${LLVM_PACKAGE_VERSION} clang ${CMAKE_C_COMPILER_VERSION} ops ${ops_flags}")
