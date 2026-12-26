---
id: VRT-KPV-ESC
title: Escape 与诊断接口的限制
paths:
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_video.h
  - driver/vmpolicy.h
  - driver/escape.c
  - driver/ddi_ctx.c
  - driver/paging.c
  - test/hosttest_core.c
---
# Escape 与诊断接口的限制

本模块管虚拟机进程能发哪些 Escape：调用方是虚拟机进程时，只放行码表里带来宾属性 `RKGPU_ESCF_GUEST` 的七个码（用户态驱动实际会发的码），其余一律拒绝。非虚拟机进程的 Escape 与不做这些限制时逐码相同，本模块只收紧虚拟机进程。

## 调用方是不是虚拟机进程

`Escape` 分发层的判定是三选一，命中任何一条就按虚拟机进程处理；三条都不命中按非虚拟机进程处理，Escape 走原路径：

| 输入 | 判定 | 依据 |
|---|---|---|
| `DXGKARG_ESCAPE.hDevice` 所属的进程对象 | 带虚拟机进程标志（`VirtualMachineProcess` 或 `VirtualMachineWorkerProcess`） | `driver/escape.c` 的 `RkgEscVmAllowed`、`driver/vmpolicy.h` 的 `RkgPvEscCallerIsVm` |
| `DXGKARG_ESCAPE.hKmdProcessHandle` 所属的进程对象 | 同上 | `[SDK: shared/d3dkmddi.h:5797-5807]` |
| `DXGKARG_ESCAPE.Flags` | `VirtualMachineData`（0x20）置位。用户态置不了这一位，系统在虚拟机路径上替它置 | `[SDK: shared/d3dukmdt.h:594-629]` |

进程标志由建进程时记进进程对象，判"是不是虚拟机进程"只看进程对象，见[能力声明与观测日志](../caps/README.md)。判定写成纯函数 `RkgPvEscCallerIsVm`，与码属性的判定 `RkgPvEscGuestAllowed` 一起在 `driver/vmpolicy.h`，内核与主机单测编同一份。

## 来宾属性

虚拟机进程能发哪些码，是码表的逐码属性：`driver/rk3588gpu_wddm.h` 第 2 节的 `RKGPU_ESCF_GUEST`（0x20），与 `RKGPU_ESCF_ADMIN`、`RKGPU_ESCF_DEVICE`、`RKGPU_ESCF_LEVEL2` 等同在码表的属性列里。放行判定只看这一位（`RkgPvEscGuestAllowed`），不另存名单；新增码时在码表行上决定带不带这一位。

带这一位的是用户态驱动实际会发的七个码。统计口径：在 mesa 的 `d3d10umd`、`panfrost/lib/kmod`、`panfrost/vulkan`、`panfrost/d3d12` 下按 `RKGPU_ESC_*`、`RKGPU_FN_*` 统计引用的码（不含测试文件，去掉 `ARGS_OFFSET`、`MAGIC`）。kmod 发 `0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C`；D3D 用户态驱动的交帧登记发 `0xC41`（宏 `RKGPU_FN_PRESENT_BLT_REG`，与码表的 `0xC41` 同值）；D3D 用户态驱动的视频能力查询与 kmod 读视频状态发 `0xE08` `[参考: mesa 334d7bfc:src/gallium/frontends/d3d10umd/video/VideoCaps.cpp:213]` `[参考: mesa 334d7bfc:src/panfrost/lib/kmod/pan_wddm_kmod_video.c:64]`。漏置这一位来宾就用不了那个码，多置违反"只收紧"。

