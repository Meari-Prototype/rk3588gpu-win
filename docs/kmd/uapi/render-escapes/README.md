---
id: KMD-UAPI-RESC
title: 渲染类 Escape
paths:
  - driver/escape.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_uapi.h
  - driver/render.h
  - driver/ddi.c
  - driver/ddi_ctx.c
  - driver/dispout_calc.c
  - driver/engine.c
  - driver/vm.c
  - driver/group.c
  - driver/heap.c
  - driver/ureq.c
  - driver/ureq.h
---
# 渲染类 Escape

渲染类 Escape 是 D3D 用户态驱动与工具查询 GPU、设备与上下文状态的通道。0xC00 段共 10 个码：GPU 参数、虚拟地址空间与任务组状态、tiler 堆、版本、设备信息、引擎启停，另有一个码把呈现用的 GPU 拷贝模板登记给交帧的上下文，一个码查询一个源的两个最接近呈现时长。

## 职责

- 处理 0xC00 段的 10 个码：`PANTHOR_DEV_QUERY`、`VM_GET_STATE`、`GROUP_GET_STATE`、`PANTHOR_TILER_HEAP_CREATE`、`PANTHOR_TILER_HEAP_DESTROY`、`VERSION`、`PRESENT_BLT_REG`、`PRESENT_DURATION_QUERY`、`DEVICE_INFO`、`ENGINE_CTL`。
- 把参数结构里的“指针”字段当作相对缓冲起点的偏移解析，结果写回同一块缓冲。
- 把呈现用的 GPU 拷贝模板流登记到交帧的上下文：普通、红蓝交换、10 位转换三段，登记副本随上下文销毁释放。
- 回答一个源的呈现时长查询：两个最接近的可达时长与原因码来自显示模块的帧长引擎，本段只做校验与转发。
- 只对虚拟机进程放行用户态驱动实际要发的 6 个码，其余码返回访问拒绝。

