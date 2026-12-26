# 输入音频的设计

本文件写输入音频的通路、EDID 中的音频声明、接收控制器一侧的设置、驱动间接口、`HRXA` 节点、输入音频驱动的结构与采样率变化，以及设计选择。硬件与系统的事实见 [platform.md](platform.md)。

## 通路

```
信号源 ─HDMI 数据岛─> 接收控制器（音频 FIFO）─I2S，接收控制器为时钟主设备─> I2S7（从模式，仅接收）
       ─DMAC2 请求 21─> 输入音频驱动的循环缓冲 ─> Windows 音频引擎 ─> 录音端点
```

- 采样率由信号源决定。接收控制器按 ACR 计算采样率，按采样率 × 128 产生音频时钟，并输出 I2S 的位时钟与帧时钟；I2S7 跟随这两个时钟接收。
- 音频时钟由 CRU 的 `CLK_HDMIRX_AUD` 提供，与信号源的时钟不同源。采集驱动按音频 FIFO 的水位微调它，使 FIFO 不溢出也不读空。

## EDID 中的音频声明

- 基本音频位置 1；一个短音频描述符：LPCM，2 声道，32、44.1、48 kHz，16、20、24 位；扬声器分配为左前、右前。见 [HDMI 接收控制器的设计](../controller/design.md#HRX-CAP-CTRL-EDID%20EDID)。
- 因此信号源发送 2 声道 LPCM，采样率为三者之一。多声道与压缩音频不声明。

## HRX-CAP-AUD-SRC 接收控制器的音频输出

在采集驱动的信号线程中运行（持单飞闸；音频状态与信号描述的音频两项持 `SigLock` 更新）。代码在 `hdmirx/hrx_audio.c`，寄存器的偏移与位在 `hdmirx/hrx_regs.h`，时钟计划与微调的判定在 `hdmirx/hrx_calc_aud.h`：

| 时机 | 动作 |
|---|---|
| 进入 `LOCKED` 且为 HDMI 模式 | 读 ACR，计算采样率；设 `CLK_HDMIRX_AUD` = 采样率 × 128；初始化音频 FIFO 与门限；置 `I2S_EN` 与 `AUDIO_ENABLE`；广播"音频有效"消息（经下文"驱动间接口"的工作项发出） |
| `LOCKED` 期间，每 250 ms | 读 FIFO 水位与上溢、下溢位，按 [registers.md](../../../external/rk3588-hdmirx/registers.md#音频) 第 6 步的寄存器微调或重设（控制律是本模块自己的，见下文）；采样率换档时重设并广播新采样率 |
| 离开 `LOCKED`；DVI 模式；ACR 求不出采样率 | 清 `AUDIO_ENABLE`；广播"音频无效" |
| 设备收尾（停止、移除、D3、关机通知） | 收尾序列在撤销 HPD 与下电之前清 `AUDIO_ENABLE` 并置音频无效；驱动间回调在收尾序列的最前广播 `Valid` = 0 并注销（见下文"驱动间接口"的收尾次序；D3 不注销） |

- 打开音频的寄存器次序（`hrx_audio.c` 的 `HrxAudioOn`；写 CRU 与接收控制器之前先把日志落盘，每个写出处见 `hdmirx/hrx_regs.h`）：读 `AUPLL_CON0`～`CON2` 按 [platform.md](platform.md) 的公式计算 AUPLL 频率 → 按目标频率（采样率 × 128）生成时钟计划 → 判定计划（见下一条），不通过时一个时钟寄存器也不写，写一行原因（读数 `AUPLL_CON0`～`CON2`、AUPLL 频率与本应写入的 `CLKSEL_CON(139)`）并放弃 → 依次整字写 `CLKGATE_CON(61)`（写使能加 bit12～14 清 0）、`CLKSEL_CON(138)`、`CLKSEL_CON(139)`、`CLKSEL_CON(140)`，每个写后回读核对，不符写一行并放弃（不开 `I2S_EN` 与 `AUDIO_ENABLE`）→ `AUDIO_FIFO_CONTROL` 写 1、忙等 200 µs、写 0 → `AUDIO_FIFO_THR_PASS` 写 128，`AUDIO_FIFO_THR` 写低门限 `0x20`、高门限 `0x160`，`AUDIO_FIFO_MUTE_THR` 写低 `0x8`、高 `0x178` → `AUDIO_PROC_CONFIG0` 的 `I2S_EN` 置 1（读改写）→ `GLOBAL_SWENABLE` 的 `AUDIO_ENABLE` 置 1（读改写）。微调轮询期间发生重设（上溢、下溢或采样率换档）时只重做时钟四笔与 FIFO 初始化，重做的计划不通过判定或时钟回读不符时关音频；微调的计划不通过判定时不写 `CLKSEL_CON(139)`，同样关音频。
- 写时钟之前的计划判定（`hrx_calc_aud.h` 的 `HrxAudClkPlanCheck`）。`CLKSEL_CON(139)` 不带写使能，写入后没有回滚，因此在写之前判定。判定次序：
  1. AUPLL 频率在 37 MHz～4 294 967 295 Hz 内。下限取厂商时钟驱动的 `RK3588_PLL_FOUT_MIN`（`ext-src/rockchip-kernel-6.1-mpp/drivers/clk/rockchip/clk-pll.c`）；上限是 32 位最大值，因为 AUPLL 频率的缓存与诊断出参都是 32 位（厂商上限 4500 MHz）。`AUPLL_CON1` 的 p 为 0 时公式按厂商驱动取父时钟 24 MHz，低于下限，判不通过。
  2. 三个固定写值齐全；输入为 0 时的全 0 计划在这一项判不通过。
  3. 分子、分母都不为 0，且分子不大于分母。小数分频的输出 = 输入 × 分子 ÷ 分母（TRM 第一册 CRU 的 Fracdiv）；Linux 通用小数分频驱动在目标不小于父时钟时直接取父时钟（`clk-fractional-divider.c` 的 `clk_fd_round_rate`），不设大于 1 的比值。
- AUPLL 的 m 与 s 超出 TRM 的硬件范围（64 ≤ m ≤ 1023、0 ≤ s ≤ 6）时，频率公式返回 0，表示读数不是有效配置；负小数大于整数部分时同样返回 0，不让无符号减法回绕成很大的频率。这两种读数都在计划判定的第 1 项判不通过。
- 音频字段的变化不改视频的信号代号 `Generation`：设备上下文另设 `AudioGeneration`，每次音频有效性或采样率变化加 1（回调消息的代号用它，见"驱动间接口"）；信号描述的 `AudioPresent` 与 `AudioSampleRate` 持 `SigLock` 随音频状态一起更新。理由：视频读者在代号变化时停 DMA 重开，音频状态的变化不应打断画面。
- 采样率按 `128 × fs = f_TMDS × N ÷ CTS` 求（[HDMI 输出音频的 platform.md](../../../display/audio/platform.md) 的“音频时钟再生（N 与 CTS）”），CTS 与 N 取 ACR 包体的字节 1～3 与 4～6，原始采样率四舍五入到整 Hz。只接受 32、44.1、48 kHz：原始采样率与最近的一档相差不超过该档的 1% 时取该档；88.2 kHz 及以上、离三档都远或 CTS 为 0 求不出时，"音频有效"为 0，日志写出 N、CTS、TMDS 时钟与原始采样率（同一组值只写一次，其后只在该组变化时再写）。理由：EDID 只声明这三种采样率（见"EDID 中的音频声明"），录音端点的格式表也只有这三种；1% 的容差覆盖信号源采样时钟的偏差（IEC 60958-3 Level II 为 ±1000 ppm）与 TMDS 读数 4 kHz 的量化（25 MHz 时约 160 ppm）并留五倍余量，又远小于 44.1 与 48 kHz 之间 8.5% 的间隔。求不出时不改用某个缺省采样率，不猜。
- `CLK_HDMIRX_AUD` 一律走小数分频：源选 AUPLL、整数分频 ÷1（`CLKSEL_CON(138)` 写 bit8 = 1、`[7:0]` = 0）、选择器取小数分频（`CLKSEL_CON(140)` 写 bit0 = 1），三个门控打开（`CLKGATE_CON(61)` bit12～14 清 0）。理由：微调要改分数，整数分频的路径无法微调。AUPLL 的频率由 `AUPLL_CON0`～`CON2` 按厂商时钟驱动的公式计算，不写死 786.432 MHz；分子分母取上限 0xFFFF 内离 目标频率 ÷ AUPLL 频率 最近的分数（`common/ratapprox.h` 的 `RkgRatApprox`，与显示输出的锁相环共用），分子小于 4 且不为 0 时按厂商 `clk_fd_set_rate` 放大：分母为偶数时保持不变（保 50% 占空比），否则分子分母同乘 ceil(4 ÷ 分子)，放大后分母超过 16 位时取 0xFFFF。具体取值与核对写进 [platform.md](platform.md)，由单测覆盖三种采样率与 ±450 ppm 的微调目标。
- 门控与分频只写 `CLK_HDMIRX_AUD` 的字段，用写使能位；`CLKSEL_CON(139)` 不带写使能，分子分母一次 32 位直写。不开关 `PD_VO1` 与共用的父时钟；每个写出处（偏移、位与写值）在 `hdmirx/hrx_regs.h`，由单测锁定。
- 微调是速度式 PI 控制：每 250 ms 读一次水位，偏差 = 水位 − 512（FIFO 初始化后达到门限通过值 128 × 4 项才开始输出，512 就是起步水位）。偏差在 ±16 项的死区内、或水位为 0（没有样本）时保持当前微调量；否则新微调量 = 当前 + 偏差 ÷ 2 + 4 × 两次相邻读数之差（新读数减旧读数），打开或重设后的第一次读数没有可比的旧读数，只加前一项，结果限在 ±1000 ppm。水位高于目标说明本地时钟慢，微调量向正方向走。上溢（`AUDIO_FIFO_STATUS2` bit24）、下溢（bit25）或采样率换档时重设：按当前采样率重做时钟计划与 FIFO 初始化，微调量回 0。理由：死区取一个双声道音频采样包（4 帧、8 项）造成的读数起伏的两倍；上限按 IEC 60958-3 Level II 的 ±1000 ppm；增益按对象模型定（时钟每偏 1 ppm，48 kHz 双声道的水位每 250 ms 漂约 0.024 项），闭环约 20 s 收敛、阻尼比约 0.45，主机单测在 32 kHz 双声道到 48 kHz 八声道的增益范围、±950 ppm 的信号源偏差与 ±16 项的读数起伏下都收敛。`AUDIO_FIFO_STATUS2` 还没有开发板实测读数，接信号源上板后按读数再定死区与增益。
- 微调重算分子分母，一次 32 位写入 `CLKSEL_CON(139)`，不停时钟。理由：按最佳分数逼近与放大，分子分母一起变，只改分子写不进正确的分数；微调不改门控与选择器，时钟通路不变。
- 日志行（`hdmirx: ` 前缀，英文正文；出参与命令见 [reference.md](reference.md)）：

| 行 | 何时 |
|---|---|
| `audio: on: fs <Hz>, target <Hz>, aupll <Hz>, frac num <n> den <d>, actual <Hz>` | 每次打开成功 |
| `audio: off: <原因>` | 每次关闭（离开锁定、DVI 模式、ACR 求不出、收尾） |
| `audio: reset: <overflow\|underflow\|sample rate changed>, fs <Hz> (was <Hz>), aupll <Hz>` | 每次重设 |
| `audio: no standard rate (N <n>, CTS <cts>, TMDS <Hz>, raw <Hz>), audio stays off` | 锁定且 HDMI 模式但 ACR 求不出采样率；同一组只写一次 |
| `audio <what>: access check failed …` | 守卫拒绝（未上电、"能否访问"不通过）；同一原因只写第一次 |
| `audio clock write verify failed: …` / `audio tune write verify failed: …` | 时钟四笔或微调一笔的回读不符；同一原因只写第一次 |

  微调成功不写行（每 250 ms 一次会占满日志），只在 `AUDIO` 属性的出参里留当前 ppm、最近一次微调距今的毫秒数与水位等读数。

## HRX-CAP-AUD-IF 驱动间接口

- 回调对象名：`\Callback\RkHdmiRxAudio`。两个驱动都以 `Create` = TRUE、`AllowMultipleCallbacks` = TRUE、属性 `OBJ_PERMANENT | OBJ_OPENIF | OBJ_CASE_INSENSITIVE` 调用 `ExCreateCallback`，再登记自己的回调，因此加载先后不影响接口。做法与 HDMI 输出音频的接口相同，见 [HDMI 音频](../../../display/audio/design.md)；消息与核对在 `hdmirx/hrx_audio_if.h`，采集驱动一侧在 `hdmirx/hrx_audio.c`，两个工程都包含同一个头。
- 消息：

| 字段 | 含义 |
|---|---|
| `Size`、`Version` | 结构大小（28 字节）与版本（1）；先比这两项再读其余字段，以后的版本只在末尾追加字段 |
| `Type` | 1 = 状态（采集驱动发出）；2 = 请求状态（输入音频驱动发出）；3 = 电平报告（输入音频驱动发出，48 字节，字段与判读见下文"录音端点"的"输入电平"） |
| `Generation` | 采集驱动的音频状态代号，每次变化加 1 |
| `Valid` | 1 = 接收控制器正在输出音频 |
| `SampleRate` | 32000、44100 或 48000；`Valid` 为 0 时为 0 |
| `Channels` | 2 |

- 采集驱动一侧的广播（`hrx_audio.c` 的"驱动间接口"一节）：音频状态每次变化（`HrxAudioPublish`）与设备启动时，把代号、有效与采样率三项拷进一份消息快照，经预先分配的一份系统工作项（IoObject 是驱动对象）在 `PASSIVE_LEVEL` 调 `ExNotifyCallback` 发出。通知不在信号线程的持闸区间发出：持闸区间只更新快照，`ExNotifyCallback` 调到的对方回调在系统工作线程上执行。同一时刻至多一个工作项在排队或执行，发消息期间新置的变化由同一工作项继续发完（中间的变化按最新的一份发出）。设备启动（`HrxAudioIfStart`）时分配工作项、登记回调，并把当前状态强制发一次：输入音频驱动可能在本驱动登记之前就发过"请求状态"，那次没有答复，由这一次更正。
- 输入音频驱动启动时发一次"请求状态"；采集驱动登记的回调先核对 `Size` 与 `Version`，类型 2 时把快照标为待发并排工作项——快照在每次状态变化与设备启动时重建，它就是当前状态，回调不读设备上下文。回调里只读消息与排队，不访问硬件、不等待；本驱动自己广播的状态（类型 1）直接忽略，不认识的类型记一次原因后忽略。
- 收尾次序（停止、移除与关机通知的 `HrxAudioIfShutdown`；调用点在各自收尾序列的最前，照 HDMI 输出音频的设备停止）：
  1. 置停止标志：之后不再排队、不再发送；
  2. 等已排的工作项退出，最多 2 秒（`hdmirx/hrx_calc_sigfsm.h` 的 `HRX_AUDIO_IF_IDLE_WAIT_MS`；例程只发短消息，输入音频驱动的回调只复制消息并排它自己的工作项，正常在毫秒级结束）。退出了就反初始化并释放工作项；到时限仍在执行时写一行原因，工作项与回调对象的引用都保留（例程退出前还会用它们），下一次设备启动复用这份工作项；
  3. 广播 `Valid` = 0 的最后一条（代号取当前值；收尾序列随后关音频，寄存器一侧的"音频无效"不再广播；没关成时输入音频驱动也按无效处理）。这一条不经过工作项。第 2 步超时、工作项仍在执行时，它手上那一条可能晚于这一条到达输入音频驱动；
  4. `ExUnregisterCallback` 注销登记（它只等本驱动回调例程正在进行的调用，与工作项无关）；工作项已退出时再 `ObDereferenceObject` 释放对象引用。

  注销之后输入音频驱动的"请求状态"得不到应答，按基本播放工作；下一次设备启动重新分配工作项并登记。进入 D3 不注销：流随"音频无效"的广播静音，回到 D0 后恢复。
- 回调在 `PASSIVE_LEVEL` 调用；收到消息的一方只复制消息并排工作项，不在回调中访问硬件。
- 日志行（`hdmirx: ` 前缀，英文正文）：

| 行 | 何时 |
|---|---|
| `audio: if: callback \Callback\RkHdmiRxAudio registered for status and query` | 每次设备启动登记成功 |
| `audio: if: status sent: generation <代号>, valid <0 或 1>, fs <Hz>, channels 2` | 每次广播 |
| `audio: if: query received, the current status is broadcast` | 每次收到"请求状态" |
| `audio: if: shutdown: valid 0 broadcast, the callback registration is removed` | 每次收尾（停止、移除、关机通知） |
| `audio: if: shutdown: the status work item <指针> is still running 2000 ms after the stop (wait status 0x…); the work item and the callback object reference are kept, …`（E 级） | 收尾等工作项空闲超过 2 秒：工作项与对象引用保留，其后仍然广播 `Valid` = 0 并注销 |
| `audio: if: refuse …: message <指针> …`（指针为空那行不写指针；同一原因只写第一次，其后计数，进 STATE 的拒绝表） | 消息指针为空、`Size` 小于 28、`Version` 不是 1，或类型不是 1、2 |
| `audio: if: create: callback object … cannot be created (status 0x…)` / `audio: if: register: … cannot be registered`（同一原因只写第一次） | 对象建立或登记失败：广播停发，状态留在快照里，下一次状态变化再试 |
| `audio: if: no work item: …`（同一原因只写第一次） | 工作项分配失败或 DriverEntry 没有交来驱动对象：状态留在快照里，下一次设备启动再发 |

## HRX-CAP-AUD-I2S I2S7 接收

### HRXA 节点

```
Device (HRXA)
{
  Name (_HID, "RKCP3009")
  Name (_UID, 0)
  Name (_CCA, 0)
  Method (_STA) { Return (0xF) }
  Name (_CRS, ResourceTemplate ()
  {
    Memory32Fixed (ReadWrite, 0xFDDF8000, 0x00001000)
    Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 219 }
  })
  Name (_DSD, Package ()
  {
    ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
    Package ()
    {
      Package () { "rockchip,dma", "DMA2" },
      Package () { "rockchip,rx", 21 },
    }
  })
  Method (_DEP, 0, NotSerialized)
  {
    If (CondRefOf (\_SB.DMA2))
    {
      Return (Package () { \_SB.DMA2 })
    }

    Local0 = Zero
    Return (Package (Local0) {})
  }
}
```

- `_DSD` 的两个键与固件 I2S 节点的写法相同，`pl330dma` 的使用者按它打开 `\DosDevices\DMA2`，见 [platform.md](platform.md)。写方法式 `_DEP` 依赖 `\_SB.DMA2`，与同一张表的 `I2H0`、`I2H1` 相同：驱动的启动路径要打开 `\DosDevices\DMA2` 取 `pl330dma` 的接口，需要 `pl330dma` 先启动，依赖顺序交给 ACPI；固件的 I2S 节点同样写 `_DEP`。写成 `Name` 数据对象时这个名字在表载入时就要解析，固件没有 `DMA2` 时整表能否载入没有参考，因此只在 `CondRefOf` 成立的分支里解析它，固件没有该设备时返回空包。`HRX0` 不写 `_DEP` 的理由（资源源是 GPIO 的字符串引用，启动路径不打开其他设备）对 `HRXA` 不成立。
- 硬件 ID 不用 `RKCP3003`：用 `RKCP3003` 时社区的 `rk3xi2sbus` 会绑定它并枚举 `csaudiork3x` 的子设备，而 `csaudiork3x` 只支持主模式与 48 kHz。

### 输入音频驱动

- 设备：`ACPI\RKCP3009`，驱动 `rk3588hdmirxaud.sys`。
- 框架与启动次序（`hdmirxaud/aud_driver.c`；写法照 ACX 样例 AudioCodec）：DriverEntry 建日志、记下端点工作项用的驱动对象、`WdfDriverCreate`、`AcxDriverInitialize`；`EvtDeviceAdd` 依次 `ACX_DEVICEINIT_CONFIG_INIT` 与 `AcxDeviceInitInitialize`（配置结构必须先由 INIT 宏填 `Size` 与缺省值；返回值带 `_Must_inspect_result_`，失败写一行并使设备添加失败）、设 PnP 电源回调、给 `IRP_MJ_SHUTDOWN` 登记 WDM 预处理回调（见下文日志一条的"关机通知"）、`WdfDeviceCreate`、设备状态置为可停用（见下一条）、`AcxDeviceInitialize`。PrepareHardware 的次序：解析资源与 `_DSD` → 建端点工作项并清空上一会话残留的 `AudIfLast` → 建/开驱动间回调并发"请求状态" → I2S7 与 DMA 的准备 → 建录音电路（见"录音端点"）→ 调试开关 `RxSelfTest` 的自测（持 `EpApplyMutex`）→ 再排一次端点工作项（回调先于电路登记，电路建成之前到达的状态在这一次应用到格式列表，见"格式列表跟随输入"）→ 登记关机通知（`IoRegisterShutdownNotification`，见日志一条）；ReleaseHardware 先收端点工作项（置停止标志并等它空闲，最多 2 秒：工作项例程读主机引脚后调 ACX 的通知 API，须先空闲再删电路；其后到达的状态经停止标志静默丢弃），再移除录音电路、持 `EpApplyMutex` 停接收与 DMA 并解除映射（见下文"工作项保留之后的寄存器访问"）、注销回调、撤销关机通知的登记，最后停日志落盘。PrepareHardware 仅建立映射、不访问 I2S7（调试开关 `RxSelfTest` 为 1 时的自测除外，自测失败不影响启动），也不依赖信号源：未接信号源或尚未收到首条驱动间状态消息时设备仍然正常启动，录音端点的插孔恒报告已连接，端点直接处于活动状态（`DEVICE_STATE_ACTIVE`）。
- 设备可停用（`hdmirxaud/aud_driver.c`）：`EvtDeviceAdd` 里 `WdfDeviceSetDeviceState` 把 `WDF_DEVICE_STATE.NotDisableable` 显式置 `WdfFalse`。`WdfUseDefault` 的含义是采用栈里下层驱动给的值（[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/wdfdevice/ns-wdfdevice-_wdf_device_state]："A value of WdfUseDefault indicates the framework will use the value that was provided by a lower driver in the stack"），而下层（ACPI 的 PDO）对本设备报 `PNP_DEVICE_NOT_DISABLEABLE`：开发板实测总包 30.0.1121.151 上本设备的 `DevNodeStatus` 为 `0x0180000A`（没有 `DN_DISABLEABLE 0x2000`），`pnputil /disable-device` 报 "Cannot disable critical system device"。同一 SSDT 的采集设备 `RKCP3008` 同样被下层报为不可停用，采集驱动在 `IRP_MN_QUERY_PNP_DEVICE_STATE` 回来后清掉 `PNP_DEVICE_NOT_DISABLEABLE`，开发板实测 devnode `0x0180200A`、`disableable True`，停用与启用正常（`hdmirx/hrx_driver.c` 的同名处理）。本驱动的停止与移除都走 ReleaseHardware 的收尾序列，因此置可停用；KMDF 的等价做法是 `WdfDeviceSetDeviceState`（框架在处理该 IRP 时应用驱动置的状态），不需要接管 IRP 分派。
- 启动失败后的释放：`EvtDevicePrepareHardware` 返回失败时框架同样调用 `EvtDeviceReleaseHardware`（原文："If the driver's EvtDevicePrepareHardware callback function returns an error status value, the framework calls the driver's EvtDeviceReleaseHardware callback function" [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/wdfdevice/nc-wdfdevice-evt_wdf_device_release_hardware]），此时启动可能停在任何一步。设备上下文由框架清零，每个收尾按自己的"已建成"标记或句柄判空，没有建成的对象不等待、不释放、不解引用：

| 收尾 | 判据 | 没有建成时 |
|---|---|---|
| 端点工作项（`AudStreamReleaseDevice`） | `EpReady`：互斥体、自旋锁与空闲事件已初始化 | 直接返回并写一行。清零的事件不能等待：等待会沿为 NULL 的等待链表指针访问地址 0 |
| 录音电路（`AudCircuitReleaseHardware`） | `Circuit` 非空 | 跳过 |
| I2S7 与 DMA（`AudStreamReleaseI2s` 持 `EpApplyMutex` 调 `AudI2sHardwareRelease`） | 三处映射各自非空；停接收另看 `I2sRunning`；`EpReady` 为 FALSE 时不取互斥体 | 跳过；清零的自旋锁即未持有状态，可直接读 `I2sRunning` |
| 驱动间回调（`AudAudioIfStop`） | 登记句柄非空（锁在 `EvtDeviceAdd` 里初始化） | 跳过 |
| 关机通知（`AudEvtReleaseHardware` 里的 `IoUnregisterShutdownNotification`） | `ShutdownRegistered` 为 TRUE（`PrepareHardware` 末尾登记成功） | 跳过 |
| 日志落盘（`AudLogDetachDevice`） | 落盘工作项非空 | 跳过 |

- 日志收尾的时限：`AudLogDetachDevice` 等落盘工作项执行完最多 2 秒（`aud_calc.h` 的 `AUD_LOG_DETACH_WAIT_MS`），落盘互斥体最多等 1 秒（`AUD_LOG_FILE_MUTEX_WAIT_MS`，`AudFlushWorker` 与 `AudLogDetachDevice` 都按它）；取值与采集驱动的日志相同。工作项到时限仍在队或运行（卡在文件写入里）时写一行 `log: detach: the flush work item … is still queued or running … ms after the stop (limit 2000 ms, …); it is kept (leaked), …`，工作项不释放、不再同步落盘与关文件，文件句柄留给持有者，下一次 PrepareHardware 另建工作项；互斥体等不到时此次落盘跳过，行留在内存环里。
- 收尾等待的时限：等端点工作项空闲最多 2 秒（`aud_calc.h` 的 `AUD_EP_IDLE_WAIT_MS`；例程只做通知与一次模式应用，最长的一步是开始接收后的 50 ms 等待）。到时限仍在执行时写一行原因、保留工作项，收尾继续；工作项从排队起持有设备对象的一份引用、空闲时释放，设备被删除时设备上下文也留到例程结束（框架在最后一份引用释放时才销毁对象的内存，[SDK: wdf/kmdf/1.31/wdfobject.h:111-114]）。保留下来的工作项在下一次收尾或设备启动时再收；那时仍在执行，则这一次设备启动失败并写出工作项（不能重新初始化它正在用的锁与事件）。
- 工作项保留之后的寄存器访问：停接收与解除 I2S7、PMU1、CRU 三处映射在 `EpApplyMutex` 内进行（`AudStreamReleaseI2s`，等互斥体最多 2 秒，同为 `AUD_EP_IDLE_WAIT_MS`）。模式应用的各方（引擎回调与工作项）都持同一个互斥体启停接收：工作项在互斥体内先看停止标志，已置位时跳过模式应用；开始接收（`AudI2sStartCommon`）在访问寄存器之前检查三处映射，任一为 NULL 时写一行 `i2s: start: … is not mapped (hardware released) -> STATUS_DEVICE_NOT_READY, …` 并返回，流落到静音时钟。互斥体到时限仍被占用时写一行 `i2s: release: the stream mode lock is still held 2000 ms after the stop; …`，三处映射保留（不解除），占用方此后访问的仍是有效映射。
- 资源与 `_DSD`（PrepareHardware；不合格时写出字段与取值并使设备启动失败）：`_CRS` 恰一块内存（`0xFDDF8000` 长 `0x1000`，I2S7 的寄存器窗口）与恰一个中断；`_DSD` 的 `rockchip,dma` 必须是 `"DMA2"`（I2S7 接在 DMAC2 上，打开 `\DosDevices\DMA2` 用），`rockchip,rx` 必须是 0～31 的整数（PL330 的外设请求上限，HRXA 写 21）。读 `_DSD` 照社区 `rk3xi2sbus` 的做法（`IOCTL_ACPI_EVAL_METHOD_EX`，第一次带只够装头部的缓冲取 `STATUS_BUFFER_OVERFLOW` 与要求的长度，再分配重发）。窗口与请求号记进设备上下文，I2S7 的映射、时钟与 DMA 在 `aud_i2s.c`（见下文的时钟、I2S7 配置与 DMA 三条）。
- `_DSD` 缓冲的判定（`hdmirxaud/aud_calc.h` 的纯函数 `AudCalcParseDsd`，主机单测以开发板上收到的缓冲核对；布局常量在 `aud_driver.c` 以 `C_ASSERT` 与 `acpiioct.h` 核对）。次序照社区 `acpiutil.cpp` 的 `AcpiParseDsdAsDeviceProperties` 与 `AcpiDevicePropertiesQueryValue`：
  1. 头：签名 `'BoeA'`，`Length`（含 12 字节的头）不小于头、不大于分配的缓冲；解析只到 `Length` 为止；
  2. 顶层恰两个参数：16 字节的 UUID 缓冲（`daffd814-6eba-4d8c-8a91-bc9bbf4aa301`）与属性包；
  3. 属性包的每个成员是包，第一个元素是带结尾 0 的字符串键，第二个元素是值，都落在成员包之内；参数一律按 `4 + max(4, DataLength)` 字节紧排（`ACPI_METHOD_ARGUMENT_LENGTH`）；
  4. `rockchip,dma` 的值是字符串 `"DMA2"`（`DataLength` 5，含结尾 0）；
  5. `rockchip,rx` 的值是整数，`DataLength` 为 4 或 8（ACPI 2.0 起表里的整数为 64 位，开发板上 ACPI.sys 交来 8 字节）；8 字节时取值超出 32 位写出原值拒绝；再核对小于 32；
  6. 两个键都在。未知的键跳过；同一个键出现多次时取第一次。
- 驱动间回调（见上文"HRX-CAP-AUD-IF 驱动间接口"）：PrepareHardware 先在 `AudStreamPrepareDevice`（`hdmirxaud/aud_stream.c`）中将 `AudIfLast` 清零，随后在 `AudAudioIfStart`（`hdmirxaud/aud_driver.c`）建/开回调对象（与采集驱动同一组参数）、登记回调，并发一次类型 2 的"请求状态"；收到的类型 1 状态消息核对 `Size` 与 `Version` 后存进 `AudIfLast`、写一行 `audif: status: …` 日志并排端点工作项，本驱动自己发出的查询与电平报告（类型 2 与 3 经同一对象回到自己）忽略；回调中仅复制消息，不访问硬件、不等待。采集驱动正常停止、移除或关机时，`HrxAudioIfShutdown`（`hdmirx/hrx_audio.c`）在注销前广播 `Valid` = 0，本驱动随之将正在运行的录音流切入静音时钟；若本驱动停用期间采集驱动已停用，本驱动再次启动时因 `AudIfLast` 已清零且查询无应答，保持 `Valid` = 0。限制：`\Callback\RkHdmiRxAudio` 无心跳机制；当本驱动运行期间采集驱动未执行 `HrxAudioIfShutdown` 即异常消失且此前 `AudIfLast.Valid` 为 1 时，`AudIfLast` 保留最后一次状态——若 `PD_VO1` 已下电，`AudI2sStartOwned` 在访问前提检查处失败并转入静音时钟；若 `PD_VO1` 仍上电，从模式 I2S7 因无外部位时钟不推进 DMA 写位置，直到采集驱动重新启动并广播状态或本设备重启。ReleaseHardware 注销并释放对象引用；PrepareHardware 失败时框架仍调用 ReleaseHardware，两个释放函数均可重复调用。
- 时钟、复位与访问前提（`aud_i2s.c`）：PMU1 与 CRU 自映射（`_CRS` 只带 I2S7 的窗口；PMU1 只读、CRU 读写）。访问 I2S7 之前判定四项，判定照采集驱动 `hrx_calc_pwr.h` 的 `HrxCheckPdVo1` 与 `HrxCheckParents` 中对应两项另写（不共用源文件）：`PD_VO1` 已请求上电（PMU1 `0x150` bit3 = 0）、已上电（`0x290` bit18 = 1）、`HCLK_VO1` 的根门与本门已打开（`CLKGATE_CON(59)` bit2、bit9 = 0）。任一项不满足时写出寄存器、位与读数（同一原因只写第一次），不访问 I2S7，本次启动失败。前提通过后写 CRU：整字直写 `CLKGATE_CON(60)`（写使能加 bit0、bit3 清 0，开门控）与 `SOFTRST_CON(60)`（写使能加 bit0、bit3 清 0，撤销复位），不读改写，不开关 `PD_VO1` 与共用的父时钟；门控与复位保持已开，停止时不再关闭（重开的写是幂等的）。写 CRU 与 I2S7 之前把日志落盘。停止接收之前同样判定：三处映射都在、上述四项满足，另加 I2S7 自己的 HCLK 门已打开（`CLKGATE_CON(60)` bit0 = 0）与 HCLK 域复位已撤销（`SOFTRST_CON(60)` bit0 = 0）——I2S7 的寄存器经 `hclk_i2s7_8ch` 访问，它的父时钟是 `hclk_vo1` [参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2322-2323][参考: ext-src/linux-mainline-video/drivers/clk/rockchip/clk-rk3588.c:2441]，做法照只读寄存器驱动对 I2S 窗口的核对（VO1 的公共项加本控制器自己的 HCLK 门与 HCLK 复位）。任一项不满足时不读写 I2S7（不清 `RDE`、`RXS`，不清 FIFO），写出寄存器、位与读数，注销通知、停并释放 DMA 通道、释放自分配的缓冲与软件状态照样做；下一次开始接收重写这些寄存器并清 FIFO。
- I2S7 配置与次序（`aud_i2s.c` 的 `AudI2sStart`，照厂商 `rockchip_i2s_tdm.c` 的 `set_fmt`、`hw_params` 与 `trigger`）：停接收（`I2S_XFER` bit1 清 0，`I2S_CKR` 的说明要求 XFER 的位为 0 时才可写；等 150 µs）→ 从模式（`I2S_CKR` 的 `MSS` 置 1）→ 标准 I2S、2 声道、有效位 16（`I2S_RXCR` 的格式位组合掩码清 0 后写 `VDW` = 15）→ 清接收 FIFO（`I2S_CLR` bit1，自清位；从模式下没有位时钟时清不掉，照厂商 `rockchip_i2s_tdm_clear` 的方案 B：临时把 `MSS` 切主模式清一次、自清位回 0 后切回从模式，只动 I2S 自己的寄存器）→ 提交 DMA（见下一条）→ 接收 DMA 请求与门限（`I2S_DMACR`：`RDE` 置 1，`RDL` 写字段 7、即水线 8 字；厂商不写 `RDL`，运行值为 probe 缺省的水线 16 字，本驱动的取舍见 [platform.md](platform.md)）→ 开始接收（`I2S_XFER` bit1 置 1）→ 等 50 ms（厂商设备树 `rockchip,i2s-rx-wait-time-ms` 的参考值）。停止按厂商 `stop` 的次序：`RDE` 先清、`I2S_XFER` bit1 后清、等 150 µs，再停 DMA 并清 FIFO。从模式与 MCLK 的结论（接收的数据路径由外来的位时钟驱动，本端 MCLK 的频率不参与接收）见 [platform.md](platform.md)。
- DMA：接口声明照 `audio\Rockchip-Windows-Drivers\drivers\include\pl330dma.h` 另写进 `aud.h`（不包含社区树的头），GUID 同值；`\DosDevices\<rockchip,dma>` 开 WDF 目标、`WdfIoTargetQueryForInterface` 取 `GUID_PL330DMA_INTERFACE_STANDARD` 后关闭目标（写法照 `csaudiork3x` 的 `connectDMA`，接口按值拷进设备上下文）。`GetChannel(请求号 21)` 取通道（补丁版 `pl330dma`：请求号不小于通道数时取第一个空闲通道）；循环缓冲用 `MmAllocateContiguousNodeMemory`（4 GB 以下——PL330 的传输程序用 32 位地址、`PAGE_READWRITE | PAGE_NOCACHE`，与 `csaudiork3x` 的 `MmNonCached` 相同）；`SubmitAudioDMA(fromDevice = TRUE, src = I2S7 窗口 + 0x28（`I2S_RXDR`）, dst = 缓冲物理地址, len = 缓冲字节数, periodLen = 一包字节数)` 一次提交永远循环；`RegisterNotificationCallback` 收周期通知（`pl330dma` 的 DPC 上调用，DISPATCH_LEVEL，只计数并转发录音流安装的回调，不访问硬件、不等待）。中途失败回滚已分配的资源（注销通知、停并释放通道、释放缓冲）。提供给录音端点的接口：`AudI2sStartOwned`（用录音流自有的循环缓冲开始接收——流在生命期内复用这块内存，停止时不释放，由流销毁时释放；自测开关的 `AudI2sStart` 仍自分配）、停止、读当前写位置（`GetThreadRegisters` 的 `da` 换算成环内的字节偏移，换算与判定次序在 `aud_calc.h` 的 `AudCalcDmaWritePos`：目的地址等于"基址 + 环长"的环尾按 0 算——永久循环回到开头重新装入 `DAR` 之前，目的地址正好是环尾；不在 `[基址, 基址 + 环长]` 之内时不报位置，回 `FALSE` 并按同一原因只写一次 `i2s: write position: DMA destination 0x… is outside the ring (base 0x…, … bytes) -> no position this time`，周期通知跳过这一次、下一次按真实位置补交）、安装周期回调。
- 调试开关 `RxSelfTest`（注册表 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirxaud\Parameters\RxSelfTest`，REG_DWORD，缺省 0）：为 1 时设备启动后以固定缓冲接收 2 秒（384 000 字节、两包，按 48 kHz 立体声 16 位的 2 秒给；此时流的采样率还没有），日志写出 DMA 位置前进的字节数、周期通知数与缓冲非零样本数，然后停止。自测失败只写日志，设备启动仍然成功。用途：在录音端点完成之前单独验证 I2S7 与 DMA。自测持 `EpApplyMutex` 进行（`hdmirxaud/aud_stream.c` 的 `AudStreamSelfTest`）：端点工作项的短时接收自检（见"输入电平"）同样要开 I2S7，`AudI2sStartCommon` 的"已在跑"判定不是原子的，两方同时开始会重复配置。
- 日志（`aud_log.c`，照 `hdmirx/hrx_log.c` 另写的精简版，两个工程不共用源文件）：64 KB 内存环 + 工作项落盘（`CriticalWorkQueue`）到 `C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log`（与采集驱动的日志同目录，目录由 `install-resident.ps1` 建），行以 `hdmirxaud: ` 开头、英文正文；4 MB 轮转成 `.1`，改名失败接着写原文件、再试间隔 1 MB；被环覆盖未落盘的部分补一行 `overwritten` 记号。写 I2S7 与 CRU 之前同步落盘（`AudLogPersist`，I2S7 的驱动代码用）。系统关机时停文件 I/O 分两步。第一步是关机通知（`IRP_MJ_SHUTDOWN`）：`EvtDeviceAdd` 在 `WdfDeviceCreate` 之前用 `WdfDeviceInitAssignWdmIrpPreprocessCallback` 给 `IRP_MJ_SHUTDOWN` 登记 WDM 预处理回调 `AudEvtWdmIrpPreprocessShutdown`（框架填写驱动的派发表，本驱动不改 `DriverObject->MajorFunction`）[SDK: wdf/kmdf/1.31/wdfdevice.h:1727-1737,3536]，登记失败只写一行原因、设备照常添加；`EvtDevicePrepareHardware` 在成功路径的末尾调 `IoRegisterShutdownNotification(WdfDeviceWdmGetDeviceObject(device))` [SDK: wdf/kmdf/1.31/wdfdevice.h:2137] 登记一次（设备上下文的 `ShutdownRegistered` 防重复；失败只写一行原因、设备照常启动），`EvtDeviceReleaseHardware` 撤销登记。系统关机或重启时，I/O 管理器在文件系统关闭与各设备进入 D3 之前发出 `IRP_MJ_SHUTDOWN`（与采集驱动 `HrxDispatchShutdown` 的注释同此）：回调在关机线程上以 PASSIVE 写一行 `shutdown notification: the log file is flushed and closed; later lines stay in the memory ring`，调 `AudLogStopFile(1)` 把内存环里尚未落盘的行同步写进文件并关文件，然后自己完成请求（`STATUS_SUCCESS`），不交给框架；此后不再打开、写入文件，也不再排落盘工作项。日志文件跨开机追加，因此下一次开机后文件里上一次开机的最后一行就是这一行。第二步是最后的处理：设备离开 D0 的回调（`aud_driver.c` 的 `AudEvtD0Exit`，登记与取系统电源动作的写法照 ACX 样例 `AudioCodec` 的 `Codec_EvtDeviceD0Exit` [参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/AudioCodec/Driver/Device.cpp:142,326-336]）在 `WdfDeviceGetSystemPowerAction` 为 `PowerActionShutdown`、`PowerActionShutdownReset` 或 `PowerActionShutdownOff` 时写一行 `d0 exit: target state N for a system shutdown (power action N); the log file is no longer written` 并调 `AudLogStopFile(0)`：只置位、不碰文件（这一刻文件系统可能已经关闭 [推断]，与采集驱动在系统关机的进入 D3 时的处理相同），行只进内存环与内核调试输出。离开 D0 与关机通知的先后由框架与 I/O 管理器决定，开发板上没有读数：关机通知先到时文件已关，`d0 exit:` 那一行不落盘；预处理或登记失败时只有它停文件 I/O，输入音频日志里上一次开机的最后一行停在此前已落盘的一行。其余的离开 D0 不做任何事。拒绝与失败写对象、字段与取值，同一原因只写第一次（`AudLogRejectOnce`），其后只计数。日志行（英文正文）：

| 行 | 何时 |
|---|---|
| `add device: device state NotDisableable = WdfFalse (disable allowed)` | `WdfDeviceCreate` 之后把设备状态置为可停用（见"设备可停用"一条） |
| `add device: AcxDeviceInitInitialize -> 0x<状态>`（同类的 `WdfDeviceCreate`、`AcxDeviceInitialize` 行） | 设备添加的对应一步失败（设备添加失败） |
| `prepare: memory 0xFDDF8000+0x1000 (I2S7 window), interrupt vector <v>` | 每次解析资源成功 |
| `prepare: … not qualified … -> STATUS_DEVICE_CONFIGURATION_ERROR`、`prepare: memory window is <基址>+<长度>, want 0xFDDF8000+0x1000 … -> STATUS_DEVICE_CONFIGURATION_ERROR` | 资源不合格（写出字段与取值；设备启动失败） |
| `prepare: _DSD not evaluated (status 0x<状态>, method "_DSD") -> …` | `_DSD` 求值失败（设备启动失败） |
| `prepare: _DSD output header …`、`… has <n> argument(s) …`、`… first argument at offset <n> …`、`… second argument at offset <n> …`、`… property argument at offset <n> is malformed …`、`… rockchip,dma = "<值>" (type <t>, length <n>) …`、`… rockchip,rx is not an integer (type <t>, length <n> …)`、`… rockchip,rx = 0x<原值> (8-byte integer) does not fit in 32 bits …`、`… rockchip,rx = <n> (<n>-byte integer), want an integer below 32 …`、`… key missing …`（均以 `-> STATUS_DEVICE_CONFIGURATION_ERROR` 结尾） | `_DSD` 缓冲不合格，依判定次序的第 1～6 条（写出参数在缓冲内的偏移、类型、长度与取值；设备启动失败） |
| `release hardware` 与 `release hardware done` | 每次释放硬件的开始与结束（启动失败后同样写出），收尾各步的行在两者之间 |
| `shutdown notification: the log file is flushed and closed; later lines stay in the memory ring` | 收到关机通知（`IRP_MJ_SHUTDOWN`）：这一行之前的行全部写进文件后关文件，此后只有内存环 |
| `add device: WdfDeviceInitAssignWdmIrpPreprocessCallback for IRP_MJ_SHUTDOWN -> 0x<状态>; the shutdown line stays in the memory ring` | 设备添加时 `IRP_MJ_SHUTDOWN` 的预处理登记失败（设备正常添加，关机时只走离开 D0 的最后的处理） |
| `prepare: IoRegisterShutdownNotification for IRP_MJ_SHUTDOWN -> 0x<状态>; the shutdown line stays in the memory ring` | `PrepareHardware` 末尾登记关机通知失败（设备正常启动，只走离开 D0 的最后的处理） |
| `d0 exit: target state <n> for a system shutdown (power action <n>); the log file is no longer written` | 系统关机的离开 D0（最后的处理；关机通知先到时这一行只进内存环） |
| `prepare: _DSD rockchip,dma = "DMA2", rockchip,rx = 21 (<4 或 8>-byte integer)` | 每次读 `_DSD` 成功（开发板上为 8 字节） |
| `audif: callback \Callback\RkHdmiRxAudio registered (create + register)` | 每次设备启动登记成功 |
| `audif: query sent (type 2), waiting for the capture driver's status broadcast` | 每次启动发"请求状态" |
| `audif: status: generation <代号>, valid <0 或 1>, fs <Hz>, channels 2 (messages <n>)` | 每次收到状态消息 |
| `audif: callback refuse …`（同一原因只写第一次，其后计数） | 消息指针为空、`Size` 小于 28、`Version` 不是 1，或类型不是 1、2、3 |
| `audif: callback \Callback\RkHdmiRxAudio unregistered (release hardware)` | 每次释放硬件（收尾） |

I2S7 与 DMA 的日志行（同一表，`aud_i2s.c`）：

| 行 | 何时 |
|---|---|
| `i2s: prepare: PMU1 0xFD8D8000 and CRU 0xFD7C0000 mapped (PMU1 read-only), I2S7 window 0xFDDF8000+0x1000 mapped`（开关为 1 时行尾另加 `, RxSelfTest = 1`） | 每次设备启动映射成功 |
| `i2s: prepare: pl330dma interface ready on \DosDevices\<名> (request <n>)` | 每次取 DMA 接口成功 |
| `i2s: cru: CLKGATE_CON(60) and SOFTRST_CON(60) wrote 0x00090000 (gate bits 0 and 3 open, reset bits 0 and 3 released)` | 每次开始接收的 CRU 两笔写之后 |
| `i2s: start: buffer <n> bytes, period <n> bytes, request <n>, receive on (I2S_XFER bit1 = 1)` | 每次开始接收成功 |
| `i2s: stop: receive off, channel freed, buffer released`（录音流的自有缓冲为 `…, the stream-owned buffer is kept`） | 每次停止成功 |
| `i2s: stop: I2S7 registers not accessed (access check failed), channel freed, …` | 停止时访问判定不通过：I2S7 的寄存器没有读写，通道与软件状态照样收回；原因见同一时刻的 `i2s: access check failed …` 或 `i2s: stop: a mapping is missing …` |
| `i2s: self-test: RxSelfTest = 1, receiving 2000 ms (buffer 384000 bytes, period 192000 bytes)` 与 `i2s: self-test: 2000 ms: dma position advanced <n> bytes (<n> period notification(s)), <n> nonzero samples of <n>` | 调试开关为 1 时设备启动后的自测（开始与结论各一行） |
| `i2s: access check failed: PMU1 … / CLKGATE_CON(59) … / CLKGATE_CON(60) … / SOFTRST_CON(60) …`（同一原因只写第一次，其后计数） | 访问前提不满足（PD_VO1 请求下电或未上电、HCLK_VO1 的根门或本门关；停止时另有 HCLK_I2S7_8CH 门关、SRST_H_I2S7_8CH 未撤销）：写出寄存器、位与读数，不访问 I2S7；开始接收时本次启动失败，停止时只收回通道与软件状态 |
| `i2s: prepare: mapping failed …` / `… cannot be opened …` / `… cannot be queried …`（对象与状态，`-> device start fails`） | 映射失败、`\DosDevices\<名>` 打不开（`pl330dma` 不在运行）或接口取不到：设备启动失败 |
| `i2s: start: …` 失败行（缓冲分配、`GetChannel`、通知登记、提交 DMA、FIFO 清除；各带对象与取值） | 对应步骤失败：放弃本次启动，已分配的 DMA 资源回滚 |
| `i2s: start: receive is already running, the new request is ignored …` | 运行中再次开始（拒绝，写出已有的缓冲与包长） |
| `i2s: <stop 或 start rollback>: pl330dma FreeChannel(<通道>) returned FALSE …`（同一原因只写第一次，其后计数） | `StopDMA` 之后 `pl330dma` 仍把通道的请求标为运行、拒绝释放（通道留在 `pl330dma` 一侧） |
| `i2s: write position: DMA destination 0x<地址> is outside the ring (base 0x<基址>, <n> bytes) -> no position this time`（同一原因只写第一次，其后计数） | 读写位置时 PL330 的目的地址不在 `[基址, 基址 + 环长]` 之内（通道没在跑时读到的 0、越过环尾的地址）：这一次不报位置、回 `FALSE`，周期通知跳过这一次、下一次按真实位置补交 |
| `i2s: release: <n> mapping(s) of PMU1, CRU and the I2S7 window removed` | 释放硬件解除了映射（启动在映射之前失败时没有这一行） |
| `i2s: probe: <ms> ms at <Hz> Hz: ring nonzero <n> of <n> (peak <p>)` | 每次短时接收自检的结论（见"输入电平"）：两次读写位置之间的毫秒数、状态的采样率、缓冲里不为 0 的样本数、样本数与峰值。之前有同一次自检的 `i2s: cru: …`、`i2s: start: buffer 65536 bytes, period 4096 bytes, …`，之后有 `i2s: stop: receive off, channel freed, the stream-owned buffer is kept`（自检的缓冲同样归调用方，停止时不释放） |
| `i2s: probe: stopped early, the recording stream (fs <Hz>) takes the receiver` | 自检期间录音流要开 DMA：自检让路，这一代状态没有自检的报告 |
| `i2s: probe: skipped for generation <代号>, the recording stream is in mode <m> (its own level report covers the input)` | 收到新一代有效状态时已有录音流在 DMA（1）或静音时钟（2）模式 |
| `i2s: probe: receive start failed (status 0x<状态>, generation <代号>, fs <Hz>, buffer 65536 bytes, period 4096 bytes) -> no probe report`（W 级）；`i2s: probe: the 65536-byte buffer cannot be allocated …`（同一原因只写第一次，其后计数） | 自检开始失败：这一代状态不发自检的报告，下一代状态再试；开始接收失败的原因见同一时刻的 `i2s: …` 行 |
| `i2s: probe: the 65536-byte buffer <指针> is still the receive target (…); it is kept, not freed`（E 级） | 自检结束时 I2S 一侧仍以该缓冲为目的：不释放，避免 DMA 写进已释放的内存 |

录音端点的日志行（同一表，`aud_circuit.c` 与 `aud_stream.c`）：

| 行 | 何时 |
|---|---|
| `endpoint: circuit HdmiIn1 added (raw mode formats PCM 2ch 16-bit at 48000, 44100 and 32000 Hz in this order, default 48000 Hz, bridge pin KSNODETYPE_DIGITAL_AUDIO_INTERFACE named {8E6A4C31-5D19-4F3A-9B72-1C4E8A90D2F1}, volume element on the host-bridge path, jack always connected)` | PrepareHardware 电路建立并加入成功 |
| `endpoint: circuit removed (release hardware)` | ReleaseHardware 移除电路（ACX 随之删除电路） |
| `endpoint: AcxDeviceRemoveCircuit failed (status 0x<状态>, circuit <指针>); …`（E 级） | 移除电路失败：句柄照样清掉，电路随设备对象删除 |
| `endpoint: <对象> cannot be created …`、`endpoint: AcxCircuitCreate failed …`、`endpoint: AcxCircuitAddElements failed …`、`endpoint: AcxDeviceAddCircuit failed …`（`-> device start fails`） | 建电路的对应一步失败（写出状态；已建的对象随电路删除，设备启动失败） |
| `endpoint: volume level set: channel <声道>, <dB> dB (<电平> units of 0x10000)` | 系统或应用经音量元素设置电平（全声道号回声道 0 的电平） |
| `endpoint: volume assign/retrieve level for channel <声道> is out of the element's 2 channels -> STATUS_INVALID_PARAMETER`（同一原因只写第一次，其后计数） | 音量属性带了 0、1 与全声道号（0xFFFFFFFF）之外的声道号（写出取值，拒绝） |
| `endpoint: pin data format set: <Hz>, 16 bit, 2 channels` | 引擎把设备/混合格式设为格式表之内 |
| `endpoint: pin data format refuse …`（同一原因只写第一次，其后计数） | 引擎设置的格式不在格式表内（写出取值，拒绝） |
| `endpoint: pin data format <Hz> Hz, 16 bit, 2 channels is not in the current list (list mask 0x<掩码>: <列表>; the list follows the input) -> STATUS_NOT_SUPPORTED`（同一原因只写第一次，其后计数） | 引擎设置的格式在格式表内而不在当前列表里（写出字段、取值与当前列表，拒绝；见"格式列表跟随输入"） |
| `endpoint: format list follows the input: <Hz> Hz only (was <列表>)`，`<列表>` 形如 `48000/44100/32000 Hz, default 48000 Hz` | 收到有效状态，主机引脚的 raw 列表改成只有输入的采样率、缺省也是它（每次改列表一行；`Valid` = 0 与同一采样率不写） |
| `endpoint: format list: AcxDataFormatList<Add\|Remove\|AssignDefault>DataFormat(<Hz> Hz) failed (status 0x<状态>)`（E 级），随后 `endpoint: format list: wanted <Hz> Hz only, the list now holds <列表> (was <列表>)`（W 级） | 成组修改列表时有一步失败：写出失败的 DDI、采样率与状态，再写想要的与实际的列表 |
| `endpoint: format list: input fs <Hz> Hz (valid 1) is not one of 48000/44100/32000; the list is kept (mask 0x<掩码>, default <Hz> Hz)`、`endpoint: format list: the host pin <指针> has no raw data format list; …`（同一原因只写第一次，其后计数） | 有效状态的采样率不在格式表内；主机引脚取不到 raw 列表：列表不动 |
| `endpoint: format change: stream <Hz>, input <Hz> -> the engine is asked to renegotiate` | 流在收而采样率不同；同一采样率只发一次 |
| `stream: level: the last <ms> ms: i2s7 ring nonzero <n> of <n> (peak <p>), packets to ACX nonzero <n> of <n> (peak <p>) -> <判读>`，`<判读>` 为 `digital silence from the receiver (the I2S7 ring is all zero)`、`the driver zeroed the data (ring nonzero, packets zero)`、`sound` 或 `no samples (the DMA position did not advance)` | 录音流在 DMA 模式，一秒的电平判读与上一份不同（每条流的第一份总写；见"输入电平"） |
| `stream: level: the last <ms> ms: silence clock at <Hz> Hz, packets to ACX are zeros written by the driver (no I2S7 ring was read)` | 录音流在静音时钟，判读与上一份不同（进入静音时钟后的第一份报告） |
| `endpoint: the endpoint work item cannot be allocated …` / `no driver object …`（`-> device start fails`） | 端点工作项建不起来（设备启动失败） |
| `endpoint: no work item …`（同一原因只写第一次，其后计数） | 工作项不在（PrepareHardware 失败后的状态到达），状态留到下一次设备启动 |
| `endpoint: release: the endpoint work item is idle and freed` | 释放硬件时工作项已空闲并释放 |
| `endpoint: release: the endpoint work item was not set up (the device start failed before it), nothing to wait for or free` | 启动在建端点工作项之前失败后的释放硬件 |
| `endpoint: release: the endpoint work item <指针> is still running 2000 ms after the stop (wait status 0x…); …`（E 级） | 释放硬件等工作项空闲超过 2 秒：工作项保留，收尾继续 |
| `i2s: release: the stream mode lock is still held 2000 ms after the stop; PMU1, CRU and the I2S7 window stay mapped …`（E 级） | 释放硬件等模式应用的互斥体超过 2 秒：三处映射保留，本次释放跳过 I2S7 |
| `i2s: start: PMU1 <指针>, CRU <指针> or the I2S7 window <指针> is not mapped (hardware released) -> STATUS_DEVICE_NOT_READY, no register is accessed`（同一原因只写第一次，其后计数） | 映射已解除之后有一方请求开始接收：不访问寄存器，流落到静音时钟 |
| `endpoint: the endpoint work item <指针> of the previous start is still running … -> STATUS_DEVICE_BUSY, device start fails` | 重复启动时上一轮保留的工作项仍在执行：本次设备启动失败 |
| `stream: create: fs <Hz>, 16 bit, 2 channels, 4 bytes per frame, signal processing mode {<GUID>} (the packet size comes with the buffer allocation)` | 引擎建流成功（raw 模式为 `{9E90EA20-B493-4FD1-A1A8-7E1361A956CF}`） |
| `stream: AcxRtStreamCreate failed (status 0x<状态>, fs <Hz>, mode {<GUID 前三段>-...})`（E 级） | 建流失败 |
| `stream: allocate: <n> packet(s) of <n> bytes (requested <n>, fs <Hz>), each in a <n>-byte page-aligned buffer, packet 0 at offset <n>` | 引擎请求包成功（包几何） |
| `stream: allocate: <原因> (packet count <n>, packet size <n> bytes, <n> bytes per frame, fs <Hz>, limit 8388608 bytes) -> STATUS_NOT_SUPPORTED 或 STATUS_INVALID_PARAMETER`（E 级） | 包数不是 1 或 2、帧长为 0、包大小为 0 或超限、包大小不是整帧（拒绝，写出取值） |
| `stream: allocate: packet buffer <i> of <n> bytes cannot be allocated / is not page aligned …`、`the MDL for packet buffer …`、`<n> packet descriptors cannot be allocated …`（E 级） | 包缓冲分配失败（已分配的部分随即释放） |
| `stream: allocate: the previous <n> packet(s) of <n> bytes were not freed by the framework; …`（W 级） | 重复分配：上一组先释放 |
| `stream: free packets: array <指针> (<n> packet(s)) is not the stream's current set <指针>; …`（同一原因只写第一次） | 框架交回的数组已在重复分配时释放：不再释放第二次 |
| `stream: free packets while the stream is in mode <m> (fs <Hz>): the stream is stopped first`（W 级） | 释放包时流仍在运行：先停 |
| `stream: packets freed (<n> packet(s), fs <Hz>)` | 包缓冲释放 |
| `stream: prepare: fs <Hz>, dma ring 16384 bytes at phys 0x<地址>, period 512 bytes; <n> packet(s) of <n> bytes` | PrepareHardware：DMA 环就绪 |
| `stream: prepare: the 16384-byte dma ring cannot be allocated … -> STATUS_INSUFFICIENT_RESOURCES`（E 级） | DMA 环分配失败，流不进入 Pause |
| `stream: run arrives before the packets are allocated (packet count <n>, <n> bytes, buffers <指针> <指针>, wanted mode <m>), …`（同一原因只写第一次） | 引擎在分配包之前 Run（异常次序）：流保持停 |
| `stream: mode: dma started (fs <Hz>, dma ring 16384 bytes, period 512 bytes, start position <n>, stream at <n> bytes, <n> packet(s) of <n> bytes, valid <v>, input fs <Hz>)` | 流运行且状态一致：DMA 开始 |
| `stream: mode: silence clock started (fs <Hz>, <n> packet(s) of <n> bytes, timer <n> ms, stream at <n> bytes, valid <v>, input fs <Hz>)` | 转入静音时钟（Valid 为 0、采样率不符或 DMA 启动失败） |
| `stream: mode: off (paused or released; stream at <n> bytes, <n> packets completed)` | 流暂停或释放：停 DMA 与静音时钟 |
| `stream: dma start failed (status 0x<…>, dma ring 16384 bytes, period 512 bytes) -> the silence clock keeps the stream going` | DMA 启动失败的原因行，随后转入静音时钟 |
| `stream: <n> completed packet(s) were overwritten before the engine took them (…); notifications resume at packet <n>`（同一原因只写第一次） | 完成通知落后、旧包的包槽已被覆盖：跳到仍完整的最新包 |
| `stream: destroy: fs <Hz>, stream at <n> bytes, <n> packets completed`，随后 `stream: destroy: dma ring released` | 流销毁（写出这条流产生过的字节与完成的包，可据此判断引擎的试探建流是否运行过） |
| `stream: destroy: the dma ring <指针> (phys 0x<地址>, 16384 bytes) is still the receive target (…); it is kept, not freed`（E 级） | 销毁时 I2S 一侧仍以该环为目的：不释放，避免 DMA 写进已释放的内存 |

录音端点见上一节。框架用 ACX，开发板的系统带 `Acx01000.sys`，见"设计选择"一节。

### pl330dma 的补丁

- 现状：`pl330dma` 以同一个编号作为通道号与外设请求号，只能分配编号小于通道数（8）的通道。I2S7 的请求号 21 无法分配。
- 补丁：外设请求号小于通道数时，行为不变（HDMI 输出音频的请求号 2、4 仍取第 2、4 号通道）；不小于通道数时，取任一空闲通道，传输程序的 `WFP` 与 `FLUSHP` 使用外设请求号。
- 以 PR 提交社区仓库（Apache-2.0）。补丁合入前，本项目随驱动包分发修改后的 `pl330dma`，修改的文件写明已修改，保留许可证文本。

## HRX-CAP-AUD-EP 录音端点

- 类别与名称：INF 的 `[Aud_Device.NT.Interfaces]` 为 `KSCATEGORY_AUDIO`、`KSCATEGORY_CAPTURE`、`KSCATEGORY_REALTIME` 三个接口写入 `CLSID`、端点适配器名称 `FriendlyName`（`ROCK 5T HDMI Input`）、事件驱动流属性与缺省共享格式 `PKEY_AudioEngine_OEMFormat`（见下面"格式表"一条），引用串 `HdmiIn1` 与电路名一致（与 ACX 样例 `AudioCodec.inf` 的录音接口节一致 `[参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/AudioCodec/Driver/AudioCodec.inf:102-104]`；取值定义在 `hdmirxaud/aud_calc.h` 的 `AUD_CIRCUIT_NAME_ASCII`，主机单测核对 INF 与它一致）。端点生成器按设备接口（含引用串）保存端点的编号与属性存储，描述名只在端点第一次建立时写入（见"端点类型名称"一条）。引用串因此取一个从未用过的值，系统为它建立新端点。设备安装节 `Include = ks.inf, wdmaudio.inf`、`Needs = KS.Registration, WDMAUDIO.Registration`，设备软件键登记 `AssociatedFilters`、`Drivers\wave|midi|mixer\wdmaud.drv`（与 sysvad 样例及同板工作的 `csaudiork3x` 相同 `[参考: ext-src/windows-driver-samples-stream/audio/sysvad/TabletAudioSample/ComponentizedAudioSample.inx:47-66]` `[参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/csaudiork3x.inx:40-58]`；ACX 的 `AudioCodec.inf` 是不带这组登记的最小样例）。电路初始化仅调用 `AcxCircuitInitSetCircuitType(AcxCircuitTypeCapture)`，不调用 `AcxCircuitInitAssignCategories`（与样例 `CaptureCircuit.cpp` 一致 `[参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/Common/CaptureCircuit.cpp:454]`）。当电路包含 `AcxPinTypeSink` 引脚且未覆盖缺省类别集时，`Acx01000.sys` 在 `AcxDeviceAddCircuit` 中自动注册内置的六个设备接口：内部电路接口 `{2c6bb644-e1ae-47f8-9a2b-1d1fa750f2fa}`、`KSCATEGORY_AUDIO`、`KSCATEGORY_RENDER`、`KSCATEGORY_CAPTURE`、`KSCATEGORY_REALTIME` 与 `KSCATEGORY_TOPOLOGY`（开发板实测 `pnputil /enum-interfaces /enabled` 列出这六项）。当调用 `AcxCircuitInitAssignCategories` 且首项不是未公开的内部 GUID `{2c6bb644-e1ae-47f8-9a2b-1d1fa750f2fa}` 时，`AcxDeviceAddCircuit` 返回 `STATUS_INVALID_DEVICE_STATE`。音频端点生成器仅监视 `KSCATEGORY_AUDIO` 并按 KS 引脚数据流方向区分播放与录音 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/audio-endpoint-builder-algorithm.md:18-28]`，因此保留 ACX 缺省类别集，系统仅生成录音端点（开发板实测无播放端点生成）。
- 电路与引脚（`hdmirxaud/aud_circuit.c`，写法参照 ACX 样例 AudioCodec 的 `CaptureCircuit.cpp`）：静态电路在 PrepareHardware 建立、`AcxDeviceAddCircuit` 加入设备（该 DDI 仅能在 `EvtDevicePrepareHardware` 中调用；重复启动时先移除旧电路再重建）。ReleaseHardware 调用 `AcxDeviceRemoveCircuit`：ACX 移除并删除电路，驱动不再调用 `WdfObjectDelete`，仅清空句柄 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-circuits.md:59]`。样例在 `EvtDeviceAdd` 建立电路、PrepareHardware 仅执行加入；本驱动在 PrepareHardware 建立电路，使移除（即删除）之后的再次启动仍有新电路可加入 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-circuits.md:71]`。电路拓扑与样例一致：主机引脚（Source，Communication Sink，类别 `KSCATEGORY_AUDIO`，音频引擎在此建流）→ 音量元素（见下一条）→ 桥引脚（Sink，Communication None，类别 `KSNODETYPE_DIGITAL_AUDIO_INTERFACE`）。
- 音量元素：电路里 `AcxVolumeCreate` 建的一个 `ACXVOLUME`（立体声，0～-96 dB、步进 0.5 dB，初始取中点 -48 dB），电平存元素上下文，设置与读取回调写行；`AcxCircuitAddElements` 挂上电路。这不是可省的装饰：音频端点生成器监视 `KSCATEGORY_AUDIO` 的接口，按桥引脚的类别定端点的形状，并要求从桥引脚到主机引脚有一条路径（[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/audio-endpoint-builder-algorithm.md:18-40] 第 2、4、6 步）；ACX 按加入次序把电路的元素"从电路的请求 sink 引脚连到设备的桥引脚"（[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-summary-of-objects.md:81-83]）。样例的录音电路图（CaptureCircuit.cpp 的 `CodecC_AddStaticCapture`）就是主机引脚 → Volume Node → 桥引脚。开发板实测：电路加入成功、`KSCATEGORY_CAPTURE` 接口也在，而电路没有元素时主机引脚与桥引脚之间没有经元素的连接，端点生成器求不出路径，系统不为本设备生成任何端点（连"不存在"状态的也没有）；补上音量元素后形状与样例逐项一致。
- 桥引脚的类别选 `KSNODETYPE_DIGITAL_AUDIO_INTERFACE`（`{DFF21FE2-F70F-11D0-B917-00A0C9223196}`，定义在 `hdmirxaud/aud_calc.h` 的 `AUD_BRIDGE_PIN_CATEGORY_INIT`，与主机单测共用单一来源 `[SDK: shared/ksmedia.h:333-336]` `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/pin-category-property.md:212-214]`）：当桥引脚类别取 `KSNODETYPE_MICROPHONE` 时，音频端点生成器将端点形态（`EndpointFormFactor`）映射为 `Microphone`（`4`），从系统 `C:\Windows\Inf\ks.inf` 的 `MediaCategories` 读取端点类型描述（`PKEY_Device_DeviceDesc`）为 `"Microphone"`（开发板实测录音端点属性为 `Microphone | ROCK 5T HDMI Input`），并在默认录音设备启发式排序中赋予麦克风优先级 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/default-audio-endpoint-selection.md:270-275]`；当取 `KSNODETYPE_HDMI_INTERFACE` 时，该类别表示连接在显示输出端口上的数字音频显示接收端（`DigitalAudioDisplayDevice`） `[SDK: shared/ksmedia.h:463-466]` `[SDK: um/mmdeviceapi.idl:165-170]` `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/default-audio-endpoint-selection.md:266]`，且 `ks.inf` 的 `MediaCategories` 未登记该 GUID 的名称；当取 `KSNODETYPE_LINE_CONNECTOR` 或 `KSNODETYPE_SPDIF_INTERFACE` 时，分别表示模拟线路输入（`LineLevel`）与同轴或光纤 S/PDIF 接口（`SPDIF`）。因此，桥引脚采用 USB 音频外部终端 `0x0602` 对应的 `KSNODETYPE_DIGITAL_AUDIO_INTERFACE`（与 USB 音频类 HDMI 采集设备一致）：`AudioEndpointBuilder.dll` 将其形态映射为 `UnknownDigitalPassthrough`（`7`），默认录音设备排序中的形态分值为 0（不会在插入信号源时抢占外接耳机或麦克风），`ks.inf` 登记的类型描述为 `"Digital Audio Interface"` `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/friendly-names-for-audio-endpoint-devices.md:21-29]` `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/default-audio-endpoint-selection.md:121-138]`。
- 端点类型名称：桥引脚除类别外另设名称 GUID `{8E6A4C31-5D19-4F3A-9B72-1C4E8A90D2F1}`（`pinCfg.Name`，`hdmirxaud/aud_calc.h` 的 `AUD_BRIDGE_PIN_NAME_INIT`；样例 `CaptureCircuit.cpp` 的 `pinCfg.Name = MicCustomName` 同一做法 `[参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/Common/CaptureCircuit.cpp:552-557]`）。INF 的 `[Aud_Device.AddReg]` 在设备软件键 `HKR\MediaCategories\<名称 GUID>\Name` 与 `HKR\MediaCategories\{DFF21FE2-F70F-11D0-B917-00A0C9223196}\Name` 都登记 `HDMI Input`。`KSPROPERTY_PIN_NAME` 先按 Name、后按 Category 查询；Windows 10 1809 起优先设备软件键，因此此名称只作用于本设备 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/friendly-names-for-audio-endpoint-devices.md:19-29]`。端点属性存储中的 `PKEY_Device_DeviceDesc` 只在端点第一次建立时从这一名称复制并持久保存，之后不随 INF 或引脚名更新 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/friendly-names-for-audio-endpoint-devices.md:70]`：桥引脚曾取 `KSNODETYPE_MICROPHONE` 时建立的旧端点保留描述 `Microphone`（开发板实测：删去端点节点、停用再启用设备后，同一编号的端点重建，描述仍为 `Microphone`）。因此引用串换成新值，新端点的描述为 `HDMI Input`、友好名为 `HDMI Input (ROCK 5T HDMI Input)`；旧端点要在开发板上手工删除，驱动不删除端点。
- 格式表：PCM，2 声道，16 位，48、44.1、32 kHz 三种，设备启动时按此次序加进主机引脚的 raw 模式表，缺省格式为首项 48000（`hdmirxaud/aud_calc.h` 的 `AUD_FORMAT_RATES_INIT`）；收到第一条有效状态后列表跟随输入，只留输入的采样率（见下文"格式列表跟随输入"）。只登记 raw 一个模式，与 ACX 样例相同：ACX 在建引脚时自动建立 raw 模式表，按表代为应答模式、格式、缺省格式、`ProposeDataFormat` 与数据交集，驱动不再实现这些回调 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-data-formats.md:30-95]`；驱动至少支持 raw 或 default 之一即可 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/audio-signal-processing-modes.md:33]`，样例的建流回调也只接受 raw `[参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/Common/CaptureCircuit.cpp:709]`。格式表的次序决定交集与试探时先取哪个格式 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/data-intersection.md:65]`，高质量的 48 kHz 放在首位。INF 另在 `EP\0` 写缺省共享格式 `PKEY_AudioEngine_OEMFormat`（48 字节：`VT_BLOB` 头加 48 kHz 2 声道 16 位的 `WAVEFORMATEXTENSIBLE`，与 `AudCalcBuildOemFormatBlob(48000)` 逐字节相同，主机单测核对）`[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/pkey-audioengine-oemformat.md:10-26]`。引脚的 `EvtAcxPinSetDataFormat` 按 `AudCalcFormatInList` 只接受当前列表里的设备格式，之外的写出字段、取值与当前列表并拒绝。
- 插孔：桥引脚上 `AcxJackCreate` 建立一个插孔，设 `AcxJackConfigJackDetection` 并登记 `EvtAcxJackRetrievePresenceState`（`hdmirxaud/aud_circuit.c` 的 `AudEvtJackRetrievePresence`）。当驱动经 `AcxJackChangeStateNotification` 通知插孔状态变化且检索回调返回未连接（`IsConnected = FALSE`）时 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/acxpin/nf-acxpin-acxjackchangestatenotification.md:45]` `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/acxpin/nc-acxpin-evt_acx_jack_retrieve_presence_state.md:45]`，`AudioEndpointBuilder` 查询 `KSJACK_DESCRIPTION` 的 `IsConnected` 字段并将录音端点置为 `DEVICE_STATE_UNPLUGGED`（`0x8`）`[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/audio-endpoint-builder-algorithm.md:32-38]` `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/dynamic-subdeviceregistration-and-unregistration.md:28,38-40,55,63]` `[SDK: um/mmdeviceapi.h:149-152]`，系统音频引擎随即以 `AUDCLNT_E_DEVICE_INVALIDATED` 作废并销毁该端点上的活动流 `[SDK: um/Audioclient.idl:1814]`（开发板实测：拔掉 HDMI 线收到 `valid 0`、流转入静音时钟约 50 ms 后即被系统暂停并销毁，插回后客户端不再重开流）；此外，若设备启动早于首条驱动间状态消息，返回 `FALSE` 还会使端点先建为 `UNPLUGGED` 再翻为 `ACTIVE`。因此，参照不做插拔下线的音频设备规则与 USB 音频类（UAC）HDMI 采集设备的通行做法 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/jack-description-property.md:61-63]`，只要本输入音频设备在运行（电路已加入设备），`AudEvtJackRetrievePresence` 恒返回 `*IsConnected = TRUE`，端点始终保持 `DEVICE_STATE_ACTIVE`（`0x1`）；`Valid` 变化仅由回调写一行 `audif: status: …` 日志并由 `AudStreamWorker` 切换流的数据源（I2S7 DMA 与静音时钟），不发插孔状态变化通知。连接类型的枚举（ACX 的 `ACX_JACK_CONNECTION_TYPE` 与 KS 的 `EPcxConnectionType` 同表）没有 HDMI 值：HDMI 用 `GeoLocation = AcxGeoLocHDMI` 表达，`ConnectionType` 取数字接口 `AcxConnTypeOtherDigital`（样例的 `AtapiInternal` 是板内 ATAPI 线，不适用）。
- 包缓冲（`hdmirxaud/aud_stream.c` 的 `AudStreamEvtAllocateRtPackets`，写法照样例的 `StreamEngine.cpp`）：引擎在 `EvtAcxStreamAllocateRtPackets` 告知包数（1 或 2）与包大小。DDI 要求 `RtPacketBuffer` 页对齐、字节数为整页 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/acxstreams/nc-acxstreams-evt_acx_stream_allocate_rtpackets.md:66]` `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/acxstreams/ns-acxstreams-acx_rtpacket.md:59]`，系统按页把包缓冲映射进用户态，非整页的缓冲会把页内其余的内核内存暴露给用户态，也不能被映射。本驱动每包分配一块整页、清零的非分页内存与等长 MDL `[参考: ext-src/windows-driver-samples-stream/audio/Acx/Samples/Common/StreamEngine.cpp:115-166]`，几何由 `hdmirxaud/aud_calc.h` 的 `AudCalcPacketAlloc` 求出：
  - 两包（事件驱动）：每块取包大小向上取整到整页，包 0 放在它那块的末尾（偏移 = 整块 − 包大小）、包 1 放在它那块的开头，用户态的两段映射首尾相接。开发板实测引擎请求的 10 ms 包在 32、44.1、48 kHz 为 1280、1764、1920 字节，各用一页，包 0 的偏移为 2816、2332、2176。
  - 一包（定时器驱动）：系统把这一块连续映射两次，包必须从页首开始、到页尾结束、偏移为 0；包大小取请求值向上取整到"整页且整帧"的倍数，引擎按 `RtPacketSize` 使用（48 kHz 2 声道 16 位最小 1024 帧 = 一页 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-streaming.md:186-200]`）。
  - 包数不是 1 或 2、帧长为 0、包大小为 0、超过 8 MB 或不是整帧时拒绝并写出取值。`EvtAcxStreamFreeRtPackets` 交回的数组是本流当前的一组时释放；框架不保证它与 ReleaseHardware 的先后，流仍在运行时先停 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-streaming.md:491]`。
