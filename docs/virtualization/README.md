---
id: VRT
title: 虚拟化
paths: []
---
# 虚拟化

上级：[文档总入口](../README.md)。

本大模块让虚拟机里的应用用上这块 GPU。宿主是开发板上的 Windows，来宾是一台 ARM64 Windows 虚拟机。本文件写五个中模块怎么配合、宿主与来宾各有哪些组件、哪些做得到、哪些做不到。每个中模块内部的做法见各自的文档。

## 五个中模块

| 中模块 | 运行在哪一侧 | 管什么 | 依赖谁 |
|---|---|---|---|
| [平台与工具](platform/README.md) | 宿主，脚本在开发板上运行 | 只读探针、一次性启动、做来宾虚拟机、在来宾里运行程序 | 无 |
| [内核侧半虚拟化](kmd-pv/README.md) | 宿主内核 | 能力位、虚拟机进程、虚拟机数据、Escape 与提交、故障清理 | 平台与工具的探针结论 |
| [用户态的来宾适配](umd-guest/README.md) | 来宾的用户态 | 让用户态驱动认出来宾里的适配器，改查询回调与日志位置 | 内核侧半虚拟化 |
| [Linux 来宾](linux-guest/README.md) | 来宾里的 Linux | 把显存与提交接到 `/dev/dxg` | 内核侧半虚拟化，并要求接口版本升到 2.9 |
| [GPU 分区](partition/README.md) | 宿主内核 | 交出软件分区接口；硬件分区与 IOMMU 隔离不实施 | 内核侧半虚拟化 |

平台与工具回答这块板能不能做虚拟机。其余四个中模块做能做的部分。

## 现状

本板能开虚拟机监控程序，打开驱动开关后能把 GPU 分给来宾。下表的上板结论为开发板实测。

| 项 | 现状 | 依据 |
|---|---|---|
| 虚拟机监控程序 | 可用。在一次性启动项里开监控程序，重启后 76 秒进桌面，探针报 `hypervisor present`。固件字段 `VirtualizationFirmwareEnabled=False` 与 `SecondLevelAddressTranslationExtensions=False` 不影响监控程序启动 | 开发板实测 |
| 驱动在监控程序下 | 正常工作。当时回归里唯一失败的一步（两个口都亮时驱动按设计拒绝交回首口）在普通启动下同样失败，与监控程序无关；这一步的判据已改为认这一行并核对两口状态 | 开发板实测 |
| GPU 可分区 | 半虚拟化缺省开（`GpuPv` 没有这个值或为 1），`Get-VMHostPartitionableGpu` 列出本 GPU，分区数 32；`GpuPv` 写 0 并重启设备后列表为空 | 开发板实测 |
| 来宾虚拟机 | 来宾的显示适配器清点列出本 GPU，D3D11 探针 8 项通过 | 开发板实测 |
| 板上留存 | Hyper-V 组件保留；探针启动项留在板上；平时的启动项 `hypervisorlaunchtype` 为 `Off`，不开监控程序 | 开发板实测 |

## 宿主与来宾的组件

来宾里不放厂商的内核驱动。来宾的内核用微软的虚拟渲染设备（VRD）代替它，调用经 VMBus 送到宿主 [网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]。

| 侧 | 组件 | 在链路里的作用 | 依据 |
|---|---|---|---|
| 宿主 · 用户态 | D3D 用户态驱动、Vulkan 驱动 | 给宿主的进程用，不参与来宾的调用 | 来宾的调用经 VMBus 进入宿主内核，不回到宿主的用户态 `[推断]` |
| 宿主 · 内核 | 虚拟机工作进程 `vmmem` | 来宾的渲染都在这个进程的上下文里执行 | `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]` |
| 宿主 · 内核 | dxgkrnl | 在 `vmmem` 上下文里调 GPU 内核驱动，带上虚拟机标志 | `[SDK: shared/d3dkmddi.h:5150-5194、:3663-3675、:4322]` |
| 宿主 · 内核 | GPU 内核驱动 `rk3588gpu.sys` | 正常驱动 GPU；另按标志记日志、收紧权限 | `RkgQaiDriverCaps`（`driver/qai.c`）；`RkgDxgkCreateDevice`（`driver/ddi_ctx.c`） |
| 宿主 · 硬件 | Mali-G610 | 板上只有一块，由 ACPI 枚举 | `driver/rk3588gpu.inf` 的硬件 ID `ACPI\RKCP3005` |
| 两侧之间 | VMBus 通道 | 把来宾的请求与完成值来回送 | `[网页: 同上]` |
| 来宾 · 内核 | 来宾的 dxgkrnl 与 VRD | 收下用户态驱动的调用，经 VMBus 转给宿主 | `[网页: 同上]` |
| 来宾 · 用户态 | D3D 用户态驱动、Vulkan 驱动 | 唯一放进来宾的驱动部分 | `[网页: 同上，Driver requirements 节]` |

