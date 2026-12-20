# 音频包与时钟再生：测试

本文件列音频包的纯函数、写入计划与只读记录的主机单测和开发板验证现状。

## 主机单测

纯函数在 `driver/dispout_audio.h`，不包含 `rk3588gpu.h` 与 `ntddk.h`，由 `hosttest_disp` 的 `DSP-AUD-PKT audio pkt`、`DSP-AUD-PKT audio acr` 与 `DSP-AUD-PKT audio port 0 points` 三组覆盖。在仓库根目录运行：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果须为 `hosttest_disp: N ok, 0 FAIL` 与 `SELFTEST-DISP: PASS`。

这一组核对以下各项：

1. N 与 CTS：48 kHz 的六档规范推荐值（25 175：6864 / 28 125；25 200：6144 / 25 200；27 000、54 000、74 250 与 148 500 kHz 的 N 都是 6144，CTS 等于字符率）；297 000 与 594 000 kHz 取推荐表的 5120 / 247 500 与 6144 / 594 000，固定写入；162 000 kHz 不在推荐表内，按算式得 6144，CTS 恰为整数 162 000，固定写入。
2. 三族与倍率：32 kHz 在 25 200 kHz 下是 4096 / 25 200；44.1 kHz 是 6272 / 28 000；96 kHz 与 192 kHz 在 148 500 kHz 下 N 是 12 288 与 24 576，CTS 与主线相同，仍是基频的 148 500。
3. 表外的字符率按算式求 N：241 700 kHz（Pixio 2560×1440 的像素时钟，开发板实测）在 48 kHz 下得 6144 / 241 700，在 44.1 kHz 下得 7056 / 302 125，CTS 都是整数，固定写入。
4. 拒绝：字符率为 0（没有链路）、22 050 Hz 与 0 Hz（不在三族之内）、空输出指针，三种拒因各有英文名；表外的取值印 `unknown`。
5. 通道状态：七个采样率乘 16 位，CS0 恒为 `0x04`，CS3 取 IEC 60958 的采样率编码，CS4 为 `0x02`；48 kHz / 16 位的两个写入值是 `0x00000004` 与 `0x00000202`，与 [platform.md](../platform.md#通道状态) 相同。
6. 音频信息帧：2 声道得 14 字节（类型 `0x84`、版本 `0x01`、长度 `0x0A`、校验和 `0x70`、PB1 `0x01`、扬声器分配 0），全部字节之和模 256 为 0；三个寄存器字是 `0x000A0100`、`0x00000170`、`0x00000000`。8 声道时 PB1 的低三位是 7，校验和重算。
7. 打开条件：`CMU_STATUS` 为 `0x255` 且 CTA 扩展块声明基本音频时放行（`0x255` 是第一个口的读数，门判与端口无关）；板上读数 `0x25a`、`0x24a`、`0x26a` 各有一位视频时钟的 off 位，拒绝；三路视频时钟与音频时钟的 off 位逐个置上时都拒绝；字符率为 0、没有 CTA 扩展块、扩展块头没有基本音频各是一种拒因。
8. 只读记录的时钟守卫：历史开发板 6.144 MHz 配置在 `CLKSEL_CON144` 处拒绝，按 `_INI` 推导的 12.288 MHz 配置放行；单独核对 `CMU_STATUS` bit7、`CLKGATE_CON62` bit13～15、`SOFTRST_CON62` bit15、两个选择器与小数分频的拒因，所有拒因都有英文名。
9. 只读记录的表：12 项，与 `platform.md` 的音频寄存器表去掉 `0x040`、`0x82C` 后逐项相同；`0x82C` 与 `0x040` 都不在表内；所有偏移都在控制器窗的第一页内、四字节对齐。守卫六项任一不满足时一项都不读，全部满足时按表次序恰好读 12 项。
10. 写入计划：打开条件不满足时返回拒因、`Count` 为 0、计划一项都不动；1080p60 8 位（字符率 148 500 kHz）按 `platform.md` 的第 2～8 步恰好 14 笔，逐笔核对偏移、掩码与取值（N 6144、CTS 148 500、通道状态 `0x04` / `0x0202`、三个信息帧字）；241 700 与 297 000 kHz 的 N 为 6144 与 5120，CTS 为 241 700 与 247 500，带覆盖位。
11. 写入计划的拒因与边界：容量不足、字符率为 0、44.1 kHz、24 位与 8 声道各有拒因；只取笔数时空缓冲仍回 14；计划里没有一步写 `0x040`；`0x82C`、`0xE60`、`0xE64`、`0xC20`～`0xC28` 每一步都是整字写，其余都是读改写；所有偏移在第一页内、四字节对齐。
12. 跳过行：带口、`CMU_STATUS`、字符率、`edid_valid`、`edid_len`、`cta`、`basic_audio` 与次数，末句为 `no audio register was written`；原因名覆盖打开条件与写入计划的全部拒因，表外的取值印 `unknown`。
13. 第一个口的打开条件：用第一个口接的 Linkr EDID 原样判定，`HasCta` = 1、`BasicAudio` = 0，`148 500 kHz` 下门判为"扩展块头没有声明基本音频"，写入计划的 `Count` 为 0、计划一项不动；用板上 `CMU_STATUS` `0x25a` 时门判为"有视频时钟关着"，同样一笔不产出。白名单的音频偏移按方向核对在其中 `DSP-HDMI-P0SW port0` 组：五个读写偏移两个方向都通过，六个只写偏移写通过、读回只写；`0x040` 仍读写都挂死，`0x82C` 仍是只写。
14. 关闭计划：一笔读改写 `PKTSCHED_PKT_EN`（`0xAA8`），掩码是 bit1 ACR、bit2 音频采样包、bit15 音频信息帧，值 0；空缓冲或容量 0 拒绝。何时关：没有有效 EDID、没有 CTA、没声明基本音频（Linkr 的情形）与写入计划拒绝的字符率要关；本口没点亮、有时钟关着（板上 `0x25a`）、打开条件满足或已确知关着时不写。
15. 第一个口不换模式的提交结果（`DSP-AUD-PKT audio port 0 points`，判定是 `RkgDispAudioPort0Need`）：
    - 冷开机：开关 1、已点亮、接着、字符率 594 000 kHz（Pixio 4K60，开发板实测）、音频包没打开时，沿用固件时序、`layer only`、`no register written` 三种结果都判为配置；随后用 Pixio 的 EDID 与 `CMU_STATUS` `0x255` 过门判，写入计划 14 笔，N 6144、CTS 594 000 带覆盖位（开发板上那一行结论的 N 10240、CTS 0 是交给控制器测量的取法，播放带杂音）。
    - 已按 594 000 kHz 打开时三种结果都不重写；字符率变成 297 000（同一模式切到 4:2:0）或记下的是 148 500 时重配。
    - Linkr（148 500 kHz，开发板实测 EDID）：判定交给配置入口，门判为"扩展块头没有声明基本音频"，写入计划一笔不产出。
    - 停止设备：开关、点亮、连接、记录与字符率（0、148 500、594 000）的 96 种组合都不写。持锁的整组写回之后一律配置，包括记下"已打开"的时候；开关为 0 时不配置。
    - 拔掉与接回：按断开报着时三种结果都不配置；接回后记录已清，`no register written` 判为配置。状态消息拔掉时 `Flags` 为 0、ELD 0 字节；接回时 `0x3`、36 字节；配置之后 `0x7`，与开发板上的状态行相同。
    - 判序：开关为 0 先于没点亮与断开，没点亮先于断开，字符率为 0 不算"已按这个字符率打开"；越界的调用点与空输入报参数原因；全部调用点与原因有英文名，三种日志行带调用点、原因与各项取值。
16. N 与 CTS 的推荐表、20 位上限与核对行（`DSP-AUD-PKT audio acr`，取值见 [platform.md › 音频时钟再生](../platform.md#音频时钟再生（N%20与%20CTS）)）：
    - 74 250、148 500、297 000、594 000 kHz 乘 32 / 44.1 / 48 kHz 共 12 格都取推荐值、固定写入、余数为 0；594 000 kHz 是 3072 / 445 500、9408 / 990 000、6144 / 594 000。
    - 开发板实测的三档：594 000 kHz 不再是 N 10240 加测量 CTS；148 500 与 74 250 kHz 与板上没有杂音的两行相同（6144 / 148 500、6144 / 74 250，固定写入）。
    - 594 MHz 的 20 位问题：N 10240 时 44.1 kHz 的 CTS 是 1 077 551，越过 20 位，48 kHz 是 990 000；推荐的 9408 在 44.1 kHz 下得 990 000。
    - 1/1.001 倍的相邻档：593 407 与 296 703 kHz 三族的推荐值；74 176 kHz 的 32 kHz 推荐 CTS 不是整数，由控制器测量。
    - 推荐表 14 行乘 7 个采样率：N 与 CTS 都在 20 位之内，固定写入的格满足 `f × N = CTS × 128 × fs`（1/1.001 倍的档按真实时钟），高倍率的 N 是基频的 2 倍或 4 倍、CTS 不变。
    - 表外：241 700（开发板实测）、148 350、593 410 kHz 在 48 kHz 下都是 6144 与等于 kHz 数的 CTS，固定写入。593 410 kHz、44.1 kHz 时不加上限的算式取 14112（CTS 1 483 525，越界），加上限后取 5293、由控制器测量；88.2 kHz 取 19405，CTS 约 1 019 976，在 20 位之内；1 048 576 kHz 取 6141；2 000 000 kHz 报"字符率过高"并清空输出；算式拒绝 0 时钟与 0 采样率。
    - 写入计划在 594 000 kHz 下第 4、5 笔是 `0xE40` = 6144、`0xE44` = `0x00910502`（CTS 594 000 左移 4 位加覆盖位）。
    - 结论行与核对行按格式写出：`fs 48000 hz, n 6144, cts 594000 fixed, hdmi spec table row; char rate x n / (128 x fs) = 594000 remainder 0`；测量那一格写 `cts 0 measured by the controller` 与依据；核对行的回读值与 MCLK 结论。
    - I2S 的 MCLK：带音频节点的表的板上读数（第一个口 `0x400` / `0x00010040` / `0x1`，第二个口 `0x104` / `0x00010040` / `0x15`）判为 12.288 MHz 的链；缺省表的板上读数（`0xA0` / `0x03355460` / `0x3` 与 `0x2C` / `0x03355460` / `0x17`）在源选择器处不认；小数分频、MCLK 选择器、源分频为 2 与口号越界各是一种原因，掩码外的位不影响结论；全部原因有英文名。

真实输入取自开发板：`CMU_STATUS` 的四个读数（`0x255`、`0x25a`、`0x24a`、`0x26a`）、字符率（1080p60 的 148 500、720p60 的 74 250、Pixio 4K60 的 594 000、Pixio 2560×1440 的 241 700）与两种 ACPI 表下 I2S5、I2S6 的 MCLK 选择器读数，取值与来源见 [platform.md](../platform.md#HDMI%20控制器的音频寄存器) 与板上快照；241 700 本身是板上读数，44.1 kHz 的组合是构造值。时钟守卫的拒绝组使用开发板历史 Linux 启动的实值 `CLKSEL_CON144=0x00000004`、`CON145=0x00403057`、`CON146=0x00000015`、`CLKGATE_CON62=0x0000003F`、`SOFTRST_CON62=0`，`CMU_STATUS=0x255` 取自本次故障转储；放行组按 `_INI` 的 hiword 写与整字写从这些值推导为 `0x00000104`、`0x00010040`、`0x00000015`，门控与复位保持原值。它们不是本次 Windows 旧表的完整 CRU 实测组；该组仍需板上只读采集。其余构造值（规范外的采样率、字长与声道数）用来覆盖开发板上尚未出现的组合。

## 开发板验证

旧表与新表均已实施启动验证。现行驱动不读只写寄存器 `0x82C`；新表下启用 GPU、重启、重启 GPU 设备都已在开发板上通过（第 7 条），冷开机与播放声音还没有验证。

1. 旧表没有写 `CLKSEL_CON144～146` 时，两个口都正常点亮，不发生总线错误；第二个口不读取音频寄存器，日志只有一行 `skip audio register dump`，首个拒因为 `CLKSEL_CON144` 未选择 AUPLL 与整数分频 1，并带完整的六个状态原值。本项通过。
2. 新表 `_INI` 写入选择器并重启后，第二个口第一次点亮有 `disp.audio: port 1 first lightup` 一行与完整的 12 行寄存器值，读数行不含 `0x82c`；第二口 EDID 与 `start device: OK` 均完成。本项的音频记录部分通过。
3. 新表的两次启动随后都发生整机复位。第一次的落盘尾部是 `start device: OK`，第二次才进入第一口 DDC，不能把第二次的现场直接当成两次共同根因。第二次完整转储给出的首要候选是第一口 EDID 块 0、字节 `0x6F` 传输中的 `MAINUNIT_1_INT_STATUS` 读取（`0xFDE83020`）[推断]；CPU1 已完成六次同地址轮询并进入第七次等待，其他驱动已经结束的异步访问尚未排除，不能把该候选写成已查明的肇事访问。证据与尚未确认的时钟、复位、电源集合见 [platform.md](../platform.md#新表下启用%20GPU%20设备时的总线错误)。因此不能宣称“新表启动不复位”或阶段 1 已通过，也不能用第二口 13 项记录完成代替整机判据。
4. 停用 GPU 驱动、保留新表时，三个 `RKCP3003` 与三个 `CSAUDIO` 设备均为 OK（开发板实测）。这项结果不包含 GPU 出图、两个 HDMI 播放端点或音频播放的验证。
5. 只写 I2S6 的表、`CLKSEL_CON144` 选 AUPLL 且不分频，测试驱动按位读那 13 项：不读时第二口点亮、150 秒不复位，时钟频率不是原因。单读第 3 位 `0x82C` 就复位；除它之外的 12 项全读不复位，12 项都读回了值。结果表见 [platform.md](../platform.md)。
6. 带两个音频节点的表（1886 字节），测试驱动跳过 `0x82C`：GPU 设备停用时开机再启用、带这张表重启、重启 GPU 设备，三项都不复位；三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK，比缺省表多两个播放端点。没有覆盖冷开机与播放声音。
7. 现行驱动（只读表 12 项，没有开关）：旧表热更新后第二口只有一行 `skip audio register dump`，不复位；带两个音频节点的表（1886 字节）下，GPU 设备停用时开机再启用、带表重启、重启 GPU 设备，三项都不复位，两个口有桌面，三个 `RKCP3003` 与三个 `CSAUDIO` 都是 OK，比缺省表多两个播放端点；每次驱动加载第二口读一次 12 项，首行写明 `0x040 and 0x82c are never read`。本项通过。
8. 第二个口写音频寄存器：接支持音频的显示器（Pixio）时点亮与接上之后各有一行首行与一行结论，按 `platform.md` 的第 2～8 步写 14 笔，日志里不出现读 `0x040` 或读 `0x82C` 的行；换模式与模拟热插拔重连之后重写；接不支持音频的显示器、或不接显示器时没有写入，只有一行跳过原因与取值。判据与取值见 [platform.md › 本项目的两个口写入](../platform.md#本项目的两个口写入)。开发板实测：Pixio 接第二个口，链路在 148 500 与 74 250 kHz 时结论行是 `n 6144, cts 148500, override` 与 `n 6144, cts 74250, override`，播放测试音没有杂音；链路在 594 000 kHz 时是 `n 10240, cts 0, measured by the controller`，播放带杂音。现行取法下的判据见第 11 条。
9. 第一个口写音频寄存器：接支持音频的显示器、`FirstPortModeset` = 1 时，换模式成功之后与整组写回之后各有一行首行与一行结论，按 `platform.md` 的第 2～8 步写 14 笔；日志里没有读 `0x040` 或读 `0x82C` 的行。Linkr 不声明基本音频，门判跳过并写一行原因与取值，一笔不写。`FirstPortModeset` = 0 时一个音频偏移都不访问。写回的白名单拒绝会写 `disp.hdmi` 的偏移行与 `disp.audio` 的总结行。开发板上运行中把 Pixio 接到第一个口、系统换模式时，换模式之后有 `port 0 config: audio packets on at 594000 khz (n 10240, cts 0, measured by the controller), 14 register write(s)` 与 `pkt_open 1`。冷开机、只改源分辨率、模拟拔插与重启 GPU 设备之后的提交都不换模式，那一版驱动在这几种提交结果之后不配置，听不到声音；判据见第 10 条。
10. 第一个口不换模式的提交之后配置音频：Pixio 接第一个口，固件点成 4K60。开发板实测：下面五段的日志行都出现，状态行 `pkt_open 1`，测试音都能听到，但播放时都叠着杂音（不播放时没有），结论行都是 `audio packets on at 594000 khz (n 10240, cts 0, measured by the controller)`；Pixio 接第二个口时同样。杂音的判据见第 11 条。
    - 冷开机：第一次 `port 0 commit … layer only`（或 `port 0 keeps the firmware timing`）之后紧跟 `port 0 config: writing 14 audio registers …`、结论行 `port 0 config: audio packets on at 594000 khz (fs 48000 hz, n 6144, cts 594000 fixed, …)` 与核对行，状态行 `pkt_open 1`，播放 20 秒有声音。
    - 改源分辨率（1280×720 再改回 1920×1080）：两次都是 `layer only`，没有新的 `port 0 config: writing` 行；第一次写一行 `port 0 config after layer only: audio packets are already on at 594000 khz, not rewritten …`，之后不再写；有声音。
    - `HdmiTestMask` = 1 模拟拔掉：约 3 s 内 `hdmi0 status change: … -> connected 0 (child 0, hpd read as low by HdmiTestMask bit0)`、`port 0 disconnected: audio packet record cleared …` 与 `port 0 status sent: flags 0x0 (connected 0, …)`，端点变为未连接（状态 8）；约 21 s 后 `-> connected 1`、`port 0 connected: audio packet record cleared …`、`flags 0x3`，随后系统提交（多为 `no register written`）之后有 `port 0 config: writing` 与结论行，端点恢复为活动，有声音。
    - 重启 GPU 设备：停止时 `port 0 restore (stop)` 之后有一行 `port 0 config after restore (stop): not configured: the device stop path does not write audio …`，停止路径没有 `port 0 config: writing` 行；重新启动后第一次提交之后有 `port 0 config: writing` 与结论行，有声音。
    - 第二个口接 Linkr 时仍是 `skip audio register write: cta header declares no basic audio …`，一笔不写。
11. 4K60 与 1080p60 的 N 与 CTS（开发板已验证，见本条末项）：Pixio 接第一个口，播放与第 10 条相同的测试音文件（MediaPlayer，音量 0.5），两种时序各听约 1 分钟。第二个口接 Pixio 时的现象相同，不另做插拔。
    - 4K60（链路 594 000 kHz）：结论行为 `port 0 config: audio packets on at 594000 khz (fs 48000 hz, n 6144, cts 594000 fixed, hdmi spec table row; char rate x n / (128 x fs) = 594000 remainder 0), 14 register write(s)`；核对行为 `port 0 config: readback audpkt_acr_control0 0x00001800 (n 6144), audpkt_acr_control1 0x00910502 (cts 594000, override 1); i2s5 mclk clksel 0x00000400 0x00010040 0x00000001: aupll / 1 / 64 = 12.288 mhz = 256 x 48000 hz, the i2s stream is 48000 hz`。只听到测试音，没有杂音。
    - 1080p60（链路 148 500 kHz）：要改 Pixio 的目标模式，只改桌面分辨率时目标仍是 3840×2160、链路仍在 594 MHz。结论行为 `audio packets on at 148500 khz (fs 48000 hz, n 6144, cts 148500 fixed, hdmi spec table row; char rate x n / (128 x fs) = 148500 remainder 0)`，核对行回读 `0x00001800` 与 `0x00244142`（cts 148500, override 1）。没有杂音。
    - 判读：
      - 4K60 没有杂音：594 MHz 下 N 10240 加控制器测量 CTS 是杂音的原因，本条通过。
      - 4K60 仍有杂音、1080p60 没有：先看核对行。回读的 `cts` 不是 594 000 或 `override` 为 0 时，写入没有生效，查写入路径；回读正确时，CTS 的写法已排除，按 [design.md › 风险](../design.md#风险) 第 1 行改 MCLK 的倍率。
      - 两种时序都有杂音：看核对行的 MCLK 结论。末句是 `the i2s rate is not confirmed` 时，I2S 的 MCLK 不是 12.288 MHz 的链，流的采样率不是 48 kHz，先查测试 ACPI 表的 `_INI`。
    - 开发板实测（切片 `DSP-AUD-PKT:listen`，包 30.26.1214.2145）：Pixio 接第一个口、Linkr 接第二个口，脚本选 1080p60 与 4K60，放桌面上备好的曲子（ffmpeg 转 48 kHz、16 位、2 声道 WAV，SoundPlayer 放到 Pixio 的 HDMI 端点）各 60 秒，再整板重启后放 60 秒。三处结论行都是推荐表那一行、`fixed`、余数 0（1080p60 为 6144 / 148 500，4K60 与重启后的第一个口为 6144 / 594 000，重启后的第二个口为 6144 / 148 500），核对行回读一致、`override` 1、MCLK 为 256 x 48000 hz；人耳听三段都正常，没有杂音，本条通过。

还须验证：新表冷开机（断电再上电），要求同第 7 条；两个口写音频寄存器的上板判据见第 8、9、10、11 条；播放声音的判据在第二口写音频寄存器之后。第一个口的换模式与写回判据另见 [第一个口的模式切换 › testing.md](../../hdmi/port0-mode-switch/testing.md)。

## 开发板切片

`board-checks.psd1` 的切片由 `tools\ci\board-run.ps1` 运行，判据的文字说明在这里。要人在场听完说结论，切片带 `Attended`，不进入无人值守批次。

- `listen`（第 11 条）：4K60 与 1080p60 各放约一分钟的测试音频，再整板重启之后放一次。板上脚本 `audio-listen.ps1` 随驱动包带到包根，两个动作：
  - `modes -Which hi|lo`：用 `display-mode.ps1 -ListModes` 取显示器的模式表，只在刷新率不超过 `-MaxHz`（缺省 60）的模式里选，`hi` 取像素数最多的一条、`lo` 取像素数不超过它四分之一的一条里像素数最多的那条（4K60 与 1080p60 正是这样一对，字符率 594 000 与 148 500 kHz；120 Hz 的显示器上不设上限会选成 4K120 与 1080p120，4K120 要 FRL，不在推荐表里），按 `-Native` 提交给显示器；换模式之前记下日志文件长度，只读之后新写的字节（内核日志有几十 MB，整读一遍要几十秒），之后等驱动写出 `disp.audio: port N config: audio packets on at …` 那一段，把结论行与核对行转成 `AUD-CFG` 与 `AUD-CHK` 两行（字符率不在推荐表里时写 `AUD-NONE`）。
  - `play -Seconds 60`：会话用户桌面上有音频文件（mp3、wav、wma、m4a、flac，取最新的一个；`-Music` 可指定）时，用板上的 ffmpeg（`C:\rock5t\tools\ffmpeg.exe`）把开头 60 秒（更短时循环）转成 48 kHz、16 位、2 声道的 WAV 放它，那是备好的曲子，人耳听杂音比听单音准；`-Music none`、桌面上没有或转不成时生成 48 kHz、16 位、2 声道、1 kHz、幅度 0.5 的 WAV（一个周期 48 个采样，按周期拼出整段，接缝处相位连续）。两种都用 Windows PowerShell 5.1 的 SoundPlayer 在会话 1 的缺省输出端点上整段放完（WPF 的 MediaPlayer 在这一步的子进程里报进度却不出声，开发板实测三段都听不到，所以不用它）；放音前按 `display-topo -Mode query` 第一个 HDMI 口的显示器名找同名的活动渲染端点（HDMI 端点名取自 EDID），放音期间把它设成缺省端点、放完设回（`TONE-ROUTE` 行）——开发板实测重启、换包之后缺省端点落到 I2S 的“数字输出”，不切就听不到；加 `-ReadAudio` 时先读日志末尾 8 MB 里每个口最近一次的结论行与核对行——整板重启之后读到的就是开机那一次配置（第 10 条；开机时每个亮着的口各配置一次，各判一行）。
  - 判据：三处读数各自的 N 与 CTS 等于 [platform.md › 推荐表](../platform.md#推荐表) 48 kHz 那一行的值，写法是 `fixed`（没有交给控制器测量）；按字符率算出的 CTS 整数部分等于字符率本身、余数 0；核对行回读的 N 与 CTS 与之相同、`override` 为 1；末句是 `… = 256 x 48000 hz, the i2s stream is 48000 hz`（流的采样率是 48 kHz，N 与 CTS 按 48 kHz 算才对得上）。字符率不是推荐表的一行时判 `INVALID`（`Premise` 写明要模式表里的 HDMI/CTA 时序），不判 `FAIL`。
  - 人答"清楚/有杂音"：三段都清楚时本条通过；"4K60 有杂音、1080p60 清楚"时按第 11 条判读那一列的顺序依次看核对行与 MCLK 结论；两段都有杂音、或重启之后才有杂音时提交问题并附日志原文。
