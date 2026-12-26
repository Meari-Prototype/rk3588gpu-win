# HDMI 音频的设计

本文件写 HDMI 音频的方案比较与选择、各部分的归属、ACPI 节点的放置，以及 GPU 内核驱动与音频驱动之间的接口。硬件链路与寄存器取值见 [platform.md](platform.md)，社区驱动的行为见 [Rockchip Windows 社区驱动与固件 ACPI](../../external/rockchip-windows-drivers/README.md)。

## 概述

HDMI 音频由社区音频驱动与本项目的 GPU 内核驱动分工完成：

| 部分 | 归属 | 来源 |
|---|---|---|
| 音频流、I2S 格式与分频、DMA 传输、音频端点 | `csaudiork3x`、`rk3xi2sbus`、`pl330dma` | 社区驱动，原样使用上游 `v0.2` 预编译包 |
| I2S5、I2S6 的 ACPI 节点与 MCLK | 本项目的测试 ACPI 表；随后提交上游固件 | 新写，按固件 I2S0 节点的写法 |
| HDMI 控制器的音频寄存器：输入接口、N 与 CTS、通道状态、音频信息帧、打开与关闭 | GPU 内核驱动，[音频包与时钟再生](packets/README.md)（`DSP-AUD-PKT`） | 新写 |
| ELD 的构造、连接状态的通知 | GPU 内核驱动，[ELD 与插拔通知](eld/README.md)（`DSP-AUD-ELD`） | 新写；ELD 的构造可以移植 Linux 的 MIT 代码 |
| 插孔状态、显示器信息与容器 ID 的上报 | `csaudiork3x` 的补丁，[HDMI 音频驱动](audio-driver/README.md)（`DSP-AUD-DRV`） | 社区驱动的补丁，回馈上游 |

能力分两层：

1. 基本播放：不依赖驱动间接口。GPU 内核驱动在每次链路设置之后，按固定格式（2 声道、48 kHz、16 位 PCM）打开音频包；`csaudiork3x` 按原样运行，插孔一直报告"已连接"。
2. 插孔与显示器信息：依赖驱动间接口。GPU 内核驱动提供 ELD、连接状态与容器 ID；补丁后的 `csaudiork3x` 据此报告插孔状态与显示器信息，并在变化时通知系统。

- 固定格式的原因：`csaudiork3x` 仅支持 48 kHz、16 位、2 声道 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/speakerwavtable.h:19-25]。支持 HDMI 音频的显示器都必须接受 2 声道 PCM 的基本音频 [推断]，依据是 CTA-861 的"基本音频"定义，原文未查阅。
- 第一个口在 `FirstPortModeset` 为 0 时，GPU 内核驱动不访问 hdmi0，该口没有本驱动配置的 HDMI 音频；开关为 1 时换模式与整组写回之后配置，不换模式的提交之后音频包没打开或字符率变了时也配置，与第二个口同一份写入计划。

## 方案比较：由谁写 HDMI 控制器的音频寄存器

| 方案 | 做法 | 换模式与热插拔 | 社区驱动的改动 | 回馈上游 | 结论 |
|---|---|---|---|---|---|
| A | GPU 内核驱动在点亮、换模式、写回与热插拔重连之后，按固定格式打开音频包 | 每次链路设置之后重写，N 按新的字符率计算 | 无 | 无需 | 采用，作为基本播放 |
| B | 两个驱动之间建接口：音频驱动在流开始时传格式，GPU 内核驱动写寄存器；GPU 内核驱动传 ELD 与插拔 | 换模式与插拔经接口通知音频驱动 | `csaudiork3x` 约 250 行，`rk3xi2sbus` 约 10 行 | 补丁可以提交上游；接口头文件放进上游的 `drivers/include/` | 采用于插孔与显示器信息。格式参数在 `csaudiork3x` 支持多种格式之后再加进接口 |
| C | 固件开机时配好 | N 依赖字符率，换模式后失效；第二个口由 GPU 内核驱动点亮，固件不配置它 | 无 | 要改固件的 HDMI 库并烧写 | 否决 |

