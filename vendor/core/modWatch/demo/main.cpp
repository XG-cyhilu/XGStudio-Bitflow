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

// xgwatch_demo <目录> [秒数] [过滤]
//   例：xgwatch_demo D:\tmp\mods 10 "*.json"

#include "xgwatch/xgwatch.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

const wchar_t* ActionName(xgwatch::Action a) {
    switch (a) {
    case xgwatch::Action::Added: return L"Added";
    case xgwatch::Action::Removed: return L"Removed";
    case xgwatch::Action::Modified: return L"Modified";
    case xgwatch::Action::Renamed: return L"Renamed";
    }
    return L"?";
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);

    std::wstring dir = argc > 1 ? argv[1] : L".";
    int seconds = argc > 2 ? _wtoi(argv[2]) : 10;
    if (seconds <= 0) seconds = 10;

    xgwatch::Options opt;
    opt.recursive = true;
    if (argc > 3) opt.filter = argv[3];

    xgwatch::Watcher w;
    std::string err;
    if (!w.Start(dir, opt, &err)) {
        std::printf("start failed: %s\n", err.c_str());
        return 1;
    }
    std::wprintf(L"watching %s for %d s ...\n", w.Dir().c_str(), seconds);

    DWORD start = GetTickCount();
    xgwatch::Event ev;
    while (GetTickCount() - start < static_cast<DWORD>(seconds) * 1000) {
        if (w.Poll(ev, 200)) {
            std::wprintf(L"%-8s %s%s (%lld ms)\n", ActionName(ev.action), ev.path.c_str(),
                         ev.action == xgwatch::Action::Renamed ? (L" <- " + ev.oldPath).c_str() : L"",
                         static_cast<long long>(ev.timeMs));
        }
    }

    w.Stop();
    std::printf("dropped=%llu overflows=%llu\n", static_cast<unsigned long long>(w.Dropped()),
                static_cast<unsigned long long>(w.Overflows()));
    return 0;
}
