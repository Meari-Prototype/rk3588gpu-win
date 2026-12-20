# DP 控制器与链路训练的测试

本文件写 DP0 控制器模块的单元测试与开发板测试。寄存器与算式的出处见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md)，实现见 [design.md](design.md)。

## 单元测试

主机单测在 `test/hosttest_dp.c`，与驱动共用 `driver/dispout_dp.h` 的前半（不含内核头），在电脑上以 MSVC x64 用户态编译运行。

输入取 DP 规范里各字段的全部取值，以及四个常见模式的标准时序：1920×1080@60 与 3840×2160@30 的 CEA 时序、2560×1440@60 与 3840×2160@60 的 CVT 缩减消隐时序。

| 组 | 项 | 输入 | 判据 |
|---|---|---|---|
| `DPA-OUT-CTRL-AUX` | `AUX_CMD` 的编码 | 原生读写、带与不带"事务未结束"位的 I2C 读写、零长度、20 位地址的上限 | 读 16 字节于地址 0 为 `0x9000000F`；写 2 字节于 `0x100` 为 `0x80010001`；I2C 读 16 字节于 `0x50` 为 `0x5000500F`；零长度置"仅地址"位 `0x10005010` |
| 同上 | 数据的装拆 | 16 字节、5 字节、只取 3 字节 | 按小端装进四个字；用不到的为 0；拆出的字节与装入的相同，只写请求的字节数 |
| 同上 | `AUX_STATUS` 的判读 | 应答的三种取值（原生与 I2C 各一组）、超时位、字节数与请求不符、零长度读 | 应答、拒绝、推迟、超时、短读各自判出；I2C 的应答位不用于原生请求；零长度读不核对字节数 |
| 同上 | EDID 块 | 带正确头与校验和的块、改一个字节、扩展块数 0、1、7、头被破坏、全 0 | 头与校验各自判出；要读的块数为 1、2、4（缓存 512 字节封顶） |
| `DPA-OUT-CTRL-LINK` | DPCD 能力 | DP 1.2 显示器、DP 1.4 转接头、DP 1.1 显示器三份能力区；版本 0、速率码 `0x08`、通道数 3 与 0；速率码 0～255 | 速率、通道数、增强帧、TPS3、TPS4、扩频、是否转接头、训练间隔各自解出；DP 1.1 的 TPS3 位被忽略；不合格的三种被拒绝；256 个速率码里只认四个 |
| 同上 | 上限与图样 | 上述能力配 2、4 通道的连接器 | 速率与通道数各取较小值；通道均衡的图样依次为 TPS3、TPS4、TPS2 |
| 同上 | 等待时间 | 间隔字段 0、1、4 配 DPCD 1.1、1.2、1.4 | 时钟恢复 100 µs、4 ms、100 µs；通道均衡 400 µs、4 ms、16 ms |
| 同上 | 带宽与降速 | 533.25 MHz 与 594 MHz 配 2、4 通道各档；上限与上限加 1 kHz；五种降速情形 | 3840×2160@60 的缩减消隐时序装得下 2 通道 HBR3、CEA 时序装不下；降一档后带宽不够或已是 RBR 时返回 0 |
| 同上 | 训练图样 | 图样 0～4 | 写进 DPCD 的字节为 `0x00`、`0x21`、`0x22`、`0x23`、`0x07`；仅不发图样与 TPS4 时不关扰码 |
| 同上 | 链路状态 | 时钟恢复完成与否、通道均衡完成与否、缺通道间对齐、缺符号锁定，各配 1、2、4 通道 | 两个阶段的完成判定只看用到的通道；通道均衡要求通道间对齐 |
| 同上 | 调整 | 四个通道的请求 `0x66`、`0xF3`；摆幅与预加重的十六种请求 | 摆幅 2 加预加重 1 原样采用；摆幅 3 置上限标志；摆幅 3 加预加重 3 时摆幅限为 0、预加重置上限标志；写进 DPCD 的字节为 `0x0A`、`0x07`、`0x38`；十六种请求的结果两者之和都不超过 3 |
| `DPA-OUT-CTRL-VIDEO` | 视频参数 | 1920×1080@60 配 4 通道 HBR2 与 2 通道 HBR；3840×2160@60 配 2、4 通道 HBR3；3840×2160@30 配 4 通道 HBR2；2560×1440@60 配 2 通道 HBR2 | 第一组的 `VIDEO_CONFIG1`～`5` 为 `0x07800460`、`0x002D0438`、`0x002C0058`、`0x00050004`、`0x0002140D`，`MSA1` 为 `0x002900C0`，行消隐间隔 `0x000100FE`；每 TU 平均字节数依次为 13.2、52.8、63.2、31.6、26.4、42.9；初始阈值都是 40 |
| `DPA-OUT-TGT-MODE` | 时序的核对 | 四个标准时序；隔行、行前肩为奇数、行同步 8 与 9、行后肩 15 与 16、4097 列、2305 行、像素时钟为 0 | 四个标准时序合格；其余各给出对应的原因，边界值 9、16、4096×2304 合格 |
| `DPA-OUT-MST` | 硬件配置 | TRM 复位值 `0x02212D0D`，另输入 `0x02222D0D`、`0x02242D0D`、全零与全一 | 流数与像素模式分别为 1/4、2/4、4/4、0/0、7/7；无开发板实测值 |
| 同上 | 对端多流能力 | DPCD 版本、`MSTM_CAP`、`MSTM_CTRL` 的指定边界值与 `0x00`～`0xFF` 全部取值；能力组的三份 DPCD 输入 | 238 个版本需要读取能力；类别计数为单流 64、多流 128、单流边带 64；128 个控制字节需要清零；DP 1.2、1.4 读取，DP 1.1 不读取 |