- 方案 A 不改社区驱动，上游已发布的二进制即可出声，同一份上游驱动在其他 RK3588 平台上的用法也不变。
- 方案 A 与 Linux 的做法一致：Linux 关闭音频流时仍保持 ACR、音频采样包与音频信息帧发送 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:503-520]。
- 方案 C 的固件改动无人维护：固件的 HDMI 库不写任何音频寄存器（见 [Rockchip Windows 社区驱动与固件 ACPI › HDMI 音频的上游现状](../../external/rockchip-windows-drivers/README.md#HDMI%20音频的上游现状)）。

## 方案比较：驱动间接口的形式

Windows 没有 SoC 显示驱动与音频驱动之间的标准接口。

| 形式 | 生命周期 | 结论 |
|---|---|---|
| 命名回调对象（`ExCreateCallback`、`ExRegisterCallback`、`ExNotifyCallback`） | 双方都不持有对方的设备对象。GPU 设备停止时，GPU 内核驱动注销自己的回调；再次启动时重新登记并广播状态 | 采用。`csaudiork3x` 已用同类机制 `\CallBack\CsAudioCallbackAPI` 与编解码器驱动通信 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/csaudioapi.cpp:28] |
| `IRP_MN_QUERY_INTERFACE` 发送到显示适配器，由 `DxgkDdiQueryInterface` 回答 | 音频驱动持有显示适配器设备栈的引用，须登记目标设备通知，在 GPU 设备移除前释放，否则 GPU 设备无法重启 [推断] | 否决。微软文档把该 DDI 写作显示驱动与其子设备驱动之间的通信机制，I2S 节点是 ACPI 设备，不是显示适配器的子设备 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_query_interface] |
| 设备接口加 IOCTL | GPU 内核驱动是 WDDM 微型端口驱动，派遣例程归 dxgkrnl，驱动无法直接接收 IOCTL [推断] | 否决 |
| ACPI `_DSM` | AML 无法取得 GPU 内核驱动里的 ELD 与连接状态 | 否决 |

## 驱动间接口

### 约定

- 回调对象名：`\Callback\RkHdmiAudio`。
- 双方都以 `Create` = TRUE、`AllowMultipleCallbacks` = TRUE 调用 `ExCreateCallback`，再调用 `ExRegisterCallback` [SDK: km/wdm.h:27773-27815]。因此两个驱动的加载先后不影响接口。
- 一次通知调用 `ExNotifyCallback`：`Argument1` 指向下面的消息，`Argument2` 为 NULL。每个登记的回调都收到每条消息，按 `Type` 取舍。
- IRQL：仅在 PASSIVE 调用。GPU 内核驱动在通知时不持有 `Disp->Lock` 与 `Disp->Ddc.DdcLock[]`。回调函数复制消息后立即返回，不在回调中等待。
- 兼容：先比 `Size` 与 `Version`；无法识别的 `Type` 忽略；以后的版本仅在末尾追加字段。

### 消息

| 字段 | 类型 | 含义 |
|---|---|---|
| `Size` | `ULONG` | 消息的字节数 |
| `Version` | `ULONG` | 1 |
| `Type` | `ULONG` | 1 = 状态（GPU 内核驱动发出），2 = 查询（音频驱动发出） |
| `Port` | `ULONG` | 0 = hdmi0（丝印 HDMI 1），1 = hdmi1（丝印 HDMI 2），2 = DP0（目标 2） |
| `Flags` | `ULONG` | bit0 = 显示器已连接且 EDID 有效；bit1 = 显示器声明支持音频；bit2 = 音频包已打开 |
| `EldLength` | `ULONG` | ELD 的字节数，0～128 |
| `Eld` | `UCHAR[128]` | CEA-861 第 2 版 ELD |
| `ContainerId` | `GUID` | 该显示器的容器 ID，全 0 表示未知 |

