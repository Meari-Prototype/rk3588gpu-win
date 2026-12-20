# 计算的参考

本文件列出长派发拆分的六个开关、拷贝诊断的一个开关、日志行的字段与取值。

## 开关

六个开关都从环境变量读，在建设备时读一次，进程内各设备共用同一份取值。取值不是十进制整数、或超出范围时用缺省值，并在建设备的那行日志里写出原文与改用的缺省值。

| 变量 | 缺省 | 取值范围 | 含义 |
|---|---|---|---|
| `RK_VK_SPLIT` | 打开 | 恰好是 `0` 时关闭 | 总开关。关闭时录制走改动前的原路径 |
| `RK_VK_SPLIT_TARGET_MS` | 500 | 10～1900 | 目标段长（毫秒）。一段里基于实测的累计估计超过它就在下一个派发之前切段（缺省档的估时不计入累计、也不触发切段）；单个派发超过它就拆片 |
| `RK_VK_SPLIT_DEFAULT_US` | 1 | 1～100000 | 没有实测值时每次调用的微秒数。开发板 239 条实测 2.0 ns～56.4 µs（普通算子 2.0～185.6 ns），缺省取开关的最小值 1 µs |
| `RK_VK_SPLIT_MAX_PIECES` | 64 | 2～1024 | 每次派发最多几片 |
| `RK_VK_SPLIT_SHADER_FACTOR` | 8 | 1～1024 | 只有同一着色器二进制别的推送常量的实测值时，乘这个倍数 |
| `RK_VK_SPLIT_FORCE_PIECES` | 0 | 0，或 2～1024 | 测试用：每个直接派发不看估计，按线性序等分成这么多片，片之间切段，不受一轮并发的下限约束。工作组数少于设定值时按原估计走 |

取值非法时按缺省值继续，不是关闭功能：上板时一个写错的开关不应让长派发重新超时。

没有实测值的派发先按估时（调用数 × 缺省速率）判：估时不超过目标段长的一次也不拆，标 `fits`；估时超过目标段长、调用数不少于 32768、并且够得上两轮的，按整轮并发等分成至多 16 片，标 `reason=first`。缺省 1 µs、目标 500 ms 时估时超过目标本身就意味着调用数不少于 500000，32768 这个下限只在开关改得更早越线时才起作用。现行规则是估时不到目标就不拆：按调用数硬拆会让估时 32～155 ms 的廉价派发多出 4～15 段，板上四个模型因此比不拆慢 25%～41%。循环很重、每次调用远慢于缺省 1 µs 的着色器第一次出现时估时可能偏低，这时要先让它被实测到一次，或由应用显式设 `RK_VK_SPLIT_FORCE_PIECES`。

总开关只能在 v10、`PAN_WDDM` 构建、主命令缓冲里起作用。其它情形下设备上的开关恒为 false，环境变量不起作用。

拷贝诊断另有一个开关，与上面六个无关，在第一次录制目标为 AFBC 图像的缓冲到图像拷贝时读一次：

| 变量 | 缺省 | 取值范围 | 含义 |
|---|---|---|---|
| `RK_VK_COPY_DIAG` | 关闭 | 恰好是 `1` 时打开 | 目标是 AFBC 图像的 `vkCmdCopyBufferToImage2` 每个区域写一行 `panvk: copy diag:`，进程内只写前 64 行。只写日志，不改命令流 |

## 日志行

日志写到标准错误。对象与取值都在行里，不写原因的行不出现。

### 建设备

```
panvk: dispatch split <enabled|disabled> (arch=<n>, PAN_WDDM=<0|1>, timestamp_frequency=<n>[ (zero, no timing)]); <配置说明>
```

- `arch` 是编译进驱动的架构号，只有 10 会生效。
- `PAN_WDDM` 为 0 表示这个构建没有 WDDM 后端，拆分恒不生效。
- `timestamp_frequency` 为 0 时带 `(zero, no timing)`：无法实测耗时，速率只能取缺省值。
- 配置说明是六个开关的生效值，形如 `split=on target_ms=500 default_us=1 max_pieces=64 shader_factor=8 force_pieces=0`；有非法取值时后面接 `; RK_VK_SPLIT_TARGET_MS="abc" invalid (want 10..1900), using 500` 这样的片段，一条一个。

