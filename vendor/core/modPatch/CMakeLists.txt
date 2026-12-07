# Copyright 2026 XGstudio
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# SPDX-License-Identifier: Apache-2.0

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.20)
    project(XGPATCH VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGPATCH_VERSION 1.0.0)

# XGPATCH —— 二进制差量（内容定义分块 + 块索引）
#
# 选项：
#   XGPATCH_BUILD_DEMO  构建命令行示例（默认开）

option(XGPATCH_BUILD_DEMO "Build the XGPATCH demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgpatch STATIC src/xgpatch.cpp)
add_library(XGPATCH::xgpatch ALIAS xgpatch)

target_compile_features(xgpatch PUBLIC cxx_std_17)
target_include_directories(xgpatch PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgpatch PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgpatch PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgpatch PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
set_target_properties(xgpatch PROPERTIES DEBUG_POSTFIX d)

if (XGPATCH_BUILD_DEMO)
    add_executable(xgpatch_demo demo/main.cpp)
    target_link_libraries(xgpatch_demo PRIVATE XGPATCH::xgpatch)
    target_compile_definitions(xgpatch_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgpatch_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgpatch_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgpatch_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgpatch EXPORT XGPATCHTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgpatch DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGPATCHTargets NAMESPACE XGPATCH:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgpatch)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgpatchConfigVersion.cmake"
    VERSION ${XGPATCH_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgpatchConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGPATCHTargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgpatchConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgpatchConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgpatch)
