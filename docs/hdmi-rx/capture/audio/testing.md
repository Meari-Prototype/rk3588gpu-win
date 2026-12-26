# 输入音频的测试

本文件写输入音频的单测、构建核对与开发板判据。设计与行为见 [design.md](design.md)；日志行与调试开关见 [reference.md](reference.md)。

## 单测（主机，电脑上运行）

录音端点的纯函数在 `hdmirxaud/aud_calc.h`（只用标准整数类型，不含内核头），由采集驱动的主机单测直接包含：

- 编译与运行：`pwsh -NoProfile -File <工作树>\test\run-hrx.ps1`；末两行 `hosttest_hrx: N ok, 0 FAIL, exit 0 (full log …)` 与 `SELFTEST-HRX: PASS`，`N` 不因本模块回退。
- 组 `HRX-CAP-AUD-EP`（节名 `audio ep`），输入与期望：

| 输入 | 期望 |
|---|---|
| 桥引脚类别 `AUD_BRIDGE_PIN_CATEGORY_INIT`；开发板实测误报为 `Microphone` 时的 `KSNODETYPE_MICROPHONE`（`0xDFF21BE1`） | 16 字节小端布局等于 `KSNODETYPE_DIGITAL_AUDIO_INTERFACE` `{DFF21FE2-F70F-11D0-B917-00A0C9223196}`（USB 终端 `0x0602`），与 `KSNODETYPE_MICROPHONE` 不同 |
| 16 位 2 声道（24 位作对照） | 一帧 4 字节（24 位 6 字节） |
| 缓冲 19 200 字节、两包 | 每包 9 600 字节、2 400 帧 |
| 每包 9 600 字节，48 / 44.1 / 32 kHz | 静音时钟周期 500 000 / 544 217（向下取整）/ 750 000（100 ns） |
| 包数为 0、每帧字节为 0、采样率为 0 | 回 0（守护分支） |

- 节名 `audio ep packets`（包缓冲、DMA 环复制、追账、静音时钟、格式表、名称与 INF 一致性），输入与期望：

