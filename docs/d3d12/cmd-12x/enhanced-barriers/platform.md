# 增强屏障的平台规则

本文件写增强屏障只属于系统与硬件的外部规则：运行时把传统屏障换算成增强屏障、布局与队列的相容、区间屏障的结构、拆分对的语义、丢弃必须初始化压缩元数据、同步与访问的配对、子资源区间的两种含义。本驱动自己的判定见 [design.md](design.md)。

原文取自本机的规格与驱动文档：

- 规格：`ext-src\DirectX-Specs\d3d\D3D12EnhancedBarriers.md`，引用写作 `[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:<行号>]`。
- 微软的驱动文档：`ext-src\windows-driver-docs\windows-driver-docs-pr\display\enhanced-barriers.md`。
- 结构定义：`%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.x64.10.0.26100.6584\c\Include\10.0.26100.0\um\d3d12umddi.h`，引用写作 `[SDK: um/d3d12umddi.h:<行号>]`。

## 报能力位之后传统屏障不再进驱动

规格的"Compatibility with legacy D3D12_RESOURCE_STATES"一节写明（原文的双空格按原样）：

> The D3D12 runtime internally translates all `ResourceBarrier` calls to equivalent Enhanced Barriers at the driver interface.  Legacy barrier DDI's are never invoked on a driver supporting enhanced barriers.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:547]

因此驱动报出增强屏障能力之后，应用的传统 `ResourceBarrier` 与 `ID3D12GraphicsCommandList7::Barrier` 都经运行时换算成 `pfnBarrier` 的屏障项；命令列表表的 `pfnResourceBarrier` 不再被调用。能力位由 1006 的 `EnhancedBarriersSupported` 回答（[reference.md](reference.md) 的"1006 的这一位"）。

规格的"Legacy layouts"一节写明内部布局的约束：

> These layouts are not exposed in the public API and may not be used in enhanced `Barrier` API calls.  Invalid layout values in `Barrier` API calls, including these, result in removal of command list.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:572]

同节列出五个内部布局 `D3D12_BARRIER_LAYOUT_LEGACY_COPY_DEST`、`_LEGACY_COPY_SOURCE`、`_LEGACY_PIXEL_SHADER_RESOURCE`、`_LEGACY_SHADER_RESOURCE`、`_LEGACY_DIRECT_QUEUE_GENERIC_READ_COMPUTE_QUEUE_ACCESSIBLE`，取值分别是 `0x80000001`、`0x80000000`、`0x80000003`、`0x80000002` 与 31。它们由运行时换算传统屏障时产生，任何队列类型都能收到；应用不能用它们。取值与枚举次序见 [reference.md](reference.md) 的"表项"一节。

## 布局与队列的相容

驱动文档写明两个布局都要与执行屏障的队列类型相容：

> Both **LayoutBefore** and **LayoutAfter** must be compatible with the type of queue performing the barrier. For example, a compute queue can't transition a subresource into or out of **D3D12DDI_BARRIER_LAYOUT_RENDER_TARGET**.

[网页: https://learn.microsoft.com/windows-hardware/drivers/display/enhanced-barriers]

规格的"Command Queue Layout Compatibility"一节按队列类型列出可用的布局 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:797-859]。本驱动按这一节写成布局表，三类列表的对应如下：

| 布局 | 直接列表 | 计算列表 | 复制列表 |
|---|---|---|---|
| `COMMON`（与 `PRESENT` 同值 0）、`UNDEFINED` | 可用 | 可用 | 可用 |
| `RENDER_TARGET`、`DEPTH_STENCIL_WRITE`、`DEPTH_STENCIL_READ`、`RESOLVE_SOURCE`、`RESOLVE_DEST`、`SHADING_RATE_SOURCE` | 可用 | 不符 | 不符 |
| `DIRECT_QUEUE_COMMON`、`DIRECT_QUEUE_GENERIC_READ`、`DIRECT_QUEUE_UNORDERED_ACCESS`、`DIRECT_QUEUE_SHADER_RESOURCE`、`DIRECT_QUEUE_COPY_SOURCE`、`DIRECT_QUEUE_COPY_DEST` | 可用 | 不符 | 不符 |
| `GENERIC_READ`、`UNORDERED_ACCESS`、`SHADER_RESOURCE`、`COPY_SOURCE`、`COPY_DEST` | 可用 | 可用 | 不符 |
| `COMPUTE_QUEUE_COMMON`、`COMPUTE_QUEUE_GENERIC_READ`、`COMPUTE_QUEUE_UNORDERED_ACCESS`、`COMPUTE_QUEUE_SHADER_RESOURCE`、`COMPUTE_QUEUE_COPY_SOURCE`、`COMPUTE_QUEUE_COPY_DEST` | 不符 | 可用 | 不符 |
| 视频解码、视频处理、视频编码各两个布局，以及 `VIDEO_QUEUE_COMMON` | 不符 | 不符 | 不符 |
| `LEGACY_*` 五个 | 可用 | 可用 | 可用 |

