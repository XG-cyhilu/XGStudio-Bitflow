# BitFlow

XG STUDIO 出品的 Windows 终端。前端是 WebView2 里跑的原生 VanillaJS + xterm.js，后端是 C++17 宿主进程，会话由 Windows ConPTY 承载（真 PTY，能跑 vim、ssh、交互式程序）；XGStudio-cpp-Core 的最新一代模块（cfg / core / crash / crypto / fs / log / net / patch / proc / secure / shell / thread / watch）作为内置命令直接挂在终端里。

A terminal for Windows by XG STUDIO: a VanillaJS + xterm.js front end hosted by WebView2, a C++17 host process, and real Windows ConPTY sessions (so vim, ssh and any interactive console app work). The latest XGStudio-cpp-Core modules are exposed as built-in shell commands.

- 语言 / Language：C++17（后端）、VanillaJS（前端，无构建链）
- 渲染 / Rendering：Microsoft Edge WebView2（WebView2LoaderStatic，单 exe 无 DLL）
- 终端 / Terminal：Windows ConPTY（`CreatePseudoConsole`）+ xterm.js 5.3（MIT）+ fit addon
- 设计 / Design：Microsoft Fluent 2 Design System 语义化令牌（浅色 / 深色跟随系统）
- 许可 / License：GPL-3.0-or-later

> BitFlow 不再包含任何下载模块。下载能力归 XG Studio 的 IntensityDownloader；这里只保留 `xgnet` 用于测速与一次性取件。

## 功能 / Features

- 多会话 ConPTY 终端：左侧会话列表，`新建会话` 可选 PowerShell 7 / Windows PowerShell / 命令提示符 / WSL；每个会话独立进程、独立尺寸，切换不丢输出
- 真 PTY：作业控制、ANSI 颜色、光标形状、窗口尺寸变化（`ResizePseudoConsole`）都走系统能力，不是字符串模拟
- 交互完整：翻页/回滚（默认 8000 行）、Ctrl+C 中断、Ctrl+Shift+P 命令面板、Ctrl+Shift+T 新建会话、`Ctrl+Shift+C/V` 复制粘贴
- 内置命令：直接在终端里敲 `bitflow help`（裸 `help` 也行），调用 core 的 fs / crypto / net / patch / watch / shell / proc / cfg / secure / log 模块
- 设置页写入 `settings.json`（`xgcfg` 点路径 + 原子写）：默认 Shell、自定义可执行文件、起始目录、字体与字号、光标样式、回滚行数、日志级别、测速地址
- 日志走 `xglog`：`%LOCALAPPDATA%\XGStudio\BitFlow\logs\bitflow.log`，8 MB 轮转保留 8 份，`log level` 可运行时改

## 目录结构 / Layout

```
CMakeLists.txt               宿主工程
cmake/embed_web_assets.cmake 把 web/ 打成 RCDATA 资源，生成资源表
src/main.cpp                 Win32 窗口 + WebView2 宿主 + 主题/DPI + 资源服务 + 20 ms 定时器
src/pty.h/.cpp               ConPTY 封装：CreatePseudoConsole + STARTUPINFOEX + 读线程 + base64 输出
src/bridge.h/.cpp            JS ↔ C++ 命令桥（会话管理、tick 推送、内置命令分发）
src/settings.h/.cpp          终端设置结构、加载/保存、应用数据目录
src/terminal.h/.cpp          内置命令：解析 + core 模块调用
src/json.h                   极简 JSON 解析 / 序列化
src/text.h                   UTF-8 ↔ UTF-16 转换
web/index.html               结构（会话 rail / 终端 / 设置 dialog / 命令 dialog）
web/css/app.css              Fluent 2 令牌与布局
web/js/app.js                多会话、xterm 实例、桥接、命令面板
web/vendor/xterm.js|css|xterm-addon-fit.js   xterm.js 5.3 + fit 0.8（MIT）
vendor/core/                 XGStudio-cpp-Core（modCfg … modWatch，Apache-2.0）+ 静态 libcurl
vendor/webview2/             WebView2 SDK 头文件与 x64 静态 loader（MIT）
```

## 构建 / Build

依赖：Visual Studio 2022（MSVC x64，Windows 10 SDK ≥ 10.0.19041 才有 ConPTY）、CMake ≥ 3.20、WebView2 Runtime（Win10/11 一般已预装）。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

产物：`build/Release/Bitflow.exe`，单文件（curl、xterm、WebView2 loader 全部静态/内嵌）。

Requirements: Visual Studio 2022 (MSVC x64), CMake ≥ 3.20, WebView2 Runtime. Output is a self-contained `Bitflow.exe`.

## 架构 / Architecture