| 输入 | 期望 |
|---|---|
| 桥引脚名称 GUID `AUD_BRIDGE_PIN_NAME_INIT` | 格式化后等于 `{8E6A4C31-5D19-4F3A-9B72-1C4E8A90D2F1}`，与类别 GUID、`KSNODETYPE_MICROPHONE` 不同；电路名为 `HdmiIn1` |
| 格式表；开发板实测输入 48000 Hz、16 位、2 声道 | 次序 48000、44100、32000，缺省为首项；三种采样率在表内，96000 Hz、24 位、单声道与未指定的 0/0/0 不在表内 |
| `AudCalcBuildOemFormatBlob(48000)`；开发板实测板载麦克风端点的 48 字节设备格式 | 逐字节相同（`VT_BLOB` 头 `41 00 00 00 28 00 00 00`，`WAVE_FORMAT_EXTENSIBLE`，2 声道，48000 Hz，16 位）；44100 Hz 的采样率与每秒字节数字段相应改变 |
| 读入 `hdmirxaud/rk3588hdmirxaud.inf` | 纯 ASCII；`KSNAME_HdmiIn` 等于电路名，`Aud.BridgePinNameGuid` 等于名称 GUID，`Aud.EndpointName` 为 `HDMI Input` 且登记在 `MediaCategories\<名称 GUID>` 下；`EP\0` 的 `PKEY_AudioEngine_OEMFormat` 一行为同样的 48 字节 |
| 开发板实测的三次请求：2 包 × 1280 / 1764 / 1920 字节；2 包 × 9600、× 4096 | 每块 4096 字节，包 0 偏移 2816 / 2332 / 2176；12288 字节、偏移 2688；4096 字节、偏移 0 |
| 1 包 × 4096 / 8192 / 1920 / 1764（帧长 4）；1 包 × 1920（帧长 6）；1 包 × 8 MB | 包长 4096 / 8192 / 4096 / 4096、偏移 0；12288（整页且整帧）；8 MB |
| 包数 0、3；帧长 0；包大小 0、8 MB + 4；1 包 × 8388600（帧长 12，取整后 8392704）；1921 字节 | 包数不合格；帧长不合格；大小不合格；大小不合格；不是整帧 |
| DMA 写位置 512 → 1024、16128 → 256、相同、越界 | 512、512（回绕）、0、0 |
| DMA 目的地址换算成环内偏移（`AudCalcDmaWritePos`，基址 0x0A3F0000、环长 16384）：偏移 12064（开发板实测的起始写位置）、0、16383、环长（环尾，重新装入 `DAR` 之前）、环长 + 1、0（通道没在跑）、基址之下 4 字节、环长为 0；基址 0xFFFFC000（缓冲紧贴 4 GB）与目的地址 0、0xFFFFFF00 | 1 与 12064、0、16383、0（环尾按 0 算）、不报位置（`*Pos` 不变）、不报位置、不报位置、不报位置；1 与 0（环尾回绕）、1 与 16128 |
| 上一次位置 8192 时读到目的地址 0，下一次读到 8704 | 这一次不报位置、周期通知跳过，下一次按真实位置只交 512 字节 |
| 44.1 kHz 两包，DMA 自源环 15000 起每周期 512 字节推进 40 个周期（跨过 16384 的环尾） | 每个写满且包槽仍完整的包（11 个）与源字节逐字节相同；两个包窗口之外的字节保持 0；一次复制至多 4 段 |
| 两包 × 1764，积压 5000 字节；源环 1024 字节、复制 3000 字节 | 只写最新 3528 字节，落点与源字节相同；封顶到源环的 1024 字节、源偏移 952 |
| 静音写零 1920 字节 | 只写包 0，包 0 窗口之前与包 1 不变 |
| 1 包 × 4096，流偏移 3000（模 4096）写 2000 字节 | 两段：槽内 3000 起 1096 字节、0 起 904 字节，源偏移 100 与 1196 |
| 包大小 0、包数 0 或 3、0 字节、源偏移越界 | 不写（0 段） |
| 两包 × 1764：已写 5 包 + 100 字节或恰 6 包、未通知；已通知到 3；已通知到 4；1 包 × 4096 已写 3 包 + 5 字节 | 跳 4 包、从包 4 起通知；同左；跳 1 包；不动；跳 2 包 |
| 静音计时器：两包每包 10 / 3 / 0.5 / 0 ms；一包 | 5 / 3 / 1 / 1 ms；5 ms |
| 静音目标：QPC 频率、采样率或帧长为 0；24 MHz 下 480 s @ 48 kHz；10 MHz 下 480.3333333 s @ 44.1 kHz；24 MHz 下 1e11 s @ 32 kHz；499 与 500 个 QPC 计数 @ 48 kHz | 回起点；23 040 000 帧；21 182 699 帧；不溢出（3.2e15 + 16 000 帧）；0 帧与 1 帧 |
| 开发板实测的包（48000 Hz、两包 × 1920 字节）由静音时钟推进 400 次：每次间隔 15.625 ms（缺省时钟分辨率）；每次间隔 6 ms（5 ms 高分辨率计时器晚 1 ms） | 包时长 10 ms、计时器周期 5 ms；15.625 ms 时有跳包；6 ms 时不跳包 |
| 包的开始时刻：包时长 100 000 hns（48000 Hz、1920 字节）折成 QPC；上一次通知 1 000 000、当前 1 485 000、24 MHz 下同批序号 0 / 1 / 2（含 1 个跳过的包）/ 3；10 MHz 下序号 1；包时长或 QPC 频率为 0；上一次通知晚于当前；序号乘包时长溢出、起点加步长溢出 | 24 MHz 下 240 000 计数、10 MHz 下 100 000 计数；1 000 000 / 1 240 000 / 1 480 000 / 1 485 000（不晚于当前）；1 100 000；回上一次通知时刻；回当前；回上一次通知时刻、回当前 |
| 插孔存在状态 `AudCalcJackConnected`、目标模式 `AudCalcDesiredStreamMode` 与格式变化去重 `AudCalcFormatChangeStep` | 插孔存在状态恒为 1（含收到首条状态消息之前）；未运行或未准备硬件为 `OFF`，运行中无效或采样率不符为 `SILENCE`、有效且采样率一致为 `DMA`；48000 对 44100 仅首次通知，无效或恢复一致后复位 |
| 开发板实测拔插与改分辨率状态序列（48000 Hz、2 包 × 1920 字节、DMA 起始写位置 12064、拔线时刻累计 18 541 280 字节）：generation 1 `valid 1, fs 48000, channels 2` → generation 2 `valid 0, fs 0, channels 2` → generation 3 `valid 1, fs 48000, channels 2` → generation 4 `valid 0, fs 0, channels 2` → generation 5 `valid 1, fs 48000, channels 2` | 5 条状态消息核对通过，插孔存在状态全程保持 1，格式变化通知 0 次；流模式按 `DMA → SILENCE → DMA → SILENCE → DMA` 切换；累计字节数与完成包计数连续单调递增、跳包数为 0；DMA 阶段完成包与源样本逐字节相同，静音阶段完成包全为 0 |

- 节名 `audio prepare`（输入音频驱动的启动与收尾，`AudCalcCheckResources` 与收尾时限），输入与期望：

| 输入 | 期望 |
|---|---|
| 窗口常量 `AUD_I2S_BASE`、`AUD_I2S_LEN` | `0xFDDF8000`、`0x1000`（HRXA 的 `_CRS`） |
| 开发板实测：内存 1 块 `0xFDDF8000+0x1000`、中断 1 个 | 合格 |
| 内存 0 块或 2 块、中断 0 个或 2 个 | 个数不合格（先于窗口核对） |
| 基址 `0xFDDF`（截掉低 16 位）、`0xFDDF9000`、`0x1FDDF8000`（4 GB 以上，低 32 位相同）；长度 `0x2000` | 窗口不合格 |
| `AUD_EP_IDLE_WAIT_MS` | 2000 ms，小于 PnP 等驱动回调的 `0x12C` 秒 |

- 节名 `audio dsd`（`_DSD` 输出缓冲的判定，`AudCalcParseDsd`）。缓冲按 `acpiioct.h` 的 V1 布局构造（参数占 `4 + max(4, DataLength)` 字节），长度与偏移由脚本按该式计算，输入与期望：

