cmake_minimum_required(VERSION 3.16)

if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

project(HNKNTA2Hub VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(WIN32)
    # Static CRT (/MT) for all targets so users on Windows 7-11 don't need VC++ Redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Portable core library (URL policy, share JSON parser, SHA-256 offline cache).
add_library(hnknta2_core STATIC
    src/url_policy.cpp
    src/offline_cache.cpp
)
target_include_directories(hnknta2_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

if(MSVC)
    target_compile_options(hnknta2_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(hnknta2_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Unit tests run on both Linux and Windows CI.
include(CTest)
if(BUILD_TESTING)
    add_executable(url_policy_test tests/url_policy_test.cpp)
    target_link_libraries(url_policy_test PRIVATE hnknta2_core)
    add_test(NAME url_policy_test COMMAND url_policy_test)

    add_executable(offline_cache_test tests/offline_cache_test.cpp)
    target_link_libraries(offline_cache_test PRIVATE hnknta2_core)
    add_test(NAME offline_cache_test COMMAND offline_cache_test)
endif()

if(WIN32)
    set(WEBVIEW2_SDK_DIR "" CACHE PATH "Path to extracted Microsoft.Web.WebView2 1.0.1518.46 NuGet package")
    if(NOT WEBVIEW2_SDK_DIR)
        message(FATAL_ERROR "Set -DWEBVIEW2_SDK_DIR=<path> pointing to Microsoft.Web.WebView2 1.0.1518.46")
    endif()

    set(WEBVIEW2_INCLUDE_DIR "${WEBVIEW2_SDK_DIR}/build/native/include")
    set(WEBVIEW2_LOADER_LIB "${WEBVIEW2_SDK_DIR}/build/native/x64/WebView2LoaderStatic.lib")

    if(NOT EXISTS "${WEBVIEW2_INCLUDE_DIR}/WebView2.h")
        message(FATAL_ERROR "WebView2.h not found in ${WEBVIEW2_INCLUDE_DIR}")
    endif()
    if(NOT EXISTS "${WEBVIEW2_LOADER_LIB}")
        message(FATAL_ERROR "WebView2LoaderStatic.lib not found at ${WEBVIEW2_LOADER_LIB}")
    endif()

    add_executable(HNKNTA2-Hub-win64 WIN32
        src/main.cpp
        src/win_util.cpp
        src/os_compat.cpp
        src/webview_bootstrap.cpp
        src/share_dialog.cpp
        src/app_window.cpp
        src/app.rc
    )

    target_include_directories(HNKNTA2-Hub-win64 PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${WEBVIEW2_INCLUDE_DIR}
    )

    target_compile_definitions(HNKNTA2-Hub-win64 PRIVATE
        _WIN32_WINNT=0x0601
        WINVER=0x0601
        UNICODE
        _UNICODE
        NOMINMAX
    )

    if(MSVC)
        target_compile_options(HNKNTA2-Hub-win64 PRIVATE /W4 /utf-8 /EHsc)
        # Manifest is embedded directly via src/app.rc to avoid duplicate resource errors.
        target_link_options(HNKNTA2-Hub-win64 PRIVATE /MANIFEST:NO)
    endif()

    target_link_libraries(HNKNTA2-Hub-win64 PRIVATE
        hnknta2_core
        "${WEBVIEW2_LOADER_LIB}"
        version
        shlwapi
        shell32
        ole32
        oleaut32
        winhttp
        wininet
        wintrust
        crypt32
        bcrypt
        advapi32
        user32
        gdi32
        comctl32
    )
endif()
