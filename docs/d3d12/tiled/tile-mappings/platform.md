# 块映射的平台规则

本文件写块映射只属于 API、DDI、WDDM 与开发板的外部规则：区域与范围的缺省规则、多堆、`NO_HAZARD` 的含义、`CopyTileMappings` 的重叠规则、堆与映射的生命周期规则、WDDM 收回 GPU 虚拟地址的时机，以及开发板上三个块入口的入参（尚未取得）。本驱动自己的做法见 [design.md](design.md)。

原文取自本机的接口文档与头文件：

- D3D12 接口文档：`ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\`，引用写作 `[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/<文件>:<行号>]`。
- DDI 头文件：WDK 的 `um\d3d12umddi.h`，引用写作 `[SDK: um/d3d12umddi.h:<行号>]`。三个块入口在 `windows-driver-docs-ddi` 里没有参考页，以头文件为准。
- WDDM 文档：`ext-src\windows-driver-docs\` 与 `ext-src\ms-ddi-updategpuva\`。

## UpdateTileMappings 的 API 规则

- 资源建立时全部映射为 NULL："Mappings start off all NULL when a resource is initially created." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:109]
- D3D12 与 D3D11 的关键不同："D3D12 allows a reserved resource to have tiles from multiple heaps." 每次调用只给一个堆，多个堆靠多次调用 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:100]。
- 单个区域时起点与大小两个数组可以为空：起点为空表示全 0，大小为空表示整份资源；起点不为空而大小为空时每个区域 1 块 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:113-115]。
- 区域重叠时后面的覆盖前面的："if regions overlap in a single call, the updates later in the list overwrite the areas that overlap with previous updates." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:120]
- 只定义 NULL 映射时不必给堆 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:123]。
- 四种范围标志的含义与 `NumRanges` 为 1 时 `pRangeTileCounts` 可以为空 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:127-137]。
- 保留资源与放置资源遵守同一组别名、初始化与数据继承规则 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-updatetilemappings.md:142]。应用因此在拆堆之前不再访问映射到它的块。
- 枚举与结构 `D3D12DDI_TILED_RESOURCE_COORDINATE`、`D3D12DDI_TILE_REGION_SIZE`、三组标志 [SDK: um/d3d12umddi.h:613-670]；两个队列入口的原型 [SDK: um/d3d12umddi.h:1852-1873]，在命令队列表里的位置 [SDK: um/d3d12umddi.h:2734-2735]。

## NO_HAZARD

D3D12 的 API 文档对 `D3D12_TILE_MAPPING_FLAG_NO_HAZARD` 写的是"Unsupported, do not use." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_tile_mapping_flags.md:61-63]。DDI 头文件仍定义这一位（0x1）。本驱动收下这一位，不改变队列次序。

## CopyTileMappings

- 三个参数（目的起点、源起点、区域大小）都是必填的。
- 源与目的区域可以重叠："the result of the copy in this situation is as if the source was saved to a temporary location" [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-copytilemappings.md:87]。

## WDDM 与页表

- 销毁分配时，WDDM 自动收回与它关联的全部 GPU 虚拟地址："All virtual addresses associated with an allocation are automatically freed when the allocation is destroyed" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/per-process-gpu-virtual-address-spaces.md:16]。本驱动保留资源的页表更新经 kmod 交给 VidMm、按分配句柄映射，这一条因此适用：拆堆入口放掉内存之后，页表不再指向它。收回之后这些地址不再有映射；本驱动把仍映射到它的块改成 NULL，当场或在下一个队列入口绑回零页（[design.md](design.md) 的"拆堆时仍有块映射到它"）。
- 用户态驱动的页表更新排在渲染栅栏之后："operations will be queued behind the rendering fence" [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:82]。这一说明不要求 CPU 等页表更新完成。
- 页表更新由系统在 GPU 上排序："The page table updates are executed on a paging context, dedicated to the rendering context specified, and executed on the GPU only after the associated rendering context signaled **FenceValue** for the specified monitored fence object. When the page table updates are finished, the paging context signals the monitored fence object to **FenceValue**+1, allowing the rendering context to do tight interlocking with the page table updates." [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:53]。本驱动据此只排队、不在 CPU 上等完成点：页表更新以队列完成时间线的当前点为 `FenceValue` 排出，随后在同一个队列的内核上下文上 GPU 等这块栅栏到达完成点；此后交到这个上下文的工作（驱动的提交与运行时发的 `Signal`、`Wait`）都排在页表更新之后。
- `Flags.DoNotWait` 的含义是系统在执行之前不等同步对象："When set to 1, there will be no wait for the sync objects before executing the operations." [参考: ext-src/ms-ddi-updategpuva/ns-d3dumddi-_d3dddicb_updategpuvirtualaddress.md:87]。块映射必须排在此前的绘制之后（"ensure that the updates are applied synchronously between draw operations" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:10]），因此本驱动的块映射一律以 `Flags.DoNotWait` 为 0 交出；"不在 CPU 上等"由驱动自己做到，与这一位无关。
- 入口不得因队列上的应用等待而阻塞：页表更新排在渲染上下文的 GPU 等待之后，"those operations will be queued behind an arbitrary long GPU wait (the app could even deadlock and never signal)" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:41]。
- 系统的节流仍可能阻塞调用线程："When the number of queued update operations exceeds 128, the calling thread will be blocked until the previous operations are processed by the video memory manager." [参考: ext-src/ms-ddi-updategpuva/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb.md:82]。这是系统行为，驱动不另加等待。
- 排队中的页表更新引用的内存由系统留在驻留要求里："as long as there are queued page table updates referencing a particular tile pool, the video memory manager will keep that tile pool in the residency requirement for the application" [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:49]。
- 当 kmod 设备建在 D3D12 传输上时，页表更新必须携带某条 D3D12 队列的同步点，不带同步点的更新被拒绝（开发板实测，原文见[保留资源的平台规则](../reserved/platform.md)的"页表更新必须携带队列的同步点"）。

## 开发板上的入参

三个块入口（`pfnUpdateTileMappings`、`pfnCopyTileMappings`、`pfnCopyTiles`）在 DDI 上的入参：未取得。要取的项：

- 区域起点、区域大小、范围块数与标志在 DDI 上是空指针还是运行时填好的值。D3D11 一侧的 DDI 实测是运行时把单区域、全空的情形填好（[D3D11 块映射的设计](../../../d3d11/optional/tile-mapping/design.md)的"区域"表），D3D12 一侧未取得。
- `NO_HAZARD` 是否原样传下。
- 队列入口在哪个队列句柄上调用。

取法：`$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_TILED_TIER='1'; .\d3d12probe.exe -tile`，详细日志打开，读 `pfnUpdateTileMappings: args:` 与 `pfnCopyTileMappings: args:` 两种行。本驱动对空指针与填好的值两种形式都收下，单测各覆盖一次（[testing.md](testing.md)）。

已取得的几次运行里，保留资源都没有建成，或建成后第一次整份绑定被拒（开发板实测），这两种行都是 0 行。
