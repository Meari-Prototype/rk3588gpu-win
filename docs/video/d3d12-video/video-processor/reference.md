# 视频处理器的参考

本文件写视频处理器的入口、日志行的原文、原因短词、格式码与两份参数块的字段。设计与每帧的派发次序见 [design.md](design.md)。

## 入口

设备视频表的三项由视频区装上：

| 表项 | 函数 | 内容 |
|---|---|---|
| `pfnCalcPrivateVideoProcessorSize` | `d3d12_video_vp_calc_private_size` | 处理器对象的字节数 |
| `pfnCreateVideoProcessor` | `d3d12_video_vp_create` | 核对描述，存输出描述一份与输入描述至多 8 份 |
| `pfnDestroyVideoProcessor` | `d3d12_video_vp_destroy` | 清魔数 |

处理列表的录制入口是 `pfnProcessFrame`（`d3d12_video_vp_process_frame`，`d3d12_video_vp_record.c`），由视频区装进处理列表表。

给换算与录制之间的接口（`d3d12_video_vp.h`）：

| 名字 | 内容 |
|---|---|
| `struct d3d12_video_vp_plane` | 一个平面：设备地址、行距、纹素宽高、有内容的行数、是否线性 |
| `struct d3d12_video_vp_planes` | 一个面的三个平面 |
| `struct d3d12_video_vp_plan` | 一帧的换算结果：状态码、失败所在的路、目标矩形、`SOURCE_STREAM` 的流号、每路的绘制计划 |
| `d3d12_video_vp_build_params` | 描述与一帧参数换成两份参数块；失败时置状态码 |
| `d3d12_video_vp_route_of` | 分流接入点，在可用时预判 RGA3 并按回退条件交回 PanVK |
| `d3d12_vp_rga3_route_check` | 录制期开关/节点/停用/查找表门控与 `vcore_rga3_route` 预判 |
| `d3d12_video_vp_rga3_seg_begin` | 将基址清 0 的中性描述与偏移打包进段记录，切出后备命令缓冲 |
| `d3d12_vp_rga3_run` | 执行期 S1 取址、最终判定、`rga3_build` 写表与 `HW_RGA3` 提交接力 |
| `d3d12_vp_hw_rga3_register` | 在 `d3d12_vp_hw_table` 登记 RGA3 执行入口 |
| `d3d12_video_process_pair_check` | 格式对、颜色空间、尺寸与立体的共用判定；`PROCESS_SUPPORT` 与建参都调它 |

分流接入点的签名：

```c
enum d3d12_video_vp_route
d3d12_video_vp_route_of(struct d3d12_device *dev,
                        struct d3d12_video_processor *proc,
                        const D3D12DDIARG_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS_0032 *out,
                        const D3D12DDIARG_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS_0043 *in,
                        UINT n, const struct d3d12_video_vp_planes *planes,
                        bool lut_composite, const char **why);
```

`why` 始终非空。路由枚举：`D3D12_VIDEO_VP_ROUTE_PANVK = 0`、`D3D12_VIDEO_VP_ROUTE_RGA3 = 1`。

## 硬件分流

- **录制预判与段记录**：`VideoVpHw` 为 0 或 RGA3 节点不可用时不调 `vcore_rga3_route` 也不写 `d3d12: video-hw ` 行，直接按 PanVK 录制。可用时若 `proc->rga3_disabled` 非 0、任一输入流启用查找表复合级或用 32 位占位基址调 `vcore_rga3_route` 拒绝，按处理器与原因只写第一次日志并录 PanVK；预判通过则将基址清 0 的中性 `vcore_rga3_route_in` 连同输入输出资源句柄与面内偏移存入段记录，并将整帧 PanVK 录进 `d3d12_vp_hw_seg_begin` 交出的后备命令缓冲。
- **执行、回退与停用**：`d3d12_vp_rga3_run` 经 `d3d12_video_res_va32` 取各面真实 32 位地址与面内偏移相加，调 `vcore_rga3_route` 与 `rga3_build` 生成 48 条寄存器写表，交 `D3D12_VIDEO_ROLE_HW_RGA3` 提交并在同一角色接力。取址失败、最终判定不过或建表不过写一次日志后回 `S_FALSE` 执行后备 PanVK；`group_submit` 或接力非设备丢失失败时原子置位 `proc->rga3_disabled` 并写一次 `rga3 context` 日志后回 `S_FALSE`，设备丢失原码返回停止整批。
- **分流日志行（同一处理器同一原因只写第一次）**：

