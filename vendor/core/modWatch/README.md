# XGWATCH

Windows 上的 C++17 目录监控库。基于 `ReadDirectoryChangesW`，一条后台线程 + 有界事件队列，
调用方按需 `Poll`，不注册回调。

```cpp
#include <xgwatch/xgwatch.h>

xgwatch::Watcher w;
std::string err;
xgwatch::Options opt;
opt.recursive = true;
opt.filter = L"*.json";          // 只关心根目录/子目录里的 json
if (!w.Start(L"D:\\game\\config", opt, &err)) return;

xgwatch::Event ev;
while (running) {
    while (w.Poll(ev, 0)) {                    // 每帧或每 200ms 拉一批
        if (ev.action == xgwatch::Action::Renamed)
            Reload(ev.path, ev.oldPath);
        else
            Reload(ev.path);
    }
    Sleep(200);
}
```

## 行为

| 项目 | 口径 |
| --- | --- |
| 递归 | `Options::recursive`（默认开）——子目录里的变化也报，路径是相对监控根的相对路径拼出来的绝对路径 |
| 事件 | `Added` / `Removed` / `Modified` / `Renamed`（`Renamed` 带 `oldPath`，一对 OLD/NEW 合成一条） |
| 过滤 | `filter` 为空全收；含 `*` / `?` 按**文件名**通配（`*.json`）；否则按**相对路径前缀**（`sub\logs`）。大小写不敏感，`/` 与 `\` 等价 |
| 文件/目录 | `files` / `dirs` 两个开关；删除目录时靠之前见过的目录集合判断类型，拿不到属性就按文件算 |
| 队列 | 上限 `queueCapacity`，满了丢**新的**并 `Dropped()++`；内核缓冲溢出会 `Overflows()++`（Windows 随后会重发整批） |
| 线程 | 一个 `Watcher` 一条线程；`Stop()` 取消挂起的 `ReadDirectoryChangesW` 并 join，析构自动调用 |
| 防抖 | **不做**。编辑器保存一次可能来好几条 `Modified`，合并窗口属于业务策略，放 UI 层按时间窗口合并 |
| 长路径 | 内部对 `\\?\` 做了处理，超过 `MAX_PATH` 的目录也能开 |

`MatchFilter(filter, relativePath)` 单独导出，方便调用方用自己的缓存/增量逻辑复现同一口径。

## 注意

- 内核本身会合并事件（同一文件短时间多次写可能只报一条），这是 `ReadDirectoryChangesW` 的语义，不是丢事件。
- 监控网络共享、被其他会话挂载的卷时行为依赖服务端实现，事件可能延迟或不完整。
- 目录被整体删除时，子项的 `Removed` 事件不保证逐条到达；需要精确状态就重扫一遍目录。
- `Poll` 在 `Stop()` 之后仍会把队列里剩下的事件吐完，再返回 `false`。

## 构建

```powershell
cmake -S modWatch -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

产物：`Release/xgwatch.lib`、`Release/xgwatch_demo.exe`。

```cmake
add_subdirectory(third_party/cpploclib/modWatch)
target_link_libraries(YourApp PRIVATE XGWATCH::xgwatch)
```

安装形态会导出 `xgwatchConfig.cmake`，可以 `find_package(xgwatch 1.0 REQUIRED CONFIG)` 后链接
`XGWATCH::xgwatch`。

## 示例

```text
xgwatch_demo <目录> [秒数] [过滤]
xgwatch_demo D:\game\mods 10 "*.jar"
```

## 实测（`xgt_watch`）

新增 / 修改 / 重命名 / 递归子目录 / 删除 / 通配过滤 / `Stop` 后线程退出 / 过滤规则单测，
本机约 2 秒跑完，全部走 `%TEMP%`，不依赖真实用户目录。
