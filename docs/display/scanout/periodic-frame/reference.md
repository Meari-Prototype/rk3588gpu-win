# 周期帧通知的参考

本文件写注册表开关、两个 DDI 的返回码、日志行原文、`Time` 与句柄的编码、计数器与常量。

## 注册表开关

服务键 `Parameters`，类型 `REG_DWORD`。

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `PeriodicFrame` | 0 / 1 | 1（INF 写入 1，不覆盖已有值；不设或读不出时按 1） | `DriverEntry` 读一次；改了要重载驱动 |

- 只认 0 与 1。其它取值按 0 处理，并写一行 W，写明取值与"改了要重载驱动"。
- 为 1 或不设时显示变体挂两个 DDI，并写一行 I；只计算变体不挂，开关恒 0。
- 写 0 时写一行 I，两个槽位为空，中断镜像、`LINE_FLAG` 写组、ISR 与 DPC 的读写与没有这个功能时相同。

## 建与毁的返回码

| 情形 | 返回码 | 日志里的原因 |
|---|---|---|
| 建成功 | `STATUS_SUCCESS` | — |
| 参数块为空 | `STATUS_INVALID_PARAMETER` | `the argument block is NULL` |
| 没有显示上下文 | `STATUS_INVALID_PARAMETER` | `no display context` |
| 目标号大于 2 | `STATUS_INVALID_PARAMETER` | `target out of range` |
| `Time` 超过 32 位，或换算出的行数大于一帧 | `STATUS_INVALID_PARAMETER` | `time longer than a frame` |
| 本目标已有通知而比较行不同 | `STATUS_UNSUCCESSFUL` | `target already notifies at line <l>` |
| 本目标已有 4 项 | `STATUS_UNSUCCESSFUL` | `target has 4 notifications` |
| 毁成功 | `STATUS_SUCCESS` | — |
| 毁的句柄不是本驱动给出的 | `STATUS_INVALID_PARAMETER` | `the value is not a handle this driver gave out` |
| 毁的句柄指向空项 | `STATUS_INVALID_PARAMETER` | `slot <n> holds no notification` |

- 每种拒绝只写一次详情，之后只计数。原因串写在行首，行原文见下一节。
- 建通知的 DDI 不分配内存，因此没有 `STATUS_NO_MEMORY` 这一支。

## `Time` 与句柄