- 复制列表收 `COMMON`、`UNDEFINED` 与 `LEGACY_*`：规格的复制列表一段只列 `COMMON` 一项 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:839-841]。
- `DIRECT_QUEUE_*` 六个是直接队列专用。驱动文档写明它们不兼容计算队列，但在直接队列上可以被计算操作使用 [网页: https://learn.microsoft.com/windows-hardware/drivers/display/enhanced-barriers]。
- 视频队列只列 `COMMON` 与各自的三个布局；本驱动拒绝视频队列（`d3d12_queue_rules.h`），三类列表上没有视频队列，因此视频布局始终与列表不符。
- `UNDEFINED` 表示不关心的初始布局，不在规格的队列表里；`VIDEO_QUEUE_COMMON` 也不在规格的三张队列表里。

## 区间屏障

`D3D12DDI_RANGED_BARRIER_0094` 只有四个字段，没有同步与访问：

```c
typedef struct D3D12DDI_RANGED_BARRIER_0094
{
    D3D12DDI_RANGED_BARRIER_FLAGS_0094 Flags;
    D3D12DDI_HRESOURCE hResource;
    UINT Subresource;
    D3D12DDI_RANGE Range;
} D3D12DDI_RANGED_BARRIER_0094;
```

[SDK: um/d3d12umddi.h:11269-11283]

- `Flags` 在 0094 版有三个已知位：`D3D12DDI_RANGED_BARRIER_FLAG_ATOMIC_COPY_0094`（0x1）、`_ACQUIRE_0094`（0x2）、`_RELEASE_0094`（0x4）[SDK: um/d3d12umddi.h:11269-11274]。
- 区间屏障取代传统屏障里的区间项 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:2989-2991]。
- 本驱动对这一类固定按全部阶段的内存写到读写，`Flags` 的已知位之外写一行原因、仍然并入。

全局屏障不能拆开：

> Note: Global barriers CAN NOT be split.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:2225]

## 拆分屏障

规格的"Split Barriers"一节写明驱动可以自行选择完成时刻（原文的双空格按原样）：

> A split barrier provides a hint to a driver that a state transition must occur between two points in a command stream, even across `ExecuteCommandLists` boundaries.  Drivers may complete the required layout transitions and cache flushes any time between the start and end of a split barrier.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:715-717]

拆分对由两个屏障组成：前一个的 `SyncAfter` 为 `D3D12_BARRIER_SYNC_SPLIT`，后一个的 `SyncBefore` 为 `D3D12_BARRIER_SYNC_SPLIT`。两半的 `LayoutBefore`、`LayoutAfter`、`AccessBefore`、`AccessAfter` 必须相同，两半之间不能再有同一资源的屏障 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:719-721]。同一 `ExecuteCommandLists` 范围内不成对的 `BEGIN` 或 `END` 按未使用处理 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:741]。

## 丢弃与压缩元数据

规格的 `D3D12_TEXTURE_BARRIER_FLAG_DISCARD` 一节写明（原文的双空格按原样）：

> Can only be used when `LayoutBefore` is `D3D12_BARRIER_LAYOUT_UNDEFINED`.  Typically, this is used to initialize compression metadata as part of a barrier that activates an aliased resource.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:2258-2260]

驱动文档写明含 `DISCARD` 位时压缩元数据的义务：

