cmake_minimum_required(VERSION 3.18)
project(imagetunnel LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(IT_BUILD_TESTS "Build unit tests" ON)
# GL backend: AUTO picks DESKTOP on Windows and GLES on Linux/Pi (or pass -DIT_GL_BACKEND=DESKTOP
# on Linux desktops / RTX Spark for OpenGL 4.3+ core, roughness/PBR, HDR, 120Hz/VRR, GpuTimer).
set(IT_GL_BACKEND "AUTO" CACHE STRING "OpenGL backend: AUTO | DESKTOP | GLES")
set_property(CACHE IT_GL_BACKEND PROPERTY STRINGS AUTO DESKTOP GLES)

# Three target tiers share this code:
#   Raspberry Pi 5           : Linux + OpenGL ES 3.1, KMS/DRM kiosk, libcurl   (deploy/install.sh)
#   RTX Spark / Linux GPU    : Linux + Desktop OpenGL 4.3+ via glad, FFmpeg    (-DIT_GL_BACKEND=DESKTOP)
#   Windows (x64 / ARM64)    : Desktop OpenGL 4.3+ via glad, WinHTTP, .scr, static FFmpeg
if(WIN32)
  set(IT_WINDOWS ON)
  enable_language(RC)
endif()

if(IT_GL_BACKEND STREQUAL "AUTO")
  if(IT_WINDOWS)
    set(IT_USE_DESKTOP_GL ON)
  else()
    set(IT_USE_DESKTOP_GL OFF)
  endif()
elseif(IT_GL_BACKEND STREQUAL "DESKTOP")
  set(IT_USE_DESKTOP_GL ON)
elseif(IT_GL_BACKEND STREQUAL "GLES")
  set(IT_USE_DESKTOP_GL OFF)
else()
  message(FATAL_ERROR "Invalid IT_GL_BACKEND='${IT_GL_BACKEND}' (expected AUTO, DESKTOP, or GLES)")
endif()
message(STATUS "OpenGL backend: ${IT_GL_BACKEND} -> Desktop GL=${IT_USE_DESKTOP_GL}")

find_package(Threads REQUIRED)
include(FetchContent)
set(FETCHCONTENT_QUIET ON)
if(POLICY CMP0169)
  cmake_policy(SET CMP0169 OLD)  # allow FetchContent_Populate for non-CMake deps on newer CMake
endif()

# ---------------------------------------------------------------------------
# Platform libraries -> it_platform (INTERFACE target everything links against)
# ---------------------------------------------------------------------------
add_library(it_platform INTERFACE)
if(IT_WINDOWS)
  # Static SDL2 + libwebp from MSYS2 so ImageTunnel.scr is a single self-contained file.
  find_package(SDL2 REQUIRED CONFIG)
  find_library(WEBP_STATIC NAMES libwebp.a REQUIRED)
  find_library(SHARPYUV_STATIC NAMES libsharpyuv.a REQUIRED)
  find_path(WEBP_INCLUDE webp/decode.h REQUIRED)
  add_library(glad STATIC third_party/glad/src/gl.c)
  target_include_directories(glad PUBLIC third_party/glad/include)
  target_compile_definitions(it_platform INTERFACE IT_DESKTOP_GL IT_WINDOWS UNICODE _UNICODE NOMINMAX)
  target_include_directories(it_platform INTERFACE ${WEBP_INCLUDE})
  target_link_libraries(it_platform INTERFACE
    glad SDL2::SDL2-static ${WEBP_STATIC} ${SHARPYUV_STATIC} winhttp ws2_32 opengl32 dwmapi ole32 uuid shell32
    Threads::Threads)
  set(IMGUI_GL_DEFS "")
  # Fully static executables. -static-libgcc/-static-libstdc++ are GCC-only; clang needs just -static.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(IT_STATIC_LINK -static -static-libgcc -static-libstdc++)
  else()
    set(IT_STATIC_LINK -static)
  endif()

  # Video-folder image source: a static, decode-only LGPL FFmpeg built by
  # tools/windows/build-ffmpeg.sh. Without it the build still works, just without that source.
  option(IT_VIDEO "Video-folder image source (needs IT_FFMPEG_DIR on Windows or libav* on Linux)" ON)
  set(IT_FFMPEG_DIR "H:/imagetunnel-deps/ffmpeg" CACHE PATH "Prefix of the static FFmpeg build")
  if(IT_VIDEO)
    set(_ff "")
    foreach(lib avformat avcodec swscale avutil)
      find_library(FF_${lib} NAMES lib${lib}.a PATHS ${IT_FFMPEG_DIR}/lib NO_DEFAULT_PATH)
      list(APPEND _ff ${FF_${lib}})
    endforeach()
    find_library(DAV1D_STATIC NAMES libdav1d.a)
    find_library(ZLIB_STATIC NAMES libz.a)
    if(FF_avformat AND FF_avcodec AND FF_swscale AND FF_avutil AND DAV1D_STATIC AND ZLIB_STATIC)
      target_include_directories(it_platform INTERFACE ${IT_FFMPEG_DIR}/include)
      target_compile_definitions(it_platform INTERFACE IT_VIDEO)
      target_link_libraries(it_platform INTERFACE ${_ff} ${DAV1D_STATIC} ${ZLIB_STATIC} bcrypt user32)
      # GCC needs libatomic; clang (CLANGARM64) has the atomics in its own runtime and ships no libatomic.
      find_library(ATOMIC_LIB NAMES atomic libatomic.a)
      if(ATOMIC_LIB)
        target_link_libraries(it_platform INTERFACE ${ATOMIC_LIB})
      endif()
      message(STATUS "Video folder source: ON (FFmpeg in ${IT_FFMPEG_DIR})")
    else()
      set(IT_VIDEO OFF)
      message(STATUS "Video folder source: OFF (no static FFmpeg in ${IT_FFMPEG_DIR}; run tools/windows/build-ffmpeg.sh)")
    endif()
  endif()
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
  pkg_check_modules(WEBP REQUIRED IMPORTED_TARGET libwebp)
  find_package(CURL REQUIRED)
  if(IT_USE_DESKTOP_GL)
    find_package(OpenGL REQUIRED COMPONENTS OpenGL)
    add_library(glad STATIC third_party/glad/src/gl.c)
    target_include_directories(glad PUBLIC third_party/glad/include)
    target_compile_definitions(it_platform INTERFACE IT_DESKTOP_GL)
    target_link_libraries(it_platform INTERFACE
      glad OpenGL::GL ${CMAKE_DL_LIBS} PkgConfig::SDL2 PkgConfig::WEBP CURL::libcurl Threads::Threads)
    set(IMGUI_GL_DEFS "")
  else()
    pkg_check_modules(GLES REQUIRED IMPORTED_TARGET glesv2)
    target_link_libraries(it_platform INTERFACE
      PkgConfig::SDL2 PkgConfig::GLES PkgConfig::WEBP CURL::libcurl Threads::Threads)
    set(IMGUI_GL_DEFS IMGUI_IMPL_OPENGL_ES3)
  endif()

  # Video-folder image source on Linux (RTX Spark / Pi 5): auto-enabled when libav* dev packages exist.
  option(IT_VIDEO "Video-folder image source (needs IT_FFMPEG_DIR on Windows or libav* on Linux)" ON)
  if(IT_VIDEO)
    pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET libavformat libavcodec libswscale libavutil)
    if(FFMPEG_FOUND)
      target_compile_definitions(it_platform INTERFACE IT_VIDEO)
      target_link_libraries(it_platform INTERFACE PkgConfig::FFMPEG)
      message(STATUS "Video folder source: ON (system FFmpeg via pkg-config)")
    else()
      set(IT_VIDEO OFF)
      message(STATUS "Video folder source: OFF (install libavformat-dev libavcodec-dev libswscale-dev libavutil-dev to enable)")
    endif()
  endif()
