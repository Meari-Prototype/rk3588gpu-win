# Mali 硬件性能计数器的设计

本文件写驱动怎样打开固件的性能计数器、怎样取样本交给工具，以及开关、Escape 0x815、日志行与工具 `kmtprobe hwcnt` 的格式。字段、握手与样本布局的外部事实见 [platform.md](platform.md)。

- 文档号：`KMD-DIAG-HWC`。

## 概述

本模块是一个实验：经 CSF 固件全局接口里的性能计数器字段，确认本板能否取到 Mali 的硬件计数器。整条路径受注册表开关 `Parameters\HwCounters` 控制：

| 开关 | 驱动的行为 |
|---|---|
| 没有、为 0 或不是 1 | 不分配环形缓冲，不写全局接口的性能计数器字段，启动日志不多一行（值不是 0 也不是 1 时写一行 `W`）。0x815 返回 `switch-off` |
| 1 | 固件装载时分配环形缓冲并映射进 AS0；每次全局初始化之后打开计数器；0x815 取样本 |

一次取样：工具发 0x815，驱动翻 `GLB_REQ.PRFCNT_SAMPLE`、写全局门铃寄存器（doorbell 0）、等应答，再把环里读取位置与写入位置之间的样本按先后原样复制到出参。工具把同一次返回的样本相加，按块打印。

## 数据与归属

| 对象 | 放在哪 | 谁写 | 生命周期 |
|---|---|---|---|
| 开关 `HwCounters` | `GPU_DEVICE.HwCounters` | `GpuReadStartParams`（`driver/device.c`），`StartDevice` 读一次 | 到下一次 `StartDevice` |
| 环形缓冲 | 固件连续池里的 64 页（256 KiB），AS0 的虚拟地址 `0x1_0000_0000` | `GpuHwcMapRing`（`driver/iface.c`） | 与池、AS0 页表相同：复位后重启与温重启保留，冷路径回到 D0 时随池重建 |
| 环的描述：CPU 指针、物理地址、字节数 | `GPU_FW.HwcRing`、`HwcRingPa`、`HwcRingBytes` | `GpuHwcMapRing` | `GpuFwRelease` 把整个 `GPU_FW` 清零 |
| 本次配置：样本数、样本字节数、L2 切片数、使能掩码 | `GPU_FW.HwcRingCount`、`HwcSampleBytes`、`HwcL2Slices`、`HwcEnableMask` | `GpuHwcEnable` | 每次全局初始化重写 |
| 已打开 | `GPU_FW.HwcActive` | `GpuHwcEnable`，持 `ReqLock` | 每次全局初始化先清再置 |
| 0x815 各失败原因的次数 | `GPU_DEVICE.HwcRefusals[]` | `GpuHwcRefuse` | 随适配器上下文 |

样本布局的判定、使能掩码与环位置的计算是纯函数，在共享头 `driver/rk3588gpu_wddm.h` 第 19 节：`RkgpuHwcLayout`、`RkgpuHwcBlockOf`、`RkgpuHwcPhysMask`、`RkgpuHwcValueEnabled`、`RkgpuHwcRingCount`、`RkgpuHwcRingPlan`。驱动、`kmtprobe` 与主机测试用同一份。固件接口的位与字段编码在 `driver/csffw.h`：`CSF_GLB_PERFCNT_*`、`CSF_PRFCNT_CONFIG`、`CSF_PRFCNT_SIZE_HW`、`CSF_PRFCNT_SIZE_FW`。

## 环形缓冲

固件装载（`GpuOpFwLoad`，`driver/fw.c`）映射完全部固件段、启用 AS0 之前，开关为 1 时调用 `GpuHwcMapRing`：

1. 从池里分 64 页，页已清零。
2. 用 `McuPtMap` 把它们映射到 AS0 的 `0x1_0000_0000`，属性为可写、不可执行、GPU 侧不缓存（模板 `0x0060000000000E43`，与共享段相同）。
3. 写一行 `I`：`hwc: ring buffer gva … pa … size 0x40000 attr …`。

- 地址取 4 GiB：固件段都在 4 GiB 以下，MCU 窗口是 `[0x04200000, 0x08000000)`，两者都不会占到这里。kbase 把环形缓冲放在同一地址。
- 映射写在 AS0 启用之前，新的页表项不需要 AS 的 `LOCK` 与 `UNLOCK`。
- 分不到或映射失败时写一行 `E`，环的指针保持 `NULL`，装载仍然继续。之后的全局初始化看到没有环，就不写全局接口。
- 环不单独释放：页属于池，随池归零。复位后重启只重拷固件段，环与它的页表项不变。

## 打开计数器

