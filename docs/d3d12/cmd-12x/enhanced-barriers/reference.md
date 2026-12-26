# 增强屏障的参考

上级：[增强屏障](README.md)。判定次序与理由见 [design.md](design.md)；运行时与外部规则见 [platform.md](platform.md)；测试见 [testing.md](testing.md)。

## 表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_ebar.c`（入口）与同目录 `d3d12_cmd_ebar.h`（声明）；纯函数在同目录 `d3d12_ebar_rules.h`（header-only，`static inline`）。命令列表表的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 68。

原型 `PFND3D12DDI_BARRIER_0094` 返回 `VOID` [SDK: um/d3d12umddi.h:13380]：

| 参数 | 类型 | 说明 |
|---|---|---|
| `hDrvCommandList` | `D3D12DDI_HCOMMANDLIST` | 正在录制的列表；已建、已关闭的列表写一行原因、跳过整次调用 |
| `NumBarriers` | `UINT32` | 屏障项个数；为 0 时什么也不录，只写详细行 |
| `pBarriers` | `const D3D12DDIARG_BARRIER_0094 *` | 屏障项数组；为 `NULL` 而个数非 0 时写一行原因、跳过整次调用 |

参数不合法只跳过这一项或这一次调用，不进入出错态；后端缺失或 `cmd_barrier` 失败进入出错态，并经 `pfnSetCommandListErrorCb` 报一次。录制态的核对、结束开着的渲染通道与兑现待清零在 `d3d12_cmd_list_dispatch_target`（`d3d12_cmd_list_state.c`）；后端失败的回报在 `d3d12_cmd_list_backend_failed`。

每一项的结构是 `D3D12DDIARG_BARRIER_0094`：`Type` 加联合体，联合体的四个成员见下表 [SDK: um/d3d12umddi.h 的 D3D12DDIARG_BARRIER_0094 与 D3D12DDI_BARRIER_SUBRESOURCE_RANGE_0088]。

| `Type` | 联合成员 | 字段 |
|---|---|---|
| 0 `GLOBAL` | `GlobalBarrier`（`D3D12DDI_GLOBAL_BARRIER_0088`） | `SyncBefore`、`SyncAfter`、`AccessBefore`、`AccessAfter` |
| 1 `TEXTURE` | `TextureBarrier`（`D3D12DDI_TEXTURE_BARRIER_0088`） | 四个同步与访问字段、`LayoutBefore`、`LayoutAfter`、`hResource`、`Subresources`（`D3D12DDI_BARRIER_SUBRESOURCE_RANGE_0088`）、`Flags`（`D3D12DDI_TEXTURE_BARRIER_FLAG_NONE` 或 `_DISCARD`） |
| 2 `BUFFER` | `BufferBarrier`（`D3D12DDI_BUFFER_BARRIER_0088`） | 四个同步与访问字段、`hResource` |
| 3 `RANGED` | `RangedBarrier`（`D3D12DDI_RANGED_BARRIER_0094`） | `Flags`（`ATOMIC_COPY_0094`、`ACQUIRE_0094`、`RELEASE_0094`）、`hResource`、`Subresource`、`Range` |

- 缓冲屏障在 DDI 里没有 API 的 `Offset` 与 `Size`；区间屏障的字节区间是 `Range.Begin` 与 `Range.End`。
- `PRESENT` 与 `COMMON` 同为 0；`LEGACY_COPY_SOURCE` 到 `LEGACY_PIXEL_SHADER_RESOURCE` 四个从 `0x80000000` 起，`LEGACY_DIRECT_QUEUE_GENERIC_READ_COMPUTE_QUEUE_ACCESSIBLE` 在 `VIDEO_QUEUE_COMMON` 之后、取值 31；`SYNC_INDEX_INPUT` 与 `INPUT_ASSEMBLER` 同值，`EXECUTE_INDIRECT` 与 `PREDICATION` 同值，`ACCESS_INDIRECT_ARGUMENT` 与 `PREDICATION` 同值。

### 1006 的这一位

1006 的 `EnhancedBarriersSupported` 由 `D3D12DDI_D3D12_OPTIONS_DATA_0089` 在 `_0086` 的末尾追加一个 `BOOL`：

- 字段位移等于 `_0086` 的大小（120 字节），`_0089` 的结构是 124 字节；`d3d12_caps.c` 用两条编译期断言核对位移与大小。
- `DataSize` 不小于 `_0089` 的大小时回答 `TRUE`，摘要串末尾追加 `EnhancedBarriersSupported=1`，第一次回答写一行说明；更小的 `DataSize` 不写这一字段，结构之后的字节不动。
- 说明行的原文是 `pfnGetCaps: Type=1006 EnhancedBarriersSupported=TRUE: enhanced barriers supported: pfnBarrier handles all barriers, the runtime no longer calls pfnResourceBarrier`，只写第一次。
- 开发板实测 1006 的查询大小是 124 字节。回答的其余字段与这一位无关，见[加载与设备的参考](../../loading/caps/reference.md)。

