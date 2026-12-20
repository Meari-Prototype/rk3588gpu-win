# 解码直方图与解码时转换的参考

上级：[解码直方图与解码时转换](README.md)。设计见 [design.md](design.md)。

## 能力回答

回答函数的摘要与原因行由 `d3d12_video_caps.c` 的 `answer_decode_conversion`、`answer_decode_histogram`、`answer_decode_support` 写。三个回答与录制一帧时的核对取同一份判定（`d3d12_video_dec_post_rules.h`）。

| 类型 | 结构 | 回答 |
|---|---|---|
| 3 `DECODE_CONVERSION_SUPPORT` | `D3D12DDI_VIDEO_DECODE_CONVERSION_SUPPORT_DATA_0032` | profile 报出、`DecodeSample` 的格式是该 profile 的输出格式、尺寸在库的范围内，且经下列判定全部通过时回答支持：`SupportFlags` 为 `SUPPORTED`（1）；`ScaleSupport` 的范围最小 2 × 2、最大为解码宽高，`Flags` 为 `EVEN_DIMENSIONS_ONLY`（0x2）。否则 `SupportFlags` 为 0、范围与 `Flags` 全 0，回 `S_OK` |
| 18 `DECODE_HISTOGRAM` | `D3D12DDI_VIDEO_DECODE_HISTOGRAM_DATA_0041` | profile 报出、`DecodeFormat` 是该 profile 的输出格式且直方图支持它（NV12、P010）、`Width` 与 `Height` 在 `DECODE_SUPPORT` 的尺寸界内时写 `Components` 0x7、`BinCount` 256、`CounterBitDepth` 32。否则三项全 0，回 `S_OK` |
| 0 `DECODE_SUPPORT` | `D3D12DDI_VIDEO_DECODE_SUPPORT_DATA_0020` | 支持时 `ConfigurationFlags` 为 0x3：`HEIGHT_ALIGNMENT_MULTIPLE_32_REQUIRED`（0x1）与 `POST_PROCESSING_SUPPORTED`（0x2）。后者表示解码之后可以按转换参数做直方图与格式转换，应用据此给出转换参数与直方图缓冲 |

`POST_PROCESSING_SUPPORTED` 的语义见 DDI 的 `D3D12DDI_VIDEO_DECODE_CONFIGURATION_FLAGS_0020` [SDK: um/d3d12umddi.h:4449-4452]。类 3 与类 18 的判定次序与原因短词如下。

类 3（`answer_decode_conversion`）：

1. profile（`profile`）。
2. `DecodeSample.Format.Format` 是该 profile 的输出格式（`format`）。
3. 尺寸在解码库的范围内（`size`）。
4. 输入的格式是 NV12 或 P010（`decode-format`）。
5. 输出的格式是 NV12 或 P010（`output-format`）。
6. 两侧颜色空间与格式对经 `d3d12_video_process_pair_check`（`input-format`、`output-format`、`stereo`、`color-space`、`size`）。
7. 输出宽高非 0 且都是偶数（`output-size`）。能力查询没有输出尺寸，按解码宽高各去掉最低位作代表。
8. 输出宽高不大于解码宽高（`upscale`）。

`FrameRate` 与 `BitRate` 不参与判定：转换在 Mali 上做，不受解码单元的码率与实时性限制。第一次拒绝的详细行带输入的格式、颜色空间与尺寸，以及输出的格式与颜色空间、帧率与码率。

类 18（`answer_decode_histogram`）：

1. profile（`profile`）。
2. `DecodeFormat` 是该 profile 的输出格式（`format`）。
3. 直方图支持这种格式（`format`）：MJPEG 与 JPEG 的 4:2:2 行收 YUY2，这一种是该 profile 的输出格式之一但直方图不支持，同样按 `format` 写原因。
4. `Width` 与 `Height` 在尺寸界内（`size`）。

摘要的形式：类 3 为 `conversion=0x<支持位> range=<宽>x<高>..<宽>x<高> flags=0x<位>` 或 `conversion=0x0 (<短词>)`；类 18 为 `histogram=0x7/256/32` 或 `histogram=none (<短词>)`；类 0 的支持行为 `support=1 tier=1 flags=0x3 <宽>x<高> fmt=<格式>`。

## 录制与执行的原因短词

录制一帧（`pfnDecodeFrame`）时，直方图与转换的核对在 `d3d12_video_dec_rules.h` 的 `d3d12_video_dec_check_args` 里，第一处不合即停，行首为 `pfnDecodeFrame: reject field=<短词> value=<取值>`。

