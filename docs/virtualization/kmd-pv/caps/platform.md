# 虚拟化：系统的要求

- 文档号：`VRT-KPV-CAPS`。

本文件写 Windows 对 GPU 分区与半虚拟化的要求：要用到哪几族接口、哪些能力位、获得接口的方式与调用约束。全部来自本机的 WDK 10.0.26100 头文件。本项目的做法见 [README.md](README.md)。

## 两族接口

| 接口 | GUID | 版本 | 用在什么情形 | 依据 |
|---|---|---|---|---|
| GPU 分区接口 `DXGKDDI_GPU_PARTITION_INTERFACE` | `{462BC153-40EB-484A-8168-9972E3CD5AEF}` | 1 | 按软件把一块 GPU 分成几份，或做半虚拟化共享 | `[SDK: dispmprt.h:3489、:3792-3813]` |
| SR-IOV 接口 `DXGKDDI_SRIOV_INTERFACE` | `{D7172248-F296-4C50-A6F5-D25D8073063A}` | 1 | 硬件虚拟功能：每个 VF 一份设备 | `[SDK: dispmprt.h:3818、:4022-4043]` |

- 两族接口都以 `Size`、`Version`、`Context`、`InterfaceReference`、`InterfaceDereference` 开头，后面是 DDI 指针表 `[SDK: dispmprt.h:3792-3811、:4022-4041]`。
- 头文件没有写系统怎么取这两张表。这五个字段与其它驱动接口一致，按 `QueryInterface` 交出 `[推断]` `[SDK: dispmprt.h:2356-2364]`。
- 只做半虚拟化时不用 SR-IOV 那一族。半虚拟化的标志说明主机设备是共享的、虚拟化由软件完成 `[SDK: dispmprt.h:3495-3497]`。

## GPU 分区接口的 DDI

| DDI | 输入输出 | 依据 |
|---|---|---|
| `DxgkDdiGetGpuPartitionInfo` | 可选的分区数、当前分区数 | `[SDK: dispmprt.h:3503-3519]` |
| `DxgkDdiSetGpuPartitionCount` | 新分区数 | `[SDK: dispmprt.h:3581-3595]` |
| `DxgkDdiGetGpuEngines` | 每个引擎的类型、名字、可切分的份数 | `[SDK: dispmprt.h:3557-3579]` |
| `DxgkDdiGetVirtualGpuProfile` | 按分区数与虚拟化标志回四类资源的可用量 | `[SDK: dispmprt.h:3539-3555]` |
| `DxgkDdiCreateVirtualGpu` | 按 profile 建一份虚拟 GPU，回 LUID、用户态支持方、段与引擎信息 | `[SDK: dispmprt.h:3628-3649]` |
| `DxgkDdiGetVirtualGpuInfo` | 一份虚拟 GPU 的资源上下限与当前值 | `[SDK: dispmprt.h:3658-3673]` |
| `DxgkDdiSetVirtualGpuResources` | 给一份虚拟 GPU 分配显存资源 | `[SDK: dispmprt.h:3692-3722]` |
| `DxgkDdiDestroyVirtualGpu` | 销毁一份虚拟 GPU | `[SDK: dispmprt.h:3724-3738]` |
| `DxgkDdiSuspendVirtualGpu` | 挂起一份虚拟 GPU | `[SDK: dispmprt.h:3740-3754]` |
| `DxgkDdiResumeVirtualGpu` | 恢复一份虚拟 GPU | `[SDK: dispmprt.h:3756-3770]` |
| `DxgkDdiVirtualGpuDriverEscape` | 系统与驱动之间的私有请求 | `[SDK: dispmprt.h:3772-3790]` |
| `DxgkDdiSetVirtualGpuVmBus` | 给一份虚拟 GPU 挂上一个 VMBus 通道句柄 | `[SDK: dispmprt.h:3675-3690]` |

- 全部 `_IRQL_requires_(PASSIVE_LEVEL)` `[SDK: dispmprt.h:3512、:3548、:3572、:3588、:3642、:3666、:3715、:3731、:3747、:3763、:3783、:3683]`。
- `Context` 是驱动自己填的句柄，后面每个 DDI 的第一个参数就是它 `[SDK: dispmprt.h:3796、:3515]`。
- 可切分的资源类型是内存、编码、解码、计算四种 `[SDK: dispmprt.h:3521-3528]`。
- 一份虚拟 GPU 最多报 32 个内存段，引擎数上限是 `DXGK_MAX_ASYMETRICAL_PROCESSING_NODES` `[SDK: dispmprt.h:3626-3638]`。
- 段信息按驱动的段号、大小、对齐与可用的偏移区间描述 `[SDK: dispmprt.h:3616-3624]`。

## 能力位与查询

