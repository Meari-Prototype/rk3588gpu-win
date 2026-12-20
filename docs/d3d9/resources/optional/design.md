# 可选资源入口的设计

本文件写四个入口各判什么、按什么次序判、目的分哪几类，以及有关的设计选择。入口的日志与返回码见 [reference.md](reference.md)。

## 概述

四个入口都是 D3D9 设备函数表的成员：`UpdateSubresourceUP` 与 `Discard` 把应用或运行时的系统内存写进资源、或声明内容不再需要；`SetConvolutionKernelMono` 与 `ComposeRects` 是 D3D9Ex 的两个可选能力，本驱动前者收下记录、后者核对后拒绝。四个入口都只把 `D3DDDI` 的结构换成 `D3D9ResOpt.h` 的判定入参，再按结论写入或返回错误码；判定次序、取值上限与原因串只在那一个头文件里。

判定与写入分开的原因：目的框、块对齐、子资源范围这几条与设备无关，可以在电脑上按 SDK 的取值逐项单测；入口本身要设备对象、pipe 与运行时结构，只在开发板上判。

## 四个入口各做什么

| 入口 | 本模块的回答 |
|---|---|
| `UpdateSubresourceUP` | 把 `pSysMemUP` 指向的系统内存写进 `SubResourceIndex` 指的子资源，回 `S_OK` |
| `Discard` | 收下不做，回 `S_OK` |
| `SetConvolutionKernelMono` | 宽高在 1×1～7×7 时记进设备对象，回 `S_OK` |
| `ComposeRects` | 参数合格时写原因、回 `E_NOTIMPL` |

## `UpdateSubresourceUP` 的判定次序

入口在 `D3D9Resource.cpp` 的 `D3D9UpdateSubresourceUP`，纯判定在 `D3D9ResOpt.h` 的 `UpdateUpPlan`。次序：

1. `hDevice` 或 `data` 为空：回 `E_INVALIDARG`。
2. 进 `pipe_lock`，过设备状态门（`D3D9_STATE_GATE`）。设备已判丢失或移除时回 `D3DDDIERR_DEVICEREMOVED`，不写。
3. 资源句柄为空或不是本设备的资源：回 `E_INVALIDARG`。D3D9 的资源句柄就是资源对象指针，驱动没有另一张"设备到资源"的表（与 `Present`、`Lock` 一族同一做法）。
4. `SubResourceIndex` 不小于资源的子资源数，或资源的子资源表为空：回 `E_INVALIDARG`。
5. 目的框：`Flags.BoxValid` 为 0 时目的框是整个子资源，由子资源的尺寸填；为 1 时按 `DstBox` 核次序（`left < right`、`top < bottom`、`front < back`）、范围（终点不超出子资源的尺寸）、压缩格式另核块对齐。不合回 `E_INVALIDARG`。
6. `pSysMemUP` 为空：回 `E_INVALIDARG`。
7. 写进目的存储（下一节的三类）。都写不了时回 `E_NOTIMPL` 并写原因。
8. 写成功后清子资源的 `cpu_dirty`，并在第 0 级上传后置自动生成 mip 的脏标记（`D3D9MarkAutogenMipmapsDirty`）。

目的框的取值口径：

- 缓冲只有一个字节维度：`Left`/`Right` 是字节偏移，`Top`、`Bottom`、`Front`、`Back` 不参与。缓冲的字节数放在 `width`（`D3D9ResOpt.h` 的 `UpGeometry` 一项约定），每像素字节数不用于缓冲。
- 块压缩的框按整块写：起点落在块边界上；终点落在块边界上，或正好是子资源的边长（mip 的边长不是 4 的倍数时，最后一个块只有一部分落在资源内）。
- 源字节数是这一框实际占用的字节数，算法为 `(层数 − 1) × 层距 + (行数 − 1) × 行距 + 一行的字节数`，块压缩按块行与块列算，缓冲就是框的长度。入口只按这个数读调用方的缓冲。
- 运行时对单层二维纹理的 `DepthPitch` 可能给 0，对纹理的 `RowPitch` 必须给；给 0 时按格式算行距与层距，免得判定与写入各拿一个 0。

### 行距与块口径

