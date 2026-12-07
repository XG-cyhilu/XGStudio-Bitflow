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

#pragma once

#include <cstdint>
#include <memory>
#include <string>

// XGWATCH —— 目录监控（ReadDirectoryChangesW）
//
// 取向和 XGLOG / XGPROC 一致：
//   * 事件进有界队列，调用方 Poll 取，不注册回调；
//   * 队列满就丢新的并计数（Dropped()），绝不因为下游不读而卡住监听线程；
//   * 一个 Watcher 一条后台线程，Stop() 会真的把线程收掉。
//
// 只报告"变了"，不替调用方做防抖（编辑器保存一次可能来好几个 Modified）——
// 合并窗口是业务策略，放在 UI 层按时间窗口自己合并更合适。

namespace xgwatch {

enum class Action {
    Added,
    Removed,
    Modified,
    Renamed,
};

struct Event {
    Action action = Action::Modified;
    std::wstring path;      // 绝对路径；Renamed 时是改名后的路径
    std::wstring oldPath;   // 仅 Renamed 有值（改名前的绝对路径）
    bool isDir = false;     // Removed 时可能拿不到属性，按 false 报
    int64_t timeMs = 0;     // 本机时间戳（Unix epoch 毫秒）
};

struct Options {
    bool recursive = true;
    bool files = true;
    bool dirs = true;
    uint32_t bufferBytes = 64 * 1024;   // ReadDirectoryChangesW 的缓冲，溢出时事件会丢（看 Overflows）
    uint32_t queueCapacity = 4096;      // 事件队列上限，满了丢新的并计数
    // 空 = 全收。含 * 或 ? 时按文件名匹配（如 "*.json"）；否则按相对路径前缀匹配（如 "sub\\logs"）。
    // 大小写不敏感，'/' 与 '\\' 等价。
    std::wstring filter;
};

class Watcher {
public:
    Watcher();
    ~Watcher();
    Watcher(const Watcher&) = delete;
    Watcher& operator=(const Watcher&) = delete;

    // 目录必须已存在。失败时 err 带原因，返回 false。重复 Start 会先停掉旧的。
    bool Start(const std::wstring& dir, const Options& opt = Options{}, std::string* err = nullptr);

    // 取一条事件；timeoutMs=0 表示不等待。返回 false 表示暂时没有新事件（或已停止）。
    bool Poll(Event& out, uint32_t timeoutMs = 0);

    void Stop();
    bool Running() const;
    const std::wstring& Dir() const;

    uint64_t Dropped() const;     // 队列满丢掉的事件数
    uint64_t Overflows() const;   // 内核缓冲溢出次数（一次可能丢一批，Windows 会重发整批）

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 过滤规则本身，方便调用方用自己的逻辑复现同一口径（相对路径，'/' 视同 '\\'）。
bool MatchFilter(const std::wstring& filter, const std::wstring& relativePath);

} // namespace xgwatch
