---
id: KMD-DIAG-DESC
title: 诊断类 Escape
paths:
  - driver/escape.c
  - driver/core_state.c
  - driver/vm.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_disp.h
  - driver/rk3588gpu_wddm_video.h
  - driver/rk3588gpu_ioctl.h
  - driver/ureq.c
  - driver/ureq.h
  - driver/acpi.c
  - tools/gpudiag.ps1
  - tools/kmtprobe.c
  - tools/kmtsmoke.c
---
# 诊断类 Escape

本模块是 GPU 内核驱动给用户态的诊断通道：一个 `DxgkDdiEscape` 入口，按码分发到读状态、读寄存器、读常开寄存器窗口、走页表、触发中断测试等操作，分发前核对调用者权限，结果写在信封的 `status` 里。码表、结构定义和信封格式在同一份共享头里，内核与工具同源。

## 职责

- 负责：校验信封；查码表；拦退役码；核对入参大小、出参容量与调用者权限；按号段分发；执行诊断段的 24 个码（16 个存活码与 8 个退役码）与 WDDM 段的 18 个码（0xE00～0xE11）；把结果写回信封 `status` 与出参 `args_size`。`RKGPU_ESC_TABLE` 共 52 个码。
- 不负责：渲染段 0xC00 各码的行为，归[渲染类 Escape](../../uapi/render-escapes/README.md)（`KMD-UAPI-RESC`）；0xE01 每个计数项的来源，归[诊断计数与故障注入](../counters-fault-injection/README.md)（`KMD-DIAG-FINJ`）；日志环与日志文件，归[内核日志](../kernel-log/README.md)（`KMD-DIAG-KLOG`）；注册表开关的读取与缺省值，归[注册表参数](../registry/README.md)（`KMD-DIAG-REG`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 信封、权限与分发 | `KMD-DIAG-DESC-ENV` | 信封校验的顺序与返回值、两种参数风格、四级权限、按号段分发、引擎运行时的拦截、锁与有界等待 | `driver/escape.c` 的 `RkgDxgkEscape`、`RkgEscFind`、`RkgEscSegIndex`、`RkgEscCallerIsVm`、`RkgEscVmAllowed`、`RkgEscSecureKnownEscape`、`RkgEscClampMs`、`GpuGetIn`、`GpuGetOut`、`RkgEscEngineEnter`、`RkgEscEngineLeave`；`driver/escape_calc.h` 的 `RkgEscAdmit`；`driver/ddi_ctx.c` 的 `RkgCallerThreadIsElevatedAdmin`；`driver/rk3588gpu_wddm.h` 的 `RKGPU_ESC_TABLE` |
| 诊断段的核心查询与测试 | `KMD-DIAG-DESC-CORE` | 0x800～0x80F 的 8 个存活码：读状态、读日志环、读写寄存器、中断测试、PING、AS 走查、MCU 读 | `driver/escape.c` 的 `RkgEscDiag`（0x800～0x80F 分支）、`GPU_OPERATION` 宏、`GpuQueryState`、`GpuQueryReadReg`、`GpuQueryWriteReg`；`driver/hw.c` 的 `GpuOpIrqTest`；`driver/iface.c` 的 `GpuOpPing`；`driver/mmu.c` 的 `GpuQueryAsDump`、`GpuQueryMcuRead` |
| 物理地址读写 | `KMD-DIAG-DESC-PHYS` | 0x811、0x812 的 2 个存活码：按物理地址读常开窗口、VOP2 只读窗口与两个 HDMI 控制器的 14 字只读窗口，写 PMU/CRU 常开窗口；两个码另要开关 `Parameters\DiagPhysAccess` 为 `REG_DWORD` 1 | `driver/escape.c` 的 `RkgEscDiag`（0x811、0x812 分支）、`GpuPhysWindow`、`GpuQueryReadPhys`、`GpuQueryWritePhys`、`GpuQueryReadPhysVop2`、`GpuQueryReadPhysHdmi`；`driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpPktRead`（本笔映射、时钟守卫、许可表、解映射）与 `driver/dispout_calc.c` 的 `RkgDispCalcHdmiDiagWindow`；`driver/core_state.c` 的 `GpuDiagPhysAccessRefresh` 在每笔 0x811、0x812 的判定之前重读开关；`driver/escape_calc.h` 的 `RkgEscPhysSwitch` |
| 管理类：ACPI 求值、电源循环、显示恢复模拟与计数器采样 | `KMD-DIAG-DESC-MGMT` | 0x810、0x813、0x814、0x815 的 4 个存活码：ACPI 求值、电源循环、显示恢复模拟、取一个硬件计数器样本 | `driver/escape.c` 的 `RkgEscDiag`（0x810、0x813、0x814、0x815 分支）；`driver/acpi.c` 的 `GpuOpAcpiEval`；`driver/device.c` 的 `RkgPowerCycleTest`；`driver/dispout_resume.c` 的 `RkgDispResumeSim`；`driver/iface.c` 的 `GpuHwcSample`、`GpuHwcRefuse` |
| 回环、计数快照、页表走查与显示状态 | `KMD-DIAG-DESC-WDDM` | 0xE00 回环、0xE01 计数快照、0xE02 页表走查、0xE03 显示状态 | `driver/escape.c` 的 0xE00～0xE03 分支、`RkgEscDiagCounters`、`RkgEscPtWalk`、`RkgEscDispState`、`RkgEscFillPaging`、`RkgEscFillPagingExt`、`RkgEscFillAlloc`（0xE03 末尾九块的块表 `RkgEscDispTail` 与一行的薄包装也在这里，其中 wire、Present、多平面计数、Gamma 与 DP 五块的填充在 `driver/dispout_diag.c` 的 `RkgDisp*StateFill`，原型在 `driver/dispout_diagout.h`，见 [reference.md](reference.md#0xe03%20末尾追加的九块)）；`driver/vm.c` 的 `RkgVmWalkGpuVa`、`RkgVmReadPhys64`、`RkgVmPaIsRam`（按物理地址逐级读描述符） |
| 显示链路与 HDCP | `KMD-DIAG-DESC-DISP` | 0xE04 每口 HDMI 2.0 链路状态、0xE05 显示器 HDCP 接收端能力 | `driver/escape.c` 的 `RkgEscDispLink`、`RkgEscDispHdcp`；`driver/dispout_mode.c` 的 `RkgDispLinkQuery`；`driver/dispout_ddc.c` 的 `RkgDispHdcpQuery` |
| GPU 时钟切换 | `KMD-DIAG-DESC-WDDM` | 0xE06 GPU_CLOCK：运行中把 GPU 频率切到指定档；本模块只做入口、权限与出参，切换体在 `driver/hw.c` 的 `GpuClockSetRuntime` | `driver/escape.c` 的 `RkgEscGpuClock`；`driver/hw.c` 的 `GpuClockSetRuntime` |
| 视频单元的按需探测 | `VID-PLAT-DIAG` | 0xE07 按需为 vdec0 上电、读快照、下电（入口校验与分发，探测的全程在视频侧） | `driver/escape.c` 的 `RkgEscVideoProbe`；`driver/video_hw.c` 的 `RkgVidProbe` |

WDDM 段余下的 0xE08～0xE11 按码名分归各模块，归属清单见 [design.md](design.md) 的 WDDM 段一节。

## 边界

| 不归本模块 | 归谁 |
|---|---|
| 渲染段 0xC00 各码的行为（DEV_QUERY、VERSION、DEVICE_INFO、ENGINE_CTL、TILER_HEAP、VM 与组状态） | [渲染类 Escape](../../uapi/render-escapes/README.md) |
| 适配器私有信息、提交私有数据 | [用户态接口](../../uapi/README.md) |
| 0xE01 每个计数项的来源与含义、引擎启停、手动复位、故障注入的效果 | [诊断计数与故障注入](../counters-fault-injection/README.md) |
| 日志环、日志文件与停机时写注册表 | [内核日志](../kernel-log/README.md) |
| 注册表参数的读取、缺省值与生效时机 | [注册表参数](../registry/README.md) |
| 0xE03 显示字段与 0xE04、0xE05 字段的取值来源 | [显示输出](../../../display/README.md) |
| 0x815 的环形缓冲、打开计数器、采样步骤与样本布局 | [Mali 硬件性能计数器](../hw-counters/README.md) |
| 0xE07 探测的流程、出参逐字段与日志行 | [视频单元平台 › 诊断](../../../video/platform/diagnostics/README.md) |
| 上电、软复位、L2 上电的硬件步骤 | [硬件访问 › 上电与时钟](../../hw-access/power-clock/README.md) |
| 固件解析与 MCU 启动的步骤 | [固件与 MCU › 固件读取](../../firmware/loading/README.md) |
| 上电和 D0/D3 切换 | [设备生命周期 › 启动与停止](../../lifecycle/start-stop/README.md)、[GPU 电源管理](../../power/README.md) |

本模块只做按码取数、核权限、回结果。选择哪个频率、什么时候上电、日志写到哪里都不在这里。0xE02 走表时的进程事实由分页侧提供，见[显存管理](../../memory/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/escape.c` | 信封校验、码表与查表、权限、段分发、诊断段各码、0xE00～0xE11 |
| `driver/rk3588gpu_wddm.h`、`driver/rk3588gpu_wddm_disp.h`、`driver/rk3588gpu_wddm_video.h` | 信封 `rkgpu_esc_hdr`、码表 X 宏、诊断段参数结构（含 0x815 的 `rkgpu_esc_hwc_in`、`rkgpu_esc_hwc_out`）、0xE01 计数块、0xE02、0xE03、0xE04、0xE05、0xE06、0xE07 布局、ABI 版本 |
| `driver/rk3588gpu_ioctl.h` | 同一批结构与常量的 `RK3588GPU_*` 名字（`rk3588gpu_wddm.h` 中定义的别名），以及第 0 段 KMDF 驱动包的 IOCTL 码 |
| `driver/ureq.c`、`driver/ureq.h` | 渲染段的嵌套数据助手；诊断段不用嵌套 |
| `driver/acpi.c` | ACPI 方法求值的执行体 |
| `tools/gpudiag.ps1` | 板上诊断工具：同一批码的打包与解码 |
| `tools/kmtprobe.c` | 用户态探针：回环、中断测试、计数、页表走查、显示状态、硬件计数器样本 |
| `tools/kmtsmoke.c` | 提交与故障注入冒烟工具：用 0xE01 取前后计数判回归 |

## 依赖

- 依赖设备对象与锁：`Dev->CtlLock`、`Dev->HwRundown`、`Dev->DevList`（`driver/escape.c`、`driver/ddi_ctx.c` 的 `RkgDxgkCreateDevice`）。
- 依赖硬件访问：`GpuRd`、`GpuWr`、`GpuOpIrqTest`（`driver/hw.c`）。
- 依赖固件与 MCU：`GpuOpPing`（`driver/iface.c`）。
- 依赖 Mali 硬件性能计数器：`GpuHwcSample`、`GpuHwcRefuse`（`driver/iface.c`）。
- 依赖分页与页表：`GpuQueryAsDump`、`GpuQueryMcuRead`、`RkgProcessQueryPt`（`driver/mmu.c`、`driver/paging.c`）。
- 被诊断工具依赖：`tools/gpudiag.ps1`、`tools/kmtprobe.c`、`tools/kmtsmoke.c`。
- 被显示侧依赖：虚拟显示器驱动按同一份 0xE03 布局读只读显示状态。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 信封、码表、权限、分发、加锁与有界等待、设计选择 |
| [reference.md](reference.md) | 每个码的输入输出、权限、失败返回值、工具与码的对应、日志行 |
| [platform.md](platform.md) | 只属于本模块的外部规则：ACPI 回调的入参格式、物理内存表、物理读的 IRQL |
| [testing.md](testing.md) | 主机自测命令与判据、开发板验证记录 |
| [troubleshooting.md](troubleshooting.md) | 常见失败码与处理 |

## 术语

| 术语 | 指代 |
|---|---|
| 信封 | 缓冲区开头的 32 字节 `rkgpu_esc_hdr`：魔数、ABI、总长、参数长、状态、码、调用方标签 |
| 码表 | 共享头里由 `RKGPU_ESC_TABLE` 投影出的两张表：内核分发表与工具打包表 |
| 管理级 | 必须带 `hDevice`，且该设备由 elevated 管理员进程创建的码 |
| 渲染级 | 必须带 `hDevice`，不要求管理员的码 |
| 第 0 段风格 | 入参从偏移 32 起，出参覆盖写入同一位置，出参字节数由出参 `args_size` 报出 |
| Level 2 | `Flags.HardwareAccess = 1` 的调用级；规则见[外部组件 › dxgkrnl › Escape](../../../external/dxgkrnl/other.md#Escape) |