| 输入 | 期望 |
|---|---|
| 开发板实测：`HRXA` 的 `_DSD`，`rockchip,dma` = `"DMA2"`，`rockchip,rx` 为 type 0、length 8 的整数 21（98 字节） | 合格，`"DMA2"`、21、8 字节；分配长度大于头的 `Length` 时同样合格 |
| `rockchip,rx` 为 4 字节整数 21（94 字节） | 合格，4 字节 |
| 8 字节整数 `0x100000015` | 超出 32 位，原值 `0x100000015`、偏移 86、type 0、length 8 |
| `rockchip,rx` 的类型取 1～4（字符串、缓冲、包、`PACKAGE_EX`）；整数长度 2 | 不是整数，写出类型与长度 |
| 31；32；4 字节 `0xFFFFFFFF` | 合格；超出范围；超出范围（不算超出 32 位） |
| `rockchip,dma` 为 `"DMA1"`、不带结尾 0 的 `"DMA2"`（长度 4）、整数 | 拒绝，`"DMA1"` 原样留给日志 |
| 只有一个键；未知键、`rx` 在前、`rx` 重复（21 与 5） | 缺键并写出哪个在；合格且取第一次的 21 |
| 键 `"rockchip,rx"` 不带结尾 0；属性包里的裸字符串 | 成员不合格（偏移 36 等） |
| 8 字节的缓冲；头的 `Length` 98 大于 97 字节的缓冲；签名 `0x426F6542`；`Count` 3；UUID 改一个字节；第二个参数为缓冲；属性包长度越出缓冲 | 头不合格；头不合格；头不合格；个数不合格；UUID 不合格（偏移 12）；属性包不合格（偏移 32）；属性包不合格 |

- 节名 `audio level`（输入电平的统计与判读：`AudCalcLevelScan`、`AudCalcLevelWindowDue`、`AudCalcLevelWindowMs`、`AudCalcLevelVerdict` 与短时接收自检的常量），输入与期望：

| 输入 | 期望 |
|---|---|
| `HRX_AUDIO_LEVEL_MSG` 与三个常量 | 48 字节；类型 3，`Source` 1 为录音流、2 为自检 |
| 开发板实测：48000 Hz 的全零一秒（`wasrec` 每秒 48000 帧、peak `-inf dBFS`），48000 帧 × 2 声道全 0，共 192 000 字节 | 非零 0、峰值 0、样本 96 000；录音流判读为接收一侧的数字静音 |
| 开发板实测的同一秒按 DMA 周期 512 字节分 375 次统计；窗口 191 996 与 192 000 字节 | 第 375 次窗口满、1000 ms；191 996 字节不满，192 000 字节满 |
| 边界（设想值）：一个样本 -32768、32767（右声道）、1；-1 与 1 | 非零 1、峰值 32768；1、32767；1、1；非零 2、峰值 1 |
| 累加：已有非零 3、峰值 100、样本 10，再统计 6 字节（-32768、0 与 2 字节的尾巴）；0 字节 | 非零 4、峰值 32768、样本 12（尾巴不计）；不变 |
| 设想值：100 帧，左声道 (i mod 10) × 1000 − 5000、右声道 0 | 非零 90、峰值 5000、样本 200 |
| 窗口：44100 Hz 176 400 / 176 396 字节；32000 Hz 128 000 字节；采样率或帧长为 0；5 × 10⁶ 秒的字节 | 满、1000 ms / 不满、999 ms（向下取整）；满、1000 ms；不结算、0 ms；毫秒数封顶 0xFFFFFFFF |
| 判读：静音时钟（计数任意）；录音流环非零 90、包缓冲 0；两处都非零；样本 0；自检环非零（包缓冲不计）；自检环全零 | 静音时钟；驱动这一侧弄成了零；有声；没有样本；有声；接收一侧的数字静音。"无结论"的初值与每种判读都不同 |
| 自检的常量 | 周期 4096 字节是 32 的倍数且整除 65 536 字节的缓冲；缓冲装得下 48 kHz 立体声 16 位的 300 ms（57 600 字节）；统计 100 ms |

- 节名 `audio format list`（格式列表跟随输入：`AudCalcFormatListTarget`、`AudCalcFormatListInitial`、`AudCalcRateIndex`、`AudCalcFormatInList`），输入与期望：

| 输入 | 期望 |
|---|---|
| 采样率 48000、44100、32000；96000、0 | 序号 0、1、2；不在表内 |
| 设备启动时的列表 | 掩码 0x7（三种）、缺省 48000 |
| 开发板实测：启动时的列表收到 `valid 1, fs 48000`；再收到同一状态；再收到 `valid 0, fs 0`（拔线） | 要改，目标只有 48000、缺省 48000（掩码 0x1）；不改；不改，仍只有 48000 |
| 开发板实测的拔插序列：generation 1～5 依次 `valid 1, fs 48000`、`valid 0, fs 0`、`valid 1, fs 48000`、`valid 0, fs 0`、`valid 1, fs 48000`，从启动时的列表起 | 只改一次，最后只有 48000 |
| 设想值：只有 48000 时收到有效的 44100；再收到 32000；再收到 96000 与 0 | 只有 44100（掩码 0x2）；只有 32000（掩码 0x4）；两次都不改 |
| 掩码只有 48000 而缺省记为 44100 时收到有效的 48000 | 要改（缺省也是目标的一部分） |
| 引脚格式：只有 48000 的列表上 48000/16/2、44100/16/2、48000/24/2、48000/16/1；三种的列表上 32000/16/2、96000/16/2；空列表上 48000/16/2；未指定的 0/0/0 | 接受；拒绝；拒绝；拒绝；接受；拒绝；拒绝；拒绝 |

