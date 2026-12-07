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
    project(XGWATCH VERSION 1.0.0 LANGUAGES CXX)
endif()

set(XGWATCH_VERSION 1.0.0)

# XGWATCH —— 目录监控（ReadDirectoryChangesW）
#
# 选项：
#   XGWATCH_BUILD_DEMO  构建命令行示例（默认开）

option(XGWATCH_BUILD_DEMO "Build the XGWATCH demo" ON)

if (MINGW)
    # 静态链 libstdc++/winpthread，避免 PATH 里别的 MinGW DLL 抢先
    add_link_options(-static)
endif()

add_library(xgwatch STATIC src/xgwatch.cpp)
add_library(XGWATCH::xgwatch ALIAS xgwatch)

target_compile_features(xgwatch PUBLIC cxx_std_17)
target_include_directories(xgwatch PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_definitions(xgwatch PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if (MSVC)
    target_compile_options(xgwatch PRIVATE /utf-8 /W3)
else()
    target_compile_options(xgwatch PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
set_target_properties(xgwatch PROPERTIES DEBUG_POSTFIX d)

if (XGWATCH_BUILD_DEMO)
    add_executable(xgwatch_demo demo/main.cpp)
    target_link_libraries(xgwatch_demo PRIVATE XGWATCH::xgwatch)
    target_compile_definitions(xgwatch_demo PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(xgwatch_demo PRIVATE /utf-8 /W3)
    else()
        target_compile_options(xgwatch_demo PRIVATE -Wall -Wextra -finput-charset=UTF-8 -fexec-charset=UTF-8)
    endif()
    if (MINGW)
        target_link_options(xgwatch_demo PRIVATE -municode)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS xgwatch EXPORT XGWATCHTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/xgwatch DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT XGWATCHTargets NAMESPACE XGWATCH:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgwatch)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/xgwatchConfigVersion.cmake"
    VERSION ${XGWATCH_VERSION}
    COMPATIBILITY SameMajorVersion)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xgwatchConfig.cmake"
     "include(\"\${CMAKE_CURRENT_LIST_DIR}/XGWATCHTargets.cmake\")\n")
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/xgwatchConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/xgwatchConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/xgwatch)