码表、字段与返回码见 [reference.md](reference.md)；分发流程、加锁与设计选择见 [design.md](design.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 入口、码表与放行 | `KMD-UAPI-RESC-ENTRY` | 信封校验、查码表、权限判定、虚拟机进程放行、安全虚拟机的分类、按段分发；引擎入口门槛 | `driver/escape.c` 的 `RkgDxgkEscape`、`RkgEscFind`、`RkgEscSegIndex`、`RkgEscEngineEnter`、`RkgEscEngineLeave`、`RkgEscVmAllowed`、`RkgEscVmProcs`、`RkgEscCallerSecure`、`RkgEscSecureKnownEscape`；`driver/vmpolicy.h` 的 `RkgPvEscGuestAllowed`、`RkgPvEscCallerIsVm`、`RkgPvEscSecureAction` |
| 查询与状态 | `KMD-UAPI-RESC-QUERY` | 7 个查询与状态码的数据来源、就绪门槛、对象定位与校验 | `driver/escape.c` 的 `RkgEscRender` 中这 7 个码的分支；`driver/engine.c` 的 `RkgIo_PANTHOR_DEV_QUERY`、`RkgIo_VERSION`、`RkgIo_DEVICE_INFO`、`RkgEngineQueryInfo`、`RkgQueryTimestamp`；`driver/vm.c` 的 `RkgVmEscGetState`；`driver/group.c` 的 `RkgGroupEscGetState`；`driver/heap.c` 的 `RkgHeapEscCreate`、`RkgHeapEscDestroy`、`RkgHeapCreate`、`RkgHeapDestroyLocked`；`driver/jobseq.c` 的 `JsHeapCheckCreate`；`driver/ureq.c` 的偏移助手 |
| 呈现拷贝登记 | `KMD-UAPI-RESC-PBLT` | 载荷校验、覆盖与清除、副本存放与释放、计数 | `driver/escape.c` 的 `RkgEscPresentBltReg`、`RkgEscPBltReasonName`；`driver/dispout_calc.c` 的 `RkgDispCalcPBltRegCheck`、`RkgDispCalcPBltRegField`、`RkgDispCalcPBltGroupOk`、`RkgDispCalcPBltFmtOk`、`RkgDispCalcPBltFmt10`、`RkgDispCalcPBltConvVa`、`RkgDispCalcPBltConvReady`；`driver/ddi_ctx.c` 的 `RkgContextDestroy` |
| 引擎启停 | `KMD-UAPI-RESC-ENG` | 3 个子操作的结果、故障注入与致命错误推迟两个测试钩子、有界等待 | `driver/escape.c` 的 `RkgEscRender` 中 `ENGINE_CTL` 分支；`driver/engine.c` 的 `RkgIo_ENGINE_CTL`、`RkgEngineStartLocked`、`RkgEngineStopLocked`、`RkgResetManual`；`driver/group.c` 的 `RkgSchedDeferFatalArm` |

呈现时长查询（`0xC42`）没有单独的微模块：载荷校验与转发在 `RkgEscPresentDurationQuery`，两个最接近值的计算在[呈现时长与 48 Hz 刷新](../../../display/scanout/present-duration/README.md)。

## 边界

| 不归本模块 | 归谁 |
|---|---|
| 跨号段的信封与码表校验的完整顺序、权限级别的定义 | [诊断类 Escape](../../diagnostics/diag-escapes/README.md) |
| 经 QueryAdapterInfo 上报的接口版本与 GPU 参数 | [适配器私有信息](../adapter-private-info/README.md) |
| 创建上下文与提交命令的私有数据格式 | [上下文与提交私有数据](../submit-private-data/README.md) |
| 呈现时往 DMA 缓冲写参数块与调用、提交路径认呈现记录 | [blit 与颜色填充类 Present](../../../display/present/blt-present/README.md)、[上下文与提交私有数据](../submit-private-data/README.md) |
| 0x800 段诊断 Escape（寄存器、日志、PING、页表遍历） | [诊断类 Escape](../../diagnostics/diag-escapes/README.md) |
| 0xE00 段的码（回环、计数、页表遍历、显示状态、链路、HDCP） | [诊断类 Escape](../../diagnostics/diag-escapes/README.md)、[计数器与故障注入](../../diagnostics/counters-fault-injection/README.md) |
| 呈现时长的可达时长、固定帧长与三个用户态驱动的回答 | [呈现时长与 48 Hz 刷新](../../../display/scanout/present-duration/README.md) |
| GPU 参数取值的硬件来源（寄存器、CSF 共享段） | [硬件访问](../../hw-access/README.md)、[固件](../../firmware/README.md) |
| tiler 堆池的内存与 chunk 管理 | [内核缓冲](../../memory/kernel-buffers/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/escape.c` | DDI 入口 `RkgDxgkEscape`；渲染段分发 `RkgEscRender`；引擎门槛 `RkgEscEngineEnter`、`RkgEscEngineLeave`；呈现 BLT 登记 `RkgEscPresentBltReg`；呈现时长查询 `RkgEscPresentDurationQuery`；虚拟机放行 `RkgEscVmAllowed`、`RkgEscSecureKnownEscape` |
| `driver/rk3588gpu_wddm.h` | §1 信封；§2 码表 `RKGPU_ESC_TABLE` 与属性位；`RKGPU_WDDM_ABI_VERSION`；§5 渲染段说明 |
| `driver/rk3588gpu_uapi.h` | §4～§6 参数结构（与 panthor 的 UAPI 逐字段相同）；§7 呈现 GPU 拷贝的登记载荷 `RKG_PRESENT_BLT_REG`；§7.1 呈现时长的查询载荷 `RKG_PRESENT_DURATION_QUERY`；§2 的 `RKGPU_ST_*` 结果码 |
| `driver/render.h` | `RKG_CONTEXT` 的登记副本 `PBltReg`、`PBltValid`、`PBltLock`；登记计数记在 `RKG_WSTAT` 的 `PBlt*` 字段 |
| `driver/ddi.c`、`driver/ddi_ctx.c` | `RkgCreateUserContext`、`RkgContextDestroy` 里登记副本的释放（`ddi_ctx.c`）；停设备时输出 `present blt reg counts` 行（`ddi.c`） |
| `driver/dispout_calc.c` | 核登记载荷的纯函数 `RkgDispCalcPBltRegCheck`、原因名 `RkgDispCalcPBltReasonName`、模板选择与转换模板地址派生 |
| `driver/engine.c` | `RkgIo_PANTHOR_DEV_QUERY`（拷入拷出）与 `RkgEngineQueryInfo`（应答内容）、`RkgIo_VERSION`、`RkgIo_DEVICE_INFO`、`RkgIo_ENGINE_CTL` |
| `driver/vm.c`、`driver/group.c`、`driver/heap.c` | `RkgVmEscGetState`、`RkgGroupEscGetState`、`RkgHeapEscCreate`、`RkgHeapEscDestroy` |
| `driver/ureq.c`、`driver/ureq.h` | 缓冲内偏移的解析与输出区写入规则；视图由分发层在校验信封后用 `UreqInit` 建立 |

## 依赖

- 依赖引擎状态与运行计数（`driver/engine.c`）、VM 簿记（`driver/vm.c`）、组簿记（`driver/group.c`）、tiler 堆池（`driver/heap.c`）、偏移解析（`driver/ureq.c`）、登记载荷的纯函数（`driver/dispout_calc.c`）、虚拟机记录与来宾属性的判定（`driver/vmpolicy.h`）、码表的来宾属性 `RKGPU_ESCF_GUEST`（`driver/rk3588gpu_wddm.h` 第 2 节）。
- 依赖显示模块的呈现时长查询（[呈现时长与 48 Hz 刷新](../../../display/scanout/present-duration/README.md)）：两个最接近值与原因码由它计算。
- 被 D3D 用户态驱动依赖：`0xC41` 的登记由交帧路线发起，`0xC42` 的查询由三个驱动的 `pfnCheckPresentDurationSupport` 发起。被 mesa 的 kmod Windows 后端依赖：`pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c` 发查询与状态码。被工具 `tools/gpudiag.ps1`、`tools/kmtprobe.c`、`tools/kmtsmoke.c` 依赖。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 一次调用的流程、各码的定位方式、并发与加锁、设计选择 |
| [reference.md](reference.md) | 10 个码逐项说明：谁填、谁读、驱动校验、返回码、日志与计数 |
| [testing.md](testing.md) | 电脑端自测、开发板判据、验证记录 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、检查方法、处理 |

## 外部规则

- `DXGKARG_ESCAPE.hContext` 是 dxgkrnl 换算过的驱动上下文句柄，入口在 PASSIVE；两条规则见 [dxgkrnl 的 Escape 一节](../../../external/dxgkrnl/other.md#Escape)。本模块把它当作不透明指针，自己核对 `RKG_CONTEXT` 的魔数与所属设备。`0xC0A` 与 `0xC41` 两个码用它。
- 码表只有一张：`driver/rk3588gpu_wddm.h` 的 `RKGPU_ESC_TABLE`（码、属性、入出参大小）。`driver/rk3588gpu_uapi.h` 只定义参数结构、结果码与常量，没有另一套设备控制码或信封；`0xC41` 与 `0xC42` 是渲染段里 `0xC40` 之后的两个码，与 panthor 的编号无关。
- `D3DKMTEscape` 的缓冲复制与 `NTSTATUS` 回传、Level 2 的串行要求同样在那一节。本模块把每个码的结果写进信封 `status`，DDI 本身返回成功。
- GPU 参数寄存器与 CSF 共享段的内容见 [Mali-G610 寄存器](../../../external/mali-g610/registers.md)、[固件接口](../../../external/mali-g610/firmware-csf.md)。