目的子资源的系统内存副本按子资源自己的行距与层距排（`sub->pitch`、`sub->slice_pitch`，创建时按格式与 4 字节对齐算好）。每像素与每块的字节数、行距与行数只有一张表：`D3D9FormatBytesPerPixel`、`D3D9FormatBlockSize`、`D3D9FormatRowPitch`、`D3D9FormatRowCount`。块压缩的格式一律 4×4 的块，块大小按格式取。

纹理写入经 `D3D9TextureSubdata`，它的行距与行数与上面同一张表：源行距比一行的字节数大时先按行收成紧凑副本，再交 `texture_subdata`；CPU 映射不了的资源（`PIPE_RESOURCE_FLAG_UNMAPPABLE`）先建暂存纹理、拷进去再 blit。

## 目的分三类

`UpdateSubresourceUP` 的目的按资源的存储形态分三类，次序与 `D3D9Resource` 的字段一致：

| 目的 | 条件 | 写法 |
|---|---|---|
| pipe 资源 | 资源的 `pipe_resource` 非空 | 缓冲经 `buffer_subdata`，纹理经 `texture_subdata` |
| 系统内存副本 | 没有 pipe 资源而子资源的 `data` 非空 | 按目的子资源的行距与层距逐行 `memcpy` |
| 两者都没有 | 上面的两条都不成立 | 回 `E_NOTIMPL`，写对象、子资源、格式、池、标志与 `user_memory` |

- 缓冲的 `Discard` 位按整段丢弃（`PIPE_MAP_DISCARD_WHOLE_RESOURCE`），没有这一位时按区间丢弃（`PIPE_MAP_DISCARD_RANGE`）；`NoOverwrite` 位按不同步写（`PIPE_MAP_UNSYNCHRONIZED`）。两者都只是性能提示。
- 纹理的 `Discard` 与 `NoOverwrite` 两位只作提示，统一按 `PIPE_MAP_WRITE | PIPE_MAP_DISCARD_RANGE` 写：这一框本来就要被覆盖，框外的部分照旧保留。与 D3D11 一侧的 `ResourceUpdateSubResourceUP` 同一口径。
- 缓冲的字节数与偏移原样交 `buffer_subdata`；纹理的级由 `D3D9PipeMipLevel` 换算，面由 `D3D9PipeLayer` 换算，框的 `front` 加在面之后。
- 只有 CPU 存储的资源写进系统内存副本，同时清 `cpu_dirty`：内容已经在 CPU 侧，绘制前的上传不必再拷一次。

## 子资源号到级与面

`D3D9Private.h` 的两个函数是 D3D9 一侧唯一的换算处：

- 级：`D3D9PipeMipLevel` 取 `sub % mip_levels`，`mip_levels` 为 0 时按 1 算。
- 面：`D3D9PipeLayer` 取 `sub / mip_levels`；资源不是立方体、pipe 资源的 `array_size` 也不大于 1 时恒为 0（单面资源的面号不参与）。

`D3D9ResOpt.h` 不重复这套换算：判定只按子资源的几何与格式算框与字节数，级与面由调用点在写 pipe 资源时取。理由与 [Lock 与上传](../lock/README.md) 的子资源号口径相同，两处不能各有一份。

## 锁与并发

- 四个入口都在设备状态门之后；设备已判丢失或移除时不写、回 `D3DDDIERR_DEVICEREMOVED`。
- 只有 `UpdateSubresourceUP` 进 `pipe_lock`：它写 pipe 资源或系统内存副本，与运行时工作线程的绘制、`Lock`/`Unlock` 共用同一个 pipe 上下文。`Discard`、`SetConvolutionKernelMono` 与 `ComposeRects` 不调 pipe，只读设备对象上的字段。
- `worker_upload_lock` 只护 `sub->worker_upload_buffer` 那条快照上传（`D3D9CaptureWorkerBufferUpload` 写入、`D3D9ReleaseWorkerBufferUpload` 释放）。`UpdateSubresourceUP` 把调用方的内存直接交 `texture_subdata`/`buffer_subdata`，不经过 `u_upload_alloc`，也不动那份快照，因此只进 `pipe_lock`。既有的 `BufBlt` 一类同样不释放该快照，属既有行为。
- 系统内存副本的写入也在 `pipe_lock` 里：同一子资源的系统内存可能正被工作线程的上传读，而 `cpu_dirty` 的置位与清除由两边共用。

## 丢弃为什么收下不做