- DMA 缓冲：`AudStreamEvtPrepareHardware` 分配固定 16 KB（4 页）的循环缓冲（`MmAllocateContiguousNodeMemory`，4 GB 以下、不可缓存），周期 512 字节（48 kHz 约 2.67 ms 一次通知），与包大小无关；流的生命期内复用，`AudI2sStartOwned` 停止时不释放，流销毁时在 I2S 一侧确认不再以它为目的之后释放。DMA 缓冲不与包缓冲共用内存：pl330dma 的循环传输程序一次突发 32 字节、按整周期循环并从环首重来（`insn.c` 的 `BYTE_TO_BURST` 与 `_loop_cyclic`），环与周期必须是 32 字节的倍数且周期整除环，而引擎的包常常不满足（44.1 kHz 的 1764 字节）。
- 数据：每次 DMA 周期通知（pl330dma 的 DPC）读写位置，把环上从前一次读到的位置到当前位置的字节按整帧复制进包缓冲。流的第 x 个字节落在包槽 (x / 包大小) mod 包数、槽内偏移 x mod 包大小；一段复制按包槽边界与环尾拆成至多 4 段（`AudCalcPacketRingPlan`）。积压超过包缓冲容量或源环大小时只写最新的部分，跳过的字节同时推进流偏移与源偏移。
- 完成通知与位置：累计字节数 `MBytes` 跨过 (k+1) × 包字节数时包 k 写满，调 `AcxRtStreamNotifyPacketComplete`（≤ DISPATCH_LEVEL，DDI 页；在 DPC 里发出）。完成计数落后、旧包的包槽已被新数据覆盖时（两包且累计字节恰在包边界时两槽都完整，否则只有最新一包完整）跳到仍完整的最新包再通知，写一行原因（`AudCalcCatchUpPackets`；DDI 页：录音溢出时驱动先丢最旧的数据，内部包计数可以继续前进 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/acxstreams/nc-acxstreams-evt_acx_stream_get_capture_packet.md:75]`）。硬件时延回 `FifoSize` = 一个 DMA 周期（512 字节）、`Delay` = 0（样例同值）。"当前包"与"最近完成的包"回单调的包计数，不对槽位数取模：DDI 页要求 0 起的已完成包计数随每个缓冲前进，OS 由该数推导位置（样例 `StreamEngine.cpp` 的 `GetCapturePacket` 回 `currentPacket - 1`、`GetCurrentPacket` 回原始计数）——当前包回完成数，最近完成的包回完成数减 1，ULONG 自然回绕，还没有完成过的包回 0xFFFFFFFF（同一样例的初值）。位置回包报累计字节数折成的帧数加当前 QPC。
- 包的开始时刻（`GetCapturePacket` 的 `QPCPacketStart`）：每次通知之后记下当时的 QPC（`PrevQpc`），它是其后第一个包的开始。同一次 DPC 写满多个包时，第一个包的开始取 `PrevQpc`，其后每个包（含追账跳过的包）再加一个包时长（`AudCalcPeriodHns` 折成 QPC 计数，`hdmirxaud/aud_calc.h` 的 `AudCalcPacketStartQpc`，先乘包数再折算，截断误差不累积），结果不晚于当前时刻。后续包不取本次 DPC 的时刻：那是它的完成时刻，比开始晚一个包。
- 运行中按回调状态（端点工作项，PASSIVE）：
  - `Valid` 为 1 且采样率等于流的采样率：DMA 模式——`AudI2sStartOwned` 以流的 DMA 环与周期开始接收，从启动后当时的写位置起算，安装 pl330dma 的周期回调；
  - `Valid` 为 0、或采样率不同：静音时钟——停 I2S 接收与 DMA，高分辨率计时器周期触发（两包取一包时长的毫秒数并限在 1～5 ms，一包取 5 ms；不足 1 ms 时周期 0 会使计时器只触发一次；计时器的取用见下面"静音时钟的计时器"一条），每次按进入静音以来经过的 QPC 计算应有的整帧位置（`AudCalcSilenceTargetBytes`，商与余数分开计算，不溢出、不累积截断误差），向包缓冲写零补到该位置并发包完成通知，流不报错；采样率不同另调 `AcxPinNotifyDataFormatChange` 通知引擎重新协商（日志写出流与输入两个采样率，同一采样率只发一次，状态回到一致时清标记）。格式列表跟随输入之后这一步保留作兜底：已在运行的流按建流时的格式运行，列表变化不改它。音频引擎是否据此按新采样率重开流未验证；不重开时流保持静音；
  - 状态回到一致：停静音时钟、重开接收与 DMA。
  - 切换不改累计位置：位置与包计数连续，不跳增、不虚发完成通知。从停止进入运行时，下一包的开始时刻取当时。DMA 启动失败时写出行（状态与缓冲几何）并落到静音时钟。
- 静音时钟的计时器：用 `ExAllocateTimer(..., EX_TIMER_HIGH_RESOLUTION)` 建的高分辨率计时器（写法照 sysvad 样例的通知计时器 `[参考: ext-src/windows-driver-samples-stream/audio/sysvad/EndpointsCommon/minwavertstream.cpp:275-279,1353-1359]`），不用 `KTIMER`。缺省分辨率下系统时钟约 15 ms 一跳，相对到期时间可以早到或晚到约 15 ms；高分辨率计时器至多晚约 1 ms、不会提前 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/high-resolution-timers.md:21-23]`。用缺省分辨率时，5 ms 的周期实际约 15.6 ms 才触发一次，两包 10 ms 的流每次推进约 1.56 包，前一包的包槽在通知之前就被下一包写入，追账只能跳包并写 `packets overwritten`；推进量由经过时间决定，按经过时间补齐也不能避免覆盖。周期短于缺省时钟间隔会使系统时钟在静音时钟运行期间保持最高频率、功耗增加 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/high-resolution-timers.md:29]`；它只在流运行而没有信号时运行。建流时分配（失败时写一行并拒绝建流），模式应用里 `ExSetTimer`（首次一个周期后到期，之后按同一周期）与 `ExCancelTimer`（不等在途回调；回调在 `CountersLock` 内核对模式，模式已置为停时不写包缓冲），回调在 DISPATCH_LEVEL `[SDK: km/wdm.h:27604-27612]`；流销毁时在放开 `EpApplyMutex` 之后、PASSIVE 下调 `ExDeleteTimer(Cancel = TRUE, Wait = TRUE)`，返回时在途回调已结束 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/deleting-a-system-allocated-timer-object.md:35-37]`。
  - 调用条件逐项按 DDI 页核对：`ExAllocateTimer`、`ExSetTimer`、`ExCancelTimer` 都要求 IRQL <= DISPATCH_LEVEL，持 `EpApplyMutex`（KMUTEX，PASSIVE）时调用满足 `[参考: ext-src/ms-learn-ex-timer/nf-wdm-exallocatetimer.md:26]` `[参考: ext-src/ms-learn-ex-timer/nf-wdm-exsettimer.md:26]` `[参考: ext-src/ms-learn-ex-timer/nf-wdm-excanceltimer.md:26]`。
  - 高分辨率计时器的 `DueTime` 必须是相对时间（负值），否则蓝屏；本驱动传 `-periodHns` `[参考: ext-src/ms-learn-ex-timer/nf-wdm-exsettimer.md:63]`。
  - `ExDeleteTimer` 的 `Wait` 为 TRUE 时 `Cancel` 也必须为 TRUE，且 IRQL <= APC_LEVEL；不得在计时器回调里以 `Wait = TRUE` 调用 `[参考: ext-src/ms-learn-ex-timer/nf-wdm-exdeletetimer.md:61,83-85]`。
  - 回调在锁内核对模式：`ExCancelTimer` 回 FALSE 时计时器可能已到期，回调仍会运行 `[参考: ext-src/ms-learn-ex-timer/nf-wdm-excanceltimer.md:71-73]`。
