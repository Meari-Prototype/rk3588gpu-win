# HDR10 信令的平台规则：信息帧、AVI 与控制器寄存器

本文件写 HDR10 输出通路要用的外部规则：HDR 静态元数据信息帧的字节布局与单位、系统下发输出色彩空间的路径、AVI 信息帧的色度字段，以及 dw-hdmi-qp 控制器写信息帧的寄存器。模块的职责与开关见 [README](README.md)，设计见 [design](design.md)。

- 文档号：`DSP-HDR-HDR10`。

## DRM 静态元数据信息帧的字节布局

CTA-861.3 静态元数据类型 1 的信息帧共 30 字节：头 3 字节、校验和 1 字节、载荷 26 字节 `[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:755-809]`。

| 下标 | 字段 | 取值 |
|---|---|---|
| 0 | 类型 | `0x87` |
| 1 | 版本 | 1 |
| 2 | 长度 | 26 |
| 3 | 校验和 | 头与载荷各字节之和取负，使 30 字节之和为 0 |
| 4（PB1） | EOTF | 2 = ST2084 |
| 5（PB2） | 静态元数据描述符类型 | 0 = 类型 1 |
| 6～17（PB3～PB14） | 三个原色各 x、y | 每个 16 位，低字节在前，每个原色先 x 后 y；见"三原色的顺序" |
| 18～21（PB15～PB18） | 白点 x、y | 两个 16 位，低字节在前 |
| 22～23（PB19～PB20） | 最大母版亮度 | 16 位，低字节在前，单位 1 cd/m² |
| 24～25（PB21～PB22） | 最小母版亮度 | 16 位，低字节在前，单位 0.0001 cd/m² |
| 26～27（PB23～PB24） | MaxCLL | 16 位，低字节在前，单位 1 cd/m² |
| 28～29（PB25～PB26） | MaxFALL | 16 位，低字节在前，单位 1 cd/m² |

- 头 3 字节、EOTF、描述符类型、白点与四个亮度字段的排列与 Linux `hdmi_drm_infoframe_pack_only` 一致 `[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:769-805]`；解包一侧的下标见同文件的 `hdmi_drm_infoframe_unpack_only` `[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:1810-1836]`。
- 系统没有提供 HDR10 元数据或给了 `Type` = 0 时，发 EOTF = 2、描述符类型 1、描述字段全 0 的缺省帧；HDR10+ 与未定义的类型不改当前帧（[README](README.md) 的"职责"）。

## 三原色的顺序

三个原色按红、绿、蓝的顺序写入：第 0 个是红，第 1 个是绿，第 2 个是蓝；每个原色先写 x 再写 y。

- `D3DDDI_HDR_METADATA_HDR10` 与 `DXGI_HDR_METADATA_HDR10` 的字段声明顺序是 `RedPrimary[2]`、`GreenPrimary[2]`、`BluePrimary[2]`、`WhitePoint[2]`，每个数组的第 0 项是 x、第 1 项是 y `[参考: ext-src/ms-learn-hdr-metadata/d3dddi_hdr_metadata_hdr10.html:795-822]` `[参考: ext-src/ms-learn-hdr-metadata/dxgi_hdr_metadata_hdr10.html:803-830]`。
- Linux `hdmi_drm_infoframe_pack_only` 用 `display_primaries[0..2]` 的循环写 PB3～PB14，三次循环依次对应红、绿、蓝 `[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:780-785]`。CTA-861.3 的类型 1 描述符把 PB3～PB14 定义为三个原色，顺序与上面两份公开定义一致。
- Pixio 的 EDID 原色按 10 位编码给出 `689/322`、`277/656`、`151/36`，依次是红、绿、蓝，与这个顺序一致（[design](design.md) 的"两个块的字节位与依据"）。

## 字段单位与 D3DDDI_HDR_METADATA_HDR10 的对应

| 信息帧字段 | 单位 | `D3DDDI_HDR_METADATA_HDR10` 字段 | 换算与截断 |
|---|---|---|---|
| 三个原色与白点的 x、y | 0.00002（归一化到 50 000） | `RedPrimary`、`GreenPrimary`、`BluePrimary`、`WhitePoint`，各 `UINT16` | 单位相同，按原样写入 |
| 最大母版亮度 | 1 cd/m² | `MaxMasteringLuminance`（`UINT`） | 单位相同，按原样写入；超过 `0xFFFF` 时截到 `0xFFFF` |
| 最小母版亮度 | 0.0001 cd/m² | `MinMasteringLuminance`（`UINT`） | 单位相同，按原样写入；超过 `0xFFFF` 时截到 `0xFFFF` |
| MaxCLL | 1 cd/m² | `MaxContentLightLevel`（`UINT16`） | 单位相同，按原样写入 |
| MaxFALL | 1 cd/m² | `MaxFrameAverageLightLevel`（`UINT16`） | 单位相同，按原样写入 |

