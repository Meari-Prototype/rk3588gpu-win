# 绑定层级 3 与动态资源的参考

上级：[绑定层级 3 与动态资源](README.md)。判定规则见 [design.md](design.md)，单测与上板核对项见 [testing.md](testing.md)。

## 1006 的字段

1006 的类型是 `D3D12DDICAPS_TYPE_D3D12_OPTIONS`，取值 1006。`ResourceBindingTier` 与 `ResourceHeapTier` 从最小的 0003 版结构起就在同一偏移，此后的各版不变 [SDK: um/d3d12umddi.h:741-750]。回答函数先把结构清零，再写层级、堆层级与跨节点共享层级，摘要串以这三项开头。

| 字段 | 取值 | 说明 |
|---|---|---|
| `ResourceBindingTier` | 1、2 或 3 | 判定函数的结果；缺省上限 `11_0` 把最终等级压到 11_0，其余各条满足时回答 2；把 `D3D12_CAPS_LEVEL_DEFAULT` 改到 11_1 之后回答 3 |
| `ResourceHeapTier` | 2 | 恒为 2，不随层级的判定变化 |
| `CrossNodeSharingTier` | 0 | 单节点的显式回答，另写一行原因 |

摘要串形如 `ResourceBindingTier=2 ResourceHeapTier=2 CrossNodeSharingTier=0`，其后按结构版本追加其余字段。开发板实测的两种查询大小是 124（0089 版）与 28（0003 版）字节，两者都含这三个字段。

## 判定输入与输出

| 接口 | 说明 |
|---|---|
| `struct d3d12_caps_bind_tier_inputs` | 七项描述符特性、三项每阶段上限与驱动等级（`D3D12DDI_3DPIPELINELEVEL` 的数值） |
| `d3d12_caps_bind_tier(const struct d3d12_caps_bind_tier_inputs *, const char **first_unmet)` | 返回 1、2 或 3；返回 3 时 `*first_unmet` 为 `NULL`，返回 1 时是 `nullDescriptor` |
| `d3d12_caps_bind_tier_inputs_for_arch(unsigned arch, unsigned level, struct d3d12_caps_bind_tier_inputs *out)` | 架构 10、12、13 填表值并返回真；其它架构号返回假且不改输出 |

等级常量在同一个头的 `enum d3d12_caps_level`：`1_0_GENERIC` 1、`1_0_CORE` 2、`11_0` 10、`11_1` 11，与 `D3D12DDI_3DPIPELINELEVEL` 的数值相同 [SDK: um/d3d12umddi.h:2922-2933]。

## 日志行

| 触发 | 日志行原文 |
|---|---|
| 层级 1 | `pfnGetCaps: Type=1006 ResourceBindingTier=1: the internal PanVK device does not enable nullDescriptor, and resource binding tier 2 lets the runtime leave the SRV and sampler heap entries covered by a root signature unpopulated; without nullDescriptor a shader read of such an entry would not return 0, answered 1` |
| 停在层级 3 的某一条 | `pfnGetCaps: Type=1006 ResourceBindingTier=2: resource binding tier 3 needs <条件名> (<取值>), answered 2` |
| 条件名为 `featureLevel 11_1` 时的取值 | 当前等级名，例如 `RK_D3D12_LEVEL=core` 时 `level=1_0_CORE`，`RK_D3D12_LEVEL=11_0` 时 `level=11_0` |
| 三项上限不满足时的取值 | 该字段的实际数值，例如 `1000000` |
| 其余条件不满足时的取值 | `0` |
| 架构号不明 | `pfnGetCaps: Type=1006 ResourceBindingTier=2: the GPU architecture is unknown (hw.valid=0), resource binding tier 3 is not judged and the tier follows the nullDescriptor rule` |

- 层级 1 的一行在层级 1 的原因下写，原文不随本模块的改动变化。
- 层级 3 的一行只写第一次，此后由日志计数。判断条件的取值按条件名分三种写法：等级写等级名，三项上限写数值，其余特性写 `0`。
- 没有硬件事实（打开适配器时没有读到 GPU 号）或架构号不在 10、12、13 里时，按 `nullDescriptor` 一项回答 1 或 2，不判层级 3，并写上面最后一行。

## 根签名的标志与查询

| 常量 | 取值 | 含义 |
|---|---|---|
| `D3D12DDI_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED` | `0x400` | 着色器可以直接索引视图堆 |
| `D3D12DDI_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED` | `0x800` | 着色器可以直接索引采样器堆 |
| `D3D12DDI_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE` | `0x80` | 本地根签名；与上面两个同用时拒绝 |
| `D3D12_RSIG_HEAP_INDEXED_VIEWS` | `0x1` | 查询函数的视图位 |
| `D3D12_RSIG_HEAP_INDEXED_SAMPLERS` | `0x2` | 查询函数的采样器位 |

