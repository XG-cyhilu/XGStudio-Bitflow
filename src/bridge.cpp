// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 XG Studio

#include "bridge.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <mutex>
#include <thread>
#include <utility>

#include <xgfs/xgfs.h>
#include <xglog/xglog.h>
#include <xgnet/xgnet.h>
#include <xgproc/xgproc.h>

#include "json.h"
#include "settings.h"
#include "terminal.h"
#include "text.h"

struct AsyncBus {
    void Push(std::string json) {
        std::lock_guard<std::mutex> lock(mu);
        items.push_back(std::move(json));
    }

    std::vector<std::string> Drain() {
        std::lock_guard<std::mutex> lock(mu);
        std::vector<std::string> out = std::move(items);
        items.clear();
        return out;
    }

    std::mutex mu;
    std::vector<std::string> items;
};

namespace {

const char* LevelTag8(xglog::Level lv) {
    switch (lv) {
    case xglog::Level::Trace: return "trace";
    case xglog::Level::Debug: return "debug";
    case xglog::Level::Info: return "info";
    case xglog::Level::Warn: return "warn";
    case xglog::Level::Error: return "error";
    case xglog::Level::Fatal: return "fatal";
    default: return "info";
    }
}

xglog::Level ParseLevel(const std::string& s) {
    if (s == "trace") return xglog::Level::Trace;
    if (s == "debug") return xglog::Level::Debug;
    if (s == "info") return xglog::Level::Info;
    if (s == "warn") return xglog::Level::Warn;
    if (s == "error") return xglog::Level::Error;
    if (s == "fatal") return xglog::Level::Fatal;
    return xglog::Level::Off;
}

std::string MakeReply(const std::string& rid, bool ok, const std::string& data, const std::string& error) {
    jsn::Writer w;
    w.BeginObject();
    w.Key("type").Str("reply");
    w.Key("rid").Str(rid);
    w.Key("ok").Bool(ok);
    if (ok) {
        w.Key("data").Raw(data.empty() ? "null" : data);
    } else {
        w.Key("error").Str(error);
    }
    w.EndObject();
    return w.Str();
}

bool OnPath(const wchar_t* exe) {
    wchar_t buf[MAX_PATH];
    return SearchPathW(nullptr, exe, nullptr, MAX_PATH, buf, nullptr) != 0;
}

std::wstring ShellCommandLine(const std::string& kind, const std::string& customPath) {
    if (kind == "cmd") return L"cmd.exe";
    if (kind == "wsl") return L"wsl.exe";
    if (kind == "custom") return customPath.empty() ? L"cmd.exe" : U8ToW(customPath);
    if (kind == "powershell") return L"powershell.exe -NoLogo";
    return L"pwsh.exe -NoLogo";
}

} // namespace

Bridge::Bridge(Sink sink, ThemeQuery theme, SettingsStore* settings)
    : sink_(std::move(sink)), theme_(std::move(theme)), settings_(settings),
      bus_(std::make_shared<AsyncBus>()) {}

Bridge::~Bridge() {
    Shutdown();
}

void Bridge::Start() {
    XGLOG_INFO("bridge ready");
}

void Bridge::Shutdown() {
    for (auto& kv : sessions_) {
        if (kv.second) kv.second->Stop();
    }
    sessions_.clear();
}

uint32_t Bridge::StartSession(const std::string& shell, int cols, int rows, const std::string& cwd,
                              std::string* error) {
    Settings fallback;
    const Settings& s = settings_ ? settings_->Get() : fallback;

    std::string kind = shell.empty() ? s.shell : shell;
    if (kind != "pwsh" && kind != "powershell" && kind != "cmd" && kind != "wsl" && kind != "custom") {
        kind = "pwsh";
    }
    if (kind == "pwsh" && !OnPath(L"pwsh.exe")) kind = OnPath(L"powershell.exe") ? "powershell" : "cmd";

    std::wstring cmd = ShellCommandLine(kind, s.shellPath);
    std::wstring workDir = U8ToW(cwd.empty() ? s.startDir : cwd);
    if (workDir.empty()) workDir = U8ToW(DefaultStartDir());

    auto pty = std::make_unique<ConPty>();
    uint32_t id = nextId_++;

    std::shared_ptr<AsyncBus> bus = bus_;
    ConPty::Sink sink = [bus, id](const char* data, size_t size) {
        jsn::Writer w;
        w.BeginObject();
        w.Key("type").Str("term.data");
        w.Key("id").U64(id);
        w.Key("data").Str(Base64Encode(data, size));
        w.EndObject();
        bus->Push(w.Str());
    };

    std::string startError;
    if (!pty->Start(cmd, workDir, short(cols > 0 ? cols : 100), short(rows > 0 ? rows : 28), sink, &startError)) {
        if (error) *error = startError.empty() ? "无法启动伪控制台" : startError;
        XGLOG_ERROR("session start failed: %s", startError.c_str());
        return 0;
    }

    XGLOG_INFO("session %u started: %s", id, WToU8(cmd).c_str());
    sessions_[id] = std::move(pty);
    shellNames_[id] = kind;
    return id;
}

