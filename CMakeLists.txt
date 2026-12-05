cmake_minimum_required(VERSION 3.24)
project(QuietDesktop VERSION 0.1 LANGUAGES CXX)
if(NOT WIN32 OR NOT MSVC)
  message(FATAL_ERROR "Use MSVC x64 with the Windows 11 SDK (25H2 or newer).")
endif()
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_LIBRARIES mfuuid)
set(CMAKE_REQUIRED_DEFINITIONS -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00)
check_cxx_source_compiles("#include <windows.h>
#include <mfidl.h>
#include <mfreadwrite.h>
int main() { return MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS.Data1 == 0; }"
  HAVE_HARDWARE_ONLY_MEDIA_FOUNDATION)
unset(CMAKE_REQUIRED_LIBRARIES)
unset(CMAKE_REQUIRED_DEFINITIONS)
if(NOT HAVE_HARDWARE_ONLY_MEDIA_FOUNDATION)
  message(FATAL_ERROR "This SDK lacks MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS. Install a current Windows SDK containing the Windows 11 25H2 APIs, then configure a fresh build directory.")
endif()
include(FetchContent)
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(json)
add_executable(QuietDesktop WIN32
  src/Main.cpp src/Config.cpp src/DesktopHost.cpp src/PowerPolicy.cpp
  src/Renderer.cpp src/VideoPlayer.cpp)
target_compile_features(QuietDesktop PRIVATE cxx_std_17)
target_compile_definitions(QuietDesktop PRIVATE UNICODE _UNICODE NOMINMAX
  WIN32_LEAN_AND_MEAN WINVER=0x0A00 _WIN32_WINNT=0x0A00)
target_compile_options(QuietDesktop PRIVATE /W4 /permissive- /utf-8 /EHsc)
target_link_libraries(QuietDesktop PRIVATE nlohmann_json::nlohmann_json
  d3d11 dxgi dcomp d2d1 dwrite windowscodecs mfplat mfreadwrite mfuuid
  ole32 shell32 user32 gdi32 advapi32 dwmapi wtsapi32 uuid)
target_link_options(QuietDesktop PRIVATE
  "/MANIFEST:EMBED" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/app.manifest")
add_custom_command(TARGET QuietDesktop POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${CMAKE_CURRENT_SOURCE_DIR}/config.json ${CMAKE_CURRENT_SOURCE_DIR}/minimal-waves.jpg $<TARGET_FILE_DIR:QuietDesktop>)
