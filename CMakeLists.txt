cmake_minimum_required(VERSION 3.24)
project(arc VERSION 0.1.0 LANGUAGES C CXX)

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
  src/core/sevenzip.cpp
  src/core/reader.cpp
  src/core/writer.cpp)
target_include_directories(arccore PUBLIC src)
target_include_directories(arccore SYSTEM PRIVATE "${SEVENZIP_SRC}/CPP" "${zstd_SOURCE_DIR}/lib")
target_link_libraries(arccore PRIVATE libzstd_static)

add_executable(arc src/cli/main.cpp)
target_link_libraries(arc PRIVATE arccore)

if(WIN32)
  target_compile_definitions(arccore PUBLIC UNICODE _UNICODE NOMINMAX)
  target_link_libraries(arccore PUBLIC ole32 oleaut32 uuid)
  if(MINGW)
    target_link_options(arc PRIVATE -municode -static)
  endif()
else()
  # Linux test build: 7-Zip's small COM emulation layer.
  target_sources(arccore PRIVATE "${SEVENZIP_SRC}/CPP/Common/MyWindows.cpp")
  find_package(Threads REQUIRED)
  target_link_libraries(arccore PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()

if(MSVC)
  target_compile_options(arccore PRIVATE /W4 /utf-8 /permissive-)
  target_compile_options(arc PRIVATE /W4 /utf-8 /permissive-)
endif()
