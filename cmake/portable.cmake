include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

FetchContent_Declare(sdl
    URL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-3.4.22
    URL_HASH SHA256=57f2e10625fcc9190e3393d1c28dc9162e86c72414c50fff679d3e3c3519c349)
FetchContent_Declare(freetype
    URL https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-14-1
    URL_HASH SHA256=44bd69d1f0750603410cfd4f26f1c5523c5a3a087a2dfa8639b757dc7c6677be)
FetchContent_Declare(harfbuzz
    URL https://codeload.github.com/harfbuzz/harfbuzz/tar.gz/refs/tags/15.2.0
    URL_HASH SHA256=4e0a74d85b38a5ade5e4556e00d07fbfb9fa6b0ef24816949d46518fea89e2df)
FetchContent_Declare(ttf
    URL https://codeload.github.com/libsdl-org/SDL_ttf/tar.gz/refs/tags/release-3.2.2
    URL_HASH SHA256=ff6b81d3dc39d843cc3ead6dedd68043a79513d266792ea89445547ef4e9b073
    SOURCE_SUBDIR no-auto-configure)

set(BUILD_SHARED_LIBS OFF)
set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_SYSTEM_ICONV OFF)
set(SDL_TEST_LIBRARY OFF)
set(SDL_INSTALL OFF)
set(SDL_HIDAPI_LIBUSB OFF)
set(SKIP_INSTALL_ALL ON)
set(SKIP_INSTALL_LIBRARIES ON)
foreach(dep ZLIB PNG BZIP2 BROTLI HARFBUZZ)
    set(FT_DISABLE_${dep} ON CACHE BOOL "" FORCE)
endforeach()
foreach(dep GLIB GRAPHITE2 ICU CAIRO GOBJECT)
    set(HB_HAVE_${dep} OFF CACHE BOOL "" FORCE)
endforeach()
foreach(component SUBSET UTILS RASTER VECTOR GPU)
    set(HB_BUILD_${component} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_MakeAvailable(sdl freetype harfbuzz ttf)

# Usa solo i target appena compilati, senza cercare pacchetti di sistema
# o i submodule vendored di SDL_ttf.
add_library(gg_ttf STATIC
    ${ttf_SOURCE_DIR}/src/SDL_hashtable.c
    ${ttf_SOURCE_DIR}/src/SDL_hashtable_ttf.c
    ${ttf_SOURCE_DIR}/src/SDL_gpu_textengine.c
    ${ttf_SOURCE_DIR}/src/SDL_renderer_textengine.c
    ${ttf_SOURCE_DIR}/src/SDL_surface_textengine.c
    ${ttf_SOURCE_DIR}/src/SDL_ttf.c)
target_compile_definitions(gg_ttf PRIVATE BUILD_SDL TTF_USE_HARFBUZZ=1
    SDL_BUILD_MAJOR_VERSION=3 SDL_BUILD_MINOR_VERSION=2 SDL_BUILD_MICRO_VERSION=2)
target_include_directories(gg_ttf PUBLIC "${ttf_SOURCE_DIR}/include")
target_link_libraries(gg_ttf PRIVATE SDL3::SDL3-static harfbuzz freetype)
add_library(SDL3_ttf::SDL3_ttf ALIAS gg_ttf)
