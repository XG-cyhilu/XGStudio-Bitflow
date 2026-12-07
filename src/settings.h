// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 XG Studio

#pragma once

#include <string>

#include <xgcfg/xgcfg.h>
#include <xglog/xglog.h>

struct Settings {
    std::string shell = "pwsh";          // pwsh | powershell | cmd | custom
    std::string shellPath;               // shell=custom 时使用
    std::string startDir;                // 留空 = 用户主目录
    std::string fontFamily = "Cascadia Mono";
    int fontSize = 14;
    int scrollback = 8000;
    std::string cursorStyle = "bar";     // bar | block | underline
    std::string logLevel = "debug";
    std::string probeUrl = "https://mirrors.aliyun.com/ubuntu/ls-lR.gz";
    std::string installId;
};

std::wstring AppDataRoot();
std::wstring SettingsPath();
std::wstring LogDir();
std::string DefaultStartDir();
xglog::Level ParseLogLevelName(const std::string& name);

class SettingsStore {
public:
    SettingsStore();

    bool Load();
    bool Save();

    const Settings& Get() const { return s_; }
    void Set(const Settings& s) { s_ = s; dirty_ = true; }
    const std::wstring& Path() const { return path_; }

private:
    xgcfg::Config cfg_;
    Settings s_;
    std::wstring path_;
    bool dirty_ = false;
};