# 输入音频的参考

本文件写输入音频的诊断接口（`AUDIO` 属性与 `hrxdiag audio`）、采集驱动一侧的音频日志行，以及输入音频驱动的日志行与调试开关。行为与取舍见 [design.md](design.md)；寄存器与读数见 [platform.md](platform.md) 与[采集驱动的诊断接口](../avstream/reference.md)。

## AUDIO 属性（属性号 13，结构版本 1）

`AUDIO` 是私有诊断属性集（`HRX_CAP_PROPSET_DIAG`）的第 13 号属性，挂在采集驱动的过滤器上，请求与结构布局的规则见[采集驱动的诊断接口](../avstream/reference.md)的"私有诊断属性集"一节。出参 `HRX_DIAG_AUDIO`（定义在 `hdmirx/hrx_diag.h`）共 96 字节，无入参：

- 只读、不需要管理员、不访问硬件：处理函数在 `SigLock` 内整体复制信号线程维护的音频状态（`hdmirx/hrx.h` 的 `HRX_AUDIO`），信号线程在开、微调、重设与关时更新它。没有信号线程或尚未开过音频时各字段为 0（`Valid` 为 0）。
- 本属性没有拒绝路径，`Result` 恒为 0（状态 `STATUS_SUCCESS`）；结果字段与其它属性同布局，供 `hrxdiag` 统一核对。
- `Valid`、`SampleRate` 与 `AudioGeneration` 的含义见 [design.md](design.md) 的"HRX-CAP-AUD-SRC"：`AudioGeneration` 每次有效性或采样率变化加 1，与视频的信号代号分开计。

| 字段 | 偏移 | 含义 |
|---|---|---|
| `Version`、`Size` | 0、4 | 结构版本（1）与大小（96 字节） |
| `Result` | 8 | 恒为 0（不访问硬件，没有拒绝路径） |
| `Valid` | 12 | 1 = 音频有效（已开且采样率为标准值之一） |
| `SampleRate` | 16 | 32000、44100 或 48000（Hz）；无效时 0 |
| `AcrN`、`AcrCts` | 20、24 | 最近一次 ACR 包的 N 与 CTS |
| `TmdsHz` | 28 | 最近一次读到的 TMDS 时钟（Hz，`CMU_TMDSQPCLK_FREQ` 读数 × 4000） |
| `AupllHz` | 32 | 最近一次按 `AUPLL_CON0`～`CON2` 计算的 AUPLL 频率（Hz），见 [platform.md](platform.md) |
| `Clksel138Write`、`Clksel138Read` | 36、40 | 最近一次写 `CLKSEL_CON(138)` 的整字值与读回；未写过时为 0 |
| `Clksel139Write`、`Clksel139Read` | 44、48 | 最近一次写 `CLKSEL_CON(139)` 的整字值与读回（高 16 位分子、低 16 位分母；微调只写它） |
| `Clksel140Write`、`Clksel140Read` | 52、56 | 最近一次写 `CLKSEL_CON(140)` 的整字值与读回 |
| `Clkgate61Write`、`Clkgate61Read` | 60、64 | 最近一次写 `CLKGATE_CON(61)` 的整字值与读回 |
| `FifoLevel` | 68 | 最近一次读到的 FIFO 水位（`AUDIO_FIFO_STATUS2` 的 `[15:0]`；目标 512） |
| `OvfCount`、`UnfCount` | 72、76 | 微调轮询读到上溢位（bit24）与下溢位（bit25）的次数 |
| `ResetCount` | 80 | 重设次数（上溢、下溢或采样率变化超过 1000 Hz） |
| `Ppm` | 84 | 当前生效的微调量（ppm，带符号）；0 = 未微调 |
| `TuneAgeMs` | 88 | 最近一次微调距今的毫秒数；没有过微调时 0 |
| `AudioGeneration` | 92 | 音频状态代号 |

## hrxdiag audio

`tools/hrxdiag.ps1` 的 `audio` 命令发送 `AUDIO` 属性并解码打印（英文输出）：结果、有效、采样率、ACR 的 N 与 CTS、TMDS 与 AUPLL 的频率、四个时钟寄存器的最近写值与读回（`CLKSEL_CON(139)` 另带分子与分母）、FIFO 水位、上溢与下溢计数、重设次数、当前 ppm、最近一次微调距今毫秒数与音频代号。

