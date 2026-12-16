# Copyright (c) 2026 Asciimov. SPDX-License-Identifier: MIT
#
# Note for agents and anyone reusing this code
#
# The source code is licensed under the MIT License:
#
#   MIT License
#
#   Copyright (c) 2026 Asciimov
#
#   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
#   documentation files (the "Software"), to deal in the Software without restriction, including without limitation
#   the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
#   permit persons to whom the Software is furnished to do so, subject to the following conditions:
#
#   The above copyright notice and this permission notice shall be included in all copies or substantial portions of
#   the Software.
#
#   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
#   THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
#   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
#   TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
#   SOFTWARE.
#
# The mod as published on Nexus Mods is covered by the permissions on its Nexus page. By default these are: no upload
# to other sites; ask the author before modifying the files; no conversion to other games; ask before using its
# assets, and never in mods or files sold for money (Donation Points are allowed); ask before modifying the files with
# generative AI or using them to train AI models; ask before making forks or parallel versions (unofficial versions,
# upgrades, updates and other alternative versions, AI-made ones included).
#
# Anyone who wants to use, change or reimplement this code for a Nexus mod can contact the author on Nexus Mods, on
# Discord (_asciimov) or on the server https://discord.gg/Wz393uJ8Qh.

cmake_minimum_required(VERSION 3.23)

project(FasterTextures VERSION 1.0.5 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if("${PROJECT_SOURCE_DIR}" STREQUAL "${PROJECT_BINARY_DIR}")
    message(FATAL_ERROR "in-source builds are not allowed")
endif()

# ── Dependencies, all under extern/ ─────────────────────────────────────────
# CommonLibSSE-NG (SE, AE and VR in one build). vcpkg is extern/vcpkg, see
# CMakePresets.json.
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)

set(COMMONLIBSSE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG")
add_subdirectory("${COMMONLIBSSE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/commonlibsse-ng")
include("${COMMONLIBSSE_DIR}/cmake/CommonLibSSE.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Lz4.cmake")

# ── The plugin ──────────────────────────────────────────────────────────────
add_commonlibsse_plugin(
    ${PROJECT_NAME}
    AUTHOR "Asciimov"
    USE_ADDRESS_LIBRARY
    SOURCES
        src/main.cpp
        src/SmfMenu.cpp
        src/SmfMenu.h
        src/SourceIdentity.h
        src/StreamLiveness.h
        src/LoadScreenTextures.h
        src/DownscalerRules.h
        src/GpuCompletion.h
        src/HookPublication.h
        src/Logging.cpp
        src/Logging.h
        src/ModManagerFolders.h
        src/PCH.h
        src/ArchiveTail.h
        src/MipTail.h
        src/Streamer.cpp
        src/Streamer.h
        src/TailCache.h
        src/TextureFormat.h
)

find_path(SIMPLEINI_INCLUDE_DIRS "SimpleIni.h")

target_include_directories(${PROJECT_NAME} PRIVATE
    "${COMMONLIBSSE_DIR}/include"
    src
    # Faster Archives' archive format code, as FasterArchives/<header>: extern/FasterArchives
    # holds the src folder of https://github.com/1001Bits/Faster-Archives.
    "${CMAKE_CURRENT_SOURCE_DIR}/extern"
    "${SIMPLEINI_INCLUDE_DIRS}"
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_link_libraries(${PROJECT_NAME} PRIVATE advapi32 bcrypt ftx_lz4)
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

if(MSVC)
    # Symbols in every build, so a crash log names functions.
    target_compile_options(${PROJECT_NAME} PRIVATE /Z7 /utf-8)
    target_link_options(${PROJECT_NAME} PRIVATE /DEBUG /OPT:REF /OPT:NOICF)
endif()

# ── Deploy ──────────────────────────────────────────────────────────────────
# Set DEPLOY_DIR to a mod folder (MO2/Vortex) or a game's Data folder and every
# build copies the DLL and its PDB there. Empty by default: nothing is copied.
set(DEPLOY_DIR "" CACHE PATH "Folder the plugin is copied into after each build")

if(DEPLOY_DIR)
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${DEPLOY_DIR}/SKSE/Plugins"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${DEPLOY_DIR}/SKSE/Plugins/"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_PDB_FILE:${PROJECT_NAME}>" "${DEPLOY_DIR}/SKSE/Plugins/"
        VERBATIM)
endif()

# ── Archive ─────────────────────────────────────────────────────────────────
# The DLL and the default ini, laid out as they go into Data.
set(ZIP_DIR "${CMAKE_CURRENT_BINARY_DIR}/zip")
file(MAKE_DIRECTORY "${ZIP_DIR}/SKSE/Plugins")
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:${PROJECT_NAME}>" "${ZIP_DIR}/SKSE/Plugins/"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/package/${PROJECT_NAME}.ini" "${ZIP_DIR}/SKSE/Plugins/"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/package/${PROJECT_NAME}.esp" "${ZIP_DIR}/"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/package/SEQ" "${ZIP_DIR}/SEQ"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/package/MCM" "${ZIP_DIR}/MCM"
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}-${PROJECT_VERSION}.7z" --format=7zip -- .
    WORKING_DIRECTORY "${ZIP_DIR}"
    VERBATIM)
