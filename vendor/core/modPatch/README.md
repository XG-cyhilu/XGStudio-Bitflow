# XGPATCH

Windows 上的 C++17 二进制差量库：`Make(old, new) → patch`，`Apply(old, patch) → new`。
不是通用压缩，目标是**更新包**——旧版本还在本地，只需要传输"变了的那部分"。

```cpp
#include <xgpatch/xgpatch.h>

xgpatch::Stats st;
std::string err;
if (!xgpatch::Make(L"D:\\app\\old.dat", L"D:\\app\\new.dat", L"D:\\dl\\app.xgp", {}, &st, nullptr, &err))
    return;

// 下载完补丁后：
if (!xgpatch::Apply(L"D:\\app\\old.dat", L"D:\\dl\\app.xgp", L"D:\\app\\app.dat", {}, &st, nullptr, &err))
    return;
```

## 算法

1. **内容定义分块（CDC）**：用滚动 gear 哈希逐字节扫文件，`hash & (avg-1) == 0` 且长度在
   `[min, max]` 之间时切一刀。切点只由内容决定，所以在中间插入/删除一段，后面的块不会整体错位。
2. **旧文件建索引**：`64 位块哈希 → (偏移, 长度)`，同一哈希保留多个候选。
3. **新文件逐块查表**：命中且逐字节比对通过 → 写 `COPY(旧偏移, 长度)`；没命中 → 攒进 `LITERAL`，
   攒到 4 MB 落一条。
4. **落盘**：补丁先写 `<patch>.xgp.tmp`，回填头部后 `MoveFileEx(REPLACE_EXISTING|WRITE_THROUGH)`；
   应用侧同理，校验通过才覆盖目标。

默认块参数：最小 16 KB / 平均 64 KB / 最大 256 KB，可按文件类型调。平均块向下取 2 的幂，
`min`/`max` 不合法会自动收敛到 `[256, avg × 16]`。

## 补丁格式（小端）

| 偏移 | 类型 | 内容 |
| --- | --- | --- |
| 0 | 8 字节 | 魔数 `XGPATCH1` |
| 8 | u64 | 旧文件大小 |
| 16 | u64 | 新文件大小 |
| 24 | u32 | 生成时的平均块大小（诊断用） |
| 28 | u32 | 新文件整文件 CRC32 |
| 32 | u32 | 头部 CRC32（前 32 字节） |
| 36 | 操作流 | `0x00` END / `0x01` COPY(varint 偏移, varint 长度) / `0x02` LITERAL(varint 长度, 原始字节) ... |

`varint` 是 LEB128。应用端会检查：COPY 的偏移与长度不越界、LITERAL 不超过剩余输出、
总输出等于 `newSize`、CRC 一致、END 后不允许有尾随字节。

## 保证与边界

- **原子性**：失败不会留下半个目标文件，原文件保持不变（临时文件会删掉）。
- **新路径可与旧路径相同**：先写临时文件，成功后才替换。
- **校验**：默认校验整文件 CRC32。只防传输/写盘损坏，不防恶意构造的补丁——补丁来源要自己保证可信。
- **内存**：常驻只有块索引（每块几十字节）和 4 MB 字面量缓冲；不整文件读入内存。
- **补丁不一定更小**：新旧完全无关时，补丁 ≈ 新文件大小 + 头/操作开销。是否值得走差量由调用方判断
  （例如 `patchBytes > newBytes * 0.9` 就改下全量）。

## API

| 接口 | 说明 |
| --- | --- |
| `Make(old, new, patch, opt, stats*, progress*, err*)` | 生成补丁；`progress` 的 `bytesTotal = oldSize + newSize` |
| `Apply(old, patch, new, opt, stats*, progress*, err*)` | 应用补丁；`bytesTotal = newSize` |
| `Inspect(patch, Info&, err*)` | 只读头，拿到新旧大小与 CRC，适合下载前展示 |
| `MakeOptions` | `minBlock / avgBlock / maxBlock` |
| `ApplyOptions` | `verify`（默认 true） |
| `Stats` | 旧/新/补丁字节数、COPY/LITERAL 各多少 op、各多少字节 |

同步接口，不内置线程；要后台执行就丢给 `XGTHREAD::Pool`，进度读 `Progress` 的原子计数。

## 构建

```powershell
cmake -S modPatch -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

```cmake
add_subdirectory(third_party/cpploclib/modPatch)
target_link_libraries(YourApp PRIVATE XGPATCH::xgpatch)
```

安装形态导出 `xgpatchConfig.cmake`，可 `find_package(xgpatch 1.0 REQUIRED CONFIG)`。

## 示例

```text
xgpatch_demo make  old.bin new.bin delta.xgp
xgpatch_demo apply old.bin delta.xgp out.bin
xgpatch_demo info  delta.xgp
```

## 实测（`xgt_patch`）

2 MB 随机数据：中间插入 8 KB、删除 4 KB、替换 16 KB、尾部追加 32 KB，
补丁约为新文件的 6%–8%，应用后逐字节相等；另覆盖同路径应用、空文件、完全相同、
错旧文件（同大小/不同大小）、坏头、截断补丁、进度计数。本机约 1 秒。