| 码 | 名字 | 用户态哪里发的 | 虚拟机进程 | 安全虚拟机 | 理由 |
|---|---|---|---|---|---|
| `0xC00` | `PANTHOR_DEV_QUERY` | kmod 建设备时查设备能力 | 放行 | 拒绝 | 带来宾属性；安全虚拟机只认带 `DriverKnownEscape` 的 Escape |
| `0xC04` | `VM_GET_STATE` | kmod 查虚拟机状态 | 放行 | 拒绝 | 同上 |
| `0xC0A` | `GROUP_GET_STATE` | kmod 查组状态 | 放行 | 拒绝 | 同上 |
| `0xC0B` | `PANTHOR_TILER_HEAP_CREATE` | kmod 建 tiler 堆 | 放行 | 拒绝 | 同上 |
| `0xC0C` | `PANTHOR_TILER_HEAP_DESTROY` | kmod 毁 tiler 堆 | 放行 | 拒绝 | 同上 |
| `0xC41` | `PRESENT_BLT_REG` | D3D 用户态驱动的交帧登记 | 放行 | 拒绝 | 同上 |
| `0xE08` | `VIDEO_STATE` | D3D 用户态驱动的视频能力查询、kmod 读视频状态 | 放行，只交头五项 | 拒绝 | 同上；公开级只读码，不读写视频寄存器；宿主的作业计数不外泄，见下面的"来宾只收到头五项"一节 |
| `0x800`～`0x815` 诊断段 | `GET_STATE` 等 | 用户态驱动不发 | 拒绝 | 拒绝 | 管理级码在这里之前已被管理员位拒绝（虚拟机进程的管理员位恒 0） |
| `0x804` 等 8 个 EOPNOTSUPP 号段 | `POWER_ON` 等 | 用户态驱动不发 | 拒绝 | 拒绝 | 码表层对所有人返回 `STATUS_NOT_SUPPORTED`，不另写拒绝行 |
| `0xC40` | `VERSION` | 用户态驱动不发 | 拒绝 | 拒绝 | 不带来宾属性 |
| `0xC80` | `DEVICE_INFO` | 用户态驱动不发 | 拒绝 | 拒绝 | 不带来宾属性 |
| `0xCC0` | `ENGINE_CTL` | 用户态驱动不发 | 拒绝 | 拒绝 | 管理级码，管理员位已拒 |
| `0xE00` | `LOOPBACK` | 用户态驱动不发 | 拒绝 | 拒绝 | 公开级回环探针，来宾用不到 |
| `0xE01` | `DIAG_COUNTERS` | 用户态驱动不发 | 拒绝 | 拒绝 | 设备级诊断计数 |
| `0xE02`、`0xE04`～`0xE07`、`0xE09` | `PT_WALK` 等 | 用户态驱动不发 | 拒绝 | 拒绝 | 管理级码，管理员位已拒 |
| `0xE03` | `DISP_STATE` | 用户态驱动不发 | 拒绝 | 拒绝 | 公开级显示状态，不带来宾属性 |
| 码表以外的码 | 无名字 | — | 拒绝 | 拒绝 | 查表层对所有人返回 `STATUS_INVALID_DEVICE_REQUEST`，不进放行判定 |

"安全虚拟机"一列是叠加在"虚拟机进程"一列之上的第二层收紧：调用方属于安全虚拟机时，不带 `DriverKnownEscape` 的码一律拒绝，带来宾属性的七个码也不例外；带 `DriverKnownEscape` 的私有数据不是本驱动的信封，在信封校验之前另行分类，见下面的"安全虚拟机"一节。

旧私有接口的用户映射码 `0xC81` 只住在 `driver/rk3588gpu_uapi.h`，驱动里没有它的处理函数，也不在 Escape 码表里（`driver/rk3588gpu_wddm.h`）；单测断言了码表没有它。主机单测见 [testing.md](testing.md)。

## 拒绝的回法

不带来宾属性的码，DDI 返回 `STATUS_SUCCESS`，信封 `status` 写 `STATUS_ACCESS_DENIED`（0xC0000022），与现有管理级拒绝的回法相同（`driver/escape.c` 的 `RkgDxgkEscape` 权限段）。码表以外的码在查表层返回 `STATUS_INVALID_DEVICE_REQUEST`（0xC0000010），虚拟机与非虚拟机相同 `[SDK: shared/ntstatus.h:2202、:2381]`。

## 拒绝日志

拒绝经 Escape 分发层统一的拒绝记录函数 `RkgEscRefuse` 写出：每个（步骤、码）只写第一次，写码、名字、码的属性、进程对象、进程名、所属虚拟机 GUID（[虚拟机数据与安全虚拟机](../vm-data/README.md)的入口取不到时写 `unknown`）与 `Flags.Value`，`RkgEscRefuse` 另加设备与 PID；之后只计数。原文与计数器位置见 [reference.md](reference.md)。安全虚拟机另有两种拒绝原因，原文同在那份文档。

## 安全虚拟机

