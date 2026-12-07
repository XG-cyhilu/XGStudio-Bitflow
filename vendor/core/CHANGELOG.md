# 变更记录

格式遵循 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，版本号遵循语义化版本。
每个模块目录下另有自己的 README，写的是**怎么用**；这里只记**什么时候加了什么**。

## [未发布] — 2026-12-03

### 移除（BREAKING）

- **XGDL（`modDownload/`）停止维护并从仓库删除**，连同 `XGDL::xgdl` 目标、`CPPLOCLIB_BUILD_DOWNLOAD`
  选项、`xgt_download_selfcheck` 用例、XGCORE 聚合头里的 `xgdl` 分支，以及各文档中的引用一并移除。
  XGDL目前已停止维护（已删除），如有下载库需要我推荐Zoe（winsoft666/Zoe | MIT）和aria2（aria2/aria2 | GNU GPLv2）。
- **XGZIP（`modZip/`）停止维护并从仓库删除**，`XGZIP::xgzip` 目标、`CPPLOCLIB_BUILD_ZIP` 选项、
  `tests/zip/` 用例和文档引用一并移除。XGZIP 已停止维护（已删除）：zip/deflate 交给 zlib（zlib License）即可，
  没必要自己维护一套 inflate/deflate。

### 新增模块

- **XGPATCH**（`modPatch/`）：二进制差量。内容定义分块（gear 滚动哈希）+ 旧文件 64 位块索引，
  新文件查表产出 `COPY` / `LITERAL` 操作流；36 字节头带大小与 CRC32，可变长编码，
  `.xgp.tmp` + `MoveFileEx` 原子落盘，`Inspect` 可只读头预览，`Apply` 校验旧文件大小、越界、总长度与整文件 CRC。
- **XGWATCH**（`modWatch/`）：目录监控。`ReadDirectoryChangesW` + 一条后台线程 + 有界队列，
  `Poll` 取事件（新增/删除/修改/重命名，重命名合成带 `oldPath` 的一条）；支持递归、文件/目录开关、
  文件名通配与路径前缀过滤、缓冲区溢出与队列丢弃计数。

### 新增能力

- **fuzz**（`fuzz/`）：`CPPLOCLIB_BUILD_FUZZ=ON` 时编译三个目标，分别覆盖 XGCFG 解析与 Dump 往返、
  XGNET 的 gzip 解码、XGPATCH 的补丁解析与应用。MSVC 下用内置变异循环跑（可当 ctest 冒烟），
  `CPPLOCLIB_FUZZ_USE_LIBFUZZER=ON` + Clang 时切换为 libFuzzer + ASan。默认关闭，CI 不受影响。
- **GCC / MinGW-w64 构建（可选）**：MSVC 仍是默认工具链；新增 GNU 分支的编译选项、`-municode`
  与可执行文件的 `-static` 链接，测试与 fuzz 冒烟在 GCC 16.2（UCRT/posix）下 14/14 通过。
  XGNET 仍只走 MSVC（仓库里的静态 libcurl 是 MSVC 产物）。
- **bench**（`bench/`）：`CPPLOCLIB_BUILD_BENCH=ON` 时编两个手工基准——`xgbench_patch`
  输出补丁比例与 Make/Apply 吞吐，`xgbench_watch` 压递归监听的 Added 延迟与溢出计数。
  默认关闭，不进 ctest。

### 修复

- **XGNET 压缩炸弹防护**：`Request::maxDecompressedBytes`（默认 64 MB，`0` = 不限）限制 gunzip
  的输出量，超过立即失败并清空结果；`tests/net` 增加“161 字节 gzip 解出 128 KB”的拒绝用例，
  以及默认上限下正常解压的对照。

## [1.0.0] — 2026-11-24

首个完整的聚合版本。12 个模块 + 聚合头，全部独立可构建、独立可 `find_package`。

### 新增模块

- **XGSHELL**（`modShell/`）：单实例互斥与"唤起已有窗口"、协议/文件关联（只写 `HKCU\Software\Classes`）、
  `IShellLink` 快捷方式读写、开机自启、托盘图标、已知文件夹、`OpenUrl/RevealInExplorer`、提权重启。