`GpuIfaceGlobalInit`（`driver/iface.c`）的 CFG 请求应答之后，开关为 1 时调用 `GpuHwcEnable`。开机、复位后重启、回到 D0 都经过这里。每次启动前重拷段，全局 input 会恢复成镜像里的初始值，计数器随之关闭。因此每次启动都重配一遍。

1. 持 `ReqLock` 把 `HwcActive` 清为假。
2. 没有环时写一行 `E` 并返回。
3. 读 `GPU_MEM_FEATURES` 算 L2 切片数，用 `RkgpuHwcLayout` 核对 `perfcnt_size` 的硬件部分等于 `1 + 1 + L2 切片数 + 着色器核心块数` 个 256 字节块，固件部分为 0。不符时写一行 `E`，写出 `perfcnt_size`、两部分字节数、块数、`MEM_FEATURES`、`shader_present`，然后返回，不写全局接口。
4. 用 `RkgpuHwcRingCount` 算样本数：不超过 32、不超过 256 KiB / 样本字节数的最大 2 的幂。本板为 32。
5. 写全局 input：`perfcnt_as = 0`、`perfcnt_base = 0x1_0000_0000`（拆成两个 32 位写）、`perfcnt_extract = 0`，前端、着色器核心、tiler、L2 与 MMU 四个使能掩码 `0xFFFF`，固件块与 CSG 块使能掩码 3，`perfcnt_csg_select` 为全部 CSG（本板 `0xFF`），`perfcnt_config = 样本数`（计数器组 0）。
6. 持 `ReqLock` 置 `GLB_REQ.PRFCNT_ENABLE`，写一行 `I`（`hwc: enable: …`），把日志落盘，写全局门铃寄存器，按 CFG 的同一个等待循环等 ack 的 bit5，上限 100 ms。
7. 没有应答：写一行 `E`（req、ack、`perfcnt_status`、`perfcnt_insert`），清掉 `PRFCNT_ENABLE` 并写全局门铃寄存器，返回。
8. 应答到了：把 `perfcnt_extract` 写成当前的 `perfcnt_insert`，记下样本数、样本字节数、L2 切片数与掩码，持 `ReqLock` 置 `HwcActive`，写一行 `I`（`hwc: enabled after … us`）。

- 任何一步失败都不影响启动：`GpuIfaceGlobalInit` 的返回值只由 CFG 应答决定。
- `ack_irq_mask` 不改：计数器的四个位不进中断屏蔽，打开计数器不会多出 `GLOBAL_IF` 中断。等应答靠循环每 1 ms 查一次。
- 固件块与 CSG 块的写法照 kbase：使能掩码至少带块头与第一组计数器，选中全部 CSG。本板的 `perfcnt_size` 固件部分为 0，样本里没有这两类块。

### 两个事件

`HwcActive` 为真时，`GpuIfaceGlbEvents` 除了 `GLB_IDLE`，也把 `PRFCNT_THRESHOLD` 与 `PRFCNT_OVERFLOW` 两位的 ack 写回 req。当这两位一直不写回时，req 与 ack 一直不同，之后每次进入该函数都会写一行事件日志。因此一并写回。`HwcActive` 为假时，该函数的行为与没有本模块时相同。

## 取一次样本

### 锁

0x815 在诊断段，属性是管理级 + Level 2（与 0x80D～0x814 相同）。`RkgEscDiag`（`driver/escape.c`）的分支：

1. 取入参，`timeout_ms` 钳位到 100 ms。
2. 取出参（至少 96 字节），清零。
3. 入参 `flags` 不是 0：`bad-args`。开关不是 1：`switch-off`。两者都不获取锁。
4. 获取 `CtlLock`，最多等 2 s，无法获得时：`busy`。
5. 共享获取 `HwGate`，调用 `GpuHwcSample`，放 `HwGate`，放 `CtlLock`。

- `CtlLock` 与启动、慢复位、电源切换互斥；TDR 的复位不持 `CtlLock`、持 `HwGate` 独占。因此 0x815 两把锁都获取，才与全部复位路径互斥。顺序是先 `CtlLock` 后 `HwGate`，与驱动的锁层次一致。
- 引擎运行时仍然受理：采样只翻 `GLB_REQ` 的一位，不改中断屏蔽，不停引擎。看门狗的 PING 同样在引擎运行时改 `GLB_REQ`，两者的位不同，读改写都持 `ReqLock`。
- 信封 `status` 恒为成功，采样的成败在出参 `result` 与 `reason`，与操作类诊断码的写法相同。

### 步骤

`GpuHwcSample`（`driver/iface.c`）：

