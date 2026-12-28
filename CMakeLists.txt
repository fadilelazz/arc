cmake_minimum_required(VERSION 3.24)
project(arc VERSION 0.5.0 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # no VC++ redistributable needed
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# 7-Zip SDK headers (interfaces only; the codecs stay inside 7z.dll).
set(SEVENZIP_SRC "${CMAKE_SOURCE_DIR}/third_party/7zip" CACHE PATH "Checkout of github.com/ip7z/7zip")
if(NOT EXISTS "${SEVENZIP_SRC}/CPP/7zip/Archive/IArchive.h")
  message(FATAL_ERROR "7-Zip source not found. Run: git clone --depth 1 --branch 26.06 https://github.com/ip7z/7zip.git third_party/7zip")
endif()

include(FetchContent)
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)              # let zstd honour the runtime choice above
set(ZSTD_USE_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_MULTITHREAD_SUPPORT ON CACHE BOOL "" FORCE)
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zstd
  GIT_REPOSITORY https://github.com/facebook/zstd.git
  GIT_TAG v1.5.7
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR build/cmake)
FetchContent_MakeAvailable(zstd)

add_library(arccore STATIC
  src/common/platform.cpp
  src/common/sha256.cpp
  src/core/extras.cpp
  src/core/sevenzip.cpp
  src/core/reader.cpp
  src/core/writer.cpp)
target_include_directories(arccore PUBLIC src)
target_include_directories(arccore SYSTEM PRIVATE "${SEVENZIP_SRC}/CPP" "${zstd_SOURCE_DIR}/lib")
target_link_libraries(arccore PRIVATE libzstd_static)

add_executable(arc src/cli/main.cpp)
target_link_libraries(arc PRIVATE arccore)
set_target_properties(arc PROPERTIES OUTPUT_NAME arc-cli)

# Gives a Windows binary its VERSIONINFO resource.
function(arc_version target filename description filetype)
  set(ARC_FILENAME "${filename}")
  set(ARC_DESCRIPTION "${description}")
  set(ARC_FILETYPE "${filetype}")
  configure_file(src/common/version.rc.in "${CMAKE_BINARY_DIR}/version/${target}.rc" @ONLY)
  target_sources(${target} PRIVATE "${CMAKE_BINARY_DIR}/version/${target}.rc")
endfunction()

if(WIN32)
  target_compile_definitions(arccore PUBLIC UNICODE _UNICODE NOMINMAX)
  target_link_libraries(arccore PUBLIC ole32 oleaut32 uuid)
  arc_version(arc arc-cli.exe "ARC command line" VFT_APP)
  if(MINGW)
    target_link_options(arc PRIVATE -municode -static)
  endif()
else()
  # Linux test build: 7-Zip's small COM emulation layer.
  target_sources(arccore PRIVATE "${SEVENZIP_SRC}/CPP/Common/MyWindows.cpp")
  find_package(Threads REQUIRED)
  target_link_libraries(arccore PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()

# Folder model: no Win32, so it is tested everywhere.
add_executable(model_test tests/model_test.cpp src/ui/model.cpp)
target_link_libraries(model_test PRIVATE arccore)
if(MINGW)
  target_link_options(model_test PRIVATE -static)
endif()

if(WIN32)
  add_executable(arc-gui WIN32
    src/ui/app.cpp
    src/ui/archive_dialogs.cpp
    src/ui/bars.cpp
    src/ui/commands.cpp
    src/ui/register.cpp
    src/ui/dialog.cpp
    src/ui/dialogs.cpp
    src/ui/pickers.cpp
    src/ui/runner.cpp
    src/ui/scan.cpp
    src/ui/icon.rc
    src/ui/dragdrop.cpp
    src/ui/model.cpp
    src/ui/theme.cpp)
  set_target_properties(arc-gui PROPERTIES OUTPUT_NAME ARC)
  arc_version(arc-gui ARC.exe "ARC" VFT_APP)
  target_link_libraries(arc-gui PRIVATE arccore advapi32 comctl32 d2d1 dwmapi dwrite gdi32 ole32 oleaut32
    shell32 shlwapi user32 uuid uxtheme)
  target_compile_definitions(arc-gui PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00
    ARC_VERSION_W=L"${PROJECT_VERSION}")
  if(MSVC)
    target_sources(arc-gui PRIVATE src/ui/app.manifest)
    target_compile_options(arc-gui PRIVATE /W4 /utf-8 /permissive-)
  else()
    target_sources(arc-gui PRIVATE src/ui/app.rc)
    target_link_options(arc-gui PRIVATE -municode -static)
  endif()
endif()

if(WIN32)
  # Explorer context menu handler, and the harness that exercises it in CI.
  add_library(arcshell SHARED src/shell/arcshell.cpp src/shell/arcshell.def src/shell/icon.rc)
  target_compile_definitions(arcshell PRIVATE UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
  target_link_libraries(arcshell PRIVATE gdi32 ole32 shell32 user32 uuid)
  arc_version(arcshell arcshell.dll "ARC" VFT_DLL)
  add_executable(shell_test tests/shell_test.cpp)
  target_compile_definitions(shell_test PRIVATE UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
  target_link_libraries(shell_test PRIVATE ole32 shell32 user32 uuid)
  if(MINGW)
    set_target_properties(arcshell PROPERTIES PREFIX "")
    target_link_options(arcshell PRIVATE -static)
    target_link_options(shell_test PRIVATE -municode -static)
  else()
    target_compile_options(arcshell PRIVATE /W4 /utf-8 /permissive-)
  endif()
endif()

if(MSVC)
  target_compile_options(arccore PRIVATE /W4 /utf-8 /permissive-)
  target_compile_options(arc PRIVATE /W4 /utf-8 /permissive-)
endif()
