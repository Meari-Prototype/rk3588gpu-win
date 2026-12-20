# 线路格式的参考

本文件写目标模式线路格式位相关的开关、字段位置与日志行。

## 开关

| 名称 | 类型 | 缺省值 | 取值 | 生效时机 |
|---|---|---|---|---|
| `WireFormat` | `REG_DWORD` | 0 | 0 自动：三种 YCbCr 编码按 EDID 与链路上限报（4:2:0 的位另要开关 `SetTimings` 非 0）；1 只报 YCbCr 4:4:4；2 只报 YCbCr 4:2:2；3 只报 YCbCr 4:2:0（测试用）；其它值按 0。`HdrCaps` 不改这个开关 | 显示上下文建立时读一次，改后要重启 GPU 设备 |
| `FlipRejectOnce` | `REG_DWORD` | 不设 | 1（或其它不是 2、3 的非 0 值）：设备启动后的第一笔翻转按"段号不是 2"拒绝一次，走完整的拒绝路径（零写入、返回 `STATUS_SUCCESS`、登记编号、仍然报完成）；2：设备启动后第一笔在写点之前已有叠加窗口笔进影子寄存器或前一个口已写的每帧翻页，在写点之前按"写点拒绝"处理一次；3：设备启动后第一笔本口写点之前的扫描地址能回写（不是 0、低于 4 GiB、页对齐）的慢路径翻页，在写点写入并读回之后按超时处理一次（真实回写旧地址并轮询确认）；旧地址不合格的那一笔正常写、不注入，留给下一笔慢路径翻页；不设时只多读一次值，别的行为与不设时逐项相同（测试用，见[翻页 › 拒绝之后](../../scanout/flip/design.md#拒绝之后)） | 显示上下文建立时读一次；写入 Escape 0xE0F（`gpudiag flipreject`）立即设定，下一笔翻页按新值；热插拔线程每 1 s 重读注册表作后备。都不必重启 GPU 设备 |

开关 1、2、3 只改目标模式集报告给系统的那一种 YCbCr 编码，不改 EDID 能力、实际的换模式写入与链路计划；RGB 一组只在值为 3 且这一条模式能报 4:2:0 时置 0（让系统只能选 4:2:0）。值 4 时 RGB 一组照旧报告，YCbCr 三组截到 8 位之后，系统打开 HDR 时 10 位以上的线路只剩 RGB。启动日志写取值与来源：

```
disp: WireFormat <值> (<registry|default>): 0 reports ycbcr 444, 422 and 420 as the edid allows, 1 reports only ycbcr 444, 2 reports only ycbcr 422, 3 reports only ycbcr 420 in the target mode set (test switch; rgb is always reported)
```

`FlipRejectOnce` 只在设了它时写一行启动日志（不设时这一行不出现，与没有这个开关时逐字相同），写明命中哪一支：

```
disp: FlipRejectOnce <值> (<registry|default>): <命中的一支>; it is a test switch
```

`<命中的一支>` 按值：1（与其它不是 2、3 的非 0 值）是 `the first flip after this device start is refused as if its
primary segment were not 2 (no register written, status success, present id recorded, completion reported)`；2 是
`the first per-frame flip after this device start that already has an overlay window write in the shadow registers or
an earlier port written is refused at the base write point (no address written, status success, present id recorded,
completion reported)`；3 是 `the first slow-path flip after this device start is treated as a timeout after the write
point readback (the old address is written back and polled, status success, present id recorded, completion
reported)`。值 3 的注入另有一个条件：本口写点之前的扫描地址要能回写（按本口桌面窗口与当前布局核，不是 0、
低于 4 GiB、页对齐）；旧地址不合格的那一笔正常写，驱动写一行
`mode switch on port <N> not injected (FlipRejectOnce 3): the scan address before the write … is not a usable
rollback target …`，留给下一笔慢路径翻页，条件与判定见[翻页 › 拒绝之后](../../scanout/flip/design.md#拒绝之后)。

## 字段位置

| 字段 | 位 | 位深标志 |
|---|---|---|
| `Preference` | `[1:0]` | 模式偏好（`D3DKMDT_MP_PREFERRED` / `_NOTPREFERRED`） |
| `Rgb` | `[7:2]` | 8 位 `0x02`、10 位 `0x04`、12 位 `0x08` |
| `YCbCr444` | `[13:8]` | 同上 |
| `YCbCr422` | `[19:14]` | 同上 |
| `YCbCr420` | `[25:20]` | 同上；只报 Y420CMDB 与 Y420VDB 里的模式，且开关 `SetTimings` 非 0 |
| `Intensity` | `[31:26]` | 不报告 |

## 输出的寄存器与值

| 寄存器 | 偏移 | 位 | 值 |
|---|---|---|---|
| 本 VP 的 `DSP_CTRL` | VP 基址 + `0x00` | bit15 `R2Y`、`[3:0]` `OUT_MODE`、bit9 `RB_SWAP`、bit10 `RG_SWAP` | 4:2:2：R2Y = 1、`OUT_MODE` = 9、两位交换 0；4:4:4：R2Y = 1、`OUT_MODE` = 0xF、两位交换 1；4:2:0：R2Y = 1、`OUT_MODE` = 0xE、两位交换 0；RGB：R2Y = 0、`OUT_MODE` = 0xF、两位交换 0 |
| 本 VP 的 `DSP_CLK_CTRL` | VP 基址 + `0x0C` | `[1:0]` core 分频（log2） | 4:2:0 写 1（dclk 是像素时钟的一半）；RGB、4:4:4、4:2:2 写 2 |
| `OVL_CTRL` | `0x600` | bit(VP 号) | 1 = 本 VP 的合成在 YUV 下进行 |
| 本 VP 的 `DSP_BG` | VP 基址 + `0x2C` | 整字 | YUV 黑 `0x20010200`（10 位分量：红 = Cr = 512、绿 = Y = 64、蓝 = Cb = 512；8 位等效值 128、16、128）；RGB 为 0 |
| Esmart/Smart `CTRL0` | 窗口块 + `0x00` | bit1 `R2Y`、`[3:2]` CSC | YUV：`0x6`（BT709L）或 `0xE`（BT2020）；RGB：`0x4`（写表的 BT709L，R2Y 0） |
| Cluster `WIN_CTRL0` | 窗口块 + `0x00` | bit9 `R2Y`、`[11:10]` CSC | YUV：`0x600`（BT709L）或 `0xE00`（BT2020）；RGB：两段都清 0 |
| VO GRF `CON3` / `CON6` | `0x0C` / `0x18` | `[3:0]` 编码、`[7:4]` 位深 | 0 RGB、1 YCbCr 4:2:2、2 YCbCr 4:4:4、3 YCbCr 4:2:0；位深 8 位写 0、10 位写 6（只改编码的入口不动这一组，控制器配置时写） |
| AVI 数据字节 1 | AVI 缓冲下标 4 | `[6:5]` Y1:Y0 | 00 RGB、01 4:2:2、10 4:4:4、11 4:2:0；扫描方式（underscan = 2）占 `[1:0]` |

CSC 模式的取值：0 BT601L、1 BT709L、2 BT601F、3 BT2020。`G22_P709` 用 1，`G2084_P2020` 用 3。

## 日志行

| 行 | 含义 |
|---|---|
| `disp.vidpn: target <0/1> mode <序号>: <宽>x<高> reported as total <宽>x<高>, <刷新率> hz, hsync <行频> hz, pixel <像素时钟> hz (vic <VIC>), wire rgb 0x.. yuv444 0x.. yuv422 0x.. yuv420 0x..` | 这一条模式报告给系统的时序与各编码的位深位；`wire` 后面的四个值是四组位深标志 |
| `disp: WireFormat <值> (<来源>): ...` | 开关取值与含义 |
| `disp.vop2: port <0/1> yuv output <编码>: dsp_ctrl ... [15] .. [3:0] .. [10:9] .. (readback ..), ovl_ctrl ... dsp_bg ... dsp_clk_ctrl ... [1:0] ... (readback ...); <n> write(s), cfg_done ...` | VP 级四笔的写入值与读回（端口、编码、OUT_MODE、两位交换、core 分频、实际写了几笔；4:2:0 时 core 分频是 1） |
| `disp.vop2: layer: writing window <编号> (<笔数> regs in one write group with cfg_done, <编码> conversion)` 与写组逐笔的行 | 第二个口桌面绑定的写组，转换位在 `ctrl0` 那一笔里；光标绑定的结论行写 `<编码> conversion` |
| `disp.hdmi: port <0/1> step 1/6: color format <编码> <位深>bpc ...` | 控制器配置时的 GRF 编码与位深（4:2:0 的编码是 3） |
| `disp.hdmi: port <0/1> grf encoding <编码>: vo_con ... (readback ... encoding ... depth ...)` | 只改编码那一笔的值与读回 |
| `disp.hdmi: port <0/1> avi rewrite: avi infoframe (... vic .. q .. y 0x.. checksum 0x.. ...)` | AVI 的 Y 字段与校验和（4:2:0 的 Y 是 0x62） |
| `disp.mode: port <0/1> wire format -> <编码> <位深> bit at <入口> (applied <位深> bit, pixel <像素时钟> khz, char rate <字符率> khz): dsp_ctrl ... ovl_ctrl ... dsp_bg ... dsp_clk_ctrl ... avi ...; readback ...` | 同模式下切换线路格式的结论行（端口、编码、记录位深、实际位深、像素时钟、字符率、四处读回；4:2:0 8 位 1080p60 的字符率是 74 250 kHz） |
| `disp.mode: port <0/1> wire format: phy relocked for <编码> at tmds <码率> khz (pixel ... khz, <位深> bit, char rate ... khz) at <入口>` | 跨进或跨出 4:2:0 时 PHY 重锁的结论行（半速或全速） |
| `disp.mode: port <0/1> wire format: grf encoding read back <编码> while the recorded encoding is <编码> (the driver restarted over a YCbCr link; vo grf is not in the port 0 snapshot); writing the return to <编码> now` | 本上下文这一口第一次核对编码时 GRF 读回与记录不一致（驱动重启清掉记录、VO GRF 不在第一个口的快照项表里）的处理行；随后一条 `wire format ->` 结论行把 VP、GRF 与 AVI 一次写齐。读失败与读回一致时不写这一行 |

目标 1 的逐条日志只在第一次建表时写（`target 1 mode list` 那一行之后）；目标 0 在表变化时写。
