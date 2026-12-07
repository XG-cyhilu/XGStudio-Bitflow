# XGStudio-cpp-Core

XGstudio 的 C++ 公共组件聚合库（本地目录名仍为 `cpploclib`）。每个子目录是一个可以单独拿走、单独构建的库，共享同一套
Apache-2.0 许可与构建约定（C++17、MSVC `/utf-8`、UTF-8 BOM 源码、CMake `find_package` 导出）。

当前版本 **1.0.0 Beta**，尚未正式发布，接口仍可能随反馈调整；改动按时间记录在 [CHANGELOG.md](CHANGELOG.md)。

主要用于 [Void Craft Launcher](https://github.com/XG-cyhilu/Void-Craft-Launcher--VCL) 及其生态，
但模块之间互不依赖，也可以在任何 Windows C++17 工程里直接用。

## 模块

| 目录 | 库 | CMake 目标 | 说明 |
|---|---|---|---|
| `modLog/` | XGLOG | `XGLOG::xglog` | 异步日志：固定内存环形队列、队列满即丢并计数、分级过滤、文件轮转、控制台着色、UI 轮询拉取 |
| `modProc/` | XGPROC | `XGPROC::xgproc` | 通用子进程：Job 对象托管整棵进程树、stdout/stderr 按行回收、轮询取行、stdin 写入、超时与退出码、OEM/UTF-8 自动转码 |
| `modCrypto/` | XGCRYPTO | `XGCRYPTO::xgcrypto` | 摘要计算：MD5/SHA1/SHA256/SHA384/SHA512 的增量与一次性接口、文件哈希、CRC 校验配套的定长比较（CNG 实现） |
| `modFs/` | XGFS | `XGFS::xgfs` | 文件与路径：规范化/拆分、原子写、临时文件、递归遍历（通配过滤）、复制/移动/安全删除 |
| `modPatch/` | XGPATCH | `XGPATCH::xgpatch` | 二进制差量：内容定义分块（CDC）+ 旧文件块索引，`Make` / `Apply` 流式读写，可变长编码、CRC 校验、`.tmp` 原子落盘 |
| `modWatch/` | XGWATCH | `XGWATCH::xgwatch` | 目录监控：`ReadDirectoryChangesW` 递归监听、文件名通配/目录前缀过滤、重命名合并、有界事件队列轮询与丢弃计数 |
| `modCfg/` | XGCFG | `XGCFG::xgcfg` | JSON 值树与配置文件：宽松解析（注释/尾逗号）、保持插入顺序的对象、点路径读写、默认值、原子保存、mtime 变更检测与重载、脏标记与变更回调、深合并、结构体字段双向绑定（`Binder`） |
| `modThread/` | XGTHREAD | `XGTHREAD::xgthread` | 线程池（future / fire-and-forget / WaitIdle）与主线程调度队列（任意线程 Post、拥有者线程 RunPending） |
| `modNet/` | XGNET | `XGNET::xgnet` | 同步 HTTP 客户端（libcurl easy + 连接复用）：请求头/体、重定向、超时、代理（含系统代理探测）、状态码与响应头、内置 gunzip、URL/query 编解码、cookie jar；安装时自带静态 libcurl |
| `modSecure/` | XGSECURE | `XGSECURE::xgsecure` | 编解码与密钥材料（CNG）：Base64 / Base64Url、密码学随机、HMAC-SHA256、AES-256-GCM 密封、PBKDF2-HMAC-SHA256 |
| `modShell/` | XGSHELL | `XGSHELL::xgshell` | Windows 桌面壳集成：单实例互斥 + 激活已有窗口、协议/文件关联（HKCU）、IShellLink 快捷方式、开机自启、托盘、已知文件夹、资源管理器动作、提权重启 |
| `modCrash/` | XGCRASH | `XGCRASH::xgcrash` | 崩溃转储：SEH / `std::terminate` / 可选 VEH 三路汇到 `MiniDumpWriteDump`，固定目录 + 保留最近 N 个 + 写完回调 |
| `modCore/` | XGCORE | `XGCORE::xgcore` | 聚合头 `<xgcore/xgcore.h>`（`__has_include` 收拢已构建模块）+ 版本宏与运行期版本/构建时间/已编译模块清单 |

后续模块在此表登记。

> **XGDL目前已停止维护（已删除）**，如有下载库需要我推荐Zoe（winsoft666/Zoe | MIT）和aria2（aria2/aria2 | GNU GPLv2）。

> **XGZIP 已停止维护（已删除）**：zip/deflate 交给 zlib（zlib License）即可，没必要自己维护一套 inflate/deflate。

## 依赖

统一走 [vcpkg](https://github.com/microsoft/vcpkg)（`vcpkg.json` 已声明），或按各模块 README 自行
准备静态依赖。XGNET 需要的静态 libcurl 必须开 `schannel`，不需要 OpenSSL / nghttp2 / zlib。

```powershell
vcpkg install --triplet x64-windows-static
cmake -S . -B .build -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake `
  -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build .build --config Release
```

### GCC / MinGW-w64（可选，跨平台校验）

默认工具链仍是 MSVC（Visual Studio 生成器 + CI）。装了 MinGW-w64 GCC（UCRT 或 MSVCRT，
posix 线程）后，可以另开一个构建目录做交叉验证：

```powershell
cmake -S . -B .build-gcc -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_CXX_COMPILER=g++ -DCPPLOCLIB_BUILD_TESTS=ON -DCPPLOCLIB_BUILD_FUZZ=ON `
  -DCPPLOCLIB_BUILD_NET=OFF
cmake --build .build-gcc --parallel
ctest --test-dir .build-gcc --output-on-failure
```

- 所有可执行文件按 `-static` 链接 libstdc++/libwinpthread，不依赖 PATH 里的 MinGW DLL。
- XGNET 暂不在 GCC 下构建：仓库里的静态 libcurl 是 MSVC 产物，GCC 需要另备一份
  `libcurl.a`（同样开 schannel），其余模块不受影响。
- `wmain` 的 demo 在 GCC 下用 `-municode`，源码不需要改。

## 集成

```cmake
add_subdirectory(third_party/cpploclib)
target_link_libraries(YourApp PRIVATE XGLOG::xglog XGPROC::xgproc
                                        XGCRYPTO::xgcrypto XGSECURE::xgsecure
                                        XGFS::xgfs XGPATCH::xgpatch XGWATCH::xgwatch
                                        XGCFG::xgcfg XGTHREAD::xgthread XGNET::xgnet
                                        XGSHELL::xgshell XGCRASH::xgcrash XGCORE::xgcore)
```

只链 `XGCORE::xgcore` 也能拿到全部已构建模块的头目录（它 PUBLIC 链接它们），适合"懒得逐个列"的工程；
但只要那个聚合头标错了什么，编译代价也是全量的，日常还是按需逐个链更省。

按需关掉不需要的模块：`-DCPPLOCLIB_BUILD_LOG=OFF`、`-DCPPLOCLIB_BUILD_PROC=OFF`、
`-DCPPLOCLIB_BUILD_CRYPTO=OFF`、`-DCPPLOCLIB_BUILD_SECURE=OFF`、`-DCPPLOCLIB_BUILD_FS=OFF`、
`-DCPPLOCLIB_BUILD_PATCH=OFF`、`-DCPPLOCLIB_BUILD_WATCH=OFF`、
`-DCPPLOCLIB_BUILD_CFG=OFF`、`-DCPPLOCLIB_BUILD_THREAD=OFF`、
`-DCPPLOCLIB_BUILD_NET=OFF`、`-DCPPLOCLIB_BUILD_SHELL=OFF`、`-DCPPLOCLIB_BUILD_CRASH=OFF`、
`-DCPPLOCLIB_BUILD_CORE=OFF`，或者只加某一个模块：`add_subdirectory(third_party/cpploclib/modSecure)`，效果相同。

## 测试

```powershell
cmake -S . -B .build -DCPPLOCLIB_BUILD_TESTS=ON
cmake --build .build --config Release
ctest --test-dir .build -C Release --output-on-failure
```

每个模块一条 ctest（`tests/<模块>/main.cpp`，自带微型断言，不引 gtest）：

| 用例 | 覆盖 |
| --- | --- |
| `xgt_cfg` | 宽松解析/往返、点路径写、脏标记、变更回调、`Merge` 深浅两种、`Binder` 拉取与推送 |
| `xgt_fs` | 原子写读回、路径拆分、目录大小、磁盘空间、复制/删除 |
| `xgt_log` | 初始化幂等、分级过滤、`UiPoll` 拉取、`Dropped`=0、文件真落盘 |
| `xgt_crypto` | MD5/SHA1/SHA256/SHA512 标准向量、增量==一次性、十六进制往返与非法输入 |
| `xgt_secure` | Base64/Base64Url 往返、HMAC 已知向量、AES-GCM 密封 + 篡改/AAD/换密钥检测、PBKDF2 确定性 |
| `xgt_thread` | 线程池 Submit/Post/WaitIdle/关闭、CancelToken 父子关系、MainQueue 执行时机 |
| `xgt_patch` | 空/小/大文件、插入删除替换混合、补丁远小于原文件、应用后逐字节相等、坏补丁与错旧文件拒绝 |
| `xgt_watch` | 新增/修改/删除/重命名事件、递归子目录、通配过滤、`Stop` 后线程退出 |
| `xgt_shell` | `QuoteArg` ↔ `ParseCommandLine` 往返（空格/引号/结尾反斜杠/CJK）、已知文件夹 |
| `xgt_proc` | stdout/stderr 分路捕获、退出码、环境变量注入、长任务 `Stop()` |
| `xgt_crash` | 真实 dump 落盘（>4KB）、同秒不覆盖、`PruneDumps` 保留数 |
| `xgt_net` | 百分号/query 编解码、`HasHeader`/`Response::Header`、自建回环 HTTP 服务上的真实请求 |
| `xgt_core` | 聚合头单 TU 编译、版本与模块清单、跨模块 parse→写盘→读回→哈希 |

全部用例**不出网**（网络相关只用 127.0.0.1），可在无外网的 CI 上稳定跑。

### fuzz

`-DCPPLOCLIB_BUILD_FUZZ=ON` 才会编译，默认关闭、不参与安装。三个目标分别打 XGCFG 解析、
XGNET 的 gzip 解码和 XGPATCH 的补丁解析/应用：

```powershell
cmake -S . -B .build -DCPPLOCLIB_BUILD_FUZZ=ON -DCPPLOCLIB_BUILD_TESTS=ON
cmake --build .build --config Release --parallel
.build\fuzz\Release\xgfuzz_cfg.exe 20000
```

MSVC 下走内置变异循环，可以当 ctest 冒烟；装了 LLVM 后加 `-DCPPLOCLIB_FUZZ_USE_LIBFUZZER=ON`
切到 libFuzzer + ASan。CI 编的是 MSVC 冒烟版（XGNET 被排除，所以没有 `xgfuzz_net`）；
libFuzzer 需要本地装 LLVM。细节见 [fuzz/README.md](fuzz/README.md)。

### 基准（可选）

`-DCPPLOCLIB_BUILD_BENCH=ON` 才编，默认关闭、不参与安装：

```powershell
.build\bench\Release\xgbench_patch.exe 32 3    # 补丁比例 + Make/Apply 吞吐
.build\bench\Release\xgbench_watch.exe 2000    # 递归监听 2000 个新文件
```

本机（SATA3 + Defender）实测 32 MB 合成数据：补丁 2.1%，`Make` 约 20–27 MB/s、`Apply` 约 50–75 MB/s
（3 轮取最快，负载不同会飘）；1000 个文件的 Added 事件 62 ms 收齐（建文件本身约 5 秒）。
数字随机器变化，不当承诺；方法见 [bench/README.md](bench/README.md)。

## 持续集成

`.github/workflows/windows.yml`：`windows-latest`（不指定生成器，跟着镜像用装好的 VS），
configure → build → `ctest`，任一用例失败即红，整轮约 50 秒。

CI **刻意不含 XGNET**（配置时 `-DCPPLOCLIB_BUILD_NET=OFF`）：

- XGNET 要一份**静态 libcurl**，仓库不自带；CI 上要么每次从源码编 curl，要么用 vcpkg，
  而 vcpkg 的 curl CMake 包会在接口里塞 `$<LINK_ONLY:...>` 依赖，CMake 4.x 在生成
  `install(EXPORT)` 时会直接判为非法上下文（`$<LINK_ONLY:...> may only be used for linking`）。
- 它的回归在本地做：`xgnet_demo` 的编码/代理/gzip/cookie 用例，见该模块 README 的实测表。

## 许可

Apache License 2.0，全文见 [LICENSE](LICENSE)。每个源文件头部都带 SPDX 标识。
