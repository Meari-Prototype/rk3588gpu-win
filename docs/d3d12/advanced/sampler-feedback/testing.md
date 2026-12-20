# 采样器反馈的测试

本文件写采样器反馈在电脑上的单测与开发板上的检查。行为见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0、0 警告；`d3d12` 套件全部通过；下表列出的程序各自末行 `PASS (0 checks failed)` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告 |

单测只用假后端与假运行时，不建 Vulkan 对象，也不连开发板。

## 单测的用例

| 程序 | 覆盖的内容 |
|---|---|
| `d3d12_feedback_rules_test` | 格式与描述（两种格式收下，只带 UAV 位、不带 `SAMPLER_FEEDBACK` 位也收下；普通格式带 `SAMPLER_FEEDBACK` 位、二维以外的类型、多采样、非 `UNKNOWN` 布局、缺 UAV 位、带 RT 或 DS 位各拒绝）；开发板实测的两种描述（`Flags=0x98`）与带 0x800 的同一组（`Flags=0x898`）收下，`Flags=0x98` 的 MinMip 图仍然通过转码核对，`Flags=0x18` 按缺 UAV 位拒绝，普通格式 28 带 `Flags=0x898` 按 `Format` 拒绝；mip 区域（宽高小于 4、不是 2 的幂、大于一半、深度大于 1 各拒绝；边界 4 与一半收下）；填充尺寸（十一种配对与区域，包含 16384×16384 与 64×16）；描述相等（逐字段不同各判不等）；子资源（`UINT_MAX`、越界、mip 与层的拆分）；转码（方式、两端类型、格式、mip 数、数组大小、子资源组合与矩形的拒绝，配对 100×100、区域 8×8、7 级、2 层的图与 13×13、7 级、2 层的 `R8_UINT` 纹理之间逐级覆盖 13、6、3、1、1、1、1 并收下，MipRegionUsed 单个子资源两端索引不同时收下（反馈图子资源 1 与转码纹理子资源 9 覆盖 3；子资源 2 与 7 覆盖 4），源矩形只按源一端那一级限制（解码 1 与 9 右边 7 收下、8 拒绝；解码 7 与 9 取 `{10,0,13,3}`、编码 7 到 2 取 `{9,0,13,4}` 收下，编码右边 14 拒绝），以及 MinMip 单层缓冲与 `R8_TYPELESS` 解码目的的接受） |
| `d3d12_texture_rules_test` | 描述校验入口把两种格式与带 `SAMPLER_FEEDBACK` 位的描述交给反馈规则；两种格式只带 UAV 位、开发板实测的 `Flags=0x98` 与 `Flags=0x898` 都收下，`Flags=0x9C`（多一位跨适配器）按跨适配器一条拒绝，普通格式 28 带 `Flags=0x898` 按 `Format` 拒绝；缓冲带这一位时在 `Flags` 一项拒绝 |
| `d3d12_texture_test` | 反馈图的建图像参数：`R32G32_UINT`、填充宽高、1 级 mip、层数取数组大小、用途含存储与采样、无 AFBC、无可转换格式；两种格式的分配信息与资源信息；开发板实测的 `Flags=0x98`：分配信息不是 `UINT64_MAX` 且与 `Flags=0x898` 逐字节相同，提交与放置都按反馈图建，共享描述一步没有格式 0 的图像查询；普通格式 28 带 0x800 的分配信息是 `UINT64_MAX`、建资源回 `E_INVALIDARG`；缓冲带 0x800 的分配信息是 `UINT64_MAX` |
| `d3d12_texture_view_test` | 反馈 UAV：配对资源为空写空描述符、反馈句柄为空、没有建出、格式不是反馈图各写原因与空描述符；视图键固定 `R32G32_UINT`、0 级、一级、层数取数组大小；描述符内容与普通 UAV 的空描述符逐字节比较 |
| `d3d12_cmd_clear_test` | 反馈 UAV 的清除：整张清零、范围是 0 级与全部层、清除值与矩形被忽略且只写一次说明；`pfnDiscardResource` 对反馈图同样整张清零并先结束开着的通道 |
| `d3d12_cmd_copy_test` | `CopyResource` 两端都是反馈图且描述相同时按填充尺寸拷贝；一侧不是反馈图、两端描述不同、`CopyTextureRegion` 任一侧是反馈图各写原因跳过 |
| `d3d12_resolve_rules_test` | 方式 4、5 的转码核对；派发次数：MinMip 每层一趟、MipRegionUsed 每层每级一趟；`UINT_MAX` 的展开；每一趟的宽高取解码尺寸与另一端同级尺寸的较小者（13×13 的纹理第 1 级为 6×6，整个资源共 14 趟，宽高取第 0 级的 13×13），解码时目的偏移超出这一宽高按 `DstX` 拒绝；两端子资源不同时计划另记另一端的级与层（解码 1 与 9：反馈图第 1 级第 0 层、另一端第 2 级第 1 层、3×3；编码 7 到 2：另一端第 0 级第 1 层、反馈图第 2 级、4×4，`DstX=1` 拒绝）；解码到纹理时目的界限是纹理那一级（2 到 7：`DstX=5` 收下、`DstX=10` 拒绝）；带矩形时宽高取矩形（编码 7 到 2 与解码 7 到 9 各收下，`DstX=1` 各拒绝） |
| `d3d12_cmd_resolve_test` | 逐趟派发六份着色器、推常量与级间屏障；MipRegionUsed 两端子资源不同（反馈图 1、转码纹理 11）时一趟 4×4 个工作组，反馈图视图取第 0 层，`R8_UINT` 视图取第 2 级第 1 层；反馈图在 `RESOLVE_DEST` 与 `RESOLVE_SOURCE` 的计算阶段与访问 |
| `d3d12_internal_shader_test` | 六份着色器的码流、推常量成员偏移、派发助手的绑定与推常量取值 |
| `d3d12_caps_test` | 1070 与 1006 的 `SamplerFeedbackTier`：`shaderInt64` 为假、最高着色器模型低于 6.5 时回答 0 并写原因；两项满足、可编程采样位置层级为 0 时回答 0 并写出可编程采样位置的原因；1006 按 `DataSize` 决定写不写这一字段 |
| `d3d12_dxil_bindings_test` | 反馈纹理与同寄存器 UAV 纹理采用同一条绑定；根 UAV、根 SRV 与没有表覆盖的拒绝 |
| `d3d12_shader_compile_test` | 两份反馈写入语料（`ps_6_5` 与 `cs_6_5`）的编译结果：NIR 里是 `R64_UINT` 图像与 64 位原子，Mali 反汇编是 `LEA_TEX` 加 `ATOM_RETURN.i64` |