| 短词 | 条件 |
|---|---|
| `hist-offset` | 某一项没有给缓冲，`Offset` 却不是 0 |
| `hist-format` | 给了缓冲，而解码格式不报直方图 |
| `hist-component` | 给了缓冲，而该分量不在解码格式里（NV12、P010 的第 3 项） |
| `hist-resource` | 给的资源不是缓冲 |
| `hist-align` | `Offset` 没有按 256 字节对齐 |
| `hist-size` | 从 `Offset` 起放不下 1024 字节 |
| `decode-format` | 输入的原生格式不是 NV12 或 P010 |
| `output-format` | 输出的格式不是 NV12 或 P010，或格式对判定的输出方向位不认它 |
| `input-format` | 共用格式对判定不认输入一侧的格式 |
| `stereo` | 共用格式对判定认为输入或输出一侧是立体 |
| `color-space` | 两侧颜色空间与格式的类型不符 |
| `output-size` | 输出宽高有 0 或奇数 |
| `upscale` | 输出宽高有一点大于解码宽高 |
| `conv-reference-format` | 参考纹理的格式与解码器堆的格式不同 |
| `conv-reference-subresource` | 参考纹理的子资源不是 mip 0 的平面 0 |
| `conv-reference-size` | 参考纹理的宽高有一点小于解码宽高 |
| `conv-output-size` | 输出资源的宽高有一点小于 `OutputWidth`、`OutputHeight` |

`hist-size` 的取值有两种：`Offset` 大于缓冲大小时，取值写 `Offset` 本身，行尾不带 `component=` 与 `buffer=`；`Offset + 1024` 大于缓冲大小时，取值写 `Offset` 加 1024，行尾带 `component=`（分量号）与 `buffer=`（缓冲大小）。`color-space` 的行尾带两侧颜色空间，两个尺寸短词的行尾带两端的数。

后处理在工作线程上失败或跳过时，由 `d3d12_video_dec_post.c` 写一行原因，字段是下列短词之一。

| 短词 | 条件 |
|---|---|
| `outcome` | 解码结局不是 OK。这一行是跳过行，不是失败行 |
| `output` | 记录里没有参考纹理而 `native_internal` 不是 1 |
| `layout` | 原生输出的视频布局取不到 |
| `subresource` | 原生输出的子资源拆不开 |
| `address` | 原生输出的 32 位地址为 0，或行距为 0、超出 32 位 |
| `native` | 堆内原生面取不到而原因短词为空 |
| `block` | 堆内原生面无法创建 |
| `argument` | 堆内原生面的入参不成 |
| `target` | 原生输出取不到而原因短词为空 |
| `geometry` | 一个分量的几何取不到 |
| `hist-address` | 直方图缓冲的地址为 0 |
| `worker` | 堆上没有工作线程，或设备后端缺屏障入口 |
| `cmdbuf` | 取命令缓冲失败 |
| `conv-input` | 转换的输入取不到 |
| `conv-input-subresource` | 转换的输入子资源拆不开 |
| `conv-output` | 转换的输出资源为空，取值为指针 |
| `conv-output-format` | 转换的输出格式不是 NV12 或 P010 |
| `conv-output-layout` | 转换的输出的布局取不到 |
| `conv-output-subresource` | 转换的输出子资源拆不开 |
| `conv-plane` | 输入或输出的平面信息取不到 |
| `conv-plan` | 视频处理的换算失败，取值为换算的状态码 |
| `conv-layer` | 视频处理的层计划没有画，取值为状态码 |
| `post-block` | 后处理块无法创建 |
| `post-map` | 后处理块没有 CPU 映射或 32 位地址 |
| `conv-dispatch` | 转换的派发失败，取值为趟号 |
| `conv-barrier` | 转换的屏障失败，取值为屏障号 |
| `dispatch-clear` | 直方图的清零派发失败，取值为分量号 |
| `dispatch-hist` | 直方图的累计派发失败，取值为分量号 |
| `barrier` | 直方图两趟之间的屏障失败 |
| `submit` | 提交失败 |

失败的帧结局改 `FAILED`（设备丢失改 `DEVICE_LOST`）、阶段改 `post`，解码状态按"已经提交、参考有效"报 `CONTINUE`。直方图缓冲保持上一次的内容。

## 日志行

每种组合第一次写一行关键行，此后计数：

```
video: decode post conv=<0|1> in=<DXGI> out=<DXGI> size=<宽>x<高> hist=0x<掩码> native=<ref|internal|output>
```

| 字段 | 含义 |
|---|---|
| `conv` | 这一帧开了转换时为 1 |
| `in` | 解码原生输出的格式（解码器堆的格式） |
| `out` | 转换输出的格式；不开转换时与 `in` 相同 |
| `size` | 转换的输出宽高；不开转换时是解码宽高 |
| `hist` | 给了缓冲的分量掩码：0x1 为 Y、0x2 为 U、0x4 为 V |
| `native` | 原生面的来源：`ref` 为应用的参考纹理，`internal` 为堆内原生面，`output` 为应用的目的资源（不开转换） |