void Bridge::StopSession(uint32_t id) {
    auto it = sessions_.find(id);
    if (it == sessions_.end()) return;
    if (it->second) it->second->Stop();
    sessions_.erase(it);
    shellNames_.erase(id);
    XGLOG_INFO("session %u closed", id);
}

std::string Bridge::SessionJson(uint32_t id) const {
    jsn::Writer w;
    w.BeginObject();
    w.Key("id").U64(id);
    auto it = sessions_.find(id);
    if (it != sessions_.end() && it->second) {
        w.Key("alive").Bool(it->second->Alive());
        w.Key("pid").U64(it->second->Pid());
        w.Key("cols").Num(it->second->Cols());
        w.Key("rows").Num(it->second->Rows());
    } else {
        w.Key("alive").Bool(false);
        w.Key("pid").U64(0);
    }
    auto sn = shellNames_.find(id);
    w.Key("shell").Str(sn == shellNames_.end() ? "unknown" : sn->second);
    w.EndObject();
    return w.Str();
}

void Bridge::Tick() {
    ++frame_;
    bool tickFrame = (frame_ % 10) == 0;
    if ((frame_ % 50) == 0) xglog::Flush();

    std::vector<std::string> async = bus_->Drain();
    for (const auto& item : async) sink_(item);

    if (!tickFrame) return;

    jsn::Writer w;
    w.BeginObject();
    w.Key("type").Str("tick");

    w.Key("sessions").BeginArray();
    for (auto& kv : sessions_) w.Raw(SessionJson(kv.first));
    w.EndArray();

    xglog::Record rec;
    int logCount = 0;
    w.Key("logs").BeginArray();
    while (clientSeen_ && logCount < 40 && xglog::UiPoll(rec)) {
        w.BeginObject();
        w.Key("level").Str(LevelTag8(rec.level));
        w.Key("time").I64(rec.timeMs);
        w.Key("text").Str(rec.text);
        w.EndObject();
        ++logCount;
    }
    w.EndArray();

    w.EndObject();
    sink_(w.Str());
}