- 状态消息：GPU 内核驱动在以下时刻对相关的口发出：设备启动完成、显示器接上、拔掉、换模式、EDID 变化、设备停止（`Flags` = 0）。
- 查询消息：音频驱动启动时发出，填好 `Port`。GPU 内核驱动的回调在同一缓冲区内填入状态字段，并把 `Type` 改为 1 后返回。返回后 `Type` 仍为 2，表示 GPU 内核驱动不在，音频驱动按基本播放的行为工作。
- ELD 的字节布局与 Linux 的 `drm_edid_to_eld` 相同：显示器名、CTA 版本、厂商与产品码、至多 15 个短音频描述符、扬声器分配、连接类型 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5704-5776][参考: ext-src/linux-hdmi-audio/include/drm/drm_eld.h:14-67]。连接类型由驱动按口给出：两个 HDMI 口写 HDMI（0），目标 2（DP0）写 DP（1），见 [ELD 与插拔通知 › 连接类型](eld/README.md#连接类型)。
- 容器 ID 取系统为该显示器生成的值，GPU 内核驱动在 `DxgkDdiGetChildContainerId` 中已经取得（见[显示器容器 ID](../monitors/container-id/README.md)），并在显示上下文里按口记下（`driver/dispout_child.c`），供消息与查询应答使用；没有取得时全 0。
- 实现在 `driver/dispout_audio.h`（消息与状态的布局、`Size` 与 `Version` 的检查、状态构造与查询应答的纯函数）与 `driver/dispout_audio.c`（回调对象的按需建立、登记与注销、状态快照与工作项通知、查询应答）。状态在显示锁内造好并存进本模块，通知由系统工作项发出，因此发出时既不持 `Disp->Lock`，也不持 `Disp->Ddc.DdcLock[]`；回调里只复制快照并立即返回。

### 端口的对应

- I2S 节点的 `_DSD` 新增键 `rockchip,hdmi-port`，取 0 或 1。
- `rk3xi2sbus` 把它读进 `RK_TPLG` 末尾新增的字段；`csaudiork3x` 按长度复制该结构，旧版本的总线驱动不提供这个字段 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:67-74]。
- 字段缺失时，`csaudiork3x` 不使用接口，按基本播放的行为工作。
- 未打补丁的 `rk3xi2sbus` 忽略这个键，节点可以先写上 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/rk3xi2sbus/rk-tplg.cpp:142-161]。

### 音频驱动侧的上报

| Windows 属性或事件 | 取值 | 依据 |
|---|---|---|
| `KSJACK_DESCRIPTION` 的 `IsConnected` | `Flags` 的 bit0 与 bit1 都为 1 | [SDK: shared/ksmedia.h:8224-8234] |
| `KSJACK_DESCRIPTION2` 的 `JackCapabilities` | `JACKDESC2_PRESENCE_DETECT_CAPABILITY` | [SDK: shared/ksmedia.h:8256] |
| `KSPROPERTY_JACK_SINK_INFO` | `ConnType`：有 ELD 时取 ELD 字节 5 的 bit3:2，`01` 为 DisplayPort、其余为 HDMI；没有 ELD 时按 ACPI 的 `rockchip,hdmi-port` 取，2 为 DisplayPort、0 与 1 为 HDMI。厂商码与产品码取 ELD 字节 16～19；`AudioLatency` 取 ELD 字节 6；`SinkDescription` 取 ELD 的显示器名；`AICapable` 取 ELD 字节 5 的 bit1 | [SDK: shared/ksmedia.h:8236-8254] |
| `KSPROPERTY_JACK_CONTAINERID` | `ContainerId` | [SDK: shared/ksmedia.h:8162] |
| `KSEVENT_PINCAPS_JACKINFOCHANGE` | 收到的状态与上一次不同时发出 | [SDK: shared/ks.h:1370-1376] |

- `csaudiork3x` 已有发出拓扑事件的 `GenerateEventList` 与 WaveRT 的 `PinCapsChange` 事件处理，补丁在其上增加插孔事件 [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/basetopo.cpp:629-670][参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Main/minwavert.cpp:1224-1240]。
- 系统按容器 ID 把 HDMI 音频端点与显示器归到同一台设备下 [推断]。

## ACPI 节点的放置

| 位置 | 生效条件 | 谁能用 | 结论 |
|---|---|---|---|
| 本项目的测试 ACPI 表（`ACPITABL.DAT`） | 测试签名模式；改表后重启 | 安装本项目驱动包的用户 | 开发与验证用 |
| 固件 DSDT（`edk2-rk3588` 的 `I2s.asl`） | 烧写固件 | 所有使用该固件的用户与发行版 | 验证通过后提交上游 |