`Discard` 的语义是"这块内容不再需要"：被丢的内容在再次写入之前本来就读不得，留着不清也满足规格。因此入口只核对参数（资源句柄、子资源范围），合格就回 `S_OK`，限频写一行；越界说明运行时与驱动对子资源数的理解不一致，回 `E_INVALIDARG` 并写原因。与 D3D11 一侧的 `Discard11_1` 同一口径，它是空函数。

`NumRects` 与 `pRects` 只记日志：矩形是性能提示的更细粒度，不影响正确性，也不改变子资源范围。

## 卷积核为什么收下记录

`SetConvolutionKernelMono` 的宽高由 API 限定在 1×1～7×7（"the filter kernel resolution ranges from 1 x 1 to 7 x 7" [参考: ext-src\ms-ddi-d3d9-mpo-opt\api\nf-d3d9-idirect3ddevice9ex-setconvolutionmonokernel.md:90]）。入口按这个范围核对：不合回 `E_INVALIDARG` 并写取值；合格把宽高记进设备对象的 `conv_kernel_width`、`conv_kernel_height`，回 `S_OK`。

- 收下的理由是设备错误与状态块：卷积核在状态块里（`D3DSBT_PIXELSTATE`），运行时应用状态块时会再送；返回失败会留成设备错误，下一次 `Present` 直接把它交给应用、不调驱动。
- 两个权重指针不读：API 要求它们必须为 `NULL`（"This parameter must be `NULL`, which will set the weights equal to the default value" [参考: ext-src\ms-ddi-d3d9-mpo-opt\api\nf-d3d9-idirect3ddevice9ex-setconvolutionmonokernel.md:74-80]），权重取默认值。日志只记两个指针是否为空。
- 采样不使用记录的宽高：`D3DPTFILTERCAPS_CONVOLUTIONMONO` 没有报，运行时不会把一位纹理的卷积采样交给驱动；记录只为状态块的往返与排查。

## 按位合成为什么核对后拒绝

`ComposeRects` 的源与目的必须是 `D3DFMT_A1`，且不能是同一张表面（"The source and destination surfaces cannot be the same surface"、"The source and destination surfaces must be created with the `D3DFMT_A1` format" [参考: ext-src\ms-ddi-d3d9-mpo-opt\api\nf-d3d9-idirect3ddevice9ex-composerects.md:120-121]）。参数次序（`D3D9ResOpt.h` 的 `ComposeRectsArgsOk`）：

1. 源资源句柄为空：回 `E_INVALIDARG`，原因写 `source-resource`。
2. 目的资源句柄为空：回 `E_INVALIDARG`，原因写 `destination-resource`。
3. 两个句柄指向同一份资源：回 `E_INVALIDARG`，原因写 `same-resource`。
4. `NumRects` 大于 `0xFFFF`：回 `E_INVALIDARG`，原因写 `rect-count`。`0xFFFF` 是 API 的矩形数上限（`D3DCOMPOSERECTS_MAXNUMRECTS`）[SDK: shared/d3d9types.h:2009]。
5. `Operation` 不在 1～4（复制、或、与、非）：回 `E_INVALIDARG`，原因写 `operation`。`D3DDDICOMPOSERECTS_FORCE_UINT`（0x7FFFFFFF）是枚举的哨兵值，不是可用的操作。
6. 全部合格：写一行（两个资源的格式与池、子资源号、矩形数、操作、偏移，原因 `D3DFMT_A1 is not reported, one-bit composition is not implemented`），回 `E_NOTIMPL`。

- 两个矩形描述表的句柄（`hSrcRectDescsVB`、`hDstRectDescsVB`）不核：合成不实现，读到它们之前就回 `E_NOTIMPL`；本驱动不报一位格式，正常使用中运行时不送合格的合成输入（[README.md](README.md) 的"谁会调这四个入口"）。
- 回 `E_NOTIMPL` 而不是成功：一位合成没有实现，返回成功等于声称结果正确。正常使用中到不了这个入口，因此不会有失败码留下；到了说明有程序绕过了格式核对，日志里的原因足够定位。
- 与 API 层失败码的区别见 [README.md](README.md) 的"一位格式与单色卷积为什么不做"：应用调 `ComposeRects` 时先在 API 层获得格式不支持的返回码，DDI 层收不到这样的调用。

## 与 D3D11 一侧的关系

