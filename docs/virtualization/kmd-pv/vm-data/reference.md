# 虚拟机数据：接口与日志

- 文档号：`VRT-KPV-DATA`。

本文件写 `DxgkDdiSetVirtualMachineData` 的返回值、每一行日志的原文与计数器位置。收下的规则见 [README.md](README.md)，设计选择见 [design.md](design.md)。

## DDI

| 项 | 内容 | 依据 |
|---|---|---|
| 入口 | `DxgkDdiSetVirtualMachineData`，WDDM 2.4 起可用，PASSIVE 调用 | `[SDK: shared/d3dkmddi.h:5583-5592]` |
| 参数 | `hKmdVmWorkerProcess`（虚拟机工作者进程的 KMD 句柄）、`pVmGuid`（虚拟机 GUID）、`Flags`（位 0 `SecureVirtualMachine`、位 1 `LinuxVirtualMachine`） | `[SDK: shared/d3dkmddi.h:5562-5571]` |
| 收下时回 | `STATUS_SUCCESS`。记录写进工作者进程对象 | `driver/ddi_misc.c` 的 `RkgDxgkSetVirtualMachineData` |
| 拒绝时回 | `STATUS_INVALID_PARAMETER`。四种原因见下面"拒绝日志" | `driver/vmpolicy.h` 的 `RkgPvSvmdReject` |
| 同一工作者进程再设一次 | 保留第一次的记录；记录相同时不写日志，不同时写一行 `W`（只写第一次），都回 `STATUS_SUCCESS` | 见 [design.md](design.md) 的"同一个工作者进程再设一次" |

## 收下的日志

每个虚拟机记一行（同一工作者进程只在收下第一次记录时写）：

```
ddi: SetVirtualMachineData worker <工作者进程对象>: vm <GUID> secure <0|1> linux <0|1> (flags 0x<值>)
```

GUID 的格式是 `%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x`。上板判读：GUID 等于 `(Get-VM <名称>).Id`，非安全 Windows 虚拟机 `secure 0 linux 0`。写它的位置在 `RkgDxgkSetVirtualMachineData` 的收下分支。

系统的 DDI 包装函数每次调用另记一行（收下与拒绝都记）：

```
ddi: SetVirtualMachineData worker <句柄> flags 0x<值> -> 0x<返回值>
```

这一行先记返回值，因此收下时同一笔调用有两行（`driver/ddi.c` 的 `RkgLogSetVirtualMachineData`）。

已收下记录的工作者进程又收到不同的记录时写一行（只写第一次，之后只计数），保留第一次的记录：

```
ddi: SetVirtualMachineData worker <工作者进程对象>: a different record is ignored, the first one is kept (kept vm <GUID> secure <0|1> linux <0|1>; new vm <GUID> secure <0|1> linux <0|1>, flags 0x<值>); later different records are only counted
```

## 拒绝日志

| 原因 | 条件 | 原文（`<...>` 是取值） |
|---|---|---|
| 1 | `hKmdVmWorkerProcess` 为 NULL | `ddi: SetVirtualMachineData: reject 1/4: hKmdVmWorkerProcess NULL (args <Args>, worker <句柄>, class <分类>, guid <指针>); later rejections of this reason are only counted #<次数>` |
| 2 | 句柄不是本驱动建的进程对象（magic 复核失败，含已销毁） | `ddi: SetVirtualMachineData: reject 2/4: hKmdVmWorkerProcess not a process of this driver (args ...); ...` |
| 3 | 进程对象不带 `VirtualMachineWorkerProcess` | `ddi: SetVirtualMachineData: reject 3/4: process is not a VM worker process (args ...); ...` |
| 4 | `pVmGuid` 为 NULL | `ddi: SetVirtualMachineData: reject 4/4: pVmGuid NULL (args ...); ...` |

四种都返回 `STATUS_INVALID_PARAMETER`。同一个原因只写第一次，行尾的 `#<次数>` 是这一原因的累计拒绝次数（含记过的那一次），计数在 `driver/ddi_misc.c` 的 `RkgSvmdRejCount`。

## 计数器

| 计数器 | 位置 | 含义 |
|---|---|---|
| `RkgSvmdRejSeen` | `driver/ddi_misc.c` 文件级 `static` | 位 1..4：对应原因已记过一行 |
| `RkgSvmdRejCount[1..4]` | 同上 | 各原因的拒绝次数 |

这些计数只进日志，不进适配器的诊断计数结构（0xE01 的布局与用户态共用，加字段要升 ABI）。驱动卸载时随映像清零；重启 GPU 设备不清零，因此重启后同一种拒绝不会再写第一次。

## 由来宾进程取记录

其它小模块不直接调这个 DDI，用的是 `driver/paging.c` 的 `RkgProcessVmRecord(来宾进程对象, &GUID, &安全位)`：成功回 TRUE；判不出（不是虚拟机进程、没有工作者句柄、工作者进程已销毁或不认识、没有记录）回 FALSE。判定组合在 `driver/vmpolicy.h` 的 `RkgPvVmResolve`。取不到时调用方的日志写 `unknown`。工作者进程读自己对象上的记录用 `RkgProcessVmOwnRecord(工作者进程对象, &GUID, &安全位)`：本对象有记录回 TRUE，否则回 FALSE。