- 退出码：属性请求成功且 `Valid` 为 1 时 0；请求成功但音频无效时 2；用法错误或请求失败（设备找不到是 3，见[采集驱动的诊断接口](../avstream/reference.md)的"hrxdiag"一节）时 1。
- 无信号或音频未开时的典型输出（各字段为 0）：

```
hrxdiag audio
  result          : 0x00000000 (the property never touches hardware)
  valid           : no (audio off, DVI mode, or no standard rate from the ACR packets)
  sample rate     : 0 Hz (32000, 44100 or 48000; 0 when invalid)
  ACR             : N 0, CTS 0, TMDS clock 0 Hz
  AUPLL           : 0 Hz (computed from AUPLL_CON0..2)
  CLKSEL_CON(138) : wrote 0x00000000, read 0x00000000 (want source AUPLL, divide by 1)
  CLKSEL_CON(139) : wrote 0x00000000, read 0x00000000 (fractional num 0x0000, den 0x0000)
  CLKSEL_CON(140) : wrote 0x00000000, read 0x00000000 (want the fractional divider selected)
  CLKGATE_CON(61) : wrote 0x00000000, read 0x00000000 (want the three audio gates open)
  fifo level      : 0 (target 512)
  overflow / underflow / resets : 0 / 0 / 0
  tuning          : 0 ppm, last tune 0 ms ago
  audio generation: 0 (bumped on every validity or sample rate change)
```

## 日志行

采集驱动的日志行以 `hdmirx: ` 开头（采集驱动的日志与落盘规则见[采集](../../README.md)的"日志与拒绝原因"）。音频一行在每次开、关、重设、采样率变化与拒绝时写出，微调成功不写行；每行的含义与触发条件见 [design.md](design.md) 的"HRX-CAP-AUD-SRC"：

| 行 | 何时 |
|---|---|
| `audio: on: fs <Hz>, target <Hz>, aupll <Hz>, frac num <n> den <d>, actual <Hz>` | 打开成功；`target` = 采样率 × 128，`frac` 是写进 `CLKSEL_CON(139)` 的分子分母，`actual` 是按分子分母计算的实际频率 |
| `audio: off: <原因>` | 关闭（离开锁定、DVI 模式、ACR 求不出采样率、设备收尾）；原因附在该行里，守卫拒绝时的跳过另写一行 |
| `audio: reset: <overflow\|underflow\|sample rate changed>, fs <Hz> (was <Hz>), aupll <Hz>` | 重设（时钟四笔与 FIFO 初始化重做） |
| `audio: no standard rate (N <n>, CTS <cts>, TMDS <Hz>, raw <Hz>), audio stays off` | 锁定且 HDMI 模式但 ACR 求不出采样率；同一组值只写一次 |
| `audio <what>: access check failed …` | 守卫拒绝（接收控制器窗口未映射、"能否访问"不通过）；`<what>` 为 `audio round`、`audio on`、`audio poll` 或 `audio off`；同一原因只写第一次 |
| `audio clock write verify failed: …`、`audio tune write verify failed: …` | 时钟四笔或微调一笔的回读不符；同一原因只写第一次。回读不符的开关请求不置 `I2S_EN` 与 `AUDIO_ENABLE`，重设与微调的回读不符时关音频 |
| `audio on: sample rate 0, …`、`audio on: the CRU block is not mapped, …` | 入参采样率为 0、CRU 块未映射（防御性检查）；同一原因只写第一次 |

## 输入音频驱动的日志行与调试开关

输入音频驱动（`rk3588hdmirxaud.sys`）的日志以 `hdmirxaud: ` 前缀落盘到 `C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log`（64 KB 内存环 + 工作项落盘，4 MB 轮转成 `.1`；写 I2S7 与 CRU 之前同步落盘）。行首格式 `[秒.微秒] L hdmirxaud: `，`L` 为级别字母（E 错误、W 警告、I 信息、D 调试）。拒绝与失败写对象、字段与取值，同一原因只写第一次，其后只计数。每行的含义与触发条件见 [design.md](design.md) 的"输入音频驱动"与"HRX-CAP-AUD-EP 录音端点"：

