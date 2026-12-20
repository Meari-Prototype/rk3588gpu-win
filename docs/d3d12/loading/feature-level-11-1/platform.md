# 功能等级的运行时规则

本文件写 D3D12 运行时对功能等级、1082、强制采样数与逻辑运算的核对，以及开发板上实测的回答。判定与设计见 [design.md](design.md)。

本文的运行时行为依据 `D3D12Core.dll` 的反汇编，版本为 10.0.26100.9549（电脑上的 x64 版）与 10.0.26100.9457（开发板上的 ARM64 版）；两者在本文列出的几处一致。

## 1074 的回答与建设备

运行时在建设备之前先查 1074，得到驱动的最高功能等级（`MaximumDriverSupportedFeatureLevel` 与它自己的输入取较低者）。此后运行时的以下判断都用这个等级：

- 1006、1012、1082 等能力的核对按它施加。
- 1004 的部分字段只在等级不低于某一档时采用，例如模板参考值要求 11_1。
- 建管线状态时的取值校验按它比较，例如 `ForcedSampleCount` 为 16 要求 11_1。

因此最终等级在打开适配器时一次定下，1007 与 1074 只读它（[design.md](design.md) 的"最终等级"）。

## 按功能等级的核对函数

运行时有一个核对函数，在设备对象填好之后按驱动报告的等级核对几项能力。任一条不满足时以 `0x887A0020` 终止建设备，运行时不调驱动的任何入口，驱动日志里没有拒绝行。

| 适用等级 | 条件 | 校验串原文 |
|---|---|---|
| 12_0 及以上 | 设备对象记录的平铺资源层级不小于 2 | `FL12+ driver incorrectly did not report support for tiled resources tier 2+.` |
| 12_0 及以上 | 设备对象记录的资源绑定层级不小于 2 | `FL12+ driver incorrectly did not report support for resource binding tier 2+.` |
| 12_0 及以上 | 设备对象记录的类型化 UAV 附加格式能力不为 0 | `FL 12+ driver incorrectly does not report support for typed UAV load additional formats.` |
| 12_1 及以上 | 设备对象记录的保守光栅化层级不小于 1 | `FL12.1+ driver incorrectly did not report support for conservative rast tier 1+.` |
| 12_1 及以上 | 设备对象记录的光栅化有序视图能力不为 0 | `FL 12.1+ driver incorrectly did not report support for Raster Order Views (ROVs).` |

- 这个函数里没有 11_1 的条件。11_1 的必需能力由运行时的用法体现：建内部图形管线、建带几何段或细分段的管线状态、按 1082 的无输出采样数建管线状态。
- 12_2 另有逻辑运算的核对，校验串 `FL12.2+ driver incorrectly did not report support for output merger logic ops`。本驱动不报 12_2，这一条不施加。
- 全映像另有两处只在等级不低于 11_1 且 DDI 档不低于 `0x4d` 时进入的分支，用途未查明。开发板上对照不设开关与 `RK_D3D12_LEVEL=11_0` 两次建设备的 `pfnGetCaps` 序列可以看出多查的类型，结论记在 [testing.md](testing.md) 的验证记录。
- 判定里的四项 12_0 条件与 `binding_tier2`、`tiled_tier2`、`typed_uav_load` 三项一一对应；`shader_model` 由 1012 的列表核对承担。

## 建管线状态时的强制采样数校验

运行时把管线状态交给驱动之前校验 `ForcedSampleCount`，校验函数只有一处调用点。校验串 `Invalid ForcedSampleCount value: %d.  Valid value(s) on this device: 0%s.`：

| 取值 | 条件 | 依据 |
|---|---|---|
| 0 | 一律合法 | — |
| 1 | 线光栅化不是四边形方式（`MultisampleEnable` 为假），或等级不低于 11_1 | `When line rasterization mode is quadrilateral (or MultisampleEnable is TRUE), and the Feature Level is less than D3D_FEATURE_LEVEL_11_1, ForcedSampleCount cannot be 1` |
| 4、8 | 第 3 个参数为真，即设备对象记录的第一个等级字段不低于 `0xb000` | 调用方按这一比较的结果传第 3 个参数；合法值列表 `, 1, 4, 8` |
| 16 | 第 4 个参数为真，即设备对象记录的第二个等级字段不低于 `0xb100` | 合法值列表 `, 1, 4, 8, 16` |