| 项 | D3D11 一侧 | D3D9 一侧 |
|---|---|---|
| 上传入口 | `ResourceUpdateSubResourceUP` 经 `texture_map`/`buffer_map` 带 `WRITE \| DISCARD_RANGE`，逐 z 片 `util_copy_rect` | `texture_subdata`/`buffer_subdata`，做法与口径同一套；`Discard` 与 `NoOverwrite` 在缓冲上翻译成映射位，纹理上只作提示 |
| 丢弃 | `Discard11_1` 是空函数 | `Discard` 核对子资源范围后收下，回 `S_OK` |
| 上传锁 | 前端各入口共用上下文与映射 | 只进 `pipe_lock`；`worker_upload_lock` 只护工作线程的锁区快照 |
| 一位格式与卷积 | 不涉及（D3D11 没有这两个能力） | 不报 `D3DFMT_A1` 与 `D3DPTFILTERCAPS_CONVOLUTIONMONO` |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 判定写成不依赖 Windows 头的纯函数 | 目的框、块对齐与子资源范围可以在电脑上逐项单测，入口只在开发板上判 | 判定写在入口里，靠上板日志判 | `D3D9ResOpt.h` 文件头；`D3D9ResOpt_test.cpp` |
| 目的框与源字节数先算，再写 | 一次计算要读的源字节数，入口不多读调用方的缓冲；块压缩与缓冲的两种维度只在判定里处理一次 | 入口里按行逐行算，判定与写入各算一遍 | `D3D9ResOpt.h` 的 `UpdateUpPlan` |
| 三类目的按存储形态分，都写不了才回 `E_NOTIMPL` | 有 pipe 资源时写 GPU；只有系统内存副本时写 CPU；两种情况都是正常输入，返回失败会留成设备错误 | 只支持 pipe 资源，其余一律拒绝 | `D3D9Resource.cpp` 的三类分支 |
| 纹理的 `Discard` 与 `NoOverwrite` 只作提示 | 这一框本来就要被覆盖，框外照旧保留；与 D3D11 一侧的映射位同一口径 | 纹理上按整段丢弃 | `D3D9TextureSubdata`；[上传与销毁](../../../d3d-umd/resources/resources-upload/README.md) |
| `Discard` 收下不做、回 `S_OK` | 丢弃是提示，内容读不得，留着不清满足规格；返回失败没有意义 | 清掉内容或换分配 | D3D11 一侧的 `Discard11_1` |
| 卷积核收下记录、回 `S_OK` | 卷积核在像素状态块里，运行时应用状态块时会再送；返回失败会留成设备错误 | 按能力位不报而回 `E_NOTIMPL` | [参考: ext-src\ms-ddi-d3d9-mpo-opt\api\nf-d3d9-idirect3ddevice9ex-setconvolutionmonokernel.md:90-95] |
| 不报 `D3DFMT_A1` 与 `D3DPTFILTERCAPS_CONVOLUTIONMONO`，`ComposeRects` 回 `E_NOTIMPL` | 报告能力位就要实现一位纹理的存储、采样与按位合成；D3D9On12、DXVK、Wine 与 NVIDIA 的原生 D3D9 驱动都不支持 | 实现一位格式与卷积采样（另行实现） | [README.md](README.md) 的"一位格式与单色卷积为什么不做" |
| 子资源号的级与面只由 `D3D9PipeMipLevel`、`D3D9PipeLayer` 换算 | 与 `Lock`、`Present` 一族同一处换算，两处各写一份会分叉 | 在 `D3D9ResOpt.h` 里再算一次 | `D3D9Private.h` |

## 没做与未验证

- 未验证：功能等级 9_3 的 D3D11 设备是否真的把 `UpdateSubresource` 与 `DiscardResource` 落到 D3D9 驱动接口。落不到时探针 `-ropt` 的前四项只作环境门，入口本身的行为不受影响。
- 未验证：开发板上这四个入口是否被调用。现有日志里没有它们的未实现行，也没有实现后的调用行；探针 `-ropt` 不交帧、不上屏，只在电脑上运行过。
- 没做：一位格式（`D3DFMT_A1`）的存储、采样与按位合成。格式表与 `TextureFilterCaps` 都不报，`ComposeRects` 回 `E_NOTIMPL` 并写原因。
- 没做：卷积采样的着色器路径。卷积核的宽高只记录，采样不使用。
- 没做：`ComposeRects` 的矩形描述表校验与矩形内容读取。合成不实现，读到矩形之前就返回。