| 前缀与要素 | 含义 |
|---|---|
| `d3d12: video-hw proc=<指针> reason=disabled field=rga3_disabled value=1, route=panvk` | 处理器已标记停用 RGA3，录制或执行直接改走 PanVK |
| `d3d12: video-hw proc=<指针> reason=lut-composite field=lut-composite value=1, route=panvk` | 输入流启用查找表复合级，退回 PanVK |
| `d3d12: video-hw proc=<指针> stream=<流号> reason=<短词> field=<字段> value=<值>, route=panvk` | `vcore_rga3_route` 或 `rga3_build`（`lib-<短词>`）在录制或执行期拒绝 |
| `d3d12: video-hw proc=<指针> [stream=<流号>] reason=s1-va32 field=input-va\|output-va value=<HRESULT>, fallback=panvk` | `d3d12_video_res_va32` 取 32 位地址失败，执行段内后备 PanVK |
| `d3d12: video-hw proc=<指针> rga3 context submit\|join failed field=hresult value=<HRESULT>, disabled=1, fallback=panvk` | 提交流程非设备丢失失败，停用本处理器的 RGA3 并执行后备 |

## 日志的关键行

每帧第一次录制时，每种（输入格式、输出格式、路由、输出是否经暂存、是否 bob）写一行：

```
video: ProcessFrame route=panvk streams=<路数> in=<格式码…> out=<格式码> target=<宽>x<高> staged_in=<路数> staged_out=<0|1> bob=<0|1>
```

| 字段 | 含义 |
|---|---|
| `streams`、`in` | 这一帧的路数；各路的输入格式码，按逗号分隔 |
| `out` | 输出格式码 |
| `target` | 裁到输出面内的目标矩形宽高，也是中间缓冲的宽高 |
| `staged_in` | 经暂存复制的输入路数 |
| `staged_out` | 输出是否经暂存 |
| `bob` | 这一帧是否有按场取行的一路 |

拒绝行分两处，同一原因同一个处理器只写第一次：

```
pfnCreateVideoProcessor: reject field=<短词> value=<取值> stream=<none|output|流号>, return E_INVALIDARG (0x80070057)
pfnProcessFrame: reject field=<短词> value=<取值> stream=<output|流号>, return E_INVALIDARG (0x80070057), the frame is not recorded
```

建参时 `stream` 为 `none` 的行是节点号、保护会话与输入路数三项，为 `output` 的行是输出描述，为流号的行是某一路的输入描述。每帧的拒绝行带 `the frame is not recorded`，之后列表进入出错态。拒绝行同一原因只写第一次，此后仅计数；"收下但没有生效"与裁剪的行同一个处理器各写第一次。

"收下但没有生效"与裁剪的行：

| 行 | 含义 |
|---|---|
| `video: ProcessFrame not-applied field=target-rect value=<左,上 到 右,下> (the target rectangle lies entirely outside the output surface; nothing is recorded)` | 目标矩形整块在输出面外；这一帧没有命令，列表不进入出错态 |
| `video: ProcessFrame not-applied field=color-space value=0x<值> stream=<号> (the color space type does not match format <值>; drawn with the format default)` | 2.0 版色彩空间的类型与格式不符，按格式缺省画 |
| `video: ProcessFrame clamp field=stream-alpha value=<原值> stream=<号> (the plane alpha is outside [0, 1]; clamped to <裁后值>)` | 平面 alpha 越界或非数 |
| `video: ProcessFrame not-applied field=AlphaFillMode value=<模式> stream=<号> alpha=<值> (an NV12 output has no alpha channel)` | 输出没有 alpha 通道而要写的 alpha 小于 1 |
| `video: ProcessFrame not-applied field=DeinterlaceMode value=0x<模式> stream=<号> (field type <值> is interlaced and the processor does not enable BOB; drawn as progressive)` | 本帧隔行而描述没有开 BOB |
| `video: ProcessFrame clamp field=FilterLevels value=<原值> index=<下标> stream=<号> range=<最小..最大> (clamped to the range)` | 描述开了的滤镜本帧取值越界 |

录制失败的行（列表进入出错态，同一句只写第一次）：