- 开发板实测：11_0 设备上运行时不挡 4 与 8，管线状态交给驱动；16 被拒，`hr=0x80070057`，驱动没有收到那一份。这与上表的两个等级字段相符，但两者哪个是驱动的最高等级、哪个是建设备时的等级没有判出：两者在 11_0 设备上相同。
- 结论：11_0 设备上应用已能建出强制采样数 1、4、8 的管线状态。这一项因此不靠运行时挡，必须由驱动按取值生效，否则应用看到的画面与不强制时相同。

### 逻辑运算的校验

混合状态的 `LogicOpEnable` 为真而设备不报逻辑运算时，运行时写 `LogicOpEnable cannot be set true on the current device.`，不调用驱动的建管线状态入口。条件是栈上一个能力字节为 0，该字节来自 1006 的 `OutputMergerLogicOp`。

开发板实测：1006 报假时，`LogicOpEnable=TRUE` 的管线状态在运行时被拒（`hr=0x80070057`，对象为空），驱动日志没有这一份的混合状态与建管线行。1006 报真之后这一份才能到达驱动。

## 1082 的无输出渲染采样数

11_1 及以上，运行时要求 `SupportedSampleCountsWithNoOutputs` 含 1、4、8、16 四个采样数（掩码 `0x1d`），否则以 `0x887A0020` 终止建设备，校验串 `Driver reported insufficient sample counts for no-output rendering`。判定的全文与其余三条见[能力回答的平台规则](../caps/platform.md)的"1082 回答的核对"。

- 运行时把驱动的回答转交给应用时按位保留。开发板实测：驱动报 0 时，探针查 `D3D12_FEATURE_D3D12_OPTIONS19` 得到 `0x1`（只有 1 个采样），而不是 0。因此 11_0 设备上应用仍能建出无输出渲染的管线状态，但 11_1 设备上运行时会先拒绝。
- 本驱动按架构回答：架构 10 报 `0x1d`，其它架构报 0 并写一行原因。这与 PanVK 在 G610 上报的 `framebufferNoAttachmentsSampleCounts` 同一取值。
- 开发板实测（11_0 设备）：驱动报 0 时，`fl_pso_noout_4`、`_8`、`_16` 都在运行时被拒（`hr=0x80070057`），驱动日志没有 `SampleDesc.Count` 的拒绝行。这与"运行时按 1082 的 `0x1` 判"相符：`0x1` 只有 1 个采样。

## 开发板实测

以下取值来自开发板的 ARM64 与 x64 两个架构，适配器按 LUID 选中本 GPU。表中前几行是运行时对报 11_0 的设备的行为，用于确定上面几节的规则；报 11_1 之后的回答见 [testing.md](testing.md) 的验证记录。

| 项目 | 取值 |
|---|---|
| `RK_D3D12_LEVEL=11_0` 的最高档 | `0xb000`；`0xb100`、`0xc000`、`0xc100` 的建设备回 `0x887a0004` |
| 11_0 的 1006 与 1082 | `OutputMergerLogicOp=0`、`ResourceBindingTier=2`；1082 转交给应用的值是 `0x1` |
| 11_0 的强制采样数 4、8 | 管线状态建成（`hr=0`），驱动日志的建成行写 `ForcedSampleCount=4` 与 `=8`；画面与不强制时相同 |
| 11_0 的强制采样数 16 | 管线状态被运行时拒绝（`hr=0x80070057`），驱动没有收到那一份 |
| 11_0 的无输出渲染 4、8、16 | 管线状态被运行时拒绝（`hr=0x80070057`），驱动日志没有 `SampleDesc.Count` 的拒绝行 |
| 11_0 的 4、8 发射 | 驱动日志有 `panvk: framebuffer ForcedSampleCount=4 descriptor=4 fb_samples=1`，8 同形 |

- 11_0 设备上 16 被运行时拒绝、4 与 8 放行、无输出渲染在驱动报 0 时被拒，这三条与上面两节的规则相符。
- 更早的 11_1 读数（1006 的 `OutputMergerLogicOp=1` 与 `ResourceBindingTier=3`、1082 的 `0x1d`、取值 16 的建成）来自当时可报 11_1 的包；现行缺省上限 `11_0`，不设等级开关时 1006 回答 `ResourceBindingTier=2`，见[绑定层级 3 的设计](../../sm6/binding-tier3/design.md)。
- 有颜色渲染目标且取值大于 1 时，片元段的加宽行原文是 `panvk: ForcedSampleCount>1 with a render target: fragment coverage widened to all samples`。

