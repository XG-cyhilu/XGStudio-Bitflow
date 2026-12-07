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

#include "xgwatch/xgwatch.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace xgwatch {
namespace {

void SetErr(std::string* err, const char* what) {
    if (!err) return;
    *err = what;
    DWORD e = GetLastError();
    if (e) {
        char buf[64];
        std::snprintf(buf, sizeof buf, " (win32=%lu)", static_cast<unsigned long>(e));
        *err += buf;
    }
}

// 长路径：接近 MAX_PATH 才补 `\\?\`，UNC 走 `\\?\UNC\`。
std::wstring Fix(const std::wstring& p) {
    if (p.empty() || p.size() < 248) return p;
    if (p.size() >= 4 && p[0] == L'\\' && p[1] == L'\\' && (p[2] == L'?' || p[2] == L'.')) return p;
    if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\') return L"\\\\?\\UNC\\" + p.substr(2);
    return L"\\\\?\\" + p;
}

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

wchar_t Lower(wchar_t c) {
    return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + 32) : c;
}

std::wstring LowerCopy(const std::wstring& s) {
    std::wstring o = s;
    for (auto& c : o) c = Lower(c);
    return o;
}

// 相对路径统一：'/' 视同 '\\'，去掉开头的分隔符与 "./"。
std::wstring NormalizeRel(const std::wstring& s) {
    std::wstring o;
    o.reserve(s.size());
    for (auto c : s) o.push_back(c == L'/' ? L'\\' : c);
    while (!o.empty() && o.front() == L'\\') o.erase(o.begin());
    while (o.size() >= 2 && o[0] == L'.' && o[1] == L'\\') o.erase(0, 2);
    while (!o.empty() && o.back() == L'\\') o.pop_back();
    return o;
}

bool WildMatch(const wchar_t* pat, const wchar_t* s) {
    while (*pat) {
        if (*pat == L'*') {
            while (*pat == L'*') ++pat;
            if (!*pat) return true;
            for (const wchar_t* t = s;; ++t) {
                if (WildMatch(pat, t)) return true;
                if (!*t) return false;
            }
        }
        if (!*s) return false;
        if (*pat == L'?') {
            ++pat;
            ++s;
            continue;
        }
        if (Lower(*pat) != Lower(*s)) return false;
        ++pat;
        ++s;
    }
    return *s == 0;
}

bool IsDirPath(const std::wstring& path, bool* known) {
    DWORD attr = GetFileAttributesW(Fix(path).c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        *known = false;
        return false;
    }
    *known = true;
    return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

} // namespace

bool MatchFilter(const std::wstring& filter, const std::wstring& relativePath) {
    if (filter.empty()) return true;
    std::wstring f = NormalizeRel(filter);
    std::wstring rel = NormalizeRel(relativePath);
    if (f.empty()) return true;

    if (f.find(L'*') != std::wstring::npos || f.find(L'?') != std::wstring::npos) {
        size_t slash = rel.find_last_of(L'\\');
        std::wstring name = slash == std::wstring::npos ? rel : rel.substr(slash + 1);
        return WildMatch(f.c_str(), name.c_str());
    }

    std::wstring lf = LowerCopy(f);
    std::wstring lr = LowerCopy(rel);
    if (lr.size() < lf.size() || lr.compare(0, lf.size(), lf) != 0) return false;
    if (lr.size() == lf.size()) return true;
    return lf.back() == L'\\' || lr[lf.size()] == L'\\';
}

struct Watcher::Impl {
    std::wstring root;
    Options opt;
    HANDLE dir = INVALID_HANDLE_VALUE;
    HANDLE stopEvt = nullptr;
    HANDLE readyEvt = nullptr;
    std::thread worker;

    std::mutex mu;
    std::condition_variable cv;
    std::deque<Event> q;

    std::atomic<uint64_t> dropped{ 0 };
    std::atomic<uint64_t> overflows{ 0 };
    std::atomic<bool> running{ false };

    // 记住见过的目录，删除事件拿不到属性时也能正确按 dirs/files 过滤。
    std::unordered_set<std::wstring> knownDirs;