| 行 | 含义 |
|---|---|
| `pfnProcessFrame: processor <指针> is not a created video processor (magic 0x<值>)` | 处理器句柄为空或魔数不对 |
| `pfnProcessFrame: invalid argument: output parameters <指针>, input parameters <指针>, streams <数>` | 两个参数块为空或路数为 0 |
| `pfnProcessFrame: command list <指针> has no command pool` | 处理列表没有命令分配器 |
| `pfnProcessFrame: the clipped target rectangle is <宽>x<高>` | 裁后的目标矩形为空 |
| `pfnProcessFrame: command pool <指针> could not provide <字节数> bytes for …` | 临时缓冲分配失败，行末写哪一处（暂存、中间缓冲、输出暂存或参数块） |
| `pfnProcessFrame: backend <入口> returned HRESULT 0x<值>` | 复制、更新、屏障或派发失败，行里写入口与那一趟 |
| `video: ProcessFrame route=<值> is not implemented in this build (route=<说明>)` | 分流接入点返回本模块不实现的去向 |

## 建参的拒绝

原因短词进日志与单测，判定次序固定、第一处不合即停。`pair` 的 `value` 由共用判定给出 `input-format`、`output-format`、`stereo`、`color-space` 或 `size`。

| 短词 | 含义 |
|---|---|
| `node-mask` | `NodeMask` 不是 0 或 1 |
| `protected-session` | 收了受保护会话（本驱动不报） |
| `stream-count` | 输入路数不在 1～能力回答的上限，或描述数组为空 |
| `stereo` | 输出描述要求立体，或某一路的立体格式不是 MONO |
| `alpha-fill` | alpha 填充模式不在 0～3 |
| `alpha-stream` | `SOURCE_STREAM` 的流号不小于路数 |
| `pair` | 某一路与输出组成的格式对不可用；`value` 写共用判定的原因与该路的格式、颜色空间、尺寸 |
| `deinterlace` | 去隔行模式含 BOB 以外的位 |
| `filter` | 滤镜位含四项以外的位 |
| `luma-key` | 亮度键启用 |
| `reference-frames` | 过去或将来参考帧的个数非 0 |
| `auto-processing` | 自动处理启用 |

## 每帧的核对

录制入口在取平面信息之前核对，次序固定、第一处不合即停，`stream` 写所在的路（输出一侧写 `output`）：

| 短词 | 条件 |
|---|---|
| `stream-count` | 本次路数与描述的路数不同，或不在 1～8 |
| `input-resource` | 某一路没有输入资源 |
| `input-format` | 这一路的资源格式与该路描述的格式不同 |
| `input-plane` | 这一路的子资源不是平面 0 的 mip 0 |
| `orientation` | 这一帧的朝向非缺省，而该路描述没有置 `EnableOrientation` |
| `alpha-blending` | 这一帧置 `AlphaBlending.Enable`，而该路描述没有置 `EnableAlphaBlending` |
| `field-type` | 场类型不在 0～2 |
| `reference-frames` | 这一帧的过去或将来参考帧个数非 0 |
| `stereo` | 某一路的 `InputStream[1]` 非空，或 `OutputStream[1]` 非空 |
| `output-resource` | 没有输出资源 |
| `output-format` | 输出资源的格式与输出描述的格式不同 |
| `output-plane` | 输出的子资源不是平面 0 的 mip 0 |
| `target-rect` | 输出目标矩形为空或反向 |

换算一侧的失败另写原因，`stream` 写所在的路或 `output`：

| 短词 | 条件 |
|---|---|
| `format` | 某一路或输出的格式不在格式表里 |
| `color-space` | 颜色空间为保留值或表外值，或一侧的传输特性是 HLG 不能换算 |
| `source-rect` | 源矩形反向、越出输入面，或输入面的宽高为 0 |
| `dest-rect` | 目标矩形反向或为空 |
| `target-rect` | 目标矩形反向、为空或整块落在输出面外；整块在外时整帧不录、不置出错 |
| `orientation` | 朝向不在 0～7 |
| `deinterlace` | 场类型或输出帧号不可用 |
| `alpha-fill` | `SOURCE_STREAM` 的流号超出路数 |

源矩形为空、目标矩形整块在输出面外、目标矩形与输出目标矩形不相交的一路不画，不算错误。

## 格式码

| 码 | 格式 | DXGI 值 | 可作输入 | 可作输出 |
|---|---|---|---|---|
| 0 | 无（表外格式） | — | 否 | 否 |
| 1 | NV12 | 103 | 是 | 是 |
| 2 | P010 | 104 | 是 | 否 |
| 3 | YUY2 | 107 | 是 | 否 |
| 4 | AYUV | 100 | 是 | 否 |
| 5 | R8G8B8A8_UNORM | 28 | 是 | 是 |
| 6 | B8G8R8A8_UNORM | 87 | 是 | 是 |
| 7 | B8G8R8X8_UNORM | 88 | 是 | 是 |
| 8 | R10G10B10A2_UNORM | 24 | 是 | 是 |
| 9 | R16G16B16A16_FLOAT | 10 | 是 | 是 |

