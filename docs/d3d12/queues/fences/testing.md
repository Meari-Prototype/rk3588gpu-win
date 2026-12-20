# 栅栏的测试

本文件写栅栏对象在电脑上的单测与上板时要核对的项。校验规则见 [design.md](design.md)，拒绝的原因短语见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-QUE-FENCE (object)` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测在 `src/panfrost/d3d12/tests/d3d12_fence_test.c`，经 `d3d12_ddi_area_queues` 把三个栅栏设备核心表项与两个队列表项装进表，再按运行时的方式调用。设备用假后端与假运行时建出，栅栏与队列的私有内存由用例自备。

## 单测的用例

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表 | 三个栅栏设备核心表项与两个队列表项非空；队列三项与提交项仍由本区写；命令队列表的两个 `void*` 占位保持空指针；大小回对象字节数；描述为空时大小回 0 并写原因 |
| 建拆 | `FenceCount` 取 1，`Flags` 取 0 与 1，两个 GPU 地址取（0，0）、（非 0，非 0）与（0，非 0）；两个地址与标志按原样保存；同步对象计数各加一、拆后减回；建成行与销毁行的内容；拆掉后查询函数回零值 |
| 拒绝 | `FenceCount` 取 0、2、`0xFFFFFFFF`；`Fences` 为空；`Flags` 取 2、3、`0xFFFFFFFF`。每次核对返回值、对象没有建出、计数不变与原因行 |
| 空参数 | 设备、栅栏私有内存、描述指针各为空一次 |
| 拆没有建出的对象 | 不调后端、不改计数、写一行原因；私有内存为空时同样只写原因 |
| 信号与等待 | `Value` 取 0、1、`UINT64_MAX`；`PhysicalAdapterMask` 不被改；每台设备第一次信号与第一次等待各写一行收到的值，第二次不再写；队列句柄为空、队列没有建出、操作结构为空、栅栏句柄为空、栅栏没有建出各拒绝一次 |
| 计数归零 | 建拆之后五类未释放计数回到基线；销毁设备时写出的未释放行以 `allocations=0, contexts=0, sync objects=0` 开头，其后是 `shaders=0, pipeline states=0` |

- `FenceCount`、`Flags`、两个 GPU 地址与 `Value` 的取值按开发板上还没有建栅栏的实收参数取"未定""未指定"的边界；取得实收值后按原样补入，用例旁写"开发板实测"。
- 建成行、销毁行与信号、等待的首次行由日志收集器核对；每个用例开头清空日志与计数，因此"只写一次再计数"不影响逐条核对原因行。

## 开发板上的检查

运行时在开发板上已能建成设备并建出计算与复制队列（见[命令队列的测试](../command-queues/testing.md)的开发板记录）。`d3d12probe -queue` 与 `-cmd` 的信号、等待与 CPU 等待子测试核对栅栏到值；驱动日志里的 `pfnCreateFence` 建成行与 `pfnSignalFence`、`pfnWaitForFence` 首次行写出运行时实际交来的参数，判据见[测试与回归](../../testing/README.md)。每次 `pfnDestroyDevice` 的未释放行里 `sync objects` 应为 0。

| 日期 | 驱动包 | 结果 |
|---|---|---|
| 2026-11-12 | 30.0.1112.204 | `d3d12probe -cmd` 上应用的栅栏到值（`wait=0`），记录见[提交的测试](../submission/testing.md)。本模块三行日志的原文：未核实：本模块与提交、命令队列模块的验证记录都没有摘录这几行，单测的栅栏参数因此仍按"未定""未指定"的边界取值 |

- D3D12 的栅栏在单 GPU 上由运行时经内核信号与等待 [推断]，`pfnSignalFence` 与 `pfnWaitForFence` 只用于多 GPU（链接适配器）[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandQueueDdi.cpp:42-58]；栅栏到值不说明这两个入口被调用过。下一次上板时摘录本模块三行日志的原文填入上表，再按原样补入单测（用例旁写"开发板实测"）。