`unsigned d3d12_root_signature_heap_indexing(const struct d3d12_root_signature *rs)` 返回两个本头常量的组合；`rs` 为空时返回 0。

| 情形 | 日志行原文 |
|---|---|
| 本地根签名带视图标志 | `<入口>: invalid argument: Flags=0x00000480 combines LOCAL_ROOT_SIGNATURE with CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED, which the shader model 6.6 dynamic resources forbid on local root signatures, reject with E_INVALIDARG (0x80070057)` |
| 本地根签名带采样器标志 | 同上，标志名换成 `SAMPLER_HEAP_DIRECTLY_INDEXED` |
| 本地根签名带两个标志 | 同上，标志名换成 `CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED and SAMPLER_HEAP_DIRECTLY_INDEXED` |

- 建成行以 `Flags=0x<8 位>` 写出根签名的标志；`heap_indexing=<none|views|samplers|views+samplers>` 在 `private size` 之后、`live` 之前，两个位都为零时写 `none`。
- 拒绝发生在计划的其余检查之前，返回值是 `E_INVALIDARG`；同一原因只写第一次。

## 堆映射的输出

| 类别 | 输出 |
|---|---|
| CBV | `place = D3D12_DXIL_BINDING_PLACE_GLOBAL_HEAP`，`set = 0`、`binding = 0`、`bindless.use_heap = TRUE`、`heap_root_offset = 0`、`root_constant_index = UINT32_MAX` |
| SRV、UAV（缓冲） | 同上，另填 `srv.offset_binding` 或 `uav.offset_binding`（第 2 套 0 号、`SSBO`） |
| UAV 带计数器 | 同上，另填 `uav.counter_binding`（第 2 套 0 号、`IDENTITY`） |
| 采样器 | `set = 1`、`binding = 0`、`bindless.use_heap = TRUE`、`heap_root_offset = 0`、`root_constant_index = UINT32_MAX` |
| 纹理（SRV、UAV） | 第 0 套 0 号的堆，`descriptor_type = IDENTITY`，没有辅助数组 |

| 情形 | 原因串 |
|---|---|
| 视图堆项而根签名没有 `0x400` | `resource class=<类别> kind=<编号> (<种类名>) register_space=0xffffffff register=0xffffffff range=0xffffffff comes from ResourceDescriptorHeap, the root signature Flags=0x<8 位> lack CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED` |
| 采样器堆项而根签名没有 `0x800` | 同上，`comes from SamplerDescriptorHeap`，标志名换成 `SAMPLER_HEAP_DIRECTLY_INDEXED` |
| 类别与种类不符、根签名为空 | 与调用方原有的原因串相同，见[资源访问降低](../../shaders/resource-lowering/reference.md)的"拒绝" |

- 反馈纹理（`FEEDBACK_TEXTURE_2D` 与 `FEEDBACK_TEXTURE_2D_ARRAY`）在视图堆项里按上表的纹理一行映射，不再单独拒绝；写入的降低见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"着色器一侧的降低与前提"。

- 调用方把第一条原因写进 `d3d12_shader_dxil_translate: remap failed: <原因>`，同一类别、种类、空间与寄存器只写第一次。
- 判断三项是否全为 `UINT32_MAX` 的函数是 `d3d12_dxil_bindings_is_global_heap`，取值与翻译库交来的三项相同。

## 上传时的原因行

| 情形 | 日志行原文 |
|---|---|
| 带视图标志而 CBV/SRV/UAV 堆为空 | `root upload: root state <地址> root signature <地址> Flags=0x<8 位> has CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED but no CBV/SRV/UAV heap is set; the shader reads of ResourceDescriptorHeap are undefined` |
| 带采样器标志而采样器堆为空 | `root upload: root state <地址> root signature <地址> Flags=0x<8 位> has SAMPLER_HEAP_DIRECTLY_INDEXED but no sampler heap is set; the shader reads of SamplerDescriptorHeap are undefined` |

- 两行都不改变返回值，上传继续；设置对应的堆之后不再出现。
- 原因里的 `Flags` 取自根签名布局的 `flags`，与建成行写出的取值相同。
- 没有标志而堆为空时不写这一行，与改动前的行为相同。

## 电脑上的检查

单测 `D12-LOAD-CAPS`（`src/panfrost/d3d12/tests/d3d12_caps_test.c`）核判定、表值与 1006 的回答，`D12-BIND-RSIG`（`tests/d3d12_root_signature_test.c`）与 `D12-BIND-RARG`（`tests/d3d12_cmd_root_test.c`）核标志与上传，`D12-DXIL-LOWER`（`tests/d3d12_dxil_bindings_test.c`）核堆映射。覆盖范围见 [testing.md](testing.md)。