endif()

# Jolt Physics (floating mode's optional rigid-body collisions). Portable x86 build: SSE4.2 only,
# no AVX/AVX2/FMA, so the .scr runs on any x64 CPU; on ARM64 (Pi, Windows on ARM) these switches
# are ignored and Jolt uses NEON.
foreach(opt TARGET_UNIT_TESTS TARGET_HELLO_WORLD TARGET_PERFORMANCE_TEST TARGET_SAMPLES TARGET_VIEWER
            USE_AVX USE_AVX2 USE_AVX512 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD INTERPROCEDURAL_OPTIMIZATION
            DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE GENERATE_DEBUG_SYMBOLS
            OVERRIDE_CXX_FLAGS ENABLE_ALL_WARNINGS)
  set(${opt} OFF CACHE BOOL "" FORCE)
endforeach()
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)  # our code (nlohmann/json) uses exceptions and RTTI
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
FetchContent_Declare(JoltPhysics GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git GIT_TAG v5.2.0
                     GIT_SHALLOW TRUE SOURCE_SUBDIR Build)
FetchContent_MakeAvailable(JoltPhysics)
# Jolt v5.2's Core.h uses std::is_trivial without including <type_traits>. GCC and older libc++
# pull it in through other headers; newer libc++ (clang 23, CLANGARM64) does not. Add the include.
set(_jolt_core "${joltphysics_SOURCE_DIR}/Jolt/Core/Core.h")
file(READ "${_jolt_core}" _jolt_core_src)
if(NOT _jolt_core_src MATCHES "#include <type_traits>")
  string(REPLACE "#include <cstdint>\n" "#include <cstdint>\n#include <type_traits>\n" _jolt_core_src "${_jolt_core_src}")
  file(WRITE "${_jolt_core}" "${_jolt_core_src}")