## 真实输入

- 能力回答的输入取开发板实测：1006 的 `DataSize=124`（`_0089`），`shaderInt64` 为真，最高着色器模型 6.8；1070 的 `DataSize=4`。另按头文件把 `DataSize` 取 3、8 与 1006 的 32、100 各输入一次。
- 资源描述取探针上的两种图：MinMip 的配对 256×256、区域 8×8、9 级、数组 1；MipRegionUsed 的配对 100×100、区域 8×8、7 级、数组 2。另取区域 2×4（期望拒绝）与配对 256×256、区域 16×8。
- 资源标志取开发板实测：系统自带的运行时对上述两种图交下 `Flags=0x98`（`SIMULTANEOUS_ACCESS`、`SHADER_RESOURCE`、`UNORDERED_ACCESS`），不带 `SAMPLER_FEEDBACK`（0x800）。另保留带 0x800 的 `Flags=0x898` 一组。
- 枚举按未定、未指定取值输入：`SamplerFeedbackMipRegion` 全 0；`D3D12DDI_RESOLVE_MODE` 取 4、5 以外的 6 与 `0xFFFFFFFF`。

## 开发板上的检查

探针的 `-sfb` 组有十项子测试，只用离屏资源。子测试与期望值见[探针：图形](../../testing/probe-graphics/README.md)的"`-sfb` 的步骤"。

`d3d12probe -sfb` 在运行子测试之前查两项层级，各打一行 `test=sfb_caps`：`feature=OPTIONS7 field=SamplerFeedbackTier` 与 `feature=OPTIONS2 field=ProgrammableSamplePositionsTier`（查询失败时写出 `hr`，取值按 0 处理）。判定次序：

1. `SamplerFeedbackTier` 为 0 时，十项都打 `SKIP reason=SamplerFeedbackTier=0`，不建反馈图。
2. 不为 0 而可编程采样位置层级低于 1 时，除 `sfb_create` 外的九项都打 `SKIP reason=ProgrammableSamplePositionsTier=<值>`；`sfb_create` 只建图，仍然判定。原因：这九项都用 `ResolveSubresourceRegion` 的编码或解码方式读写反馈图，反馈图只能经由该接口转码[参考: ext-src\DirectX-Specs\d3d\SamplerFeedback.md:500-503]；规范规定可编程采样位置层级低于 1 的设备上调用该接口会被移除设备[参考: ext-src\DirectX-Specs\d3d\ProgrammableSamplePositions.md:595-596]。

两条判定只看设备的回答，与驱动的实现和是否给 `-warp` 无关；`SKIP` 不计入 `pass` 与 `fail`。

本驱动在可编程采样位置层级为 0 时把 `SamplerFeedbackTier` 回答为 0。开发板上的判据：

1. `SamplerFeedbackTier` 与 `ProgrammableSamplePositionsTier` 两行都是 `value=0`。
2. 十项都是 `SKIP reason=SamplerFeedbackTier=0`，末行 `fail=0`。
3. 输出里没有 `close_hr=0x80004005` 与 `device removed by` 行。
4. 内核日志里 `E` 为 0、页错误为 0、超时恢复为 0。