其余各组的输入取值（开发板实测与构造）见 `test/hrx/test_audio.c` 文件头的分组说明；`audio level` 与 `audio format list` 两节的输入写在各自函数的头注释里。

## 构建与 INF 核对（电脑上，每次改动后）

- 增量构建（ARM64 Release，日志放 `tmp\`）：退出码 0，日志中 `\b(warning|error) [A-Z]+\d+` 为 0 行。
- INF：复制到临时目录，`DriverVer` 的版本改为 `1.0.0.0`，`infverif.exe /v <副本>` 输出 `INF is VALID`（与采集驱动 INF 同一口径）。

## WASAPI 工具核对

1. 电脑上运行 `pwsh -NoProfile -File <工作树>\tools\board\build-wasrec.ps1`，末行 `BUILD-WASREC: PASS (arm64, 0 warnings, PE machine 0xAA64; …)`。
2. 电脑上以 `-Arch x64` 构建，并运行 `<工作树>\out\wasrec\wasrec-x64.exe --selftest`。末行
   `WASREC-SELFTEST: PASS (5 scenarios: sine, silence, zero-run, repeat-blocks, 44.1k-at-48k; 44-byte PCM WAV header fmt 16, data 1920000; 0 check(s) failed)`；
   自检用合成缓冲逐场景核对 `STAT wasrec` 的计数（1 kHz 正弦 1 秒、全零、5 ms 零段、重复 10 ms 块、44.1 kHz 数据按 48 kHz
   声明）与 WAV 头，不打开设备。`wasrec` 每录一段在 `recorded:` 之后写末行
   `STAT wasrec frames= want= disc_packets= zero_runs_ge_5ms= repeat_blocks_10ms= clip= dc= lr_corr=`：`frames` 是实收帧数、
   `want` 是采样率 × 秒数；零段按 5 ms、重复块按 10 ms，只在前后都有非零样本时计数；`clip`、`dc`、`lr_corr` 没有出处，
   只记录，不设门槛。
3. 在开发板上按 [reference.md](reference.md) 的 `wasrec` 命令录 10 秒。确认总帧数 = `hrxdiag audio` 报的采样率 × 10、采样率与声道数取驱动报的值（开发板实测 48000 Hz、2 声道，10 秒为 480000 帧），RMS 高于 −50 dBFS；再用 DirectShow 录同一端点，命令带驱动报的采样率与 2 声道（见下一节第 3 步）。
4. 新建录音端点（引用串 `HdmiIn1`）的 `PKEY_Device_DeviceDesc` 应为 `HDMI Input`，`PKEY_AudioEngine_DeviceFormat` 不为空。引用串为 `HdmiIn0` 的旧端点保留描述 `Microphone`，要手工删除；沿用旧属性的端点不能证明 INF 名称登记失效。

DirectShow 与 WASAPI 的实际录音结果待开发板核对。DirectShow 仍报告没有输出脚时，先核对端点的 `PKEY_AudioEngine_DeviceFormat` 与输入音频驱动日志中试探建流的 `stream: allocate` 与 `stream: destroy` 两行（记录包的几何与这条流产生过的字节），再记录 EnumPins / IAMStreamConfig 查询的 HRESULT 与媒体类型，并与同端点的 WASAPI 结果对照。

## 开发板判据切片

`HRX-CAP-AUD:idle`（`board-checks.psd1`，`hrx-check -Mode idle -Sec 1` 一步约 5 秒，预算 40 秒）：不要信号源，接了信号源也照判，没有 `INVALID` 与 `SKIP`。依次判：`ACPI\RKCP3009\0` 为 `OK`；按设备实例在 `MMDevices\Audio\Capture` 里找录音端点（所属设备 `{b3f8fa53-0004-438e-9003-51a46e139bfc},2` 去掉 `{n}.` 前缀后等于 `ACPI\RKCP3009\0`，开发板实测的值为 `{1}.ACPI\RKCP3009\0`），`DeviceState` 为 `0x1`、类型描述为 `HDMI Input`、`FormFactor` 为 `7`；`wasrec` 按端点 ID（`{0.0.1.00000000}.` 加端点的键名，与开发板实测的 `wasrec` 输出 `endpoint ID: {0.0.1.00000000}.{…}` 同一写法）录 1 秒，退出码 0、帧数等于采样率 × 1；`hrxdiag ready` 的音频一项不是有效（也不是"不是 PCM"）时，录音全零，且输入音频驱动日志在录音期间有 `stream: mode: silence clock started …`（静音时钟），音频有效或"不是 PCM"（接收控制器照样在输出音频，只是 Audio 信息帧写的是压缩格式）时日志有 `dma started` 或 `silence clock started`、录音电平只记录；输入音频驱动本次加载以来的日志没有 E 行。格式表（最后一行 `endpoint: circuit … added` 或 `format list follows the input`）只记录：拔线后列表按设计停在上一次输入的采样率。

`HRX-CAP-AUD:level`（`board-checks.psd1`，`hrx-check` 两步约 7 秒，切片实测约 23 秒，预算 45 秒）：先跑接收控制器的 `smoke`；`hrxdiag ready` 第三行 `readycode` 的音频一项是 DVI、没有标准采样率或"不是 PCM"（Audio 信息帧的编码类型是压缩格式，EDID 只声明 2 声道 LPCM）时判 `SKIP` 并带出读数；`hrxdiag audio` 无效或采样率不是 32000、44100、48000 之一时同样判 `SKIP`；再用 `wasrec` 录 1 秒，录音前后各读一次 `hrxdiag audio` 与 `ready`，取 FIFO 上溢、下溢、重设与音频代号的增量，读录音期间日志的 `stream: mode: silence clock started` 或 `dma started` 行，并解析 `STAT wasrec`；H8 的判法：驱动这一侧（i2s7 环与 ACX）都有非零而录音全零判 `FAIL`（问题在包缓冲之后）、环有非零而 ACX 为零判 `FAIL`、FIFO 计数增量不为 0 或录音帧数与采样率 × 秒数差超过一个 10 ms 包判 `FAIL`；数字静音或平样本判 `INVALID`，写明信号源在送静音、在信号源上放声音后重跑；驱动听到声音且录音不是全零为通过，`STAT wasrec` 的零段、重复块、裁切、直流与左右相关只记录。末行与错误行的写法见[接收控制器的测试](../controller/testing.md#末行与错误行)。

`HRX-CAP-AUD:audio-disable`（`board-checks.psd1`，`hrx-check -Mode audio-disable -Sec 12` 一步约 25 秒，预算 55 秒）：在录音中停用再启用采集设备，无人值守，要求信号源在送音频（原音频代号为 `VALID` 0 或 `NOT_PCM` 4，否则切片判 `SKIP`）。录音 1 秒后先读一次 `ready` 的音频代号（须仍为原值），再停用 `ACPI\RKCP3008\0`，等 300～500 ms 后读 `ready` 音频代号（应变成非原值，或 `readycode` 为 5/6/7 时音频不可用）、要求输入音频驱动日志出现 `audif: status … valid 0` 与 `stream: mode: silence clock started`；再等 1 秒启用，等 1 秒后轮询音频代号回到原值（最多 10 秒，DP-HDMI 源重锁加重绑音频约 7.1 秒）、日志出现 `valid 1` 与 `stream: mode: dma started`（最多 5 秒）。另判录音不中断（退出码 0、`recorded:` 行在）、帧数等于采样率 × 12（差不超过一个 10 ms 包）、设备恢复为 `OK`、输入音频驱动日志没有 E 行。切片判 `INVALID`（skipped）或 `SKIP` 时只出一行 `SKIP` 并带读数。

`HRX-CAP-AUD:audio-edid`（`board-checks.psd1`，`hrx-check -Mode audio-edid -Sec 10` 一步约 35 秒，预算 40 秒）：录音中做 EDID 的音频变体 v4/v5。录音 1 秒后 `hrxdiag replug 200 4`（SAD 只 44.1 kHz），约 3 秒读 `readycode` 的 audio、`hrxdiag audio` 的 sample rate、`hrxdiag signal` 的音频 InfoFrame 与 `audif: status`/`endpoint: format change` 日志：驱动或源侧到 44100 Hz 判源跟随；源没换（仍 48000）判 `SKIP` 并写 `source ignored sample_rate`；源侧已是 44100 而驱动仍报 48000 判 `FAIL`。约 4 秒 `replug 200 5`（QS 0）只记录（不可观测），约 6 秒 `replug 200 0` 恢复缺省 EDID 并核对回到原采样率；三次脉冲都必须在 10 秒录音窗口内，超出写 ERR 与时刻。录音帧数/退出码/无 E 行照判。切片判 `INVALID`（skipped）或 `SKIP` 时只出一行 `SKIP` 并带读数。

`HRX-CAP-AUD:shutdown-log`（`board-checks.psd1`，默认不重启，读一次日志约 2 秒，预算 20 秒）：默认切片不再整板重启。前提是这次开机已有 `hdmirxaud: driver entry: version <a.b.c.d>`、上一次正常关机（前一行是关机通知那一行）、上一次开机的 hdmirxaud 版本等于现装版本（现装版本取 `rk3588hdmirxaud.sys` 的文件版本）。entry 行没有版本（旧驱动）时只出一行 `SKIP` 并写"需要一次重启/合组重启"，不判 `FAIL`。可选 `shutdown-reboot` 切片（`Attended`，声明 `RebootShare = 'boot'` 与同批其它合组重启切片合用一次整板重启，实测约 160 秒，预算 180 秒）不进入日常批次，前提不成立时补证。各片的前提不同：`level` 要外接 HDMI 信号源接在 `HDMI IN` 并在放声音（没有信号源时切片判 `INVALID`，skipped）；`audio-disable` 与 `audio-edid` 要接信号源（`audio-disable` 要在送音频）；`idle` 与 `shutdown-log` 不接信号源也能跑。

## 开发板判据（需要有人在场；第 1～3 步核对采集驱动一侧，见 controller 模块的 testing.md）

前置：装带音频节点的测试表（`ACPITABL-audio.DAT`）与带 `hdmirxaud\`、`pl330dma\` 的驱动包，`HdmiRxEnable` 为 1，外接信号源播放持续的声音（第 0 步除外）。

0. 无信号源时的启动与收尾：不接信号源重启——开机不蓝屏，`ACPI\RKCP3009\0` 为 `OK`；`hdmirxaud-kernel.log` 在 `add device` 之后有 `add device: device state NotDisableable = WdfFalse (disable allowed)`，在 `prepare hardware` 之后依次有 `prepare: memory 0xFDDF8000+0x1000 …`、`prepare: _DSD rockchip,dma = "DMA2", rockchip,rx = 21 (8-byte integer)`、`audif: callback \Callback\RkHdmiRxAudio registered …`、`i2s: prepare: PMU1 … mapped …`、`i2s: prepare: pl330dma interface ready on \DosDevices\DMA2 (request 21)`、`endpoint: circuit HdmiIn1 added …` 与 `prepare hardware done`。`pnputil /disable-device` 与 `/enable-device` 各一次，不蓝屏，命令在数秒内返回；停用前 `DEVPKEY_Device_DevNodeStatus` 含 `DN_DISABLEABLE 0x2000`（下层 ACPI 报 `PNP_DEVICE_NOT_DISABLEABLE`，驱动在 `EvtDeviceAdd` 置 `WdfFalse` 改写，见 [design.md](design.md) 的"设备可停用"），`release hardware` 与 `release hardware done` 之间有 `endpoint: release: the endpoint work item is idle and freed`、`endpoint: circuit removed (release hardware)`、`i2s: release: 3 mapping(s) …` 与 `audif: … unregistered (release hardware)`。启动失败时设备报错误码，日志有一行写出失败的步骤、对象与状态码，随后的释放硬件不蓝屏。没有信号源时插孔仍报告已连接，录音端点保持活动状态（`DeviceState` 为 `0x1`）。
1. 设备、接口与端点：
   - `Get-PnpDevice -InstanceId 'ACPI\RKCP3009\0'` 状态为 `OK`，驱动为 `rk3588hdmirxaud`。
   - `pnputil /enum-interfaces /enabled` 中 `ACPI\RKCP3009\0` 启用六个引用串为 `HdmiIn1` 的接口：`KSCATEGORY_AUDIO` `{6994ad04-93ef-11d0-a3cc-00a0c9223196}`、`KSCATEGORY_CAPTURE` `{65e8773d-8f56-11d0-a3b9-00a0c9223196}`、`KSCATEGORY_REALTIME` `{eb115ffc-10c8-4964-831d-6dcb02e6f23f}`，以及 `Acx01000.sys` 自动注册的 `{2c6bb644-e1ae-47f8-9a2b-1d1fa750f2fa}`、`KSCATEGORY_TOPOLOGY` `{dda54a40-1e4c-11d1-a050-405705c10000}`、`KSCATEGORY_RENDER` `{65e8773e-8f56-11d0-a3b9-00a0c9223196}`（来源见 [design.md](design.md) 的"HRX-CAP-AUD-EP 录音端点"）。
   - 录音端点按注册表 `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Capture` 核对：运行以下只读脚本，核对存在一项适配器名（`{b3f8fa53-0004-438e-9003-51a46e139bfc},6`）为 `ROCK 5T HDMI Input`、所属设备（`{b3f8fa53-0004-438e-9003-51a46e139bfc},2`）指向 `ACPI\RKCP3009\0` 的端点；无论是否接入有效音频信号源，只要设备在运行，`DeviceState` 均为 `0x1`（`DEVICE_STATE_ACTIVE`）；端点类型描述（`{a45c254e-df1c-4efd-8020-67d146a850e0},2`）为 `HDMI Input`（不得为 `Microphone`），`FormFactor`（`{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},0`）为 `7`（`UnknownDigitalPassthrough`，不得为 `4`）。

     ```powershell
     $r = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Capture'
     Get-ChildItem $r | ForEach-Object {
       $st = (Get-ItemProperty $_.PSPath).DeviceState
       $p = Join-Path $_.PSPath 'Properties'
       $pr = Get-ItemProperty $p -ErrorAction SilentlyContinue
       $n = $pr.'{a45c254e-df1c-4efd-8020-67d146a850e0},2'
       $d = $pr.'{b3f8fa53-0004-438e-9003-51a46e139bfc},6'
       $i = $pr.'{b3f8fa53-0004-438e-9003-51a46e139bfc},2'
       $f = $pr.'{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},0'
       'state 0x{0:x} | form {1} | {2} | {3} | {4} | {5}' -f [uint32]$st, $f, $n, $d, $i, $_.PSChildName
     }
     ```
2. 列设备与格式：`ffmpeg -hide_banner -list_devices true -f dshow -i dummy` 列出该端点；DirectShow 的音频设备名取自它。
3. 录 10 秒：`ffmpeg -hide_banner -f dshow -sample_rate <fs> -channels 2 -i audio="<设备名>" -t 10 C:\rock5t\hdmirx\frames\rec<fs>.wav`，`<fs>` 取 `hrxdiag audio` 报的采样率（开发板实测 48000）；时长 10 秒（±1%）、采样率与声道数等于驱动报的值、2 声道；`ffmpeg -hide_banner -i rec<fs>.wav -af astats -f null -` 的 `RMS level dB` 高于 −50 dB；取回听一遍，声音与信号源一致、无断续。
4. 拔线：录音中（`-t 30`）拔线 10 秒再插回——录音不中断、时长 30 秒；拔线一段为静音（`astats` 对该段 RMS 低于 −80 dB，用 `-ss`、`-t` 截取）；插回后声音恢复；`hrxdiag audio` 在拔线期间无效，`hdmirxaud-kernel.log` 依次记录状态行 `audif: status: …, valid 0, …`、流切入静音时钟 `stream: mode: silence clock started …`、插回状态行 `audif: status: …, valid 1, …` 与恢复接收 `stream: mode: dma started …`，不出现插孔断开日志与中途 `stream: destroy`。
5. 换采样率（信号源能改时）：信号源改采样率——`hrxdiag audio` 报新的值（开发板实测改 44.1 kHz 时为 44100）；以原来的采样率运行中的录音变为静音，日志有格式变化一行（例如 `endpoint: format change: stream 48000, input 44100 …`）；重新录音按驱动新报的采样率录到声音。
6. 收尾（切片 `HRX-CAP-AUD:audio-disable`，无人值守，要求信号源在放声音（audio code `VALID` 0 或 `NOT_PCM` 4）；无声音或源不送音频时切片判 `SKIP` 并写读数）：`hrx-check.ps1 -Mode audio-disable -Sec 12` 起
   `wasrec` 录 12 秒，1 秒后 `pnputil /disable-device ACPI\RKCP3008\0`，再 1 秒后 `/enable-device`，等录音结束。判录音不中断
   （退出码 0、`recorded:` 行在）、帧数等于采样率 × 12（差不超过一个 10 ms 包）、设备恢复为 `OK`、输入音频驱动日志没有 E 行、
   录音期间有 `stream: mode: silence clock started` 或 `dma started` 的行。停用再启用 `ACPI\RKCP3009\0` 各一次仍按第 0 步手工核对。
7. 失败处理：录音断续或位置报错时取回 `C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log`，按最后的模式行（`stream: mode: …`）定位；调试开关 `RxSelfTest` 为 1 重启可单独看 I2S7 与 DMA（见 [reference.md](reference.md)）。
8. 关机通知（切片 `HRX-CAP-AUD:shutdown-log`，默认不重启，无人值守）：读跨开机追加的
   `C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log`。最后一次 `hdmirxaud: driver entry: version <a.b.c.d>` 是这次开机的第一批行，紧在它前面的一行就是
   上一次开机落盘的最后一行：应为 `shutdown notification: the log file is flushed and closed; later lines stay in the memory ring`，
   不应为 `audif: status: generation …`。前提是这次开机已有 entry（日志最后写入晚于本次开机），上一次正常关机，且上一次开机的
   hdmirxaud 版本等于现装版本（现装版本取 `rk3588hdmirxaud.sys` 的文件版本）；日志 entry 行没有版本时记 `absent`，按前提
   不满足只出一行 `SKIP` 并带读数，写明需要一次重启或合组重启。可选切片 `HRX-CAP-AUD:shutdown-reboot`（`Attended`，整板重启
   一次，不进日常批次）用于前提不成立时补证。不满足时按出现的行判断停在哪一步：有 `add device: WdfDeviceInitAssignWdmIrpPreprocessCallback for IRP_MJ_SHUTDOWN -> 0x…` 或 `prepare: IoRegisterShutdownNotification for IRP_MJ_SHUTDOWN -> 0x…` 一行时，登记失败（行里带状态码，设备仍正常），关机时只走离开 D0 的兜底；两行都没有这一行时，框架把 `IRP_MJ_SHUTDOWN` 交给预处理回调这一步没有发生，改用控制设备对象的关机通知（见 [design.md](design.md) 的日志一条）。这一条只能上板判：关机通知由框架与 I/O 管理器调用，没有可主机单测的纯函数。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module HRX-CAP-AUD[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

- `acpi/gpu0-ssdt.asl` 里的 `Device (HRXA)` 归 [ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`），这个文件还含其它设备的节点，不写进源码行。
- 社区仓库 `drivers/dma/pl330dma/threads.c` 的补丁不在本仓库，不写进源码行；`DMAC2` 由社区驱动提供。
- 主机单测的骨架 `test/hosttest_hrx.c`、共用头 `test/hrx/hosttest_hrx.h` 与 `test/run-hrx.ps1` 与另外三个采集模块共用，本模块的组在 `test/hrx/test_audio.c`，都不写进源码行；`L2` 一项运行它。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:hdmirx/hrx_audio.c`、`gpu-win:hdmirx/hrx_audio_if.h`、`gpu-win:hdmirxaud/` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-hrx.ps1` | `^SELFTEST-HRX: PASS$` |
| `idle` | 切片 | `HRX-CAP-AUD:idle` | — |
| `level` | 切片 | `HRX-CAP-AUD:level` | — |
| `audio-disable` | 切片 | `HRX-CAP-AUD:audio-disable` | — |
| `audio-edid` | 切片 | `HRX-CAP-AUD:audio-edid` | — |
| `shutdown-log` | 切片 | `HRX-CAP-AUD:shutdown-log` | — |