调用方属于安全虚拟机（安全位来自[虚拟机数据与安全虚拟机](../vm-data/README.md)的虚拟机记录）时，系统只允许它发带 `DriverKnownEscape` 标志（0x40）的 Escape `[SDK: shared/d3dukmdt.h:611]`。本驱动的两层处理：

| Escape | 结果 | 位置 |
|---|---|---|
| 不带 `DriverKnownEscape` | 一律拒绝：信封返回 `STATUS_ACCESS_DENIED`，回法与来宾属性的拒绝相同；日志写码、名字、进程与虚拟机 GUID | 来宾属性判定之前（`driver/escape.c` 的 `RkgEscVmAllowed` 安全段） |
| 带 `DriverKnownEscape` | 私有数据是系统定义的结构（开头 `D3DDDI_DRIVERESCAPETYPE`，四种），不是本驱动的信封；本驱动一种都不实现，DDI 返回 `STATUS_NOT_SUPPORTED`，日志写类型与长度 | 信封校验之前（`driver/escape.c` 的 `RkgEscSecureKnownEscape`） |

带标志的那种私有数据过不了本驱动的信封校验（magic 对不上），因此拦截必须在 `RkgDxgkEscape` 的信封校验之前；不拦，系统定义的结构只会得到 `STATUS_INVALID_PARAMETER`，写不出类型与长度。非安全虚拟机与宿主进程带这个标志时结果与不做这些判定时相同（`STATUS_INVALID_PARAMETER`）。缺省做法的依据（本项目的用户态驱动不发这类 Escape）与安全虚拟机仅由单元测试覆盖的原因见 [vm-data 的 design.md](../vm-data/design.md)。

安全虚拟机的拒绝日志同样"每个（原因、码）只写第一次"：不带标志的经 `RkgEscRefuse` 按（步骤、码）计（与来宾属性的拒绝是不同步骤，分开记），带标志的不进码表、按原因计一条。原文见 [reference.md](reference.md)。

## 来宾只收到头五项

`0xE08 VIDEO_STATE` 对虚拟机进程分两级交出参：头五项 `Size`、`Version`、`Nodes`、`VideoEnable`、`Running`（偏移 0～19）照给，其余字段（各引擎的十项计数、节点序、在途作业数的最大值，含 VDPU121 段的 `LegNode`）清 0。理由：这几段的数是宿主的全局计数，来宾读到的是信息外泄；来宾的能力查询只读头五项（mesa 的 `src/rockchip/vcore/VideoCaps.h` 的 `struct VideoState`）。

