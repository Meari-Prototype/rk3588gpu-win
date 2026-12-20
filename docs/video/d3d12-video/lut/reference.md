# 视频处理查找表的参考

本文件写查找表的能力回答、原因短词、日志行、参数块与对外函数。设计与流程见 [design.md](design.md)。

## 入口

| 表与项 | 函数 | 内容 |
|---|---|---|
| 能力类 52（`PROCESS_SUPPORT1`） | `answer_process_support1`（`d3d12_video_caps.c`） | 到 `FilterRangeSupport` 为止交给类 5 的回答函数，另写 `SupportLUT` |
| 能力类 53（`PROCESSOR_SIZE2`） | `answer_processor_size2`（`d3d12_video_caps.c`） | 与类 9 的回答相同，另核每路的 `ConfigurationLUT` |
| 设备视频表 `pfnCalcPrivateVideoProcessorSize`、`pfnCreateVideoProcessor`（0110 版） | `d3d12_video_vp_calc_private_size_0106`、`d3d12_video_vp_create_0106`（`d3d12_video_vp.c`） | 私有大小与版本 30 相同；建参存下每路的配置 |
| 处理列表表 `pfnProcessFrame`（0106 版） | `d3d12_video_vp_process_frame_0106`（`d3d12_video_vp_record.c`） | 取每路的 `LUTMode` 交给与 `_0043` 共用的核心 |

## 能力回答

类 52：

- 输入样本的颜色空间不是 `CUSTOM` 时，`SupportLUT` 的四个出参全 0（`Flags` 为 NONE）。三个入参（`Format1DLUT`、`Format3DLUT`、`ColorSpace3DLUTOutput`）原样返回。
- 输入是 `CUSTOM` 时，两张表的格式不是五种表格式之一就整组不支持，写 `lut-format-1d` 或 `lut-format-3d`；否则把输入一侧换成 `Format3DLUT` 与 `ColorSpace3DLUTOutput`（该空间是 YCbCr 时格式取 AYUV），与输出经 `d3d12_video_process_pair_check` 判定。
- 通过时 `Flags` 为 0x7、`Native1DLUTSize` 为 1024、`Interpolation3DLUTFlags` 为 0x3、`Dimension3DLUTFlags` 为 0xF。不通过时四者全 0，原因短词由共用判定给出（`input-format`、`output-format`、`stereo`、`color-space`、`size`）。
- 类 5（`PROCESS_SUPPORT`）对 `CUSTOM` 输入仍返回不支持，原因短词为 `color-space`。

类 53：与类 9 对同一输入的回答相同，`MemoryPoolL0Size` 与 `MemoryPoolL1Size` 都是 0；受保护的处理器的回答仍为 0，另写一行原因。每路的 `ConfigurationLUT` 用建处理器同一个函数核对，不合时回 `E_INVALIDARG`。路数超过 8 时不逐路核：建立入口先按 `stream-count` 拒绝。

## 配置核对的原因短词

建处理器 `_0106` 与类 53 共用 `d3d12_video_vp_lut_stream_check`，其内含下表六项；类 52 只核两张表的格式。第一处不合即停，`value` 写该字段的取值；`color-space` 的 `value` 写原值 `CUSTOM` 与 `ConfigFlags`。

| 短词 | 条件 |
|---|---|
| `color-space` | 输入颜色空间是 `CUSTOM`，而 `ConfigFlags` 没有开 `ENABLE` |
| `lut-flags` | `ConfigFlags` 含 `ENABLE` 以外的位；或输入颜色空间已定义而 `ConfigFlags` 非 0 |
| `lut-format-1d` | 开了 `ENABLE`，`Format1DLUT` 不是五种表格式之一 |
| `lut-format-3d` | 开了 `ENABLE`，`Format3DLUT` 不是五种表格式之一 |
| `lut-interp` | `Interpolation3DLUT` 不是 0（三线性）或 1（四面体） |
| `lut-dimension` | `Dimension3DLUT` 不是 0～3 |