- 色度坐标归一化到 50 000、最大母版亮度为整 nit、最小母版亮度为 1/10000 nit、MaxCLL 与 MaxFALL 为 nit 值 `[参考: ext-src/ms-learn-hdr-metadata/d3dddi_hdr_metadata_hdr10.html:806-822]`；`DXGI_HDR_METADATA_HDR10` 的字段定义与之等价，并给出 DCI-P3 的填写算例 `[参考: ext-src/ms-learn-hdr-metadata/dxgi_hdr_metadata_hdr10.html:815-836]`。
- 结构共 28 字节：四个色度字段各 4 字节、两个亮度字段各 4 字节、MaxCLL 与 MaxFALL 各 2 字节 `[SDK: shared/d3dukmdt.h:1089-1102]`；同形的 `DXGI_HDR_METADATA_HDR10` 见 `[SDK: shared/dxgi1_5.h:461-471]`。
- 信息帧的 16 位字段超出 `0xFFFF` 时截到 `0xFFFF`；`UINT` 字段按信息帧的 16 位宽度做同样的截断。

## AVI 信息帧的色度字段

线路色彩空间为 BT.2020 时，AVI 信息帧写两处：

| 字节 | 位 | 取值 | 含义 |
|---|---|---|---|
| 数据字节 2（缓冲下标 5） | `[7:6]` C | 3 | 扩展色彩空间 |
| 数据字节 3（缓冲下标 6） | `[6:4]` EC | 6 | BT.2020 RGB 或 YCbCr |

- 枚举取值按名字表的顺序 `[推断]`，依据见 `[参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:152-157、1128-1150]`。AVI 帧的 17 字节缓冲下标、量化范围 Q 与内容类型 ITC/CN 见[时序提交新接口的设计](../../topology/set-timings/design.md#内容类型) 与 [HDMI 控制器](../../hdmi/controller/platform.md)。
- 色彩空间回到 0 时 C 与 EC 回到 0，线路位深不变（[README](README.md) 的"系统要求"）。

## dw-hdmi-qp 的寄存器

| 寄存器 | 偏移 | 写法 |
|---|---|---|
| `PKT_DRMI_CONTENTS0` | `0xC60` | 第一个字放头的版本与长度两字节（`版本 << 8 \| 长度 << 16`，类型 `0x87` 由硬件固定，不写），之后从校验和起每 4 字节一个字，写到 `0xC7C`，共八个字；最后一字只放 3 个字节、高字节为 0 |
| `PKTSCHED_PKT_CONFIG1` | `0xA9C` | bit13 `DRMI_FIELDRATE` 清 0 |
| `PKTSCHED_PKT_EN` | `0xAA8` | bit17 `DRMI_TX_EN` 置 1 时发送、清 0 时停发；写内容之前先清使能 |

写序是清 `DRMI_TX_EN` → 写八个字 → 清 `DRMI_FIELDRATE` → 置 `DRMI_TX_EN`，写完读回八个字与使能位逐字比对。Pixio 的帧（校验和 `0x6E`）八个字是 `0x001A0100`、`0x6B00026E`、`0xD53D6B83`、`0xCD7D1F34`、`0xA706DE1C`、`0x693C463C`、`0x00051102`、`0x00000000`，主机单测 `D116` 逐字核对。

依据 `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h:202、207、314]` `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:865-872、896-920、954-968]`。第一个口的控制器访问白名单与快照项表见[第一个口换模式](../../hdmi/port0-mode-switch/design.md) 与 [HDR10 信令的设计](design.md)。

## 系统打开 HDR 时输出色彩空间的下发

- 系统打开 HDR 后把该目标的输出色彩空间记为 `G2084_P2020`（12）。驱动收到它的前提是时序提交调用 `DxgkDdiSetTimingsFromVidPn`：`OutputWireColorSpace` 只在 `DXGK_SET_TIMING_PATH_INFO` 里，`DXGKARG_COMMITVIDPN` 没有这个字段。SET 类型的分派、时序提交的判定与失败处理见 [EXT-DXG 的打开 HDR 时系统的调用](../../../external/dxgkrnl/advanced-color.md#打开%20HDR%20时系统的调用)。
- 开关 `SetTimings` 缺省为 1，`DxgkDdiSetTimingsFromVidPn` 已挂，驱动从时序提交收到 `G2084_P2020` 并据此写 AVI 与信息帧。注册表把它写成 0 时槽位为 `NULL`，系统调用 `DxgkDdiCommitVidPn`：`activeColorMode` 仍变为 2，但驱动收不到 `G2084_P2020`，不写 HDR 的 AVI 与信息帧（[时序提交新接口](../../topology/set-timings/README.md#开关与挂接)）。
- 系统打开 HDR 时要求源模式集里有 10 位像素格式：驱动在 `HdrCaps` 为 1、`SetTimings` 非 0、目标报链路能力位 2 且桌面窗口是 Cluster 时另报格式 31 的源模式；源模式集只有 8 位格式时系统保持 SDR。HDR 主表面的 10 位格式另由第 3 版设扫描地址的平面属性携带。结论与依据见 [EXT-DXG 的类型 16 的扩展位](../../../external/dxgkrnl/advanced-color.md#类型%2016%20的扩展位)。
