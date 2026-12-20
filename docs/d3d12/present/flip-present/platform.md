# 呈现的平台规则

上级：[flip 呈现](README.md)。本文件写一帧 D3D12 呈现从 `pfnPresent` 到屏上经过的三处规则：运行时交下来的同步间隔与撕裂标志、dwm 的直接翻转询问、内核的翻页与光圈段选择；以及开发板上内核侧五个注册值不存在时的含义。本驱动自己的做法见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 同步间隔与撕裂标志来自运行时

运行时的 `Present` 把同步间隔与撕裂标志换成 DDI 的 `FlipInterval` 与 `Flags`：

| 应用的调用 | DDI 的取值 |
|---|---|
| `Present(0, 0)`、`Present(1, 0)`～`Present(4, 0)` | `FlipInterval` 为 `IMMEDIATE`～`FOUR`，`Flags.AllowTearing` 为 0 |
| `Present(0, DXGI_PRESENT_ALLOW_TEARING)` | `FlipInterval` 为 `IMMEDIATE_ALLOW_TEARING`（5），`Flags.AllowTearing` 为 1 |

- `DXGI_PRESENT_ALLOW_TEARING` 是 0x200 [SDK: shared/dxgi.h:1791]；DDI 的 `Flags.AllowTearing` 是位 4（0x10）[SDK: um/dxgiddi.h:64-76]。头文件对取值 5 的注释是"等价于 IMMEDIATE 加上 API 的 ALLOW_TEARING 标志" [SDK: um/dxgiddi.h:54-57]。
- 带撕裂标志的交换链要先由系统回答支持：DXGI 1.5 的 `CheckFeatureSupport` 用 `DXGI_FEATURE_PRESENT_ALLOW_TEARING` 查询 [SDK: shared/dxgi1_5.h:1261]。开发板实测：探针的 `present_factory` 行是 `tearing_hr=0x00000000 allow_tearing=1`。
- 0 与 5 两组都照表交下来：本驱动只核取值，表外的间隔写一行原因、原值留给运行时与内核，两侧不一致写一行，都不改写（见 [design.md](design.md) 的"同步间隔与撕裂"）。
- 本驱动不判断这一帧能不能撕裂。D3D12 的 DDI 没有查内核翻页能力这一项，内核能力在适配器初始化时由系统与驱动定下（下一节）；据此改写间隔会把运行时的决定改掉。

## dwm 的直接翻转询问

dwm 在尝试直接翻转前、每次模式切换后与重建自己的交换链后，经 D3D11.1 表的 `pfnCheckDirectFlipSupport` 向 D3D 用户态驱动查询：应用的交换链缓冲能不能不经拷贝直接翻到屏上。回答由 D3D 用户态驱动作出，与本驱动无关；十项条件的写法见 [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/design.md)，条件是：

1. 两份资源都在，且都带 KMT 分配句柄。
2. 都是二维、单 mip、单层、单采样。
3. 同宽高、同格式族（`B8G8R8A8` 族）、同行距。
4. 应用侧那份带 `MISC_SHARED | MISC_DISPLAYABLE_SURFACE`，dwm 侧那份是主表面。
5. 询问不带 `D3D11_1DDI_CHECK_DIRECT_FLIP_IMMEDIATE`：带这一位时一律回 `FALSE`，本驱动的 `FlipCaps.FlipImmediateMmIo` 保持 0。

D3D12 这一侧在询问里出现的是本模块建出的交换链缓冲，D3D 用户态驱动按它的资源级私有数据 `RKG_SURF_PRIV` 还原宽高、格式、行距与两个标志位（[可显示资源](../displayable/README.md)）。私有数据与实际分配不符时，这一路回答 `FALSE`，dwm 仍然合成，画面仍然出来但多一次拷贝。

回答 `TRUE` 只表示用户态认为兼容。实际是否进入直接翻转还看 dwm 的内部决定与内核固定缓冲时的核对：内核固定直接翻转缓冲要求每个分配带"直接翻转主表面"内部位（分配内部标志 0x2000），缺这一位时固定失败，dwm 在同一帧退出直接翻转（[直接翻转](../../../display/present/independent-flip/README.md)）。

## 内核的翻页与段选择