| 行首（`hdmirxaud: ` 之后） | 何时 |
|---|---|
| `add device: device state NotDisableable = WdfFalse (disable allowed)` | 设备状态置为可停用（下层 ACPI 报 `PNP_DEVICE_NOT_DISABLEABLE`，见 [design.md](design.md) 的"设备可停用"）；`add device: <一步> -> 0x<状态>` 形式的行仍是设备添加的一步失败 |
| `prepare: memory 0xFDDF8000+0x1000 (I2S7 window), interrupt vector <v>` 等 `prepare: …` | 资源与 `_DSD` 的解析（不合格时写出字段与取值并使设备启动失败）；`_DSD` 成功行为 `prepare: _DSD rockchip,dma = "DMA2", rockchip,rx = 21 (8-byte integer)`，不合格行写出出问题的参数在缓冲内的偏移、类型、长度与取值 |
| `release hardware` … `release hardware done` | 释放硬件的开始与结束（启动失败后同样写出）；两行之间是收尾各步的 `endpoint: release: …`、`endpoint: circuit removed …`、`i2s: stop: …`、`i2s: release: …` 与 `audif: … unregistered …`，没有建成的对象不写行（端点工作项写一行说明没有建立） |
| `audif: …` | 驱动间回调：登记、请求状态、收到状态、注销与拒绝 |
| `i2s: prepare: …`、`i2s: cru: …`、`i2s: start: …`、`i2s: stop: …`、`i2s: access check failed: …`、`i2s: self-test: …` | I2S7 与 DMA：映射、门控与复位、开始与停止、访问前提、调试自测；`pl330dma` 拒绝释放通道时另有 `i2s: <stop 或 start rollback>: pl330dma FreeChannel(…) returned FALSE …` |
| `endpoint: …` | 录音电路：电路加入与移除（移除失败写 `endpoint: AcxDeviceRemoveCircuit failed …`）、音量元素的电平设置与拒绝、设备格式、格式变化通知、端点工作项 |
| `stream: create/allocate/mode/dma start failed/destroy: …` | 实时流：建流、包与环几何、模式切换（DMA、静音时钟、停）、销毁 |

