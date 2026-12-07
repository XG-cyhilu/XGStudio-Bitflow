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

#include "xgpatch/xgpatch.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <functional>
#include <unordered_map>
#include <vector>

namespace xgpatch {
namespace {

constexpr uint32_t kHeaderBytes = 36;
constexpr char kMagic[8] = { 'X', 'G', 'P', 'A', 'T', 'C', 'H', '1' };
constexpr uint8_t kOpEnd = 0;
constexpr uint8_t kOpCopy = 1;
constexpr uint8_t kOpLiteral = 2;
constexpr size_t kIoBlock = 1u << 20;        // 读写旧文件/补丁的块
constexpr size_t kLiteralFlush = 4u << 20;   // 未匹配字节攒到 4MB 再写一条 LITERAL
constexpr uint32_t kMaxCandidates = 32;      // 同一哈希最多比较这么多候选，防病态放大

void MsgErr(std::string* err, const char* msg) {
    if (err) *err = msg;
}

void WinErr(std::string* err, const char* stage) {
    if (!err) return;
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s (win32=%lu)", stage, static_cast<unsigned long>(GetLastError()));
    *err = buf;
}

std::wstring Fix(const std::wstring& p) {
    if (p.empty() || p.size() < 248) return p;
    if (p.size() >= 4 && p[0] == L'\\' && p[1] == L'\\' && (p[2] == L'?' || p[2] == L'.')) return p;
    if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\') return L"\\\\?\\UNC\\" + p.substr(2);
    return L"\\\\?\\" + p;
}

uint32_t Rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t Rd64(const uint8_t* p) {
    return static_cast<uint64_t>(Rd32(p)) | (static_cast<uint64_t>(Rd32(p + 4)) << 32);
}

void Wr32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v);
    p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16);
    p[3] = static_cast<uint8_t>(v >> 24);
}

void Wr64(uint8_t* p, uint64_t v) {
    Wr32(p, static_cast<uint32_t>(v));
    Wr32(p + 4, static_cast<uint32_t>(v >> 32));
}

// ---------------- CRC32（补丁头与整文件校验） ----------------

const std::array<uint32_t, 256>& CrcTable() {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    return table;
}

