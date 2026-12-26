# 图形资源访问降低的接口

上级：[图形资源访问降低与绑定层级 2](README.md)。步骤与理由见 [design.md](design.md)，单测见 [testing.md](testing.md)。

本模块的映射规则是计算与图形共用的纯函数头，没有设备核心表项。本文件写映射函数的输入输出、绑定层级 2 的规则、空描述符与内部启用特性表的关系，以及能力回答与拒绝的日志行。涉及的文件列在 [README.md](README.md) 的"代码位置"。

## 对照 DDI

- 根参数与静态采样器的 `ShaderVisibility` 取 0～7（`ALL`、顶点、外壳、域、几何、像素、放大、网格）[SDK: um/d3d12umddi.h:1323-1333]；映射函数按翻译库在绑定里给出的阶段匹配。
- 1006 的结构 `D3D12DDI_D3D12_OPTIONS_DATA_0003` 起有 `ResourceBindingTier` 与 `ResourceHeapTier` 两项，十七版结构里位移不变 [SDK: um/d3d12umddi.h:741-750、:11079-11112]。公共 API 的 `D3D12_FEATURE_DATA_D3D12_OPTIONS` 有同名项。
- 1082 的 `D3D12DDI_OPTIONS_DATA_0102` 给出着色器可见描述符堆的三个上限 [SDK: um/d3d12umddi.h:12477-12484]，它们与绑定层级一起被运行时核对，见[能力回答的接口](../../loading/caps/reference.md)。

## 映射函数

`d3d12_dxil_bindings.h` 的 `d3d12_dxil_bindings_map` 输入根签名与翻译库交给重映射回调的一项资源（阶段、种类、类别、空间、寄存器、范围大小、对齐、有无计数器），输出翻译库的绑定，或一条写出对象、字段与取值的原因。计算与图形共用这一个函数；函数不分配内存、不写日志，调用方把原因写进日志。资源到绑定的映射表、拒绝的情形与翻译回调的接线见 [design.md](design.md) 的"资源到绑定""拒绝"与"接线"。

## 绑定层级 2

1006 的 `ResourceBindingTier` 回答 2，`ResourceHeapTier` 回答 2。层级 2 相对层级 1 的差别有两处：

- 描述符上限不再按每阶段的固定个数（14 个 CBV、128 个 SRV、64 个 UAV、16 个采样器）计算，而是整个着色器可见描述符堆。本驱动的资源映射本就按下标进整个堆（`design.md` 的"资源到绑定"），1082 的三个堆上限也按整个堆回答，与层级 2 一致。
- SRV 与采样器堆里由根签名覆盖、但应用没有填写的项可以不填；着色器读这些位置要得 0。CBV 与 UAV 堆仍要求全部填写。这一条由空描述符保证，见下一节。

运行时对绑定层级的核对见[能力回答的平台事实](../../loading/caps/platform.md)的"1082 回答的核对"：等级 12_0 及以上另有资源绑定层级 2 的要求。本驱动报的最终等级（1007）不高于 11_1（不设 `RK_D3D12_LEVEL` 时按逐项判定报出最高等级（开发板上是 11_1）；开关只向下截断），都不要求层级 2。回答 2（等级 11_1 时按[资源绑定层级 3](../../sm6/binding-tier3/README.md)的判定可为 3）不与这些核对冲突，也不放宽运行时的任何判定。

## 空描述符与内部启用特性表

层级 2 允许留空的描述符读到 0，由内部逻辑设备的 `nullDescriptor` 特性保证：PanVK 编译输入里的 `robust_descriptors` 与描述符降低的 `null_descriptor_support` 都取 `dev->vk.enabled_features.nullDescriptor`。内部设备的启用特性表按物理设备报告取交集建立，计算与图形两条编译路径、绘制路径读的是同一份；PanVK 的物理设备能力报告（`src/panfrost/vulkan/panvk_vX_physical_device.c`）在 `PAN_ARCH >= 10` 时恒报告这一项，内部启用特性表因此恒含它，与这里的推断同源。

能力回答的 `caps_d3d12_options`（`d3d12_caps_options.c`）是纯函数，只取得查询结构与开关快照，无法获得设备对象和 `dev->vk.enabled_features`。因此 `caps_null_descriptor_enabled`（`d3d12_caps.c`）按 GPU 号换算出的架构号推断这一位：`d3d12_arch_from_gpu_id(sw->hw.gpu_id) >= D3D12_ARCH_V10`（GPU 号取打开适配器时从适配器私有信息读到的硬件事实）。本前端编出的函数表覆盖架构 10、12、13，三者都在 PanVK 恒报告这一项的一侧，推断与内部启用特性表的结果一致。为什么这样推断、与启用特性表的对应关系，见[能力回答的设计](../../loading/caps/design.md)的"1006 与绑定层级 2"。

内部设备没有启用 `nullDescriptor` 时，1006 仍回答层级 1，并写一行原因（对象、字段、取值与原因），同一原因只写第一次。这是保守回答：没有空描述符时，留空项的读取结果不是 0，不能声称支持层级 2。

## 日志行

1006 的回答行随 `DataSize` 变化，两个层级与摘要串同形：

```
pfnGetCaps: Type=1006 DataSize=28 answer=ResourceBindingTier=2 ResourceHeapTier=2
pfnGetCaps: Type=1006 DataSize=40 answer=ResourceBindingTier=2 ResourceHeapTier=2 CopyQueueTimestampQueriesSupported=FALSE
```

内部设备没有启用 `nullDescriptor` 时，第一次回答写一行原因：

```
pfnGetCaps: Type=1006 ResourceBindingTier=1: the internal PanVK device does not enable nullDescriptor, and resource binding tier 2 lets the runtime leave the SRV and sampler heap entries covered by a root signature unpopulated; without nullDescriptor a shader read of such an entry would not return 0, answered 1
```

此后同一原因只计数。28 字节的 `_0003` 版没有复制队列时间戳字段，回答行不带该字段；含该字段的版本按驱动等级回答，见[能力回答的设计](../../loading/caps/design.md)的 1006 一行。

映射函数拒绝时的日志由调用方写：`remap failed: <原因>` 一类，原因写出对象（`resource` 或 `root signature`）、字段与取值，第一次写全文、之后计数。拒绝的情形见 [design.md](design.md) 的"拒绝"。

## 单测钩子

`d3d12_caps.h` 的 `d3d12_caps_set_test_internal_flags(null_descriptor, stencil_ref)` 只供单测，把推断用的 `nullDescriptor` 换成给定值（0 或 1），取负数恢复驱动自己的回答。单测借它覆盖启用与未启用两态，核对 1006 的两个层级与那一行原因；用例见 [testing.md](testing.md)。
