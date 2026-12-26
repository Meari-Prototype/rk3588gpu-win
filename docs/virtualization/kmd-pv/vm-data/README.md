---
id: VRT-KPV-DATA
title: 虚拟机数据与安全虚拟机
paths:
  - driver/ddi.c
  - driver/ddi_misc.c
  - driver/paging.c
  - driver/render.h
  - driver/vmpolicy.h
  - driver/escape.c
  - test/hosttest_core.c
---
# 虚拟机数据与安全虚拟机

本模块收下虚拟机：系统经 `DxgkDdiSetVirtualMachineData` 把虚拟机的工作者进程与 GUID 交给驱动，驱动记下 GUID 与安全、Linux 两个标志。此后每个来宾进程都能查到"自己属于哪台虚拟机"。安全虚拟机只放行已知 Escape 的限制也归本模块，这一半见文末"安全虚拟机"。系统的接口与调用约束在 [platform.md](platform.md)；收下的规则、再设一次的行为与生存期约束在 [design.md](design.md)；DDI 与日志原文在 [reference.md](reference.md)。

## 职责

1. 实现 `DxgkDdiSetVirtualMachineData`：核对工作者进程，记下虚拟机 GUID 与两个标志，返回 `STATUS_SUCCESS`（`driver/ddi_misc.c` 的 `RkgDxgkSetVirtualMachineData`）。
2. 给其它小模块一个入口：由来宾进程对象取"属于哪台虚拟机（GUID、安全位）"（`driver/paging.c` 的 `RkgProcessVmRecord`）。取不到时回"判不出"，调用方按没有虚拟机记录处理。
3. 安全位只取 `SetVirtualMachineData` 收下的记录；没有记录时按非安全处理。来宾查询（`DXGKARG_QUERYADAPTERINFO.Flags.SecureVirtualMachine`）不带进程句柄，这一位落不到某个进程上，不作来源。

## 工作者进程的核对

`DxgkDdiSetVirtualMachineData` 交来的 `hKmdVmWorkerProcess` 就是建进程时驱动交回的进程对象。驱动核三件事：句柄非空、句柄经 magic 复核是本驱动建的进程对象、该进程带 `VirtualMachineWorkerProcess` 标志（`RkgProcessFromHandle` 与 `driver/vmpolicy.h` 的 `RkgPvProcessClass`）。任何一件不成立，或 `pVmGuid` 为 NULL，返回 `STATUS_INVALID_PARAMETER`，并写一行带对象与取值的拒绝日志；同一个原因只写第一次，之后只计数。

## 记录放在哪

记录写在工作者进程对象（`RKG_PROCESS`）的四个字段里：`VmRecorded`、`VmGuid`、`VmSecure`、`VmLinux`（`driver/render.h`）。来宾进程对象在建进程时把系统给的 `hKmdVmWorkerProcess` 解析成工作者进程对象，存进不可变指针 `VmWorker` 并持它的一个引用，经它读记录。这个入口是 `driver/paging.c` 的 `RkgProcessVmRecord`，Escape 限制、故障归属与虚拟机退出清理都用它。

来宾对象持工作者对象的引用，工作者进程已销毁时对象仍在，记录照样可读；同一工作者进程只收下第一次的记录，之后不改。来宾没有登记到工作者对象（句柄解析不出）或记录未收下时，入口回"判不出"。生存期与并发规则见 [design.md](design.md)。

## 日志