跳过行：

```
video: decode post skip object=video decoder heap heap=<指针> field=outcome value=<结局码> frame=<帧号> (<说明>)
```

失败行：

```
video: decode post FAIL object=video decoder heap heap=<指针> field=<短词> value=<取值> frame=<帧号> hresult=0x<码> (<说明>)
```

录制时着色器编译失败的一行（每个堆、每份着色器只写第一次；`value` 是内部着色器号：5 背景、6 层、7 输出、10 直方图）：

```
video: decode post prepare FAIL object=video decoder heap heap=<指针> field=internal shader value=<着色器号> frame=<帧号> (<说明>)
```

说明是"录制时没有编好这份着色器，工作线程执行这一帧时再编一次"。编译失败的原因（后端回的 HRESULT）由 `d3d12_internal_shader_get` 另写一行。

跳过的说明是"这一帧没有解出，直方图缓冲保持原内容"；失败的说明是"这一帧的后处理没有完成，直方图缓冲保持原内容"。同一对象、同一字段与同一取值只写第一次。取值为资源指针的一项（`conv-output`）印指针。

## 对外函数

| 函数 | 文件 | 用途与约束 |
|---|---|---|
| `d3d12_video_dec_post_run` | `d3d12_video_dec_post.c` | 工作线程上的一帧后处理。调用方持堆锁，且已调过结束帧；入参为堆、本帧的命令记录、结果与阶段。结局不是 OK 时只写跳过行；失败时改结局与阶段 |
| `d3d12_video_dec_post_prepare` | `d3d12_video_dec_post.c` | 录制时编好本帧后处理要用的内部着色器：开转换时编视频处理的背景、层、输出三份，给了直方图缓冲时编直方图一份；没有后处理时什么也不做。由 `pfnDecodeFrame` 在追加记录之后、在应用线程上调，不持堆锁。编译失败只写一行原因 |
| `d3d12_internal_shader_prepare` | `d3d12_internal_shader.c` | 预先编译一份内部计算着色器，已编译过时立即回真；设备为空、着色器号越界或编译失败回假 |
| `d3d12_video_dec_heap_post_ensure` | `d3d12_video_dec_core.cpp` | 保证后处理块的输出宽高都不小于入参。已有块的宽高都够时直接成功；否则先等这个堆的最后一个作业再拆旧建新。调用方持堆锁。成功回 `S_OK`，`*out_why` 写原因短词（`argument`、`lost`、`wait`、`block` 等） |
| `d3d12_video_dec_heap_post_release` | `d3d12_video_dec_core.cpp` | 释放后处理块与堆内原生面。拆堆时在紧凑面之后调，调用方持堆锁；`keep_va` 为 1 时只摘记录 |
| `d3d12_video_dec_heap_native_surface` | `d3d12_video_dec_core.cpp` | 交出堆内原生面的块与布局。第一次要时按堆的格式与宽高建，之后一直回同一块；调用方持堆锁。成功回 0，失败回 -1 并写原因短词 |
| `d3d12_video_dec_hist_caps` | `d3d12_video_dec_post_rules.h` | 一种解码格式的直方图能力。NV12 与 P010 写 0x7、256、32，其余写 0；回 1 表示报直方图 |
| `d3d12_video_dec_hist_geometry` | `d3d12_video_dec_post_rules.h` | 一个分量在原生输出里的几何。写到 `struct d3d12_video_dec_hist_geometry`；分量不在格式里、宽高有 0 或样本数为 0 时回 0 |
| `d3d12_video_dec_conv_format_ok` | `d3d12_video_dec_post_rules.h` | 格式是不是解码原生输出的 NV12 或 P010 |
| `d3d12_video_dec_conv_check` | `d3d12_video_dec_post_rules.h` | 转换的核对，次序见[设计](design.md)的"解码时转换"。通过回 1、`*why` 为空；拒绝回 0、`*why` 写短词 |
| `d3d12_video_dec_post_test_capture`、`d3d12_video_dec_post_test_hist_count`、`d3d12_video_dec_post_test_hist_at` | `d3d12_video_dec_post.c` | 只供单测：记下直方图两趟派发时的推常量副本。驱动代码不使用 |

纯逻辑头是静态内联，C 与 C++ 都能包含，不依赖 DDI 头。枚举与常量与 WDK 头同值，由 `d3d12_video_caps.c` 的 `_Static_assert` 逐项核对。
