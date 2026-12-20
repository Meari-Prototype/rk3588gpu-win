# 10 位输出接口参考

上级：[10 位输出](README.md)。做法与原因见 [10 位输出的设计](design.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `VideoFormat.h` | 紧凑区的布局：`VfmtLayout` 的 `compact_pitch`、`compact_offset[2]`，`vfmtHasCompact`、`vfmtCompactRowBytes` |
| `VideoB10State.h` | 纯逻辑：`b10DecodeTarget`（解码单元的输出地址）、`b10PlanLayer`（每层两次绘制）、`b10CompactExtent`、CPU 参照 `b10Sample` 与 `b10UnpackPlane` |
| `VideoB10Nir.h` | 转换片元着色器的 NIR（拆包算式） |
| `VideoCore.h`、`VideoCore.cpp` | 转换的公共层：片元着色器、状态对象与两次绘制（`VideoCoreB10Convert`、`VideoCoreB10Destroy`；入参见结构 `VideoCoreB10Desc`） |
| `VideoB10.cpp` | D3D11 的入口：`VideoB10TargetPlanes`、`VideoB10ConvertAfterDecode`（换算出公共层的入参）、`VideoB10SyncBeforeCpu`、`VideoB10Destroy` |
| `VideoResource.cpp` | 建资源与打开共享资源时导入紧凑区的两个 `R8_UINT` 源别名（`VideoResource::compact[2]`），销毁时放掉 |

单测：`VideoB10State_test.cpp`（`d3d10umd_video_b10_state`）、`VideoB10Nir_test.c`（`d3d10umd_video_b10_nir`）。

## 解码路径的调用顺序

各格式的结束帧（H.264、HEVC、VP9）都按下面的顺序走，P010 解码纹理只在第 2、4 步与 NV12 不同。第 1、3～5 步是解码器公共层（`src/rockchip/vcore/vcore_decode.cpp`）一帧收尾的同一份，HEVC Main10 与 VP9 profile 2 不另写，D3D9 的 DXVA2 解码也走它：

1. 取输出目标：D3D11 的输出目标回调（`VideoSubmit.cpp`，建视图时延后的映射在这里补上）内部调 `VideoB10TargetPlanes`，给出这一层的亮度与色度地址、行距、对齐高度与 `compact`。开始帧记下的亮度地址（`SubmitState::out_luma_gpu`）对 P010 已是紧凑亮度的地址。
2. 组库输入：当前帧与参考帧的亮度地址、行距、对齐高度一律取第 1 步的输出目标；位深取码流（DXVA 图像参数）的位深，8 或 10。不要再取 `layout.row_pitch`：它是 P010 平面的行距。10 位码流而输出目标是 NV12（`compact` = 0）时写原因拒绝。
3. 提交：公共层的一帧收尾先 3D → 视频的等待（公共层的 `VideoCoreSyncBeforeDecode`），再提交写表（`VideoCoreSubmitFrameTable`），再视频 → 3D 的等待（`VideoCoreSyncAfterSubmit`）。
4. 转换：同一段收尾里，输出目标是紧凑区时经转换回调调 `VideoB10ConvertAfterDecode(pDevice, outRes, outFirstSlice, srcBits)`，srcBits 是第 2 步交给库的位深。视频 → 3D 的 GPU 等待没排上时公共层先 CPU 等视频栅栏到本帧的值再转换；两种等待都没成立时不转换，写一行 `video: EndFrame FAIL … field=video->3D` 并把这一帧报失败（结束帧不交回可给运行时看的错误，只跳过这一帧，见 [提交侧的设计](../submit/design.md)）。转换失败时写一行 `video: EndFrame FAIL … field=P010 convert value=failed`，同样报失败（同一口径）：P010 平面保持上一次的内容；解码已完成，参考读的是紧凑区，表面号表仍然写回，不置等恢复点。
5. 记栅栏值：同一段收尾里经记栅栏回调 `outRes->video->fence_value = next_fence`。

## 入口

### `VideoB10TargetPlanes`

```c
int VideoB10TargetPlanes(const struct VideoResource *v, uint32_t layer,
                         uint32_t *out_luma_gpu, uint32_t *out_chroma_gpu,
                         uint32_t *out_stride, uint32_t *out_aligned_height,
                         int *out_compact);
```

- 给出解码单元在这一层的输出：亮度与色度的 32 位地址、行距、对齐高度。P010 解码纹理指紧凑区，`*out_compact` = 1；NV12 指它自己的两个平面，`*out_compact` = 0。两种都满足"色度 = 亮度 + 行距 × 对齐高度"。
- 前提：表面已映射（`VideoDecoderSurfaceMap`，开始帧与建输出视图时都会做）。
- 返回非 0：资源为空或是缓冲、未映射、层号不小于层数、地址超过 32 位；出参清零。调用方写原因。
- 亮度地址与开始帧记下的亮度地址相同；表面号表按它记项，清项也按它。

### `VideoB10ConvertAfterDecode`

```c
int VideoB10ConvertAfterDecode(Device *pDevice, Resource *pRes, uint32_t layer,
                               uint32_t src_bits);
```

- 在设备的 pipe 上下文上画两次，把这一层的紧凑区转成 P010 的两个平面；画前画后保存与还原应用的 pipe 状态；画完 flush，记 3D 提交点到 `VideoResource::b10_point`。转换本身在公共层（下面的 `VideoCoreB10Convert`），本入口核对设备与资源之后把 `VideoResource` 的读数换成公共层的入参。
- `src_bits`：10 表示紧凑区是紧凑 10 位，8 表示紧凑区是 NV12（HEVC Main10 解码器收到 8 位码流）。
- 前提：本帧的解码已提交，`VideoSubmitSyncAfterSubmit` 对本帧的栅栏值回了 true（3D 上下文已排上对它的 GPU 等待）。不满足时转换会读到解码之前的内容。
- 返回 0 成功。返回非 0 时已写原因（日志前缀 `video: P010 convert`，每个原因只写第一行，之后计数，拆设备时写合计行），P010 平面保持转换前的内容；调用方不必再写同一原因，是否 `SetError` 由调用方按结束帧的口径决定。
- 拒绝原因：参数（不是视频纹理、设备没有视频部分）、规划（`field=layout.compact_pitch` 资源没有紧凑区，`layer`，`srcBits`，`size`）、别名缺失、着色器或状态对象无法创建、采样视图无法创建、`VideoPipeStateSave` 不可用、顶点上传失败。
- 只转一层：一帧只写一层输出，转换只画这一层。

### `VideoCoreB10Convert`（公共层）

```c
int VideoCoreB10Convert(struct pipe_context *pipe, struct VideoCoreB10 **io,
                        const struct VideoCoreB10Desc *desc,
                        uint64_t *out_submit_point);
```

- 与 D3D 无关的转换入口，D3D11 与 D3D9 共用：建（第一次调用时现建）八个片元着色器变体、顶点着色器与五个状态对象，画两次，画前画后调 `VideoPipeStateSave`、`VideoPipeStateRestore`，画完 flush 并取 3D 上下文 VM 栅栏的提交点写 `*out_submit_point`（3D 上下文没有回答时不写，保持调用方给的值）。
- `io`：本设备的转换状态对象，为 NULL 时现建；建不齐时此后按 `field=…` 的原因拒绝，不再重试。
- `desc`：一次转换的资源读数。`layout` 是资源布局（紧凑区行距为 0 表示没有紧凑区）；`width`、`height` 是逻辑尺寸，`array_size` 是层数，`layer` 是要转换的层号；`dxgi_format` 与 `hAllocation` 只进日志；`src_bits` 是紧凑区的位深（10 或 8）；`compact[2]` 是紧凑亮度与紧凑色度的源别名，`dst[2]` 是 P010 亮度与色度的目标别名。
- 32 位映射与驻留的判定留在调用方：入口收到的是已经可用的别名，不取 kmod 句柄与地址；它不认 D3D 设备，失败只回非 0 并写原因，设备是否丢失由调用方判断与上报。
- 返回值、拒绝原因与日志行同上面的 `VideoB10ConvertAfterDecode`；计数在本设备的转换状态对象里（一台设备一份），`VideoCoreB10Destroy` 拆对象之前写本对象的合计行。

### `VideoB10SyncBeforeCpu`

```c
bool VideoB10SyncBeforeCpu(Device *pDevice, const Resource *pRes,
                           const char *where, bool nowait);
```

- `VideoSyncBeforeCpuAccess` 在等视频栅栏之后调它，调用方不必另调。`b10_point` 为 0（没有转换写过）时直接返回。
- 等 3D 上下文的 VM 栅栏到 `b10_point`：等到完成或设备丢失，不设上限（`VideoCoreCpuWait`）；设备丢失交 `CheckDeviceLost`。`nowait` 时转换未完成即回 false（映射报 `DXGI_DDI_ERR_WASSTILLDRAWING`）。日志前缀 `video: CPU wait for P010 conversion`。

### `VideoB10Destroy`

`DestroyVideoDevice` 在 pipe 还活着时调，放掉 8 个片元着色器、顶点着色器与 5 个状态对象，本设备有过转换或拒绝时写一行合计 `video: P010 convert totals converted=… plan=… alias=… build=… view=… save=… upload=…`。入口一侧的参数核对（`field=resource`）不进合计行，只写第一行。

### 视频 → 3D 等待的结果

公共层 `VideoCore.cpp` 的 `VideoCoreSyncAfterSubmit` 回 true：3D 上下文已排上对本帧视频栅栏的 GPU 等待，或本帧没有信号值（栅栏值 0）。回 false：设备丢失、取不到 3D 上下文、等待排不上（原因已写）。回 false 时公共层的收尾 CPU 等视频栅栏到本帧的值，等到之后转换；CPU 等也失败时这一帧报失败、不转换。NV12 目标不转换，等待的结果同样决定这一帧报成功还是失败。

## 限制

- 只有带 `BIND_DECODER` 的 P010 有紧凑区；P010 暂存纹理与视频处理器的 P010 输入不变。
- 每层多占的显存：1920×1080 为 4,177,920 字节（6,266,880 → 10,444,800）。
- 转换在设备的 3D 上下文上执行，与应用的绘制排在同一条时间线；每帧多一次 3D 提交。
- 打开共享资源的另一个设备也导入紧凑区的源别名，可以作解码输出；转换在做解码的设备上执行。