- 分级的位置：分发层 `RkgEscVmAllowed` 把"调用方是不是虚拟机进程"的一次判定结果写进 `RKG_REQ.CallerIsVm`（出参），处理函数 `RkgEscVideoState` 填完全部字段之后按它调共享头的纯函数 `RkgpuVidStateGuestScrub`（`driver/rk3588gpu_wddm.h` 第 16e.3 节）。处理函数不自己再判：再判一次要重取两个进程对象，还可能得出不同的结论。
- 清零从偏移 20 到 `Bytes`，`Bytes` 是本次写出的字节数（`RkgpuVidStateOutBytes` 的结果），因此不会写到调用方缓冲之外；容量只够版本 3、4、5 等的调用方也照此办。
- `LegNode` 必须与计数一起清 0：来宾的 kmod 按它判断有没有 VDPU121 的快照（`src/panfrost/lib/kmod/pan_wddm_kmod_video.h` 的 `pan_wddm_kmod_video_v121_counts_from_state` 在 `LegNode` 为 0 时回 false），判据函数 `LegacyV121JobJudge` 对"没有快照"判通过。只清计数而留着 `LegNode`，来宾每一帧都读到三项增量为 0、判成 `LEGACY_V121_JOB_DEFERRED`，补提满 `LEGACY_RESET_RETRY_MAX` 次之后报失败，来宾的 MPEG-1/2、MPEG-4、H.263 与 VP8 解码全部失败。
- 代价：来宾里落在 VDPU121 单元复位窗口内的那一帧不再补提（没有快照就没有补提的依据）。这一项按维护者的裁定取"不交宿主计数"。
- 日志：第一次遇到虚拟机进程的 `0xE08` 时写一行 `I`（码、字节数与调用方进程、PID），之后只在计数里累加，不再写。原文见 [reference.md](reference.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 能力位、开关 `GpuPv`、建进程时记的标志与进程名 | [能力声明与观测日志](../caps/README.md) |
| 虚拟机进程的管理员位（诊断段码的第一道拒绝） | [虚拟机进程的权限与优先级](../vm-process/README.md) |
| 安全位的来源（`SetVirtualMachineData` 的标志与虚拟机记录） | [虚拟机数据与安全虚拟机](../vm-data/README.md) |
| 来宾提交的私有数据格式与长度上限 | [提交与私有数据](../submit-private/README.md) |
| 页错误与超时复位记到哪个虚拟机进程、虚拟机强关的整组清理 | [故障归属与虚拟机退出清理](../fault-cleanup/README.md) |
| 码表、信封格式、各码的执行体 | 共享头 `driver/rk3588gpu_wddm.h` 与 `driver/escape.c` 的其余部分 |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `driver/rk3588gpu_wddm.h` 第 2 节的 `RKGPU_ESCF_GUEST` 与码表 | 来宾属性位（0x20）与带这一位的七个码 |
| `driver/vmpolicy.h` 的 `RkgPvEscCallerIsVm`、`RkgPvEscGuestAllowed` | 调用方判定与码属性判定（纯函数，单测 `VRT-KPV-ESC` 编同一份） |
| `driver/vmpolicy.h` 的 `RkgPvEscSecureAction`、`RkgPvKnownEscTypeKnown`、`RkgPvKnownEscHaveType` | 安全虚拟机的处理分类与 `DriverKnownEscape` 类型字段的判定（纯函数，单测 `VRT-KPV-DATA secure-vm` 编同一份） |
| `driver/escape.c` 的 `RkgEscVmAllowed` | 取调用方进程对象、判虚拟机进程、安全虚拟机判定、看码的来宾属性、经 `RkgEscRefuse` 写两种拒绝日志 |
| `driver/escape.c` 的 `RkgEscVmProcs`、`RkgEscCallerSecure` | 调用方的两个进程对象（设备经 `driver/ddi_ctx.c` 的 `RkgDeviceLookup` 认）与安全位（虚拟机记录；工作者进程读本对象的记录） |
| `driver/escape.c` 的 `RkgEscSecureKnownEscape` | 安全虚拟机带 `DriverKnownEscape` 的 Escape：信封校验之前分类，返回 `STATUS_NOT_SUPPORTED` |
| `driver/paging.c` 的 `RkgProcessVmName` | 进程对象里的进程名 → 日志的 `%wZ`；没名字写 `(none)`（各处共用这一个） |
| `driver/escape.c` 的 `RkgDxgkEscape` 权限段 | 管理员位与 Level 2 核对之后调 `RkgEscVmAllowed`，拒绝时信封返回 `STATUS_ACCESS_DENIED`；信封校验之前调 `RkgEscSecureKnownEscape` |
| `driver/escape.c` 的 `RkgEscRefusals`、`RkgVmKeEscSeen`、`RkgVmKeEscTimes` | 拒绝的去重与计数：前两种拒绝在 `RkgEscRefusals`（按步骤与码表下标），带 `DriverKnownEscape` 的一种单原因计 |
| `test/hosttest_core.c` 的 VRT-KPV-ESC escape-policy | 码表来宾属性的逐码断言与调用方判定的单元测试 |
| `test/hosttest_core.c` 的 VRT-KPV-DATA secure-vm | 安全虚拟机判定的单元测试 |

## 依赖

- 依赖：[能力声明与观测日志](../caps/README.md) 在建进程时记下进程标志；[虚拟机数据与安全虚拟机](../vm-data/README.md) 的 `RkgProcessVmRecord` 取所属虚拟机的 GUID；`driver/render.h` 的 `RkgProcessFromHandle`（内联） 由句柄取进程对象。
- 被依赖：[虚拟机数据与安全虚拟机](../vm-data/README.md) 的安全虚拟机限制在本模块落实（来宾属性判定之前叠加一层，见"安全虚拟机"一节）；上板判据用 [testing.md](testing.md) 的预期表。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [testing.md](testing.md) | 单测组名；`kmtprobe escmatrix` 在宿主与来宾的预期结果表；验证记录 |
| [reference.md](reference.md) | 拒绝日志原文与计数器位置 |
