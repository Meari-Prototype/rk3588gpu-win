# 固件读取与解析的测试

本文件写主机自测与开发板测试。固件镜像的实际内容见 [platform.md](platform.md)。

- 文档号：`KMD-FW-LOAD`。

## 主机自测

解析器是纯逻辑代码，编译进主机程序，与 Python 工具在同一份镜像上比对。

```
pwsh -NoProfile -File test\run.ps1
```

结果：`test\out\compare.txt` 最后一行为 `TOTAL differences: 0`，控制台最后一行 `SELFTEST: PASS`；退出码 0。

| 组 | 覆盖什么 |
|---|---|
| `== CsfFwParse` | 用驱动同一份 `driver\csffw.c` 解析本板镜像，按 `tools\fwparse.py` 的格式逐 entry、逐段打印 |
| `== CsfFwParse` 的负面用例（主组内） | 坏魔数、截断、不支持的段 flags、共享段缺 SHARED、段重叠 |
| `== CsfFwParse edge cases` | 篡改镜像触发各条检查：文件头截断与主版本、entry 对齐与长度、段字段、CACHE_MODE 四个取值、空段、build info |

- 编译用 `/W4 /WX`，任何警告都算失败。
- 比对是两路输出逐行比较，再对每个 IFACE 段逐字段比较。
- 产物在 `test\out\`：`fwparse-py.txt`、`hosttest-fwparse.txt`、`compare.txt`、`hosttest.txt`。
- 打包脚本先跑这个自测，不通过就停。

## 开发板测试

装包并启动设备后，从内核日志读下面这些行。

| 判据 | 期望 |
|---|---|
| 固件路径 | `start device: firmware path <路径>` 与安装位置一致 |
| 读文件 | 出现 `fw: reading <路径>` |
| 解析 | `fw: image 282624 bytes, header 0.3 version_hash 01050000, 24 entries, 8 sections, load 0xe0000 bytes, git_sha '<sha>': ok (offset 0x0)` |
| 段装载 | 7 行 `fw: sec<k> ...`（PROT 段没有） |
| 页表与池 | `fw: 224 L3 pages mapped, 9 table pages, pool used 0xe9000 of 0x400000 (WC)` |
| bringup 汇总 | `firmware 0.3 hash 01050000, 8 sections` |
| 最终状态 | `OK: last step 'engine start' ... HwState FW_RUNNING` |

- 段数、装载字节、build info 应与 `python tools\fwparse.py firmware\mali_csffw.bin` 的输出一致。
- 逐 entry 的 `D` 行只在排障时打开。
- 回到 D0 的重装路径不读文件；冷路径的判据见 [固件重载](../reload/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-20 | 0.0.1020.1546 | `StartDevice` 自读固件并装载成功：8 段、0xE0000 字节，硬件状态到 `FW_RUNNING` |
| 2026-10-21 | 0.0.1021.2025 | 同上；页表 224 页、表页 9、池用量 0xE9000 |