- Pause：停 DMA 与静音时钟；位置与完成计数保留，再次 Run 从停下的地方继续。ReleaseHardware（Pause → Stop）：停机，等在途 DPC 出清（`KeFlushQueuedDpcs` 要求 PASSIVE，在放开 `EpApplyMutex` 之后调用），再把位置与包计数清 0（停止之后包序号从 0 重新开始 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/acxstreams/nc-acxstreams-evt_acx_stream_get_capture_packet.md:73]`）。
- 并发：包缓冲的发布与摘除、计数与模式都在流的 `CountersLock` 内；DPC 在同一把锁内核对模式与包缓冲后才写入，摘除之后不再有 DPC 访问这组内存。模式应用、包的释放与流销毁共用设备上下文的 `EpApplyMutex`。它是 `KMUTEX`，不用 `FAST_MUTEX`：模式应用里 I2S 的启停在写寄存器之前同步落盘日志（`AudLogPersist`），落盘做文件 I/O，只在 PASSIVE_LEVEL 执行、其他 IRQL 直接返回；持 `FAST_MUTEX` 时 IRQL 为 APC_LEVEL `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/fast-mutexes-and-guarded-mutexes.md:32]`，落盘因此不执行。持 `KMUTEX` 时 IRQL 不变，只停普通内核 APC，I/O 完成所用的特殊内核 APC 仍可送达 `[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/introduction-to-mutex-objects.md:17]`。
- 端点工作项（`aud_stream.c`，一份，照采集驱动驱动间接口的工作项同一写法）：驱动间回调每收到一条状态消息排一次（置"状态待处理"），录音流的 DPC 每结算一份电平报告排一次（置"报告待发"）；每一轮先取走两个标志，状态待处理时依次做格式列表跟随、格式变化通知、流的模式应用与短时接收自检，报告待发时写判读并发出；同一时刻至多一份在排队或执行，执行期间新置的标志由同一份带完；收尾开始后不再改格式列表、不再自检、不再发报告；收尾等它空闲后释放（最多 2 秒，超时的处置见"输入音频驱动"一节的"收尾等待的时限"）。流销毁时从设备上下文摘除并把流序号加 1，销毁后到达的旧状态不再访问已释放的流；DMA 周期回调只在回调上下文是这条流时摘除（`AudI2sClearNotifyIfOwner`，核对与摘除在同一个 `I2sLock` 临界区内）：新流建立之后旧流才异步销毁时，正在 DMA 模式的新流的回调不受影响。
- 共享头的取舍：本驱动需要的 `KSDATAFORMAT` 与波形结构不用共享头的 `ks.h`、`mmreg.h`、`ksmedia.h`（面向用户态，依赖内核头没有的 `WORD`、`BOOL` 一类类型，内核 C 模式编译不过），在 `aud_circuit.c` 另写字节布局一致的结构镜像，GUID 常量同处自定义（照 `aud_i2s.c` 对 pl330dma 接口 GUID 的做法；五个 GUID 在电脑上以 SDK 的 `STATIC_` 宏逐一核对过）。`mmreg.h` 整个文件在 `pshpack1` 之内，`WAVEFORMATEX`（18 字节）与 `WAVEFORMATEXTENSIBLE`（40 字节，有效位、声道掩码、`SubFormat` 在偏移 18、20、24）都是紧排布局，镜像因此在定义处紧排；只在外层结构紧排不改变已定义的内层布局，定义处不紧排时 WAVEFORMATEX 补齐到 20 字节、整块成为 108 字节，ACX 按 104 字节的 `KSDATAFORMAT_WAVEFORMATEXTENSIBLE` 解析时读错有效位、声道掩码与 `SubFormat`。镜像以 `C_ASSERT` 核对这些大小与偏移。

### 格式列表跟随输入

输入音频即插即用，录音端点的格式跟着信号源：主机引脚 raw 列表只留信号源当前的采样率，端点生成器据此换缺省设备格式。判定在 `hdmirxaud/aud_calc.h` 的 `AudCalcFormatListTarget`，修改在 `hdmirxaud/aud_circuit.c` 的 `AudCircuitFollowInput`，端点工作项每处理一条状态调用一次。

| 收到的状态 | 主机引脚的 raw 列表 |
|---|---|
| 设备启动，尚未收到有效状态 | 48000、44100、32000 三种，缺省 48000 |
| `Valid` = 1、采样率 X（三种之一），列表不是"只有 X、缺省 X" | 改成只有 X、缺省 X，写一行 `endpoint: format list follows the input: …` |
| `Valid` = 1，列表已是"只有 X、缺省 X" | 不动 |
| `Valid` = 0 | 不动：保留最近一次的采样率。拔线时不在三种与一种之间来回切，插回同一采样率时也不再改 |
| `Valid` = 1、采样率不在三种之内 | 不动，写一行原因（同一原因只写第一次）；采集驱动只报这三种 |

- 依据：端点生成器收到格式变化通知而驱动不支持提议的格式时，重新计算缺省设备格式；驱动要让端点生成器换缺省格式，须让旧格式的支持查询失败，失败的查询触发格式变化通知，端点生成器随即计算新的缺省格式 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/dynamic-format-change.md:28-30]。raw 列表由 ACX 代为应答格式查询（见上文"格式表"一条），旧采样率从列表中删去后，对它的支持查询即失败。
- 做法：在 `AcxDataFormatListBeginIteration` 与 `AcxDataFormatListEndIteration` 之间成组修改，结束迭代时才生效；列表变化后 ACX 自动发 `KSEVENT_PINCAPS_FORMATCHANGE`，驱动不另发 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-data-formats.md:63-69,86-92]。迭代之间的次序：X 不在列表时先 `AcxDataFormatListAddDataFormat` 加回（列表在提交前后都不为空），再 `AcxDataFormatListRemoveDataFormat` 删去其余采样率，最后 `AcxDataFormatListAssignDefaultDataFormat` 指定缺省 X。缺省格式不在列表里时 ACX 一并加入；删去的格式若是缺省，ACX 取列表里第一个作缺省 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/acx-data-formats.md:57-59]，因此缺省总在最后一步指定。迭代器的初始化与这几个 DDI 的签名见 [SDK: km/acx/km/1.0/acxdataformat.h:126-150,753-819,869-935]，都要求 IRQL 不高于 DISPATCH_LEVEL；工作项在 PASSIVE 调用。
- 格式对象：三种 PCM 的 `ACXDATAFORMAT` 以电路为父对象，记在电路上下文（`AUD_CIRCUIT_CONTEXT`）里，从列表删去后仍在，采样率变回时原样加回。电路上下文另记列表的现状：列表只由本驱动改，ACX 只读它应答查询，记录即现状；结束迭代之前按每个 DDI 的成败更新记录，`EvtAcxPinSetDataFormat` 按它核对。结束迭代时 ACX 是否同步回调 `EvtAcxPinSetDataFormat`，参考没有写明，记录先于结束迭代更新，两种时序都按新列表核对 [推断]。某一步失败时那一步写出 DDI、采样率与状态，结论行写出想要的与实际的列表。
- 引脚格式：`EvtAcxPinSetDataFormat` 只接受当前列表里的格式（`AudCalcFormatInList`）。位宽、声道或采样率不在格式表内，与采样率不在当前列表内，是两个拒绝原因，各自只写第一次，行内写出字段、取值与当前列表。
- 电路建成之前到达的状态：驱动间回调先于电路登记，这时 `AudCircuitFollowInput` 见电路尚未建成直接返回；PrepareHardware 建成电路后再排一次端点工作项，按最近一次状态补应用。
- 最后一道处理：已在运行的流按建流时的格式运行，列表变化不改它；流的采样率与输入不同时照旧转静音时钟并发 `AcxPinNotifyDataFormatChange`（上文"运行中按回调状态"）。
- 运行时改列表之后，端点生成器是否立即换缺省设备格式、已打开的应用是否按新格式重开流，参考没有写明时序，待开发板核对（`PKEY_AudioEngine_DeviceFormat` 的采样率随信号源变化）。

### 输入电平

静音时要区分"信号源送来的就是静音"与"驱动这一侧把有声的数据变成了零"。输入音频驱动统计两处样本，按秒经回调对象发电平报告（`hdmirx/hrx_audio_if.h` 的 `HRX_AUDIO_LEVEL_MSG`，类型 3，48 字节），采集驱动收下后在 3 秒内的连接结论里写明哪一侧为零。统计与判读的纯函数在 `hdmirxaud/aud_calc.h`，流一侧在 `hdmirxaud/aud_stream.c`。

- 采集驱动一侧（`hdmirx/hrx_audio.c`）：回调收到类型 3 时核对长度（`HrxAudioLevelCheck`，不足 48 字节按"消息过短"拒绝并写一次原因），存一份最近的报告与收到的时刻，不写日志；就绪结论读它（`HrxAudioIfGetLevel`）。接收控制器一侧另在每 250 ms 的微调轮询里读 `AUDIO_PROC_STATUS1`（`0x0490`）的"有样本"位 `[20:17]` 与"平样本"位 `[16:13]`，只读不写 [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.h:229-231]；厂商驱动每轮读平样本位并据它开关 `I2S_EN` [参考: ext-src/rockchip-kernel-6.1-hdmirx/drivers/media/platform/rockchip/hdmirx/rk_hdmirx.c:3916-3917]，本模块不据它改 `I2S_EN`，只写进结论。
- 结论里音频一段的判定次序（`hdmirx/hrx_signal.c` 的 `HrxReadyAudioLevel`）：还没有报告时写"not measured yet"；样本数为 0 写"no samples received"；环一侧有非零而交给 ACX 的为零写"the input audio driver zeroed the samples"；环一侧有非零写"sound"；环一侧全零且接收控制器报平样本写"the source sends flat samples (no audio data)"；否则写"digital silence from the receiver: the source plays silence or the I2S link delivers zeros"。最后一种两边都可能：接收控制器不给出样本取值，平样本位为 0 时无法区分信号源送的数字零与 I2S 链路送的零 [推断]；在信号源上播放声音后再读一次结论即可分开。

- 两处统计：录音流在 DMA 模式时，每次 DMA 周期通知把环上新写入的字节复制进包缓冲（`AudStreamWritePackets`），对 DMA 环上被复制的几段（接收控制器经 I2S 送来的原始样本）与写进包缓冲的同几段（交给 ACX 的样本）各调一次 `AudCalcLevelScan`：16 位有符号、2 声道交错，按整帧计；不为 0 的样本数、绝对值最大值（-32768 记 32768）与样本数累加进流的统计窗口。分段的偏移与长度都是整帧，统计按每帧一个 32 位字读取，DMA 环是不可缓存的内存，整字读取比逐字节读取少一半以上的总线访问。
- 窗口：流前进的字节数满 1 秒（采样率 × 4 字节，`AudCalcLevelWindowDue`）时在 DPC 里结算一份报告并清窗口，报告交给端点工作项；DPC 里只累加与比较，不写日志，每次结算排一次工作项。窗口按流字节数而不按时钟计，DPC 晚到不改变每份报告覆盖的样本量。进入 DMA 或静音时钟时清窗口，每个窗口只含一种模式，切换时上一模式没满的窗口丢弃。工作项写判读，再经 `\Callback\RkHdmiRxAudio` 以 `ExNotifyCallback` 发出（`hdmirxaud/aud_driver.c` 的 `AudAudioIfSendLevel`，PASSIVE；在 `AudIfLock` 内取对象并加一份引用，收尾注销与发送不冲突）。工作项晚到时新报告覆盖未发的旧报告。
- 报告的字段：

| 字段 | 录音流（`Source` = 1） | 短时接收自检（`Source` = 2） |
|---|---|---|
| `Generation` | 结算时最近收到的状态代号 | 触发自检的状态代号 |
| `SampleRate` | 流的采样率 | 状态的采样率 |
| `Samples`、`RingNonzero`、`RingPeak` | DMA 模式：窗口内从环复制的样本数与环一侧的统计；静音时钟：0 | 两次读写位置之间写进自检缓冲的样本 |
| `AcxNonzero`、`AcxPeak` | DMA 模式：包缓冲一侧的统计；静音时钟：0（交给 ACX 的是驱动写的零） | 0 |
| `Ms` | 窗口的流字节数折成的毫秒数（`AudCalcLevelWindowMs`），正常为 1000 | 两次读写位置之间的 QPC 毫秒数 |

- 判读（`AudCalcLevelVerdict`，自上而下取第一条成立的）：

| 条件 | 判读 | 日志行尾 |
|---|---|---|
| 静音时钟的窗口 | 交给 ACX 的是驱动自己写的零，没有读环 | 整行写 `silence clock`（见日志表） |
| `Samples` = 0 | 读了环但 DMA 写位置没有前进 | `-> no samples (the DMA position did not advance)` |
| `RingNonzero` = 0 | 信号源或接收控制器送来的就是数字静音 | `-> digital silence from the receiver (the I2S7 ring is all zero)` |
| 录音流且 `AcxNonzero` = 0 | 驱动这一侧把数据变成了零 | `-> the driver zeroed the data (ring nonzero, packets zero)` |
| 其余 | 有声 | `-> sound` |

- 日志只在判读变化时写一行：全零与有非零之间的变化、进出静音时钟都写，持续同一判读时每秒的报告只发不写；每条流的第一份报告总写一行。报告每秒照发。
- 统计的范围：包缓冲一侧在写入时统计，引擎取包之后的路径（ACX、音频引擎、应用）不在范围内——驱动判"有声"而应用录到全零时，问题在包缓冲之后。DMA 模式下 DMA 写位置不前进时没有周期通知，窗口不满，没有报告；这种情形由流的位置停住与短时接收自检的 `ring nonzero 0 of 0` 看出。
- 开发板实测（本功能之前）：信号源 1920x1080p60，采集驱动读到 `valid: yes`、48000 Hz、`ACR N 6144, CTS 148502`；`wasrec` 的 mix format 为 48000 Hz、2 声道、32 位，每秒 48000 帧，峰值与 RMS 都是 `-inf dBFS`（全零），`discontinuity packets 1`；信号源当时是否在放声音未确认。DirectShow 打开为 44100 Hz 16 位是 DirectShow 音频采集过滤器的缺省格式，经音频引擎重采样，与驱动无关。两处统计据此判明全零出在哪一侧。

短时接收自检（`hdmirxaud/aud_stream.c` 的 `AudStreamProbe`）：没有录音流时 DMA 环里没有样本，录音流的报告无从统计，而信号源接入后常常没有应用在录音。

- 时机：端点工作项处理一条状态之后，最近一次状态 `Valid` = 1、代号与上一次自检时不同（同一代号只试一次，失败也不重试），且没有录音流在 DMA 或静音时钟模式（有流时流自己的报告覆盖输入；流已建而停着时正常自检）。设备每次启动从头起算。
- 过程：锁外分配 64 KB 的缓冲（`AUD_PROBE_BUFFER_BYTES`；4 GB 以下、物理连续、不可缓存）→ 持 `EpApplyMutex` 以它开始接收（`AudI2sStartOwned`，周期 4 KB，与录音流同一套接收与 DMA 路径；开始接收里含 50 ms 等待）、读起始写位置、置 `ProbeActive`，放开互斥体 → 等 100 ms（`AUD_PROBE_RUN_MS`）→ 再持互斥体读结束写位置、停接收 → 统计两次写位置之间写进缓冲的样本（按缓冲回绕），写一行 `i2s: probe: …`，发一份 `Source` = 2 的报告。缓冲只在 I2S 一侧不再以它为目的时释放。
- 时长：100 ms 在 48 kHz 是 4800 帧，足以判断全零与否；整次自检约 150～170 ms（开始接收后的 50 ms 等待、100 ms 统计，加系统计时器约 15.6 ms 的粒度）[推断]，按 `aud_i2s.c` 的等待与计时器粒度估算，开发板上还没有读数。取 100 ms 是为了在信号源接入后 3 秒内的连接结论里已有这一份报告。缓冲在 48 kHz 装 341 ms，开始接收的 50 ms 加统计的 100 ms 再加线程晚到也不回绕。周期取 4 KB 而不取录音流的 512 字节：自检只读写位置、不用周期通知，周期中断少 7/8。
- 与录音流互斥：两方都持 `EpApplyMutex` 启停接收（I2S7 与 DMA 只有一套）。自检等待期间录音流要开 DMA 时，模式应用先停自检的接收、清 `ProbeActive`、写一行 `i2s: probe: stopped early, …`，再正常开流（自检让路）；自检回来见 `ProbeActive` 已清，不统计、不发报告，只释放缓冲。录音流进入静音时钟不用 I2S7，自检继续。`RxSelfTest` 调试自测同样持该互斥体。

## WASAPI 录音工具

`tools/board/wasrec.c` 以 WASAPI 共享模式录音。端点按完整友好名或 MMDevice ID 选择；友好名忽略大小写，重名时拒绝并列出匹配 ID。只接受活动的录音端点。

- `IAudioClient::GetMixFormat` 提供实际格式；工具支持 PCM 8、16、24、32 位整数与 32、64 位 IEEE 浮点，含对应的 `WAVEFORMATEXTENSIBLE` 子格式。无法解释的格式明确拒绝，打印格式字段。
- 共享缓冲时长传 0，由音频引擎选择。事件唤醒后取尽可用包；包带 `AUDCLNT_BUFFERFLAGS_SILENT` 时生成静音，不读取包指针。录制目标帧数为指定秒数乘实际采样率。等待期限为指定秒数加系统返回的一个设备周期，超时写出实际帧数并失败退出。
- 输出为同采样率、同声道数的 PCM16 WAV，文件头 44 字节。浮点超出满幅时在写入处截到 PCM16 范围；峰值与 RMS 根据转换前的归一化样本计算，每个完整音频秒输出一次。零电平输出 `-inf dBFS`。
- `--selftest` 只核对 WAV 文件头，不枚举或打开录音设备。ARM64 产物用于开发板；同源 x64 产物用于主机自检。

端点没有设备格式时（`PKEY_AudioEngine_DeviceFormat` 为空），`IAudioClient::GetMixFormat` 返回 `0x80070032`（`HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)`），DirectShow 的音频采集过滤器同样无法设置格式：ffmpeg 的 dshow 输入在打开设备时对每个输出脚调用 `IAMStreamConfig::SetFormat`，全部失败时跳过该脚并报 `Could not find output pin from audio only capture device.` `[参考: ext-src/ffmpeg-libavdevice/dshow.c:1020-1056,1285]`。设备格式由音频服务在插孔接上后试探建流得到；包缓冲不是整页时试探全部失败，端点得不到设备格式（开发板实测：三种采样率各建一次流，分配包后随即销毁）。DirectShow 音频采集设备名的 `wave_{GUID}` 后缀与端点编号相同（开发板实测：板载麦克风的后缀等于它的端点编号）。

## 与 HDMI 输出音频的关系

| 项 | HDMI 输出音频 | 输入音频 |
|---|---|---|
| I2S | I2S5、I2S6，主模式，仅发送 | I2S7，从模式，仅接收 |
| 音频驱动 | 社区 `csaudiork3x` | 本项目的 `rk3588hdmirxaud.sys` |
| DMA | DMAC2，请求号 2、4 | DMAC2，请求号 21 |
| DMA 驱动 | `pl330dma` | 同一个 `pl330dma`（带补丁） |
| 与接收或发送控制器的接口 | GPU 内核驱动经 `\Callback\RkHdmiAudio` | 采集驱动经 `\Callback\RkHdmiRxAudio` |

- 结论：两者共用 DMAC2 与 `pl330dma`，不共用音频驱动。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 录音设备由本项目的音频驱动报告 | 当音频只作为视频过滤器上的引脚时，音频端点生成器不枚举它，系统"声音"设置与会议软件看不到录音设备。当沿用 `csaudiork3x` 时，它只有主模式与 48 kHz，HDMI 拓扑没有录音端点，许可证未声明，修改后不能随本项目分发。因此另写输入音频驱动 | 视频过滤器上加音频引脚；给 `csaudiork3x` 加从模式与 HDMI 输入拓扑 | [录音端点的三种途径](../../../external/windows-capture/README.md#录音端点的三种途径) |
| 框架用 ACX | 当新写音频驱动时，ACX 基于 KMDF，WDK 带 ARM64 的库与示例；开发板的系统带 `Acx01000.sys`。因此选 ACX | 直接用 PortCls 的 WaveRT | 同上；开发板实测 |
| 修补 `pl330dma`，不在音频驱动中直接操作 DMAC2 | 当两个驱动同时操作一个 PL330 时，通道分配与中断会冲突。因此只经 `pl330dma` 分配通道 | 输入音频驱动自带 PL330 驱动 | [社区驱动用于 HDMI 输入音频时的限制](../../../external/windows-capture/README.md#社区驱动用于%20HDMI%20输入音频时的限制) |
| EDID 只声明 2 声道 LPCM 的三种基本采样率 | 当 EDID 声明基本音频时，信号源可以按 32、44.1、48 kHz 中任一采样率发送（CTA-861 对基本音频的定义，原文未核实）；当声明多声道或高采样率时，信号源可能发送两声道接收无法承载的数据。因此只声明这三种采样率的 2 声道 LPCM | 只声明 48 kHz；声明 8 声道 | [推断]；两份 Linux 驱动的缺省 EDID 同样声明这三种采样率，见 [EDID、热插拔与 SCDC](../../../external/rk3588-hdmirx/README.md#EDID、热插拔与%20SCDC) |
| 录音端点的格式列表跟随信号源的采样率 | 当列表固定为三种、缺省 48000 时，信号源改用别的采样率后端点生成器仍取 48000，流只能转静音时钟并请求重新协商；驱动要让端点生成器换缺省格式，须让旧格式的支持查询失败。因此有效状态到达时列表只留输入的采样率；`Valid` = 0 时不动，拔线不引起来回切换 | 列表固定三种，只发 `AcxPinNotifyDataFormatChange`；拔线时恢复三种 | [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/audio/dynamic-format-change.md:28-30] |
| 音频时钟的微调在采集驱动中进行 | 当微调需要读接收控制器的 FIFO 水位并写 CRU 时，只有采集驱动映射了接收控制器。因此在采集驱动的信号线程中进行，输入音频驱动只接收 | 输入音频驱动读接收控制器 | [输入音频的通路](../../../external/rk3588-hdmirx/README.md#输入音频的通路) |
