cmake_minimum_required(VERSION 3.20)
project(ClaudeHistoryManager LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(claude-cleaner
    src/main.cpp
    src/keys.cpp
    src/lang.cpp
    src/sessions.cpp
    src/text.cpp
    src/tui.cpp
)
if(WIN32)
    target_sources(claude-cleaner PRIVATE src/platform_windows.cpp)
else()
    target_sources(claude-cleaner PRIVATE src/platform_posix.cpp)
endif()
target_include_directories(claude-cleaner SYSTEM PRIVATE third_party)

if(MSVC)
    target_compile_options(claude-cleaner PRIVATE /utf-8 /W4)
else()
    target_compile_options(claude-cleaner PRIVATE -Wall -Wextra)
endif()
if(MINGW)
    target_link_options(claude-cleaner PRIVATE -static)
endif()

install(TARGETS claude-cleaner)
