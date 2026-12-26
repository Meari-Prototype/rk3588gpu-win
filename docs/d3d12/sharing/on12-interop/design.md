# 映射层的共享资源

本文件写 D3D11On12 与 D3D9On12 建共享资源时驱动看到什么、兼容标志为什么不置位、D3D11 一侧的绑定位怎样照参考实现换算，以及这些换算现在的实现状态。组件介绍见 [README.md](README.md)，运行方法与验证记录见 [testing.md](testing.md)。

## 对驱动的要求

| 要求 | 来源 | 本驱动现在的回答 | 归属模块 |
|---|---|---|---|
| 经兼容设备（`ID3D12CompatibilityDevice`）建共享资源，驱动在 DDI 上只收到堆描述与资源描述 | `[参考: ext-src\D3D12TranslationLayer\src\Resource.cpp:521-551]` | 兼容设备与兼容标志由运行时消化，驱动按 `pfnCreateHeapAndResource` 收到的原值建；`-on12 -share` 的两个方向在电脑的 WARP 上通过，开发板上未验证 | [共享堆与资源](../shared-resources/README.md)（`D12-SHR-RES`）、本模块（`D12-SHR-ON12`） |
| 不带兼容标志：描述块的 `compat_flags` 恒为 0 | `[参考: ext-src\D3D12TranslationLayer\src\Resource.cpp:535-548]`、`[参考: ext-src\D3D12TranslationLayer\src\SharedResourceHelpers.cpp:221-237]` | 已实现：`compat_flags` 恒 0，打开方按"不为 0 即拒绝"核对 | 本模块（`D12-SHR-ON12`）、[D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`） |
| 容纳可能的绑定位：D3D11 运行时按它记下的描述建视图，D3D 用户态驱动建出的资源要容纳描述里可能出现的每一位 | `[参考: ext-src\D3D12TranslationLayer\src\SharedResourceHelpers.cpp:106-138]` | 写的一侧写整张表：头部换 `SHADER_RESOURCE`、`RENDER_TARGET`、`UNORDERED_ACCESS`、`DEPTH_STENCIL` 与交换链的 `PRESENT`，描述块第 3 版另记缓冲的 `VERTEX_BUFFER`、`INDEX_BUFFER`、`CONSTANT_BUFFER`、`STREAM_OUTPUT` 与可显示二维纹理的 `DECODER`、`VIDEO_ENCODER`；打开的一侧两路都接受 D3D11 一侧可能的整张表，不再把原生 D3D11 建的表判成"未知位"。每一位的承载位置、版本口径与四种打开情形见下面"补写的六位：承载位置与兼容性" | 本模块（`D12-SHR-ON12`）、[D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`） |
| 同时访问：资源标志按条件加 `SIMULTANEOUS_ACCESS`（0x8），D3D11 驱动把所有共享资源按同时访问处理 | `[参考: ext-src\D3D12TranslationLayer\src\Resource.cpp:494-531]`、`[参考: ext-src\DirectX-Specs\d3d\ResourceHeaps.md:1832-1856]` | 头部已按条件加 0x8；映射层建的带这一位的共享纹理在本驱动上打开后是否按共享资源处理未验证，原因是要取回映射层建共享资源的日志 | 本模块（`D12-SHR-ON12`）、[D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`） |
| 以 11_0 设备建：映射层用 `D3D_FEATURE_LEVEL_11_0` 建底层 D3D12 设备 | `[参考: ext-src\D3D11On12\src\adapter.cpp:48]`、`[参考: ext-src\ms-d3d9on12\D3D9On12\include\pch.h:182]` | 不设 `RK_D3D12_LEVEL` 时按逐项判定报出最高等级（开发板上是 11_1），满足；设 `RK_D3D12_LEVEL=11_0` 时 1007 回答 11_0，也满足。开发板实测：`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` 下 D3D9On12 建出设备 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）、本模块（`D12-SHR-ON12`） |

## 兼容标志只在运行时一侧

映射层建共享资源一律经 `ID3D12CompatibilityDevice::CreateSharedResource` `[参考: ext-src\D3D12TranslationLayer\src\Resource.cpp:494-551]`。这个接口把三项东西一次交给运行时：

- D3D12 的堆描述与资源描述。
- D3D11 的 `D3D11_RESOURCE_FLAGS`：`BindFlags`、`MiscFlags`、`CPUAccessFlags` 与 `StructureByteStride`。
- 兼容标志：共享的是 NT 句柄还是旧式句柄、是否键控互斥、是否 9On12。

运行时把这些标志消化在自己一侧，再经普通的 D3D12 接口建资源。驱动在 DDI 上收到的仍是 `pfnCreateHeapAndResource` 的堆描述与资源描述：堆的 `Flags` 与资源的 `Flags` 是原值，绑定位、杂项位与兼容标志都不在 DDI 上 `[SDK: um/d3d12umddi.h 的 D3D12DDIARG_CREATEHEAP_0001 与 D3D12DDIARG_CREATERESOURCE]`。

| 信息 | 映射层交给运行时的形式 | 驱动在 DDI 上收到的形式 |
|---|---|---|
| NT 句柄与旧式句柄 | 兼容标志 | 无 |
| 键控互斥 | 兼容标志与 `MiscFlags` | 无；DDI 上没有键控互斥这一项 |
| 9On12 | 兼容标志 | 无 |
| 绑定位 | `D3D11_RESOURCE_FLAGS.BindFlags` | 无；由堆标志与资源标志换算 |
| 杂项位 | `D3D11_RESOURCE_FLAGS.MiscFlags` | 无；共享资源固定写 `D3D10_DDI_RESOURCE_MISC_SHARED` |
| 同时访问 | 堆标志加 `ALLOW_SIMULTANEOUS_ACCESS` | 资源标志的 `SIMULTANEOUS_ACCESS`（0x8）；带深度、是缓冲或多采样时不加 |

因此描述块的 `compat_flags` 恒为 0，打开方按"不为 0 即拒绝"核对。映射层要读回这些标志时调运行时的 `ReflectSharedProperties` `[参考: ext-src\D3D12TranslationLayer\src\SharedResourceHelpers.cpp:221-237]`，这一路在运行时一侧，驱动不参与。描述块记堆与资源描述的原值，D3D11 一侧要的绑定位与杂项位都能由它们得出；第 3 版另加一栏由这两组原值算出的 D3D10 DDI 绑定位（见下面"补写的六位：承载位置与兼容性"）。这一栏不是映射层专用的字段，是 D3D11 一侧要的绑定位，两个前端共用同一份换算。

不置位的理由：兼容标志描述的是另一个 API 一侧的用法，不是资源的形状。驱动按堆与资源描述建出的分配与标志无关；把兼容标志写进两个用户态前端共用的描述块，会让 D3D 用户态驱动与内核侧多一份只对映射层有意义的判断，而两份判断的版本要对齐。

## 绑定位换算

D3D12 资源在 D3D11 里可用的绑定位不止资源上实际用的那一位：D3D11 运行时按它记下的描述建视图，D3D 用户态驱动建出的资源要容纳这一描述里可能出现的每一位。参考实现在映射层打开 D3D12 资源时用的正是这组"可能的绑定位"，函数是 `ConvertPossibleBindFlags` `[参考: ext-src\D3D12TranslationLayer\src\SharedResourceHelpers.cpp:106-138]`。

| D3D12 一侧的条件 | D3D11 一侧的绑定位 |
|---|---|
| 资源是缓冲 | `CONSTANT_BUFFER`（0x4）、`INDEX_BUFFER`（0x2）、`VERTEX_BUFFER`（0x1）、`STREAM_OUTPUT`（0x10）；四位一起写进描述块第 3 版的绑定位栏（见"补写的六位：承载位置与兼容性"） |
| 二维纹理，堆带 `SHARED` 与 `ALLOW_DISPLAY`，驱动支持可显示的共享纹理 | 另加 `DECODER`（0x200）、`VIDEO_ENCODER`（0x400）；两位一起写进同一栏，两平面格式（NV12、P010）另要求色度起点与创建方一致（见"补写的六位：承载位置与兼容性"） |
| 资源标志带 `ALLOW_DEPTH_STENCIL` | `DEPTH_STENCIL`（0x40） |
| 资源标志带 `ALLOW_RENDER_TARGET` | `RENDER_TARGET`（0x20） |
| 资源标志带 `ALLOW_UNORDERED_ACCESS` | `UNORDERED_ACCESS`（0x100） |
| 资源标志不带 `DENY_SHADER_RESOURCE`（DDI 的资源标志带 `SHADER_RESOURCE` 0x10） | `SHADER_RESOURCE`（0x8） |
| 交换链缓冲 | 现有的换算另加 `PRESENT`（0x80） |

- 参考实现还有一条：堆不带 `ALLOW_DISPLAY` 时按格式的 `DECODER_OUTPUT` 与 `VIDEO_ENCODER` 能力加解码、编码绑定位 `[参考: ext-src\D3D12TranslationLayer\src\SharedResourceHelpers.cpp:124-128]`。本设计只取"可显示"这一条（堆带 `PRIMARY`）：堆不带 `ALLOW_DISPLAY` 时不按格式能力补这两位，视频格式的共享资源另由视频格式资源的建法处理（[D3D 用户态驱动的共享资源](../../../d3d-umd/resources/shared-resources/design.md)的"视频格式资源"）。
- 带深度、是缓冲或多采样时不加 `SIMULTANEOUS_ACCESS` `[参考: ext-src\D3D12TranslationLayer\src\Resource.cpp:494-531]`。规范要求 D3D11 驱动把所有共享资源按同时访问处理 `[参考: ext-src\DirectX-Specs\d3d\ResourceHeaps.md:1856]`，因此打开方不把这一位当作可打开形状的条件。

### 补写的六位：承载位置与兼容性

D3D11 一侧可能的绑定位共十一位。写的一侧写下属于资源形状的那些位，打开的一侧两路都收整张表（`D3D12_SHARED_BIND_POSSIBLE`）。缓冲的四位与可显示二维纹理的 `DECODER`、`VIDEO_ENCODER` 现在都有通道：

| 位 | 写侧的判定 | 承载位置 | 打开侧的行为 |
|---|---|---|---|
| 缓冲四位（0x1、0x2、0x4、0x10） | 资源是缓冲（`D3D12DDI_RT_BUFFER`） | 描述块第 3 版的 `bind_flags` 低 32 位 | 原样进 D3D10 DDI 的绑定位；描述块一路按字节数展开成 `PIPE_BUFFER`（`R8_UINT`、stride 0），不换出资源标志 |
| `DECODER`（0x200）、`VIDEO_ENCODER`（0x400） | 二维纹理且堆带 `PRIMARY`（DDI 上没有 `ALLOW_DISPLAY`，可显示即交换链那一档） | 同一栏 | 原样进绑定位；`DECODER` 在位时两平面格式的色度起点按对齐高度 64 算（与 `RkgSurfYuvLayout` 同一份公式） |

承载位置的选择（三种候选，取第二条）：

- 已有字段的空位：头部 `bind_flags` 是 32 位的 D3D10 DDI 位图，十一位都放得下，二维纹理一路确能写 `DECODER`、`VIDEO_ENCODER`。但缓冲一路没有头部（56 字节全 0、由描述块承担），承载不了那四位；而且头部这一段是内核契约（`RKG_SURF_PRIV`，`RkgSurfValidate` 核）与两个前端共用的。
- 版本号加一的扩展（取这一条）：描述块原来偏移 136 的 64 位 `reserved` 改名 `bind_flags`，结构体大小（152）与 `PAN_WDDM_SHARED_PRIV_BYTES`（208）不变，两个前端共用。版本常数加一：`PAN_WDDM_SHARED_DESC_VERSION` 是 3，`PAN_WDDM_SHARED_DESC_VERSION_PREVIOUS` 是 2。第 3 版这一栏记写侧算出的 D3D10 DDI 绑定位（低 32 位；高 32 位恒 0，非 0 即拒；表外的位即拒）；第 2 版的块这一栏恒 0，非 0 即拒；版本 1 与 4 以上照旧按"不是 3 或 2"拒。
- 分配级私有数据：`RKG_ALLOC_PRIV2` 由内核在建分配时写，用户态只读。

写侧的换算：`src/panfrost/d3d12/d3d12_shared_rules.h` 的 `d3d12_shared_bind_flags_possible()` 由堆标志、资源描述与创建方交回的布局事实算出这个形状对应的那些位，`src/panfrost/d3d12/d3d12_shared.c` 把它写进 `desc->bind_flags`；头部计划（`d3d12_shared_head_plan`）调同一个函数，因此头部与描述块写出去的是同一组位。PanVK 导出的写者（`src/panfrost/vulkan/panvk_ext_mem_win32.h`）填同一栏。交换链缓冲（二维、堆带 `PRIMARY`）的头部因此从开发板实测的 0xa8 变成 0x6a8（另加 `DECODER`、`VIDEO_ENCODER`）；内核的 `RkgSurfValidate` 不核这一栏，只把 `DECODER` 用在两平面格式的对齐高度与紧凑区上。

两平面格式先核布局：`DECODER` 参与 `RkgSurfYuvLayout` 的对齐高度（64）与 P010 的紧凑区。写这两位之前先按创建方的行距算一遍色度起点与总长，与创建方交回的布局事实不一致时不写这两位——打开方按 `DECODER` 算出的色度起点与分配对不上时，整份分配照常打开，只是不带解码与编码绑定。

打开方按描述块建视图：`src/gallium/frontends/d3d10umd/common/SharedDesc.h` 的描述块一路按 `bind_flags` 建视图（十一位都进 D3D10 DDI 的绑定位），缓冲另走 `plan.buffer`/`plan.buffer_byte_size`，同目录 `Resource.cpp` 的 `OpenResourceWithSharedDesc` 按字节数建 `PIPE_BUFFER`（`R8_UINT`、stride 0、无图像布局），缓冲的共享打开路径由此打通。D3D9 一侧显式拒缓冲："is not a 2D texture, D3D9 shares no buffers"。

四种打开情形的行为：

| 资源级私有数据 | 打开的一方 | 行为 |
|---|---|---|
| 第 2 版描述块（没有绑定位栏） | 现在的驱动 | 照常打开；绑定位由 `resource_flags` 的 `SHADER_RESOURCE`、`RENDER_TARGET`、`UNORDERED_ACCESS` 三位换出，另恒加 `SIMULTANEOUS_ACCESS` |
| 第 3 版描述块（写侧补写之后） | 现在的驱动 | 按 `bind_flags` 逐位建视图：缓冲四位与 `DECODER`、`VIDEO_ENCODER` 都到位 |
| 第 3 版描述块 | 只看五位的旧驱动（收整张表之前的包） | 绑定位栏非 0 判成"不是 0"，整份分配打不开。这一段保持文档结论：先发的包只认第 2 版的块，后发的包认两版 |
| 不带这六位的旧头部（本驱动现在写的） | 现在与以后的驱动 | 照常打开；头部一路的绑定位仍由五位换出，这六位按缺省 |
| 带这六位的新头部（原生 D3D11 与映射层建的表面） | 现在与以后的驱动 | 照常打开；这六位不进资源标志，`DECODER` 改两平面格式的色度起点 |

三句兼容性结论：旧头部与第 2 版描述块配新驱动，照常打开，绑定位按资源标志换出三位；新头部配新驱动，头部一路照常打开、六位按缺省，描述块第 3 版的块按 `bind_flags` 逐位建视图；新描述块配只看五位的旧驱动，按现有拒绝口径判"绑定位不是 0"、整份分配打不开，这一条是要保持的结论，写侧补写与打开侧收整张表在新包里一起发。

逐项期望值（写侧换算的结果，同为单测的输入与期望）：

| 资源（DDI 字段） | 期望的 D3D10 DDI 绑定位 |
|---|---|
| 二维纹理（堆不带 `PRIMARY`），`Flags = RENDER_TARGET(0x1) \| SHADER_RESOURCE(0x10)` | `RENDER_TARGET(0x20) \| SHADER_RESOURCE(0x8)` = 0x28 |
| 二维纹理（堆不带 `PRIMARY`），`Flags = RENDER_TARGET \| SHADER_RESOURCE \| SIMULTANEOUS_ACCESS(0x8)` | 0x28；同时访问不改变绑定位 |
| 二维纹理（堆不带 `PRIMARY`），`Flags = UNORDERED_ACCESS(0x80) \| SHADER_RESOURCE` | `UNORDERED_ACCESS(0x100) \| SHADER_RESOURCE(0x8)` = 0x108 |
| 二维纹理（堆不带 `PRIMARY`），`Flags = RENDER_TARGET`（不带 `SHADER_RESOURCE`，即 API 一侧带 `DENY_SHADER_RESOURCE`） | 0x20 |
| 二维纹理（堆不带 `PRIMARY`），`Flags = 0`（只供拷贝） | 0；DDI 不带 0x10，参考实现同样不加 `SHADER_RESOURCE` |
| 二维纹理（堆不带 `PRIMARY`），`Flags = SHADER_RESOURCE \| ALLOW_DEPTH_STENCIL(0x2)` | `SHADER_RESOURCE(0x8) \| DEPTH_STENCIL(0x40)` = 0x48；打开方按"深度模板不能与 D3D11 共享"拒，不会当成颜色表面打开 |
| 交换链缓冲（堆带 `PRIMARY` 0x10），`Flags = RENDER_TARGET \| SHADER_RESOURCE` | 0x28 再加 `PRESENT(0x80)` 与 `DECODER(0x200)`、`VIDEO_ENCODER(0x400)` = 0x6A8；开发板改前实测的是不含后两位的 0xa8，上板切片按 0x6a8 复核 |
| 缓冲 | 资源标志换出的位再加 `VERTEX_BUFFER \| INDEX_BUFFER \| CONSTANT_BUFFER \| STREAM_OUTPUT` = 0x17：`Flags = SHADER_RESOURCE \| UNORDERED_ACCESS`(0x90) 的缓冲是 0x108 \| 0x17 = 0x11F，只进描述块（缓冲没有头部） |

## 当前实现状态

- 兼容标志不置位已实现：描述块的 `compat_flags` 恒 0，打开方核对非 0 即拒绝。
- 绑定位的写侧已补全：十一位里属于资源形状的那些位都写出去。头部换算给二维纹理（`SHADER_RESOURCE` 0x10 到 0x8、`RENDER_TARGET` 0x1 到 0x20、`UNORDERED_ACCESS` 0x80 到 0x100、`ALLOW_DEPTH_STENCIL` 0x2 到 `DEPTH_STENCIL` 0x40、交换链的 `PRESENT` 0x80，以及可显示二维纹理的 `DECODER` 0x200 与 `VIDEO_ENCODER` 0x400）；描述块第 3 版的 `bind_flags` 给缓冲的四位与同一组位。带深度的资源写出 `DEPTH_STENCIL` 之后，打开方按"深度模板不能与 D3D11 共享"拒，不再把深度表面当颜色表面打开。
- 打开方两路都接受 D3D11 一侧可能的整张表（`D3D12_SHARED_BIND_POSSIBLE`）：头部一路（只把表外的位，例如 `VIDEO_CAPTURE` 0x800，当未知位）与描述块一路（第 3 版按 `bind_flags` 逐位建视图，第 2 版按资源标志换出三位）。
- 缓冲的共享打开路径已打通：描述块一路把缓冲展开成按字节数的 `PIPE_BUFFER`（`R8_UINT`、stride 0），原生 D3D11 打开后能建 SRV 与 UAV（缓冲只走旧式共享句柄：D3D11 的 NT 句柄共享不支持缓冲）；D3D9 一侧显式拒缓冲。主机单测 `d3d10umd_shared_desc` 与 `d3d10umd_d3d9_shared_desc` 两套按位往返（写侧的位到打开侧的还原一一对应），`d3d12_shared_rules_test.c` 的 `case_bind_flags_channel` 收写侧形状与逐位回读。
- 映射层建的带 `SIMULTANEOUS_ACCESS` 的纹理在本驱动上打开后是否按共享资源处理仍未上板验证：资源标志的两路来源已定并进了单测——头部一路恒加 0x8，描述块一路按创建方记下的资源标志（映射层按"不带深度、不是缓冲、不是多采样"加这一位）。要看的日志行与字段见 [testing.md](testing.md)。
- 交换链缓冲与 dwm 打开的资源的头部前 56 字节是内核、D3D 用户态驱动与 D3D12 打开方共用的部分。补写 `DECODER`、`VIDEO_ENCODER` 之后这一段里的 `BindFlags` 从 0xa8 变成 0x6a8，其余字段不变；上板切片逐字段复核这一段。内核的 `RkgSurfValidate` 不核 `BindFlags`，只把 `DECODER` 用在两平面格式的对齐高度与紧凑区上。