1. `HwOn` 为假、`HwState` 不是 `FW_RUNNING` 或接口未就绪：`not-ready`。
2. 持 `ReqLock` 读 req 与 ack。`HwcActive` 为假或 ack 的 `PRFCNT_ENABLE` 为 0：`not-active`。
3. 记下 `perfcnt_extract` 与 `perfcnt_insert`。req 与 ack 的 bit6 相同时翻转 bit6；不同时表示上一次请求超时后仍未应答，不再翻转，继续等它。
4. 写全局门铃寄存器，等 ack 的 bit6 与 req 相同，上限为入参的 `timeout_ms`。超时：`timeout`。
5. 读 `perfcnt_insert`，用 `RkgpuHwcRingPlan` 算要复制的样本：只取最新的，个数不超过环的样本数，也不超过出参放得下的个数；其余计入 `dropped`。
6. 以 4 字节对齐的读复制样本，按先后排列在出参的 96 字节之后。
7. 把已取走位置上每块的使能掩码清 0，屏障，再把 `perfcnt_extract` 写成 `perfcnt_insert`。当固件某一圈没有写某块时，这一块的掩码保持 0，下一圈不会把上一圈的数据当成新样本。
8. 填出参，写一行 `D`（`hwc: sample: …`），返回写出的字节数。

### 失败原因与日志

同一原因只在第一次写日志，之后只计数；出参 `refusals` 带本原因的累计次数。

| `reason` | 名字 | `result` | 第一次的日志行 |
|---|---|---|---|
| 1 | `switch-off` | `STATUS_NOT_SUPPORTED` | `W escape HWC_SAMPLE refused: HwCounters <值> (service key Parameters\HwCounters; …)` |
| 2 | `bad-args` | `STATUS_INVALID_PARAMETER` | `W escape HWC_SAMPLE refused: rkgpu_esc_hwc_in.flags <值> (must be 0)…` |
| 3 | `busy` | `STATUS_DEVICE_BUSY` | `W escape HWC_SAMPLE refused: CtlLock not acquired within 2000 ms …` |
| 4 | `not-ready` | `STATUS_DEVICE_NOT_READY` | `W escape HWC_SAMPLE refused: HwOn <值>, HwState <名字>, IfaceReady <值> …` |
| 5 | `not-active` | `STATUS_INVALID_DEVICE_STATE` | `W escape HWC_SAMPLE refused: HwCounters 1 but the counters are off: HwcActive <值>, ring <指针>, GLB_ACK <值> …` |
| 6 | `timeout` | `STATUS_IO_TIMEOUT` | `E escape HWC_SAMPLE: GLB_REQ.PERFCNT_SAMPLE not acked within <ms> ms: req … ack … perfcnt_extract … perfcnt_insert … -> … perfcnt_status …` |

### 0x815 的入参与出参

入参 `rkgpu_esc_hwc_in`（8 字节）：`timeout_ms`（0 或大于 100 按 100）、`flags`（恒 0）。

出参 `rkgpu_esc_hwc_out`（96 字节）之后接 `sample_count` 个样本，每个 `sample_bytes` 字节。出参 `args_size` = 96 + `sample_count × sample_bytes`。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `result` | NTSTATUS，0 = 取到了样本（`sample_count` 可以为 0） |
| 4 | `reason` | 上表的原因，0 = 成功 |
| 8 | `refusals` | 本原因的累计次数（成功时为 0） |
| 12 | `perfcnt_size` | 控制区原值 |
| 16 | `sample_bytes` | 每个样本的字节数 |
| 20 | `ring_count` | 环形缓冲的样本数 |
| 24 | `sample_count` | 返回的样本数 |
| 28 | `dropped` | 环里已有但没有复制的样本数 |
| 32 | `extract` | 采样前的读取位置 |
| 36、40 | `insert_before`、`insert_after` | 采样前后固件的写入位置 |
| 44、48 | `glb_req`、`glb_ack` | 采样后的 `GLB_REQ`、`GLB_ACK` |
| 52 | `perfcnt_status` | 输出区原值 |
| 56 | `wait_us` | 写全局门铃寄存器到应答的微秒数 |
| 60 | `l2_slices` | L2 切片数 |
| 64 | `enable_mask` | 四类块的使能掩码 |
| 72 | `shader_present` | 64 位 |
| 80 | `ring_gva` | 环形缓冲在 AS0 里的地址 |

## kmtprobe hwcnt

`tools/kmtprobe.c` 的 `CmdHwcnt`。参数 `-Samples N`（1～1000，缺省 5）、`-IntervalMs M`（0～60000，缺省 1000）；这两个参数只能与 `hwcnt` 一起用。

每次 0x815 之后：