    void Push(Event e) {
        {
            std::lock_guard<std::mutex> lk(mu);
            if (q.size() >= opt.queueCapacity) {
                dropped.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            q.push_back(std::move(e));
        }
        cv.notify_one();
    }

    void Loop();
};

void Watcher::Impl::Loop() {
    std::vector<BYTE> buf(opt.bufferBytes);
    HANDLE evt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    OVERLAPPED ov{};
    ov.hEvent = evt;

    const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                         FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE |
                         FILE_NOTIFY_CHANGE_CREATION;

    std::wstring pendingOld;
    bool pendingOldSeen = false;
    bool firstRead = true;

    while (running.load(std::memory_order_acquire)) {
        ResetEvent(evt);
        DWORD bytes = 0;
        BOOL ok = ReadDirectoryChangesW(dir, buf.data(), static_cast<DWORD>(buf.size()), opt.recursive,
                                        filter, &bytes, &ov, nullptr);
        if (firstRead) {
            // Start() 要等到这里才返回，避免"启动后立刻新建文件"被漏掉。
            SetEvent(readyEvt);
            firstRead = false;
        }
        if (!ok && GetLastError() != ERROR_IO_PENDING) {
            running.store(false, std::memory_order_release);
            cv.notify_all();
            break;
        }

        HANDLE waits[2] = { stopEvt, evt };
        DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (w == WAIT_OBJECT_0) {
            CancelIoEx(dir, &ov);
            WaitForSingleObject(evt, 2000);
            break;
        }
        if (w != WAIT_OBJECT_0 + 1) {
            running.store(false, std::memory_order_release);
            cv.notify_all();
            break;
        }

        if (!GetOverlappedResult(dir, &ov, &bytes, FALSE)) {
            if (GetLastError() == ERROR_OPERATION_ABORTED) break;
            running.store(false, std::memory_order_release);
            cv.notify_all();
            break;
        }
        // bytes == 0 表示内核缓冲溢出：Windows 会把整批事件重发，这里只记次数。
        if (bytes == 0) {
            overflows.fetch_add(1, std::memory_order_relaxed);
            continue;
        }

        const BYTE* p = buf.data();
        for (;;) {
            const FILE_NOTIFY_INFORMATION* fni = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(p);
            std::wstring rel(fni->FileName, fni->FileNameLength / sizeof(WCHAR));
            rel = NormalizeRel(rel);

            if (fni->Action == FILE_ACTION_RENAMED_OLD_NAME) {
                pendingOld = rel;
                pendingOldSeen = true;
            } else if (fni->Action == FILE_ACTION_RENAMED_NEW_NAME) {
                if (pendingOldSeen) {
                    if (MatchFilter(opt.filter, rel)) {
                        std::wstring abs = root + L"\\" + rel;
                        bool known = false;
                        bool isDir = IsDirPath(abs, &known);
                        if (isDir && known)
                            knownDirs.insert(LowerCopy(rel));
                        if ((isDir && opt.dirs) || (!isDir && opt.files)) {
                            Event e;
                            e.action = Action::Renamed;
                            e.path = abs;
                            e.oldPath = root + L"\\" + pendingOld;
                            e.isDir = isDir;
                            e.timeMs = NowMs();
                            Push(std::move(e));
                        }
                    }
                } else if (MatchFilter(opt.filter, rel)) {
                    // 老名字那条丢了，退化成 Added
                    std::wstring abs = root + L"\\" + rel;
                    bool known = false;
                    bool isDir = IsDirPath(abs, &known);
                    if (isDir && known) knownDirs.insert(LowerCopy(rel));
                    if ((isDir && opt.dirs) || (!isDir && opt.files)) {
                        Event e;
                        e.action = Action::Added;
                        e.path = abs;
                        e.isDir = isDir;
                        e.timeMs = NowMs();
                        Push(std::move(e));
                    }
                }
                pendingOldSeen = false;
            } else if (MatchFilter(opt.filter, rel)) {
                std::wstring abs = root + L"\\" + rel;
                bool known = false;
                bool isDir = false;
                if (fni->Action == FILE_ACTION_REMOVED) {
                    isDir = knownDirs.erase(LowerCopy(rel)) != 0;
                } else {
                    isDir = IsDirPath(abs, &known);
                    if (isDir && known) knownDirs.insert(LowerCopy(rel));
                }

                if ((isDir && opt.dirs) || (!isDir && opt.files)) {
                    Event e;
                    e.path = abs;
                    e.isDir = isDir;
                    e.timeMs = NowMs();
                    switch (fni->Action) {
                    case FILE_ACTION_ADDED: e.action = Action::Added; break;
                    case FILE_ACTION_REMOVED: e.action = Action::Removed; break;
                    case FILE_ACTION_MODIFIED: e.action = Action::Modified; break;
                    default: e.action = Action::Modified; break;
                    }
                    Push(std::move(e));
                }
            }

            if (fni->NextEntryOffset == 0) break;
            p += fni->NextEntryOffset;
        }
    }

    CloseHandle(evt);
}

Watcher::Watcher() : impl_(std::make_unique<Impl>()) {}

Watcher::~Watcher() {
    Stop();
}

bool Watcher::Start(const std::wstring& dir, const Options& opt, std::string* err) {
    Stop();

    if (dir.empty()) {
        if (err) *err = "empty directory path";
        return false;
    }

    wchar_t full[MAX_PATH * 2] = {};
    if (GetFullPathNameW(dir.c_str(), static_cast<DWORD>(sizeof(full) / sizeof(full[0])), full, nullptr) == 0) {
        SetErr(err, "GetFullPathNameW failed");
        return false;
    }
    std::wstring root = full;
    while (root.size() > 3 && root.back() == L'\\') root.pop_back();

    DWORD attr = GetFileAttributesW(Fix(root).c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        SetErr(err, "directory not found");
        return false;
    }

    impl_->root = root;
    impl_->opt = opt;
    if (impl_->opt.bufferBytes < 4096) impl_->opt.bufferBytes = 4096;
    if (impl_->opt.bufferBytes > (1u << 20)) impl_->opt.bufferBytes = 1u << 20;
    if (impl_->opt.queueCapacity == 0) impl_->opt.queueCapacity = 1;

    impl_->dir = CreateFileW(Fix(root).c_str(), FILE_LIST_DIRECTORY,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                             OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (impl_->dir == INVALID_HANDLE_VALUE) {
        SetErr(err, "open directory failed");
        return false;
    }

    impl_->stopEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    impl_->readyEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->stopEvt || !impl_->readyEvt) {
        SetErr(err, "CreateEventW failed");
        CloseHandle(impl_->dir);
        impl_->dir = INVALID_HANDLE_VALUE;
        if (impl_->stopEvt) CloseHandle(impl_->stopEvt);
        if (impl_->readyEvt) CloseHandle(impl_->readyEvt);
        impl_->stopEvt = impl_->readyEvt = nullptr;
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->q.clear();
    }
    impl_->knownDirs.clear();
    impl_->dropped.store(0, std::memory_order_relaxed);
    impl_->overflows.store(0, std::memory_order_relaxed);
    impl_->running.store(true, std::memory_order_release);
    impl_->worker = std::thread([this] { impl_->Loop(); });
    // 等第一次 ReadDirectoryChangesW 真正挂上，再对调用方说"开始监控了"。
    if (WaitForSingleObject(impl_->readyEvt, 5000) != WAIT_OBJECT_0 ||
        !impl_->running.load(std::memory_order_acquire)) {
        if (err) *err = "watch thread failed to start";
        Stop();
        return false;
    }
    return true;
}

bool Watcher::Poll(Event& out, uint32_t timeoutMs) {
    std::unique_lock<std::mutex> lk(impl_->mu);
    if (impl_->q.empty() && timeoutMs > 0) {
        impl_->cv.wait_for(lk, std::chrono::milliseconds(timeoutMs),
                           [this] { return !impl_->q.empty() || !impl_->running.load(std::memory_order_acquire); });
    }
    if (impl_->q.empty()) return false;
    out = std::move(impl_->q.front());
    impl_->q.pop_front();
    return true;
}

void Watcher::Stop() {
    impl_->running.store(false, std::memory_order_release);
    if (impl_->stopEvt) SetEvent(impl_->stopEvt);
    impl_->cv.notify_all();
    if (impl_->worker.joinable()) impl_->worker.join();
    if (impl_->dir != INVALID_HANDLE_VALUE) {
        CloseHandle(impl_->dir);
        impl_->dir = INVALID_HANDLE_VALUE;
    }
    if (impl_->stopEvt) {
        CloseHandle(impl_->stopEvt);
        impl_->stopEvt = nullptr;
    }
    if (impl_->readyEvt) {
        CloseHandle(impl_->readyEvt);
        impl_->readyEvt = nullptr;
    }
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->q.clear();
}

bool Watcher::Running() const {
    return impl_->running.load(std::memory_order_acquire);
}

const std::wstring& Watcher::Dir() const {
    return impl_->root;
}

uint64_t Watcher::Dropped() const {
    return impl_->dropped.load(std::memory_order_relaxed);
}

uint64_t Watcher::Overflows() const {
    return impl_->overflows.load(std::memory_order_relaxed);
}

} // namespace xgwatch
