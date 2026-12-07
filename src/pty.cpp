// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 XG Studio

#include "pty.h"

#include <consoleapi.h>

#include <cstdio>
#include <vector>

namespace {

const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Hex(DWORD v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08lX", (unsigned long)v);
    return buf;
}

} // namespace

std::string Base64Encode(const char* data, size_t size) {
    std::string out;
    out.reserve(((size + 2) / 3) * 4);
    const unsigned char* p = reinterpret_cast<const unsigned char*>(data);
    size_t i = 0;
    for (; i + 2 < size; i += 3) {
        unsigned v = (unsigned(p[i]) << 16) | (unsigned(p[i + 1]) << 8) | unsigned(p[i + 2]);
        out.push_back(kAlphabet[(v >> 18) & 63]);
        out.push_back(kAlphabet[(v >> 12) & 63]);
        out.push_back(kAlphabet[(v >> 6) & 63]);
        out.push_back(kAlphabet[v & 63]);
    }
    if (i + 1 == size) {
        unsigned v = unsigned(p[i]) << 16;
        out.push_back(kAlphabet[(v >> 18) & 63]);
        out.push_back(kAlphabet[(v >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == size) {
        unsigned v = (unsigned(p[i]) << 16) | (unsigned(p[i + 1]) << 8);
        out.push_back(kAlphabet[(v >> 18) & 63]);
        out.push_back(kAlphabet[(v >> 12) & 63]);
        out.push_back(kAlphabet[(v >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

ConPty::~ConPty() {
    Stop();
}

bool ConPty::Start(const std::wstring& commandLine, const std::wstring& cwd, short cols, short rows, Sink sink,
                   std::string* error) {
    if (alive_.load()) return false;

    cols_ = cols > 0 ? cols : 80;
    rows_ = rows > 0 ? rows : 24;
    sink_ = std::move(sink);

    SECURITY_ATTRIBUTES sa{ sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE };
    HANDLE ptyInRead = nullptr, ptyInWrite = nullptr;
    HANDLE ptyOutRead = nullptr, ptyOutWrite = nullptr;
    if (!CreatePipe(&ptyInRead, &ptyInWrite, &sa, 0)) {
        if (error) *error = "CreatePipe(in) failed " + Hex(GetLastError());
        return false;
    }
    if (!CreatePipe(&ptyOutRead, &ptyOutWrite, &sa, 0)) {
        if (error) *error = "CreatePipe(out) failed " + Hex(GetLastError());
        CloseHandle(ptyInRead);
        CloseHandle(ptyInWrite);
        return false;
    }

    COORD size{ cols_, rows_ };
    HRESULT hr = CreatePseudoConsole(size, ptyInRead, ptyOutWrite, 0, &hpc_);
    CloseHandle(ptyInRead);
    CloseHandle(ptyOutWrite);
    if (FAILED(hr)) {
        if (error) *error = "CreatePseudoConsole failed " + Hex(DWORD(hr));
        CloseHandle(ptyInWrite);
        CloseHandle(ptyOutRead);
        return false;
    }

    in_ = ptyInWrite;
    out_ = ptyOutRead;

    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<char> attrBuf(attrSize);
    auto attr = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    if (!InitializeProcThreadAttributeList(attr, 1, 0, &attrSize)) {
        if (error) *error = "InitializeProcThreadAttributeList failed " + Hex(GetLastError());
        Stop();
        return false;
    }
    if (!UpdateProcThreadAttribute(attr, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, hpc_, sizeof(hpc_),
                                   nullptr, nullptr)) {
        if (error) *error = "UpdateProcThreadAttribute failed " + Hex(GetLastError());
        DeleteProcThreadAttributeList(attr);
        Stop();
        return false;
    }

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.lpAttributeList = attr;
    PROCESS_INFORMATION pi{};

    std::wstring cmd = commandLine;
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                             EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, nullptr,
                             cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attr);

    if (!ok) {
        if (error) *error = "CreateProcessW(\"" + std::string(commandLine.begin(), commandLine.end()) +
                             "\") failed " + Hex(GetLastError());
        Stop();
        return false;
    }

    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    pid_ = pi.dwProcessId;
    alive_.store(true);
    stopping_.store(false);
    reader_ = std::thread(&ConPty::ReadLoop, this);
    return true;
}

void ConPty::ReadLoop() {
    std::vector<char> buf(8192);
    for (;;) {
        DWORD got = 0;
        BOOL ok = ReadFile(out_, buf.data(), DWORD(buf.size()), &got, nullptr);
        if (!ok || got == 0) break;
        if (sink_) sink_(buf.data(), got);
    }
    alive_.store(false);
}

void ConPty::Write(const char* data, size_t size) {
    if (!in_ || size == 0) return;
    DWORD written = 0;
    WriteFile(in_, data, DWORD(size), &written, nullptr);
}

void ConPty::Resize(short cols, short rows) {
    if (!hpc_ || cols <= 0 || rows <= 0) return;
    cols_ = cols;
    rows_ = rows;
    ResizePseudoConsole(hpc_, COORD{ cols, rows });
}

void ConPty::Stop() {
    if (stopping_.exchange(true)) return;

    if (process_) {
        TerminateProcess(process_, 0);
        WaitForSingleObject(process_, 2000);
    }
    // 关掉伪控制台会让输出管道 EOF，阻塞的 ReadFile 自己返回
    if (hpc_) {
        ClosePseudoConsole(hpc_);
        hpc_ = nullptr;
    }
    if (in_) {
        CloseHandle(in_);
        in_ = nullptr;
    }
    if (reader_.joinable()) reader_.join();
    if (out_) {
        CloseHandle(out_);
        out_ = nullptr;
    }
    if (process_) {
        CloseHandle(process_);
        process_ = nullptr;
    }
    alive_.store(false);
}