## 每帧核对的原因短词

`ProcessFrame` `_0106` 的核对接在现有的每帧核对之后，第一处不合即停。拒绝整帧，列表进入出错态。

| 短词 | 条件 |
|---|---|
| `lut-config` | 这一帧的配置与建处理器时不同；`value` 写第一个不同的字段、帧里的值与描述的值 |
| `lut-1d` | 一维表为空、不是 `TEXTURE1D`，或格式与配置不同 |
| `lut-1d-width` | 一维表的宽不是 1024 |
| `lut-spacing` | 给了间隔曲线，而它不是 `TEXTURE1D`、格式不是 `R16_FLOAT`、宽不是 1024 |
| `lut-3d` | 三维表为空、不是 `TEXTURE3D`、格式与配置不同，或三边不等于维度码的 N |
| `lut-subresource` | 三张表的子资源拆不成平面 0、mip 0、层 0 |
| `lut-staging` | 表的暂存尺寸超出暂存规则的前提（每边不超过 1024、每项不超过 8 字节）；`value` 写 `n` 与每项字节数。前面的核对已排除这类输入，这一条只作防护 |

## 日志行

每种组合第一次写一行关键行，此后只计数：

```
video: ProcessFrame lut in=<码> fmt1d=<码> fmt3d=<码> n=<N> interp=<tri|tet> spacing=<0|1> cs3d=<值>
```

| 字段 | 含义 |
|---|---|
| `in` | 这一路输入格式的层着色器格式码 |
| `fmt1d`、`fmt3d` | 一维表与三维表的格式码，取 5～9 |
| `n` | 三维表每条边的顶点数 |
| `interp` | `tri` 为三线性，`tet` 为四面体 |
| `spacing` | 这一帧给了间隔曲线时为 1 |
| `cs3d` | `ColorSpace3DLUTOutput` 的原值 |

能力回答的行：

| 行 | 含义 |
|---|---|
| `pfnGetCaps(video): Type=52: LUT compound not supported (field=<短词> value=<取值> stream=<号>), SupportFlags=NONE` | 两张表的格式不合；`stream` 为 0，短词为 `lut-format-1d` 或 `lut-format-3d` |
| `pfnGetCaps(video): Type=52: process sample not supported (<短词>) InputColorSpace=CUSTOM(0xFFFFFFFF) InputColorSpace3DLUTOutput=<值> OutputColorSpace=<值>` | 复合级之后的输入一侧与输出的格式对不合，短词由共用判定给出 |
| `pfnGetCaps(video): Type=53: video processor LUT configuration is invalid: stream=<号> field=<短词> value=<取值>, return E_INVALIDARG (0x80070057)` | 某一路的查找表配置不合 |

摘要写在能力回答的统计行里：通过时为 `support1-process support=1 … lut=0x7/1024/0x3/0xf`，其余情况为 `… lut=none`。

拒绝行：

```
pfnCreateVideoProcessor: reject field=<短词> value=<取值> stream=<none|output|流号>, return E_INVALIDARG (0x80070057)
pfnProcessFrame: reject field=<短词> value=<取值> stream=<output|流号>, return E_INVALIDARG (0x80070057), the frame is not recorded
```

同一原因（原因短词）只写第一次，此后只计数。

## 参数块

`struct d3d12_video_vp_lut_params`，112 字节，成员按 std430 对齐。偏移与含义：

