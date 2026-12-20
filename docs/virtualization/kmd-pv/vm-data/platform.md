# 虚拟机数据：系统的接口与要求

- 文档号：`VRT-KPV-DATA`。

本文件写 Windows 对 `DxgkDdiSetVirtualMachineData` 的接口定义与调用约束。全部来自本机的 WDK 10.0.26100 头文件与微软文档。本模块的做法见 [README.md](README.md)。

## 接口定义

| 项 | 内容 | 依据 |
|---|---|---|
| DDI | `DXGKDDI_SETVIRTUALMACHINEDATA`，`DRIVER_INITIALIZATION_DATA` 的 `DxgkDdiSetVirtualMachineData` 字段 | `[SDK: shared/d3dkmddi.h:5583-5592]` `[SDK: shared/dispmprt.h 的 DRIVER_INITIALIZATION_DATA]` |
| 版本 | WDDM 2.4（`DXGKDDI_INTERFACE_VERSION_WDDM2_4`）起可用 | `[SDK: shared/d3dkmddi.h:5594（#if 界）]` |
| IRQL | PASSIVE_LEVEL | `[SDK: shared/d3dkmddi.h:5591]` |
| 返回值 | 成功返回 `STATUS_SUCCESS`，否则返回适当的 NTSTATUS 错误码 | `[网页: learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvirtualmachinedata]` |

## 参数

`DXGKARG_SETVIRTUALMACHINEDATA` 三个字段 `[SDK: shared/d3dkmddi.h:5572-5579]`：

| 字段 | 含义 | 约束 |
|---|---|---|
| `hKmdVmWorkerProcess` | 虚拟机工作者进程的 KMD 句柄，即 `DxgkDdiCreateProcess` 交回的 `hKmdProcess` | 头文件注释："Driver VM worker process handle when VirtualMachineProcess is set" `[SDK: shared/d3dkmddi.h:5176]` |
| `pVmGuid` | 虚拟机的 GUID | 头文件只标 `in`，没有"可以为 NULL"的标注；本驱动按 NULL 拒绝 |
| `Flags` | `DXGK_VIRTUALMACHINEDATAFLAGS`：位 0 `SecureVirtualMachine`、位 1 `LinuxVirtualMachine` | `[SDK: shared/d3dkmddi.h:5562-5571]` |

## 系统什么时候调

- `Dxgkrnl` 调它把虚拟机的信息交给 GPU 内核驱动；调用时机在 `hKmdVmWorkerProcess` 对应的 `DxgkDdiCreateProcess` 之后 `[推断]` `[SDK: shared/d3dkmddi.h:5572-5579 的字段注释]`。
- `DxgkDdiUnload`（驱动卸载）时系统收回工作者进程句柄 `[SDK: shared/dispmprt.h:2952-2960]`。
- 头文件与微软文档都没有写"每台虚拟机只调一次"，也没有写重设的要求 `[网页: learn.microsoft.com/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvirtualmachinedata]`。本驱动只收下第一次的记录，之后再设且记录不同时写一行 `W` 并保留旧记录，见 [design.md](design.md)。

## 系统对虚拟化驱动的要求（与本模块相关）

微软的 GPU 半虚拟化模型里，安全虚拟机的驱动只允许放行带 `DriverKnownEscape` 标志的 Escape；这个标志与系统定义的 Escape 私有数据结构在 `d3dukmdt.h` `[SDK: shared/d3dukmdt.h:594-668]`。这一限制的落实见 [escape-policy/README.md](../escape-policy/README.md)，本模块提供安全位的来源。

## 板上实测

`GpuPv` = 1 时，工作者进程与来宾进程的建进程顺序、进程标志与 `hKmdVmWorkerProcess` 的取值（开发板实测）：

- 工作者进程先建，flags 0x8（只有 `VirtualMachineWorkerProcess`）。
- 来宾进程后建，flags 0x6，来宾的 `hKmdVmWorkerProcess` 就是工作者进程的进程对象。