## 纯函数

| 函数 | 入参 | 返回 | 用途 |
|---|---|---|---|
| `d3d12_ebar_sync_stages(sync, queue_flags, out_unknown, out_video)` | 同步掩码、列表的 `QueueFlags`、两个可空的输出 | 阶段掩码 | 同步换成阶段；表外的位整项按 `ALL_COMMANDS`，视频三位写进 `out_video`；光线追踪四位逐个换算：`RAYTRACING` 换成计算着色器，`BUILD_RAYTRACING_ACCELERATION_STRUCTURE` 换成加速结构的构建阶段，`COPY_RAYTRACING_ACCELERATION_STRUCTURE` 换成加速结构的拷贝阶段，`EMIT_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO` 换成加速结构的拷贝阶段加传输的复制阶段 |
| `d3d12_ebar_access_flags(access, out_unknown, out_video, out_no_access_mixed)` | 访问掩码、三个可空的输出 | 访问掩码 | 访问换成访问；表外的位按内存读写，视频六位写进 `out_video`，光线追踪两位换成加速结构的读与写访问，`ACCESS_STREAM_OUTPUT` 换成变换反馈的三位访问 |
| `d3d12_ebar_layout_info(layout, out)` | 布局取值、输出 | 无 | 布局的归类：是否认识、是否 `LEGACY_*`、哪些队列类型可用 |
| `d3d12_ebar_layout_queue_ok(layout, queue_flags)` | 布局、列表的 `QueueFlags` | 认识的布局且含列表的队列类型位时为真 | 布局与队列的相容 |
| `d3d12_ebar_split_plan(sync_before, sync_after)` | 两侧的同步掩码 | `d3d12_ebar_split` 的四个取值 | 拆分对的位置：非拆分、前半、后半、两侧都是 `SPLIT` |
| `d3d12_ebar_subresource_range(range, mips, layers, planes, out, out_field)` | 子资源区间、纹理的 mip 数、层数、平面数、输出 | 合法 1，越界 0 | 区间展开与越界判定；越界时把第一个越界的字段名写进 `out_field` |

合成用 `d3d12_barrier_rules.h` 的 `struct d3d12_barrier_combine` 与 `d3d12_barrier_combine_init`、`d3d12_barrier_combine_add`：四个掩码按位或，`full_count` 记计入的项数。`combine_add` 先用 `d3d12_barrier_stages_for_access` 按这一侧的访问位补阶段（变换反馈的三位要求变换反馈阶段，已点光栅化前的着色器时另加间接绘制）。

## 日志行

### 原因行

除下面三行之外，原因行的前缀固定为 `pfnBarrier: command list %p: pBarriers[%u] `，后接下表原文；`%u` 是屏障项在 `pBarriers` 里的下标。同一原因只写第一次，此后仅计数。

| 触发 | 原文 |
|---|---|
| 同步有表外的位 | `%s=0x%x has unknown sync bits, all stages are used` |
| 同步有视频位 | `%s=0x%x has video sync bits, no stage is added for them` |
| 访问有表外的位 | `%s=0x%x has unknown access bits, memory read and write are used` |
| 访问有视频位 | `%s=0x%x has video access bits, no access flag is added for them` |
| `NO_ACCESS` 与别的访问位同置 | `%s=0x%x mixes NO_ACCESS with other access bits, the other bits are converted` |
| `Sync NONE` 而访问不是 `NO_ACCESS` | `%s=NONE but %s=0x%x is not NO_ACCESS, both are converted` |
| 布局不认识 | `%s=0x%x is not a D3D12DDI_BARRIER_LAYOUT value, the barrier is combined without a layout check` |
| 布局与列表的队列类型不符 | `%s=0x%x is not allowed on the %s queue of this command list (QueueFlags=0x%x), the barrier is combined` |
| 子资源区间越界 | `Subresources.%s is out of range (mips %u, layers %u, planes %u), the barrier is combined anyway` |
| `Type` 在 0～3 之外 | `Type=%u is not one of D3D12DDI_BARRIER_TYPE (0..3), the barrier is skipped` |
| 纹理项的资源没有建出 | `TextureBarrier.hResource=%p is not a created texture, the barrier is skipped` |
| 纹理项的资源是缓冲 | `TextureBarrier.hResource=%p is not a texture, the barrier is skipped` |
| 缓冲项的资源没有建出 | `BufferBarrier.hResource=%p is not a created buffer, the barrier is skipped` |
| 缓冲项的资源是纹理 | `BufferBarrier.hResource=%p is not a buffer, the barrier is skipped` |
| 两侧都是 `SPLIT` | `SyncBefore=0x%x and SyncAfter=0x%x both use SPLIT, the barrier is skipped` |
| 全局屏障带 `SPLIT` | `GlobalBarrier.SyncBefore=0x%x SyncAfter=0x%x uses SPLIT, the barrier is skipped` |
| 区间屏障的 `Flags` 有已知位之外的位 | `RangedBarrier.Flags=0x%x has unknown bits, the barrier is combined anyway` |
| `DISCARD` 的 `LayoutBefore` 不是 `UNDEFINED` | `TextureBarrier.Flags=0x%x has DISCARD but LayoutBefore=0x%x is not UNDEFINED, the discard is not done` |
| 计算或复制列表上堆没有整块 VkBuffer | `discard of AFBC texture %p subresource %u on a %s command list: heap %p has no whole-heap VkBuffer, the AFBC header is not zeroed`（`%s` 是 `compute` 或 `copy`） |
| AFBC 头部段数不可用 | `discard of AFBC texture %p subresource %u: the header slices are not available, the AFBC header is not zeroed` |
| 头部偏移、大小或片距未按 4 字节对齐 | `discard of AFBC texture %p subresource %u: header offset=%llu size=%llu stride=%llu is not 4-byte aligned, the AFBC header is not zeroed` |
| 丢弃项数组过大 | `the %u discard item(s) of this call are too large for one array, the discards are not done` |
| 丢弃项数组分配失败 | `cannot allocate the %u discard item(s) of this call, the discards are not done` |

