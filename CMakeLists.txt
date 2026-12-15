# SwfX is a Nexgen Redux game with native code: the engine (the nexgen/ submodule), plus gameswf and the bridge
# that gives scripts the Swf namespace. Build with `python build.py`.
cmake_minimum_required(VERSION 3.21)
project(SwfX LANGUAGES C CXX)
if(NOT WIN32 OR XBOXOG)
  message(FATAL_ERROR "SwfX builds for Windows only so far")
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # as the engine has it
add_compile_options($<$<CONFIG:Release>:/Zi>)   # names in crash reports
add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
add_compile_definitions(NX_EXTENSION_STREAM=524288)   # every part of the engine has to agree on it
add_subdirectory(nexgen/engine engine)

set(_g ${CMAKE_CURRENT_SOURCE_DIR}/gameswf)
file(READ ${_g}/CMakeLists.txt _list)
string(REGEX MATCHALL "\n[ \t]+(base|gameswf)/[^ \t\r\n]+\\.cp?p?" _found "${_list}")
set(_sources)
foreach(_line IN LISTS _found)
  string(STRIP "${_line}" _file)
  if(NOT _file MATCHES "sdl|SDL|gameswf_embed|gameswf_parser\\.cpp|render_handler_ogl|ogl\\.cpp|demo\\.cpp|sound_handler")
    list(APPEND _sources ${_g}/${_file})
  endif()
endforeach()
foreach(_z adler32 compress crc32 deflate inffast inflate inftrees trees uncompr zutil)
  list(APPEND _sources third_party/zlib/${_z}.c)
endforeach()
file(GLOB _jpeg third_party/jpeg/*.c)

add_library(swfx_core STATIC ${_sources} ${_jpeg} native/swf_core.cpp native/swf_library.cpp player/net_win.cpp player/audio.cpp player/fonts_win.cpp)
set_target_properties(swfx_core PROPERTIES CXX_STANDARD 17)
target_include_directories(swfx_core PRIVATE ${_g} third_party/zlib third_party/jpeg third_party/minimp3 player native)
target_compile_definitions(swfx_core PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE NOMINMAX TU_CONFIG_LINK_TO_THREAD=0
  TU_USE_SDL=0 TU_CONFIG_LINK_TO_LIBPNG=0 TU_CONFIG_LINK_STATIC=1 USECSOURCE)
target_compile_options(swfx_core PRIVATE /w /EHsc /FIcompatibility_include.h)
target_link_libraries(swfx_core PUBLIC ws2_32 winmm gdi32 user32 dbghelp winhttp)

# The extension itself is compiled like the engine's own libraries, and linked where scripts are bound.
add_library(swfx_nexgen STATIC native/swf_nexgen.cpp)
set_target_properties(swfx_nexgen PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
nx_options(swfx_nexgen)
target_include_directories(swfx_nexgen PRIVATE native)
target_link_libraries(swfx_nexgen PRIVATE nx_screens swfx_core)
target_compile_definitions(nx_screens PRIVATE NX_EXTENSION=swfxBind)
target_link_libraries(nx_screens PRIVATE swfx_nexgen)
set_target_properties(showcase PROPERTIES OUTPUT_NAME swfx)