宿主驱动库要整目录拷进来宾的 `%windir%\system32\HostDriverStore\FileRepository\`。正式版系统不自动拷 [网页: 同上，DriverStore in the VM 节]。拷入的步骤见[来宾虚拟机搭建](platform/guest-vm/README.md)。

## 一次调用从应用到 GPU

| 序 | 发生什么 | 在哪一侧 | 依据 |
|---|---|---|---|
| 1 | 来宾的应用建 D3D 设备、建分配、提交命令 | 来宾 · 用户态 | 来宾的应用与宿主上的应用使用同一套 D3D 接口 `[推断]` |
| 2 | 来宾的 D3D 用户态驱动把调用交给来宾的 dxgkrnl | 来宾 · 用户态到内核 | `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]` |
| 3 | 来宾的 dxgkrnl 交给 VRD，VRD 经 VMBus 发出 | 来宾 · 内核 | `[网页: 同上]` |
| 4 | 宿主在 `vmmem` 上下文里调 GPU 内核驱动，建进程时带虚拟机标志与进程名 | 宿主 · 内核 | `[SDK: shared/d3dkmddi.h:5150-5194]`；`RkgDxgkCreateProcess`（`driver/paging.c`） |
| 5 | 适配器查询与提交带 `VirtualMachineData`、`SecureVirtualMachine` 标志到驱动 | 宿主 · 内核 | `[SDK: shared/d3dkmddi.h:3663-3675、:4322]` |
| 6 | 驱动按普通提交把作业放进 CSF 组，完成值经 VMBus 回到来宾 | 宿主 · 内核到硬件 | 提交路径不因调用来源而变，仅多出虚拟机标志 `[推断]` |

链上要改的只有宿主内核驱动。它记下三种虚拟机标志，另收紧两处权限。用户态驱动、VMBus 与 VRD 都由系统提供，本项目不实现。

## 能做与做不到

| 项 | 判定 | 依据 |
|---|---|---|
| 宿主开虚拟机监控程序 | 能做，已上板验证 | 开发板串口实测：固件在 EL2 把控制交给系统，虚拟机监控程序可以在 EL2 运行。开发板实测：普通启动时系统报"没有虚拟机监控程序支持"，`AvailableSecurityProperties` 为 {5, 7}，缺值 1；在一次性启动项里开监控程序后，该值为 {1, 5, 7}，监控程序正常运行 |
| 来宾里只有用户态驱动 | 能做，已上板验证 | 来宾的用户态驱动已能认出半虚拟化适配器，能在来宾里写日志，并读四处来源的开关。kmod 送出的私有数据不含进程相关的值，INF 不写拷进虚拟机的子键，见[用户态的来宾适配](umd-guest/README.md)。上板判据见[用户态的来宾适配的测试](umd-guest/testing.md)。微软规定内核驱动由 VRD 代替，来宾的 dxgkrnl 把调用经 VMBus 转给宿主 `[网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]` |
| 声明可半虚拟化的适配器 | 能做，已实现 | 置 `DXGK_VIDMMCAPS` 的 `ParavirtualizationSupported` 即可，驱动由开关 `GpuPv` 控制，缺省开（写 0 关闭） `[SDK: shared/d3dkmddi.h:2275]`；`RkgQaiDriverCaps`（`driver/qai.c`）、`GpuReadGpuPvSwitch`（`driver/device.c`） |
| 虚拟机进程不给管理员权限 | 能做，已实现 | 来宾的调用在宿主的 `vmmem` 上下文里执行，令牌是宿主的 `[推断]`；驱动对带虚拟机标志的进程一律不给管理员位（`RkgDxgkCreateDevice`，`driver/ddi_ctx.c`） |
| 虚拟机数据 | 能做，已上板验证，验证记录见[虚拟机数据的测试](kmd-pv/vm-data/testing.md) | `SetVirtualMachineData` 收下虚拟机工作者进程，记下虚拟机 GUID 与安全、Linux 两个标志，返回成功（`RkgDxgkSetVirtualMachineData`，`driver/ddi_misc.c`） |
| Escape 限制 | 能做，已上板验证（非安全虚拟机；安全虚拟机部分仅由单元测试覆盖），验证记录见[Escape 限制的测试](kmd-pv/escape-policy/testing.md) | 虚拟机进程只放行用户态驱动要的渲染类 Escape；安全虚拟机再放行已知 Escape（`RkgEscVmAllowed`，`driver/escape.c`） |
| 故障清理 | 能做，已上板验证，验证记录见[故障清理的测试](kmd-pv/fault-cleanup/testing.md) | 页错误与超时复位记到对应的虚拟机进程（`RkgSchedReportFaults`，`driver/submit.c`）；虚拟机强关时整组终止并清理（`RkgPvVmGuestTeardown`、`RkgPvVmWorkerCleanup`，`driver/paging.c`） |
| 软件 GPU 分区接口 | 能做 | 开发板实测：系统每次启动都来要这个接口，驱动回 `STATUS_NOT_SUPPORTED` `[SDK: dispmprt.h:3489]`。接口的 DDI 全在 PASSIVE 层 `[SDK: dispmprt.h:3512-3790]` |
| Linux 来宾（WSL2） | 能做；/dev/dxg 后端、PanVK 的 Linux 构建与 OpenGL ES（zink）都已完成并在开发板的来宾里通过，见[Linux 来宾](linux-guest/README.md) | 要驱动报 WDDM 2.9，还要另编一份 Linux 版用户态驱动 `[网页: https://devblogs.microsoft.com/directx/directx-heart-linux/]`。生成驱动包的脚本缺省生成的驱动报 3.0，满足这一要求（`tools/build.ps1` 的 `-DdiLevel` 缺省 `30`；`RkgQaiDriverCaps`，`driver/qai.c`） |
| SR-IOV 式硬件分区 | 做不到（硬件） | Mali-G610 没有硬件虚拟化，GPU 也不在 PCIe 上（`driver/rk3588gpu.inf` 的硬件 ID 是 `ACPI\RKCP3005`） `[网页: https://www.anandtech.com/show/16114]` |
| 安全虚拟机的 IOMMU 隔离 | 做不到（硬件） | GPU 的 DMA 走 Mali 自己的 MMU，不在系统 SMMU 后面 `[参考: linux/soc/rk3588-base.dtsi:554-575]` |
| 设备直通（DDA） | 不适用 | 直通只对 PCIe 设备，本 GPU 由 ACPI 枚举（`driver/rk3588gpu.inf` 的硬件 ID 是 `ACPI\RKCP3005`） |

上表"能做"的项不等于已经做完：软件 GPU 分区接口不实施（见 [GPU 分区](partition/README.md)）；Linux 来宾见上表；来宾里的用户态适配已上板验证。

## 与其他大模块的接口

### GPU 内核驱动

半虚拟化不新增驱动文件。能力位、进程标志、观测日志与权限判定都在现有的 `rk3588gpu.sys` 里，模块见[内核侧半虚拟化](kmd-pv/README.md)。

### D3D 用户态驱动与用户态公共层

来宾里运行的仍是同一份用户态驱动。来宾读不到宿主的驱动注册表，取开关要改用适配器查询回调 [网页: https://learn.microsoft.com/windows-hardware/drivers/display/gpu-paravirtualization]。这一部分归[用户态的来宾适配](umd-guest/README.md)。

### 安装与发布

驱动库要整目录拷进来宾的 `HostDriverStore\FileRepository\`。目录名从服务键 `rk3588gpu` 的 `ImagePath` 取，不解析 `pnputil` 的本地化输出（`tools/virt/new-guest-vm.ps1`）。

### 显示输出

来宾不直接驱动显示控制器。显示通路仍归宿主，本大模块不改它。半虚拟化只共享渲染能力 [推断]。

### 测试与诊断工具

硬件认证测试里有虚拟机一组，`NonDX Paravirtualization` 六项对应半虚拟化的认证要求 [网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/52851706-9326-4c31-9358-e0731b6890c5]。这一组归 HLK 认证测试，不在本大模块。

## 不归本大模块

| 不管什么 | 归谁 |
|---|---|
| 受保护内容、HDCP、OPM | [受保护内容](../display/protected/README.md) |
| 硬件认证测试的搭环境与运行测试 | HLK 认证测试 |
| 每进程一个 GPU 地址空间、AS 槽 | [进程地址空间](../kmd/memory/process-vm/README.md) |
| 组的槽位、时间片与优先级怎么生效 | [槽位调度与优先级](../kmd/scheduling/slot-scheduling/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [内核侧半虚拟化](kmd-pv/README.md)（`VRT-KPV`）
- [Linux 来宾](linux-guest/README.md)（`VRT-LNX`）
- [GPU 分区](partition/README.md)（`VRT-PART`）
- [平台与工具](platform/README.md)（`VRT-PLAT`）
- [用户态的来宾适配](umd-guest/README.md)（`VRT-GST`）
<!-- docs-tree:end -->

## 术语

| 术语 | 指代 |
|---|---|
| 虚拟机监控程序 | 宿主上运行来宾的那层软件，本板指 Hyper-V 的 hypervisor。 |
| 来宾 | 虚拟机里的 Windows 或 Linux。 |
| GPU-PV | GPU 半虚拟化：来宾只装用户态驱动，调用经 VMBus 转给宿主的内核驱动。 |
| VRD | 虚拟渲染设备：来宾里代替厂商内核驱动的微软驱动。 |
| VMBus | Hyper-V 宿主与来宾之间的通信通道。 |
| 虚拟机工作进程 | 宿主的 `vmmem`，来宾的渲染在它的上下文里执行。 |
| PowerShell Direct | 宿主经 Hyper-V 直接在来宾里执行 PowerShell，不需要网络。 |
| GPU 分区 | 把一块 GPU 分成几份分给不同使用方，本项目只做软件分区。 |
