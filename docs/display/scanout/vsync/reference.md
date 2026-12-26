# 垂直同步中断的参考

本文件写注册表开关、`ControlInterrupt` 的行为、日志行与计数器。

## 注册表开关

服务键 `Parameters`，类型 `REG_DWORD`，StartDevice 在 `GpuReadStartParams` 里读一次。

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `Vop2Irq` | 0 / 1 | 0 | StartDevice 读一次；1 = 没有显示源也开垂直同步中断，只计数 |
| `GpuDisplay` | 0 / 1 | 1 | 见[第一个口接管的 reference.md](../port0-takeover/reference.md) |

- 两个都为 0 时不建上下文，初始化与恢复接管时的重设都直接返回，不访问寄存器、不记日志。
- 任一非 0 时有上下文，初始化与重设都写中断寄存器（同一个判定 `RkgDispCalcIrqSetup`）。
- 开关在运行时改不生效，改完要重启设备。

## ControlInterrupt 的行为

只实做 `CRTC_VSYNC`。接口由 `driver/ddi_disp.c` 的桩转到实做。

| 条件 | 返回值 | 副作用 |
|---|---|---|
| `CRTC_VSYNC`，开 | `STATUS_SUCCESS` | 清 pending、置镜像位、写 VP2 使能值；第二个口在运行时也写 VP1 使能值，记一行 'I' |
| `CRTC_VSYNC`，关 | `STATUS_SUCCESS` | 清镜像里的全局位、两个口都写屏蔽值；状态本来就关时不记日志 |
| 其它中断类型 | `STATUS_NOT_IMPLEMENTED` | 不访问硬件 |
| 没有上下文或没有 VOP2 映射 | `STATUS_NOT_IMPLEMENTED` | 不访问硬件 |
| 没有上下文，经 `ddi_disp.c` 的桩 | `STATUS_NOT_IMPLEMENTED` | 限频记一行 'W' |