uint32_t CrcUpdate(uint32_t crc, const void* data, size_t len) {
    const uint32_t* t = CrcTable().data();
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = crc;
    for (size_t i = 0; i < len; ++i) c = t[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}

// ---------------- 文件 ----------------

class FileReader {
public:
    FileReader() = default;
    ~FileReader() { Close(); }
    FileReader(const FileReader&) = delete;
    FileReader& operator=(const FileReader&) = delete;

    bool Open(const std::wstring& path, std::string* err) {
        Close();
        h_ = CreateFileW(Fix(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_RANDOM_ACCESS, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) {
            WinErr(err, "open source failed");
            return false;
        }
        LARGE_INTEGER sz{};
        if (!GetFileSizeEx(h_, &sz) || sz.QuadPart < 0) {
            WinErr(err, "get file size failed");
            Close();
            return false;
        }
        size_ = static_cast<uint64_t>(sz.QuadPart);
        return true;
    }

    void Close() {
        if (h_ != INVALID_HANDLE_VALUE) {
            CloseHandle(h_);
            h_ = INVALID_HANDLE_VALUE;
        }
        pos_ = len_ = 0;
        eof_ = false;
    }

    HANDLE Handle() const { return h_; }
    uint64_t Size() const { return size_; }

    bool ReadByte(uint8_t& b) {
        if (pos_ == len_ && !Fill()) return false;
        b = buf_[pos_++];
        return true;
    }

    bool ReadExact(void* dst, size_t n) {
        uint8_t* out = static_cast<uint8_t*>(dst);
        size_t done = 0;
        while (done < n) {
            if (pos_ == len_ && !Fill()) return false;
            size_t take = std::min(n - done, len_ - pos_);
            std::memcpy(out + done, buf_.data() + pos_, take);
            pos_ += take;
            done += take;
        }
        return true;
    }

    bool HasMore() {
        if (pos_ < len_) return true;
        return Fill();
    }

private:
    bool Fill() {
        if (eof_) return false;
        DWORD got = 0;
        if (!ReadFile(h_, buf_.data(), static_cast<DWORD>(buf_.size()), &got, nullptr) || got == 0) {
            eof_ = true;
            return false;
        }
        len_ = got;
        pos_ = 0;
        return true;
    }

    HANDLE h_ = INVALID_HANDLE_VALUE;
    uint64_t size_ = 0;
    std::array<uint8_t, 64 * 1024> buf_{};
    size_t pos_ = 0;
    size_t len_ = 0;
    bool eof_ = false;
};

class FileWriter {
public:
    FileWriter() = default;
    ~FileWriter() { Close(); }
    FileWriter(const FileWriter&) = delete;
    FileWriter& operator=(const FileWriter&) = delete;

    bool Create(const std::wstring& path, std::string* err) {
        Close();
        h_ = CreateFileW(Fix(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h_ == INVALID_HANDLE_VALUE) {
            WinErr(err, "create file failed");
            return false;
        }
        return true;
    }

    void Close() {
        if (h_ != INVALID_HANDLE_VALUE) {
            CloseHandle(h_);
            h_ = INVALID_HANDLE_VALUE;
        }
    }

    HANDLE Handle() const { return h_; }
    bool Valid() const { return h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

bool WriteAll(HANDLE h, const void* data, size_t len, std::string* err) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    size_t done = 0;
    while (done < len) {
        DWORD want = static_cast<DWORD>(std::min<size_t>(len - done, kIoBlock));
        DWORD wrote = 0;
        if (!WriteFile(h, p + done, want, &wrote, nullptr) || wrote == 0) {
            WinErr(err, "write file failed");
            return false;
        }
        done += wrote;
    }
    return true;
}

bool WriteVarint(HANDLE h, uint64_t v, std::string* err) {
    uint8_t buf[10];
    size_t n = 0;
    do {
        uint8_t b = static_cast<uint8_t>(v & 0x7F);
        v >>= 7;
        if (v) b |= 0x80;
        buf[n++] = b;
    } while (v);
    return WriteAll(h, buf, n, err);
}

bool ReadVarint(FileReader& r, uint64_t& v, std::string* err) {
    v = 0;
    uint64_t shift = 0;
    for (int i = 0; i < 10; ++i) {
        uint8_t b = 0;
        if (!r.ReadByte(b)) {
            MsgErr(err, "truncated varint");
            return false;
        }
        if (shift >= 64 || (shift == 63 && (b & 0x7E) != 0)) {
            MsgErr(err, "varint overflow");
            return false;
        }
        v |= static_cast<uint64_t>(b & 0x7F) << shift;
        if (!(b & 0x80)) return true;
        shift += 7;
    }
    MsgErr(err, "varint too long");
    return false;
}

bool ReadOldAt(HANDLE h, uint64_t offset, uint64_t len, std::vector<uint8_t>& out, std::string* err) {
    out.resize(static_cast<size_t>(len));
    LARGE_INTEGER li{};
    li.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) {
        WinErr(err, "seek old file failed");
        return false;
    }
    size_t done = 0;
    while (done < out.size()) {
        DWORD want = static_cast<DWORD>(std::min<size_t>(out.size() - done, kIoBlock));
        DWORD got = 0;
        if (!ReadFile(h, out.data() + done, want, &got, nullptr) || got == 0) {
            WinErr(err, "read old file failed");
            return false;
        }
        done += got;
    }
    return true;
}

struct TempGuard {
    std::wstring path;
    bool keep = false;
    ~TempGuard() {
        if (!keep && !path.empty()) DeleteFileW(Fix(path).c_str());
    }
};

uint64_t FileSizeOrZero(const std::wstring& path) {
    HANDLE h = CreateFileW(Fix(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz{};
    uint64_t r = GetFileSizeEx(h, &sz) && sz.QuadPart > 0 ? static_cast<uint64_t>(sz.QuadPart) : 0;
    CloseHandle(h);
    return r;
}

// ---------------- CDC 分块 ----------------

const std::array<uint64_t, 256>& GearTable() {
    static const std::array<uint64_t, 256> table = [] {
        std::array<uint64_t, 256> t{};
        uint64_t s = 0x9E3779B97F4A7C15ull;
        for (uint32_t i = 0; i < 256; ++i) {
            s += 0x9E3779B97F4A7C15ull;
            uint64_t z = s;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            t[i] = z ^ (z >> 31);
        }
        return t;
    }();
    return table;
}

struct ChunkParams {
    uint32_t minLen = 16 * 1024;
    uint32_t avgLen = 64 * 1024;
    uint32_t maxLen = 256 * 1024;
    uint64_t mask = 0;
};

uint32_t Pow2Floor(uint32_t v) {
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return (v >> 1) + 1;
}

ChunkParams Normalize(const MakeOptions& opt) {
    ChunkParams p;
    uint32_t avg = Pow2Floor(std::clamp<uint32_t>(opt.avgBlock, 1024, 4u << 20));
    p.avgLen = avg;
    p.minLen = std::clamp<uint32_t>(opt.minBlock, 256, avg);
    p.maxLen = std::clamp<uint32_t>(opt.maxBlock, avg, avg * 16);
    p.mask = static_cast<uint64_t>(avg) - 1;
    return p;
}

// 逐字节切块，cb(offset, bytes, hash) 返回 false 中止。bytes 只在回调期间有效。
bool ChunkFile(FileReader& r, const ChunkParams& p,
               const std::function<bool(uint64_t, std::vector<uint8_t>&, uint64_t)>& cb, std::string* err) {
    const std::array<uint64_t, 256>& gear = GearTable();
    std::vector<uint8_t> cur;
    cur.reserve(p.maxLen);
    uint64_t off = 0;
    uint64_t h = 0;
    uint8_t b = 0;
    while (r.ReadByte(b)) {
        cur.push_back(b);
        h = (h << 1) + gear[b];
        if (cur.size() >= p.maxLen || (cur.size() >= p.minLen && (h & p.mask) == 0)) {
            if (!cb(off, cur, h)) {
                MsgErr(err, "chunk callback aborted");
                return false;
            }
            off += cur.size();
            cur.clear();
            h = 0;
        }
    }
    if (!cur.empty()) {
        if (!cb(off, cur, h)) {
            MsgErr(err, "chunk callback aborted");
            return false;
        }
        off += cur.size();
    }
    if (off != r.Size()) {
        MsgErr(err, "source read stopped early");
        return false;
    }
    return true;
}

// ---------------- 头部 ----------------

bool WriteHeader(HANDLE h, const Info& info, std::string* err) {
    uint8_t b[kHeaderBytes] = {};
    std::memcpy(b, kMagic, 8);
    Wr64(b + 8, info.oldSize);
    Wr64(b + 16, info.newSize);
    Wr32(b + 24, info.avgBlock);
    Wr32(b + 28, info.newCrc32);
    Wr32(b + 32, CrcUpdate(0xFFFFFFFFu, b, 32) ^ 0xFFFFFFFFu);
    return WriteAll(h, b, sizeof b, err);
}

bool ReadHeader(FileReader& r, Info& info, std::string* err) {
    uint8_t b[kHeaderBytes] = {};
    if (!r.ReadExact(b, sizeof b)) {
        MsgErr(err, "patch is too small");
        return false;
    }
    if (std::memcmp(b, kMagic, 8) != 0) {
        MsgErr(err, "bad patch magic");
        return false;
    }
    uint32_t hcrc = CrcUpdate(0xFFFFFFFFu, b, 32) ^ 0xFFFFFFFFu;
    if (hcrc != Rd32(b + 32)) {
        MsgErr(err, "patch header corrupted");
        return false;
    }
    info.oldSize = Rd64(b + 8);
    info.newSize = Rd64(b + 16);
    info.avgBlock = Rd32(b + 24);
    info.newCrc32 = Rd32(b + 28);
    if (info.oldSize > (1ull << 56) || info.newSize > (1ull << 56)) {
        MsgErr(err, "patch header sizes are out of range");
        return false;
    }
    if (info.avgBlock < 256 || info.avgBlock > (4u << 20)) {
        MsgErr(err, "patch header block size is out of range");
        return false;
    }
    return true;
}

} // namespace

bool Inspect(const std::wstring& patchPath, Info& out, std::string* err) {
    FileReader r;
    if (!r.Open(patchPath, err)) return false;
    return ReadHeader(r, out, err);
}

bool Make(const std::wstring& oldPath, const std::wstring& newPath, const std::wstring& patchPath,
          const MakeOptions& opt, Stats* stats, Progress* progress, std::string* err) {
    if (oldPath.empty() || newPath.empty() || patchPath.empty()) {
        MsgErr(err, "empty path");
        return false;
    }

    FileReader oldFile;
    FileReader newFile;
    if (!oldFile.Open(oldPath, err)) return false;
    if (!newFile.Open(newPath, err)) return false;

    const ChunkParams cp = Normalize(opt);
    Stats st;
    st.oldBytes = oldFile.Size();
    st.newBytes = newFile.Size();

    std::wstring tmpPath = patchPath + L".xgp.tmp";
    TempGuard guard{ tmpPath };
    FileWriter out;
    if (!out.Create(tmpPath, err)) return false;

    // 先占位头部，扫完新文件再回填（newSize / CRC 只有读完才知道）。
    uint8_t zeros[kHeaderBytes] = {};
    if (!WriteAll(out.Handle(), zeros, sizeof zeros, err)) return false;

    uint64_t total = st.oldBytes + st.newBytes;
    uint64_t done = 0;
    if (progress) {
        progress->bytesDone.store(0);
        progress->bytesTotal.store(total);
    }

    // 旧文件建 "块哈希 → 偏移" 索引。CDC 只依赖内容，插入/删除不会整体错位。
    std::unordered_map<uint64_t, std::vector<std::pair<uint64_t, uint32_t>>> index;
    index.reserve(static_cast<size_t>(st.oldBytes / cp.avgLen + 16));
    if (!ChunkFile(oldFile, cp, [&](uint64_t, std::vector<uint8_t>& bytes, uint64_t hash) {
            index[hash].push_back({ done, static_cast<uint32_t>(bytes.size()) });
            done += bytes.size();
            if (progress) progress->bytesDone.store(done);
            return true;
        }, err)) {
        return false;
    }

    // 新文件逐块查表：命中写 COPY，未命中攒 LITERAL。
    std::vector<uint8_t> literal;
    literal.reserve(kLiteralFlush);
    uint32_t newCrc = 0xFFFFFFFFu;
    std::vector<uint8_t> candidate;
    uint8_t opCopy = kOpCopy;
    uint8_t opLiteral = kOpLiteral;
    uint8_t opEnd = kOpEnd;

    auto flushLiteral = [&]() -> bool {
        if (literal.empty()) return true;
        if (!WriteAll(out.Handle(), &opLiteral, 1, err)) return false;
        if (!WriteVarint(out.Handle(), literal.size(), err)) return false;
        if (!WriteAll(out.Handle(), literal.data(), literal.size(), err)) return false;
        st.literalBytes += literal.size();
        ++st.literalOps;
        literal.clear();
        return true;
    };

    if (!ChunkFile(newFile, cp, [&](uint64_t, std::vector<uint8_t>& bytes, uint64_t hash) {
            newCrc = CrcUpdate(newCrc, bytes.data(), bytes.size());
            done += bytes.size();
            if (progress) progress->bytesDone.store(done);

            auto it = index.find(hash);
            if (it != index.end()) {
                uint32_t tried = 0;
                for (const auto& ref : it->second) {
                    if (ref.second != bytes.size()) continue;
                    if (++tried > kMaxCandidates) break;
                    if (!ReadOldAt(oldFile.Handle(), ref.first, ref.second, candidate, err)) return false;
                    if (std::memcmp(candidate.data(), bytes.data(), bytes.size()) == 0) {
                        if (!flushLiteral()) return false;
                        if (!WriteAll(out.Handle(), &opCopy, 1, err)) return false;
                        if (!WriteVarint(out.Handle(), ref.first, err) ||
                            !WriteVarint(out.Handle(), ref.second, err)) return false;
                        st.copiedBytes += ref.second;
                        ++st.copyOps;
                        return true;
                    }
                }
            }

            literal.insert(literal.end(), bytes.begin(), bytes.end());
            if (literal.size() >= kLiteralFlush && !flushLiteral()) return false;
            return true;
        }, err)) {
        return false;
    }

    if (!flushLiteral()) return false;
    if (!WriteAll(out.Handle(), &opEnd, 1, err)) return false;

    Info info;
    info.oldSize = st.oldBytes;
    info.newSize = st.newBytes;
    info.avgBlock = cp.avgLen;
    info.newCrc32 = newCrc ^ 0xFFFFFFFFu;

    LARGE_INTEGER zero{};
    if (!SetFilePointerEx(out.Handle(), zero, nullptr, FILE_BEGIN)) {
        WinErr(err, "seek patch failed");
        return false;
    }
    if (!WriteHeader(out.Handle(), info, err)) return false;
    if (!FlushFileBuffers(out.Handle())) {
        WinErr(err, "flush patch failed");
        return false;
    }
    out.Close();

    st.patchBytes = FileSizeOrZero(tmpPath);
    if (!MoveFileExW(Fix(tmpPath).c_str(), Fix(patchPath).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        WinErr(err, "replace patch failed");
        return false;
    }
    guard.keep = true;

    if (stats) *stats = st;
    if (progress) progress->bytesDone.store(total);
    return true;
}

bool Apply(const std::wstring& oldPath, const std::wstring& patchPath, const std::wstring& newPath,
           const ApplyOptions& opt, Stats* stats, Progress* progress, std::string* err) {
    if (oldPath.empty() || patchPath.empty() || newPath.empty()) {
        MsgErr(err, "empty path");
        return false;
    }

    FileReader patch;
    if (!patch.Open(patchPath, err)) return false;
    Info info;
    if (!ReadHeader(patch, info, err)) return false;

    FileReader oldFile;
    if (!oldFile.Open(oldPath, err)) return false;
    if (oldFile.Size() != info.oldSize) {
        MsgErr(err, "old file size does not match the patch");
        return false;
    }

    Stats st;
    st.oldBytes = info.oldSize;
    st.newBytes = info.newSize;
    st.patchBytes = patch.Size();

    std::wstring tmpPath = newPath + L".xgp.tmp";
    TempGuard guard{ tmpPath };
    FileWriter out;
    if (!out.Create(tmpPath, err)) return false;

    if (progress) {
        progress->bytesDone.store(0);
        progress->bytesTotal.store(info.newSize);
    }

    uint64_t written = 0;
    uint32_t crc = 0xFFFFFFFFu;
    std::vector<uint8_t> buf;
    bool ok = true;

    while (ok) {
        uint8_t op = 0;
        if (!patch.ReadByte(op)) {
            MsgErr(err, "patch ended without END op");
            ok = false;
            break;
        }
        if (op == kOpEnd) break;

        if (op == kOpCopy) {
            uint64_t off = 0;
            uint64_t len = 0;
            if (!ReadVarint(patch, off, err) || !ReadVarint(patch, len, err)) {
                ok = false;
                break;
            }
            if (off > info.oldSize || len > info.oldSize - off || len > info.newSize - written) {
                MsgErr(err, "COPY out of range");
                ok = false;
                break;
            }
            uint64_t left = len;
            while (left) {
                uint64_t take = std::min<uint64_t>(left, 4u << 20);
                if (!ReadOldAt(oldFile.Handle(), off + (len - left), take, buf, err)) {
                    ok = false;
                    break;
                }
                if (!WriteAll(out.Handle(), buf.data(), buf.size(), err)) {
                    ok = false;
                    break;
                }
                crc = CrcUpdate(crc, buf.data(), buf.size());
                left -= take;
                written += take;
                if (progress) progress->bytesDone.store(written);
            }
            if (!ok) break;
            st.copiedBytes += len;
            ++st.copyOps;
        } else if (op == kOpLiteral) {
            uint64_t len = 0;
            if (!ReadVarint(patch, len, err)) {
                ok = false;
                break;
            }
            if (len > info.newSize - written) {
                MsgErr(err, "LITERAL out of range");
                ok = false;
                break;
            }
            uint64_t left = len;
            while (left) {
                uint64_t take = std::min<uint64_t>(left, kIoBlock);
                buf.resize(static_cast<size_t>(take));
                if (!patch.ReadExact(buf.data(), buf.size())) {
                    MsgErr(err, "truncated LITERAL");
                    ok = false;
                    break;
                }
                if (!WriteAll(out.Handle(), buf.data(), buf.size(), err)) {
                    ok = false;
                    break;
                }
                crc = CrcUpdate(crc, buf.data(), buf.size());
                left -= take;
                written += take;
                if (progress) progress->bytesDone.store(written);
            }
            if (!ok) break;
            st.literalBytes += len;
            ++st.literalOps;
        } else {
            MsgErr(err, "unknown patch op");
            ok = false;
            break;
        }
    }

    if (ok) {
        if (written != info.newSize) {
            MsgErr(err, "patched size mismatch");
            ok = false;
        } else if (opt.verify && (crc ^ 0xFFFFFFFFu) != info.newCrc32) {
            MsgErr(err, "patched CRC mismatch");
            ok = false;
        } else if (patch.HasMore()) {
            MsgErr(err, "trailing bytes after END");
            ok = false;
        }
    }
    if (!ok) return false;

    // 同路径应用时要替换 old，先把旧文件的句柄关掉，避免共享冲突。
    oldFile.Close();

    if (!FlushFileBuffers(out.Handle())) {
        WinErr(err, "flush patched file failed");
        return false;
    }
    out.Close();

    if (!MoveFileExW(Fix(tmpPath).c_str(), Fix(newPath).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        WinErr(err, "replace patched file failed");
        return false;
    }
    guard.keep = true;

    if (stats) *stats = st;
    if (progress) progress->bytesDone.store(written);
    return true;
}

} // namespace xgpatch
