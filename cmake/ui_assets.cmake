# stb_image: reads the background of the options, which is a JPEG file
FetchContent_Declare(stb_image URL https://raw.githubusercontent.com/nothings/stb/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_image.h
                     URL_HASH SHA256=dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020 DOWNLOAD_NO_EXTRACT ON)
FetchContent_MakeAvailable(stb_image)
set(UI_RES ${CMAKE_SOURCE_DIR}/android/app/src/main/res)
set(UI_ASSET_FILES
  setup_background.png setup_box.9.png setup_btn_main.9.png setup_btn_normal.9.png setup_btn_pressed.9.png setup_btn_selected.9.png
  setup_btn_red.9.png setup_btn_red_pressed.9.png progress_track.png progress_fill.png progress_head.png setup_info.png setup_music.png
  scroll_track.png scroll_thumb.png setup_help.png menu_background.jpg)
list(TRANSFORM UI_ASSET_FILES PREPEND ${UI_RES}/drawable-nodpi/)
file(GLOB UI_TEXT_FILES CONFIGURE_DEPENDS ${UI_RES}/values*/strings.xml ${CMAKE_SOURCE_DIR}/runtime/src/ui/res/values*/desktop.xml)
set(UI_ASSETS_C "__asm__(\n#if defined(__APPLE__)\n\".const_data\\n\"\n#elif defined(_WIN32)\n\".section .rdata,\\\"dr\\\"\\n\"\n#else\n\".section .rodata\\n\"\n#endif\n")
set(UI_ASSETS_NAMES "")
set(UI_ASSETS_TABLE "")
set(n 0)
foreach(f ${UI_ASSET_FILES} ${UI_TEXT_FILES})
  get_filename_component(name ${f} NAME)
  if(name MATCHES "\\.xml$")
    get_filename_component(folder ${f} DIRECTORY)
    get_filename_component(folder ${folder} NAME)
    set(name ${folder}/${name})
  endif()
  string(APPEND UI_ASSETS_C "\".balign 16\\n\" LABEL(ui_asset_${n}) \".incbin \\\"${f}\\\"\\n\" LABEL(ui_asset_${n}_end)\n")
  string(APPEND UI_ASSETS_NAMES "extern const char ui_asset_${n}[], ui_asset_${n}_end[];\n")
  string(APPEND UI_ASSETS_TABLE "    {\"${name}\", ui_asset_${n}, ui_asset_${n}_end},\n")
  math(EXPR n "${n} + 1")
endforeach()
string(APPEND UI_ASSETS_C "\".text\\n\");\n")
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/ui_assets.c @ONLY CONTENT
"#define TEXT_OF(x) #x
#define NAME_OF(x) TEXT_OF(x)
#define LABEL(n) \".globl \" NAME_OF(__USER_LABEL_PREFIX__) #n \"\\n\" NAME_OF(__USER_LABEL_PREFIX__) #n \":\\n\"
${UI_ASSETS_C}${UI_ASSETS_NAMES}
struct UiAsset { const char *name, *data, *end; };
const struct UiAsset ui_assets[] = {
${UI_ASSETS_TABLE}    {0, 0, 0},
};
")
set_source_files_properties(${CMAKE_BINARY_DIR}/ui_assets.c PROPERTIES OBJECT_DEPENDS "${UI_ASSET_FILES};${UI_TEXT_FILES}")
file(GLOB UI_SOURCES CONFIGURE_DEPENDS runtime/src/ui/*.cpp)
target_sources(superpaperflip PRIVATE ${UI_SOURCES} ${CMAKE_BINARY_DIR}/ui_assets.c)
target_include_directories(superpaperflip PRIVATE ${stb_truetype_SOURCE_DIR} ${stb_image_SOURCE_DIR})
