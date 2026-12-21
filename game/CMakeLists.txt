cmake_minimum_required(VERSION 3.21)

# vcpkg reads vcpkg.json next to this file and installs every library listed
# there (SFML, Box2D, Lua, sol2) before CMake looks for them. The toolchain is
# set by CMakePresets.json, so nothing here points at a folder on one machine.
project(VoidHunter VERSION 1.1 LANGUAGES CXX)   # also the exe name: VoidHunter.exe

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ----------------------------------------------------------------------------
# Windows: bake the MSVC runtime into the .exe when the static vcpkg triplet is
# used (the "windows" presets do). Players then need no Visual C++
# Redistributable -- the usual reason a game "doesn't start" on another PC.
# Must be set before add_executable().
# ----------------------------------------------------------------------------
if (MSVC AND VCPKG_TARGET_TRIPLET MATCHES "-static$")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ----------------------------------------------------------------------------
# Dependencies (all from vcpkg)
# ----------------------------------------------------------------------------
# vcpkg's plain "x64-windows" triplet builds DLLs; every other triplet used here
# (x64-windows-static, x64-linux) builds static libraries. SFML must be told.
if (NOT DEFINED SFML_STATIC_LIBRARIES)
    if (VCPKG_TARGET_TRIPLET MATCHES "-windows$")
        set(SFML_STATIC_LIBRARIES OFF)
    else()
        set(SFML_STATIC_LIBRARIES ON)
    endif()
endif()

set(SFML_COMPONENTS Graphics Window System Audio)
if (WIN32)
    list(APPEND SFML_COMPONENTS Main)   # lets a windowed build keep int main()
endif()

find_package(SFML 3 CONFIG REQUIRED COMPONENTS ${SFML_COMPONENTS})
find_package(box2d CONFIG REQUIRED)
find_package(sol2 CONFIG REQUIRED)
find_package(Lua REQUIRED)

# ----------------------------------------------------------------------------
# Game executable
# ----------------------------------------------------------------------------
# Every .cpp in src/ is compiled. Headers and Lua scripts are listed too -- not
# compiled, just shown in Visual Studio's Solution Explorer in their real
# folders. CONFIGURE_DEPENDS: a new file is picked up on the next build, no
# CMake edit needed.
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE GAME_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/Include/*.hpp" "${CMAKE_SOURCE_DIR}/Include/*.h")
file(GLOB_RECURSE GAME_SCRIPTS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/scripts/*.lua")
set_source_files_properties(${GAME_SCRIPTS} PROPERTIES HEADER_FILE_ONLY TRUE)

add_executable(${PROJECT_NAME} ${GAME_SOURCES} ${GAME_HEADERS} ${GAME_SCRIPTS})

# Solution Explorer sub-folders (virtual -- files don't move on disk).
# The grouping lives in cmake/SolutionFolders.cmake.
include(cmake/SolutionFolders.cmake)
vh_apply_solution_folders(${GAME_SOURCES} ${GAME_HEADERS} ${GAME_SCRIPTS})

# The game is the startup project (F5), and CMake's helper projects
# (ALL_BUILD, ZERO_CHECK) go into a folder out of the way.
set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT ${PROJECT_NAME})
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Headers are included both as "core/X.hpp" and as plain "X.hpp", so every
# folder goes on the include path. Note the capital I: Linux is case-sensitive.
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/Include
    ${CMAKE_SOURCE_DIR}/Include/core
    ${CMAKE_SOURCE_DIR}/Include/systems
    ${CMAKE_SOURCE_DIR}/Include/utils
    ${LUA_INCLUDE_DIR}
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    SFML::Graphics
    SFML::Window
    SFML::System
    SFML::Audio
    box2d::box2d
    sol2::sol2
    ${LUA_LIBRARIES}
)

if (WIN32)
    target_link_libraries(${PROJECT_NAME} PRIVATE SFML::Main)
    # Release: no black console window behind the game. Debug keeps the console
    # so std::cout / Lua errors stay visible.
    set_target_properties(${PROJECT_NAME} PROPERTIES
        WIN32_EXECUTABLE $<NOT:$<CONFIG:Debug>>)
endif()

if (MSVC)
    # /permissive- and /Zc:lambda = standard-conforming MSVC, as the old
    # .vcxproj had (ConformanceMode). Without them MSVC uses its legacy
    # lambda rules and rejects valid code (e.g. ShipShatter.hpp's EPS).
    target_compile_options(${PROJECT_NAME} PRIVATE
        /W3 /utf-8 /bigobj /permissive- /Zc:lambda /Zc:__cplusplus)
    target_compile_definitions(${PROJECT_NAME} PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra)
endif()

# Debug builds read assets/ and scripts/ straight from the source tree, so an
# edited .lua file is picked up by F5 hot-reload without rebuilding.
# Release builds use the copies next to the executable (see AppPath.cpp).
target_compile_definitions(${PROJECT_NAME} PRIVATE
    "$<$<CONFIG:Debug>:VH_DEV_DATA_DIR=\"${CMAKE_SOURCE_DIR}\">")

# Visual Studio "Start Debugging" runs from the source tree as well.
set_target_properties(${PROJECT_NAME} PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# ----------------------------------------------------------------------------
# Copy assets & scripts next to the executable after every build
# ----------------------------------------------------------------------------
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/assets  $<TARGET_FILE_DIR:${PROJECT_NAME}>/assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/scripts $<TARGET_FILE_DIR:${PROJECT_NAME}>/scripts
    COMMENT "Copying assets and Lua scripts..."
)

# Only for a DLL build (plain x64-windows triplet): put the DLLs next to the .exe.
if (WIN32 AND NOT SFML_STATIC_LIBRARIES)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:${PROJECT_NAME}> $<TARGET_FILE_DIR:${PROJECT_NAME}>
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs..."
    )
endif()

# ----------------------------------------------------------------------------
# `cmake --install` / packaging: one folder with the game, assets and scripts.
# ----------------------------------------------------------------------------
install(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION .)
install(DIRECTORY assets scripts DESTINATION .)

# Licences of the libraries baked into the executable (SFML, Box2D, Lua, sol2,
# FreeType, Ogg/Vorbis/FLAC...). Their licences ask for these notices to travel
# with binaries, so every release package gets a third_party_licenses/ folder.
if (DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    install(DIRECTORY "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/"
        DESTINATION third_party_licenses
        FILES_MATCHING PATTERN "copyright"
        PATTERN "vcpkg-*" EXCLUDE)
endif()