没有项下标前缀的六行：

| 触发 | 原文 |
|---|---|
| `pBarriers` 为空而个数非 0 | `pfnBarrier: command list %p: invalid argument: pBarriers is NULL but NumBarriers=%u, the call is skipped` |
| 后端缺失 | `pfnBarrier: command list %p: this build has no command barrier backend, the global barrier is not recorded` |
| `cmd_barrier` 失败 | `pfnBarrier: command list %p: backend cmd_barrier returned HRESULT 0x%08lx (%u item(s) combined, stages 0x%llx->0x%llx, access 0x%llx->0x%llx), the global barrier is not recorded` |
| 写零所需的后端缺失 | `pfnBarrier: command list %p: this build has no command barrier or fill backend, the AFBC headers are not zeroed` |
| 写零前后屏障失败 | `pfnBarrier: command list %p: backend cmd_barrier returned HRESULT 0x%08lx around the AFBC header fills, the discard is not completed` |
| 填充失败 | `pfnBarrier: command list %p: backend cmd_fill_buffer returned HRESULT 0x%08lx (texture %p subresource %u, buffer %p, offset=%llu, size=%llu), the discard is not completed` |

列表不是录制态时由 `d3d12_cmd_list_dispatch_target` 写 `pfnBarrier: command list %p is created/closed, the call is rejected`（状态名取 `created`、`closed`），见[命令列表的参考](../../commands/command-lists/reference.md)。

### 详细行

| 触发 | 原文 |
|---|---|
| `NumBarriers` 为 0 | `pfnBarrier: command list %p: count 0, nothing recorded` |
| 每一项 | `pfnBarrier: command list %p: pBarriers[%u] Type=%u sync 0x%x->0x%x access 0x%x->0x%x layouts 0x%x->0x%x subresources mip %u+%u layer %u+%u plane %u+%u bytes 0x%llx..0x%llx combines to stages 0x%llx->0x%llx access 0x%llx->0x%llx%s`；`%s` 在拆分前半为 ` (split begin, deferred)`，其余为空 |
| 合成条数为 0 | `pfnBarrier: command list %p: no barrier recorded from %u item(s)` |
| 合成成功 | `pfnBarrier: command list %p: %u item(s), %u combined into one global barrier: stages 0x%llx->0x%llx, access 0x%llx->0x%llx` |
| 丢弃对不带 RT、DS 标志的纹理不起作用 | `pfnBarrier: command list %p: pBarriers[%u] TextureBarrier.hResource=%p (Flags=0x%x) is not a render target or depth stencil texture, the discard has no effect` |
| 一段 AFBC 头部写零成功 | `pfnBarrier: command list %p: pBarriers[%u] discard of AFBC texture %p subresource %u: header slice %u offset=%llu size=%llu zeroed through VkBuffer %p` |

原因行与详细行的开关、计数汇总的写法见[日志的参考](../../loading/logging/reference.md)。丢弃在直接列表上记的待清零由[清除与丢弃的参考](../../render-targets/clears/reference.md)写出。

## 电脑上的检查

两个单测：`D12-X12-EBAR (rules)`（`src/panfrost/d3d12/tests/d3d12_ebar_rules_test.c`，只 include 规则头）与 `D12-X12-EBAR`（同目录 `d3d12_cmd_ebar_test.c`，假后端与假运行时，经 `d3d12_ddi_area_command_lists` 装表后调 `pfnBarrier`）。分组与判据见 [testing.md](testing.md)。
