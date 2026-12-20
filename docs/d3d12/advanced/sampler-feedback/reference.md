# 采样器反馈的参考

上级：[采样器反馈](README.md)。编码、四种操作与降低的取舍见 [design.md](design.md)。

## DDI 入口

| 入口 | 用途 |
|---|---|
| `pfnCreateHeapAndResource` | 建两种反馈图。描述按反馈规则核对，图像按私有编码建 |
| `pfnCreateSamplerFeedbackUnorderedAccessView` | 把反馈图的存储视图写进 CBV/SRV/UAV 堆的一格 |
| `pfnResolveSubresourceRegion` | 方式 4（编码）与 5（解码）的转码 |
| `pfnClearUnorderedAccessViewUint` | 反馈 UAV 的清除（整张清零） |
| `pfnResourceCopy` | 反馈图到反馈图的整张拷贝 |
| `pfnDiscardResource` | 反馈图的丢弃（整张清零） |
| `pfnCheckFormatSupport` | 两种不透明格式的格式能力（当前回答 0） |

## 资源描述与接受的取值

| 字段 | 取值 |
|---|---|
| `Format` | 189（`SAMPLER_FEEDBACK_MIN_MIP_OPAQUE`）、190（`SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE`） |
| `ResourceType` | `D3D12DDI_RT_TEXTURE2D` |
| `SampleDesc` | `Count` 1、`Quality` 0 |
| `Layout` | `D3D12DDI_TL_UNDEFINED` |
| `Flags` | 必须带 `ALLOW_UNORDERED_ACCESS`（0x80）；`SAMPLER_FEEDBACK`（0x800）可有可无，开发板的运行时不给；运行时另给 `SIMULTANEOUS_ACCESS`（0x8）、`SHADER_RESOURCE`（0x10），收下（开发板实测 `Flags=0x98`）；不得带 `ALLOW_RENDER_TARGET`、`ALLOW_DEPTH_STENCIL` |
| `SamplerFeedbackMipRegion` | 宽高是 2 的幂、不小于 4、不大于配对纹理 0 级的一半；深度 0 或 1 |
| `MipLevels`、`DepthOrArraySize` | 取自配对纹理；数组大小是层数 |

- 普通格式误带 `SAMPLER_FEEDBACK` 位时在 `Format` 一项拒绝，不落到普通纹理路径。
- 缓冲带 `SAMPLER_FEEDBACK` 位时在缓冲的 `Flags` 一项拒绝：反馈图是本驱动按纹理建的私有编码图，缓冲没有这一支。
- `pfnCheckResourceAllocationInfo`、`pfnCreateHeapAndResource`（提交与放置）都按格式识别反馈图，大小取私有图像的大小按 64 KiB 取整；带不带 0x800 的同一描述回答相同。
- 共享描述不收反馈图：建堆与资源入口算共享描述时跳过普通纹理的图像查询，描述块不带资源，资源仍然正常建立。

## 反馈 UAV

| 条件 | 结果 |
|---|---|
| 目的描述符不在 CBV/SRV/UAV 堆里 | 写原因，不写记录 |
| 配对资源为空 | 写空 UAV 描述符，不写原因（规范允许应用只建反馈图的 UAV） |
| 反馈资源句柄为空、没有建出、不是反馈图 | 写原因，写空 UAV 描述符 |
| 视图建立或视图参数换算失败 | 写空 UAV 描述符 |

视图键固定：格式 `R32G32_UINT`、0 级 mip、一级、层从 0 起、层数取反馈图的数组大小。单层出二维视图，多层出二维数组视图。空 UAV 描述符与普通纹理 UAV 的空描述符逐字节相同。

## 转码的取值

