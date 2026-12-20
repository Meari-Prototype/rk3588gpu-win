# 紧密放置对齐的规则

紧密放置对齐（tight alignment）指放置资源按实际大小对齐，不再按缺省的 64 KiB 粒度。应用在资源描述里带 `D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT`；运行时只在驱动报告紧密对齐能力之后才把描述交给驱动，并把这一位换成 DDI 的 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`（0x8000）[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:178-214]。

本文件写驱动回答分配信息、放置大小与纹理对齐时采用的规则。规则是一组纯函数，在 mesa 的 `src/panfrost/d3d12/d3d12_resource_rules.h` 与 `d3d12_layout_rules.h`，不分配内存、不写日志。缓冲的分配信息与放置偏移的其余规则见[内存与缓冲资源](../../memory/buffers/design.md)，纹理的对齐与其余分支见[布局与修饰符](../layouts/design.md)的"对齐与分配信息"。

## 现状

四处接入：

- 缓冲的分配信息把运行时给的 `AlignmentRestriction` 交给规则；缓冲的建立入口按
  规则取分配大小与放置偏移，不收紧时仍是 64 KiB。
- 纹理描述校验收下 `0x8000`；分配信息与放置对齐按"限制不大于 4096"（多重采样为
  "不大于 65536"）的收紧分支回答。
- 已建资源的分配信息入口（`pfnCheckExistingResourceAllocationInfo`）回答建立时的
  同一份分配信息：缓冲按建立时记下的对齐，纹理按建立时记下的放置对齐。
- 能力 1089 回答 `D3D12DDI_TIGHT_ALIGNMENT_TIER_1`。

运行时只在驱动报告 `TIER_1` 之后才交来 `0x8000`；报告之前的行为与不带标志时
逐字节相同。

## 是否收紧

`d3d12_resource_rules_tight` 回答一份描述是否按紧密对齐处理。三个条件同时成立时才收紧：

| 条件 | 说明 |
|---|---|
| `Flags` 含 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`（0x8000） | 运行时只在能力 1089 报告支持之后交来这一位 |
| `Flags` 不含 `D3D12DDI_RESOURCE_FLAG_0003_CROSS_ADAPTER`（0x4） | 跨适配器资源必须按 64 KiB 对齐，多重采样 4 MiB [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:130-136] |
| `Layout` 不是 `D3D12DDI_TL_64KB_TILE_UNDEFINED_SWIZZLE` 与 `D3D12DDI_TL_64KB_TILE_STANDARD_SWIZZLE` | 64 KiB 平铺布局本身按 64 KiB 对齐，收紧没有意义 |

三条中有一条不成立时，分配信息、放置大小与对齐的回答与不带紧密标志时逐字节相同。

## 缓冲

缓冲收紧时，分配信息与放置各有两项回答：

| 项 | 取值 |
|---|---|
| 分配信息的数据大小 | `Width`，不取整 |
| 分配信息的数据对齐 | `max(AlignmentRestriction, 256)` |
| 放置的分配大小 | `align(Width, 256)` |
| 放置偏移的对齐 | 256 字节 |

- 256 字节是规范给出的放置缓冲对齐上限，也是常量缓冲视图要求的
  `D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT`；vkd3d-proton 取同一个值
  [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69]、
  [SDK: um/d3d12.h:719]、
  [参考: ext-src/vkd3d-proton/libs/vkd3d/vkd3d_private.h:75]。
- 规范把放置缓冲的对齐限制定在 8 B～256 B，把提交缓冲定在 4096
  [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69]、
  [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:71-85]。
  分配信息查询分不出提交与放置，因此分配信息取限制与 256 的较大者，回答的对齐
  不小于限制；提交资源建在偏移 0，不经过放置偏移的核对。放置缓冲的位置由应用
  指定，偏移只按 256 核对。
- 限制必须是 2 的幂。运行时按对齐取整合成大小，非 2 的幂的取值得不到可用的堆；
  因此限制不是 2 的幂（含 0）时分配信息回答"无法给出"（`ResourceDataSize` 为
  `UINT64_MAX`），原因由调用方写进日志。
- 已建资源的分配信息入口没有 `AlignmentRestriction` 入参。缓冲对象在建立时记下
  分配信息用的对齐：不收紧 65536，收紧的放置缓冲 256，收紧的提交缓冲 4096（规范
  把提交缓冲的对齐定在 4 KiB）。该入口按记下的值回答，结果与建立时的分配信息相同
  [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:71-85]、
  [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:213-214]。
  提交缓冲的隐含堆按运行时合成的 `align(Width, 4096)` 建，本驱动的堆模块把它取整到
  64 KiB，缓冲按 `align(Width, 256)` 放在偏移 0，堆装得下。