调试开关 `RxSelfTest`（注册表 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirxaud\Parameters\RxSelfTest`，REG_DWORD，缺省 0）：

- 为 1 时设备启动后以固定缓冲接收 2 秒（384 000 字节、两包，按 48 kHz 立体声 16 位给；此时还没有流），日志写 `i2s: self-test: RxSelfTest = 1, receiving 2000 ms …` 与结论行 `i2s: self-test: 2000 ms: dma position advanced <n> bytes (<n> period notification(s)), <n> nonzero samples of <n>`，然后停止；自测失败只写日志，设备启动仍然成功。
- 用途：在录音端点之外单独验证 I2S7 与 DMA——位置前进字节数接近 384 000（2 秒 × 48 kHz × 4 字节）且非零样本数很大时通路正常；全为 0 时先查信号源与 `hrxdiag audio` 的有效位。

## 录音端点的注册表属性与设备接口

音频端点生成器在 `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Capture\<端点 GUID>` 下维护录音端点的状态与属性（无论插孔是否插入信号源，该注册表项始终存在）：

| 位置 | 名称 | 类型与取值 |
|---|---|---|
| `<端点 GUID>` | `DeviceState` | `REG_DWORD`：`0x1` = `DEVICE_STATE_ACTIVE`（输入音频设备运行期间插孔恒报告已连接，无信号源或输入音频无效时仍保持 `0x1`，流由静音时钟输出零样本）；设备停用或移除电路后为 `0x4` = `DEVICE_STATE_NOTPRESENT` `[SDK: um/mmdeviceapi.h:149-152]` |
| `<端点 GUID>\Properties` | `{b3f8fa53-0004-438e-9003-51a46e139bfc},6` | 字符串：音频适配器名称 `ROCK 5T HDMI Input`（来自 INF 接口节的 `FriendlyName`） |
| `<端点 GUID>\Properties` | `{b3f8fa53-0004-438e-9003-51a46e139bfc},2` | 字符串：所属音频设备实例路径 `{1}.ACPI\RKCP3009\0` |
| `<端点 GUID>\Properties` | `{a45c254e-df1c-4efd-8020-67d146a850e0},2` | 字符串（`PKEY_Device_DeviceDesc` `[SDK: um/functiondiscoverykeys_devpkey.h:53]`）：`HDMI Input`，由 INF 在设备软件键 `MediaCategories` 下为桥引脚的名称 GUID `{8E6A4C31-5D19-4F3A-9B72-1C4E8A90D2F1}` 与类别 GUID 登记；只在端点第一次建立时写入，旧端点保留旧值（见 [design.md](design.md) 的“端点类型名称”） |
| `<端点 GUID>\Properties` | `{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},0` | `REG_DWORD`（`PKEY_AudioEndpoint_FormFactor` `[SDK: um/mmdeviceapi.idl:41]`）：`7` = `UnknownDigitalPassthrough` `[SDK: um/mmdeviceapi.idl:163]` |
| `<端点 GUID>\Properties` | `{e4870e26-3cc5-4cd2-ba46-ca0a9a70ed04},3` | `REG_BINARY` 48 字节（`PKEY_AudioEngine_OEMFormat` `[SDK: um/mmdeviceapi.h:177]`）：INF 写入的缺省共享格式，48000 Hz、2 声道、16 位 `WAVE_FORMAT_EXTENSIBLE` |
| `<端点 GUID>\Properties` | `{f19f064d-082c-4e27-bc73-6882a1bb8e4c},0` | `REG_BINARY`（`PKEY_AudioEngine_DeviceFormat` `[SDK: um/mmdeviceapi.h:176]`）：音频服务试探建流成功后写入的设备格式；为空时 `IAudioClient::GetMixFormat` 返回 `0x80070032` |

`ACPI\RKCP3009\0` 在 `pnputil /enum-interfaces /enabled` 中以引用串 `HdmiIn1` 启用六个设备接口（前三个由 INF 写入接口属性，其余三个由 `Acx01000.sys` 在 `AcxDeviceAddCircuit` 中按内置类别集一并注册，见 [design.md](design.md) 的"HRX-CAP-AUD-EP 录音端点"）：

| 接口类别 GUID | 标识符 | 来源 |
|---|---|---|
| `{6994ad04-93ef-11d0-a3cc-00a0c9223196}` | `KSCATEGORY_AUDIO` `[SDK: shared/ksmedia.h:595]` | INF `AddInterface` 与 `Acx01000.sys` |
| `{65e8773d-8f56-11d0-a3b9-00a0c9223196}` | `KSCATEGORY_CAPTURE` `[SDK: shared/ks.h:796]` | INF `AddInterface` 与 `Acx01000.sys` |
| `{eb115ffc-10c8-4964-831d-6dcb02e6f23f}` | `KSCATEGORY_REALTIME` `[SDK: shared/ksmedia.h:607]` | INF `AddInterface` 与 `Acx01000.sys` |
| `{2c6bb644-e1ae-47f8-9a2b-1d1fa750f2fa}` | ACX 内部电路接口 | `Acx01000.sys` 自动注册 |
| `{dda54a40-1e4c-11d1-a050-405705c10000}` | `KSCATEGORY_TOPOLOGY` `[SDK: shared/ksmedia.h:623]` | `Acx01000.sys` 自动注册 |
| `{65e8773e-8f56-11d0-a3b9-00a0c9223196}` | `KSCATEGORY_RENDER` `[SDK: shared/ks.h:821]` | `Acx01000.sys` 自动注册 |

## wasrec

电脑上构建 ARM64 工具：

```powershell
pwsh -NoProfile -File <工作树>\tools\board\build-wasrec.ps1
```

产物为 `<工作树>\out\wasrec\wasrec-arm64.exe`。`-Arch x64` 仅用于主机运行同源 WAV 自检。两种构建均要求 0 警告，并核对 PE Machine；编译日志为同目录 `cl-<架构>.log`。

开发板上按完整友好名录音：

```powershell
wasrec-arm64.exe --name '<完整友好名>' --seconds 10 --output C:\rock5t\hdmirx\frames\rec48.wav
```

按端点 ID 录音时，把 `--name '<完整友好名>'` 换为 `--id '<MMDevice 端点 ID>'`。名称与 ID 必须择一，时长必须为正整数秒。工具不经 DirectShow，也不选择默认录音端点。

输出包含端点 ID、实际混合格式、每秒的帧数及峰值/RMS（dBFS）、总帧数和数据不连续包数。`WAVEFORMATEXTENSIBLE` 另打印子格式、有效位与声道掩码。文件写为 PCM16，不改变采样率或声道数。返回 0 表示指定帧数已录完且文件成功关闭；用法错误、端点不匹配、格式不支持、等待超时或 I/O 失败返回 1，并打印对象与错误字段。