| 项 | 取值 |
|---|---|
| 方式 | 4（`ENCODE_SAMPLER_FEEDBACK`）、5（`DECODE_SAMPLER_FEEDBACK`） |
| 另一端的纹理 | 二维、`R8_UINT`；解码目的也可以 `R8_TYPELESS`；带 `ALLOW_UNORDERED_ACCESS` |
| 另一端的纹理 mip 数 | MinMip 1 级；MipRegionUsed 与配对纹理相同 |
| 另一端的缓冲 | 只有 MinMip 且数组大小为 1；格式 `UNKNOWN`；字节数不小于解码纹素数 |
| 数组大小 | 纹理一端与反馈图相同；缓冲一端只收单层 |
| 子资源 | 两端都是单个，或两端都是 `UINT_MAX`；`UINT_MAX` 不能配矩形 |
| 矩形 | 解码坐标系，坐标非负、右大于左、下大于上，不超过解码宽高 |

## 能力回答

| 查询 | 回答 |
|---|---|
| 1070 `D3D12DDICAPS_TYPE_SAMPLER_FEEDBACK_0073` | `D3D12DDI_SAMPLER_FEEDBACK_TIER`（4 字节），90 或 0；本适配器 0 |
| 1006 `SamplerFeedbackTier` | 从 `D3D12DDI_D3D12_OPTIONS_DATA_0073`（100 字节）起有这一字段，写 90 或 0；本适配器 0 |
| 1006 更早的版本 | 没有这一字段，不写 |

回答 0 时按判定次序第一条不满足的一项写一行原因：`shaderInt64` 未报；报出的最高着色器模型低于 6.5；可编程采样位置层级低于 1（`pfnGetCaps: Type=<1006 或 1070> SamplerFeedbackTier=0 (NOT_SUPPORTED): the adapter reports ProgrammableSamplePositionsTier=0, the D3D12 runtime removes the command list on ResolveSubresourceRegion without calling the driver, and ResolveSubresourceRegion is the only way to encode or decode a feedback map`）。每个类型号同一原因只写一次。

## 日志行

每个拒绝写出对象、字段与取值；同一调用点的同一原因只写第一次，之后只计数（`D3D12_LOG_ONCE` 的口径见[日志](../../loading/logging/README.md)）。

| 触发 | 日志行的关键内容 |
|---|---|
| 描述被拒 | `pfnCreateHeapAndResource: texture desc rejected: ResourceType=…, <字段>=<值> (<原因>), return 0x80070057` |
| 格式能力 | 189、190 回 0，不写原因（格式能力表没有这一项，见 design.md 的"格式能力的缺口"） |
| 共享描述跳过反馈图 | 详细档写 `shared desc: resource desc …: sampler feedback map (format …, …x…, mips …, array size …) is not shared by layout; the normal image query is skipped and the shared description carries no resource`；每个进程只写第一次，之后只计数，汇总行列出次数 |
| 反馈 UAV 的空配对资源 | 详细档写 `null feedback UAV descriptor written` |
| 反馈 UAV 的空句柄 | `feedback resource handle is NULL, the descriptor is written null` |
| 反馈 UAV 的资源没有建出 | `feedback resource … is not a created resource, the descriptor is written null` |
| 反馈 UAV 的格式不是反馈图 | `format … is not a sampler feedback texture, the descriptor is written null` |
| 清除 | `resource … is a sampler feedback map (… mip(s), … layer(s)), the clear value (…) and … rect(s) are ignored, the whole map is cleared to zero` |
| 拷贝的一侧不是反馈图 | `only one of the two is a sampler feedback map, a feedback map can only be copied to another feedback map, the copy is skipped` |
| 拷贝的两端描述不同 | `have different descriptions, the copy is skipped` |
| `CopyTextureRegion` 任一侧是反馈图 | `a feedback map can only be copied with CopyResource, the copy is skipped` |
| 丢弃 | `… FirstSubresource=… NumSubresources=… NumRects=… are ignored, the whole map is cleared to zero` |
| 转码被拒 | `pfnResolveSubresourceRegion: command list …: sampler feedback transcode: <字段>=<值> <原因>: source … destination … the resolve is skipped` |
| 后端缺失或失败 | 各一条，写出入口、对象、后端项与 HRESULT，列表进入出错态 |

## 开关

本模块没有开关，也不读环境变量。层级按设备能力回答。
