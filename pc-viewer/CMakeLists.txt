cmake_minimum_required(VERSION 3.20)
project(HorizonPC VERSION 2.7.6 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
include(CTest)

option(HZPC_FETCH_SDL2 "Fetch and statically build SDL2 instead of using system SDL2" OFF)

find_package(Threads REQUIRED)

set(HZPC_SDL2_TARGETS "")
if(NOT HZPC_FETCH_SDL2)
    find_package(SDL2 QUIET CONFIG)
    if(TARGET SDL2::SDL2)
        list(APPEND HZPC_SDL2_TARGETS SDL2::SDL2)
        if(TARGET SDL2::SDL2main)
            list(APPEND HZPC_SDL2_TARGETS SDL2::SDL2main)
        endif()
    elseif(TARGET SDL2::SDL2-static)
        list(APPEND HZPC_SDL2_TARGETS SDL2::SDL2-static)
        if(TARGET SDL2::SDL2main)
            list(APPEND HZPC_SDL2_TARGETS SDL2::SDL2main)
        endif()
    endif()
endif()

if(NOT HZPC_SDL2_TARGETS)
    message(STATUS "Fetching SDL2 (static) via FetchContent...")
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        SDL2
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-2.30.11
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(SDL2)
    list(APPEND HZPC_SDL2_TARGETS SDL2::SDL2-static)
    if(TARGET SDL2::SDL2main)
        list(APPEND HZPC_SDL2_TARGETS SDL2::SDL2main)
    endif()
endif()

message(STATUS "Fetching Dear ImGui via FetchContent...")
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.8
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)

# Core networking, codec, decoder, audio, PNG & config library (headless, no SDL/GUI dependency)
add_library(hzpc_core STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../sysmodule/src/codec_tile.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/hz_decoder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/hz_audio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/hz_net.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/hz_png.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/hz_config.cpp
)
target_include_directories(hzpc_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../sysmodule/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(hzpc_core PUBLIC Threads::Threads)
if(WIN32)
    target_compile_definitions(hzpc_core PUBLIC
        _CRT_SECURE_NO_WARNINGS
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    target_link_libraries(hzpc_core PUBLIC ws2_32)
endif()
if(MSVC)
    target_compile_options(hzpc_core PRIVATE /W3)
else()
    target_compile_options(hzpc_core PRIVATE -Wall -Wextra -O2)
endif()

# Dear ImGui + SDL2/SDLRenderer2 backend
add_library(hzpc_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
)
target_include_directories(hzpc_imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(hzpc_imgui PUBLIC ${HZPC_SDL2_TARGETS})

# Desktop GUI executable
set(HZPC_APP_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp
)
if(WIN32)
    list(APPEND HZPC_APP_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/assets/HorizonPC.rc)
    add_executable(HorizonPC WIN32 ${HZPC_APP_SOURCES})
else()
    add_executable(HorizonPC ${HZPC_APP_SOURCES})
endif()
target_include_directories(HorizonPC PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/assets
)
target_link_libraries(HorizonPC PRIVATE
    hzpc_core
    hzpc_imgui
    ${HZPC_SDL2_TARGETS}
)
if(MSVC)
    target_compile_options(HorizonPC PRIVATE /W3)
else()
    target_compile_options(HorizonPC PRIVATE -Wall -Wextra -O2)
endif()

# Headless core unit tests (no display or audio hardware required)
add_executable(test_pc_core
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_pc_core.cpp
)
target_link_libraries(test_pc_core PRIVATE hzpc_core)
if(MSVC)
    target_compile_options(test_pc_core PRIVATE /W3)
else()
    target_compile_options(test_pc_core PRIVATE -Wall -Wextra -O2)
endif()
add_test(NAME hzpc_core_tests COMMAND test_pc_core)
