FetchContent_Declare(zlib URL https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz
                     URL_HASH SHA256=02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584 SOURCE_SUBDIR none)
FetchContent_MakeAvailable(zlib)
file(GLOB zlib_sources ${zlib_SOURCE_DIR}/*.c)
add_library(zlib_static STATIC ${zlib_sources})
target_include_directories(zlib_static PUBLIC ${zlib_SOURCE_DIR})
target_compile_options(zlib_static PRIVATE -w -O2)
add_library(ZLIB::ZLIB ALIAS zlib_static)
set(ZLIB_INCLUDE_DIR ${zlib_SOURCE_DIR} CACHE PATH "" FORCE)
set(ZLIB_LIBRARY zlib_static CACHE STRING "" FORCE)
set(POSIX_REGEX_LIB NONE CACHE STRING "" FORCE)

function(windows_program target)
  set(src ${CMAKE_SOURCE_DIR}/runtime/src/windows)
  target_include_directories(${target} PRIVATE ${src})
  target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${src}/posix.h>")
  target_compile_definitions(${target} PRIVATE _FILE_OFFSET_BITS=64 _WIN32_WINNT=0x0A00 _POSIX_THREAD_SAFE_FUNCTIONS=200112L WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_options(${target} PRIVATE -static "-Wl,--stack,67108864" "-Wl,--wrap=open" "-Wl,--wrap=fopen" "-Wl,--wrap=rename"
                      "-Wl,--wrap=_ZNSt3__14__fs10filesystem8__renameERKNS1_4pathES4_PNS_10error_codeE"
                      "-Wl,--wrap=_ZNSt3__14__fs10filesystem8__removeERKNS1_4pathEPNS_10error_codeE"
                      "-Wl,--wrap=_ZNSt3__14__fs10filesystem12__remove_allERKNS1_4pathEPNS_10error_codeE"
                      "-Wl,--wrap=_ZNSt3__126__libcpp_condvar_timedwaitEPPvS1_P8timespec"
                      "-Wl,--wrap=_ZNSt3__111this_thread9sleep_forERKNS_6chrono8durationIxNS_5ratioILx1ELx1000000000EEEEE")
  target_link_libraries(${target} PRIVATE ${LLVM_MINGW}/${WINDOWS_ARCH}-w64-mingw32/lib/binmode.o avrt powrprof psapi winhttp ws2_32 ntdll winpthread)
endfunction()

function(superpaperflip_windows target)
  windows_program(${target})
  set(src ${CMAKE_SOURCE_DIR}/runtime/src/windows)
  set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME SuperPaperFlip)

  set(exports ${CMAKE_BINARY_DIR}/exports)
  file(GENERATE OUTPUT ${exports}.rsp CONTENT "$<JOIN:$<TARGET_OBJECTS:${target}>,\n>\n")
  add_custom_command(TARGET ${target} PRE_LINK COMMAND ${CMAKE_COMMAND} -DNM=${LLVM_MINGW}/bin/llvm-nm -DOBJECTS=${exports}.rsp -DOUT=${exports}.def
                     -P ${CMAKE_SOURCE_DIR}/cmake/windows_exports.cmake VERBATIM)

  set(icon "")
  find_program(MAGICK NAMES magick convert NO_CMAKE_FIND_ROOT_PATH)
  if(MAGICK)
    set(art ${CMAKE_SOURCE_DIR}/android/app/src/main/res/drawable-nodpi)
    add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/superpaperflip.ico
      COMMAND ${MAGICK} ${art}/ic_launcher_background.png ${art}/ic_launcher_foreground.png -composite -gravity center -crop 683x683+0+0 +repage
              ( +clone -alpha transparent -fill white -draw "roundrectangle 0,0 682,682 150,150" ) -compose DstIn -composite
              -resize 256x256 -strip -define icon:auto-resize=256,128,64,48,32,24,16 ${CMAKE_BINARY_DIR}/superpaperflip.ico
      DEPENDS ${art}/ic_launcher_background.png ${art}/ic_launcher_foreground.png VERBATIM)
    set(icon "1 ICON \"superpaperflip.ico\"\n")
  else()
    message(WARNING "no ImageMagick (magick or convert): the program gets no icon")
  endif()
  string(REGEX MATCH "([0-9]+)\\.([0-9]+)\\.([0-9]+)" numbers "${SUPERPAPERFLIP_VERSION}")
  if(NOT numbers)
    set(numbers "0.0.0")
  endif()
  string(REPLACE "." "," numbers "${numbers},0")
  file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/superpaperflip.rc @ONLY CONTENT
"${icon}1 24 \"${src}/superpaperflip.manifest\"
1 VERSIONINFO
FILEVERSION ${numbers}
PRODUCTVERSION ${numbers}
BEGIN
  BLOCK \"StringFileInfo\"
  BEGIN
    BLOCK \"040904b0\"
    BEGIN
      VALUE \"FileDescription\", \"SuperPaperFlip\"
      VALUE \"ProductName\", \"SuperPaperFlip\"
      VALUE \"ProductVersion\", \"${SUPERPAPERFLIP_VERSION}\"
      VALUE \"OriginalFilename\", \"SuperPaperFlip.exe\"
    END
  END
  BLOCK \"VarFileInfo\"
  BEGIN
    VALUE \"Translation\", 0x409, 1200
  END
END
")
  if(MAGICK)
    set_source_files_properties(${CMAKE_BINARY_DIR}/superpaperflip.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/superpaperflip.ico;${src}/superpaperflip.manifest")
  endif()
  target_sources(${target} PRIVATE ${CMAKE_BINARY_DIR}/superpaperflip.rc)

  target_link_options(${target} PRIVATE ${exports}.def "-Wl,--build-id")
endfunction()