测试 ACPI 表里的两个节点：

| 项 | 第一个口 | 第二个口 |
|---|---|---|
| 节点名 | `\_SB.I2H0` | `\_SB.I2H1` |
| `_HID`、`_UID` | `"RKCP3003"`、5 | `"RKCP3003"`、6 |
| `_CRS` | `0xFDDF0000` 一页，GSIV 217 | `0xFDDF4000` 一页，GSIV 218 |
| `_DSD` | `rockchip,dma` = `"DMA2"`，`rockchip,tx` = 2，`rockchip,tplg` = `"hdmi"`，`rockchip,hdmi-port` = 0 | `"DMA2"`、4、`"hdmi"`、1 |
| `_DEP` | 方法：`CondRefOf` 成立时返回含 `\_SB.DMA2` 的包，否则空包 | 同第一个口 |
| `_INI` | 写 `CLKSEL_CON140`：源选 AUPLL、分频值 0；写 `CLKSEL_CON141` = `0x00010040`；写 `CLKSEL_CON142`：MCLK 选小数分频 | `CLKSEL_CON144`、`CLKSEL_CON145`、`CLKSEL_CON146` 同理 |
| `_STA` | 固件已有 `\_SB.I2S5` 时返回 0，否则返回 `0xF` | 以 `\_SB.I2S6` 判断 |

