# 量化范围与 AVI 颜色字段的参考

本文件写 EDID 字段、AVI 信息帧的字节、Q 的取值、开关与日志行。

## EDID 的视频能力块

视频能力数据块（Video Capability Data Block，VCDB）是 CTA 扩展块数据块集合里的一种扩展数据块，扩展标签为 0。能力字节的 bit7 是 QY，bit6 是 QS，两个位都是 1 表示该量化范围可选。sink 按 AVI 的 YQ/Q 位解释收到的像素。

数据块长度只有扩展标签字节时没有能力字节，QS 与 QY 都按 0（不可选）处理。没有 VCDB 时 `HasCtaVcdb` 为 0，QS 与 QY 也为 0。

解析结果放在 `RKG_DISP_EDID_INFO` 里：

| 字段 | 来源 | 含义 |
|---|---|---|
| `CtaYcbcr444` | CTA 块头字节 3 bit5 | 1 = 支持 YCbCr 444 |
| `CtaYcbcr422` | CTA 块头字节 3 bit4 | 1 = 支持 YCbCr 422 |
| `HasCtaVcdb` | 扩展数据块标签 0 | 1 = 有视频能力数据块 |
| `CtaQy` | VCDB 能力字节 bit7 | 1 = YCbCr 量化范围可选 |
| `CtaQs` | VCDB 能力字节 bit6 | 1 = RGB 量化范围可选 |

CTA 块头的 YCbCr 444/422 支持位用于线路格式报 YCbCr 444/422（`RkgDispCalcWireFormat`）。

开发板上两台显示器的结果：

| 显示器 | EDID 数组 | VCDB 能力字节 | QY | QS | CTA 头 444 / 422（bit5 / bit4） |
|---|---|---|---|---|---|
| 第一个口的 Linkr 采集端 | `test/hosttest_disp.c` 的 `kEdidLinkr` | `0xCB` | 1 | 1 | 1 / 1 |
| 第二个口的 Pixio PX27U Wave | `test/edid_test.c` 的 `g_EdidPixio` | `0xFF` | 1 | 1 | 1 / 1 |
| SAMZHE（不在板上） | `test/edid_test.c` 的 `g_EdidLinkr` | 没有 VCDB | 0 | 0 | 1 / 1 |

前两行的能力字节取自 EDID 原文：Linkr 扩展块结尾的 `0xE2 0x00 0xCB`，Pixio 扩展块结尾的 `0xE2 0x00 0xFF`。两台显示器都声明 RGB 量化范围可选，自动规则因此都写全范围 2。

三台的 CTA 块头字节 3（扩展块的第四个字节）依次是 `0x31`、`0x71`、`0xF4`，bit5 与 bit4 都是 1，因此最后一列都是 1 / 1。同字节的 bit7 是 underscan、bit6 是 basic audio，与这两项无关。

SAMZHE 是 `test/edid_test.c` 里 `g_EdidLinkr` 的旧称，不是第一个口上的 Linkr。它没有视频能力数据块，QS 与 QY 按 0。

## AVI 信息帧

AVI 信息帧共 17 字节：类型 `0x82`、版本 2、长度 13、校验和，再 13 个数据字节。

| 缓冲下标 | 内容 |
|---|---|
| 0 | 类型 `0x82` |
| 1 | 版本 2 |
| 2 | 长度 13 |
| 3 | 校验和 = 256 − 全部字节之和（模 256） |
| 4 | 数据字节 1：扫描方式等，本驱动固定 Underscan `0x02` |
| 5 | 数据字节 2：颜色空间等，本驱动写 0 |
| 6 | 数据字节 3 的 bit3～2 是量化范围 Q，其余位写 0 |
| 7 | 数据字节 4：VIC |
| 8～16 | 其余数据字节，写 0 |