- 系统开、关垂直同步中断的时机见[中断的开关](../../../external/dxgkrnl/flip-vsync.md#中断的开关)。开发板上一次
  开机里开关行成对出现。
- 停设备时 `ddi.c` 与销毁路径各关一次，第二次不记日志。

## 日志行

前缀 `disp.irq:`，中断资源那一行是 `disp:`。

| 行 | 级别 | 含义 |
|---|---|---|
| `disp: vop interrupt resource: gsiv 188 (ACPI _CRS), translated vector N, irql N affinity N level` | I | 第 4 个中断资源的登记，只在 StartDevice 解析资源时出现 |
| `disp.irq: VP0-VP3 INT_EN masked, pending cleared (bits 0x7d); SYS0 INT_EN 0x00000000 STATUS 0x00000000, SYS1 INT_EN 0x00000000 STATUS 0x00000000 before masking (both masked and cleared, then BUS_ERRPR enabled 0x00020002, bus errors 0/0); VP2 INT_EN 0x00200020, VP1 INT_EN 0x00200000, VP0 INT_EN 0x00200000 (IrqEnable 0x00 -> 0x20, GpuDisplay 1, Vop2Irq 0): second port not lit, VP1 opens when it lights up` | I | 中断已初始化，只开了第一个口（VP2）；第二个口点亮时再开 VP1，目标 2 在出帧时开 VP0。`SYS0`/`SYS1` 是屏蔽前读到的系统中断使能与状态（固件留下的值），读后两组都整组屏蔽并按状态清一次，再只开总线错误位（`0x00020002`）；`bus errors` 是两组至今的总线错误次数。三个 `INT_EN` 是各 VP 帧开始（场）位现在的写值：`0x00200020` 为开，`0x00200000` 为屏蔽 |
| `disp.irq: VP0-VP3 INT_EN masked, pending cleared (bits 0x7d); SYS0 INT_EN … before masking (both masked and cleared, then BUS_ERRPR enabled 0x00020002, bus errors 0/0); VP2 INT_EN 0x00200020, VP1 INT_EN 0x00200020, VP0 INT_EN 0x00200000 (IrqEnable 0x40 -> 0x60, GpuDisplay 1, Vop2Irq 0): second port was lit before init, its FS_FIELD request is kept` | I | 第二个口先于初始化点亮，初始化保留它的请求，两个口一起开；目标 2 的位同样保留 |
| `disp.irq: VP1 FS_FIELD requested (CRTC_VSYNC is still off; IrqInit or ControlInterrupt will enable it)` | I | 第二个口点亮时全局开关还关着，只记 `0x40`，硬件没写 |
| `disp.irq: CRTC_VSYNC enabled (VP2 INT_EN 0x00200020, VP1 INT_EN 0x00200000, VP0 INT_EN 0x00200000, IrqEnable 0x00 -> 0x20)` | I | 系统开了垂直同步中断；第二个口在运行时镜像带 `0x40`，VP1 一起开（`0x00200020`）；目标 2 在运行时镜像带 `0x04`，VP0 一起开 |
| `disp.irq: CRTC_VSYNC disabled (VP2 INT_EN 0x00200000, VP1 INT_EN 0x00200000, VP0 INT_EN 0x00200000, IrqEnable 0x20 -> 0x00)` | I | 系统关了垂直同步中断，三个 VP 都屏蔽；第二个口与目标 2 在运行时镜像保留 `0x40`、`0x04` |
| `disp.irq: target 1 vsync from port 1 source 0 target mask 0x3` | I | 该目标的上报签名变化后的第一次上报：目标号、提供节拍的端口、提供像素的源与源的位图。端口与目标同号（复制、扩展与单路径都一样） |
| `disp.irq: target 2 vsync from vp0 source 2 target mask 0x4` | I | 目标 2（DP）的上报签名变化后的第一次上报：目标号、提供节拍的是 VP0、提供像素的源与源的位图 |
| `disp.irq: vsync off-report targets 0x2: target 0 - (source 255), target 1 port not ready (source 0); off reports 0 0, 1 12` | I | 代报的目标集合变化时写一行：每个目标的原因（`powered off` = 显示器关停，`port not ready` = 口没有就绪，`-` = 不在代报集合里）、提供像素的源与两个目标累计的代报次数 |
| `disp.irq: VP1 FS_FIELD enabled for the second port (INT_EN 0x00200020, IrqEnable 0x20 -> 0x60)` | I | 第二个口点亮后开自己的中断 |
| `disp.irq: VP1 FS_FIELD disabled for the second port (INT_EN 0x00200000, IrqEnable 0x60 -> 0x20)` | I | 第二个口进待机或关输出前关自己的中断 |
| `disp.irq: re-arm: VP0-VP3 INT_EN masked, pending cleared (bits 0x7d); SYS0 INT_EN 0x00000000 STATUS 0x00000000, SYS1 INT_EN 0x00000000 STATUS 0x00000000 before masking, then BUS_ERRPR enabled (bus errors 0/0); IrqEnable 0x20 kept; VP2 INT_EN 0x00200020, VP1 INT_EN 0x00200000, VP0 INT_EN 0x00200000: CRTC_VSYNC is on, FS_FIELD enabled on the first port; second port and target 2 not running` | I | 恢复接管时按镜像重设。`IrqEnable` 是镜像，重设不改它；`SYS0`/`SYS1` 同初始化行；三个 `INT_EN` 中 `0x00200020` 为打开 `FS_FIELD`，`0x00200000` 为保持屏蔽。末尾的说明另有几种：`CRTC_VSYNC is on, FS_FIELD enabled on both ports and on vp0 for target 2`（镜像 `0x64`）、`… on both ports; target 2 is not running, VP0 stays masked`（`0x60`）、`… on the first port and on vp0 for target 2; VP1 stays masked`（`0x24`）与 `CRTC_VSYNC is off, every video port stays masked until ControlInterrupt enables it`（镜像 `0x00`、`0x40` 或 `0x04`） |
| `W disp.irq: vop2 bus error (BUS_ERRPR): SYS0 1 time(s) status 0x00000002, SYS1 0 time(s) status 0x00000000; the vop2 reported an AXI error while fetching or writing a buffer (logged once, later ones only counted)` | W | DPC 第一次看到总线错误时写一行：两组的次数与最近一次读到的非 0 `INT_STATUS`。之后只计数，次数在初始化与恢复重设两行的 `bus errors` 里 |
| `W disp.irq: VOP2 not mapped: interrupts left disabled` | W | 有上下文但没有映射，寄存器一个都不访问 |
| `W disp.irq: re-arm: VOP2 not mapped: INT_EN not written (IrqEnable 0x20)` | W | 恢复接管时重设，有上下文但没有映射，寄存器一个都不访问 |

- ISR 不记日志；DPC 只在目标的上报签名或代报集合变化时记一行，每帧都走的路径不留痕。需要确认的口集合的
  那一行是 `disp.flip:` 前缀，见[翻页的参考](../flip/reference.md#日志行)。
- 资源行里的 `gsiv` 是 ACPI 里的 GSIV，`translated vector` 是系统转换后的向量，两者不是一回事。

## 计数器

| 名称 | 含义 | 哪里看 |
|---|---|---|
| `VsyncCount` | 帧开始（场）的次数 | 0xE03、`gpudiag disp` 的 `vsync` |
| `IsrCount` | 三个 VP 的 ISR 认领次数之和 | 0xE03、`gpudiag disp` 的 `isr` |

- 只有一个口时两个数由同一次判断一起加，增量相等。
- 两个口都点亮时每帧认领两次，`isr` 的增量约为 `vsync` 的两倍；复制时第二个口待机，两个数仍相等。
- 只设 `Vop2Irq` 时两个数仍然增长，但没有上报。
- `PortPeriod100ns[口]` 不出现在 0xE03，只在驱动内部给扫描行、模式与 VidPn 用。
- 0xE03 的显示侧字段整体见[扫描与翻页](../README.md)。