std::string Bridge::Handle(const std::string& payload) {
    jsn::Node root;
    jsn::Parser parser(payload);
    if (!parser.Parse(root) || !root.IsObj()) {
        return MakeReply("", false, "", "参数不是合法的 JSON 对象");
    }

    std::string rid = root.Get("rid") ? root.Get("rid")->AsStr() : std::string();
    const jsn::Node* cmdNode = root.Get("cmd");
    if (!cmdNode || !cmdNode->IsStr()) {
        return MakeReply(rid, false, "", "缺少 cmd 字段");
    }
    std::string cmd = cmdNode->str;
    clientSeen_ = true;
    Settings fallback;

    if (cmd == "app.info") {
        jsn::Writer d;
        d.BeginObject();
        d.Key("name").Str("BitFlow");
        d.Key("version").Str("1.1.0");
        d.Key("theme").Str(theme_ && theme_() ? "dark" : "light");
        d.Key("logDir").Str(WToU8(LogDir()));
        d.Key("settingsPath").Str(WToU8(SettingsPath()));
        d.Key("startDir").Str(settings_ ? settings_->Get().startDir : std::string());
        d.Key("shells").BeginArray();
        if (OnPath(L"pwsh.exe")) d.Str("pwsh");
        d.Str("powershell");
        d.Str("cmd");
        if (OnPath(L"wsl.exe")) d.Str("wsl");
        d.EndArray();
        d.EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "settings.get") {
        const Settings& s = settings_ ? settings_->Get() : fallback;
        jsn::Writer d;
        d.BeginObject();
        d.Key("shell").Str(s.shell);
        d.Key("shellPath").Str(s.shellPath);
        d.Key("startDir").Str(s.startDir);
        d.Key("fontFamily").Str(s.fontFamily);
        d.Key("fontSize").Num(s.fontSize);
        d.Key("scrollback").Num(s.scrollback);
        d.Key("cursorStyle").Str(s.cursorStyle);
        d.Key("logLevel").Str(s.logLevel);
        d.Key("probeUrl").Str(s.probeUrl);
        d.Key("installId").Str(s.installId);
        d.Key("settingsPath").Str(WToU8(SettingsPath()));
        d.Key("logDir").Str(WToU8(LogDir()));
        d.EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "settings.set") {
        if (!settings_) return MakeReply(rid, false, "", "设置不可用");
        Settings s = settings_->Get();
        const jsn::Node* n = nullptr;

        if ((n = root.Get("shell")) && n->IsStr()) s.shell = n->str;
        if ((n = root.Get("shellPath")) && n->IsStr()) s.shellPath = n->str;
        if ((n = root.Get("startDir")) && n->IsStr()) s.startDir = n->str;
        if ((n = root.Get("fontFamily")) && n->IsStr()) s.fontFamily = n->str;
        if ((n = root.Get("fontSize")) && n->IsNum()) s.fontSize = int(n->AsU64());
        if ((n = root.Get("scrollback")) && n->IsNum()) s.scrollback = int(n->AsU64());
        if ((n = root.Get("cursorStyle")) && n->IsStr()) s.cursorStyle = n->str;
        if ((n = root.Get("logLevel")) && n->IsStr()) s.logLevel = n->str;
        if ((n = root.Get("probeUrl")) && n->IsStr()) s.probeUrl = n->str;

        if (s.fontSize < 8 || s.fontSize > 40) s.fontSize = 14;
        if (s.scrollback < 1000) s.scrollback = 8000;
        if (s.cursorStyle != "bar" && s.cursorStyle != "block" && s.cursorStyle != "underline") {
            s.cursorStyle = "bar";
        }

        settings_->Set(s);
        bool saved = settings_->Save();
        xglog::SetLevel(ParseLevel(s.logLevel));

        jsn::Writer d;
        d.BeginObject();
        d.Key("saved").Bool(saved);
        d.EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "term.start") {
        int cols = root.Get("cols") ? int(root.Get("cols")->AsU64()) : 100;
        int rows = root.Get("rows") ? int(root.Get("rows")->AsU64()) : 28;
        std::string shell = root.Get("shell") ? root.Get("shell")->AsStr() : std::string();
        std::string cwd = root.Get("cwd") ? root.Get("cwd")->AsStr() : std::string();
        std::string err;
        uint32_t id = StartSession(shell, cols, rows, cwd, &err);
        if (id == 0) return MakeReply(rid, false, "", err);
        jsn::Writer d;
        d.BeginObject();
        d.Key("session").Raw(SessionJson(id));
        d.EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "term.input") {
        const jsn::Node* idn = root.Get("id");
        const jsn::Node* dn = root.Get("data");
        if (!idn || !idn->IsNum() || !dn || !dn->IsStr()) {
            return MakeReply(rid, false, "", "缺少 id 或 data");
        }
        uint32_t id = uint32_t(idn->AsU64());
        auto it = sessions_.find(id);
        if (it == sessions_.end() || !it->second || !it->second->Alive()) {
            return MakeReply(rid, false, "", "会话不存在或已退出");
        }
        std::string bytes = dn->str;
        it->second->Write(bytes.data(), bytes.size());
        jsn::Writer d;
        d.BeginObject().EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "term.resize") {
        const jsn::Node* idn = root.Get("id");
        if (!idn || !idn->IsNum()) return MakeReply(rid, false, "", "缺少 id");
        uint32_t id = uint32_t(idn->AsU64());
        int cols = root.Get("cols") ? int(root.Get("cols")->AsU64()) : 0;
        int rows = root.Get("rows") ? int(root.Get("rows")->AsU64()) : 0;
        auto it = sessions_.find(id);
        if (it != sessions_.end() && it->second) it->second->Resize(short(cols), short(rows));
        jsn::Writer d;
        d.BeginObject().EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "term.close") {
        const jsn::Node* idn = root.Get("id");
        if (!idn || !idn->IsNum()) return MakeReply(rid, false, "", "缺少 id");
        StopSession(uint32_t(idn->AsU64()));
        jsn::Writer d;
        d.BeginObject().EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "term.list") {
        jsn::Writer d;
        d.BeginObject();
        d.Key("sessions").BeginArray();
        for (auto& kv : sessions_) d.Raw(SessionJson(kv.first));
        d.EndArray();
        d.EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "term.exec") {
        std::string line = root.Get("line") ? root.Get("line")->AsStr() : std::string();
        if (line.empty()) return MakeReply(rid, false, "", "缺少命令");
        std::shared_ptr<AsyncBus> bus = bus_;
        std::thread([bus, line] {
            std::vector<term::Line> lines = term::Run(line);
            jsn::Writer w;
            w.BeginObject();
            w.Key("type").Str("term.result");
            w.Key("lines").BeginArray();
            for (const term::Line& l : lines) {
                w.BeginObject();
                w.Key("kind").Str(l.kind);
                w.Key("text").Str(l.text);
                w.EndObject();
            }
            w.EndArray();
            w.EndObject();
            bus->Push(w.Str());
        }).detach();
        jsn::Writer d;
        d.BeginObject();
        d.Key("queued").Bool(true);
        d.EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "net.probe") {
        std::string url = root.Get("url") ? root.Get("url")->AsStr() : std::string();
        if (url.empty() && settings_) url = settings_->Get().probeUrl;
        if (url.empty()) return MakeReply(rid, false, "", "缺少测速地址");
        std::shared_ptr<AsyncBus> bus = bus_;
        std::thread([bus, url] {
            xgnet::Client client;
            xgnet::Request req;
            req.url = url;
            req.timeoutMs = 15000;
            req.userAgent = "BitFlow/1.1";
            xgnet::Response res;
            bool transported = client.Perform(req, res);
            bool ok = transported && res.IsSuccess();
            bool partial = !ok && res.received > 0;
            double speed = res.totalSec > 0 ? double(res.received) / res.totalSec : 0.0;
            jsn::Writer w;
            w.BeginObject();
            w.Key("type").Str("probe");
            w.Key("ok").Bool(ok || partial);
            w.Key("partial").Bool(partial);
            w.Key("status").Num(double(res.status));
            w.Key("ms").Num(res.totalSec * 1000.0);
            w.Key("speed").Num(speed);
            w.Key("received").U64(res.received);
            w.Key("error").Str(res.error);
            w.EndObject();
            bus->Push(w.Str());
            XGLOG_INFO("probe %s -> status %ld in %.0f ms", url.c_str(), res.status, res.totalSec * 1000.0);
        }).detach();
        jsn::Writer d;
        d.BeginObject().EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "shell.reveal") {
        std::string path = root.Get("path") ? root.Get("path")->AsStr() : std::string();
        if (path.empty()) return MakeReply(rid, false, "", "缺少 path 字段");
        std::wstring target = U8ToW(path);
        xgproc::Result res = xgproc::Run(L"explorer.exe /select,\"" + target + L"\"", 5000);
        if (!res.started) return MakeReply(rid, false, "", "无法启动资源管理器");
        jsn::Writer d;
        d.BeginObject().EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "shell.openUrl") {
        std::string url = root.Get("url") ? root.Get("url")->AsStr() : std::string();
        if (url.empty()) return MakeReply(rid, false, "", "缺少 url 字段");
        ShellExecuteW(nullptr, L"open", U8ToW(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        jsn::Writer d;
        d.BeginObject().EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "clip.get") {
        std::string text;
        if (OpenClipboard(nullptr)) {
            HANDLE h = GetClipboardData(CF_UNICODETEXT);
            if (h) {
                const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
                if (p) {
                    text = WToU8(p);
                    GlobalUnlock(h);
                }
            }
            CloseClipboard();
        }
        jsn::Writer d;
        d.BeginObject();
        d.Key("text").Str(text);
        d.EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    if (cmd == "clip.set") {
        std::string text = root.Get("text") ? root.Get("text")->AsStr() : std::string();
        std::wstring wide = U8ToW(text);
        bool ok = false;
        if (OpenClipboard(nullptr)) {
            EmptyClipboard();
            size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
            HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (mem) {
                void* dst = GlobalLock(mem);
                if (dst) {
                    memcpy(dst, wide.c_str(), bytes);
                    GlobalUnlock(mem);
                    if (SetClipboardData(CF_UNICODETEXT, mem)) {
                        ok = true;
                    } else {
                        GlobalFree(mem);
                    }
                } else {
                    GlobalFree(mem);
                }
            }
            CloseClipboard();
        }
        jsn::Writer d;
        d.BeginObject();
        d.Key("ok").Bool(ok);
        d.EndObject();
        return MakeReply(rid, ok, d.Str(), ok ? "" : "剪贴板不可用");
    }

    if (cmd == "log.revealDir") {
        std::wstring dir = LogDir();
        if (!xgfs::IsDir(dir)) xgfs::EnsureDir(dir);
        xgproc::Run(L"explorer.exe \"" + dir + L"\"", 5000);
        jsn::Writer d;
        d.BeginObject().EndObject();
        return MakeReply(rid, true, d.Str(), "");
    }

    return MakeReply(rid, false, "", "未知命令: " + cmd);
}