> Enhanced barriers support an option to Discard as part of a barrier. Barrier layout transitions from D3D12DDI_BARRIER_LAYOUT_UNDEFINED to any potentially compressed layout (for example, D3D12DDI_BARRIER_LAYOUT_RENDER_TARGET, D3D12DDI_BARRIER_LAYOUT_DEPTH_STENCIL, D3D12DDI_BARRIER_LAYOUT_UNORDERED_ACCESS) MUST initialize compression metadata when D3D12DDI_TEXTURE_BARRIER_FLAG_DISCARD is present in the D3D12DDI_TEXTURE_BARRIER::Flags member.

[网页: https://learn.microsoft.com/windows-hardware/drivers/display/enhanced-barriers]

规格的 `Barrier Ordering` 一节要求先完成被停用资源的写，再激活同内存上的另一资源：

> For example a barrier that 'deactivates' a resource must flush any caches before another barrier that 'activates' a different resource on the same memory, possible clearing metadata.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:518]

因此本驱动在计算与复制列表上先录全阶段屏障，再把 AFBC 头部写零；全部填充之后再录一条全阶段屏障。前一条处理旧写到元数据写入的写后写次序，后一条让应用之后的读写看到写零。复制队列的兼容布局只有 `COMMON`（规格同节只列这一项 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:839-841]），因此复制列表上的合法激活是 `UNDEFINED` → `COMMON`，同样带 `DISCARD` 并写零。

同节列出屏障前后可以再次使用一个子资源的条件，其中一条是压缩元数据已初始化 [网页: https://learn.microsoft.com/windows-hardware/drivers/display/enhanced-barriers]。Mali 的 AFBC 头部就是这类压缩元数据：头部区间由 `d3d12_texture_afbc_header_range`（`d3d12_texture.h`）查询，三维的段数与片距由 `d3d12_texture_afbc_header_slices` 查询，清零头部的做法见[放置与别名的设计](../../textures/placed-aliasing/design.md)。

## 同步与访问的配对

规格的"Synchronization"一节写明同步 NONE 与访问的强制配对：

> If a barrier `SyncBefore` is `D3D12_BARRIER_SYNC_NONE`, then `AccessBefore` MUST be `D3D12_BARRIER_ACCESS_NO_ACCESS`.  In this case, there MUST have been no preceding barriers or accesses made to that resource in the same `ExecuteCommandLists` scope.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:304]

`D3D12_BARRIER_SYNC_NONE` 一节（第 1678 行起）重复这一配对，并写明 `SyncAfter` 一侧同样适用：

> For non-fence barriers, `SyncBefore` value of `D3D12_BARRIER_SYNC_NONE` indicates NO PRECEDING work must complete before executing the barrier.  This MUST be paired with an `AccessBefore` value of `D3D12_BARRIER_ACCESS_NO_ACCESS`.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:1680]

`D3D12_BARRIER_ACCESS_NO_ACCESS` 一节写明：

> `D3D12_BARRIER_ACCESS_NO_ACCESS` may not be combined with other access bits.

[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:2177]

本驱动对这两条各写一行原因、仍然换算：`NO_ACCESS` 与别的位同置时按别的位换算，`Sync NONE` 而访问不是 `NO_ACCESS` 时两者仍然换算。

## 子资源区间

`D3D12_BARRIER_SUBRESOURCE_RANGE` 的六个字段中，`NumMipLevels` 为 0 时 `IndexOrFirstMipLevel` 是子资源下标（可以是 `0xffffffff`，表示全部子资源），其余四个字段忽略；不为 0 时按 mip、层、平面三段展开 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:2185-2200]。本驱动的展开与越界判定见 [design.md](design.md) 的"判定次序"。

## 队列类型

本驱动的命令列表只有三种队列类型：直接（`D3D12DDI_COMMAND_QUEUE_FLAG_3D`）、计算（`_COMPUTE`）、复制（`_COPY`）。队列类型按 `QueueFlags` 的最高类型位取（`d3d12_queue_rules.h` 的 `d3d12_queue_flags_type`）：直接列表的 `QueueFlags` 含图形位（例如 0x1、0x7），计算列表在开发板实测为 0x6，复制列表为 0x4。视频队列的类型位被 `d3d12_queue_rules.h` 拒绝。