电脑上 WARP 报 `SamplerFeedbackTier=100`、`ProgrammableSamplePositionsTier=2`，两种按层级的 `SKIP` 都不出现，末行 `RESULT pass=5 fail=0 exit=0`。

MipRegionUsed 的转码纹理按以下规则补足，`sfb_clear_decode` 的第三轮与 `sfb_mipused_roundtrip` 用到：

- 转码纹理要有配对纹理的 mip 数。解码尺寸（配对 64×64 / 区域 4×4 = 16×16）的完整 mip 链只有 5 级，而反馈图有 7 级；D3D12 的纹理 mip 数不得超过完整 mip 链，本驱动按这条通则拒绝 16×16、7 级的纹理。规范允许补足："There may be a requirement of padding the transcode resource in order to have the necessary number of mips."[参考: ext-src\DirectX-Specs\d3d\SamplerFeedback.md:515-531]
- 转码纹理（编码来源与解码目标）的宽、高各取 0 级解码尺寸与 `1 << (mip 数 - 1)` 两者中的大者，探针上是 64×64、7 级。
- 第 L 级只有左上角的有效区域参与转码：宽 `ceil(max(1, 配对宽 >> L) / 区域宽)`，高同理，逐级 16×16、8×8、4×4、2×2、1×1、1×1、1×1。这与 `d3d12_feedback_rules.h` 的 `d3d12_feedback_decoded_extent` 和 `d3d12_cmd_resolve.c` 给编码、解码着色器的派发范围相同。
- 编码来源在有效区域外填 0；解码结果只比有效区域，有效区域外不判定。MinMip 的转码纹理是 1 级，不补足。
- `sfb_mipused_roundtrip` 运行时（两项层级都不触发跳过）的判据：每一级 `diff=0`，UMD 日志没有 `MipLevels=7 (exceeds the full mip chain)`。
- WARP 实测与此不同：补足后的转码纹理只写左上角的解码尺寸，但区域内的解码值成块重复（0 级 4×4 一块、1 级 2×2 一块），本项在 `-warp` 上打 `SKIP` 并写 `reason=warp_padded_transcode`；本驱动与 vkd3d-proton 按反馈图的解码尺寸逐纹素转码。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 电脑上 `d3d12_feedback_rules_test`、`d3d12_resolve_rules_test`、`d3d12_internal_shader_test` 等单测通过；探针在 WARP 上 `RESULT pass=6 fail=0 exit=0`，四条 SKIP 的原因是 WARP 的编码与运行时行为；开发板尚未上板 |
| 2026-11-29 | 30.0.1129.20 | 开发板两个架构 `-sfb` 全部失败：`RESULT pass=0 fail=20 exit=1`，第一项 `test=sfb_create ... kind=min_mip ... format=189 hr=0x8007000e created=0`。D3D 用户态驱动的日志：`pfnCheckResourceAllocationInfo: texture desc rejected: ResourceType=3, Flags=152 (a sampler feedback map needs the SAMPLER_FEEDBACK resource flag), ResourceDataSize is written as UINT64_MAX`。运行时交下 `Flags=0x98`，不带 0x800；驱动当时要求这一位，分配信息写 `UINT64_MAX`，运行时照这个大小建堆，建资源入口按溢出回 `E_OUTOFMEMORY`。`sfb_discard` 的 `placed_map ... 0x80070057` 同因：放置前运行时取分配信息得 `UINT64_MAX`，自己回 `E_INVALIDARG`，没有调建资源入口。此后驱动按格式识别反馈图（见 design.md 的"概述"），`d3d12_feedback_rules_test`、`d3d12_texture_rules_test`、`d3d12_texture_test` 加入开发板实测的 `Flags=0x98` 用例并通过；开发板复测未上板 |
| 2026-11-29 | 30.0.1129.255 | 开发板两个架构 `-sfb` `RESULT pass=2 fail=18 exit=1`：四项 `sfb_create` 建图成功（`hr=0x00000000 created=1`），其后各项 `Close` 回 `0x80004005`。原因：可编程采样位置层级为 0，运行时把转码入口换成移除命令列表的桩。此后驱动在该层级为 0 时把 `SamplerFeedbackTier` 回答为 0 |
| 2026-11-29 | 30.0.1129.546 | 开发板两个架构满足"开发板上的检查"的四条判据：两行 `sfb_caps` 都是 `value=0`，十项都是 `SKIP reason=SamplerFeedbackTier=0`，`RESULT pass=0 fail=0 exit=0`；没有 `close_hr=0x80004005` 与 `device removed by` 行；内核日志 `E` 为 0。驱动日志每个进程一行 1006 的原因行；运行时由 1006 得到 `OPTIONS7`，不查询 1070。驱动如实报层级 0 时，运行时不会走到建反馈图、反馈 UAV、清除、拷贝与转码的路径，这些路径在开发板上不可达，由"单测的用例"一节的单测覆盖 |
