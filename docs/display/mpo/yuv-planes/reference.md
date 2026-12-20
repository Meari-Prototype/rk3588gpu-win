# YUV 平面的参考

- 文档号：`DSP-MPO-YUV`。

本文件列出本模块写出的日志行、`gpudiag vop2` 解出的字段，以及拒绝时的原因串。
寄存器与格式码的事实见 [platform.md](platform.md)。

## 日志行

日志行由内核日志写出，行首为级别字母（`I`、`W`）。同一条原因只在第一次写出，此后只计数。

### 能力

```
disp.mpo: caps source <源> call <第几次> (Mpo <开关>, port <口>)[, changed]: MaxPlanes <n>, MaxRGBPlanes <n>, MaxYUVPlanes <n>, OverlayCaps 0x<位>, MaxStretchFactor <千分之一>/1000 (0x<位型>), MaxShrinkFactor <千分之一>/1000 (0x<位型>)
```

- `MaxYUVPlanes` 是池里叠加窗口中 Esmart 的个数（0～2，不超过平面数减 1）；大于 0 时 `OverlayCaps` 含 `0x20`
  （拉伸 YUV），平面数 2～3 时整字 `0xf4`。没有 YUV 平面时 `0xd4`；只有层 0（平面数 1）时 `0xd0`；平面数 0
  （池不可用）时整份能力为 0。

### 核对

放行时每个平面一行：

```
disp.mpo: check source <源> pass <第几次> (call <调用序号>, Mpo <开关>[, plane count changed|, plane config changed]): <n> plane(s) in the call, post composition <n> (ppPostComposition <set|null>); plane <i> layer <L> format <格式> (<格式名>) window <窗口> src <l>,<t>,<r>,<b> dst <l>,<t>,<r>,<b> rot <n> StretchQuality <n> ColorSpaceType <n> SDRWhiteLevel <n> Blend 0x<位> Flags 0x<位>
```

- YUV 平面在 `format` 后多一格 ` (<NV12|YUY2>)`；RGB 平面的格式后面没有这一格。
- 放举行的级别随次数降为 `D`，同一源的前几次是 `I`。

拒绝时一行：

```
disp.mpo: check source <源> rejected (Mpo <开关>): plane <i> layer <L> window <窗口>, field <字段名>, value <十进制> (0x<十六进制>)[ (<格式名>)][; <原因串>][; src <l>,<t>,<r>,<b> dst <l>,<t>,<r>,<b> alloc <宽>x<高> layout <0|1>]
```

- `value` 后紧跟的 ` (<格式名>)` 只在字段是 `Format` 时出现，YUV 打 `NV12` 或 `YUY2`，P010 打 `P010`。
- 原因串与字段的对应见下面的"原因串"一节。

### 翻页

- 换成 YUV 平面的那一帧，每层一行：

  ```
  disp.mpo: flip3 source <源> port <口>: plane <i> layer <L> window <窗口> yuv <NV12|YUY2> y2r <0|1> csc <bt601l|bt709l|bt601f|bt2020> uv 0x<色度地址>
  ```

  `uv` 是写进 `MST_CBCR` 的整字。每口前 32 行写出，此后只计数。
- 层换窗口：`disp.mpo: flip3 source <源> port <口>: layer <L> moved from <旧窗口> to <新窗口>`。同一层同一对窗口只在
  变化时写一次。
- 关掉不再用的窗口：`disp.mpo: flip3 source <源> port <口>: overlay <窗口> closed, no layer lands on it (region0_ctrl
  win_en 0 and uv_swap 0, ctrl0 y2r 0)`。

## gpudiag vop2 的 win 行

`gpudiag vop2` 的每个开着的窗口一行（`-raw` 时关着的也打）。Esmart 窗口的格式码是 YUV 时，行尾追加六项：

```
  win ESMART2  on  no slot  owner VP0 bus 0 yrgb 0x0C uv 0x0D 1920x1080 -> 1920x1080 at 0,0 fmt 4 yuv NV12 uv_swap 1 y2r 1 csc bt709l uv 0xDF629000 uvvir 0x02000200
```

样例是电脑上用模拟转储运行得到的原文，不是开发板读数。

| 字段 | 含义 | 来源（Esmart 窗口块内偏移） |
|---|---|---|
| `fmt <码>` | 格式码，十进制；一直打，不认得的码也打原值 | `REGION0_CTRL`（`+0x10`）`[5:1]` |
| `yuv <名字>` | 格式码的名字，只在认得时追加 | 下表 |
| `uv_swap <0\|1>` | 色度字节交换 | `REGION0_CTRL` bit16 |
| `y2r <0\|1>` | 窗口做 YUV 到 RGB 的转换 | `CTRL0`（`+0x00`）bit0 |
| `csc <模式名>` | 转换矩阵：`bt601l`、`bt709l`、`bt601f`、`bt2020` | `CTRL0` `[3:2]` |
| `uv 0x<8 位十六进制>` | 色度平面的扫描地址 | `MST_CBCR`（`+0x18`） |
| `uvvir 0x<8 位十六进制>` | 亮度行距（低 16 位）与色度行距（高 16 位），单位 32 位字 | `VIR`（`+0x1C`） |