| 偏移 | 成员 | 含义 |
|---|---|---|
| 0 | `enable` | 1 走复合级；0 时整个参数块不看 |
| 4 | `in_map` | 1 表示输入格式是 YUV（R = V、G = U、B = Y），0 表示按 R、G、B |
| 8 | `out_yuv` | 1 表示三维表的输出空间是 YCbCr（Y = B、U = G、V = R），0 表示是 RGB |
| 12 | `interp` | 插值模式码：0 三线性，1 四面体 |
| 16 | `csc[12]` | CSC 的三行四列，第 c 行是 `(M0c, M1c, M2c, M3c)` |
| 64 | `lut1d_addr` | 一维表的设备地址 |
| 72 | `lut1d_fmt` | 一维表的格式码（5～9） |
| 76 | `lut1d_size` | 一维表与间隔曲线的项数，固定 1024 |
| 80 | `spacing_addr` | 间隔曲线的设备地址；0 表示均匀间隔 |
| 88 | `lut3d_fmt` | 三维表的格式码（5～9） |
| 92 | `lut3d_n` | 三维表每条边的顶点数 |
| 96 | `lut3d_addr` | 三维表的设备地址 |
| 104 | `lut3d_row_pitch` | 三维表一行的字节数 |
| 108 | `lut3d_slice_pitch` | 三维表相邻层的字节距离 |

层参数块的 `lut_params` 在偏移 40，8 字节，放同一层这份参数块的设备地址；0 表示这一层不走复合级。

## 格式与维度

| 格式码 | 格式 | DXGI 值 |
|---|---|---|
| 5 | `R8G8B8A8_UNORM` | 28 |
| 6 | `B8G8R8A8_UNORM` | 87 |
| 7 | `B8G8R8X8_UNORM` | 88 |
| 8 | `R10G10B10A2_UNORM` | 24 |
| 9 | `R16G16B16A16_FLOAT` | 10 |

一维表与三维表的格式取上表五种；间隔曲线固定 `DXGI_FORMAT_R16_FLOAT`（54），参数块不另编码，按 `spacing_addr` 是否为 0 区分。

| 维度码 | 每条边的顶点数 |
|---|---|
| 0 | 17 |
| 1 | 33 |
| 2 | 45 |
| 3 | 65 |

## 对外函数

| 函数 | 文件 | 用途与约束 |
|---|---|---|
| `d3d12_video_lut_format_ok` | `d3d12_video_lut_rules.h` | 是不是五种表格式之一 |
| `d3d12_video_lut_fmt_code` | 同上 | 表格式对应的层着色器格式码；表外格式回 0 |
| `d3d12_video_lut_dimension_n` | 同上 | 维度码对应的边长；表外码回 0 |
| `d3d12_video_lut_config_check` | 同上 | 一份配置的核对，次序与短词见表；通过回 1、`*why` 为空 |
| `d3d12_video_lut_csc_rows`、`d3d12_video_lut_csc_apply` | 同上 | CSC 的转置与施加，输出钳到 [0, 1] |
| `d3d12_video_lut_1d_uniform`、`d3d12_video_lut_1d_spacing` | 同上 | 一维表的两种查法，输出钳到 [0, 1] |
| `d3d12_video_lut_3d_cell`、`d3d12_video_lut_3d_trilinear`、`d3d12_video_lut_3d_tetrahedral` | 同上 | 三维表的坐标与两种插值 |
| `d3d12_video_lut_map_in`、`d3d12_video_lut_map_out` | 同上 | 复合级前后的通道映射 |
| `d3d12_video_lut_staging` | 同上 | 一张表拷进缓冲的行距、层距与总字节数 |
| `d3d12_video_vp_lut_view` | `d3d12_video_vp.c` | 把 DDI 的 `ConfigurationLUT` 填进核对视图 |
| `d3d12_video_vp_lut_stream_check` | 同上 | 一路的颜色空间与配置的一致性核对；建立入口与类 53 共用 |
| `d3d12_video_lut_pair_input` | 同上 | 复合级之后的一路在格式对判定里的输入格式与颜色空间 |
| `d3d12_video_vp_build_params_lut` | `d3d12_video_vp_state.cpp` | 换算入口；走复合级的一路按 `ColorSpace3DLUTOutput` 构造解码半 |

纯逻辑头是静态内联，包含 `d3d12_video_vp_rules.h`，不依赖 DDI 头。枚举与常量与 WDK 头同值，由 `d3d12_video_vp.c` 的编译期断言逐项核对。