- `idle` 无人值守，不需要信号源：没有信号源时端点保持活动、静音时钟录出全零即通过。
- `level` 无人值守，但要事先把外接信号源接在 `HDMI IN` 并在放声音；没有信号源时切片判 `INVALID`（skipped）。
- `audio-disable` 无人值守，要信号源在送音频，不需要有人在场；录音中停用再启用采集设备，判音频代号 `VALID/NOT_PCM → 非原值 → 原值`、`valid 0/1` 日志、录音不中断与设备恢复。
- `audio-edid` 无人值守，要信号源；录音中写 v4（SAD 44.1 kHz）与 v5（QS 0）EDID，判源跟随 44.1 kHz 与恢复原采样率，v5 只记录。
- `shutdown-log` 无人值守，默认不重启（约 20 秒），不需要信号源；它只判上一次开机落盘的最后一行与版本前提。
  可选 `shutdown-reboot` 声明 `RebootShare = 'boot'`，可与同批其它合组重启切片合用一次整板重启（单跑约 160 秒，预算 180 秒），`Attended`，不进日常批次。

## 验证记录

| 驱动包 | 结论 |
|---|---|
| 30.0.1122.511（2026-11-22） | 信号源 48 kHz 立体声，`wasrec` 录 10 秒：不满足。会话 0 与会话 1 都是 `IAudioClient_GetMixFormat(client, &format) failed: HRESULT 0x80070032` |
| 30.0.1122.511（2026-11-22） | `ffmpeg -f dshow` 录 10 秒：不满足。`Could not find output pin from audio only capture device.` |
| 30.0.1122.511（2026-11-22） | 录音端点的设备格式（记录）：HDMI 输入端点的 `PKEY_AudioEngine_DeviceFormat` 为空（0 字节）；板载麦克风端点为 48 字节（`WAVE_FORMAT_EXTENSIBLE`，2 声道，48000 Hz，16 位） |
| 30.0.1122.511（2026-11-22） | 删去录音端点节点、停用并启用 `ACPI\RKCP3009\0` 后，端点描述名不是 `Microphone`：不满足。同一编号重建为 `state 0x1 \| desc Microphone \| iface ROCK 5T HDMI Input` |
| 30.0.1122.511（2026-11-22） | 该包的记录：拔线约 9 秒再插回时插孔状态跟随，`endpoint: jack: connected 1 -> 0`，插回后 `0 -> 1 (generation 3, input fs 48000)`。现行行为是插孔恒报已连接（`hdmirxaud/aud_calc.h` 的 `AudCalcJackConnected`），见 [design.md](design.md) 的"录音端点"一节 |
| 30.0.1122.511（2026-11-22） | 拔线期间录音不中断：无法判定。录音一路启动即退出（`audio exit -5`） |
| 30.26.1217.1818（2026-12-18） | 外接信号源（Steam Deck PipeWire 48 kHz 立体声，开发板实测，板上 `hdmirxaud` `30.26.1212.2241`）：`HRX-CAP-AUD:idle` PASS（11/11，`ACPI\RKCP3009\0 OK`，端点 `HDMI Input` / `FormFactor 7`，`wasrec` 48000 帧，0 E 行）；`HRX-CAP-AUD:level` PASS（`smoke` 10/10 + `audio` 4/4，`48000 Hz`，`N=6144 CTS=148500`，`fifo level 527`，`ovf/unf/resets` 增量 `0/0/0`，`wasrec` 峰值 `-8.73 dBFS` / RMS `-11.96 dBFS`，`i2s7 nonzero 95631/96112 peak 12000`，与源振幅 `12000` 逐比特一致）。另用 `ffmpeg -f dshow -sample_rate 48000 -channels 2` 录 10 s 双音阶立体声旋律（`9.944 s`、`477312` 帧、`L/R peak 12001`、`-8.72 dB`、`Flat factor 0`、`mean_\|L-R\|=9249`、`zero_runs>=5ms=0`），取回试听无爆音/无断续、双声道分离清晰。`HRX-CAP-AUD:audio-disable` 停用侧 `valid 1->0` 与切换静音时钟及 0 E 行全部通过，但恢复侧因 Steam Deck+扩展坞重锁视频+重绑 HDMI 音频耗时约 `7.1 s`（超过脚本 `3 s` 录音与 `3 s` 恢复窗），且 `tools/board/wasrec.c:539` 总超时仅多给 `+10 ms` 致切换停 DMA 延迟拖丢末包（`143520/144000`）；`audio-edid` 与 `replug` 共用 `ConvertFrom-HrxReplug`，待修 `KeQueryInterruptTimePrecise` 6 处与脚本/工具窗后复测 |
| 30.26.1222.2231（2026-12-22） | 没有信号源，Windows 26300.10251：`ACPI\RKCP3009\0` 为 OK，`pnputil /restart-device` 之后仍为 OK，录音端点 `HDMI Input` 存在，`hdmirxaud-kernel.log` E 行 0。已加载的 `.sys` 中仅有 `aud_stream.c`，不含本机路径。未测试录音 |
