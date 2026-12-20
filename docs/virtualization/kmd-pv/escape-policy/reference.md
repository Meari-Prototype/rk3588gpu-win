# Escape 与诊断接口的限制：日志与计数

- 文档号：`VRT-KPV-ESC`。

本文件写虚拟机进程 Escape 拒绝日志的原文、各字段与计数器的位置。回法与来宾属性见 [README.md](README.md)，上板判据见 [testing.md](testing.md)。

## 拒绝日志原文

拒绝经 Escape 分发层统一的拒绝记录函数 `RkgEscRefuse`（`driver/escape.c`）写出，整行的框架是：

`escape %s (0x%x) refused at %s: <原因与字段>; device %p, pid %p; later refusals of this code at this step are only counted`

第一个 `%s`、`0x%x` 是码表里的名字与码，`at %s` 是步骤名，`device`、`pid` 是 `DXGKARG_ESCAPE.hDevice` 与当前进程号（虚拟机进程的调用在宿主的 `vmmem` 上下文执行，同一台虚拟机的进程号相同，只作参考）。虚拟机进程发了不带来宾属性的码时步骤名是 `VM guest`，`<原因与字段>` 按所属虚拟机 GUID 取没取到分两种；取不到时写 `vm unknown`：

- 带虚拟机 GUID：

  `VM process may only send codes marked for guests (code flags 0x%x; process %p, name %wZ, vm %08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x, flags 0x%x)`

- 取不到虚拟机 GUID（`RkgProcessVmRecord` 判不出：不是虚拟机进程对象、没有登记到工作者进程或没有记录）：

  `VM process may only send codes marked for guests (code flags 0x%x; process %p, name %wZ, vm unknown, flags 0x%x)`

| 字段 | 含义 |
|---|---|
| `code flags 0x%x` | 该码在码表里的属性（`RKGPU_ESCF_*`）；不带 0x20（`RKGPU_ESCF_GUEST`）才会被拒 |
| `process %p` | 调用方进程对象：`hDevice` 所属的进程对象；`hDevice` 无效时取 `hKmdProcessHandle` 所属的；都没有时 `NULL` |
| `name %wZ` | 进程对象里记的进程名（系统建进程时给的名字，最多 64 个字符）；没给名字或没有进程对象时写 `(none)` |
| `vm %08x-…` | 所属虚拟机的 GUID，由 `RkgProcessVmRecord`（虚拟机数据的共用入口）从工作者进程对象取 |
| `flags 0x%x` | `DXGKARG_ESCAPE.Flags.Value` 原值 |

日志级别 `'W'`。同一个（步骤、码）只写第一次：之后只计数、不再写日志，免得来宾连发同一码刷屏。

管理员位拒绝（`escape %s refused: device %p not created by an elevated administrator`）是虚拟机进程权限模块之前的既有行，原文见 [vm-process/README.md](../vm-process/README.md)；虚拟机进程的管理级码在进本模块之前已被它拒绝。

## 安全虚拟机的拒绝日志

安全虚拟机有两种拒绝，与上面的来宾属性拒绝分开记。调用方的安全位来自虚拟机记录（[虚拟机数据与安全虚拟机](../vm-data/README.md)），取得到时 GUID 一定有值，因此这两种日志没有 `vm unknown` 形式：

- 安全虚拟机发了不带 `DriverKnownEscape` 的码（进过码表，经 `RkgEscRefuse` 按步骤 `secure VM` 与码去重），`<原因与字段>` 是：

  `secure VM may only send DriverKnownEscape escapes (process %p, name %wZ, vm %08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x, flags 0x%x)`

- 安全虚拟机发了带 `DriverKnownEscape` 的 Escape（不进码表，没有码，按原因去重一条）。`type` 写私有数据开头的 `D3DDDI_DRIVERESCAPETYPE` 原值；私有数据比 32 位类型字段短时第一个占位写 `type short` 与取不到的类型值，类型越界时写 `type out-of-range`：

  `escape: DriverKnownEscape type %lu size %lu refused: secure VM may only send known escapes and this driver implements none (process %p, name %wZ, vm %08x-…, flags 0x%x); later refusals of this reason are only counted #%ld`

第二种返回 `STATUS_NOT_SUPPORTED`（DDI 返回值，不是信封 status），因为这类私有数据不是本驱动的信封。字段含义与第一种日志的对应字段相同：`process` 是 `hDevice` 所属进程对象（无效时取 `hKmdProcessHandle` 所属的），`name` 没有进程名时写 `(none)`，`#%ld` 是该原因的累计次数。

## 来宾读取视频状态的日志

虚拟机进程第一次读 `0xE08 VIDEO_STATE` 时写一行 `I`，之后只计数（`driver/escape.c` 文件级的 `RkgEscVidStateGuestCalls`），不再写：

`escape VIDEO_STATE (0x%x) from a VM process: the five head fields only (size %u, version %u); %u bytes zeroed from offset %u; process %p, pid %p`

出参不超过头五项（`Bytes` 不大于 20）时没有可清的字段，同一次调用写的是另一种行——没有清零字节数可写：

`escape VIDEO_STATE (0x%x) from a VM process: the five head fields only (size %u, version %u); nothing zeroed, the head fields are the whole output; process %p, pid %p`

这一种走不到：码表的最小出参是版本 3 的 144 字节，出参容量不够时由分发层先拒绝（[诊断 Escape 的参考](../../../kmd/diagnostics/diag-escapes/reference.md) 的日志行表有这一行）。两种行按同一个条件分支，`RkgpuVidStateGuestScrub` 也按它早退，所以日志里写出的清零字节数不会越过调用方的缓冲。

| 字段 | 含义 |
|---|---|
| `0x%x` | 码，`0xe08` |
| `size %u`、`version %u` | 本次写出的字节数与版本号（`RkgpuVidStateOutBytes` 的结果），来宾收到的头五项里的 `Size`、`Version` 与之相同 |
| `%u bytes zeroed from offset %u` | 清零的字节数与起点（起点固定 20，头五项之后）；`Bytes` 不大于 20 时整段换成 `nothing zeroed, the head fields are the whole output` |
| `process %p`、`pid %p` | 调用方的进程对象与进程号：虚拟机进程的调用在宿主的 `vmmem` 上下文执行，进程号只作参考 |

这是分级的结果，不是拒绝：Escape 成功，出参只交头五项。

## 计数器位置

| 计数 | 位置 | 归零时机 |
|---|---|---|
| 来宾属性拒绝、安全虚拟机不带 `DriverKnownEscape` 的拒绝 | `driver/escape.c` 文件级 `static volatile LONG RkgEscRefusals[步骤][码表下标]`，与分发层其它拒绝同一张表；两种拒绝是不同步骤（`VM guest`、`secure VM`），分开计 | 驱动卸载时随映像清零；重启 GPU 设备不清零 |
| "已记过"位（安全虚拟机带 `DriverKnownEscape`） | `driver/escape.c` 文件级 `static volatile LONG RkgVmKeEscSeen`，单原因一位 | 同上 |
| 累计次数（安全虚拟机带 `DriverKnownEscape`） | `driver/escape.c` 文件级 `static volatile LONG RkgVmKeEscTimes` | 同上 |
| 来宾读 `0xE08` 的次数（第一次写日志行） | `driver/escape.c` 文件级 `static volatile LONG RkgEscVidStateGuestCalls` | 同上 |

计数只进日志行的 `#N`，不进适配器的诊断计数结构 `RKG_DIAG`——0xE01 的布局与用户态共用，加字段要升 ABI。
