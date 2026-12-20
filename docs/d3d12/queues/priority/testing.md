# 队列优先级的测试

本文件写优先级映射与退回行在电脑上的单测与上板时要核对的项。映射与退回行见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-QUE-QUEUE`、`D12-QUE-QUEUE (object)` 与 `D12-PVK-DEV` 三行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

## 单测的用例

| 文件 | 分组 | 覆盖的内容 |
|---|---|---|
| `tests/d3d12_queue_rules_test.c` | 映射 | `QueueCreationFlags` 取 0 与 1：0 映射到 MEDIUM、不退回；1 映射到 MEDIUM、退回。另取 2、3 与全 1，只看全局实时位 |
| `tests/d3d12_queue_rules_test.c` | 日志名 | LOW、MEDIUM、HIGH 三档各一次，其余取值回 `unknown` |
| `tests/d3d12_queue_test.c` | 传优先级 | 创建标志 0 与 1 时后端都收到 MEDIUM；建成行写出 `priority MEDIUM` |
| `tests/d3d12_queue_test.c` | 退回行 | 连续建两个全局实时队列，退回行只写一次；创建标志 0 不写这一行 |
| `tests/d3d12_queue_panvk_cases.c` | 假 kmod | 按 MEDIUM 建一条队列，假 kmod 记下的 `RKG_CTX_PRIV.GroupPriority` 为 MEDIUM，上下文只建一次、拆一次 |

- 退回行由日志收集器核对；每个用例开头清空日志与计数，因此"只写一次再计数"不影响逐条核对。
- 假 kmod 的 `RKG_CTX_PRIV.GroupPriority` 取内核的 LOW=0、MEDIUM=1、HIGH=2；用例按 MEDIUM=1 核对。

## 开发板上的检查

优先级入口在开发板上还走不到：运行时建设备时先建内部计算着色器与管线，停在函数表的桩上（[设备创建与销毁](../../loading/device/README.md)），期间不调用建队列入口。运行时能建成设备之后，`d3d12probe -queue` 的 `que_prio` 子测试开始核对：

- HIGH 优先级的计算队列建出；`GLOBAL_REALTIME` 只打印 `hr`。
- 每个队列的建成行 `priority` 一项为 `MEDIUM`；有全局实时请求时能看到退回行。
- 每次 `pfnDestroyDevice` 的未释放行里 `contexts` 与 `sync objects` 为 0。

判据见[测试与回归](../../testing/README.md)。