1. 一行汇总：`HWCNT sample=<次> ms=… ring_samples=… dropped=… extract=… insert=<前>-><后> wait_us=… req=… ack=… perfcnt_status=… perfcnt_size=… sample_bytes=… ring=… l2=… shader_present=… enable=… ring_gva=… layout=… blocks=…`。
2. 每个有数据的块一行：`HWCNT sample=<次> block=<类型><序号> ts=<最新时间戳> enable=<各样本掩码按位或> data_samples=<有数据的样本数>/<返回的样本数>`，后接这些样本相加后不为 0 的计数器 `名字=值`；没有名字的下标写 `c<下标>=值`。行长到 3500 字节时以 `… cont` 续写下一行。
3. 块的类型名：`fe`、`tiler`、`memsys`、`shader`。着色器核心的序号就是核号。

最后一行 `HWCNT summary ok=<成功次数> of <次数> gpu_active=<逐次的前端 GPU_ACTIVE>`，然后是 `RESULT`。

样本行里带 `ring_gva`（环的 GVA）、`enable`（各样本使能掩码按位或）与 `perfcnt_status`：三者说明环已映射到 AS0、计数器开着、`PERFCNT_EN` 已应答。开发板判据因此按第 1 个样本核这三项与开关（受理即 `HwCounters` 1 进了本次加载），不读加载时的 `hwc:` 日志行——内核日志几十秒就轮转一份，加载行常被转走，见 [testing.md](testing.md) 的开发板测试。

| 情况 | 输出 | 退出码 |
|---|---|---|
| 每次都取到样本、布局核对通过 | `RESULT PASS` | 0 |
| 返回 `switch-off`、`not-active` 或 `bad-args` | 一行 `FAIL` 写出原因，不再重试；`RESULT FAIL` | 1 |
| 某次 `timeout`、`busy` 或 `not-ready` | 该次一行 `FAIL`，继续下一次；`RESULT FAIL` | 1 |
| 通道或信封错（驱动没有 0x815、非管理员等） | 一行 `FAIL` 写出提示；`RESULT FAIL` | 1 |
| 没有本驱动的适配器 | 适配器列表与 `RESULT INFO` | 0 |

计数器名按 Mali-G710 的硬件布局，下标与依据见 [platform.md › 计数器名与下标](platform.md#计数器名与下标)。

## 并发与 IRQL

| 函数 | IRQL | 持有的锁 |
|---|---|---|
| `GpuHwcMapRing` | `PASSIVE_LEVEL` | `CtlLock`（固件装载） |
| `GpuHwcEnable` | `PASSIVE_LEVEL` | `CtlLock`（开机、慢复位、电源切换）或 `HwGate` 独占（TDR）；读改写 req 与写 `HwcActive` 另持 `ReqLock` |
| `GpuHwcSample` | `PASSIVE_LEVEL` | `CtlLock` 与 `HwGate` 共享；读改写 req 另持 `ReqLock` |
| `GpuIfaceGlbEvents` 读 `HwcActive` | DPC 或 `PASSIVE_LEVEL` | `ReqLock` |

环与共享段都只做 4 字节对齐的 `volatile` 读写：池在 CPU 侧是写合并或不缓存映射。

## 设计选择

依据里的 `kbase/` 是工作区里 Arm kbase 源码副本的目录，位置与版本见 [platform.md › 依据所用的第三方源码](platform.md#依据所用的第三方源码)。

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 缺省关闭，开关为 1 才分配与写全局接口 | 性能计数器从没在本板上用过；写错全局接口可能使 MCU 不应答，缺省路径必须与没有本模块时相同 | 缺省打开 | 维护者决定 |
| 环放在 AS0 的 4 GiB，映射在固件装载时、AS0 启用之前 | 与 kbase 同一地址；启用前写的页表项不需要 AS 刷新；与固件段和 MCU 窗口都不重叠 | 运行时映射进 MCU 窗口（要 `LOCK`/`UNLOCK` 与引擎侧的分配器） | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c:43]` |
| 每次全局初始化重配 | 重拷段把全局 input 恢复为初始值，复位后计数器自动关闭 | 只在开机时配一次 | 代码 |
| 不改 `ack_irq_mask`，按循环等应答 | 不给 DPC 增加新的中断来源；等待只发生在启动与 0x815 里 | 照 kbase 打开四个位的中断 | 代码 |
| 0x815 返回环里的全部新样本，由工具相加 | 固件也会自己写样本；只给最新一个会丢掉两次调用之间的一部分计数 | 驱动只返回最新样本，或在驱动里相加 | `[参考: kbase/hwcnt/backend/mali_kbase_hwcnt_backend_csf.c:765-806]` |
| 环 32 个样本，不处理 `THRESHOLD` | 工具按秒取样，32 个足够；实验不需要后台线程 | kbase 的 128 个与阈值工作线程 | 代码 |
| 0x815 获取两把锁、不拒绝运行中的引擎 | 取样本本来就要在 GPU 忙时做；锁保证不与任何复位并发 | 照 0x80D 在引擎运行时拒绝 | 代码 |
