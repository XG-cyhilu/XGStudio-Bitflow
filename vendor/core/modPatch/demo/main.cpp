// Copyright 2026 XGstudio
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// SPDX-License-Identifier: Apache-2.0

// xgpatch_demo make  <old> <new> <patch>
// xgpatch_demo apply <old> <patch> <new>
// xgpatch_demo info  <patch>

#include "xgpatch/xgpatch.h"

#include <windows.h>

#include <cstdio>
#include <cstring>

namespace {

void PrintStats(const xgpatch::Stats& s) {
    std::printf("old=%llu new=%llu patch=%llu (%.2f%%)\n", static_cast<unsigned long long>(s.oldBytes),
                static_cast<unsigned long long>(s.newBytes), static_cast<unsigned long long>(s.patchBytes),
                s.newBytes ? 100.0 * static_cast<double>(s.patchBytes) / static_cast<double>(s.newBytes) : 0.0);
    std::printf("copy: %u ops / %llu bytes, literal: %u ops / %llu bytes\n", s.copyOps,
                static_cast<unsigned long long>(s.copiedBytes), s.literalOps,
                static_cast<unsigned long long>(s.literalBytes));
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 3) {
        std::wprintf(L"usage:\n  xgpatch_demo make  <old> <new> <patch>\n"
                     L"  xgpatch_demo apply <old> <patch> <new>\n"
                     L"  xgpatch_demo info  <patch>\n");
        return 2;
    }

    std::string err;
    if (std::wcscmp(argv[1], L"make") == 0 && argc == 5) {
        xgpatch::Stats st;
        xgpatch::Progress prog;
        if (!xgpatch::Make(argv[2], argv[3], argv[4], xgpatch::MakeOptions{}, &st, &prog, &err)) {
            std::printf("make failed: %s\n", err.c_str());
            return 1;
        }
        PrintStats(st);
        std::printf("patch written: %ls\n", argv[4]);
        return 0;
    }
    if (std::wcscmp(argv[1], L"apply") == 0 && argc == 5) {
        xgpatch::Stats st;
        xgpatch::Progress prog;
        if (!xgpatch::Apply(argv[2], argv[3], argv[4], xgpatch::ApplyOptions{}, &st, &prog, &err)) {
            std::printf("apply failed: %s\n", err.c_str());
            return 1;
        }
        PrintStats(st);
        std::printf("new written: %ls\n", argv[4]);
        return 0;
    }
    if (std::wcscmp(argv[1], L"info") == 0 && argc == 3) {
        xgpatch::Info info;
        if (!xgpatch::Inspect(argv[2], info, &err)) {
            std::printf("inspect failed: %s\n", err.c_str());
            return 1;
        }
        std::printf("old=%llu new=%llu avg=%u crc32=%08X\n", static_cast<unsigned long long>(info.oldSize),
                    static_cast<unsigned long long>(info.newSize), info.avgBlock, info.newCrc32);
        return 0;
    }

    std::wprintf(L"bad arguments\n");
    return 2;
}