### 拆成多片或先切段

```
panvk: dispatch split: <计划说明>
```

进程内前 16 次写全文，之后只计数。计划说明的字段：

| 字段 | 含义 |
|---|---|
| `wg=x×y×z` | 应用的组数 |
| `local=n` | 每组线程数 |
| `inv=n` | 调用数 = 组数的积 × 每组线程数 |
| `ps_per_inv=n` | 每次调用的皮秒数 |
| `src=exact\|shader\|default` | 速率的来源：精确键的实测值、同一二进制别的推送常量的最大值乘倍数、缺省值 |
| `est_ms=n` | 估计的 GPU 时间（毫秒） |
| `target_ms=n` | 目标段长 |
| `wave_wgs=n` | 一轮并发的工作组数 |
| `pieces=n` | 片数 |
| `piece_wgs=n` | 每片的工作组数（线性序），最后一片可能更少 |
| `cut_before=0\|1` | 在这个派发之前切段 |
| `reason=n` | 见下表 |

| `reason` | 含义 |
|---|---|
| `fits` | 估计不超过目标段长，不拆也不切段 |
| `cut` | 估计不超过目标段长，但本段累计加上它超过目标，在它之前切段。累计与切段只认基于实测的估时（`exact`、`shader` 两档），缺省档不计入累计、也不触发切段 |
| `split` | 拆成多片，每片不超过目标段长 |
| `capped` | 拆了，但每片仍超过目标段长：受一轮并发的下限或片数上限所限 |
| `below_wave` | 估计超过目标段长，但整个派发不够一轮并发，拆不开 |
| `first` | 这个着色器二进制没有实测值，且按缺省速率的估时超过目标段长（调用数不少于 32768、够两轮）：按整轮并发等分成至多 16 片（轮数不多于 16 时每片一轮），使第一次运行的每片落在目标段长附近。估时不超过目标段长的不拆（标 `fits`）；拆片之后本段累计从 0 起算，片的实测读回之后按 `exact` 一档计入累计 |
| `forced` | `RK_VK_SPLIT_FORCE_PIECES` 指定的片数 |
| `unmeasured` | 没有实测值、估时也不到目标段长：不拆，但单独成段并写时间戳，见下文 |
| `indirect` | 间接派发：不拆，按一整段计入累计 |
| `disabled` | 总开关关闭 |

### 没有实测值的派发单独成段

```
panvk: dispatch isolated (unmeasured): <计划说明>
```

进程内第一次出现时写这一行。它表示这个派发没有实测值、估时也不到目标段长：不拆，但单独成段，并给它写时间戳（调用方按 `panvk_split_should_measure` 判断）。读回之后同一个键按 `exact` 一档估时与累计，不再单独成段、不再写时间戳。

### 不拆的原因

```
panvk: dispatch not split (<reason>): <计划说明>
```

`reason` 是 `below_wave`、`capped`、`indirect` 之一。每种原因在进程内第一次出现时写一行全文，之后只计数。`capped` 已经拆了，这一行说明每片仍超过目标段长的原因；它同时会写一行"拆成多片"。

```
panvk: dispatch not split (secondary): cmdbuf=<指针> wg=x×y×z local=x×y×z
```

二级命令缓冲里的第一个派发（直接或间接）写这一行。二级命令缓冲的流由主命令缓冲的 `cs_call` 执行，切不开；这一行的 `wg` 与 `local` 是那个派发的网格与每组线程数，间接派发时 `wg` 为 `0×0×0`。

### 学到速率

```
panvk: dispatch rate learned: bin=<16 位十六进制> pc=<16 位十六进制> inv=<n> gpu_us=<n> ps_per_inv=<旧>-><新>
```

进程内前 16 次学到的速率各写一行全文，之后只计数（`totals` 行的 `rates` 字段是总数）。在命令缓冲重置或销毁时写，因此出现在用它录制的那一段之后。

| 字段 | 含义 |
|---|---|
| `bin` | 着色器二进制的 64 位散列，补齐 16 位十六进制 |
| `pc` | 推送常量的散列，只含这个着色器实际读的字；没读推送常量时为 `0000000000000000` |
| `inv` | 这一次的调用数 = 工作组数 × 每组线程数 |
| `gpu_us` | 这一次量到的 GPU 时间（微秒） |
| `ps_per_inv` | 每次调用的皮秒数，箭头左边是更新前的值（第一次学到时为 0），右边是更新后的值 |