| 项 | 位置 | 要求 | 依据 |
|---|---|---|---|
| `ParavirtualizationSupported` | `DXGK_VIDMMCAPS` | WDDM 2.2 起可用。置位才表示支持半虚拟化 | `[SDK: d3dkmddi.h:2275]` |
| `VirtualGpuOnly` | `DXGK_DRIVERCAPS.MiscCaps` | WDDM 2.5 起可用。置位表示这个适配器只服务虚拟 GPU | `[SDK: d3dkmddi.h:2470]` |
| `GPUPCAPS`（类型 30） | `QueryAdapterInfo` | 在 `StartDevice` 之后、适配器支持分区时才查询。回的位是虚拟机休眠、驱动热更新等 | `[SDK: d3dkmddi.h:1846-1854、:2531-2554]` |
| `WDDMDEVICECAPS`（类型 29） | `QueryAdapterInfo` | 在 `AddDevice` 之后、`StartDevice` 之前查询 | `[SDK: d3dkmddi.h:1846、:2516-2529]` |

- GPU-P 这条路从 WDDM 2.1.5 起就出现在头文件里，对应 RS1.7、RS1.8 `[SDK: d3dukmdt.h:42-43]`。
- 分区能力查询与主适配器能力查询分开。系统不会向没声明支持分区的适配器查询 `GPUPCAPS` `[SDK: d3dkmddi.h:2531-2535]` `[推断]`。

## 半虚拟化的提交与进程

| 项 | 内容 | 依据 |
|---|---|---|
| 提交标志 | `DXGKARG_SUBMITCOMMANDVIRTUAL.Flags.VirtualMachineData` 表示这次提交来自半虚拟化适配器 | `[SDK: d3dkmddi.h:4322]` |
| 虚拟机数据 | `DxgkDdiSetVirtualMachineData` 交来 KMD 侧虚拟机工作者进程，`DxgkDdiUnloadDriver` 时由系统收回 | `[SDK: dispmprt.h:2956、:2952-2960]` |
| 分区事件上报 | 驱动经 `DXGKDDICB_PARTITIONING_EVENT_NOTIFICATION` 报功能级复位、基础热复位与驱动内部事件 | `[SDK: d3dkmddi.h:9968-9989]` |
| 虚拟化中断 | `DxgkDdiWriteVirtualizedInterrupt` 按 VF 号往 MSI-X 表项写值 | `[SDK: d3dkmddi.h:10680-10698]` |
| 虚拟功能资源 | `DxgkDdiSetVirtualGpuResources2` 按 VF 号交段描述符 | `[SDK: d3dkmddi.h:10700-10725]` |
| 虚拟功能暂停 | `DxgkDdiSetVirtualFunctionPauseState` 让一个 VF 退出调度 | `[SDK: d3dkmddi.h:10727-10739]` |

- `SetVirtualGpuResources2`、`WriteVirtualizedInterrupt`、`SetVirtualFunctionPauseState` 是 `DRIVER_INITIALIZATION_DATA` 里单独的字段，不属于上面两张接口表 `[SDK: dispmprt.h:3030-3032]`。
- SR-IOV 那一族另有读写虚拟功能配置、查 BAR、查 BAR 资源、复位 VF、设 VF 电源状态、查 VF 的 LUID `[SDK: dispmprt.h:3821-4020]`。

## 板上看到的分区列表

`Parameters\GpuPv` 为缺省（没有这个值或为 1）时，系统把本 GPU 列为可分区 GPU。`Get-VMHostPartitionableGpu` 的开发板实测输出：

| 字段 | 取值 |
|---|---|
| `Name` | `\\?\ACPI#RKCP3005#0#{064092b3-625e-43bf-9eb5-dc845897dd59}\GPUPARAV` |
| `ValidPartitionCounts` | `{32}` |
| `PartitionCount` | 32 |
| `SupportsIncomingLiveMigration` | `False` |

六类资源的取值（`Total` 与 `Available` 相同，`Max` 与 `Optimal` 等于 `Total`，`Min` 为 0）：

| 资源 | `Total` | 备注 |
|---|---|---|
| `VRAM` | 1000000000 | |
| `Decode` | 1000000000 | |
| `Compute` | 1000000000 | |
| `Encode` | 18446744073709551615 | 即 2^64-1，表示没有限制 |

- 驱动没有交出 GPU 分区接口（`driver/` 下没有该接口的引用），分区数 32 与资源取值的来源未查到；系统仍列出了这条记录。
- 旧命令 `Get-VMPartitionableGpu` 已废弃，运行时打印 `This cmdlet is deprecated. Please use Get-VMHostPartitionableGpu instead.`，且不返回显存字段（开发板实测）。新写的脚本用 `Get-VMHostPartitionableGpu`。
- `GpuPv` 写 0 并重启设备后列表为空，探针报 `pvgpu none`（开发板实测）。

## 调用约束

| 约束 | 内容 | 依据 |
|---|---|---|
| IRQL | 分区与虚拟功能接口全部在 PASSIVE 调用 | `[SDK: dispmprt.h:3512-3999]` |
| 顺序 | 先建、再给资源、然后挂起与恢复，最后销毁 | `[SDK: dispmprt.h:3628-3770]` `[推断]` |
| 虚拟化标志的取值 | `0x80` ACS、`0x100` 每个 VF 独立 RID、`0x400` 半虚拟化、`0x800` 整机虚拟设备 | `[SDK: dispmprt.h:3492-3500]` |

- 标志的取值要求与 `flexiov.h` 的 `FIOV_FLAG_*` 一致，头文件注明了这一点 `[SDK: dispmprt.h:3491-3500]`。
