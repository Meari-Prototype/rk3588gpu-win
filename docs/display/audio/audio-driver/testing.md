# HDMI 音频驱动：测试

本文件写社区驱动补丁 `csaudiork3x` 的编译与签名、插孔属性与变化事件的行为，以及开发板验证的现状。接口与消息见 [design.md › 音频驱动侧的上报](../design.md#音频驱动侧的上报)。

## 编译与签名

社区驱动仓库 `Rockchip-Windows-Drivers` 的对应分支（维护者 fork 的 `rock5t` 分支，合并了 HDMI 与 DP 音频补丁）中，`csaudiork3x` 的四个工程（`Source\Inc\Inc.vcxproj`、`Source\Utilities\Utilities.vcxproj`、`Source\Filters\Filters.vcxproj`、`Source\Main\Main.vcxproj`）与 `rk3xi2sbus\rk3xi2sbus.vcxproj` 依次以 Release ARM64 重编。本机未安装 Spectre 缓解库时加 `/p:SpectreMitigation=false`；改动的文件须 0 警告。

签名用 `signtool` 签 `.sys`，`inf2cat /os:Server10_arm64` 生成 `.cat`，再签 `.cat`。产物放在 `out\<时间>\` 的 `rk3xi2sbus\` 与 `csaudiork3x\`，每份含 `.sys`、`.inf`、`.cat`、测试证书与 `SHA256SUMS`。测试证书只用于开发板，不随本项目驱动包分发。
## 插孔属性与变化事件

插孔状态取自回调对象 `\Callback\RkHdmiAudio` 的状态消息，不读 I2S 寄存器。各属性由 `Source\Filters\hdmitopo.cpp` 处理，状态与 ELD 的解释在 `Source\Main\mintopo.cpp`，消息的接收与比较在 `Source\Utilities\hw.cpp`。

| Windows 属性或事件 | 补丁返回的内容 |
|---|---|
| `KSPROPERTY_JACK_DESCRIPTION` | `IsConnected` 为状态消息 `Flags` 的 bit0 与 bit1 都为 1；其余字段沿用原表 |
| `KSPROPERTY_JACK_DESCRIPTION2` | 接口可用时 `JackCapabilities` 为 `JACKDESC2_PRESENCE_DETECT_CAPABILITY`，否则为 0 |
| `KSPROPERTY_JACK_SINK_INFO` | `ConnType` 按 ELD 字节 5 的 bit3:2 取，`01` 为 DisplayPort、其余为 HDMI；没有 ELD 时按 ACPI 的 `rockchip,hdmi-port` 取，2 报 DisplayPort、0 与 1 报 HDMI，与显示驱动是否应答无关；厂商码与产品码取 ELD 字节 16～19；`AudioLatency` 取字节 6；`AICapable` 与 `HDCPCapable` 取字节 5 的 bit1 与 bit0；`SinkDescription` 取字节 20 起的显示器名，长度为字节 4 的低五位 |
| `KSPROPERTY_JACK_CONTAINERID` | 状态消息的容器 ID；未知时为全 0 |
| `KSEVENT_PINCAPS_JACKINFOCHANGE` | 状态消息的 `Flags`、`EldLength`、ELD 有效字节或容器 ID 与上一次不同时发出 |

- 接口可用的判据是：总线驱动提供了 `rockchip,hdmi-port`、拓扑为 `hdmi`、本驱动自己的回调对象登记成功，并且显示驱动已经应答或发过状态消息。原因码 1～4（无硬件对象、无 `rockchip,hdmi-port`、本驱动登记失败、拓扑不是 `hdmi`）时，按未打补丁的行为工作：插孔报告已连接，没有 ELD、显示器信息与容器 ID，也不发插孔变化事件。首次发生的回退写一行原因，含原因码、拓扑名、`rockchip,hdmi-port` 是否存在、回调对象是否登记与显示驱动是否已应答。
- 显示驱动不在时，本驱动仍以 `Create = TRUE` 创建回调对象并登记自身；对象存在只说明本驱动做过登记，不能证明显示驱动在。启动查询无人应答（原因码 5）时，端点同样按基本播放工作：插孔已连接、`JackCapabilities` 为 0、没有 ELD 与容器 ID、不发事件。显示驱动随后应答或发来状态消息时，状态切换为真实值并发一次插孔变化事件。
- 消息先比 `Size`、再比 `Version`，然后检查 `Type`、`Port` 与 `EldLength`。查询（类型 2）是本驱动自己发出的正常流量，收到后静默返回，不计入丢弃；除查询外的类型不认识、`Port` 不符、`EldLength` 超过 128 字节与长度或版本不符的消息都丢弃，每类第一次写出字段与取值，此后只计数，释放设备时写一行合计。
- 耳机口（`rockchip,tplg` 为 `i2s-jack`）不走本接口，属性与事件保持原样。

## 开发板验证

编译与签名在主机完成。第 1～3 条开发板实测通过（第二个口）：装补丁版后播放端点名为 `PX27U Wave`、状态 1（可用）；测试开关 `HdmiTestMask` = 2 模拟拔掉 20 秒期间端点状态 8（未连接），恢复后为 1；换模式、模拟拔插与 `pnputil /restart-device` 之后都能播放，内核日志没有错误、超时恢复与页错误。阶段 2 的判据：

1. 接上显示器后，声音设置显示显示器的名字；Pixio 显示 `PX27U Wave`。
2. 拔掉显示器或显示器不声明基本音频时，端点显示为未连接；重新接上后恢复。
3. 换模式、测试开关模拟的热插拔、重启 GPU 设备之后，插孔状态与显示器名字恢复；系统收到插孔变化事件后刷新端点。
4. 两个驱动任意先后加载；只装旧版 `rk3xi2sbus` 时端点仍可用，插孔一直报告已连接；显示驱动未加载时同样是已连接、没有显示器名字，显示驱动加载并应答后恢复。
5. 耳机口经 I2S0 播放的行为与未打补丁时相同。

## 缺省 ACPI 表的开发板判据

离线脚本自测核对两个安装脚本缺省选择 1886 字节表、`-NoAudioNodes` 选择 1264 字节表，以及系统表与选中的表相同时不替换。表的选择与回退规则见 [设计 › 缺省表的选择](design.md#缺省表的选择)。

开发板按以下顺序验证：

1. 用新包执行常驻安装，不给 `-NoAudioNodes`。确认 `System32\ACPITABL.DAT` 为 1886 字节，SHA-256 与包根 `ACPITABL.DAT` 相同。重启后，三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK，接着声明基本音频的显示器的 HDMI 口各有一个播放端点（开发板第一个口的 Linkr 不声明基本音频，这个口没有端点），Linkr 截图是桌面；内核日志的 `E` 行数为 0，没有 `0x124`。
2. 给 `-NoAudioNodes` 重新执行常驻安装。确认安装脚本选择包根 `ACPITABL-no-audio.DAT`，将系统表换成 1264 字节并要求重启。重启后，`_UID` 5、6 的两个 `RKCP3003` 不再出现，GPU 与显示正常。随后不带该开关重新安装，恢复缺省表。
3. 需要有人在场，验证一次冷开机。先把下次启动设为 Windows（固件的缺省启动项是 Armbian，不设时冷开机先进入 Armbian，之后再进 Windows 就不是冷开机）；再运行 `shutdown /s /t 0`，关机后按一次电源键。开机后判据与第 1 条相同，并且不发生整机复位、不进入 Armbian。内核日志文件跨开机累积，`E` 行只统计本次开机的一段（时间戳回绕处之后）。
4. 不在本组判据中播放声音。两个 HDMI 口的播放已经验证，本组仅验证缺省表、回退开关与启动过程，不修改音频播放路径。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-10 | 30.0.1110.1336 | 第 1、2 条通过，第 3 条待人在场。第 1 条：系统表 1886 字节，SHA-256 与包根相同；三个 `RKCP3003`、三个 `CSAUDIO` 都是 OK；端点 `PX27U Wave (Rockchip HDMI)` OK；Linkr 截图是桌面；内核日志 E 0、`0x124` 0。第 2 条：`-NoAudioNodes` 换成 1264 字节表，重启后 `RKCP3003` 的 `_UID` 5、6 与两个 HDMI 的 `CSAUDIO` 都不在，GPU 与显示正常；不带开关重装、重启后恢复 1886 字节表与三组设备 |
| 2026-11-10 | 30.0.1110.1336 | 第 3 条通过。设下次启动为 Windows 后关机，按下电源键，直接进入 Windows，没有整机复位，系统日志没有意外关机事件；开机后相隔 2 分钟的两次核对：系统表 1886 字节、三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK、端点 `PX27U Wave (Rockchip HDMI)` OK；Linkr 截图是桌面；本次开机的内核日志 E 0、`0x124` 0 |
| 2026-12-22 | 30.26.1222.1355 | 开发板，Windows 26300.10251（`dxgkrnl.sys`、`D3D12Core.dll` 10.0.26100.10248）。安装社区驱动之前，四个 `RKCP3003` 均为 Error，没有播放端点；另行安装补丁版 `rk3xi2sbus` 与 `csaudiork3x`（不随包提供）之后，无需重启即出现端点 `PX27U Wave (Rockchip HDMI)` 与 `Linkr 1080P60 (Rockchip HDMI)`，四个 `RKCP3003` 与四个 `CSAUDIO` 都是 OK。WASAPI 共享模式以幅度 0.001 播放 1 kHz 正弦各 7 秒：两个端点实测速率 48000.1 Hz 与 48000.3 Hz，欠载 0 次，内核日志 E 行 0。未进行人工试听，也未在重启后复查 |
| 2026-12-22 | 30.26.1222.1751（从 1355 覆盖升级，未重启） | 同一系统，社区驱动沿用上一行安装的两个。第一个口接 PX27U，4K60：结论行 `audio packets on at 594000 khz (fs 48000 hz, n 6144, cts 594000 fixed, …)`，核对行回读一致、`override` 1、`the i2s stream is 48000 hz`。WASAPI 共享模式播放旋律（幅度约 0.12，系统音量 100%）两次，实测 50 秒与 59 秒，速率 47999.9 Hz 与 48000.0 Hz，欠载 0 次，内核日志 E 行 0。维护者在 PX27U 上试听了左、右单声道与双声道的旋律，未发现异常，左右声道可以区分；左右单独播放时，音频端点的电平也仅出现在对应声道。第二个口连接 Linkr，未试听：其网页仅提供经 USB 声卡录制设备声音的功能，未找到采集 HDMI 音频的方法，可能不具备该采集通道（未核实）。重启后未复查 |
| 2026-12-22 | 30.26.1222.1827（首次安装并重启之后） | 同一系统，社区驱动未重新安装：两个 HDMI 端点均存在，第一个口 `audio packets on at 594000 khz (… cts 594000 fixed …)`、第二个口 `148500 khz (… cts 148500 fixed …)`，回读一致、`the i2s stream is 48000 hz`。PX27U 端点上左、右、双声道各播放约 1.6 秒，端点电平仅出现在对应声道，内核日志 E 行 0。随后维护者在 PX27U 上分别试听左、右、双声道，未发现异常；第二个口仍未试听 |