- 段：光圈段（段 1）在描述符上带 `DirectFlip`（0x400）标志；`vop_mmu` 就绪、光圈段可用时驱动才上报 `SupportDirectFlip`，未就绪时翻页与扫描分配拒绝。退役前按预留连续块容量判 200 MB 门槛与 `ScanSegMB` 开关均已删除；光圈固定 1 GiB。
- 段选择：就绪后可上屏的分配都放光圈段 1、读/写集合 `0x1`；`F_NO_CPU_VISIBLE` 不再改变段与可见性。退役前板上实测的内核行是 `seg 2 sets r/w 2 e 0 flags2 0 (cpuvis 0) priv flags 21`；换算格式不可扫描的候选降回普通共享的段 1 并写一行降回原因；退役前私有标志只写 0x20 时 `pfnAllocateCb` 返回 0x80070057。
- 翻页核对：每次翻页先核提交模式（32 位 RGB、行距装得下一行、整面小于 4 GiB），再按分配记录核宽高、行距与格式；可显示分配的路径旋转不是 `IDENTITY` 时判不兼容。不兼容时不写硬件、把本次地址记成已扫、仍然报完成——拒绝或不报完成会让系统每帧重发同一帧（[翻页](../../../display/scanout/flip/README.md)、[直接翻转](../../../display/present/independent-flip/README.md)）。
- 立即翻页与本驱动：dwm 的询问带 `IMMEDIATE` 时 D3D 用户态驱动回 `FALSE`（本驱动没有立即翻页），因此应用请求的间隔 0 或 5 在本驱动这一路上最终仍由 dwm 合成后按垂直同步上屏；屏上是否出现撕裂取决于 dwm 与内核的路径，不以驱动交下去的标志为转移 `[推断]`。上板的探针只判 `Present` 是否返回 `S_OK`，不判画面撕裂。

## 开发板上五个注册值

开发板实测（`d3d11probe -presentcaps` 与 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下五个值）：

| 值 | 开发板 | 不存在时的含义 |
|---|---|---|
| `GpuDisplay` | 1 | 显示 DDI 与显示上下文齐全；能力位 `SupportDirectFlip` 与 `FlipCaps.FlipIndependent` 要在它非 0 时才报 |
| `Mpo` | 不存在 | 没有多平面叠加的开关；本驱动与内核都不走上叠平面的呈现路径（[多平面叠加能力](../../../display/mpo/caps-check/README.md)） |
| `HwSch` | 不存在 | 没有硬件调度，队列没有硬件队列：呈现的 `hHwQueues[0]` 与 `BroadcastQueueCount` 都是 0，呈现仍走运行时的上下文路径（[命令队列](../../queues/command-queues/README.md)） |
| `ScanSegMB`（退役前开关） | 不存在 | 已随扫描段退役删除；退役前第 2 段按缺省 256 MiB 预留、达到 200 MB 门槛时系统保留 `SupportDirectFlip`（类型 19 回 1） |
| `FlipTrace` | 不存在 | 没有翻页环形诊断，停设备时没有 `disp.flip: trace dump`；判断有没有进入直接翻转改用 `disp present counts` 的计数与探针画面 |

同一时刻内核日志没有 `DRIVERCAPS` 行（该行只在驱动启动时写），要看 `flip caps` 得取整轮运行的内核日志。两项能力查询的回答：`qai_dflip`（类型 19 直接翻转）`Supported=1`、`qai_iflip`（类型 28 独立翻转）`Supported=1`，都是开发板实测。

## 对呈现入口的要求

- 间隔与标志只核取值、写日志，不改写入参：覆盖字段恒为假，标志原样留在入参里。
- 源面须是建出的可显示资源：内核按它的私有标志选段，不是可显示资源就没有可扫描的段。
- 表外间隔与不一致各写一行原因，写出对象、字段与取值；同一原因只写第一次。
- 脏矩形与 `OptimizeForComposition` 只进详细行：本驱动不按脏矩形裁剪，两者不影响呈现。

## 开发板上还要取的读数

1. 运行时对 `Present(0, DXGI_PRESENT_ALLOW_TEARING)` 与 `Present(1, 0)` 交下来的间隔与标志：详细日志里第一次撕裂呈现应是 `FlipInterval=5 (immediate-allow-tearing) Flags=0x10 AllowTearing=1`，没有 "out of the table" 与 "tearing needs" 两类原因行。
2. 脏矩形与 `OptimizeForComposition`：`Present1` 的脏矩形是否原样进 DDI、窗口合成时 `OptimizeForComposition` 是否为 1。取值写进 [design.md](design.md) 的"上板要核实"与本节。
3. 撕裂画面：设 `HwSch` 之前不判撕裂；硬件调度与立即翻页都在内核一侧补齐之后，才按 `disp present counts` 与画面判读 `IMMEDIATE_ALLOW_TEARING` 的实际效果。