- 节点名不用 `I2S5`、`I2S6`：当固件以后也定义这两个名字时，测试表与 DSDT 重名，整张测试表加载失败，GPU 设备随之消失 [推断]。
- `_STA` 用 `CondRefOf` 判断固件节点是否存在。固件提供节点之后，测试表的两个节点自动隐藏，无需改表。
- 测试表不用 `External` 引用固件的 `FRBA` 方法，小数分频直接写常数。`csaudiork3x` 不调用 `_DSM`，测试表的节点不提供 `_DSM`。
- 实现在 `acpi/gpu0-ssdt.asl`。`_DEP` 是方法：`CondRefOf` 成立时返回含固件 DSDT 的 `\_SB.DMA2` 的包，否则返回空包（写成 `Name` 数据对象时这个名字在表载入时就要解析，固件没有该设备时整表能否载入没有参考）；表头声明一条 `External (\_SB.DMA2, DeviceObj)`；`I2S5`、`I2S6` 只出现在 `CondRefOf` 里，不声明 `External`。
- `_INI` 的三个写入值按高 16 位写使能掩码折算：第一个口 `CLKSEL_CON140` = `0x07E00400`、`CLKSEL_CON141` = `0x00010040`、`CLKSEL_CON142` = `0x00030001`；第二个口为 `CLKSEL_CON144` = `0x01F80100`、`CLKSEL_CON145`、`CLKSEL_CON146`。逐项表见 [ACPI 表 › HDMI 音频的两个 I2S 节点](../../install/acpi/README.md#HDMI%20音频的两个%20I2S%20节点)。
- 板上同一时间仅有一张 `ACPITABL.DAT`，两个节点与 `\_SB.GPU0` 写在同一张表里（见 [ACPI 表](../../install/acpi/README.md)）。

两张表的分工：`tools/build-ssdt.ps1` 每次同时编出两份，`acpi/out/ACPITABL.DAT` 不含音频节点，`acpi/out/ACPITABL-audio.DAT` 的 GPU0、HRX0、USBC 三个设备与它逐字相同，只多 `I2H0`、`I2H1` 两个节点。生成驱动包时 `tools/build.ps1` 把含音频节点的表作为包根 `ACPITABL.DAT`，把不含节点的表存为 `ACPITABL-no-audio.DAT`；`tools/install-gpu.ps1` 缺省装包根的表，给 `-NoAudioNodes` 时才改装 `ACPITABL-no-audio.DAT`，不需要在板上手工换表。为什么保留不带节点的表：带音频节点的表曾在旧驱动上触发 `0x124` 异步总线错误，定位为驱动读取只写寄存器 `AUDIO_INTERFACE_CONTROL0`（`0x82C`）；现行驱动不读它，缺省安装含两个节点的表，原因与寄存器清单见 [HDMI 音频 › 新表下启用 GPU 设备时的总线错误](platform.md#新表下启用%20GPU%20设备时的总线错误)。
- `_INI` 的掩码覆盖范围是按 Linux 的时钟表定的，不含同一个寄存器里别的时钟的选择器：`CLKSEL_CON140` 的 `0x07E0` 只覆盖源选择与源分频，bit0（HDMI 接收的音频时钟）与 `[2:1]`、`[4:3]`（EDP0、EDP1 的 200 MHz 时钟）保持固件值；`CLKSEL_CON146` 的 `0x0003` 只覆盖 MCLK 选择器，bit7 与 `[6:2]`（I2S6_8CH_RX）保持固件值。不写这些位的原因：本项目的音频只用发送方向，写别的时钟会改动与本设备无关的通路。

提交上游时的固件改动：

1. `I2s.asl` 增加 `I2S5`、`I2S6` 两个节点，以新的 PCD 控制，写法与 I2S0 相同（`_INI` 调 `_DSM` 功能 1，`_DSM` 读 `CLKSEL_CON140` 或 `CLKSEL_CON144` 的分频值）。
2. `RK3588SetupAudio` 用 CRU 库的接口设置 I2S5、I2S6 的源选择器与 MCLK 选择器，不直接写寄存器。CRU 库是否已有这些时钟项，须先核对；`RK3588.h` 已定义两组寄存器的选择字段 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/Include/RK3588.h:5061-5075]。
3. ROCK 5T 平台打开该 PCD。

## GPU 内核驱动的接入点

| 时刻 | 动作 |
|---|---|
| 第二个口点亮，清 avmute 之后 | 配置音频，见 [platform.md › 配置顺序](platform.md#配置顺序) |
| 第一个口换模式之后 | 同上 |
| 第一个口不换模式的提交之后：沿用固件时序、只做第 6 步（`layer only`）、时序与窗口都没变（`no register written`） | 音频包没打开，或字符率与上一次配置时不同，才配置；已按这个字符率打开时不写 |
| 第一个口整组写回之后 | 同上。写回按快照恢复 `PKTSCHED_PKT_EN`，快照里音频包是关的 |
| 显示器接上、链路重新设置之后 | 同上 |
| 第一个口的显示器拔掉或接上（含 `HdmiTestMask` bit0 的模拟） | 不写寄存器：发一次该口的状态（拔掉时 `Flags` 为 0），把音频包记成未打开；接上之后系统的那一次提交据此重新配置 |
| 停止设备、关闭输出 | 不单独关音频：链路关闭后音频包随之停止 |

为什么第一个口要在不换模式的提交之后配置：固件不打开第一个口的音频包，而系统在以下几种情形下的提交都不换第一个口的时序，换模式第 6 步之后的那一次配置不会执行。开发板上这几种情形都没有声音，日志里也没有 `port 0 config` 行（开发板实测，Pixio 接第一个口）：

1. 冷开机：固件把 Pixio 点成 4K60（594 000 kHz），系统第一次提交沿用这条时序，结果是 `layer only`（源 1920×1080 缩放到 3840×2160 的有效区）。
2. 只改源分辨率：目标仍是 3840×2160，结果是 `layer only`。
3. 显示器重新接上：系统按保存的配置提交同一条模式，结果是 `no register written`。
4. 重启 GPU 设备：停止设备的写回按设计不写音频，重新启动之后的第一次提交又是 `layer only`。

运行中把 Pixio 接到第一个口时系统换了模式，换模式之后的那一次配置写了 14 笔并打开了音频包，说明写入计划与访问白名单本身可用，缺的只是这几种提交结果之后的配置。

"已打开"是驱动记下的状态，不读硬件：配置成功时记为打开并记下字符率；设备启动时两个口都记为未打开（停止设备的写回已按快照关掉第一个口的音频包，冷开机时固件也不开）；第一个口拔掉或接上时也记为未打开。整组写回之后不看这份记录，一律配置。判据集中在纯函数 `RkgDispAudioPort0Need`，见 [platform.md › 本项目的两个口写入](platform.md#本项目的两个口写入)。

- 字符率取链路计划的字符率：8 位输出等于像素时钟，10 位输出是像素时钟的 1.25 倍。
- 打开音频包的条件：`CMU_STATUS` 的三路视频时钟与 bit7 音频时钟都开；显示器的 EDID 有 CTA 扩展块，且扩展块头声明支持基本音频。条件不满足时不写音频寄存器，写一行日志说明原因与取值。
- 第一个口的访问白名单增加音频寄存器，方向按 Linux 的访问方式（见 [platform.md › HDMI 控制器的音频寄存器](platform.md#HDMI%20控制器的音频寄存器)）。`0x040` 不加入。
- 接入点都已在代码中接入：第二个口点亮并清 avmute 之后在 `RkgDispModeProgram`，显示器接上并重新设置链路之后在 `RkgDispPort1Connect`；第一个口换模式第 6 步之后在 `RkgDispPort0SetMode`；不换模式的三种提交结果之后在 `driver/dispout_vidpn.c` 的 `RkgDispCommitPort0Mode`（经 `RkgDispModePort0AudioEnsure` 按生效模式算字符率，再由 `RkgDispAudioPort0Ensure` 判），与该提交的记录在同一次持 `Disp->Lock` 里；整组写回之后在 `RkgDispModeRestoreBody`（只在该路径持 `Disp->Lock` 时配置，停止设备的写回只写一行原因）；第一个口拔插之后在 `driver/dispout_hpd.c` 的 `RkgDispHpdChangePort0`（经 `RkgDispAudioPort0Hotplug`，只发状态、不写寄存器）。配置入口是 `RkgDispAudioPort1Apply`（两个口共用），第一个口的读写经 `driver/dispout_hdmiqp.c` 的音频访问入口过白名单。写入次序与条件见 [platform.md › 本项目的两个口写入](platform.md#本项目的两个口写入)。

## 风险

| 未确认的事项 | 后果 | 开发板判据 | 不满足时的做法 |
|---|---|---|---|
| MCLK 为 256 倍采样率时，控制器测量的 CTS 是否正确 | 显示器恢复的采样率偏差：音调不对、周期性断音或测试音上叠着杂音 | 开发板实测：594 MHz 下交给控制器测量时播放带杂音，74.25 与 148.5 MHz 下固定写入时没有。现行做法是有整数 CTS 时一律固定写入（见 [platform.md › 固定写入与控制器测量](platform.md#固定写入与控制器测量)），固定格式 48 kHz 下不再交给控制器测量。判据：4K60 与 1080p60 各播放一段测试音，没有杂音，见 [packets/testing.md](packets/testing.md) | 固定写入后 4K60 仍有杂音时，MCLK 改为 128 倍，为 `csaudiork3x` 增加 `rockchip,mclk-fs` 键 |
| 开机后 I2S5、I2S6 的门控与复位状态 | `rk3xi2sbus` 访问寄存器时总线错误 | 已采集：读 `CLKGATE_CON59`～`CON63`、`SOFTRST_CON60`～`CON63`，门控全开、复位全解，两张表相同（见 [platform.md › 时钟与复位](platform.md#时钟与复位) 一节的读数表）；仍未在 GPU 驱动启用时采集 | `_INI` 增加开门控、解复位的写入 |
| 两个 `csaudiork3x` 实例能否并存 | 第二个端点不出现 | 设备管理器出现两个 HDMI 端点 | 查 `csaudiork3x` 的全局变量 |
| Windows 是否在 `_STA` 中支持 `CondRefOf` | 节点不出现或测试表加载失败 | 两个节点出现，`\_SB.GPU0` 仍在 | 去掉 `_STA`，固件提供节点后改表 |

`GLOBAL_SWDISABLE`（`0x044`）的初值与可读性已确认，不再列为风险：

- 开发板实测：第二个口开机后读 `0x044` 为 0，bit10 为 0，音频数据通路未关闭。读数见 [platform.md › 新表下启用 GPU 设备时的总线错误](platform.md#新表下启用%20GPU%20设备时的总线错误)。
- 开发板实测：第二个口按写入计划写 14 笔后，播放测试音有声音。记录见 [packets/testing.md](packets/testing.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 以上游 `v0.2` 的 `csaudiork3x`、`rk3xi2sbus`、`pl330dma` 为基础；开发板上装补丁版 `rk3xi2sbus`、`csaudiork3x`，补丁不进本仓库 | 当驱动已能驱动同型号的 I2S 控制器并报告 HDMI 端点时，新写音频驱动是重复工作。因此复用社区驱动，本项目补 HDMI 控制器一侧，并以补丁使 `rk3xi2sbus` 传出 HDMI 口号、`csaudiork3x` 报告 ELD 与插孔状态 | 新写一个 HDMI 音频驱动 | 开发板实测：上游 `v0.2` 的这组驱动经 I2S0 使 3.5 mm 耳机出声 |
| GPU 内核驱动按固定格式打开音频包 | 当 `csaudiork3x` 仅输出 48 kHz、16 位、2 声道时，格式无需协商。因此不依赖接口即可出声 | 等驱动间接口完成后再出声 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Filters/speakerwavtable.h:19-25] |
| 每次链路设置之后重写全部音频寄存器 | 当字符率变化时，N 必须随之变化；整组写回会覆盖 `PKTSCHED_PKT_EN`。因此每次都完整重写，不判断哪些寄存器变了 | 仅在音频流开始时配置（Linux 主线） | [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:811-818] |
| N 与 CTS 取 HDMI 规范的推荐表；表外按算式选 N，CTS 为整数时固定写入，只有没有整数 CTS 时才由控制器测量；N 的选择另加"CTS 不超过 20 位"的上限 | 当 TMDS 字符时钟与 MCLK 同源时，CTS 是常数，固定写入不依赖控制器的测量；开发板上交给控制器测量的 594 MHz 播放带杂音，固定写入的 74.25 与 148.5 MHz 没有。只有没有整数 CTS 时，固定的值才会与实际比例不符、长时间播放累积误差，那时交给控制器测量 | 表外一律由控制器测量（厂商内核的做法）；按主线的 `common_tmds_n_table` 取 594 MHz 的 N = 10240、297 与 594 MHz 的 32 kHz 取 3073 | 开发板实测：594 MHz 测量 CTS 带杂音，148.5 与 74.25 MHz 固定 CTS 没有；[参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:791-801][参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:96-123] |
| 不写 `GLOBAL_SWRESET_REQUEST`（`0x040`） | 当读取 `0x040` 时总线会挂住，本项目把它列为禁止访问；开机后音频数据通路尚未使用过。因此以清 FIFO 代替复位 | 照 Linux 每次写 bit10 | 开发板实测：读 `0x040` 挂住总线 |
| 驱动间接口用命名回调对象 | 当 GPU 设备重启时，持有设备栈引用的接口会阻止移除。因此用不持有设备对象的回调对象 | `DxgkDdiQueryInterface`、设备接口加 IOCTL、ACPI `_DSM` | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/csaudioapi.cpp:28] |
| MCLK 取 256 倍采样率 | 当 `csaudiork3x` 固定 BCLK = MCLK ÷ 4、每帧 64 个 BCLK 时，仅 12.288 MHz 能得到 48 kHz。因此不改社区驱动 | 照 Linux 取 128 倍 | [参考: audio/Rockchip-Windows-Drivers/drivers/audio/csaudiork3x/Source/Utilities/hw.cpp:178-191] |
| ACPI 节点先写进测试 ACPI 表，验证后提交上游固件 | 当节点仅在固件里时，每次修改都要烧写固件。因此先在测试表上开发 | 直接改固件 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/RK3588/AcpiTables/I2s.asl:19-91] |

## 术语

| 术语 | 定义 |
|---|---|
| ELD | EDID-Like Data：由 EDID 中的音频能力整理成的固定格式数据，供音频驱动使用 |
| 命名回调对象 | Windows 内核的回调对象，以 `\Callback\<名称>` 命名，多个驱动可以登记回调并互相通知 |
| 容器 ID | 系统把属于同一台物理设备的多个设备节点归为一组的 GUID |
| 基本音频 | 2 声道 PCM 音频，支持 HDMI 音频的显示器都应接受 |

其余术语见 [platform.md › 术语](platform.md#术语)。
