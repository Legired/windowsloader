cmake_minimum_required(VERSION 3.21)

# Honor CMAKE_MSVC_RUNTIME_LIBRARY (static CRT, required for a DLL injected into games)
if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

project(windowsloader LANGUAGES C CXX)

if(NOT WIN32)
    message(FATAL_ERROR "windowsloader runs Windows games natively: build it for Windows (or run it under Wine).")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The injected DLL must match the game's bitness: the x86 preset builds the 32-bit pair,
# the x64 preset the 64-bit pair. Both land in bin/<config> so each launcher can hand
# a game of the other bitness to its sibling.
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(WL_BITS 64)
    set(WL_LAUNCHER_NAME windowsloader64)
else()
    set(WL_BITS 32)
    set(WL_LAUNCHER_NAME windowsloader)
endif()
set(WL_HOOK_NAME windowsloader${WL_BITS})
set(WL_OUTPUT_DIR ${PROJECT_SOURCE_DIR}/bin/$<CONFIG>)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(WL_C_FLAGS /W3 /utf-8 /wd4100)
    set(WL_C_DEFINES _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601 WINVER=0x0601)
endif()

# ------------------------------------------------------------------------------
# The build's version, shown in the game's window title, the menu, the picker and the log:
# "<WL_VERSION of wlshared.h>-<the build's day>[-<WL_BUILD_NUMBER>]-<WL_FORK>", the release archives'
# name, then WL_EDITION. A release sets WL_BUILD_NUMBER to the archive's number of the day.
# ------------------------------------------------------------------------------
set(WL_FORK "njz3" CACHE STRING "The branch's name in the version (njz3: Benjamin Maurin's)")
set(WL_EDITION "FFB Edition" CACHE STRING "The branch's edition, after the version in the window's title")
set(WL_BUILD_NUMBER "" CACHE STRING "The release archive's number of the day (empty for an ordinary build)")
file(STRINGS ${PROJECT_SOURCE_DIR}/src/common/wlshared.h WL_VERSION_LINE REGEX "^#define WL_VERSION ")
string(REGEX REPLACE "^#define WL_VERSION \"([^\"]*)\".*" "\\1" WL_VERSION_NUMBER "${WL_VERSION_LINE}")
set(WL_GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
set(WL_BUILD_VERSION_ARGS -DOUT=${WL_GENERATED_DIR}/wl_build.h -DVERSION=${WL_VERSION_NUMBER} -DFORK=${WL_FORK}
    "-DEDITION=${WL_EDITION}" -DNUMBER=${WL_BUILD_NUMBER} -P ${PROJECT_SOURCE_DIR}/cmake/build_version.cmake)
execute_process(COMMAND ${CMAKE_COMMAND} ${WL_BUILD_VERSION_ARGS})
add_custom_target(wl_build_version
    COMMAND ${CMAKE_COMMAND} ${WL_BUILD_VERSION_ARGS}
    BYPRODUCTS ${WL_GENERATED_DIR}/wl_build.h
    COMMENT "The build's version (wl_build.h)")

# ------------------------------------------------------------------------------
# MinHook (static), copied from linuxloader's src/minhook
# ------------------------------------------------------------------------------
file(GLOB_RECURSE MINHOOK_SRC src/minhook/src/*.c)
add_library(minhook STATIC ${MINHOOK_SRC})
target_include_directories(minhook PUBLIC src/minhook/include)

# ------------------------------------------------------------------------------
# d3d8to9 (static), crosire's (BSD 2-clause, src/d3d8to9/LICENSE.md): Direct3D 8 played on
# Direct3D 9, for the Direct3D 8 games (src/hook/d3d8hook.cpp). Direct3D 8 is 32-bit only.
# ------------------------------------------------------------------------------
if(WL_BITS EQUAL 32)
    file(GLOB D3D8TO9_SRC src/d3d8to9/*.cpp)
    add_library(d3d8to9 STATIC ${D3D8TO9_SRC})
    target_compile_definitions(d3d8to9 PRIVATE D3D8TO9NOLOG NOMINMAX)
    if(MSVC)
        target_compile_options(d3d8to9 PRIVATE /W1 /utf-8)
    endif()
    set(WL_D3D8TO9 d3d8to9)
endif()

# ------------------------------------------------------------------------------
# windowsloader.exe / windowsloader64.exe: starts the game suspended and injects the DLL
# ------------------------------------------------------------------------------
# Started alone, it shows the game picker (Dear ImGui on Direct3D 11)
add_executable(wl_launcher
    src/launcher/launcher.cpp
    src/launcher/debugstart.cpp
    src/launcher/gamelist.cpp
    src/launcher/picker.cpp
    src/launcher/pads.cpp
    src/launcher/writedir.cpp
    src/launcher/launcher.rc
    src/common/lang.cpp
    src/common/controlsini.cpp
    src/common/bindui.cpp
    src/common/gameoptions.cpp
    src/common/filecrc.cpp
    src/imgui/imgui.cpp
    src/imgui/imgui_draw.cpp
    src/imgui/imgui_tables.cpp
    src/imgui/imgui_widgets.cpp
    src/imgui/backends/imgui_impl_dx11.cpp
    src/imgui/backends/imgui_impl_win32.cpp)
set_target_properties(wl_launcher PROPERTIES
    OUTPUT_NAME ${WL_LAUNCHER_NAME}
    RUNTIME_OUTPUT_DIRECTORY ${WL_OUTPUT_DIR})
target_include_directories(wl_launcher PRIVATE src/common src/imgui ${WL_GENERATED_DIR})
add_dependencies(wl_launcher wl_build_version)
target_compile_definitions(wl_launcher PRIVATE ${WL_C_DEFINES} UNICODE _UNICODE)
target_compile_options(wl_launcher PRIVATE ${WL_C_FLAGS})
# SDL3 (vcpkg, static): the controllers of the settings window's bindings (pads.cpp), numbered as the game's
find_package(SDL3 CONFIG REQUIRED)
target_link_libraries(wl_launcher PRIVATE SDL3::SDL3-static d3d11 dxgi d3dcompiler windowscodecs ole32 oleaut32 dwmapi imm32 shell32 uuid user32
    gdi32 advapi32 winmm version setupapi hid)
# The interface's languages (src/common/lang.h): lang\<code>.po beside the programs
add_custom_command(TARGET wl_launcher POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/lang ${WL_OUTPUT_DIR}/lang)

# ------------------------------------------------------------------------------
# wl_avsboot.exe (32-bit only): the program of Konami's AVS games, whose code is a DLL (Road
# Fighters 3D's jgt.dll); the launcher starts it with the DLL as the game (src/avsboot/avsboot.cpp)
# ------------------------------------------------------------------------------
if(WL_BITS EQUAL 32)
    add_executable(wl_avsboot WIN32 src/avsboot/avsboot.cpp)
    set_target_properties(wl_avsboot PROPERTIES
        OUTPUT_NAME wl_avsboot
        RUNTIME_OUTPUT_DIRECTORY ${WL_OUTPUT_DIR})
    target_compile_definitions(wl_avsboot PRIVATE ${WL_C_DEFINES} UNICODE _UNICODE)
    target_compile_options(wl_avsboot PRIVATE ${WL_C_FLAGS})
    target_link_libraries(wl_avsboot PRIVATE user32)
    # The game's memory as on the cabinet (spice2x's program is large address aware too)
    if(MSVC)
        target_link_options(wl_avsboot PRIVATE /LARGEADDRESSAWARE)
    endif()
    # Built with the launcher, which starts it
    add_dependencies(wl_launcher wl_avsboot)
endif()

# ------------------------------------------------------------------------------
# windowsloader32.dll / windowsloader64.dll: runs inside the game process
# ------------------------------------------------------------------------------
add_library(wl_hook SHARED
    src/hook/dllmain.cpp
    src/hook/wlhook.def
    src/common/lang.cpp
    src/common/gameoptions.cpp
    src/common/filecrc.cpp
    src/hook/log.cpp
    src/hook/hooks.cpp
    src/hook/crash.cpp
    src/hook/files.cpp
    src/hook/devices.cpp
    src/hook/system.cpp
    src/hook/dsfx.cpp
    src/hook/picklist.cpp
    src/hook/d3d9shadow.cpp
    src/hook/netenv.cpp
    src/hook/window.cpp
    src/hook/vscreen.cpp
    src/hook/d3d9hook.cpp
    src/hook/framestats.cpp
    src/hook/dinputhook.cpp
    src/hook/vdinput.cpp
    src/hook/vmouse.cpp
    src/hook/d3d11hook.cpp
    src/hook/glhook.cpp
    src/hook/vdev.cpp
    src/hook/vhid.cpp
    src/hook/inputs.cpp
    src/hook/agent.cpp
    src/hook/camera.cpp
    src/hook/nfcreader.cpp
    src/hook/mfcamera.cpp
    src/hook/link.cpp
    src/hook/game.cpp
    src/hook/controls.cpp
    src/common/controlsini.cpp
    src/common/bindui.cpp
    src/hook/io4in.cpp
    src/hook/ioports.cpp
    src/hook/ffb.cpp
    src/hook/ffbdirect.cpp
    src/hook/outputs.cpp
    src/hook/pause.cpp
    src/hook/volume.cpp
    src/hook/menu.cpp
    src/hook/display.cpp
    src/hook/d3d8hook.cpp
    src/hook/settings.cpp
    src/hook/games/segarally3.cpp
    src/hook/games/daytona.cpp
    src/hook/games/model2drive.cpp
    src/hook/games/fordracing.cpp
    src/hook/games/ringedge.cpp
    src/hook/games/taito.cpp
    src/hook/games/konami.cpp
    src/hook/games/acio.cpp
    src/hook/games/roadfighters3d.cpp
    src/hook/games/thrilldrive4.cpp
    src/hook/games/globalvr.cpp
    src/hook/games/triotech.cpp
    src/hook/games/adrenaline.cpp
    src/hook/games/namco.cpp
    src/hook/games/unis.cpp
    src/hook/games/alls.cpp
    src/hook/games/allnet.cpp
    src/hook/games/stormracer.cpp
    src/hook/games/rawthrills.cpp
    src/hook/games/rawthrills_ffb.cpp
    src/hook/games/wahlap.cpp
    src/hook/games/uniana.cpp
    src/hook/games/cardrw.cpp
    src/hook/games/codemasters.cpp
    src/hook/pcp.cpp
    src/hook/nfcreader.cpp
    src/hook/rtprofiles.cpp
    src/hook/keychip.cpp
    src/hook/jvs.cpp
    src/hook/servoboard.cpp
    src/hook/segashell.cpp
    src/imgui/imgui.cpp
    src/imgui/imgui_draw.cpp
    src/imgui/imgui_tables.cpp
    src/imgui/imgui_widgets.cpp
    src/imgui/backends/imgui_impl_dx10.cpp
    src/imgui/backends/imgui_impl_dx11.cpp
    src/imgui/backends/imgui_impl_dx9.cpp
    src/imgui/backends/imgui_impl_opengl2.cpp
    src/imgui/backends/imgui_impl_win32.cpp)
set_target_properties(wl_hook PROPERTIES
    OUTPUT_NAME ${WL_HOOK_NAME}
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY ${WL_OUTPUT_DIR})
target_include_directories(wl_hook PRIVATE src/common src/hook src/imgui ${WL_GENERATED_DIR})
add_dependencies(wl_hook wl_build_version)
target_compile_definitions(wl_hook PRIVATE ${WL_C_DEFINES})
target_compile_options(wl_hook PRIVATE ${WL_C_FLAGS})
# SDL3 (vcpkg, static): the player's controllers, and later the force feedback
find_package(SDL3 CONFIG REQUIRED)
if(WL_D3D8TO9)
    target_compile_definitions(wl_hook PRIVATE WL_D3D8TO9)
endif()
target_link_libraries(wl_hook PRIVATE minhook ${WL_D3D8TO9} SDL3::SDL3-static dxguid user32 advapi32 gdi32 winmm ole32 oleaut32 imm32 version setupapi hid shell32 uuid ws2_32 dxgi dwmapi opengl32 winscard winhttp delayimp)
# The settings menu's OpenGL (menu.cpp): opengl32.dll loaded only by a game that uses it
if(MSVC)
    target_link_options(wl_hook PRIVATE /DELAYLOAD:opengl32.dll /DELAYLOAD:winscard.dll /DELAYLOAD:winhttp.dll)
endif()