1. 宿主窗口 `WS_OVERLAPPEDWINDOW`，标题栏跟随系统深浅色（DWM 属性 20/34/35/36），窗口背景与页面 `--color-app-surface` 同色，避免加载闪白。
2. 页面源是自造的 `https://bitflow.local/`；`WebResourceRequested` 从 EXE 的 RCDATA 取文件并内联 MIME、`Cache-Control: no-store`，没有外部资源目录，也没有本地 HTTP 服务。
3. 前端 `chrome.webview.postMessage` 发 `{rid, cmd, ...}`，宿主 `Bridge::Handle` 返回 `{type:"reply", rid, ok, data}`；`SetTimer` 每 20 ms 调一次 `Bridge::Tick()` 推 `term.data`（PTY 输出，base64）与 `tick`（会话存活状态 + 日志行）。PTY 读线程不直接碰 WebView，只往队列里塞字节，由 tick 统一发送，避免跨线程调用。
4. `term.data` 到前端是 base64 → `Uint8Array` → `TextDecoder({stream:true})` → `term.write()`，多字节 UTF-8 被拆在两个 chunk 之间也不会乱码。
5. 外部链接一律由 `NavigationStarting` 取消并交给系统浏览器，页面自身导航只允许 `bitflow.local`。
6. 主题切换由 `WM_SETTINGCHANGE`（`ImmersiveColorSet`）触发，宿主重设 DWM 属性并把 `{type:"theme"}` 推给前端，xterm 主题随之重新取值。
7. 应用数据在 `%LOCALAPPDATA%\XGStudio\BitFlow\`：`settings.json`（原子写）、`logs\bitflow.log`、`WebView2\`（浏览器用户数据）。

## 桥协议 / Bridge protocol

下行（页面 → 宿主）：

| cmd | 参数 | 说明 |
|---|---|---|
| `app.info` | — | 名称、版本、主题、平台 |
| `settings.get` | — | 全部设置项 + `installId` / `logDir` / `settingsPath` |
| `settings.set` | `shell` `shellPath` `startDir` `fontFamily` `fontSize` `scrollback` `cursorStyle` `logLevel` `probeUrl` | 保存并立即应用日志级别 |
| `term.start` | `shell` `cols` `rows` `cwd` | 新建 ConPTY 会话，返回 `id` / `pid` / `shell` |
| `term.input` | `id` `data` | 按键写入 PTY |
| `term.resize` | `id` `cols` `rows` | 调整伪控制台尺寸 |
| `term.close` | `id` | 结束会话（TerminateProcess → ClosePseudoConsole → 关管道） |
| `term.list` | — | 当前会话列表 |
| `term.exec` | `line` | 执行内置命令，结果异步回 `term.result` |
| `net.probe` | `url`（可省略） | 测速，结果异步回 `probe` |
| `shell.reveal` / `shell.openUrl` | `path` / `url` | 资源管理器定位 / 系统浏览器打开 |
| `log.revealDir` | — | 打开日志目录 |

上行（宿主 → 页面）：`reply`、`term.data`（`{id, data: base64}`）、`term.result`（`{lines:[{kind,text}]}`，kind 为 `out`/`err`/`info`/`echo`/`clear`）、`tick`（`{sessions:[{id,alive,pid,cols,rows,shell}], logs:[]}`）、`probe`、`theme`。

## 内置命令 / Built-in commands

在终端里输入 `bitflow <命令>`，或单独输入 `help` / `bitflow help` 看完整列表。命令在宿主线程外执行，输出以 `term.result` 回写到当前终端。

| 命令 | 走哪个模块 |
|---|---|
| `help`、`clear`、`echo`、`pwd`、`cd <dir>` | 终端自身 |
| `ls [path] [-r]` | `xgfs::ListDir` |
| `stat <path>` / `df [path]` | `xgfs::Size` / `ModifiedTime` / `DiskSpace` |
| `mkdir` / `rm [-r]` / `cp` / `mv` | `xgfs::EnsureDir` / `RemoveWithRetry` / `Copy` / `Move` |
| `hash <md5\|sha1\|sha256\|sha384\|sha512> <path>` | `xgcrypto::HashFileHex` |
| `patch inspect <p>` / `patch make <old> <new> <p>` / `patch apply <old> <p> <new>` | `xgpatch`（二进制差量补丁） |
| `watch <dir> [秒] [过滤]` | `xgwatch`（目录变更监视） |
| `open <path\|url>` | `xgshell`（资源管理器 / 浏览器打开） |
| `net probe <url>` / `net get <url> [file]` | `xgnet::Client` |
| `run <command line>` | `xgproc::Run`（收集 stdout/stderr，最多显示 80 行） |
| `cfg dump` / `cfg get <k>` / `cfg set <k> <v>` | `xgcfg`（写的就是 `settings.json`，重启生效） |
| `secure rand <n>` / `hmac <k> <text>` / `b64 <text>` / `b64d <text>` | `xgsecure` |
| `log level <lvl>` / `log dir` | `xglog` |

> 最新的 Core 已删除 `XGZIP` 与 `XGDL`，因此旧的 `zip` 命令不再存在；需要解压请直接在终端里用系统工具或 `run`。

## 已知边界 / Known limits

- 只有 Windows 10 1903+（ConPTY 引入）可用；更老的系统会在 `term.start` 返回 `CreatePseudoConsole failed 0x…`。
- 会话只存在于内存，退出即清空；重启不恢复。回滚缓冲由前端 xterm 持有，超过 `scrollback` 行会丢弃最旧的。
- WSL 会话依赖本机已安装 WSL；没装时启动会失败并在会话头显示错误文本。
- 内置命令是同步阻塞执行的（在主线程外的任务线程里跑），大文件 `hash` 期间其它 UI 交互正常，但该命令不能中途取消。
- 默认 shell 的选择顺序是 `pwsh` → `powershell` → `cmd`，用 `SearchPathW` 探测；本机没装 PowerShell 7 时自动回落到 Windows PowerShell，设置页可以显式指定可执行文件。
- 启动时需要 WebView2 Runtime，缺少时弹提示而不是自动安装。

## 许可 / License

GPL-3.0-or-later，见 `LICENSE`。`vendor/core` 为 Apache-2.0（其目录下有 `LICENSE.txt`），`vendor/webview2` 为 Microsoft MIT 许可，`web/vendor/xterm*` 为 MIT 许可。

Application code is GPL-3.0-or-later. Vendored libraries keep their own licenses: Apache-2.0 for `vendor/core`, MIT for `vendor/webview2` and xterm.js.