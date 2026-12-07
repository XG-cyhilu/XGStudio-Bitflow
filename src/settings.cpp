// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 XG Studio

#include "settings.h"

#include <shlobj.h>

#include <xgfs/xgfs.h>
#include <xgsecure/xgsecure.h>

#include "text.h"

std::wstring AppDataRoot() {
    static std::wstring root;
    if (!root.empty()) return root;

    std::wstring base = L".";
    PWSTR local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
        base = local;
        CoTaskMemFree(local);
    }
    root = base + L"\\XGStudio\\BitFlow";
    xgfs::EnsureDir(root);
    return root;
}

std::wstring SettingsPath() {
    return AppDataRoot() + L"\\settings.json";
}

std::wstring LogDir() {
    std::wstring dir = AppDataRoot() + L"\\logs";
    xgfs::EnsureDir(dir);
    return dir;
}

std::string DefaultStartDir() {
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &path)) && path) {
        std::string result = WToU8(path);
        CoTaskMemFree(path);
        return result;
    }
    return std::string();
}

xglog::Level ParseLogLevelName(const std::string& name) {
    if (name == "trace") return xglog::Level::Trace;
    if (name == "debug") return xglog::Level::Debug;
    if (name == "info") return xglog::Level::Info;
    if (name == "warn") return xglog::Level::Warn;
    if (name == "error") return xglog::Level::Error;
    if (name == "off") return xglog::Level::Off;
    return xglog::Level::Debug;
}

SettingsStore::SettingsStore() : path_(SettingsPath()) {}

bool SettingsStore::Load() {
    bool firstRun = !xgfs::Exists(path_);

    if (firstRun) {
        s_ = Settings{};
        s_.startDir = DefaultStartDir();
        s_.installId = xgsecure::RandomHex(16);
        return Save();
    }

    std::string err;
    if (!cfg_.Load(path_, &err)) {
        s_ = Settings{};
        s_.startDir = DefaultStartDir();
        s_.installId = xgsecure::RandomHex(16);
        return Save();
    }

    s_.shell = cfg_.GetString("term.shell", "pwsh");
    s_.shellPath = cfg_.GetString("term.shellPath", "");
    s_.startDir = cfg_.GetString("term.startDir", DefaultStartDir());
    s_.fontFamily = cfg_.GetString("term.fontFamily", "Cascadia Mono");
    s_.fontSize = int(cfg_.GetInt("term.fontSize", 14));
    s_.scrollback = int(cfg_.GetInt("term.scrollback", 8000));
    s_.cursorStyle = cfg_.GetString("term.cursorStyle", "bar");
    s_.logLevel = cfg_.GetString("log.level", "debug");
    s_.probeUrl = cfg_.GetString("net.probeUrl", Settings{}.probeUrl);
    s_.installId = cfg_.GetString("app.installId", "");
    if (s_.installId.empty()) {
        s_.installId = xgsecure::RandomHex(16);
        cfg_.Set("app.installId", xgcfg::Value(s_.installId));
        cfg_.Save();
    }
    if (s_.startDir.empty()) s_.startDir = DefaultStartDir();
    if (s_.fontSize < 8 || s_.fontSize > 40) s_.fontSize = 14;
    if (s_.scrollback < 1000) s_.scrollback = 8000;

    dirty_ = false;
    return true;
}

bool SettingsStore::Save() {
    cfg_.Set("term.shell", xgcfg::Value(s_.shell));
    cfg_.Set("term.shellPath", xgcfg::Value(s_.shellPath));
    cfg_.Set("term.startDir", xgcfg::Value(s_.startDir));
    cfg_.Set("term.fontFamily", xgcfg::Value(s_.fontFamily));
    cfg_.Set("term.fontSize", xgcfg::Value(int64_t(s_.fontSize)));
    cfg_.Set("term.scrollback", xgcfg::Value(int64_t(s_.scrollback)));
    cfg_.Set("term.cursorStyle", xgcfg::Value(s_.cursorStyle));
    cfg_.Set("log.level", xgcfg::Value(s_.logLevel));
    cfg_.Set("net.probeUrl", xgcfg::Value(s_.probeUrl));
    cfg_.Set("app.installId", xgcfg::Value(s_.installId));

    std::string err;
    if (!cfg_.SaveAs(path_, true, &err)) return false;
    dirty_ = false;
    return true;
}