endif()

find_package(nlohmann_json 3.9 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

find_package(glm QUIET)
if(NOT TARGET glm::glm)
  FetchContent_Declare(glm GIT_REPOSITORY https://github.com/g-truc/glm.git GIT_TAG 1.0.1 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(glm)
endif()

# Header/source-only libraries without CMake support are fetched and wired up by hand.
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.5 GIT_SHALLOW TRUE)
FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git GIT_TAG master GIT_SHALLOW TRUE)
FetchContent_GetProperties(imgui)
if(NOT imgui_POPULATED)
  FetchContent_Populate(imgui)
endif()
FetchContent_GetProperties(stb)
if(NOT stb_POPULATED)
  FetchContent_Populate(stb)
endif()

add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends ${imgui_SOURCE_DIR}/misc/cpp)
if(IMGUI_GL_DEFS)
  target_compile_definitions(imgui PUBLIC ${IMGUI_GL_DEFS})
endif()
target_link_libraries(imgui PUBLIC it_platform)

add_library(stb INTERFACE)
target_include_directories(stb SYSTEM INTERFACE ${stb_SOURCE_DIR})

# ---------------------------------------------------------------------------
# Core library (everything except main) so tests can link against it
# ---------------------------------------------------------------------------
add_library(itcore STATIC
  src/config/Config.cpp
  src/assets/ImageSource.cpp
  src/assets/HttpClient.cpp
  src/assets/Decoder.cpp
  src/assets/AsyncLoader.cpp
  src/assets/TextureStreamer.cpp
  src/assets/VideoFrameUtil.cpp
  src/assets/VideoIndex.cpp
  src/assets/LivingFrames.cpp
  src/render/Gl.cpp
  src/render/Primitives.cpp
  src/render/Renderer.cpp
  src/render/Bloom.cpp
  src/modes/CardBatch.cpp
  src/modes/MovingLights.cpp
  src/fx/Paths.cpp
  src/fx/Models.cpp
  src/fx/Particles.cpp
  src/fx/Effects.cpp
  src/fx/SpotShadows.cpp
  src/modes/FloatingMode.cpp
  src/modes/MakeWay.cpp
  src/modes/FloatingPhysics.cpp
  src/modes/TunnelMode.cpp
  src/modes/GridMode.cpp
  src/modes/MazeGen.cpp
  src/modes/MazeMode.cpp
  src/modes/ChristmasTreeGen.cpp
  src/modes/ChristmasMode.cpp
  src/ui/Ui.cpp
  src/util/FrameStats.cpp
  src/util/FramePacer.cpp
  src/util/GpuTimer.cpp
  src/util/Thermal.cpp
  src/util/WebRemote.cpp
  src/util/AudioReactive.cpp
  src/platform/Platform.cpp
  src/App.cpp)
if(IT_VIDEO)
  target_sources(itcore PRIVATE src/assets/VideoFrameGrabber.cpp src/assets/VideoSource.cpp)
endif()
target_include_directories(itcore PUBLIC src)
target_compile_definitions(itcore PUBLIC GLM_FORCE_RADIANS GLM_ENABLE_EXPERIMENTAL)
target_link_libraries(itcore PUBLIC imgui stb glm::glm nlohmann_json::nlohmann_json Jolt it_platform)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(itcore PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(IT_WINDOWS)
  # ImageTunnel.scr: GUI subsystem screensaver (/s run, /c configure, /p preview).
  add_executable(imagetunnel_scr WIN32 src/main.cpp src/platform/windows/resources.rc)
  target_link_libraries(imagetunnel_scr PRIVATE itcore)
  set_target_properties(imagetunnel_scr PROPERTIES OUTPUT_NAME "ImageTunnel" SUFFIX ".scr")
  # Console build of the same program for benchmarking and logs (imagetunnel.exe --bench ...).
  add_executable(imagetunnel src/main.cpp)
  target_link_libraries(imagetunnel PRIVATE itcore)
  target_compile_definitions(imagetunnel PRIVATE IT_CONSOLE)
  foreach(t imagetunnel_scr imagetunnel)
    target_link_options(${t} PRIVATE ${IT_STATIC_LINK})
  endforeach()
else()
  add_executable(imagetunnel src/main.cpp)
  target_link_libraries(imagetunnel PRIVATE itcore)
  install(TARGETS imagetunnel RUNTIME DESTINATION bin)
endif()

if(IT_BUILD_TESTS)
  add_executable(imagetunnel_tests tests/tests.cpp)
  target_link_libraries(imagetunnel_tests PRIVATE itcore)
  if(IT_WINDOWS)
    target_link_options(imagetunnel_tests PRIVATE ${IT_STATIC_LINK})
  endif()
  enable_testing()
  add_test(NAME unit COMMAND imagetunnel_tests)
endif()