运行：

```
pwsh -NoProfile -File test\run-dp.ps1
```

判据：`compile: ok (0 warnings)`、`0 FAIL`、最后一行 `SELFTEST-DP: PASS`，退出码 0。逐条输出在 `test\out\dp\hosttest_dp.txt`。

修改 `driver/dispout_dp.c` 或 `driver/dispout_dpconn.c` 之后另运行：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\dispout_dp.c driver\dispout_dpconn.c
```

判据：`RESULT: OK (2 file(s), /kernel ARM64 /W4 /WX)`。

## 开发板测试

调用方是显示目标接入一侧（`driver/dispout_dptgt.c`、`driver/dispout_core.c`）。上板时按下面的次序验证。第 1～6 步均已在开发板上通过（第 5 步于 2026-12-18 连续停留约 30 分钟无链路丢失，见验证记录与[显示目标接入的测试](../target/testing.md)）：

1. 上电：日志有 `disp.dp: power-on:` 两行读数与 `disp.dp: power-on ok`。读数应与 [platform.md](platform.md#Windows%20下的前提)的表一致；`clksel_con117` 的低 8 位写后应为 74。
2. 读能力与 EDID：日志有 `disp.dp: dpcd rev …` 与 `disp.dp: edid read: <字节数> bytes`。AUX 失败时日志给出请求类型、地址、长度、`AUX_STATUS` 与结果。把读到的 16 字节能力区与 EDID 补进单测作真实输入。
3. 链路训练：日志有 `disp.dp: link trained: <通道数> x <速率> …`，带两个阶段读状态的次数与六字节链路状态。
4. 视频：日志有 `disp.dp: video on: …`，显示器出画面。打开音频时不应再有 `register 0x600` 或 `register 0x604` 的读回不一致警告：`SDP_REGISTER_BANK` 按只写寄存器处理，只写不读（见 [design.md](design.md#DPA-OUT-CTRL-AUDIO%20音频输入与音频%20SDP)）；音频信息帧是否发出由对端核对。
5. 链路守护：出图后停留不少于 15 min（开发板实测的一次点亮里三次丢失都在点亮后 115 s 内，另两次点亮持续 846 s 与 207 s 没有丢失）。每一行 `disp.dp: watch: link lost (status <3 字节>, <毫秒数> ms since last training), retraining` 之后应紧跟 `link trained` 或 `link training failed at <阶段>`；记录每次丢失的时刻、三字节状态与毫秒数，以及同一时段 `usbcdiag.ps1 state` 的 `alt hpd:` 一行（`changes`、`irq-hpd` 是否变化）。三字节的读法见 [DesignWare DP 发送控制器](../../../external/dw-dp/README.md#热插拔)。训练失败行之后不应静默：断开原因写 `link retraining failed at <阶段> (ntstatus <状态码>)`，断开行写 `connected 1 -> 0`；随后热插拔拍按 1、2、4、8 秒的退避最多重连 4 次，成功时系统重新枚举，失败用尽时写 `reconnect retry budget exhausted`。
6. 拔出与关输出：日志有 `disp.dp: output off`。

### 控制器与对端的多流能力

前提：USB-C 连接器驱动已在开发板通过验证，DP 显示器经 USB-C 显示 Windows 桌面。可见内容为静止桌面，不显示测试图样。

1. 直接连接 DP 显示器或 USB-C 转 HDMI 转接头后启动驱动。记录 `disp.dp: controller version … type … config1 … (streams 1, pixel mode 4)` 原文；不应出现 `controller reports … streams` 警告。将实测配置值补入主机单测；当前只有 TRM 复位值。
2. DPCD 版本不低于 1.2 时，记录 `disp.dp: mst capability … (sst)` 或转接头实际类别的一行；未读取的 `mstm_ctrl` 显示 `--`。确认原有 `link trained`、`video on` 日志正常，DP 显示器显示桌面。
3. 多流转接头验证跳过：测试环境没有 MST 集线器或带多个视频口的扩展坞；2 进 1 出 KVM 不作为多流转接头。将来有设备时记录 `mst capability 0x01 (mst)` 或 `0x03`、`mstm_ctrl` 原值及清零结果，并确认至少一个下行显示器显示桌面。其他下行口的单流输出行为未验证。

能力读失败时日志写 `mstm_cap read failed`、地址与状态码，摘要中的能力为 `-- (sst)`。控制字节读写失败时，摘要附 `read failed` 或 `clear failed`、地址与状态码；检测继续。写零成功时附 `cleared to 0x00`，该日志不表示写后重读。

开发板停止响应时，手动断电重启；在 Armbian 下取回日志，不继续后续步骤。

## 验证记录

缺省配置下系统经时序设置入口提交含目标 2 的拓扑，链路训练随之走到；目标一侧的记录见[显示目标接入的测试](../target/testing.md)的验证记录。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-01 | 30.0.1130.2029 | 开发板实测，显示器的 USB-C 线直连，正反两个方向：`power-on ok (cctl = 0x00000010)`；`dpcd rev 0x12: max 4 x 540000 (connector lanes 4), enhanced framing 1, tps3 1, tps4 0, ssc 0, branch 1, sink count 1`；`edid read: 384 bytes`；`v0pll 148500 khz: … locked in 63 us`；`link trained: 4 x 540000 (started at 540000), cr 3 reads, eq 2 reads, status 77 77 01 00 bb 99`，另一方向 `cr 2 reads, eq 3 reads, status 77 77 81 00 55 59`；`video on: 1920x1080, clock 148500 kHz, 4 x 540000, encoding 0 at 8 bit`；拔出时 `output off (sink present 0)`。一个方向点亮后 846 s、另一方向 207 s 没有链路丢失 |
| 2026-12-01 | 30.0.1130.2029 | 不通过两处。链路丢失：一次接上后 `watch: link lost (status 77 77 80), retraining` 三次（点亮后 27 s、125 s、142 s），前两次重训通过，第三次 `link training failed at link-configure: 4 x 540000 …, cr 0 reads, eq 0 reads, status 77 77 81 00 55 55, ntstatus 0xc00000b5`，之后没有再训练。寄存器读回：每次开视频流 `register 0x600: wrote 0x481b8400, read back 0x00000000` 与 `register 0x604: wrote 0x00000001, read back 0x00000000` |
| 2026-12-10 | 30.0.1209.2345 | 通过，切片 `DPA-OUT-TGT:linkr-keep`，缺省配置，Pixio 经 USB-C 直连，含一次翻转插头与一次拔出：`controller version 0x3231312a type 0x65613038 config1 0x0221250d (streams 1, pixel mode 4)`，`mst capability 0x00 (sst), mstm_ctrl --`；五次 `link trained: 4 x 540000`，`video on` 共五次：3840×2160 与 2560×1440 各两次、1920×1080 一次；拔出时 `output off`。约 9 分钟里没有 `watch: link lost` 与 `link training failed`，开视频流时没有 `register 0x600`、`register 0x604` 的读回警告（这两个寄存器按只写处理） |
| 2026-12-18 | 30.26.1217.1818，连接器驱动 0.22.19.28 | 通过，Pixio 经 USB-C 转 HDMI 线（`DPCD branch 1`）连续出图约 30 分钟（超过第 5 步 15 分钟要求）：`controller version 0x3231312a type 0x65613038 config1 0x0221250d (streams 1, pixel mode 4)`，`mst capability 0x00 (sst), mstm_ctrl --; this source transmits sst only`；5 次训练全过（`train ok 5, failed 0, retrain 0`），`aux failed = 0`，`watch: link lost = 0`，拔出时 `output off (sink present 0)`。同场测得的线路格式/HDR 与音频结果分别见 [DP 线路格式与 HDR 信令的测试](../wire-hdr/testing.md) 与 [DP 音频的测试](../audio/testing.md) |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_dp.h`、`gpu-win:driver/dispout_dp.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-dp.ps1` | `^SELFTEST-DP: PASS$` |

- `code` 取 [README.md](README.md)"代码位置"表的两个驱动文件（不含单测）。这两个文件也装着 DP 输出其余几个小模块（线路格式与 HDR、AUX 系统接口、音频）的代码，那些模块改动时本模块的读数同样变旧；调用方 `dispout_dptgt.c`、`dispout_core.c` 归[显示目标接入](../target/README.md)（`DPA-OUT-TGT`），不写进来。
- `unit` 运行整份 `hosttest_dp`，本模块是其中 `DPA-OUT-CTRL-AUX`、`DPA-OUT-CTRL-LINK` 与 `DPA-OUT-CTRL-VIDEO` 各组；同一程序里别的组失败时这一项同样不通过。
- 本模块目录下没有判据文件，表里没有切片："开发板测试"一节的步骤还没有写成判据文件。
