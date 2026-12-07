// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 XG Studio

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "pty.h"

class SettingsStore;
struct AsyncBus;

class Bridge {
public:
    using Sink = std::function<void(const std::string&)>;
    using ThemeQuery = std::function<bool()>;

    Bridge(Sink sink, ThemeQuery theme, SettingsStore* settings);
    ~Bridge();

    void Start();
    std::string Handle(const std::string& payload);
    void Tick();
    void Shutdown();

private:
    uint32_t StartSession(const std::string& shell, int cols, int rows, const std::string& cwd, std::string* error);
    void StopSession(uint32_t id);
    std::string SessionJson(uint32_t id) const;

    Sink sink_;
    ThemeQuery theme_;
    SettingsStore* settings_;
    std::shared_ptr<AsyncBus> bus_;
    std::unordered_map<uint32_t, std::unique_ptr<ConPty>> sessions_;
    std::unordered_map<uint32_t, std::string> shellNames_;
    uint32_t nextId_ = 1;
    int frame_ = 0;
    bool clientSeen_ = false;
};