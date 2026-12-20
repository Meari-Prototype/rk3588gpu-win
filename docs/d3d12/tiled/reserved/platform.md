# 保留资源的平台规则

本文件写保留资源只属于运行时、规范、PanVK 与 WDDM 的外部规则：运行时在 DDI 上怎样交下保留资源与平铺能力（开发板实测）、规范的块形状与打包规则、PanVK 的稀疏特性与布局、页表更新的排序要求。本驱动自己的做法见 [design.md](design.md)。

原文取自本机的规范、接口文档与源码：

- D3D11 功能规范第 5.9 节（D3D12 的保留资源沿用其块形状、打包 mip、区域与范围与线性布局）：`ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm`，引用写作 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:<行号>]`。
- D3D11 平铺资源的层级说明（本驱动按其中两个层级的数组限制校验）：`ext-src\ms-win32-d3d11-tiled\`。
- D3D12 接口文档：`ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\`。
- DDI 头文件：WDK 的 `um\d3d12umddi.h`，引用写作 `[SDK: um/d3d12umddi.h:<行号>]`。
- 参考实现：`ext-src\vkd3d-proton`。

## 运行时交下保留资源的方式

以下各条是开发板实测，`RK_D3D12_LEVEL=11_0`、`RK_D3D12_TILED_TIER=1`，探针 `d3d12probe -tile`，两个架构逐项相同。

### 建立入口的入参

运行时建保留资源时调 `pfnCreateHeapAndResource`，三项都为空。保留缓冲的入参原文：

```
heap desc NULL; hRTHeap=0000000000000000; resource desc … ResourceType=1 Width=200000 Flags=0x90 Layout=1; … protected session NULL
```

保留纹理的入参：`ResourceType=3 Width=<1024|2048|4096|512> Flags=0x10 Layout=2`，`MipLevels` 与探针相同（11、12、10、13）。另一次运行里同一组纹理在建立入口上读到 `Layout=0 Flags=0x10`。

同一张纹理在前一行的 `pfnCheckResourceAllocationInfo` 里是 `Layout=2`；驱动对它回答 `UINT64_MAX` 时，运行时仍调建立入口。

`D3D12DDIARG_CREATERESOURCE_0109` 没有 `Alignment` 字段，入参行不含对齐。

因此，本驱动按"堆描述、`hHeap` 与基资源都为空"判定保留资源，不按 `Layout` 判定；二维纹理收 `Layout=0` 与 `Layout=2` 两种。

### 建立失败时运行时移除设备

当建立入口返回失败时，运行时不把返回码交给应用，而是移除设备。开发板实测：驱动对保留缓冲返回 `E_INVALIDARG`（原因行 `resource placement rejected: hHeap is NULL and the base resource is NULL, no heap is named`）之后，探针读到 `hr=0x887a0005 … removed=0x887a0020`。后端不接受稀疏格式时（驱动返回 `E_INVALIDARG`），2048×2048 `BC1_UNORM` 12 级纹理的建立失败同样转成设备移除（`hr=0x887a0005 … removed=0x887a0020`）。因此保留纹理不能靠"先拒绝"让应用改用别的格式：层级报出后，运行时按层级认为可平铺的格式都要建得出（BC1 的处理见"PanVK 一侧"）。

### 平铺能力

驱动对 `TiledResourcesTier` 回答 1 时（`TiledResourcesTier=1: tiled resources tier forced by RK_D3D12_TILED_TIER`），建设备成功，探针的能力行是：

```
tier=1 rgba8_tiled=1 bgra8_tiled=1 rgba16f_tiled=1 bc1_tiled=1 r32f_tiled=1 msaa4_tiled_quality=0
```

- 驱动回答的格式支持不含 `D3D12DDI_FORMAT_SUPPORT_TILED` 时（`format 28 -> 0x22c7df`），探针仍读到五种格式的 `TILED` 位为 1：运行时按层级自行补上这一位，不因驱动不报告而拒绝。
- 4 倍采样的平铺质量档为 0（`pfnCheckMultisampleQualityLevels: format 28 samples 4 flags 0x1 -> 0`）不妨碍运行时接受层级 1。
- 驱动回答层级 2 时，探针经 `CheckFeatureSupport(D3D12_OPTIONS)` 在 11_0 设备上读回 `tier=1`：运行时在 11_0 设备上把层级 2 改为 1。规范写层级 2 要求功能等级 11_1，原因为推断 [推断]。

### 未取得的事实

- `pfnGetMipPacking` 的调用时机与次数：未取得。只确认它不在建立入口之前调用；保留资源建立失败的一次运行里见到 1 行。
- 核心级设备上运行时是否交下保留资源：未取得。探针在核心级设备上整组输出 `SKIP reason=core_level`。
- 三个块入口（`pfnUpdateTileMappings`、`pfnCopyTileMappings`、`pfnCopyTiles`）的入参：未取得，见[块映射的平台规则](../tile-mappings/platform.md)。

## 页表更新必须携带队列的同步点

当 kmod 设备建在 D3D12 传输上时，PanVK 一侧没有设备稀疏上下文，页表更新由调用方按某条队列的同步点排序。开发板实测，PanVK 报告的能力行：

```
MESA: info: panvk: Mali-G610 MC4: sparse binding, sparse buffer and 2D image residency advertised (v10): page table updates are ordered by the caller with its sync points; vkQueueBindSparse has no device sparse context
```

稀疏对象建立时不映射段，段保持预留，留给调用方在 GPU 首次访问之前携带同步点绑定整段：

```
MESA: info: panvk: sparse buffer segment [0x10000, +0x40000]: the creation-time blackhole mapping is left to the caller, which binds the whole segment with its queue sync point before GPU use (page table updates on this device are ordered by the caller)
```

图像同一行写作 `sparse image segment [0x10200000, +0x560000]`。

不带同步点的绑定被拒绝：

```
MESA: error: panvk: sparse page table update refused (object=segment [0x10000, +0x40000] field=after value=NULL ops=4): page table updates on this device are ordered by the caller; there is no device sparse context
```

D3D12 一侧随之返回 `VK_ERROR_UNKNOWN` 折算的 `E_FAIL`（`sparse bind of 4 opaque and 0 image binding(s) failed (VkResult -13, HRESULT 0x80004005)`）。这一条是本驱动在建立入口里不绑定、改由下一个队列入口执行整份绑定的依据（[design.md](design.md) 的"建立后的整份绑定"）。

同一次运行的内核日志 `klog E lines 0, fault/tdr lines 0`；Vulkan 一侧的稀疏测试 `vkcompute` `RESULT pass=5 fail=0 exit=0`。

## 规范的块形状与打包规则

- 二维纹理的标准块形状：8/16/32/64/128 位每像素一个采样分别是 256×256、256×128、128×128、128×64、64×64；4 个采样宽高各除以 2；BC1、BC4 是 512×256，其余 BC 是 256×256 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:5030-5156]。
- 缓冲每块 64 KiB，最后一块可以不满 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:5157-5164]。
- 打包 mip：每切片 M 级打包进 N 块，驱动经 `GetResourceTiling` 报告 M 与 N；应用只能整体映射或整体不映射打包块 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:5166-5180]。在 D3D12 DDI 上，这两个数由 `pfnGetMipPacking` 回答，其余输出由运行时按标准块形状计算 [SDK: um/d3d12umddi.h:2947-2952]。
- 层级 1 从第一个有任意一边不是块尺寸整数倍的级起打包 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6802-6806]；层级 2 从第一个有任意一边小于块尺寸的级起打包，打包块每切片一组 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:6833-6838]。
- 层级 1 的数组限制："Tiled Resources with any mipmaps not a multiple of standard tile size in all dimensions are not allowed to have an array size larger than 1." [参考: ext-src/ms-win32-d3d11-tiled/tier-1.md:25]
- 层级 2 的数组限制："Tiled resources with any mipmaps less than standard tile size in any dimension are not allowed to have an array size larger than 1." [参考: ext-src/ms-win32-d3d11-tiled/tier-2.md:22]
- 保留资源的块映射与放置资源遵守同一组别名、初始化与数据继承规则："Reserved resources must follow the same rules for tile aliasing, initialization, and data inheritance as placed resources." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:142]

## PanVK 一侧

稀疏特性在 v10 上的报告（`panvk_d3d12_internal_sparse_features` 读出）：

| 项 | 取值 | 对本模块的影响 |
|---|---|---|
| `sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D` | 真 | 能建保留缓冲与保留二维纹理 |
| `sparseResidencyStandard2DBlockShape` | 真 | 块粒度与 D3D12 的标准块形状一致 |
| `sparseResidency4Samples` | 假 | 4 倍采样的保留纹理无法创建，质量档回答 0 |
| `sparseResidencyAliased` | 假 | 本模块不读这一项；同一堆块映射给多个资源时的行为未验证（探针 `tile_alias_reuse` 覆盖这一情形） |

稀疏图像的约束（`panvk_d3d12_internal_sparse_image_create`）：二维、单采样、最优 tiling、不挂修饰符链、单 aspect 格式。稀疏驻留图像只用 64 KiB 交错布局（`DRM_FORMAT_MOD_ARM_INTERLEAVED_64K`），不用 AFBC、16×16 交错与线性（[稀疏绑定与驻留的设计](../../../vulkan/device-memory/sparse/design.md)的"稀疏驻留图像的修饰符规则"）。

块压缩格式能建保留纹理：64 KiB 交错布局的块宽高只按纹素块的字节数取，与格式是否压缩无关（"the layout does not change depending on whether a format is compressed or not" [参考: ext-src/mesa-main/include/drm-uapi/drm_fourcc.h:1435]）。PanVK 为带传输用途的块压缩图像补 `BLOCK_TEXEL_VIEW_COMPATIBLE`，拷贝经块字节数相同的 UINT 视图（BC1 对 `R32G32_UINT`）；两者在这一布局下块宽高相同、寻址一致。因此稀疏格式查询对 BC1 回答支持，块形状 512×256×1，与 D3D12 的 BC1 标准块形状相同。

mip 尾由 PanVK 的 `panvk_GetImageSparseMemoryRequirements2` 回答，带 `VK_SPARSE_IMAGE_FORMAT_ALIGNED_MIP_SIZE_BIT`：尾从第一个宽或高不是块形状整数倍的级开始，偏移是该级的起点，大小是层距减去偏移，步长是层距，不报 `SINGLE_MIPTAIL`。这一起点等于层级 1 的打包起点，不晚于层级 2 的打包起点。PanVK 对 2048×2048 `BC1_UNORM` 12 级回答尾从第 3 级起、偏移 0x2a0000、大小 0x90000、步长 0x330000；对 1024×1024 `R8G8B8A8_UNORM` 11 级回答第 4 级起、偏移 0x550000、大小 0x70000；对 512×512 `R8G8B8A8_UNORM` 1 级回答起点 1、另三项 0（PanVK 一侧的主机单测逐项核对，开发板未验证）。本驱动按这四项换算块号空间，见 [design.md](design.md) 的"块号空间与 PanVK mip 尾的换算"。

Windows 上 PanVK 销毁稀疏缓冲与稀疏图像时按预留起点整段释放预留，段里的映射随之放掉（`panvk_buffer.c` 与 `panvk_image.c` 的销毁一路）。

## Mali 的页权限

只读页置 `AP[2]`；对只读页的写报告权限错 `0xC8`～`0xCB`，见 [Mali-G610 的分页](../../../external/mali-g610/paging.md)与[错误码](../../../external/mali-g610/faults.md)。零页因此可写。
