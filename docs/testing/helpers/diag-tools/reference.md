# 诊断工具的参考

- 文档号：`TST-HLP-DIAG`。

本文件列出 `gpudiag.ps1` 每个子命令打印什么、对应驱动里的哪个接口，以及 `fetch-logs.ps1` 的参数、取回内容与输出。

## 运行方式

`gpudiag.ps1` 在开发板上运行，参数是命令名，其后是命令参数。数字可写十进制或 `0x` 十六进制。

```
pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 <命令> [参数]
```

第一次发请求时自动选通道：

- 找到本驱动的 WDDM 渲染适配器：走 D3DKMT Escape。
- 找不到适配器、但 `\\.\rk3588gpu` 能打开：走 DeviceIoControl，即 KMDF 驱动包。
- 给了 `-AdapterLuid <LUID>`：只接受这个适配器，且不退回 IOCTL。

除 `help`、`selftest`、`log -Saved`、`log -Kernel` 外，每条命令先发 GET_STATE。GET_STATE 报 `Size` 不是 328 或 `AbiVersion` 不是 1 时，脚本报 ABI 不符并退出。

除 `log`、`help`、`selftest` 外，每条命令在结束时再读一次驱动日志，打印新增部分，行首为 `--- driver log (+N bytes)`。

## 输出与退出码

每条核对项打印 `键 值 [ok]`、`[FAIL expected …]`、`[FAIL want …]` 或 `[WARN …]`。`WARN` 不影响退出码。有硬性核对项不符时，末尾另输出一行 `CHECK FAILED: <键…>`。

| 退出码 | 含义 |
|---|---|
| 0 | 成功 |
| 1 | 操作失败（`Result.Status` 或信封 `status` 非 0）；WDDM 驱动下已退役的命令 |
| 2 | 请求失败、找不到适配器、用法错误、ABI 不符或自检不符 |
| 3 | 硬性核对项与期望值不符，或 `powercycle` 等待 F1 超时 |

同时命中多个时，退出码按 2、1、3、0 的优先级取一个。

日志文件是 `<LogDir>\gpudiag-<yyyyMMdd>.log`，`-LogDir` 缺省 `C:\rock5t\gpu\logs`。日志按写穿方式追加；整机停止响应后，从 Armbian 也能看到最后一个请求。除 `log`、`help`、`selftest` 外，命令结束时打印 `logged: <路径>`。

## 子命令

“驱动接口”一列给出 Escape 码。0x800～0x812、0xC80、0xCC0 在 KMDF 驱动包上走 IOCTL，码值相同。loopback、counters、escctx、disp、disp-reset、flipreject、powercycle 只对 WDDM 驱动有效，KMDF 包下退出码 2。