输入九种，输出六种。带 alpha 通道的码：4、5、6、8、9；1、2、3、7 不带。AYUV 输入每像素四字节依次为 V、U、Y、A（对应 `R8G8B8A8_UNORM` 视图的 R=V、G=U、B=Y、A=A），`d3d12_video_vp_rules.h` 的 `d3d12_video_vp_ayuv_word` 与 `d3d12_video_vp_unpack_ayuv` 提供与 `vp_layer.comp` 同式的拆包参照。

## 层参数块

352 字节，成员按 std430 对齐。偏移与含义：

| 偏移 | 成员 | 含义 |
|---|---|---|
| 0 | `format` | 输入格式码 |
| 4 | `mode` | 趟别：1 混合 RGB，2 仅写 alpha |
| 8 | `field` | 场号：0 顶场、1 底场、-1 逐行 |
| 12 | `flags` | 位 0：像素 alpha 参与混合 |
| 16 | `plane_alpha` | 平面 alpha |
| 20、24 | `du`、`dv` | 色度取样偏移（纹理坐标） |
| 28 | `tone` | 1 做原色与传输特性换算，0 不做 |
| 32、36 | `in_transfer`、`out_transfer` | 输入与输出一侧的传输特性码 |
| 40 | `lut_params` | 查找表参数块的地址，8 字节；0 表示这一层不走复合级 |
| 48、64 | `affine_u`、`affine_v` | 中间缓冲像素中心到源平面归一化坐标的两行，`m0·x + m1·y + m2` |
| 80 | `clip` | 裁剪框，中间缓冲坐标，左与上闭、右与下开 |
| 96、144、192 | `decode`、`primaries`、`encode` | 颜色管线三段的三行四列，第四列是偏移 |
| 240、248、252、256、260 | `plane0_addr`、`plane0_pitch`、`plane0_width`、`plane0_height`、`plane0_rows` | 平面 0 的地址、行距、纹素宽高、有内容的行数 |
| 272…292 | `plane1_*` | 平面 1 的同五项 |
| 304…324 | `plane2_*` | 平面 2 的同五项；预留，两平面格式只用 0 与 1 |
| 336、344 | `inter_addr`、`inter_pitch` | 中间缓冲的地址与行距 |

## 输出参数块

160 字节。偏移与含义：

| 偏移 | 成员 | 含义 |
|---|---|---|
| 0 | `format` | 输出格式码 |
| 4 | `alpha_write` | 1 写 alpha，0 保留输出面原来的 alpha |
| 8、12 | `origin0_x`、`origin0_y` | 目标矩形在平面 0 的原点 |
| 16、20 | `width`、`height` | 目标矩形（中间缓冲）的宽高 |
| 24、28 | `out_du`、`out_dv` | 输出色度的取样偏移 |
| 32、40 | `inter_addr`、`inter_pitch` | 中间缓冲的地址与行距 |
| 48、56 | `plane0_addr`、`plane0_pitch` | 输出平面 0 的地址与行距 |
| 64、72 | `plane1_addr`、`plane1_pitch` | 输出平面 1 的地址与行距 |
| 80、84 | `origin1_x`、`origin1_y` | 平面 1 的原点，是平面 0 原点的一半向下取整 |
| 96 | `background` | 背景色与 alpha，已换成输出一侧的全范围 RGB |
| 112 | `encode` | 编码半的三行四列 |

## 推常量与工作组数

推常量三份着色器共用，16 字节：参数块的设备地址、趟别、对齐填充。趟别是 `enum d3d12_video_vp_pass`：

| 值 | 趟 |
|---|---|
| 0 | 背景 |
| 1 | 层，混合 RGB |
| 2 | 层，仅写 alpha |
| 3 | 输出，RGB |
| 4 | 输出，亮度 |
| 5 | 输出，色度 |

工作组是 8×8 个调用，一个调用一个输出像素；组数是宽高各按 8 向上取整。色度一趟的宽高按 4:2:0 的边界向外取整后再取整组数。例：

| 目标矩形 | 像素的组数 | 色度的组数 |
|---|---|---|
| 64×64 | 8×8 | 4×4 |
| 128×128 | 16×16 | 8×8 |
| 1920×1080 | 240×135 | 120×68 |
| 1280×720 | 160×90 | 80×45 |
| 65×33 | 9×5 | 5×3 |
