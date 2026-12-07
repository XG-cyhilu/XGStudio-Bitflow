// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 XG Studio

#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <string>
#include <thread>

// ConPTY 会话：一端接伪控制台，另一端把字节流交给调用方。
class ConPty {
public:
    using Sink = std::function<void(const char* data, size_t size)>;

    ConPty() = default;
    ~ConPty();

    bool Start(const std::wstring& commandLine, const std::wstring& cwd, short cols, short rows, Sink sink,
               std::string* error = nullptr);
    void Write(const char* data, size_t size);
    void Resize(short cols, short rows);
    void Stop();

    bool Alive() const { return alive_.load(); }
    DWORD Pid() const { return pid_; }
    short Cols() const { return cols_; }
    short Rows() const { return rows_; }

private:
    void ReadLoop();

    HPCON hpc_ = nullptr;
    HANDLE in_ = nullptr;      // 我们写入，pty 读出
    HANDLE out_ = nullptr;     // pty 写入，我们读出
    HANDLE process_ = nullptr;
    DWORD pid_ = 0;
    short cols_ = 80;
    short rows_ = 24;
    std::atomic<bool> alive_{ false };
    std::atomic<bool> stopping_{ false };
    std::thread reader_;
    Sink sink_;
};

std::string Base64Encode(const char* data, size_t size);