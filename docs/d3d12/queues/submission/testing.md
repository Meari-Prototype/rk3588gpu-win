# 提交的测试

本文件写提交在电脑上的单测与上板时要核对的项。流程见 [design.md](design.md)，接口见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-QUE-QUEUE (object)` 一行 `OK`，其中含下面的前端提交用例；`D12-PVK-DEV` 一行 `OK`，其中含 PanVK 一侧的提交用例；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告（按原编译命令加 `/WX` 另编）；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

提交入口装进命令队列表这一步由填表入口的单测 `src/panfrost/d3d12/tests/d3d12_ddi_tables_test.c`（`D12-LOAD-DDI (fill)`）核对：照开发板实测的调用（`TableType=2 TableSize=56 TableNum=0`，只给这一张表）填表后，`pfnExecuteCommandLists`、`pfnSignalFence` 与 `pfnWaitForFence` 三项等于实现，不是桩。

前端提交的用例在 `src/panfrost/d3d12/tests/d3d12_queue_test.c`，经 `d3d12_ddi_area_queues` 装好命令队列表之后调用 `pfnExecuteCommandLists`。设备用假后端与假运行时建出，命令列表对象与命令缓冲由用例自备；假后端记录提交的条数、命令缓冲数组的前几项与信号点，假运行时记录 `pfnSetErrorCb` 收到的 `HRESULT`。

PanVK 一侧的提交用例在 `src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c`，由 `d3d12_panvk_device_test` 在内部逻辑设备建成之后、拆掉之前调用。用例在假 kmod 设备上建一条队列、建命令池、分配并录制空命令缓冲，再提交。假 kmod 的 GPU 信号立即写值，因此 CPU 等待走快路径，看不到内核调用。

## 单测的用例

| 分组 | 覆盖的内容 |
|---|---|
| 前端：一张列表 | 一张三张命令缓冲的 `DIRECT` 列表交给计算队列：后端收到 3 条、按次序、信号点 1；提交次数与最后一个点各为 1；没有 `pfnSetErrorCb` |
| 前端：三张列表 | 三张列表（2 + 1 + 2 条命令缓冲）交给复制队列：后端收到 5 条并按列表次序拼接；信号点 1 |
| 前端：0 张列表 | `Count` 为 0 时不调后端、提交次数与点不变、没有 `pfnSetErrorCb` |
| 前端：拒绝 | 空句柄、魔数错、未关闭、`BUNDLE`、列表的 `QueueFlags` 与队列不符、命令缓冲数组为空而条数非 0、列表数组为空而条数非 0：整批不交，`pfnSetErrorCb` 收到 `D3DDDIERR_DEVICEREMOVED`，原因行写出字段、取值与报出的错误码；设备被标成已移除 |
| 前端：没有队列后端 | 后端表的 `queue_submit` 为 NULL：不提交、提交次数与点不变，`pfnSetErrorCb` 收到 `D3DDDIERR_DEVICEREMOVED`（不是 `E_FAIL`），原因行写出命令缓冲条数；设备被标成已移除 |
| 前端：后端失败 | 后端回 `E_OUTOFMEMORY` 时 `pfnSetErrorCb` 收到 `E_OUTOFMEMORY`，设备不置位；回 `E_FAIL` 或 `DXGI_ERROR_DEVICE_REMOVED` 时收到 `D3DDDIERR_DEVICEREMOVED` 且设备置位；两种情况提交次数与点都不前进 |
| 前端：设备已移除 | 已置位时提交：整批丢弃、不调后端、`pfnSetErrorCb` 已经报过时不再报，丢弃的批数加一，第一次丢弃写一行；两条队列各自丢弃时 `pfnSetErrorCb` 只收到一次；两个线程各提交 50 次时报告一次、丢弃与提交次数之和为 100；后端提交失败与拆队列超时、移除码、成功四种结果分别核对是否置位，拆队列不报告 |
| 前端：并发 | 同一队列两个线程各提交 50 次：后端共收到 100 次，信号点严格递增到 100，提交次数与最后一个点各为 100 |
| 后端表 | 经真的 PanVK 后端表建一条队列、提交一次空批，得点 1；拆掉后假 kmod 的上下文建拆各一次 |
| 0 个命令缓冲 | 提交得点 1；`panvk_d3d12_internal_queue_wait` 等点 1 成功、等点 2 超时 |
| 一个空命令缓冲 | 在内部逻辑设备上建命令池、分配两个主命令缓冲并录制结束；提交其中一个得点 2；等点 2 成功、等点 3 超时；假 kmod 的提交计数加一、GPU 信号计数加二（两次提交各一次） |
| 拆队列 | 最后一个点已到时拆队列，假 kmod 的上下文拆一次 |
| 提交失败 | 假 kmod 的提交注入失败后提交返回错误、点不前进、没有 GPU 信号；拆队列后上下文、栅栏、分配与 tiler heap 的建毁次数配平 |

- 提交失败会把内部设备记为丢失（PanVK 的提交路径如此），因此这一项放在最后，测完就拆逻辑设备。
- 前端用例的输入是 0 张、1 张与 3 张命令列表（`Count` 取 0、1、3），命令缓冲条数取 1、2、3、5。开发板上取得 `ExecuteCommandLists` 的实收参数之后，按原样补入命令列表的条数与内容。

## 开发板上的检查

在开发板上设 `RK_D3D12=1`，运行 `d3d12probe.exe -cmd`，读探针输出与同一进程的驱动日志。

| 看什么 | 行 | 判据 |
|---|---|---|
| 提交入口是不是桩 | `ddi stub: command queue pfnExecuteCommandLists, not implemented` | 不应出现。出现时命令没有交到 GPU：栅栏仍然到值，读回全是初值 |
| 提交的次数 | `pfnDestroyCommandQueue: queue <地址> destroyed: submissions <次数>, last point <点>` | 交过命令列表的队列，次数与点都大于 0 |
| 提交被拒绝 | `pfnExecuteCommandLists: ` 开头的原因行（[reference.md](reference.md)） | 不应出现；出现时取行里的字段与取值 |
| 设备移除的处置 | `device <地址> removed: first seen at`、`pfnExecuteCommandLists: queue <地址>: device <地址> is removed,`、`pfnDestroyDevice: device <地址> was removed (first at` | 普通运行不应出现；出现时记下第一次置位的地方、丢弃的批数与没再报的次数，再按[设备移除与恢复的测试](../../integration/device-removed/testing.md)的 A 段核对 |
| 命令的结果 | 探针的 `TEST cmd_copy`、`cmd_barrier`、`cmd_wbi`、`cmd_reuse` 与计算队列的 `cmd_ts` | 前四项 `diff=0`；`cmd_ts` 的 `t1` 大于 `t0` |

- `d3d12probe -queue` 只用 `Signal` 与 `Wait`，不交命令列表，不经过提交入口。
- `que_order` 子测试核对跨队列的等待与信号次序，判据见[测试与回归](../../testing/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | —（未上板） | 加入提交入口后，x64 单测 145 条、`Ok: 144`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 21 条，`D12-PVK-DEV` 的提交用例全过：0 个命令缓冲得点 1、一个空命令缓冲得点 2、等点 2 成功、假 kmod 的提交与信号计数对得上、提交失败返回错误且点不前进。`panvk_d3d12_queue.c`、`d3d12_queue_panvk_cases.c` 与两条 api 用例按原命令加 `/WX` 另编：x64 四个单元、ARM64 的 `panvk_d3d12_queue.c` 各退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,611,264 字节（基线 17,608,704，+2,560），仍只导出 `OpenAdapter12`。 |
| 2026-11-09 | —（未上板） | 加入前端 `pfnExecuteCommandLists` 后，x64 单测 146 条、`Ok: 145`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 22 条，`D12-QUE-QUEUE (object)` 的提交用例全过：一张与三张列表按次序拼接、0 张不提交、七种拒绝整批不交且 `pfnSetErrorCb` 收到 `E_INVALIDARG`、后端 `E_OUTOFMEMORY` 与 `E_FAIL` 分别报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`、同一队列两个线程各提交 50 次点严格递增到 100。`d3d12_queue.c`、`d3d12_queue_area.c`、`d3d12_queue_test.c`、`d3d12_fake_backend.c` 按原命令加 `/WX` 另编：x64 四个单元、ARM64 的两个驱动单元各退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,624,064 字节（基线 17,608,704，+15,360），仍只导出 `OpenAdapter12`。 |
| 2026-11-12 | 30.0.1112.204 | `d3d12probe -cmd`：提交入口第一次在开发板上被调用，落在桩上，驱动日志是 `ddi stub: command queue pfnExecuteCommandLists, not implemented`。命令没有交到 GPU：`cmd_copy`、`cmd_barrier` 的 `diff=718848`，`cmd_wbi` 的 `diff=31`，`cmd_reuse` 的 `diff=32448`，计算队列 `cmd_ts` 的 `t0=0 t1=0`；栅栏仍然到值（`wait=0`），内核日志没有页错误。原因：`d3d12_ddi_area_queues` 在设备核心表的指针为空时提前返回，而运行时填命令队列表（`TableType=2 TableSize=56 TableNum=0`）时只给这一张表，命令队列表的三项因此保持桩。 |
| 2026-11-12 | —（未上板） | `d3d12_ddi_area_queues` 改为两张表各判各的。x64 单测 `d3d12` 套件的 `D12-LOAD-DDI (fill)`、`D12-QUE-QUEUE (object)`、`D12-QUE-FENCE (object)` 与 `D12-CMD-LIST (object)` 都是 `OK`；`D12-LOAD-DDI (fill)` 新加的"一次只填一张表"一组核对设备核心表、命令列表表与命令队列表单独填出的内容与同时交给十个区填出的内容逐字节相同。改动的三个驱动单元按原命令加 `/WX` 另编，x64 与 ARM64 各退出码 0、诊断 0 条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12`。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