格式码的名字（`REGION0_CTRL` 的 `[5:1]`）：

| 码 | 名字 | 说明 |
|---|---|---|
| `0x04` | `NV12` | 半平面 4:2:0，本驱动写这个码 |
| `0x05` | `NV16` | 半平面 4:2:2，Windows 没有分配格式 |
| `0x06` | `NV24` | 半平面 4:4:4，Windows 没有分配格式 |
| `0x08` | `YVYU422` | 打包 4:2:2 |
| `0x09` | `YVYU420` | 打包 4:2:0 |
| `0x0A` | `YUY2` | 打包 4:2:2，字节序 Y0 U Y1 V，本驱动写这个码；TRM 的表把它叫 VYUY422，`uv_swap` 置 1 之后即 YUY2 |
| `0x0B` | `VYUY420` | 打包 4:2:0 |
| `0x14` | `YUV420_10B` | 紧凑 10 位，4 个样点 5 字节 |
| `0x15` | `YUV422_10B` | 紧凑 10 位 |
| `0x16` | `YUV444_10B` | 紧凑 10 位 |

- 名字表以外的格式码不追加 `yuv` 一格：RGB 与不认得的码照旧只打 `fmt` 的数字。格式码取自
  [platform.md](platform.md) 的格式码一节。
- 行内其余字段（槽、归属、总线、读通道号、源与目标尺寸、位置）的含义见
  [诊断工具的参考](../../../testing/helpers/diag-tools/reference.md#vop2%20的%20win%20行)。

## 原因串

### 格式与矩阵

| 原因串 | 触发 | 字段与取值 |
|---|---|---|
| `p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only` | 格式是 P010 | `Format`，格式原值 `0x30313050` |
| `a yuv plane needs a ycbcr color space` | 平面的颜色空间不是 YCbCr 类 | `ColorSpaceType`，颜色空间原值 |
| `hlg has no conversion in the esmart window` | 颜色空间是 HLG（18、19） | `ColorSpaceType` |
| `a gamma 2.4 plane differs from the output transfer function` | 颜色空间是 G24（22～24） | `ColorSpaceType` |
| `full-range bt.709 has no esmart matrix` | 输出 SDR 而平面的颜色空间是 9 | `ColorSpaceType` |
| `bt.2020 primaries need a gamut conversion` | 输出 SDR 而颜色空间是 10、11、15 | `ColorSpaceType` |
| `an st 2084 plane needs an hdr output` | 输出 SDR 而颜色空间是 13、16 | `ColorSpaceType` |
| `an sdr plane on an hdr output needs tone mapping` | 输出 HDR10 而颜色空间不是 13、16 | `ColorSpaceType` |
| `output color space takes no yuv plane` | 输出既不是 SDR 也不是 HDR10 | `output color space`，取本源的输出色彩空间 |
| `the plane matrix differs from the ycbcr wire matrix` | 线路是 YCbCr 且矩阵与线路不同 | `ColorSpaceType` |

### 窗口分派

| 原因串 | 触发 | 字段与取值 |
|---|---|---|
| `a yuv plane needs an esmart window` | 线性 YUV 的层没有可用的 Esmart 窗口 | `window for the layer`，那个不合需要的窗口 |
| `an afbc plane needs a cluster window` | AFBC 的层没有可用的 Cluster 窗口 | `window for the layer` |
| `the pool has no overlay window` | 池里没有叠加窗口 | `window for the layer`，`none` |
| `layer <L> is not in this call and sits on <窗口>; the layer order needs it on <窗口>` | 没列出而开着的那层原来不在层号要求的窗口上 | `window for the layer`，要求的窗口 |

### 核对与写表

| 原因串 | 触发 | 字段与取值 |
|---|---|---|
| `a yuv plane must be in a scanout segment` | YUV 平面的分配不在光圈段 | `allocation segment`，分配的段集合 |
| `the pitch is 0, not a multiple of 4, or shorter than one source row` | 行距装不下源行；YUV 按亮度每像素字节判 | `Pitch` |
| `the scan address is 0, not page aligned, or the window runs past 4 GiB` | 色度平面的最后一个字节越过 4 GiB 时也按这一条拒 | `the scan address`，地址低 32 位 |
| `the source rect runs past the allocation, or the allocation size is 0` | 源矩形越出分配宽高 | `SrcRect against the allocation record` |
| `bad parameter` | 半平面 YUV 没有色度起点（`ChromaOffset` 为 0） | `allocation chroma offset`，取值 0 |

- 表格以外的写表原因串（窗口、格式、目标出屏、读通道号、倍率、奇宽、裁剪下限）与 RGB 共用同一张表，
  见[多平面翻页的设计](../plane-flip/design.md#DSP-MPO-FLIP-FIELD%20拒绝字段与原因名)。
- 原因串的判序与收下的集合见 [design.md](design.md) 的矩阵选择一节。