| 命令 | 打印什么 | 驱动接口 |
|---|---|---|
| `state` | 通道、驱动版本、HwState、开关位、MMIO、三路中断、池与页表、固件与 MCU、最后一次操作、日志总字节，以及视频节点与作业汇总（`video_jobs`：节点数、作业计数、拒绝计数、超时计数、最后状态位；`video_jobs_av1`：AV1 引擎的九项计数与最近一次 `swreg1` 读数；`video_jobs_enc`：编码核 0 的九项计数与最近一次 `0x02C` 读数；`video_rtpm`：运行时电源的开关、组件数与每个组件的 F 状态与计数；读 Escape `0xE08`，不读日志环） | [GET_STATE 0x800](../../../kmd/diagnostics/diag-escapes/reference.md#0x800%20GET_STATE)、[VIDEO_STATE 0xE08](../../../kmd/diagnostics/diag-escapes/reference.md#0xE08%20VIDEO_STATE) |
| `pmu` | 17 个 PMU1/CRU 寄存器的值，再解码 PD_GPU、总线空闲、GPLL、门控与软复位 | [READ_PHYS 0x811](../../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS) |
| `log` | 驱动日志。缺省从 `<LogDir>\.logpos` 记下的位置继续，`-All` 从最老的开始，`-Tail n` 只输出最后 n 行，`-Follow` 持续跟，`-Saved` 读注册表，`-Kernel` 读日志文件 | [GET_LOG 0x801](../../../kmd/diagnostics/diag-escapes/reference.md#0x801%20GET_LOG)；含义见[内核日志](../../../kmd/diagnostics/kernel-log/README.md) |
| `read <偏移> [数量]`、`regs` | MMIO 寄存器的值，偏移相对 MMIO 基址。`read` 按给定偏移与数量读；`regs` 读固定的一组常用寄存器 | [READ_REG 0x802](../../../kmd/diagnostics/diag-escapes/reference.md#0x802%20READ_REG%20与%200x803%20WRITE_REG) |
| `write <偏移> <值>` | 写前值、写入值与写后值。`-NoRead` 不回读 | [WRITE_REG 0x803](../../../kmd/diagnostics/diag-escapes/reference.md#0x802%20READ_REG%20与%200x803%20WRITE_REG) |
| `rphys <物理地址> [数量]`（别名 `peek`） | PMU1、CRU 与 VOP2 三个物理窗口的值（VOP2 窗口要显示上下文已启动） | [READ_PHYS 0x811](../../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS) |
| `vop2 [-raw]` | VOP2 主窗前 0x2000 字节的读数与解码：`OVL_CTRL`、`OVL_LAYER_SEL`、`OVL_PORT_SEL`、每口的槽区间与八个窗口的归属、开着的窗口（槽、总线、读通道号、源与目标尺寸、位置；Esmart 窗口的格式码是 YUV 时追加 `yuv`、`uv_swap`、`y2r`、`csc`、`uv`、`uvvir` 六项；开着的窗口在行尾有 `scl` 缩放字段，见下面的"vop2 的 win 行"）、同一总线上重复的读通道号（`chan DUP` 行）、非零混合器的四个值、ESMART 的窗口延迟（`SMART_DLY_NUM` 每字节一个）、`SYS_PD_CTRL` 与 `SYS_STATUS0` 的电源位；`-raw` 另输出每个寄存器的原值，包括 `CLUSTER_DLY_NUM` 两个寄存器。显示未启动时退出码 2 | [READ_PHYS 0x811](../../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS) |
| `wire [-Port 0\|1]` | 两个 HDMI 控制器的 14 个信息帧寄存器（`PKTSCHED_PKT_EN`、AVI 五个字、DRM 八个字）与对应 VP 的 `DSP_CTRL` 的读数与解码，每块一行；`-Port` 缺省两个口都打。某一块读不到时该行写 `unreadable`，不影响其它块；有读不到的块时退出码 2。见下面的"wire 的用法与读数" | [READ_PHYS 0x811](../../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS) |
| `wphys <物理地址> <值>`（别名 `poke`） | 写前值、写入值与写后值。`-NoRead` 不回读 | [WRITE_PHYS 0x812](../../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS) |
| `disp-reset` | 做一次显示引擎复位，打印结论码名、执行到哪一步、各步用时、复位前后两个口与目标 2 的出图掩码、五项寄存器读回与哪些项变了。要 `Parameters\PowerCycleTest` 为 1。桌面黑约 1～3 s 再回来。第一行是结论 `disp-reset: OK` 或 `disp-reset: FAILED`（`Result.Status` 为 0 时 OK，否则 FAILED、退出码 1）；`status` 行按 NTSTATUS 名与十六进制打印（例如 `STATUS_UNSUCCESSFUL (0xC0000001)`）；结论码为 `0xFFFFFFFF`（`RKGPU_ESC_DISP_RESET_CODE_NONE`）时打印 `NONE (the escape switch refused)`；表外的结论码与步骤码按十进制原值打印 | [DISP_RESET 0xE0D](../../../kmd/diagnostics/diag-escapes/reference.md#0xE0D%20DISP_RESET)；步骤与字段见[显示引擎复位的参考](../../../display/topology/display-reset/reference.md) |
| `power on\|off` | 上电或下电的结果、ACPI 方法的返回、PD_GPU 与总线状态。只对 KMDF 驱动有效 | [POWER_ON 0x804、POWER_OFF 0x805](../../../kmd/diagnostics/diag-escapes/reference.md#码表) |
| `reset [soft\|hard]` | 等待方式、GPU_RAWSTAT、GPU_STATUS、耗时。只对 KMDF 驱动有效 | [RESET 0x806](../../../kmd/diagnostics/diag-escapes/reference.md#码表) |
| `l2 on\|off` | L2 的 present/ready 与状态转换。只对 KMDF 驱动有效 | [L2_POWER 0x807](../../../kmd/diagnostics/diag-escapes/reference.md#码表) |
| `irqtest [job\|mmu\|gpu\|all]` | 每路的触发、被测位是否清掉与延迟；WDDM 下另报该路 `isr_claimed` 增量与适配器级 `not_ours` | [IRQ_TEST 0x808](../../../kmd/diagnostics/diag-escapes/reference.md#0x808%20IRQ_TEST)；WDDM 下前后读 [0xE01](../../../kmd/diagnostics/diag-escapes/reference.md#0xE01%20DIAG_COUNTERS) |
| `fw load\|start\|stop\|unload` | 加载时打印镜像哈希与段表；启动时打印 MCU 状态、版本、组数与特性。只对 KMDF 驱动有效 | [FW_LOAD～FW_UNLOAD 0x809～0x80C](../../../kmd/diagnostics/diag-escapes/reference.md#码表) |
| `ping [-Count n]` | 每次的请求、应答与耗时，末尾输出最小、平均与最大值 | [PING 0x80D](../../../kmd/diagnostics/diag-escapes/reference.md#0x80D%20PING) |
| `as0 [va]` | 地址空间的页表根、属性、故障状态；给了 va 时打印四级 PTE 与走查结果 | [AS_DUMP 0x80E](../../../kmd/diagnostics/diag-escapes/reference.md#0x80E%20AS_DUMP) |
| `mcu <va> [长度]` | MCU 地址处的内容，按 32 位字与 ASCII 打印 | [MCU_READ 0x80F](../../../kmd/diagnostics/diag-escapes/reference.md#0x80F%20MCU_READ) |
| `acpi <NAME> [参数…]` | 方法的返回类型、值的个数与各值 | [ACPI_EVAL 0x810](../../../kmd/diagnostics/diag-escapes/reference.md#0x810%20ACPI_EVAL) |
| `engine info` | 硬件与引擎状态、槽位、对象数、显存字节、提交与完成数、复位计数、超时值 | [DEVICE_INFO 0xC80](../../../kmd/uapi/render-escapes/reference.md#0xC80%20DEVICE_INFO) |
| `engine start\|stop\|reset\|fault <1..6>` | 操作结果、耗时、引擎状态与硬件状态；复位未做完时输出 `PENDING` | [ENGINE_CTL 0xCC0](../../../kmd/uapi/render-escapes/reference.md#0xCC0%20ENGINE_CTL) |
| `bringup [固件路径]` | 按当前 HwState 依次补做上电、复位、L2、固件加载、固件启动与引擎启动；已就绪时打印无需操作 | 依次调用上表的上电、复位、L2、固件与引擎命令 |
| `loopback <n> [n…]` | 每档载荷的字节比对结果、信封总长与耗时。只对 WDDM 驱动有效；KMDF 包下退出码 2 | [LOOPBACK 0xE00](../../../kmd/diagnostics/diag-escapes/reference.md#0xE00%20LOOPBACK) |
| `counters` | 计数块表头、Escape 上下文、三路 ISR、DPC、按段 Escape、QAI 与 DDI 计数、分页与分配计数。只对 WDDM 驱动有效；KMDF 包下退出码 2 | [DIAG_COUNTERS 0xE01](../../../kmd/diagnostics/diag-escapes/reference.md#0xE01%20DIAG_COUNTERS)；含义见[诊断计数](../../../kmd/diagnostics/counters-fault-injection/README.md) |
| `escctx` | Escape 调用者的进程号、线程号、IRQL 与形态位。只对 WDDM 驱动有效；KMDF 包下退出码 2 | [DIAG_COUNTERS 0xE01](../../../kmd/diagnostics/diag-escapes/reference.md#0xE01%20DIAG_COUNTERS) 的尾部字段 |
| `disp` | 显示段的基址、大小与放置字节数，传输、填充与越界计数，模式，Present 计数；随后三行 `mpo`：两个平面的翻页与拒绝计数、最近一次拒绝的平面与原因、每口一个平面项（叠加窗口、开关、现场读的窗口地址与已确认的扫描地址）；再一行 `desk`：每口的桌面窗口记录、第一个口换窗的次数与最近一次结果；再两行 `mpo check`/`mpo caps`；再三行 `wire`：开关 `SetTimings`/`FirstPortModeset` 与每口的线路编码、位深、色彩空间、内容类型；最后是多平面翻页计数一行与 Gamma 状态的 `color` 一行。只对 WDDM 驱动有效；KMDF 包下退出码 2 | [DISP_STATE 0xE03](../../../kmd/diagnostics/diag-escapes/reference.md#0xE03%20DISP_STATE) |
| `link` | 一行块头（`size`/`version`/`gpu_display`/`port_mask`），随后两口各一行 HDMI 2.0 链路状态：是否出图、像素时钟/字符率/码率、时钟比档、`ln_top804`、扰码状态与 `SCRAMB_CONFIG0` 最后写值、`clk_src109`、`scdc_present` 与 `0x01`/`0x20`/`0x21`/`0x40` 的最后读数与年龄、`writes`/`fails`/`restores`/`last_why`、链路上限与来源、生效模式、VP 读回的总尺寸与有效区、`int_raw` 的欠载位、现场读的三条通道错误计数。只对 WDDM 驱动有效；KMDF 包下退出码 2 | [DISP_LINK 0xE04](../../../kmd/diagnostics/diag-escapes/reference.md#0xE04%20DISP_LINK)；每格含义见 [HDMI 2.0 高码率 › reference.md](../../../display/hdmi/hdmi20-tmds/reference.md) |
| `hdcp [-Port 0\|1]` | 一行显示器 HDCP 接收端能力的读数：`result` 结果码、是否支持 HDCP 1.x 与 2.2、Bksv 里 1 的个数（原值不出驱动）、中继器、Bcaps 与 HDCP2Version 原值、NACK 与超时次数、耗时。缺省只读端口 1，`-Port 0` 才读第一个口。只对 WDDM 驱动有效；KMDF 包下退出码 2 | [DISP_HDCP 0xE05](../../../kmd/diagnostics/diag-escapes/reference.md#0xE05%20DISP_HDCP)；读什么、怎么判见[接收端 HDCP 能力探测 › reference.md](../../../display/protected/hdcp-sink-probe/reference.md) |
| `flipreject <值>` | 运行中设定拒绝注入开关 `FlipRejectOnce` 并打印驱动存下的值：0 = 关掉注入；1（或其它不是 2、3 的非 0 值）下一笔翻转在入口按"段号不是 2"拒绝一次；2 下一笔每帧翻页在写点之前按"写点拒绝"一次；3 下一笔慢路径翻页在写点写入并读回之后按超时一次。只注入一次，命中之后要再注入必须重新设定。下一笔翻页立即按新值，不重启 GPU 设备。只对 WDDM 驱动有效；KMDF 包下退出码 2 | [DISP_FLIP_REJECT 0xE0F](../../../kmd/diagnostics/diag-escapes/reference.md#0xE0F%20DISP_FLIP_REJECT) |
| `powercycle [off_ms] [wait_ms]` | 运行一次温电源循环并打印结果、耗时、保留组数和组件 0 状态。模式 2 先等 F1。需要管理员和 `Parameters\PowerCycleTest` = 1 | `POWER_CYCLE 0x813`、`VIDEO_STATE 0xE08` |
| `selftest [-Header <头文件>] [-EmitC <C 文件>]` | 结构布局、常量与码表；`-Header` 再逐项对照头文件；`-EmitC` 写一个全是 `C_ASSERT` 的 C 文件 | 不访问设备 |
| `help` | 脚本开头的说明 | 不访问设备 |

`selftest` 与 `help` 不访问设备，也不写 gpudiag 日志。

`gpudiag.ps1` 的结构布局分两张表，按结构在头文件里的名字归表：

- 第 0 段诊断码（0x800～0x814）的入参与出参：`driver/rk3588gpu_ioctl.h` 给它们起了 `RK3588GPU_*` 别名。`selftest -Header` 按别名逐个找到结构，再跟到 `driver/rk3588gpu_wddm.h` 的定义核对字段；表里有、头文件里没有别名的结构报 `FAIL struct RK3588GPU_<名字> found in the header`。
- 只属于第 2 段（WDDM）的结构，例如 0xE03 `DISP_STATE`、0xE0D `DISP_RESET` 的出参：`rk3588gpu_ioctl.h` 不给它们起别名。这些结构按共享头的类型名（例如 `rkgpu_esc_disp_reset_out`）核对：大小与几个关键偏移在脚本启动时核对，逐字段的偏移与宽度由 `selftest -EmitC` 生成的 `C_ASSERT` 在编译期核对。

新加 Escape 码的结构时，按上面的归属放进对应的表；码表的入参与出参大小同时登记，脚本启动时核对码表的大小与按布局计算的大小一致。

## powercycle 的用法与读数

`gpudiag.ps1 powercycle [off_ms] [wait_ms]` 要在提升权限的管理员会话中运行。将 `Parameters\PowerCycleTest` 设为 1 并重启 GPU 设备。命令只发温模式（`Mode` = 0），不提交作业。断电停留 `off_ms` 缺省 100 ms，范围 0～500 ms。等待 `wait_ms` 缺省 600 ms，范围 0～60000 ms。参数不合法时在发出请求前报错。

1. 先从 `GET_STATE` 取 `GpuRtpmMode`。模式 0 没有 F1，模式 1 在本板未测到系统下发 F1，两种模式均打印 `not waiting for F1` 并直接发 `0x813`。
2. 模式 2 读 `VIDEO_STATE`（版本 7 起）的运行时电源段，按组件 0 的 `FState` 判断。版本过低或电源段不完整时打印原因，退出 2。
3. 起始读数为 F1 时，打印 `component 0 F1 after 0 ms` 并立即发送。否则每 50 ms 查询一次，到等待上限时仍未读到 F1，打印最后的 F 状态和 `to_f1`、`to_f0`、`arrived`，退出 3，未发送 `0x813`。`wait_ms` 为 0 时只读一次。600 ms 取空闲计时 200 ms 与开发板实测最长温断电 64.1 ms 之和的两倍（528.2 ms），向上取整到 100 ms。见[运行时电源测试](../../../kmd/power/runtime-pm/testing.md)。

命令打印起始模式。模式 2 另打印起始 F 状态、等待上限与发送 `0x813` 前的等待耗时。发送后各行含义如下。

| 行 | 含义 |
|---|---|
| `powercycle: OK` / `FAILED` | `Result.Status` 为 0 时退出 0，非 0 时退出 1 |
| `status`、`step` | NTSTATUS 名称和十六进制值、循环进行到哪一步（完成、拒绝、断电失败或重启失败）和总耗时 |
| `suspend`、`off`、`resume` | 挂起、断电停留和重启的耗时（µs），挂起和重启另带各自的状态码和步骤 |
| `groups`、`hw_state` | 挂起保留和终止的组数、断电与重启后的硬件状态 |
| `note` | 拒绝（`Result.Step` = 1）时提示查看驱动日志 `escape POWER_CYCLE refused` |
| `component0` | 发送后重读的 F 状态和三个计数。读数缺失时打印原因，保留循环的退出码 |

请求失败或循环出参少于 80 字节时退出 2。命令末尾打印驱动日志增量。桌面提交可能在读到 F1 与 Escape 到达驱动之间唤醒组件 0，实际经过哪一支以 `gpu rtpm: escape POWER_CYCLE: component 0 ...` 入口行为准。见[入口行的判读](../../../kmd/power/runtime-pm/testing.md)。

## state 的 video_jobs

`state` 在硬件状态之后另打一行 `video_jobs`，之后是 `video_jobs_av1`、`video_jobs_enc` 与 `video_jobs_inflight` 三行（驱动回的版本没有那一段时写 `not reported`）。数据是 Escape `0xE08 VIDEO_STATE`（公开级、只读；版本 1 为 64 字节、版本 2 为 104 字节、版本 3 为 144 字节、版本 4 为 168 字节、版本 5 为 264 字节、版本 6 为 392 字节、版本 7 为 1048 字节、版本 8 为 1240 字节、版本 9 为 1352 字节、版本 10 为 1400 字节），不读日志环，不读写任何视频寄存器。视频关闭时也可以读。

版本 7 的出参另有运行时电源的段：先打一行 `video_rtpm` 的头（开关、组件数、电源管理状态、空闲时长），开关非 0 时每个组件再一行（组件序、节点序、F 状态与八项计数）；旧驱动的版本 1～6 写一行 `video_rtpm not reported (version <版本>)`。版本 6 及以后的出参在节点段不全为 0（版本 9 的 RGA3 节点段在 `Rg1Node` 非 0）时另打一行 `video_mcore`，把各两引擎节点的四项计数并成一行。段与行文的含义见 [VIDEO_STATE 0xE08](../../../kmd/diagnostics/diag-escapes/reference.md#0xE08%20VIDEO_STATE) 与 [运行时电源的参考](../../../video/platform/runtime-power/reference.md) 的诊断出参一节。

成功时的文字与原先从日志解出的那一行相同：

```
video_jobs        nodes 2, submit 40, ok 38, start 38, done 37, fail 1, timeout 1, reject 2, nostart 0, queued 0, preempt 1, last 0x00000016 (bit1 irq-raw, bit2 ready, bit4 error)
video_jobs_av1    submit 12, ok 12, start 12, done 12, fail 0, timeout 0, reset 0, reject 0, fault 0, last 0x00001000
video_jobs_enc    submit 30, ok 30, start 30, done 29, fail 1, timeout 0, reset 1, reject 2, fault 0, last 0x00000001
video_jobs_inflight vdec0 node 1 max 2, av1 no node, enc node 2 max 1
video_rtpm        mode 1 comps 2 pm 2 idle_ms 0
video_rtpm        comp 0 node 0 F0 to_f1 0 to_f0 0 refused 0 arrived 0 fail 0 down_us 0 up_us 0 max_up_us 0
video_rtpm        comp 1 node 1 F0 to_f1 2 to_f0 1 refused 1 arrived 3 fail 0 down_us 80157 up_us 98713 max_up_us 98713
```

- `nodes` 是报告给系统的节点数，与 `DRIVERCAPS`、`PHYSICALADAPTERCAPS` 同一个来源。设备重启之后任何时刻都是这一份，不依赖日志里的 `vdec: nodes` 还在不在。
- 后面的计数从驱动加载起累计。`last` 是最近一次判过的 `0x380`。bit2～bit9 的名字与 `driver/video_hw.c` 的 `Vdec0Name` 相同；bit0 是 `irq`，bit1 是 `irq-raw`。读数为 0 时写 `no bit set`；置起的位都在 bit10 及以上时写 `no named bit`。
- `video_jobs_av1` 的九个数依次是 `Av1Submit`、`Av1Ok`、`Av1Start`、`Av1Done`、`Av1Fail`、`Av1Timeout`、`Av1Reset`、`Av1Reject`、`Av1Fault`，最后是 `Av1Last` 的原值（`swreg1` 的位含义见[中断分派的设计](../../../video/platform/interrupts/design.md)的 AV1 一节）。
- `video_jobs_enc` 的九个数依次是 `EncSubmit`、`EncOk`、`EncStart`、`EncDone`、`EncFail`、`EncTimeout`、`EncReset`、`EncReject`、`EncFault`，最后是 `EncLast` 的原值（编码核的 `0x02C`，位含义见[中断分派的设计](../../../video/platform/interrupts/design.md)的编码核一节）。编码的上电链在本次加载期间一次也没有完成时，驱动把这一段全写 0，这一行整体是 0。字段的偏移见 [VIDEO_STATE 0xE08](../../../kmd/diagnostics/diag-escapes/reference.md#0xE08%20VIDEO_STATE)。
- `video_jobs_inflight` 按 vdec0、AV1、编码核 0 的次序写"名字 node <节点序> max <最大值>"：节点序是该引擎报告完成的节点，最大值是它"已受理而未完成"的作业数在这次启动设备之后出现过的最大值（启动设备时清零）。节点序为 0（这次没有为该引擎报节点）时写 `no node`。VDPU121、rkjpegd 与 VEPU121 的四个核（版本 8 追加，段号按核号）各自的段非全 0 时，同一行在末尾按 vdpu121、rkjpegd、vepu121-0 ～ vepu121-3 的次序各加一项（写法相同）；四个核只加 `Jpe<n>Node` 非 0 的那些，计数全 0 也加，`Jpe<n>Node` 为 0（这一核没有上电）时不加。RGA3 的两个核（版本 9 追加，段号按核号）同样处理：`Rg<n>Node` 非 0 的核在 vepu121-3 之后按核号各加 rga3-0、rga3-1 一项，计数全 0 也加，`Rg<n>Node` 为 0 时不加。IEP2（版本 10 追加，单核、没有第二引擎）在 `IepNode` 非 0 时同一行在 rga3-1 之后加 iep2 一项（写法相同），计数全 0 也加，`IepNode` 为 0 时不加。
- `video_mcore` 一行把各两引擎节点的四项两核调度计数并成一行（`dec node <节点序>: node_inflight_max …, pair_start …, order_held … (max …)` 的格式，`node` 后的数取主引擎在在途作业段的节点序）：版本 6 的节点 1 段与编码节点段在各段四项不全为 0 时按这次序各加一段；版本 9 的 RGA3 节点段在 `Rg1Node` 非 0（核 1 在节点的引擎集合里）时写 rga3 node 一段（`node` 后取 `Rg0Node`），四项全 0 也加。没有非 0 段时不打这一行。
- 旧驱动只回版本 1 的 64 字节出参时：`video_jobs` 仍然打印，`video_jobs_av1` 与 `video_jobs_enc` 各写 `not reported` 与原因（版本 1 的出参没有这两段），`state` 的退出码不因此改变。版本 2 的 104 字节出参同样：`video_jobs` 与 `video_jobs_av1` 仍然打印，`video_jobs_enc` 写 `not reported`。版本 3 的 144 字节出参：前三行仍然打印，`video_jobs_inflight` 写 `not reported`。版本 1～6 的出参都没有运行时电源段，各写一行 `video_rtpm not reported (version <版本>)`；版本 7 的 1048 字节出参打齐到 `video_rtpm` 为止，没有 vepu121-<n> 各项；版本 8 的 1240 字节出参打齐到 vepu121-<n> 各项为止，没有 rga3-<n> 两项、`video_mcore` 的 rga3 node 一段与 iep2 一项；版本 9 的 1352 字节出参打齐到 rga3-<n> 各项为止，没有 iep2 一项。驱动报的版本号与它实际回的长度对不上时（例如版本 3 只写了 104 字节、版本 4 只写了 144 字节）也只写 `not reported` 与原因（版本、实际字节数与该段结束的偏移），不按补零的缓冲打出全零的行。
- 旧驱动不认识 `0xE08`（`D3DKMTEscape` 返回 `0xC0000010`）时只打一行 `not reported: the driver does not know Escape 0xE08 VIDEO_STATE`，`state` 的退出码不因此改变。
- 驱动仍写 `vdec: nodes` 与 `vdec: jobs:` 两行日志，留给事后查日志。`state` 不再解析它们。

## link 的用法与读数

```
pwsh -NoProfile -File tools\gpudiag.ps1 link
```

- 只对 WDDM 驱动有效：transport 不是 escape 时输出一行 `ERROR: link: needs the WDDM driver (...)`、退出码 2，不发请求。
- 权限是管理级 + Level 2（与 `dispresume` 那条码同一套），要求带 `hDevice`、设备由 elevated 管理员进程创建、置 `Flags.HardwareAccess`。
- 打印形状：一行块头，然后端口 0、端口 1 各一行，字段名固定、英文。每一格读的是什么、什么时候是缓存值、什么时候是本次现场读，见 [HDMI 2.0 高码率 › reference.md](../../../display/hdmi/hdmi20-tmds/reference.md)；出参的偏移与失败返回见 [诊断类 Escape › reference.md](../../../kmd/diagnostics/diag-escapes/reference.md#0xE04%20DISP_LINK)。
- 出参短于 272 字节，或块头的 `size`/`version` 与脚本登记的布局不符时，只输出一行 `ERROR: link: ...` 并置退出码 2，不打印任何一口的半截。
- 一次 `link` 最多发一笔 DDC 事务：现场读端口 1 显示器的 SCDC `0x50`～`0x55`（三条通道的字符错误计数）。这笔只在“端口 1 在出图 + 真实 HPD 高 + 这台显示器声明 SCDC”三格齐时发，用的是驱动现有的 DDC 预算（整笔 2 000 ms 封顶），因此故障总线上这一次 `link` 自己那一笔最坏多等约 2 s，加上排在守护与点亮那两把锁后面的时间，观察到的耗时上界是十秒量级；读不到时 `err_lanes` 报上一次成功那一份，`err_age_ms` 说它是多久之前读的。

样例（电脑上的模拟数据：按 `driver\rk3588gpu_wddm.h` 的 `rkgpu_disp_link` 逐字段偏移造一份 272 字节出参，输入 `gpudiag.ps1` 里 `link` 用的那两个打印函数得到的输出；不是开发板读数）：

```
link: OK  size 272 version 1, gpu_display 1, port_mask 0x03 (port0 port1)
  port0: lit on, pixel_khz 148500, char_khz 148500, tmds_khz 1485000, lane 1/10, ln_top804 0x07, scrambler off, scramb_last none, clk_src109 n/a, scdc_present no, sink_ver 0, scdc20 unread, scdc21 0x00, scdc40 0x00, reg_age_ms unread, writes 0, fails 0, restores 0, last_why none, link_max_khz 340000, link_why 0, mode 1920x1080, vp_total 2200x1125, vp_active 1920x1080, int_raw 0x00000000 post_buf_empty clear, err_lanes n/a
  port1: lit on, pixel_khz 594000, char_khz 594000, tmds_khz 5940000, lane 1/40, ln_top804 0x00, scrambler on, scramb_last 1, clk_src109 2, scdc_present yes, sink_ver 1, scdc20 0x03, scdc21 0x01, scdc40 0x0f, reg_age_ms 1200, writes 3, fails 0, restores 1, last_why none, link_max_khz 600000, link_why 2, mode 3840x2160, vp_total 4400x2250, vp_active 3840x2160, int_raw 0x00000010 post_buf_empty set, err_lanes 0x12/0x0/0x7ff, err_age_ms 0
```

同一份出参把最后四格改成 `0xFFFFFFFF`（一次都没读成的形态）时，端口 1 那一行的尾部变成 `err_lanes unread/unread/unread, err_age_ms unread`；端口 0 那一行始终是 `err_lanes n/a`（出参里没有端口 0 的这四格）。端口 0 的 `scramb_last none`、`scdc20 unread`、`reg_age_ms unread` 就是驱动里这个口从没被守护过时的形状。

离线回归用这份模拟出参逐字段核对 `link` 的每一格，并核对出参长度不对、版本不对时返回错误码而不输出半截。

## hdcp 的用法与读数

```
pwsh -NoProfile -File tools\gpudiag.ps1 hdcp            # 读第二个口（缺省）
pwsh -NoProfile -File tools\gpudiag.ps1 hdcp -Port 0    # 读第一个口（接远程通道 Linkr 的那个，只在明确给出时读）
```

- 只对 WDDM 驱动有效：transport 不是 escape 时输出一行 `ERROR: hdcp: needs the WDDM driver (...)`、退出码 2，不发请求。
- 权限是管理级 + Level 2（与 `link`、`dispresume` 同一套），要求带 `hDevice`、设备由 elevated 管理员进程创建、置 `Flags.HardwareAccess`。
- `-Port` 不是 0 或 1 时是本地用法错（退出码 2），不发请求。
- 驱动写回的出参短于 64 字节时只输出一行 `ERROR: hdcp: the driver wrote <N> bytes ...` 并置退出码 2，不打印半截。
- 每次读在内核日志写一行 `disp.ddc: port <n> hdcp probe: result ...`；工具读不到 HDCP 端口不是工具的错误，结果码说原因（`no-hdcp-port`、`port-refused`、`not-ready` 等），命令本身退出码 0。结果码的取值与 Bksv 只出 1 的个数的原因见[接收端 HDCP 能力探测 › reference.md](../../../display/protected/hdcp-sink-probe/reference.md)。

样例（模拟数据：按 `driver\rk3588gpu_wddm.h` 的 `rkgpu_disp_hdcp` 逐字段偏移造的一份 64 字节出参，输入 `gpudiag.ps1` 里 `hdcp` 用的打印函数得到的输出；不是开发板读数，板上读数见[接收端 HDCP 能力探测 › testing.md](../../../display/protected/hdcp-sink-probe/testing.md) 的验证记录）：

```
hdcp port=1 result=ok hdcp14=yes ksv-ones=20 repeater=no bcaps=0x80 hdcp22=yes hdcp2ver=0x04 nacks=0 timeouts=0 ms=3
```

离线回归用这份模拟出参逐字段核对 `hdcp` 每一格，另核对八个结果码逐个按名打印、`hdcp22` 三档、`-Port 2` 本地拒、出参长度不对时返回错误码而不输出半截。

## disp 的 mpo 行

`disp` 除了前面那些字段，还在末尾输出三行 `mpo`，只取 0xE03 出参末尾追加的第一块 `RKG_DISP_MPO_STATE`（每口的池、两个平面的翻页与拒绝计数、最近一次拒绝的平面与原因）。字段的偏移与含义见 [诊断类 Escape › reference.md](../../../kmd/diagnostics/diag-escapes/reference.md#0xE03%20DISP_STATE) 的“0xE03 末尾追加的七块”一节。

```
  mpo: size 240 version 1, switch 1, caps 1, flips 13, rejects 1 (source 0 0, source 1 1); last reject source 1 plane 1 layer 1 port 1, reason 9 (the overlay window write table rejected the plane), field 4, value 2160
  mpo port0: source 0, 1 plane(s), overlay none (enabled 0), win_en 0, desktop ESMART2, window pa 0x0000000000000000, scanned pa 0x0000000000000000 (present id 0x0000000000000000)
  mpo port1: source 1, 2 plane(s), overlay ESMART1 (enabled 1), win_en 1, desktop ESMART0, window pa 0x00000000d6c20000, scanned pa 0x00000000d6c20000 (present id 0x0000000000000003)
```

样例（电脑上的模拟数据：按 `driver\dispout_diagout.h` 的 `RKG_DISP_MPO_STATE` 逐字段偏移造一份 440 字节出参，输入 `gpudiag.ps1` 里 `Get-DispMpoText` 得到的输出；不是开发板读数）。每口的数字取开发板实测的两个口的池与编号流：`Mpo` = 1、`HwCursor` 缺省开时第一个口一个平面、第二个口两个平面，地址与编号取第三笔。

- `overlay ... (enabled ...)` 里的 `enabled` 是本驱动启用过这个窗口（撤回后返回 0）；`win_en` 是这次现读的 `WIN_EN`，两者不同就是“启用了但未有平面开它”。
- `window pa` 是现读窗口的 `REGION0_YRGB_MST`，窗口关着时留着关之前的地址；`scanned pa` 是驱动记下的已确认扫出的那一份。两个不一样说明翻页写了、中断未确认。
- 出参短于 440 字节时（驱动没写这一块），不输出这三行，改为输出一行 `mpo  not reported: the driver wrote <N> bytes, the tail block needs 440 ...`。

## disp 的 desk 行

`mpo` 三行之后还有一行 `desk`，取 0xE03 出参里紧接 `RKG_DISP_MPO_STATE` 的那一块（`driver\dispout_diagout.h` 的 `RKG_DISP_DESK_STATE`，96 字节）：开关 `DeskCluster` 的原值、每口“当前桌面窗口”的记录与换算的 MST 偏移、第一个口换窗的尝试与成功次数（分“→cluster2”与“→esmart2”两个方向）、最近一次的方向与结果。

```
  desk: size 96 version 1, DeskCluster 3; port0 desktop CLUSTER2 (mst 0x1410), port1 desktop ESMART0 (mst 0x1814); ->cluster2 tries 1 ok 1, ->esmart2 tries 1 ok 0; last ->esmart2: cfg_done did not self clear
```

样例是电脑上的模拟数据：按 `RKG_DISP_DESK_STATE` 的偏移造一份 536 字节出参输入 `Get-DispDeskText` 得到的输出（不是开发板读数）。没换过时末尾是 `no switch yet`；结果码的原文是驱动里 `RkgDispCalcDeskSwName` 那份英文名，例如 `the snapshot has no cluster or mixer items`（快照缺项，bit0 不生效）或 `readback mismatch, written back from the snapshot`（读回不符当场写回）。出参短于 536 字节时（驱动没写这一块）不输出这一行，改为输出一行 `desk  not reported: the driver wrote <N> bytes, the tail block needs 536 ...`。

## disp 的 mpo check 与 mpo caps 行

`desk` 之后还有两行，取 0xE03 出参里紧接 `RKG_DISP_DESK_STATE` 的那一块（`driver\dispout_diagout.h` 的 `RKG_DISP_MPO_DDI_STATE`，104 字节，出参共 640 字节）：多平面核对与能力查询两个 DDI 的计数。

- `mpo check`：每源核对的调用、放行、拒绝次数，以及平面数为 0（`plane off`）与没有合法源（`no source`）的调用次数。一次调用跨源时两个源各记一次，结论按整次调用记，因此每源 calls 等于 pass 加 reject。
- `mpo caps`：每源能力查询的调用次数与最近一次报的六个字段，两个倍率先按 float 保留三位小数，括号里是原位型；最后是源号越界的查询次数（`bad source`）。

```
  mpo check: size 104 version 1; source 0 calls 12 pass 11 reject 1, source 1 calls 7 pass 7 reject 0; plane off 3, no source 0
  mpo caps: source 0 calls 9, last MaxPlanes 3 MaxRGBPlanes 3 MaxYUVPlanes 0 OverlayCaps 0x00000054 MaxStretchFactor 8.000 (0x41000000) MaxShrinkFactor 1.000 (0x3f800000); source 1 calls 5, last MaxPlanes 3 MaxRGBPlanes 3 MaxYUVPlanes 0 OverlayCaps 0x00000054 MaxStretchFactor 8.000 (0x41000000) MaxShrinkFactor 1.000 (0x3f800000); bad source 0
```

样例是电脑上的模拟数据：按 `RKG_DISP_MPO_DDI_STATE` 的偏移造一份 640 字节出参输入 `Get-DispMpoDdiText` 得到的输出（不是开发板读数）；能力取开发板实测的两源读数 3 个平面、RGB 3、能力位 `0x54`。计数的归属、偏移表与内核日志里对应的两种行见[能力与配置核对 › design.md](../../../display/mpo/caps-check/design.md#DSP-MPO-CHECK-DDI%20两个%20DDI%20的计数与日志)。出参短于 640 字节时（驱动没写这一块）不输出这两行，改为输出一行 `mpo ddi  not reported: the driver wrote <N> bytes, the tail block needs 640 ...`。

- 上板时在探针前后各运行一次 `gpudiag disp`，比两次的 calls：能力查询的 calls 没涨，是系统在查询驱动之前就停了；核对的 calls 没涨，是 dwm 没对探针的交换链提叠加平面。

## disp 的 wire 行

`mpo check` 与 `mpo caps` 之后还有三行，取 0xE03 出参末尾追加的 `RKG_DISP_WIRE_STATE`（`driver\dispout_state.h`，64 字节，出参共 952 字节）：开关 `SetTimings` 与 `FirstPortModeset` 的生效取值（0 或 1；`SetTimings` 是驱动加载时定下的值，注册表没写时为 1），加每口一份“本驱动最后写成的线路编码、位深、输出色彩空间与内容类型”。

```
  wire: size 64 version 1, SetTimings 1, FirstPortModeset 1
  wire port0: rgb 8-bit, cs 0 (g22_p709), content not set, no it content (itc 0, cn byte 0x00)
  wire port1: yuv444 10-bit, cs 12 (g2084_p2020), content cinema (itc 1 cn 2, cn byte 0x20)
```

- 编码与位深是本驱动真的写进控制器配置的那一份（只有换模式、线路编码切换或 AVI 重写成功才更新）；这一口没有写过时打 `not written by the driver`。
- 色彩空间取目标记录（`DxgkDdiSetTimingsFromVidPn` 收下的 `OutputWireColorSpace`），名称按取值打：0 = `g22_p709`、12 = `g2084_p2020`，其它值打 `(unknown)`。开关 `SetTimings` = 0 或目标记录无效时驱动写 `0xFFFFFFFF`，打 `not set (SetTimings 0 or no accepted path)`：目标记录里的 0 与 `g22_p709` 同值，不能按 0 打。
- 内容类型取 [内容类型入口](../../../display/topology/set-timings/reference.md#内容类型入口) 记下的请求；`itc` 与 `cn byte` 是最后一次真正写进 AVI 的两处取值（ITC 在数据字节 3 的 bit7，CN 字节在数据字节 5 的 `[5:4]`，四档 `0x00`/`0x10`/`0x20`/`0x30`）。没有请求时打 `not set`；`itc 0` 加 `no it content` 表示这一帧还没有写成过内容类型。请求与已写成的值不一致时补一句 `requested <类型> not written yet`，驱动的下一次写 AVI 会重试。
- 样例是电脑上的模拟数据：按 `RKG_DISP_WIRE_STATE` 的偏移造一份 952 字节出参输入 `Get-DispWireText` 得到的输出（不是开发板读数）。出参短于 952 字节时（驱动没写这一块）不输出这三行，改为输出一行 `wire  not reported: the driver wrote <N> bytes, the tail block needs 952 ...`。
- 离线回归按 200、440、888、952、1096、1120、1276 七种出参长度核对：888 字节时只打 `wire not reported` 并写出所需字节数，952 字节时逐项核对上面三行；200 与 1120 字节时核对没有 `dp` 行。

## disp 的 present、mpo 计数、color、vop2 irq 与 dp 行

`gpudiag disp` 的出参要 1276 字节。`wire` 之后的五块依次是 Present 计数（出参偏移 952）、两版多平面翻页的计数（1000）、Gamma 查找表状态（1032）、VOP2 系统中断（1096）与目标 2（DP）的状态（1120），结构是 `driver\dispout_diagout.h` 的 `RKG_DISP_PRESENT_STATE`、`RKG_DISP_MPO_COUNT_STATE`、`RKG_DISP_GAMMA_DIAG`、`RKG_DISP_IRQ_STATE` 与 `RKG_DISP_DP_STATE`。`present` 一行打在 `scan` 行之后，`mpo` 计数一行、`color` 一行、`vop2 irq` 一行与 `dp` 三行打在 `wire` 之后：

```
  present           calls 225 (flip 225, blt 0, fill 0, other 0), reject 0
  mpo               v1 count 0 / off 0 / reject 0; v3 count 225 / off 0 / reject 0
  vop2 irq          bus errors since the device started: sys0 0 (last status none), sys1 3 (last status 0x00000002)
  dp: size 156 version 1, valid 1, switch 1, mapped 1, bound 1 (binds 2); connector available 1, configured 1, pin C, lanes 4, hpd 1 (seq 5, irq 0), phy failed 0
  dp link: powered 0, dpcd rev unread, max 0 x 0 khz, link 0 x 0 khz, trained 0, stream 0, edid 0 bytes, target 2 connected 0, mode 0x0 at 0 khz
  dp counts: connect unread, disconnect unread, train ok 0, failed 0, retrain 0, aux failed 0, last failure stage unread value 0x00000000; last aux failure address 0x00000 status 0x00000000 result 0
```

- 样例是电脑上的模拟数据（1276 字节出参），不是开发板读数。`dp` 三行的连接器快照那几格用开发板实测值：`dp-configured=1`、`pin-assignment=C`、4 条 DP 通道、HPD 高、电平变化 5 次、IRQ_HPD 0 次、组合 PHY 没有失败；同一份读数里 PHY 的 DP 侧未上电，控制器与链路参数都是 0。
- `dp` 三行的字段与读法见[显示目标接入 › reference.md](../../../usbc-dp/output/target/reference.md#0xE03%20末尾的%20dp%20块)。
- `vop2 irq` 一行是两组 `BUS_ERRPR` 的次数（每次设备启动以来）与最近一次读到的非 0 `INT_STATUS`，没有过时打 `none`。
- `color` 行只在有显示上下文时打：`LUT_PORT_SEL [13:12]`、每口 `DSP_CTRL` 的 bit28/bit22、是否装表、装表次数与最后一次结果，后接 0xE04 的位深诊断。适配器不在 D0 时驱动不读 VOP2，寄存器那几格打 `unread`，并给出跳过的查询次数。
- 驱动没写某一块（出参短于 1000、1032、1096 或 1120 字节）时，对应一行改为 `present  not reported ...`、`mpo counts  not reported ...`、`color  not reported ...` 或 `vop2 irq  not reported ...`，写出驱动写了多少字节、这一块要多少字节。最后一块（`dp`，要 1276 字节）没写时三行都不打：它是最末一块，前面几行的 `not reported` 已经写出驱动实际报的字节数。
- `rkgpu_disp_state` 的 `Version` 认 1 与 2，打在 `version` 一行。第 1 版的驱动把 Present 计数放在 `Reserved[8]`，`present` 一行从那里取；第 2 版从追加块取。其余版本打 `ERROR: disp: block size … version …` 并以退出码 2 结束。harness 另以第 1 版的 952 字节出参运行一次，核对 `present` 一行取自 `Reserved[8]`。

## vop2 的 win 行

每个窗口一行，字段依次是窗口名、开关、槽、归属口、总线、两个读通道号、源与目标尺寸、位置与格式码。Esmart 窗口的
格式码是 YUV（`0x04`～`0x06`、`0x08`～`0x0B`、`0x14`～`0x16`）时，追加六项；开着的窗口在行尾还有一个 `scl` 字段（关着的
窗口不写，`-raw` 里关着的窗口那一行也照此）。两份内容都用英文写，便于与板上的原文逐字比对：

```
  win ESMART2  on  no slot  owner VP0 bus 0 yrgb 0x0C uv 0x0D 1920x1080 -> 1920x1080 at 0,0 fmt 4 yuv NV12 uv_swap 1 y2r 1 csc bt709l uv 0xDF629000 uvvir 0x02000200 scl y h=none/- v=none/- c h=none/- v=none/- coe 0/0
```

| 字段 | 含义 | 寄存器（Esmart 块内偏移） |
|---|---|---|
| `fmt <码>` | 格式码，十进制；任何值都打 | `REGION0_CTRL`（`+0x10`）`[5:1]` |
| `yuv <名字>` | 格式码的名字 | 见下表 |
| `uv_swap <0\|1>` | 色度字节交换 | `REGION0_CTRL` bit16 |
| `y2r <0\|1>` | 窗口做 YUV 到 RGB 的转换 | `CTRL0`（`+0x00`）bit0 |
| `csc <模式名>` | `bt601l`、`bt709l`、`bt601f`、`bt2020` | `CTRL0` `[3:2]` |
| `uv 0x<8 位十六进制>` | 色度平面的扫描地址 | `MST_CBCR`（`+0x18`） |
| `uvvir 0x<8 位十六进制>` | 亮度行距（低 16 位）与色度行距（高 16 位），单位 32 位字 | `VIR`（`+0x1C`） |

格式码的名字：`0x04` `NV12`、`0x05` `NV16`、`0x06` `NV24`、`0x08` `YVYU422`、`0x09` `YVYU420`、`0x0A` `YUY2`、
`0x0B` `VYUY420`、`0x14` `YUV420_10B`、`0x15` `YUV422_10B`、`0x16` `YUV444_10B`。表里没有的格式码不追加 `yuv`
一格，RGB 窗口与不认得的码照旧只打 `fmt` 的数字。

- 样例是电脑上按模拟转储运行得到的原文：ESMART2 开着 NV12，`REGION0_CTRL` `0x00010009`、`CTRL0` `0x5`、
  `MST_CBCR` `0xDF629000`、`VIR` `0x02000200`。
- 格式码与位的依据见 [YUV 平面的平台事实](../../../display/mpo/yuv-planes/platform.md)；日志行与原因串见
  [YUV 平面的参考](../../../display/mpo/yuv-planes/reference.md)。

`scl` 字段按窗口类型有两种写法，模式与滤波都按每轴的模式位解：

- Esmart：`scl y h=<模式>/<滤波> v=<模式>/<滤波>[ c h=<模式>/<滤波> v=<模式>/<滤波>] coe <横向系数>/<竖向系数>`。
  色度一组只在窗口格式是 YUV、行内已写出 `yuv` 时有。
- Cluster：`scl h=<模式>/<滤波> v=<模式>/<滤波> coe <系数>`。横向放大没有滤波位，硬件固定双三次。

| 项 | 取值 | 寄存器 |
|---|---|---|
| 模式 | `up`（1 放大）、`down`（2 缩小）、`none`（0 与 3；TRM 写 2'b11 是不缩放） | Esmart 的 `SCL_CTRL`（`+0x30`）：亮度 `[1:0]`、`[5:4]`，色度 `[9:8]`、`[13:12]`；Cluster 的 `WIN_CTRL1`（`+0x04`）：`[13:12]`、`[15:14]` |
| Esmart 的滤波 | 放大 `nearest`（0）、`bilinear`（1）、`bicubic`（2）；缩小 `nearest`、`bilinear`、`average`（2）；不缩放写 `-`；滤波码 3 写 `rsv3` | 亮度 `[3:2]`、`[7:6]`，色度 `[11:10]`、`[15:14]` |
| Cluster 的滤波 | 横向放大写 `bicubic(fixed)`，竖向放大与两个缩小写 `bilinear`，不缩放写 `-` | 没有滤波位（bit17 保留） |
| `coe` | 双三次系数，十进制；Esmart 两个（`[17:16]` 横向、`[19:18]` 竖向），Cluster 一个 | Esmart `[19:16]`；Cluster 的 `[3:2]` |

两行样例（电脑上按模拟转储运行得到的原文，只留 `scl` 起的部分）：

```
scl y h=up/bicubic v=up/bilinear c h=up/bicubic v=up/bilinear coe 0/0
scl h=up/bicubic(fixed) v=up/bilinear coe 0
```

第一行是 Esmart 窗口（NV12、`SCL_CTRL` `0x00005959`），第二行是 Cluster 窗口（`WIN_CTRL1` `0x00005000`）。
取值与模式位的依据见[叠加平面滤波的设计](../../../display/mpo/filter/design.md)与
[叠加平面滤波的测试](../../../display/mpo/filter/testing.md)。

## vop2 的循环变量

`Invoke-CmdVop2` 里两处 `foreach ($w in …)` 会建局部 `$w`。PowerShell 的变量名不分大小写，`Invoke-Gpu` → `Invoke-Escape` 读到的脚本级 `$W`（信封布局那张表）因此成了那个整数 `0x1E00`，每次运行都报 `ARGS_OFFSET` 找不到属性。两处循环变量用 `$win` 就不遮蔽。

- 电脑上能否取得 `vop2` 的原文：**不能**。`vop2` 的输入只有经 0x811 从 VOP2 主窗前 `0x2000` 字节读回来的寄存器块，需在开发板上读取；电脑上只离线核对 `Get-Vop2Decoded` 对开发板实测寄存器块的解码，并核对 `Invoke-CmdVop2` 循环变量 `$win` 不遮蔽脚本级 `$W`。

## wire 的用法与读数

`gpudiag wire [-Port 0|1]` 经 0x811 读两个 HDMI 控制器里允许的 14 个信息帧寄存器（`PKTSCHED_PKT_EN` `0xAA8`、`PKT_AVI_CONTENTS0～4` `0xBE0`～`0xBF0`、`PKT_DRMI_CONTENTS0～7` `0xC60`～`0xC7C`）与对应 VP 的 `DSP_CTRL`（端口 0 = VP2 的 `0x0E00`、端口 1 = VP1 的 `0x0D00`，取自驱动端口表）。`-Port` 缺省两个口都打。每口四行，全英文：

```
wire port<P> vp<V> pkt_en 0x<值> avi_tx=<0|1> drmi_tx=<0|1>
wire port<P> avi ver=<n> len=<n> checksum=<ok|bad> Y=<n> C=<n> EC=<n> Q=<n> VIC=<n>
wire port<P> drm ver=<n> len=<n> checksum=<ok|bad> eotf=<n>(<SDR|HDR|ST2084|HLG|reserved>) smd=<n> max_lum=<n> min_lum=<n> maxcll=<n> maxfall=<n>
wire port<P> dsp_ctrl 0x<值> out_mode=0x<n> r2y=<0|1> pre_dither=<0|1> dither=<0|1>
```

解码规则（都是纯函数，不访问设备）：

- `pkt_en`：值原样打印；`avi_tx` 是 bit13、`drmi_tx` 是 bit17。
- `avi`：字 0 的 `[15:8]` 是版本、`[23:16]` 是长度；字 1 的低字节是校验和，其后从数据字节 1 起每四个字节一个字（低字节在前）。`Y` 是数据字节 1 的 `[6:5]`、`C` 是数据字节 2 的 `[7:6]`、`EC` 是数据字节 3 的 `[6:4]`、`Q` 是同一字节的 `[3:2]`、`VIC` 是数据字节 4 的 `[6:0]`。校验和按"类型字节 `0x82` + 版本 + 长度 + 校验和 + 13 个数据字节之和模 256 为 0"核。
- `drm`：同样的头与校验和布局（类型字节 `0x87`、26 个数据字节）；数据字节 1 是 EOTF、2 是描述符类型；`max_lum`/`min_lum`/`maxcll`/`maxfall` 是数据字节 19～26 的四个 16 位值（低字节在前）。EOTF 的 0/1/2/3 依次打 `SDR`/`HDR`/`ST2084`/`HLG`，其余打 `reserved`。
- `dsp_ctrl`：值原样打印；`out_mode` 是 `[3:0]`、`r2y` 是 bit15、`pre_dither` 是 bit16、`dither` 是 bit17。

读不到时那一行写 `wire port<P> <块> unreadable: <0x811 的状态名>`（真机上例如 `STATUS_DEVICE_NOT_READY`），其余三块照打；有读不到的块时退出码 2。端口没点亮、控制器三路时钟没全开、开关 `Parameters\DiagPhysAccess` 不是 1 时，控制器三块（`pkt_en`、`avi`、`drm`）会 `unreadable`（`dsp_ctrl` 行走 VOP2 只读窗口，不受控制器端口点亮与时钟守卫影响）；只有显示上下文不在、或开关 `DiagPhysAccess` 为 0 时四块都 `unreadable`。0x811 的 HDMI 窗口在本笔内映射、读完即解，见[诊断类 Escape › READ_PHYS](../../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS)。

电脑上的自测：解码由 `gpudiag selftest` 用主机单测 `D115`/`D116` 的帧核对（Pixio 的 DRM 帧校验和 `0x6E`、缺省帧 `0x5C`、BT.2020 的 AVI 帧 `Y=0 C=3 EC=6 Q=0 VIC=16`）。

## 与当前驱动有关的限制

- WDDM 驱动下，`power`、`reset`、`l2`、`fw` 的码已退役。脚本仍发一次码，驱动返回 `STATUS_NOT_SUPPORTED`，脚本提示替代做法，退出码 1。
- 电源与固件的替代做法：`pnputil /restart-device ACPI\RKCP3005\0` 让 StartDevice 重新上电并装固件；引擎操作用 `engine stop`、`start`、`reset`。
- 引擎处于 READY 时，`ping` 与 `acpi` 被驱动拒绝。先运行 `engine stop`。
- 引擎运行时，`write` 与 `wphys` 被驱动拒绝（`STATUS_INVALID_DEVICE_STATE`）。先运行 `engine stop`。
- `engine reset` 在超时内没做完时返回 `STATUS_TIMEOUT`（0x102）。脚本输出 `PENDING`，不算失败；结果用 `engine info` 查。
- Level 2 码在驱动里等控制锁最多 2 s，取不到回 `STATUS_DEVICE_BUSY`。单次 Escape 超过 2 s 时脚本打印耗时提示。
- WDDM 驱动下，`bringup` 只在硬件处于 FW_RUNNING 且引擎停止时补做 `engine start`。硬件不在 FW_RUNNING 时提示用 `pnputil /restart-device`。引擎不在 OFF 时提示先运行 `engine stop [-Force]`。

## regpeek.ps1 的只读寄存器读取

`regpeek.ps1` 读物理地址上的 32 位寄存器，不经过 GPU 驱动：`gpudiag rphys` 要 GPU 驱动在运行，停用 GPU 设备后本地内核调试读设备寄存器也失败（`Physical memory read at FD7C0530 failed`）。本工具走一个单独的根设备驱动 `rk3588regpeek.sys`，只开一个只读 IOCTL。

### 安装与卸载

工具包由 `tools/build-regpeek.ps1` 在电脑上生成，包里有 `.sys`、`.inf`、`.cat`、`rock5t-driver-test.cer`、`devgen.exe`、`install-regpeek.ps1`、`uninstall-regpeek.ps1`、`regpeek.ps1` 与 `SHA256SUMS`。包里的 `.inf` 每次生成驱动包时按生成时刻盖 `DriverVer`（前一天的日期与版本号 `0.<时>.<分>.<秒>`），仓库里的 INF 不改；版本号同时写进生成的头 `regpeek\regpeekversion.h`，`.rc` 的版本资源取它。板上以管理员运行：

```
pwsh -NoProfile -File C:\rock5t\regpeek\install-regpeek.ps1
pwsh -NoProfile -File C:\rock5t\regpeek\uninstall-regpeek.ps1
```

- 安装要求测试签名已开（`SystemStartOptions` 里有 `TESTSIGNING`），否则测试签名的驱动不会加载。
- `install-regpeek.ps1` 先核对 `SHA256SUMS`，临时把测试证书放进 LocalMachine 的 Root 与 TrustedPublisher，`pnputil /add-driver /install` 入库，用 `devgen /add /bus ROOT /instanceid RK3588REGPEEK /hardwareid Root\RK3588REGPEEK` 建根设备，再装一次把驱动绑到新节点上；设备没用上本包时按 `UpdateDriverForPlugAndPlayDevicesW(…, INSTALLFLAG_FORCE | INSTALLFLAG_NONINTERACTIVE)` 强制绑定。装完核对设备状态 `OK` 且 `DriverInfPath` 等于刚发布的 `oemNN.inf`，然后删掉证书。
- `uninstall-regpeek.ps1` 删设备节点与驱动库里的 `rk3588regpeek` 包，重复运行无害。它不动 GPU、显示驱动与证书库。
- 设备硬件 ID 是 `Root\RK3588REGPEEK`，服务名与驱动文件名都是 `rk3588regpeek`。设备对象只许 SYSTEM 与 Administrators 打开（INF 的 `Security` 项、`FILE_DEVICE_SECURE_OPEN`，驱动里同时给一份同样的 SDDL），符号链接是 `\\.\RK3588REGPEEK`。

### 用法与输出

```
pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 <物理地址> [个数]
```

地址写十进制或 `0x` 开头的十六进制，4 字节对齐；个数 1～64，缺省 1，整段必须落在一个窗口内。每个字一行，地址与值各 8 位十六进制：

```
0xFD7C0530 0x00000000
0xFD7C0534 0x00000001
```

被拒绝时只输出一行：原因名，加括号里判定用到的寄存器与读数。判定之前就被拒（地址、个数、窗口）时括号里是请求的地址与个数。

```
REFUSED outside-window (address=0xFD7D0000 count=1)
REFUSED crosses-window (address=0xFD7C0FFC count=2)
REFUSED pclk-vo1-root-gated (PMU1_STATUS=0xFFFF8001 PMU1_IDLE=0x00000000 CLKGATE_CON59=0x00000010 CLKGATE_CON60=0x00000000 CLKGATE_CON61=0x00000000 SOFTRST_CON60=0x00000000 SOFTRST_CON61=0x00000000)
```

打不开设备时输出一行的原因，退出码 3：

```
ERROR: cannot open \\.\RK3588REGPEEK (win32 2; the rk3588regpeek device is not present: install the package with install-regpeek.ps1)
```

| 退出码 | 含义 |
|---|---|
| 0 | 读到，输出每个字一行 |
| 1 | 被拒绝，原因行已输出 |
| 2 | 用法错误（地址写法、未给地址、个数越界、地址未对齐） |
| 3 | 打不开设备、`DeviceIoControl` 失败，或回复的布局与脚本不符 |

`-h` 打印脚本开头的说明，不访问设备。

### 接口

一个 IOCTL，只读：`REGPEEK_IOCTL_READ` = `0x00222400`（`CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)`）。契约在 `regpeek/regpeek_ioctl.h`，脚本里的数值与它相同。

入参 `REGPEEK_READ_IN`（16 字节）：`PhysicalAddress`（8 字节）、`Count`（4 字节，1～64）、`Reserved`（4 字节，0）。

出参 `REGPEEK_REPLY`（436 字节）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 结构大小，436 |
| 4 | `Version` | 布局版本，当前 1 |
| 8 | `Result` | 0 读到；1 被拒绝 |
| 12 | `Reason` | 拒绝原因码（见下节），读到时为 0 |
| 16 | `Address` | 请求的第一个字的物理地址 |
| 20 | `Count` | 请求的字数 |
| 24 | `ReadCount` | `Values` 里有效的字数；拒绝时为 0 |
| 28 | `CheckCount` | `Checks` 里有效的项数：HDMI 窗口最多 7，I2S 窗口最多 3（判定表前三项）；读 CRU、PMU1 或 USB-DP PHY0 的 PMA 时为 0 |
| 32 | `Requests` | 驱动加载以来收到的读请求数（含这一次） |
| 36 | `RefusedTotal` | 其中被拒绝的次数 |
| 40 | `Checks[7]` | 每项 20 字节：`Index`、`Address`、`Value`、`Mask`、`Want` |
| 180 | `Values[64]` | 读到的 32 位字，`Count` 个有效 |

- 拒绝也按成功完成（`STATUS_SUCCESS`），原因与寄存器值都在回复里。入参短于 16 字节同样按成功完成，回复的 `Reason` 写 `input-length`。
- 返回失败状态的只有两种：出参短于 436 字节（没有写回复的位置，只去重记一次调试输出并累计，原因名 `output-too-small`）与码不是 `0x00222400`（`STATUS_INVALID_DEVICE_REQUEST`）。
- 驱动没有写入口：未知码与写一类请求一律返回 `STATUS_INVALID_DEVICE_REQUEST`。
- 同一拒绝原因只在调试输出（`DbgPrintEx`，`DPFLTR_IHVDRIVER_ID`）里写第一次，之后只把按原因分开的计数与 `RefusedTotal` 加 1；`Requests` 与 `RefusedTotal` 从回复里读。入参过短的那一行写入参字节数与需要的 16，IRQL 不符的那一行写当时的 IRQL。驱动没有日志 IOCTL。
- 请求由顺序队列处理，一次只有一个请求在驱动里。

拒绝原因码与原因名（脚本按同一份表打印）：

| 码 | 原因名 | 条件 |
|---|---|---|
| 1 | `input-length` | 入参短于 16 字节 |
| 2 | `irql-not-passive` | 请求不在 PASSIVE_LEVEL（映射物理内存的前提） |
| 3 | `count-out-of-range` | 个数为 0 或超过 64 |
| 4 | `address-not-aligned` | 地址不是 4 字节对齐 |
| 5 | `outside-window` | 地址不在任何窗口内 |
| 6 | `crosses-window` | 整段跨出窗口末尾 |
| 7 | `map-failed` | `MmMapIoSpaceEx` 返回 NULL |
| 8 | `pd-vo1-off` | 判定第 1 项不满足 |
| 9 | `vo1-idle` | 判定第 2 项不满足 |
| 10 | `pclk-vo1-root-gated` | 判定第 3 项不满足 |
| 11 | `pclk-hdmitx0-gated` | 判定第 4 项不满足 |
| 12 | `pclk-hdmitx1-gated` | 判定第 5 项不满足 |
| 13 | `hdmitx0-apb-in-reset` | 判定第 6 项不满足 |
| 14 | `hdmitx1-apb-in-reset` | 判定第 7 项不满足 |
| 15 | `output-too-small` | 出参短于 436 字节；没有写回复的位置，只记调试输出并累计 |
| 16 | `hdmi-offset-never-read` | HDMI 窗口的请求整段覆盖不读的偏移（见下文“HDMI 控制器窗口里不读的偏移与时钟”）；`CheckCount` 为 0 |
| 17 | `hdmi-clocks-off` | HDMI 窗口的请求越过 `CMU_STATUS`，而 `CMU_STATUS` 有时钟关着；`CheckCount` 为 7，`CMU_STATUS` 的读数只在调试输出里 |
| 18 | `i2s-hclk-gated` | I2S 窗口：判定表前三项满足，本控制器的 HCLK 门关；`CheckCount` 为 3，门控寄存器的读数只在调试输出里 |
| 19 | `i2s-hclk-in-reset` | I2S 窗口：判定表前三项满足，本控制器的 HCLK 域在复位中；`CheckCount` 为 3，复位寄存器的读数只在调试输出里 |
| 20 | `udphy-clk-gated` | USB-DP PHY0 的 PMA 窗口：PHY0 的两个时钟门有一个关着；`CheckCount` 为 0，门控寄存器的读数只在调试输出里 |
| 21 | `udphy-apb-in-reset` | USB-DP PHY0 的 PMA 窗口：两个门都开，PCS 或 PMA 的 APB 在复位中；`CheckCount` 为 0，复位寄存器的读数只在调试输出里 |

- 脚本 `regpeek.ps1` 的原因名表与驱动 `regpeek/regpeek_calc.h` 的 `RegpeekReasonName` 逐项相同，码 16～21 分别打印成 `hdmi-offset-never-read`、`hdmi-clocks-off`、`i2s-hclk-gated`、`i2s-hclk-in-reset`、`udphy-clk-gated`、`udphy-apb-in-reset`。
- I2S 窗口不满足判定表前三项时，原因码与 HDMI 窗口相同（8、9、10），`CheckCount` 不超过 3。

检查顺序是：入参长度、IRQL、地址是否在 4 GiB 以下（七个窗口都在 4 GiB 以下，高 32 位不是 0 时按窗口外拒绝）、个数、对齐、窗口、是否跨出末尾；HDMI 窗口接着查不读的偏移、判定表七项、`CMU_STATUS`；I2S 窗口查判定表前三项与本控制器两项；USB-DP PHY 窗口查 PHY0 的四项。多个条件同时不满足时按这个顺序给出第一个。

地址超过 4 GiB 的请求由脚本在本地拒绝，不发请求（回复里的 `Address` 是 32 位，驱动那边会截断）：

```
REFUSED outside-window (address=0x100000000 count=1)
```

### 窗口表

窗口写成数据（`regpeek/regpeek_calc.h` 的 `RegpeekWindows`），驱动与主机单测共用。CRU 与 PMU1 的基址与长度与[诊断类 Escape › READ_PHYS](../../../kmd/diagnostics/diag-escapes/reference.md#0x811%20READ_PHYS%20与%200x812%20WRITE_PHYS)的两个常开窗口相同，因此同一地址的读数与 `gpudiag rphys` 逐字相同。

| 窗口 | 基址 | 长度 | 读法 |
|---|---|---|---|
| CRU | `0xFD7C0000` | `0x1000` | 直接读 |
| PMU1 | `0xFD8D8000` | `0x400` | 直接读 |
| HDMI0 | `0xFDE80000` | `0x20000` | 先查不读的偏移，再核对判定表，越过 `CMU_STATUS` 时再核对时钟，全部满足才读 |
| HDMI1 | `0xFDEA0000` | `0x20000` | 同 HDMI0 |
| I2S5 | `0xFDDF0000` | `0x1000` | 先核对判定表前三项与本控制器的 HCLK 门、HCLK 复位，全部满足才读 |
| I2S6 | `0xFDDF4000` | `0x1000` | 同 I2S5 |
| UDPHY0-PMA | `0xFED88000` | `0x20E0` | 先核对 PHY0 的两个时钟门与两个 APB 复位，全部满足才读 |

- 窗口外与跨出窗口末尾的请求拒绝，不动任何控制器。
- `gpudiag rphys` 的第三个窗口（VOP2 主窗前 `0x2000` 字节）不在本工具里：那个窗口经显示上下文读，本工具不依赖 GPU 驱动。
- 两个 HDMI 窗口的基址相差 `0x20000`，首尾相接；`0xFDEA0000` 起属于 HDMI1。
- I2S5 与 I2S6 两页的基址与长度取设备树两个节点的 `reg`：`i2s@fddf0000` [参考: linux/soc/rk3588-base.dtsi:1750]、`i2s@fddf4000` [参考: linux/soc/rk3588-extra.dtsi:164]，各 `0x1000` 字节。两页是 HDMI 音频的两个 `I2S5_8CH`、`I2S6_8CH` 控制器，供停用 GPU 设备时取证用；两页之间隔 `0x3000` 字节，不是首尾相接。
- 两页属 `PD_VO1` 电源域（两个设备树节点都写 `power-domains = <&power RK3588_PD_VO1>`，[参考: linux/soc/rk3588-base.dtsi:1758]、[参考: linux/soc/rk3588-extra.dtsi:172]），读之前按下文“读 I2S 控制器前的判定”核对电源域、时钟门与复位。
- 这两个窗口只读，与其它窗口一样没有写入口。
- `UDPHY0-PMA` 是 USB-DP PHY0 的 PMA 段：PHY0 基址 `0xFED80000`（设备树的 `usbdp_phy0: phy@fed80000`，[参考: ext-src/linux-mainline-typec-dp/arch/arm64/boot/dts/rockchip/rk3588-base.dtsi:3437]）加 PMA 的 `0x8000`（[参考: ext-src/linux-mainline-typec-dp/drivers/phy/rockchip/phy-rockchip-usbdp.c:33]），最后一个寄存器在 `+0x20DC`（同一文件 :1385 的 `max_register`）。PHY 本体的其余部分（PCS 等）与 PHY1 不在窗口里。寄存器的含义见[RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md)，读前按下文“读 USB-DP PHY0 的 PMA 前的判定”核对。

### 读 HDMI 控制器前的判定表

CRU 的偏移：`CLKSEL_CON(n)` = `0x300 + 4n`，`CLKGATE_CON(n)` = `0x800 + 4n`，`SOFTRST_CON(n)` = `0xA00 + 4n`。门控位为 1 表示关，复位位为 1 表示复位。读两个 HDMI 窗口前七项都要满足。

| 项 | 寄存器与位 | 要求 | 出处 |
|---|---|---|---|
| `PD_VO1` 已上电 | PMU1 `+0x290` bit18 | 1 | [参考: linux/soc/pm-domains.c:1344] 的 `RK3588_PD_VO1` 行（`repair_status_mask` 为 `BIT(18)`）；`repair_status_offset` 为 `0x290` 见 [参考: linux/soc/pm-domains.c:1550]；`rockchip_pmu_domain_is_on` 按 1 表示已上电读它，见 [参考: linux/soc/pm-domains.c:510] |
| VO1 总线不在空闲 | PMU1 `+0x120` bit16 | 0 | 同一行的 idle 位为 `BIT(16)`（[参考: linux/soc/pm-domains.c:1344]），`idle_offset` 为 `0x120` 见 [参考: linux/soc/pm-domains.c:1545]，`rockchip_pmu_domain_is_idle` 按 `(val & idle_mask) == idle_mask` 判空闲，见 [参考: linux/soc/pm-domains.c:370] |
| VO1 行的三个时钟门开 | CRU `CLKGATE_CON59` bit2、bit4、bit9 | 全 0 | bit2 是 `hclk_vo1_root`（[参考: linux/soc/clk-rk3588.c:1904] 的 `HCLK_VO1_ROOT` 一项），bit4 是 `pclk_vo1_root`（[参考: linux/soc/clk-rk3588.c:1910] 的 `PCLK_VO1_ROOT` 一项），bit9 是 `hclk_vo1`（[参考: linux/soc/clk-rk3588.c:2441] 的 `HCLK_VO1` 一项） |
| 第一个控制器 `pclk_hdmitx0` 开 | CRU `CLKGATE_CON60` bit11 | 0 | [参考: linux/soc/clk-rk3588.c:1970] 的 `PCLK_HDMITX0` 一项 |
| 第二个控制器 `pclk_hdmitx1` 开 | CRU `CLKGATE_CON61` bit2 | 0 | [参考: linux/soc/clk-rk3588.c:1977] 的 `PCLK_HDMITX1` 一项 |
| 第一个控制器 APB 脱离复位 | CRU `SOFTRST_CON60` bit11 | 0 | [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:596] 的 `SRST_P_HDMITX0` 一项；复位 ID 见 [参考: ext-src/linux-mainline-video/include/dt-bindings/reset/rockchip,rk3588-cru.h:527] |
| 第二个控制器 APB 脱离复位 | CRU `SOFTRST_CON61` bit2 | 0 | [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:600] 的 `SRST_P_HDMITX1` 一项；复位 ID 见 [参考: ext-src/linux-mainline-video/include/dt-bindings/reset/rockchip,rk3588-cru.h:530] |

- 第 3 项的三位与 GPU 驱动显示模块的 VO1 行判定相同（见[显示拓扑 › 模式设置 › design.md](../../../display/topology/mode-set/design.md) 判据表的 `clk_vo1` 一行）。三位中任一位为 1 都回 `pclk-vo1-root-gated`：原因名与脚本的原因名表一致，不随判定的位数改名；拒绝行里 `CLKGATE_CON59` 的读数给出是哪一位。
- 复位偏移的换算见 [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:14]：`RK3588_CRU_RESET_OFFSET` 的偏移是 `reg * 16 + bit`，基址再加 `0x0A00`，即 `SOFTRST_CON(n)` 的第 bit 位。
- 最后两项原先按推断写（Rockchip 的复位位与同一模块的门控位同号），本地参考源码里找到了定义，因此按定义写，没有另加“`SOFTRST_CON59`～`63` 全为 0”的保守条件。
- 判定只读 PMU1 与 CRU，两者任何时候读都安全。判定不满足时回复里带七项的原值（`CheckCount` = 7），拒绝行把它们全部打出来；这七项的读数就是上板核对这一段的依据。
- PMU1 `+0x290` 在开发板旧表下的读数是 `0xFFFF8001`（bit18 为 1），作为全部满足的一组输入写进主机单测。PMU1 `+0x120` 只有要求的取值（bit16 为 0），没有开发板读数。

### HDMI 控制器窗口里不读的偏移与时钟

判定表七项只保证控制器的 APB 能应答。控制器里另有两类读会使整机停止响应或复位，本工具在判定表前后各拦一次。偏移相对窗口基址，两个控制器的寄存器布局相同；名单与位定义写成数据（`regpeek/regpeek_calc.h` 的 `RegpeekHdmiNoReadOffsets` 与 `REGPEEK_HDMI_CMU_OFF_MASK`），驱动与主机单测共用。

不读的偏移：请求的整段覆盖下表任一个偏移就回 `hdmi-offset-never-read`，判定表也不读。驱动调试输出写出覆盖到的第一个偏移。

| 偏移 | 寄存器 | 不读的原因 |
|---|---|---|
| `0x040` | `GLOBAL_SWRESET_REQUEST` | 读它会挂住总线，只能断电恢复 |
| `0x0EC` | `I2CM_CONTROL0` | 写 1 是 I2CM 软复位，读这一笔同样触发一次复位 |
| `0x0FC` | `I2CM_INTERFACE_WRDATA_0_3` | 只写，EDK2 与 Linux 都只写不读 |
| `0x148` | `SCDC_CONTROL0` | 读它会挂住总线 |
| `0x804` | `VIDEO_INTERFACE_CONFIG1` | 读它会挂住总线 |
| `0x82C` | `AUDIO_INTERFACE_CONTROL0` | 只写；读它引发总线错误，整机在几十毫秒内以 `0x124` 复位（开发板实测） |
| `0x960` | `SCRAMB_CONFIG0` | 只写，EDK2 与 Linux 都只写不读 |

- 偏移与寄存器名见 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:23、:59、:73、:86、:100、:130、:175]；读会挂住总线的三个偏移见 [HDMI 控制器 › README.md › 排障](../../../display/hdmi/controller/README.md#排障)，`0x82C` 的复位见 [HDMI 音频 › platform.md](../../../display/audio/platform.md#新表下启用%20GPU%20设备时的总线错误)。
- 名单与 GPU 驱动第一个口的访问白名单里“读会挂住总线”与“只写”两类相同（见[第一个口的模式切换 › design.md](../../../display/hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-ACC%20hdmi0%20的访问守卫与%20SCDC)）。白名单另把 `0xC20`、`0xC24`、`0xC28`、`0xE60`、`0xE64` 五个只写偏移列为不读，本工具允许读：开发板上按位读过这五个，读数正常，整机不复位。

时钟：请求的最后一个字的偏移大于 `0xB0` 时，判定表七项满足之后再读本控制器的 `CMU_STATUS`（偏移 `0xB0`），下面四个 off 位全 0 才读请求的寄存器，否则回 `hdmi-clocks-off`，驱动调试输出写出 `CMU_STATUS` 的读数、掩码 `0xAA` 与要求值 0。

| 位 | 含义（1 = 关） | 出处 |
|---|---|---|
| bit1 | IPI 时钟 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:49] 的 `IPI_CLK_OFF` |
| bit3 | 视频（VIDQP）时钟 | 同一文件 :48 的 `VIDQPCLK_OFF` |
| bit5 | 链路（LINKQP）时钟 | 同一文件 :47 的 `LINKQPCLK_OFF` |
| bit7 | 音频时钟 | 同一文件 :46 的 `AUDCLK_OFF` |

- 任一路关着时读 `0xB0` 以上的偏移会引发总线错误，整机以 `0x124` 复位（见 [HDMI 控制器 › platform.md › CMU_STATUS 与三路时钟](../../../display/hdmi/controller/platform.md#CMU_STATUS%20与三路时钟)）。GPU 驱动访问控制器前判 bit1、bit3、bit5，读音频寄存器前另判 bit7；本工具不按偏移区分寄存器属于哪一路时钟，四位都要为 0。
- `CMU_STATUS` 本身与它之前的偏移不做这一判定，与 GPU 驱动的界相同。bit9 是 eARC 时钟，开发板上恒为 1，不参与判定。
- 三路视频时钟随本口的像素流开关：口没有点亮时 bit1、bit3、bit5 为 1（开发板实测第二个口没有像素流时读 `0x26A`），这时本口 `0xB0` 以上的偏移一律回 `hdmi-clocks-off`。

### 读 I2S 控制器前的判定

两个 I2S 控制器与 HDMI 控制器同属 `PD_VO1`，寄存器经 `hclk_vo1` 下的 HCLK 访问。读 I2S5、I2S6 两个窗口前，先核对判定表前三项（`PD_VO1` 已上电、VO1 总线不在空闲、VO1 行的三个时钟门开），再核对本控制器自己的两项；任一项不满足就拒绝，不读控制器。判定表后四项是两个 HDMI 控制器的门与复位，I2S 窗口不核对。

| 项 | I2S5 | I2S6 | 要求 | 出处 |
|---|---|---|---|---|
| HCLK 门开 | CRU `CLKGATE_CON62` bit12 | CRU `CLKGATE_CON63` bit3 | 0 | [参考: linux/soc/clk-rk3588.c:2316-2319] 的 `HCLK_I2S6_8CH`、`HCLK_I2S5_8CH` 两项，父时钟都是 `hclk_vo1` |
| HCLK 域脱离复位 | CRU `SOFTRST_CON62` bit12 | CRU `SOFTRST_CON63` bit3 | 0 | [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/rst-rk3588.c:612、:617] 的 `SRST_H_I2S5_8CH`、`SRST_H_I2S6_8CH` 两项 |

- 依据：Linux 的 `rockchip_i2s_tdm` 先开 `hclk` 再访问寄存器；运行时挂起时先把寄存器映射切成只用缓存，再关 `hclk`，之后不再访问寄存器 [参考: ext-src/linux-hdmi-audio/sound/soc/rockchip/rockchip_i2s_tdm.c:125-150、:1337-1356]。
- 判定表前三项不满足时回原因码 8、9、10，回复里带已读的项（`CheckCount` 不超过 3）。本控制器两项不满足时回 `i2s-hclk-gated` 或 `i2s-hclk-in-reset`，`CheckCount` 为 3，这一项的寄存器名、读数、掩码与要求值写进驱动调试输出。
- 开发板实测（新表、GPU 驱动停用）：`CLKGATE_CON59`～`CON63` 与 `SOFTRST_CON60`～`CON63` 全为 0，PMU1 `+0x290` 为 `0xFFFF8001`，五项全部满足（读数见 [HDMI 音频 › platform.md](../../../display/audio/platform.md#新表的%20`_INI`%20写入之后的状态（开发板读数）)）。这些门与复位不是社区音频驱动打开的，社区驱动不写 CRU 与 PMU（见[社区的 Rockchip Windows 驱动](../../../external/rockchip-windows-drivers/README.md)）。

### 读 USB-DP PHY0 的 PMA 前的判定

PMA 经 `pclk_usbdpphy0` 的 APB 访问。读 `UDPHY0-PMA` 窗口前核对下面四项，与 usbc 驱动读 PMA 之前的核对相同（`usbc/phy_calc.h` 的 `UsbcPhyPmaSkipReason`）；任一项不满足就拒绝，不读 PHY。四项都在 CRU，任何时候读都安全。

| 项 | 寄存器与位 | 要求 | 出处 |
|---|---|---|---|
| `clk_usbdp_phy0_immortal` 开 | CRU `CLKGATE_CON02` bit8 | 0 | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2137-2138] 的 `CLK_USBDP_PHY0_IMMORTAL` |
| `pclk_usbdpphy0` 开 | CRU `CLKGATE_CON72` bit2 | 0 | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2091-2092] 的 `PCLK_USBDPPHY0` |
| PCS 的 APB 脱离复位 | CRU `SOFTRST_CON02` bit11 | 0 | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/rst-rk3588.c:44] 的 `SRST_USBDP_COMBO_PHY0_PCS` |
| PMA 的 APB 脱离复位 | CRU `SOFTRST_CON72` bit2 | 0 | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/rst-rk3588.c:692] 的 `SRST_P_USBDPPHY0` |

- 门关或复位中读 PMA 的后果没有查到；本项目的其他块在这种情况下读寄存器会使总线停止响应，按同样处理（见[RK3588 USB 与 DP 组合 PHY › PMA 寄存器](../../../external/rk3588-usbdp-phy/README.md#PMA%20寄存器)）。
- 门关回 `udphy-clk-gated`，复位中回 `udphy-apb-in-reset`；`CheckCount` 为 0，不满足的那一项的寄存器名、读数、掩码与要求值写进驱动调试输出。要看四项的读数时直接读 CRU 的这四个地址。
- 开发板实测（Windows，usbc 驱动不在包里，PHY0 保持固件交给系统时的状态）：`CLKGATE_CON02` = `0x00000050`，其余三项为 0，四项都满足；读回的寄存器见[RK3588 USB 与 DP 组合 PHY › 本板读数](../../../external/rk3588-usbdp-phy/README.md#本板读数)。

### 与其它工具的关系

- `gpudiag rphys 0xFD7C0530 7` 与 `regpeek.ps1 0xFD7C0530 7` 在同一状态下读同一段 CRU，逐字相同；`gpudiag` 要求 GPU 驱动在运行，`regpeek.ps1` 不要求。
- 读 HDMI 控制器、两个 I2S 控制器与 USB-DP PHY0 的 PMA 的窗口只有本工具有：GPU 驱动的两个常开窗口不含 `0xFDE80000`、`0xFDEA0000`、`0xFDDF0000`、`0xFDDF4000` 与 `0xFED88000`。
- 本工具不写任何寄存器，也不改系统设置；需要写寄存器时用 `gpudiag wphys`（要 GPU 驱动在运行，且引擎停止）。

### 排障：窗口内的地址被回 outside-window

- 现象（开发板实测，GPU 驱动正常、当前 ACPI 表）：`regpeek.ps1 0xFD7C0530 7`、`0xFD8D8290 1`、`0xFDE800B0 1` 都回 `REFUSED outside-window (address=… count=…)`，前三条都在窗口内；`0xFD7D0000 1` 在窗口外，回同一行是对的。同一时刻 `gpudiag rphys` 在同一台板上读出同一段：CRU 七个字 `0x000000A0 0x03355460 0x00000003 0x00000000 0x0000002C 0x03355460 0x00000017`、PMU1 一个字 `0xFFFF8003`——地址本身可读。
- 排除脚本一侧：窗口表与 READ_PHYS 的两个常开窗口基址、长度、单位都相同（`0x530`、`0x290`、`0x00B0` 三个地址都在各自窗口内），脚本按 `REGPEEK_READ_IN` 的偏移打包请求、按回复的偏移解码，板上运行的脚本与包内 `SHA256SUMS` 的同一份一致。
- 原因在驱动：这个 IOCTL 是 METHOD_BUFFERED，入参与出参共用 IRP 的同一块系统缓冲（[SDK: devioctl.h:151] 的 `METHOD_BUFFERED`；缓冲式请求的系统缓冲只有一块，见 [SDK: wdm.h:32312] 的 `AssociatedIrp.SystemBuffer`）。驱动先取出参并把 436 字节回复清零，再读 16 字节入参，读到的是回复开头的 `Size` 与 `Version` 两个字节——按小端合成是地址 `0x00000001000001B4`，高于 4 GiB，于是每条请求都按“地址不在 4 GiB 以下”回 `outside-window`，与请求的地址无关。
- 修正：驱动改为先读入参（地址与字数取出本地保存，之后不再读入参缓冲）、再取出参与清零；入参过短仍回 `input-length`，出参过短仍回 `STATUS_BUFFER_TOO_SMALL`，其余检查顺序不变。这四条请求进了主机单测的真实输入组，见[测试](testing.md)。

## 排障：两个曾被判为脚本打包错误的板上拒绝

这两个拒绝曾被当作“脚本打包错误”处理，板上取证后都改判为驱动侧问题，脚本字节正确；主机单测把脚本打出的正确字节按头文件的偏移与长度锁住。再遇到同类签名时先按这里的结论分侧。

- `gpudiag video probe` 被驱动以 `STATUS_INVALID_PARAMETER` 拒绝，驱动日志一行 `W video: probe refused: unit 1 must be 0 (vdec0)`，曾判为脚本发错了单元号。板上补证：板上运行的 `gpudiag.ps1` 与驱动包 `SHA256SUMS` 里的同一份一致；脚本日志记录的请求行为模式 0 `00000000 00000000`、模式 1 `00000000 01000000`——单元号恒为 0、模式在偏移 4，与 `driver/rk3588gpu_wddm.h` §16d 的 `rkgpu_esc_video_probe_in` 布局一致。两条 unit=0 的请求被拒成 unit=1，说明拒绝判定读的不是输入字段（模式值落在了驱动读单元号的位置），修正归视频单元平台的驱动侧。
- `hrxdiag probe` 与 `power` 回 `property request failed (Win32 error 87)`，曾判为脚本的请求结构与长度不符。板上补证：`hdmirx-kernel.log` 的拒绝原因是 `prop: property input unreadable: property-specific input at …, 4 bytes, exception 0xC0000005 -> STATUS_INVALID_PARAMETER`——28 字节请求（KSPROPERTY 24 字节 + 4 字节参数）按 `hdmirx/hrx_diag.h` 的布局到达了驱动；ks.sys 交给属性处理函数的属性专属输入不是原始用户缓冲，`HrxDiagReadInput32` 对它 `ProbeForRead` 必然异常，修正归 HDMI 输入采集驱动侧。`hrxdiag state`（24 字节、无专属输入）同一打开路径正常，与此结论一致。

## fetch-logs.ps1 的用法

`fetch-logs.ps1` 在电脑上运行，经 ssh 与 scp 取回开发板日志。

```
pwsh -NoProfile -File tools\fetch-logs.ps1 [-FromArmbian] [-EventHours 48] [-Dest <目录>]
```

| 参数 | 说明 |
|---|---|
| `-FromArmbian` | 开发板在 Armbian 时用；经 `recover.sh pull-logs` 收集 |
| `-EventHours <1..720>` | 导出最近多少小时的 System 日志，缺省 48 |
| `-Dest <目录>` | 本机目标目录，缺省 `logs\board\<yyyyMMdd-HHmmss>`；目录已存在就报错 |
| `-WinHost`（别名 `-BoardHost`）、`-ArmbianHost` | ssh 主机名或别名，缺省取环境变量 `RK3588GPU_BOARD_HOST`、`RK3588GPU_BOARD_LINUX_HOST`；这次要连的那一侧都没有时写一行原因，退出码 2 |
| `-ExpectHostname` | 板上 Windows 的计算机名（使用前按目标开发板传入 `-ExpectHostname <电脑名>`） |

板子在 Windows 时，取回的文件放在目标目录下：

| 文件或目录 | 内容 |
|---|---|
| `gpu-logs\` | `C:\rock5t\gpu\logs\` 的全部文件与子目录，相对路径保留。驱动正开着的文件按共享读复制；空目录也复原；复制失败的记进 `errors.txt` |
| `System-<N>h.evtx`、`System-errors.txt` | 最近 N 小时的 System 事件日志，以及其中的错误与警告 |
| `setupapi.dev.log`、`Minidump\` | 有的话原样取回 |
| `board-state.txt` | RKCP3005 的状态与属性、状态非 OK 的设备、驱动库里的 rk3588gpu 包、ACPITABL.DAT 的哈希与表头、SystemStartOptions、两个服务 |
| `gpudiag-state.txt` | 板上 `gpudiag.ps1 state` 的输出 |
| `SHA256SUMS` | 以上每个文件的哈希与相对路径 |

过程与输出：

1. 核对 `ssh <WinHost> hostname` 等于 `-ExpectHostname`。不等时报错，并提示板子可能在 Armbian。
2. 在板上生成快照，放在 `C:\rock5t\tmp\gpu-logs-<时间戳>\`。快照留在板上，不自动删除。
3. 用 scp 取回到目标目录，逐个核对 `SHA256SUMS`。全部对上时打印 `SHA256SUMS: N files ok`；缺文件时输出 `MISSING`，哈希不符时输出 `MISMATCH`，并以错误结束。
4. 打印文件数与总字节。目标目录有 `errors.txt` 时，另输出 `WARNING` 和内容。
5. 打印 `rk3588gpu-kernel.log` 的最后 20 行。快照里没有旧显示路径（已退役）的日志时只记一行。
6. 打印 `stage0-*.txt` 里最后一行的 `RESULT:`。末行为 `logs: <目标目录>`。

`-FromArmbian` 时改为运行 `ssh <ArmbianHost> sh /workspace/rock5t/gpu/tools/recover.sh pull-logs`。它打印 `OUT=<目录>`，脚本取回该目录并按同一方式核对哈希。

## 电脑上的自测

- `pwsh -NoProfile -File tools\gpudiag.ps1 selftest -Header driver\rk3588gpu_ioctl.h`：对照共享头文件核对诊断工具里的结构偏移与常量。
- `pwsh -File tools\check-abi.ps1`：编译 `selftest -EmitC` 生成的 C 文件，用 `C_ASSERT` 核对结构布局、常量与码表。另读出 `idd/idd_vmon_policy.h` 的七个手抄常量（`kEscDispState`、`kEscMagic`、`kEscAbi`、`kEscArgsOffset`、`kDispStateSize`、`kDispStateVersion1`、`kDispStateVersion`），各加一条与共享头定义比较的 `C_ASSERT`；idd 头里找不到其中一个名字也算失败。