- **XGCRASH**（`modCrash/`）：SEH、`std::terminate`、可选 VEH 三路汇到一份 MiniDump，固定目录 +
  保留最近 N 份 + 写完回调；栈溢出时主动跳过 VEH，避免二次崩溃。
- **XGCORE**（`modCore/`）：聚合头 `<xgcore/xgcore.h>`（`__has_include` 逐个判定）+ 版本宏 +
  运行期版本/构建时间/已编译模块清单。

### 新增能力

- **XGDL**：`TaskOptions`（期望字节数、多种哈希、优先级、镜像列表、请求头、`resume`、`mtimeMs`）；
  `.part` 断点续传（`Range: bytes=N-`，服务端忽略 Range 时自动回退全量重下）；MD5/SHA1/SHA256/SHA512 校验；
  失败时自动轮换下一个镜像；全局限速 `maxSpeedBytesPerSec`；下载完成写回 `mtimeMs`。
- **XGFS**：长路径规范化、磁盘剩余空间、目录总大小、原子目录替换、删除重试。
- **XGSECURE**（新库）：Base64 / Base64Url、密码学随机、HMAC-SHA256、AES-256-GCM 密封、PBKDF2-HMAC-SHA256。
- **XGZIP（写入端）**：`Writer`（`AddFile` / `AddMemory` / `AddDirectory` / `Commit`），store 与固定 Huffman
  deflate 两种方式；`.tmp` 原子提交；UTF-8 文件名；压不小就退回 store。
- **XGNET**：系统代理探测（含 PAC URL）、`Accept-Encoding: gzip` + 自带 gunzip（`Response::decompressed`）、
  URL/query 编解码、cookie jar（`SetCookieFile / DumpCookies / ClearCookies`）。
- **XGCFG**：`Dirty()` 脏标记、`SetOnChange` 变更回调、`Merge`（对象深合并 / 数组与标量整体替换）、
  `Binder` 结构体字段双向绑定（`Pull` 不覆盖默认值、`Push` 只写差异）。
- **XGTHREAD**：`CancelToken`（跨线程协作取消，下载/IO 统一语义）。

### 修复

- XGDL：`MoveFileEx` 与写盘线程抢同一句柄导致改名失败 → `Sink::closed` 标志 + `WaitSinkClosed` 等待收尾。
  此前偶发"文件下完了但 rename failed"就是它。
- XGDL：`curl_multi_*` 非线程安全，多线程同时 Submit 会炸 → `Engine::curlMu_` 把 `add_handle / perform /
  info_read / remove_handle / cleanup` 全部串行化。
- XGNET：确认仓库自带的静态 libcurl 编的是 `CURL_ZLIB=OFF / HTTP_ONLY=ON`，不会自动解 gzip →
  改由库自己 gunzip，README 原"没开压缩"的说明同步修正。

### 新增

- **ctest 套件**：`tests/` 下每个模块一条用例（`-DCPPLOCLIB_BUILD_TESTS=ON` 开启），
  全都不出网 —— 网络相关只打 127.0.0.1；XGDL 直接复用 demo 里的 `--selfcheck`。
  本机 13 条全绿，耗时约 17 秒。
- **GitHub Actions**：`.github/workflows/windows.yml`（`windows-latest`，不指定生成器，
  configure → build → `ctest`，约 50 秒）。CI 范围是 11 个不依赖外部的模块：XGDL / XGNET 需要静态
  libcurl，vcpkg 的 curl 包接口带 `$<LINK_ONLY:...>`、CMake 4.x 生成导出文件时会报错，因此这两者的
  回归留在本地 `--selfcheck` / demo。已在 README 中写明。

### 未做（刻意的）

- 不自更新模块、不做安装任务图、不做目录监控 —— 需要产品形态才能定，属上层领域逻辑。
- 不做证书/签名解析 —— 静态 libcurl 已走 schannel，证书校验交给系统。
- 不引 gtest —— 每个用例自带 20 行断言头，省一个依赖，也省一次 `FetchContent`。
