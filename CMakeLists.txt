cmake_minimum_required(VERSION 3.22)
project(AbyssMultiplayer VERSION 0.2.0 LANGUAGES CXX)

set(MIA_SDK_DIR "" CACHE PATH "Made in Abyss Modding Kit")
set(UE4SS_SDK "" CACHE PATH "RE-UE4SS checkout matching the installed loader")
set(UE4SS_LIBRARY "" CACHE FILEPATH "Import library for the matching UE4SS.dll")
set(FMT_SDK "" CACHE PATH "fmt checkout matching the UE4SS 4 headers")
set(ZYDIS_SDK "" CACHE PATH "Zydis checkout with its Zycore dependency for UE4SS headers")
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Build with Microsoft Visual C++ for Windows x64.")
endif()
if(MSVC_VERSION LESS 1943)
    message(FATAL_ERROR "UE4SS 4 requires MSVC toolset 14.43 (Visual Studio 2022 17.13) or newer.")
endif()

foreach(input IN ITEMS
    "${MIA_SDK_DIR}/MadeInAbyss_SDK.uproject"
    "${MIA_SDK_DIR}/Source/MadeInAbyss/Public/LibLevel.h"
    "${UE4SS_SDK}/UE4SS/include/Mod/CppUserModBase.hpp"
    "${UE4SS_LIBRARY}"
    "${FMT_SDK}/include/fmt/format.h"
    "${FMT_SDK}/include/fmt/chrono.h"
    "${ZYDIS_SDK}/include/Zydis/Zydis.h"
    "${ZYDIS_SDK}/dependencies/zycore/include/Zycore/Zycore.h")
    if(NOT EXISTS "${input}")
        message(FATAL_ERROR "Missing build input: ${input}")
    endif()
endforeach()

set(tab_header "${UE4SS_SDK}/UE4SS/include/GUI/GUITab.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${tab_header}")
file(READ "${tab_header}" tab)
string(REPLACE "#include <GUI/GUI.hpp>" "" tab "${tab}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/include/GUI/GUITab.hpp" "${tab}")

set(compiler_setup "Unreal/Core/Windows/WindowsPlatformCompilerSetup.hpp")
set(compiler_setup_header "${UE4SS_SDK}/deps/first/Unreal/include/${compiler_setup}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${compiler_setup_header}")
file(READ "${compiler_setup_header}" compiler_setup_contents)
string(REGEX REPLACE "4582 +4583" "         " compiler_setup_contents "${compiler_setup_contents}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/include/${compiler_setup}" "${compiler_setup_contents}")

file(GLOB dependency_dirs LIST_DIRECTORIES true "${UE4SS_SDK}/deps/first/*")
set(runtime_includes "")
foreach(dependency IN LISTS dependency_dirs)
    if(IS_DIRECTORY "${dependency}/include")
        list(APPEND runtime_includes "${dependency}/include")
    endif()
endforeach()

add_library(AbyssMultiplayer SHARED
    src/mod.cpp
    src/game_bridge.cpp
    src/position_store.cpp
    src/session.cpp
    src/lan_transport.cpp)
set_target_properties(AbyssMultiplayer PROPERTIES
    OUTPUT_NAME main
    MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
target_compile_features(AbyssMultiplayer PRIVATE cxx_std_23)
target_compile_options(AbyssMultiplayer PRIVATE /W4 /Zc:__cplusplus /utf-8 /bigobj)
target_compile_definitions(AbyssMultiplayer PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE
    UE_BUILD_SHIPPING=1 UBT_COMPILED_PLATFORM=Win64
    OVERRIDE_PLATFORM_HEADER_NAME=Windows
    PLATFORM_WINDOWS=1 PLATFORM_MICROSOFT=1 PLATFORM_64BITS=1
    ZYDIS_STATIC_BUILD ZYCORE_STATIC_BUILD FMT_HEADER_ONLY)
target_include_directories(AbyssMultiplayer PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/include"
    "${UE4SS_SDK}/UE4SS/include"
    "${UE4SS_SDK}/UE4SS/generated_include"
    "${UE4SS_SDK}/deps/first/Unreal/include/Unreal"
    "${UE4SS_SDK}/deps/first/Unreal/include/Unreal/Core"
    "${UE4SS_SDK}/deps/first/Unreal/generated_include"
    ${runtime_includes}
    "${FMT_SDK}/include"
    "${ZYDIS_SDK}/include"
    "${ZYDIS_SDK}/dependencies/zycore/include")
target_link_libraries(AbyssMultiplayer PRIVATE
    "${UE4SS_LIBRARY}"
    user32
    ws2_32)

install(TARGETS AbyssMultiplayer RUNTIME DESTINATION MadeInAbyss/Binaries/Win64/ue4ss/Mods/AbyssMultiplayer/dlls)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/AbyssMultiplayerRuntime/enabled.txt" CONTENT "")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/AbyssMultiplayerRuntime/enabled.txt" DESTINATION MadeInAbyss/Binaries/Win64/ue4ss/Mods/AbyssMultiplayer)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/network_config.ini" DESTINATION MadeInAbyss/Binaries/Win64/ue4ss/Mods/AbyssMultiplayer)