帧的构造在 `RkgDispHdmiQpAviFrame`，参数是本模式的 VIC 与 Q。打包照 EDK2：前两个数据字节与版本、长度进 `PKT_AVI_CONTENTS0`，其余按 4 字节一组进 `CONTENTS1`～`4`。

Q 的取值：

| Q | 含义 | 显示器应怎么解释 |
|---|---|---|
| 0 | 缺省 | sink 自己选；本驱动不声明刻度 |
| 1 | 有限范围 | RGB 16～235（10 位的 64～940） |
| 2 | 全范围 | RGB 0～255（10 位的 0～1023） |

同样的 VIC 16 下，Q 为 0 时校验和是 `0x5d`，Q 为 1 时是 `0x59`，Q 为 2 时是 `0x55`。

## 开关

| 项 | 值 |
|---|---|
| 注册表位置 | 服务键 `Parameters` 下的 `RgbRange`（`REG_DWORD`） |
| 缺省 | 0（自动） |
| 取值 | 0 = 自动；1 = 强制有限；2 = 强制全范围 |
| 生效时机 | 启动设备时读一次，改它要重启 GPU 设备 |
| 日志 | `disp.mode: RgbRange N (registry 或 default): 说明` |

读法与 `GammaLut`、`FirstPortModeset` 相同：`GpuDisplay` 为 0 时不读注册表，按缺省值。开关只在写 AVI 时参与选择，不改变 EDID 的解析结果。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.mode: RgbRange 0 (default): auto from the edid video capability block` | I | 开关值与来源；1 时末尾是 `force limited range (avi q 1, table compressed)`，2 时是 `force full range (avi q 2)` |
| `disp.mode: RgbRange 3 is not 0 (auto), 1 (limited) or 2 (full): using 0 (auto)` | W | 开关值越界 |
| `disp.hdmi: port 1 step 4/6: avi infoframe (type 0x82 len 13 vic 16 q 2 checksum 0x55, contents 0xbe0-0xbf0)` | I | 控制器配置每次写 AVI 都写一行 |
| `disp.hdmi: port 1 avi rewrite: avi infoframe (type 0x82 len 13 vic 16 q 2 checksum 0x55, contents 0xbe0-0xbf0)` | I | EDID 读到后只重写 AVI 的那一行 |
| `disp.hdmi: port 1 avi quant: qs 1 qy 1 vic 16 q 2 (edid declared selectable), checksum 0x55 (same reason on this port is counted, not logged again)` | I | 同一个口同一个来源只写第一次，之后只计数 |
| `disp.mode: port 0 firmware avi (read once, read-only): q 0 (default), vic 16, contents0 0x000d0200 contents1 0x...` | I | 启动时第一个口固件 AVI 的记录 |
| `disp.mode: port 0 firmware avi: pkt_avi_contents0..4 are not in the snapshot (hdmi0 block skipped); q not read` | W | 快照跳过 hdmi0 块，不补读 |
| `disp.color: range compression on port 1 (vp2, q 1, vic 16): 10-bit 64..940 goes into the lookup table, source last installed ramp, install installed (range changes 1)` | I | 压缩状态变为开；来源是 `default identity ramp (table on)` 或 `last installed ramp` |
| `disp.color: range compression off on port 1 (vp2, q 2, vic 16): the last ramp is installed uncompressed, install installed (range changes 2)` | I | 压缩状态变为关；恒等表改为关表时是 `the table came from the default ramp, table off, disable table off` |
| `disp.color: default ramp with range compression on port 1 (vp2): the identity table is compressed to 10-bit 64..940 and installed, install installed` | I | 有限范围下缺省斜坡改开压缩后的恒等表 |
| `disp.mode: port 0 snapshot avi q 2 vic 16: range compression state follows the write back` | I | 整组写回后按快照的 Q 同步压缩状态 |
| `disp.color: stop device avi quant: port 0 N write(s), port 1 N write(s) (the first write per source on a port is logged, later ones are counted here)` | I | 停止设备时两个口写 AVI 的次数 |
