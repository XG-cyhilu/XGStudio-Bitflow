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

#include <atomic>
#include <cstdint>
#include <string>

// XGPATCH —— 二进制差量（old → patch → new）
//
// 不是 bsdiff：用内容定义分块（CDC，滚动 gear 哈希找边界）把新旧文件切块，
// 旧文件建 "块哈希 → 偏移" 索引，新文件逐块查表；命中就写 COPY，没命中就攒成 LITERAL。
// 插入/删除一段不会把后面所有块整体错位——这是 CDC 相对固定分块的核心好处。
//
// 取向与其它模块一致：同步接口（要后台就丢给 XGTHREAD::Pool）、无回调、
// 进度用原子计数让 UI 自己读、落盘走 `.tmp` + MoveFileEx 原子替换。

namespace xgpatch {

struct MakeOptions {
    // 分块参数。avgBlock 会向下取最近的 2 的幂；min/max 不合法时自动收敛。
    uint32_t minBlock = 16 * 1024;
    uint32_t avgBlock = 64 * 1024;
    uint32_t maxBlock = 256 * 1024;
};

struct ApplyOptions {
    // true = 写完后校验 newSize 与头部 CRC32，不符就删临时文件、不覆盖目标。
    bool verify = true;
};

struct Progress {
    std::atomic<uint64_t> bytesDone{ 0 };
    std::atomic<uint64_t> bytesTotal{ 0 };

    void Reset() {
        bytesDone = 0;
        bytesTotal = 0;
    }
};

struct Stats {
    uint64_t oldBytes = 0;
    uint64_t newBytes = 0;
    uint64_t patchBytes = 0;
    uint64_t copiedBytes = 0;    // 来自旧文件的字节（COPY）
    uint64_t literalBytes = 0;   // 补丁里原样携带的字节（LITERAL）
    uint32_t copyOps = 0;
    uint32_t literalOps = 0;
};

struct Info {
    uint64_t oldSize = 0;
    uint64_t newSize = 0;
    uint32_t avgBlock = 0;       // 生成补丁时用的平均块大小（诊断用）
    uint32_t newCrc32 = 0;       // 目标文件整文件 CRC32
};

// 只读补丁头，UI 可以先展示"要下多大、补出来多大"再决定是否 Apply。
bool Inspect(const std::wstring& patchPath, Info& out, std::string* err = nullptr);

// 生成补丁：读 old/new，写 patchPath（先 `.xgp.tmp` 再改名）。
bool Make(const std::wstring& oldPath, const std::wstring& newPath, const std::wstring& patchPath,
          const MakeOptions& opt = MakeOptions{}, Stats* stats = nullptr, Progress* progress = nullptr,
          std::string* err = nullptr);

// 应用补丁：读 old/patch，写 newPath（先 `.xgp.tmp` 再改名；newPath 可以与 oldPath 相同）。
bool Apply(const std::wstring& oldPath, const std::wstring& patchPath, const std::wstring& newPath,
           const ApplyOptions& opt = ApplyOptions{}, Stats* stats = nullptr, Progress* progress = nullptr,
           std::string* err = nullptr);

} // namespace xgpatch