### 销毁设备

```
panvk: dispatch split totals: dispatches=<n> split=<n> pieces=<n> cuts=<n> below_wave=<n> capped=<n> indirect=<n> secondary=<n> measured=<n> rates=<n> measure_skipped=<n> top_replaced=<n> unmeasured=<n>
```

| 字段 | 含义 |
|---|---|
| `dispatches` | 生效时录制的直接与间接派发次数 |
| `split` | 拆成多片或先切段的派发次数 |
| `pieces` | 累计录制的片数 |
| `cuts` | 切段次数 |
| `below_wave`、`capped`、`indirect`、`secondary` | 各原因的派发次数 |
| `measured` | 实测到耗时的派发次数 |
| `rates` | 学到的速率条数 |
| `measure_skipped` | 分不到 16 字节时间戳内存、因而没有实测的片与派发次数；派发仍然录制，这一次的速率学不到 |
| `unmeasured` | 没有实测值、估时也不到目标段长、因而单独成段的派发次数 |
| `top_replaced` | 按着色器累计的耗时表满、替换掉别的着色器的次数。这一项与 `measure_skipped` 都为 0 时下面的前 10 名完整，任一个不为 0 时前 10 名是下界 |

拆分不生效、或生效但一个派发都没录过时不写这一行：每个 Vulkan 程序退出都多一行没有必要。

### 按着色器的耗时前 10 名

```
panvk: dispatch split top: rank=<n> bin=<16 位十六进制> dispatches=<n> inv=<n> gpu_us=<n>
```

紧跟 `dispatch split totals` 之后，每个有实测记录的着色器二进制一行，最多 10 行，按 `gpu_us` 从大到小。字段按实现里的顺序（`panvk_dispatch_split.h` 的 `panvk_split_format_shader_top`）：

| 字段 | 含义 |
|---|---|
| `rank` | 名次，从 1 起，按 `gpu_us` 从大到小 |
| `bin` | 着色器二进制的 64 位散列，补齐 16 位十六进制；与 `dispatch rate learned` 行的 `bin` 是同一个值 |
| `dispatches` | 这个着色器的派发次数。一次拆成多片的派发只记一次 |
| `inv` | 调用数合计 = 每次的组数 × 每组线程数之和 |
| `gpu_us` | 实测的 GPU 时间合计（微秒） |

按着色器二进制分组，不再分推送常量。累计的表 256 项，表满时替换 GPU 时间合计最小的一项，替换次数记在 `dispatch split totals` 的 `top_replaced`；只在读回实测值时累计，时间戳频率为 0 的设备没有实测记录，因此一行也不写。

### 缓冲到 AFBC 图像的拷贝

`RK_VK_COPY_DIAG=1` 时，录制每个区域写一行：

```
panvk: copy diag: cmdbuf 000001F2A4C01000 buffer-to-AFBC region 3/15: image offset (29,32,0) extent 4x4x1 mip 0 layers 0+1 of 64x64x1; buffer offset 0 row length 0 image height 0; buffer [0x8000200000, 0x8000204000); plane0 [0x8000400000, 0x8000405000)
```

| 字段 | 含义 |
|---|---|
| `region <i>/<n>` | 这次调用的第 i 个区域（从 0 起）与区域总数 |
| `image offset`、`extent` | 区域在图像里的原点与大小，应用传入的原值 |
| `mip`、`layers <b>+<n>` | 目标的级号、起始层与层数 |
| `of <宽>x<高>x<深>` | 图像第 0 级的大小 |
| `buffer offset`、`row length`、`image height` | 应用传入的 `bufferOffset`、`bufferRowLength`、`bufferImageHeight`；后两个为 0 表示取区域的宽与高 |
| `buffer [起, 止)` | 源缓冲的 GPU 地址区间 |
| `plane<p> [起, 止)` | 目标图像第 p 个平面的 GPU 地址区间，含全部级与层 |

例中的地址是示意。写满 64 行时另写一行 `panvk: copy diag: 64 lines written, further copies are not logged`。用法见 [troubleshooting.md](troubleshooting.md) 的"缓冲到图像的拷贝之后设备丢失"。