## 纹理

纹理不收紧到 4 KiB 以下。规范只要求带标志时的对齐不比不带标志时差，更紧的对齐
不是要求 [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69]、
[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:216-223]。收紧只放宽判定小资源时的限制取值：

| 采样 | 不收紧时的条件 | 收紧时的条件 | 结果 |
|---|---|---|---|
| 非多重采样 | 限制等于 4096 | 限制不大于 4096 | 不带 RT 与 DS、最细一级 mip 不超过 64 KiB 时 4 KiB，否则 64 KiB |
| 多重采样 | 限制等于 65536 | 限制不大于 65536 | 最细一级 mip 不超过 4 MiB 时 64 KiB，否则 4 MiB |

收紧时，结果再取与限制的较大者。运行时对带标志的放置纹理交来的限制是 8，按"等于
4096"判定会落到 64 KiB，比不带标志时更差；按"不大于"判定后落到 4 KiB。

视频平面格式（NV12、P010）不受此规则：它们一律按 64 KiB 对齐，理由见[布局与修饰符](../layouts/design.md)的"对齐与分配信息"。

已建纹理的分配信息取建立时记下的放置对齐（非多重采样 4 KiB、多重采样 64 KiB）。
运行时对带标志的放置纹理交来的限制是 8，不大于这一档，因此这一回答与建立时的
分配信息相同；限制更大时这一回答仍是放置偏移所用的对齐，不比不带标志时差
[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:216-223]。

## 能力

能力 1089（`D3D12DDICAPS_TYPE_TIGHT_ALIGNMENT_TIER_0111`）回答
`D3D12DDI_TIGHT_ALIGNMENT_TIER_1`。运行时只在这一项报告支持之后才把 API 的
`D3D12_RESOURCE_FLAG_USE_TIGHT_ALIGNMENT` 换成 DDI 的 `0x8000` 交来
[参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:178-214]。
层级 1 的条件是缓冲；纹理的收紧按上文规则回答，不另由能力限制。vkd3d-proton 以
`bufferImageGranularity` 不大于 4096 为条件报同一层级，PanVK 报 64；本驱动的缓冲
不单独绑定内存，没有缓冲与图像相邻的粒度问题
[参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9681-9690]。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 缓冲的对齐上限取 256 字节 | 规范给出的放置缓冲对齐上限是 256；本驱动的缓冲是堆的 VkBuffer 里的一段，偏移不受 Vulkan 的对齐约束；256 同时满足常量缓冲视图的对齐要求 | 取更小的对齐（常量缓冲视图的对齐无法满足） | [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69] |
| 分配信息的对齐取 `max(限制, 256)` | 运行时要求驱动返回不小于限制的对齐；提交缓冲的限制是 4096 | 固定 256（小于 4096 的限制时违反运行时要求） | [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:45-50] |
| 放置偏移的对齐固定 256 | 规范给放置缓冲的对齐限制上限是 256，按它核对不违反限制；256 同时满足常量缓冲视图的放置对齐。提交资源建在偏移 0，不经过这项核对 | 按分配信息的对齐核对（分配信息查询分不出提交与放置，限制可能是提交缓冲的 4096，256 的放置偏移会被拒） | [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:58-69]；[SDK: um/d3d12.h:719] |
| 纹理最小仍为 4 KiB | 规范不要求更紧的纹理对齐，HLK 只核"不比不带标志时差" | 按限制给更小的对齐（没有参考，且 PanVK 的布局按 4 KiB 起） | [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:216-223] |
| 限制不是 2 的幂时回答"无法给出" | 运行时按对齐取整合成大小，非 2 的幂的取值算不出可用的堆 | 把限制向上取整到 2 的幂（运行时看到的大小与它要求的对齐不一致） | [推断] |
| 已建资源的分配信息按建立时记下的对齐回答 | 该入口没有 `AlignmentRestriction`，记下建立时的对齐才能给出与建立时相同的回答 | 在该入口回答"无法给出"（运行时把已有的紧密资源当成不可用） | [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:213-214] |
| 跨适配器与 64 KiB 平铺布局不收紧 | 规范对两者规定了固定的对齐 | 同样收紧（违反规范与运行时的布局要求） | [参考: ext-src/DirectX-Specs/d3d/D3D12TightPlacedResourceAlignment.md:130-136] |