收下时每个虚拟机记一行：工作者进程对象、GUID、安全位、Linux 位。原文见 [reference.md](reference.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 能力位、开关 `GpuPv`、建进程时记的标志与进程名 | [能力声明与观测日志](../caps/README.md) |
| 虚拟机进程的管理员判定、按映像名给高优先级 | [虚拟机进程的权限与优先级](../vm-process/README.md) |
| 虚拟机进程能发哪些 Escape、拒绝的回法 | [Escape 与诊断接口的限制](../escape-policy/README.md) |
| 来宾提交的私有数据格式与长度上限 | [提交与私有数据](../submit-private/README.md) |
| 页错误与超时复位记到哪个虚拟机进程、虚拟机强关的整组清理 | [故障归属与虚拟机退出清理](../fault-cleanup/README.md) |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `driver/ddi_misc.c` 的 `RkgDxgkSetVirtualMachineData` | 取工作者进程对象、判拒绝、写记录、记收下的日志与拒绝日志 |
| `driver/ddi.c` 的 `RkgLogSetVirtualMachineData` | 系统的 DDI 包装：每次调用记一行带返回值的日志 |
| `driver/ddi_misc.c` 的 `RkgSvmdRejSeen`、`RkgSvmdRejCount` | 四个拒绝原因的"已记过"位图与计数 |
| `driver/paging.c` 的 `RkgProcessVmRecord` | 由来宾进程对象取虚拟机记录的共用入口 |
| `driver/render.h` 的 `RKG_PROCESS` | 记录的四个字段与发布规则 |
| `driver/vmpolicy.h` 的 `RkgPvSvmdReject` | 拒绝分类：0 = 收下，1..4 = 四个拒绝原因 |
| `driver/vmpolicy.h` 的 `RkgPvVmResolve` | "由来宾进程对象取记录"的判定 |
| `driver/vmpolicy.h` 的 `RkgPvEscSecureAction`、`RkgPvKnownEscTypeKnown`、`RkgPvKnownEscHaveType` | 安全虚拟机的 Escape 处理分类与 `DriverKnownEscape` 类型字段的判定 |
| `driver/escape.c` 的 `RkgEscCallerSecure`、`RkgEscSecureKnownEscape` | 安全位的取数与安全虚拟机带 `DriverKnownEscape` 的 Escape 收尾 |
| `test/hosttest_core.c` 的 VRT-KPV-DATA vm-data | 三个纯函数的单测，含开发板实测的进程标志 |
| `test/hosttest_core.c` 的 VRT-KPV-DATA secure-vm | 安全虚拟机 Escape 判定的单测，按 SDK 头逐值输入 |

## 依赖

- 依赖：[能力声明与观测日志](../caps/README.md) 在建进程时把 `hKmdVmWorkerProcess` 与进程标志记进进程对象；`driver/render.h` 的 `RkgProcessFromHandle`（内联） 核 magic 取进程对象。
- 被依赖：[Escape 与诊断接口的限制](../escape-policy/README.md) 用 `RkgProcessVmRecord` 判调用方属于哪台虚拟机；[故障归属与虚拟机退出清理](../fault-cleanup/README.md) 用同一入口取 GUID 与安全位。

## 安全虚拟机

`Flags.SecureVirtualMachine` 为 1 的虚拟机是安全虚拟机。系统要求安全虚拟机的驱动只放行带 `DriverKnownEscape` 的 Escape `[SDK: shared/d3dukmdt.h:611]`；本驱动的落实：

- 调用方的安全位取到 1、Escape 不带 `DriverKnownEscape`：一律拒绝，信封返回 `STATUS_ACCESS_DENIED`，回法与[来宾属性的拒绝](../escape-policy/README.md)相同。
- 带 `DriverKnownEscape` 的：私有数据是系统定义的结构（开头 `D3DDDI_DRIVERESCAPETYPE`，四种），在信封校验之前分类；本驱动一种都不实现，四种都返回 `STATUS_NOT_SUPPORTED` 并写类型与长度。
- 非安全虚拟机与宿主进程的结果与不做这些判定时逐码相同。

缺省做法的依据（用户态驱动不发这类 Escape）、拦截位置与工作者进程的安全位读取见 [design.md](design.md) 的"安全虚拟机的 Escape"一节；拒绝日志的原文见 [escape-policy 的 reference.md](../escape-policy/reference.md)。安全虚拟机在本开发板上搭不出来（GPU 不在系统 IOMMU 后面），相关行为仅由单元测试覆盖。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [platform.md](platform.md) | 系统对这一块的接口、参数与调用约束，每条标依据 |
| [design.md](design.md) | 记录的归属、再设一次的行为、生存期约束、并发口径与安全虚拟机的 Escape 处理 |
| [reference.md](reference.md) | DDI 的返回值、日志原文与计数器位置 |
| [testing.md](testing.md) | 单元测试的组名与覆盖；验证记录 |