- `Time` 以 100 ns 为单位，是垂直同步之前的偏移，不长于一帧。
- 换算：`lines = ceil(Time × 像素时钟 kHz ÷ (htotal × 10000))`；`lines` 大于名义总行数时拒绝。
- 比较行 = `(帧开始行 + 名义总行数 − lines) mod 名义总行数`。
- 句柄 = 表下标按位或魔数 `0x50464E00`（三个字节 `PFN` 在高位，低 4 位留给下标）。表的 12 项对应下标 0～11。
- 毁通知时按句柄反查下标，魔数不符或下标不小于 12 时回 `STATUS_INVALID_PARAMETER`；驱动不解引用系统交回的句柄。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `ddi: Parameters\PeriodicFrame read failed (0x<状态>) -> treated as 1 (the periodic frame notification DDIs stay hooked; reload the driver after changing it)` | W | 值读不出来（例如类型不是 `REG_DWORD`），按缺省 1 处理 |
| `ddi: switch 0 from Parameters\PeriodicFrame: the periodic frame notification DDIs are not hooked (reload the driver after changing it)` | I | 开关显式写 0 关闭 |
| `ddi: switch <值> from Parameters\PeriodicFrame is not 0 or 1 -> treated as 0 (the periodic frame notification DDIs are not hooked; reload the driver after changing it)` | W | 开关取值不合法；只写一次 |
| `ddi: periodic frame notification DDIs hooked (PeriodicFrame=1; reload the driver after changing the switch)` | I | 两个 DDI 已挂 |
| `disp.pfn: create target <t> time <T> id <n> -> line <l> (frame start line <f>, vtotal <v>), handle 0x<h>` | I | 建成功，写出比较行、帧开始行、总行数与句柄。`<v>` 是目标时序的总行数（2160p60 为 2250，与源的大小无关）；`<l>` 与 `<v>` 都是 0 时本目标还没有名义时序，见下一行 |
| `disp.pfn: create target <t>: registered without a comparison line, the target has no nominal timing yet (pclk <k> khz, htotal <h>, vtotal <v>); line flag 1 stays off and nothing is notified until a mode commit records the timing (later ones are not logged)` | W | 建成功但没有比较行：行标志 1 没有打开，通知不会到达。每目标只写第一次 |
| `disp.pfn: create target <t> time <T> id <n> rejected: <reason> (…; later ones are only counted)` | W | 建的拒绝，括号里按原因补对象与取值 |
| `disp.pfn: destroy target <t> handle 0x<h>: <n> notification(s) left on the target` | I | 毁成功，写出本目标剩下的项数 |
| `disp.pfn: destroy handle 0x<h> rejected: <reason> (…; later ones are only counted)` | W | 毁的拒绝 |
| `disp.pfn: port <p> frame start interrupt at line <f> of <v>` | I | 帧开始行第一次读到与变化时各写一行；相差不超过一行不算变化。设备启动之后每目标的第一行写在该目标第一次有通知时，之后行不变就不再写 |
| `disp.pfn: port <p>: line flag 1 line <l> not written (cfg_done did not self clear, polls <n> <ms> ms, cfg_done 0x<x>)` | W | 两个 HDMI 口写 `NUM1` 没等到提交位自清 |
| `disp.pfn: target 2: line flag 1 line <l> not written: <reason>` | W | 目标 2 写 `NUM1` 失败，原因来自 VP0 的写组 |
| `disp.pfn: line flag 1 disabled on every target at device stop (IrqEnable 0x<旧> -> 0x<新>)` | I | 停设备撤使能 |
| `disp.pfn: counts target <t>: created <n>, destroyed <n>, rejected <n>, line irqs <n>, notified <n>` | I | 停设备时每目标一行计数 |
| `disp.pfn: counts: <n> create/destroy request(s) rejected before a display target was known (no context or a target out of range)` | W | 目标号未判过就拒绝的次数；为 0 时不写 |
| `disp.pfn: no work item for the line flag rearm (allocation failed at device start): the comparison line stays at the value of the last write until the next mode change; <n> such requests` | W | 工作项没有分配成功；只写第一次 |
| `disp.pfn: cannot allocate the work item for the line flag rearm (<n> bytes): the comparison line is only rewritten at the next mode change until the next device start` | W | 建上下文时分配工作项失败 |

- `port`、`target` 后是目标号：0 = 第一个 HDMI 口、1 = 第二个 HDMI 口、2 = DP 目标。
- 帧开始行没有读到过时按 0 计算，建通知的行里写 `frame start line 0`。

## 计数器

计数器在 `RKG_DISP_PFN` 里，每目标一份，写方都在 `Disp->Lock` 内或中断里用 `Interlocked*`。

| 计数 | 含义 |
|---|---|
| `Created` | 建成功的次数 |
| `Destroyed` | 毁成功的次数 |
| `Rejected` | 拒绝的次数，按目标分 |
| `LineIrqs` | 行标志 1 中断的次数 |
| `Notified` | 成功上报类型 14 的次数 |

- `Rejected` 不含参数块为空、没有显示上下文与目标号越界三种：那时还没有表，三种原因共用一个静态计数，停设备时单独写一行。
- 停设备时 `created` 应等于 `destroyed`（探针建了几项就毁几项）。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `RKG_PFN_PER_TARGET` | 4 | 每个目标最多几项 |
| `RKG_PFN_TARGETS` | 3 | 目标数 |
| `RKG_PFN_COUNT` | 12 | 表长 |
| `RKG_PFN_HANDLE_MAGIC` | `0x50464E00` | 句柄的高位魔数 |
| `RKG_PFN_HANDLE_MASK` | `0xFFFFFFF0` | 句柄的魔数掩码 |
| `RKG_PFN_LINE_FLAG_SHIFT` | 16 | `NUM1` 在 `LINE_FLAG` 的位移 |
| `RKG_PFN_LINE_FLAG_NUM1` | `0x1FFF0000` | `NUM1` 的掩码 |
| `RKG_DISP_IRQ_LINE1_SHIFT` | 8 | 镜像里行标志位的起始位号 |

- 拒绝原因的种类有五种：`INVALID`、`TIME`、`LINE`、`FULL`、`HANDLE`，去重位图按目标分。
