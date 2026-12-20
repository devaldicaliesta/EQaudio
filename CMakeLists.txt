cmake_minimum_required(VERSION 3.25)
cmake_policy(SET CMP0091 NEW)
project(EQaudio VERSION 1.0.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000C
    EQAUDIO_VERSION=L"${PROJECT_VERSION}")
add_compile_options(/W4 /utf-8 /permissive- /guard:cf /Zc:__cplusplus)
add_link_options(/guard:cf /DYNAMICBASE /NXCOMPAT)

add_library(engine STATIC engine/config.cpp engine/biquad.cpp engine/chain.cpp engine/engine.cpp)

add_library(EQaudioAPO SHARED apo/apo.cpp apo/module.cpp apo/module.def)
target_link_libraries(EQaudioAPO PRIVATE engine ole32 advapi32 propsys uuid)

add_library(endpoints STATIC shared/endpoints.cpp)
target_link_libraries(endpoints PUBLIC ole32 advapi32 propsys uuid)

add_executable(eqaudio-ctl ctl/main.cpp)
target_link_libraries(eqaudio-ctl PRIVATE endpoints shell32)

add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE engine)

add_executable(apo_tests tests/apo_tests.cpp)
target_link_libraries(apo_tests PRIVATE ole32 uuid)

add_executable(eqaudio-probe tests/probe.cpp)
target_link_libraries(eqaudio-probe PRIVATE ole32 uuid)

if(EXISTS "${CMAKE_SOURCE_DIR}/app/main.cpp")
    include(FetchContent)
    FetchContent_Declare(webview2
        URL https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.4370.26
        URL_HASH SHA256=1c0dacac84b70109b3fd42f90c53a0ba942abc3a87590d7a4e0ccd86e4a06cf4
        DOWNLOAD_NAME webview2.zip)
    FetchContent_MakeAvailable(webview2)
    add_executable(EQaudio WIN32 app/main.cpp app/bridge.cpp app/monitor.cpp app/app.rc app/app.manifest)
    target_include_directories(EQaudio PRIVATE "${webview2_SOURCE_DIR}/build/native/include")
    target_link_libraries(EQaudio PRIVATE engine endpoints "${webview2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib"
        dwmapi shell32 comdlg32 user32 gdi32 version shlwapi)
endif()

enable_testing()
add_test(NAME engine COMMAND engine_tests)
add_test(NAME apo COMMAND apo_tests $<TARGET_FILE:EQaudioAPO>)
