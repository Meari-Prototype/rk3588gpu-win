# 流输出的平台与系统规则

上级：[流输出](README.md)。本模块的做法见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

本文件写外部事实：DDI 的结构与常量、D3D11.3 功能规范的声明与溢出规则、填充大小的位宽与对齐、D3D12 没有的能力位、D3D12 运行时一侧的规则与开发板实测，以及 PanVK 一侧的一条限制。

## DDI 的结构与常量

图形管线状态的参数没有流输出字段 [SDK: um/d3d12umddi.h:11952-11977]。流输出声明随带流输出的着色器对象交来：一份 `CreateShader`（与普通着色器相同的字节码、签名与哈希），加上 `pOutputStreamDecl`、`NumEntries`、`BufferStridesInBytes`、`NumStrides` 与 `RasterizedStream` [SDK: um/d3d12umddi.h:5553-5570]。

每条声明有四个字段：`Stream`、`OutputSlot`、`RegisterIndex` 与 `RegisterMask` [SDK: um/d3d12umddi.h:2050-2056]。声明按寄存器与四位掩码给出，不带语义名；源阶段的签名条目 `D3D12DDIARG_SIGNATURE_ENTRY_0012` 同样只有系统值、寄存器、掩码与流号 [SDK: um/d3d12umddi.h:2078-2087]。

| 常量 | 值 | 含义 |
|---|---|---|
| `D3D12_SO_STREAM_COUNT` | 4 | 流的条数 |
| `D3D12_SO_BUFFER_SLOT_COUNT` | 4 | 缓冲槽的个数 |
| `D3D12_SO_BUFFER_MAX_STRIDE_IN_BYTES` | 2048 | 一个缓冲的步长上限 |
| `D3D12_SO_BUFFER_MAX_WRITE_WINDOW_IN_BYTES` | 512 | 每个顶点写进一个缓冲的字节数上限 |
| `D3D12_SO_OUTPUT_COMPONENT_COUNT` | 128 | 一条流捕获的分量上限 |
| `D3D12_SO_DDI_REGISTER_INDEX_DENOTING_GAP` | `0xffffffff` | 间隔条目的寄存器号 |
| `D3D12_SO_NO_RASTERIZED_STREAM` | `0xffffffff` | 哪条流都不送光栅化 |

`D3D12_SO_*` 是一组 `const UINT`，本驱动在公共头里把同一段关掉（C 的全局 `const` 在两个编译单元各定义一份会报重复符号），规则头按数值重写一份并用编译期断言钉住取值。

## 声明的规则

规则出自 D3D11.3 功能规范 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13026-13075]：

- 同一个寄存器可以在声明里出现多次，只要同一条流内重复出现的寄存器掩码不重叠（"The same register can appear multiple times in the declaration ... as long as the RegisterMask does not overlap for repeated registers within a Stream."）。
- 一条声明的掩码必须是源阶段该寄存器输出掩码的子集，分量之间不能有空缺，也不能为空。
- 间隔条目（寄存器号为 `0xffffffff`）不写数据：掩码指定的分量在输出里被跳过，缓冲里那几个字节保持原值；间隔条目的掩码只有 `.x`、`.xy`、`.xyz` 与 `.xyzw` 四个取值。
- 没有几何着色器时，`RegisterIndex` 指前一个活动阶段的输出寄存器，且只有流 0 可用。

流输出必须加在最后一个光栅化前的阶段：有几何段时是几何段，有外壳与域段而没有几何段时是域段，其余是顶点段。加在更早的阶段时 Vulkan 的变换反馈会在细分或几何之后的位置捕获，与 D3D 的语义不同。

## 填充大小

每个槽的 `BufferFilledSizeLocation` 指向一个 32 位的字节数，是这一槽已经写出的字节数；偏移是 4 的倍数 [参考: ext-src/DirectX-Specs/d3d/CountersAndQueries.md:33-39、:57]。`SizeInBytes` 不为 0 时 `BufferFilledSizeLocation` 不能为 0 [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:1971-1975]；本驱动遇到这种组合时写一行原因，这个槽从 0 开始计数、结束不写回。

D3D12 没有 `DrawAuto`：应用用 `DrawInstancedIndirect` 自己按填充大小计算实例数 [参考: ext-src/DirectX-Specs/d3d/CountersAndQueries.md:101-102]。本驱动不提供 `DrawAuto` 一类入口；计数缓冲作间接参数读取时的屏障由 `D3D12DDI_RESOURCE_STATE_STREAM_OUT` 与 `D3D12DDI_BARRIER_ACCESS_STREAM_OUTPUT` 覆盖（见 [design.md](design.md) 的"屏障"）。

有声明而没有绑定的缓冲按已满处理：PanVK 的绑定把大小为 0 的缓冲当"不捕获"，pre-GS 按流取最小的剩余空间截断，因此该流一个图元也不写 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13209-13211]。

## 流输出统计与溢出

`D3D12DDI_QUERY_DATA_SO_STATISTICS` 是两个 64 位值：`NumPrimitivesWritten` 与 `PrimitivesStorageNeeded` [SDK: um/d3d12umddi.h:2342-2346]，与 Vulkan 流输出查询的两个结果次序相同。

D3D12 没有 `SO_OVERFLOW_PREDICATE` 查询类型 [SDK: um/d3d12.h:4508-4517]。溢出的判据是"`PrimitivesStorageNeeded` 的差大于 `NumPrimitivesWritten` 的差" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:20.4.10]；应用要按溢出预测时，自己把流输出统计解析进缓冲再比较两个字段。预测只按缓冲里的 64 位值判（`D3D12DDI_PREDICATION_OP_EQUAL_ZERO` 与 `NOT_EQUAL_ZERO`），因此预测模块不需要流输出一侧的接口，本模块只保证解析出的 16 字节布局正确。

## 能力位

D3D12 没有流输出的能力位；11_0 功能等级要求流输出。vkd3d-proton 同样不报（在它的 D3D12 IDL 里搜 `StreamOutput` 只命中状态、标志与描述结构）。本驱动在内部设备上启用 `VK_EXT_transform_feedback` 的 `transformFeedback` 与 `geometryStreams` 两项，并把变换反馈的属性经图形能力带回；建管线状态时据此判定声明是否超出设备能力。

PanVK 报告（`VK-GTS-XFB` 的"能力与限制"）：

| 属性 | 取值 |
|---|---|
| `transformFeedback` | v10 报真；`RK_VK_GS=0`、v12 与 v13 报假 |
| `geometryStreams` | 随 `transformFeedback`，同一条开关与架构 |
| `transformFeedbackQueries` | 报真 |
| `transformFeedbackRasterizationStreamSelect` | 报真 |
| `transformFeedbackStreamsLinesTriangles` | 报真 |
| `maxTransformFeedbackStreams` | 4 |
| `maxTransformFeedbackBuffers` | 4 |
| `maxTransformFeedbackBufferSize` | `UINT32_MAX` |
| `maxTransformFeedbackStreamDataSize` | 2048 |
| `maxTransformFeedbackBufferDataSize` | 512 |
| `maxTransformFeedbackBufferDataStride` | 2048 |

内部的绑定约定（`VK-GTS-XFB` 的"绑定"一节）：绑定范围是 0 表示"不捕获"，不写日志；pre-GS 按流取最小的剩余空间截断。偏移槽与计数缓冲都是 32 位。

## 运行时一侧的规则

- 拒绝即移除设备：开发板实测运行时对经 `pfnSetErrorCb` 报告的错误以 `0x887A0020` 移除设备；建管线状态返回 `E_NOTIMPL` 时同样移除设备。因此建管线状态时合法的输入一律收下，拒绝只留给声明不合法与设备能力不足两种情况。
- 根签名的 `ALLOW_STREAM_OUTPUT`：带流输出的管线状态必须用带 `D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT` 的根签名。缺这一位时运行时自己以 `E_INVALIDARG` 拒绝建管线状态，调试层的校验信息是 `uses stream-output, but the root signature does not have the D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT flag set`；驱动看不到建管线状态那一步，只按自己的规则写一行原因、照建。
- 运行时的放法（开发板实测）：DDI 头与 `windows-driver-docs-ddi` 都没有写（搜过 `GeometryShaderWithStreamOutput` 于 `ext-src\windows-driver-docs-ddi`、`graphics-driver-samples` 与 `DirectX-Specs`，没有结果）。
  - 管线状态带几何着色器时，运行时把几何程序连同流输出声明交给 `pfnCreateGeometryShaderWithStreamOutput`，对象种类是几何（`gs_6_0`），建成行为 `so=gs … carrier=gs`。
  - 管线状态只有顶点着色器带流输出时，运行时调 `pfnCreateGeometryShaderWithStreamOutput` 建一个只带流输出声明的对象：`pShaderCode` 为空、`Flags=0x0`。驱动拒绝这个对象后运行时随即移除设备，没有走到建管线状态，因此顶点程序在管线状态里放在哪个句柄还没有实测；按功能规范"流输出挂在几何着色器上，可以指定空的几何着色器，让顶点着色器的输出直接进流输出" [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 第 4.1.5 节]，顶点程序应仍在顶点句柄 [推断]。
  - 现行实现把空的 `pShaderCode` 当参数无效拒绝（`E_INVALIDARG`），运行时随即以 `0x887A0020` 移除设备，顶点一路的流输出因此建不成。正确的接法：收下空字节码的对象，只记流输出声明；建管线状态时流输出加在最后一个光栅化前的阶段（有域段时是域段，否则是顶点段）。
- `SV_PrimitiveID` 与 `SV_VertexID` 按绘制复位：电脑上（WARP）实测同一段命令列表里的两次绘制，第二次交来的图元号又从 0 起。
- 同一段 HLSL 里两个 `PointStream` 输出参数可以分别发到两条流（编译产物里有 `OutputStreamMask=3` 与两处带流号的发射），同一次调用里向两条流各发一个点的形状在 WARP 与两个硬件适配器上都成立。

## 限制

- PanVK 在 `panvk_vX_shader.c` 保存的 `shader->xfb_stride` 由 8 位 dword 改成 16 位 dword（`panvk_shader.h`，直通与多边形模式几何着色器的键同步），1024 与 2048 字节的合法步长（D3D12 到 2048 字节 [SDK: um/d3d12umddi.h:18952-18958]）不再截成 0。顶点数据的地址本来按 `nir_xfb_info` 的 16 位字节步长算（`pan_nir_lower_xfb.c`），截断只影响驱动存在着色器上的 dword 步长与内部几何着色器（直通、多边形模式）的缓存键；改后这一项与真实步长一致。`nir_shader_info.xfb_stride`（`src/compiler/shader_info.h`）是上游的 8 位 dword 字段，2048 字节的步长在那一份里夹到 255、不参与地址计算。着色器二进制的格式版本升到 16。上板判据见 [testing.md](testing.md) 的 `xfb-stride2048`。
- 详细日志打的是补阶段之后的掩码：`d3d12_cmd_barrier.c` 与 `d3d12_cmd_ebar.c` 在打印前都过 `d3d12_barrier_stages_for_access`，变换反馈的访问位会补上变换反馈阶段与间接绘制阶段，与并入合成后送给后端的 掩码逐位一致。按日志核对时以它为准。
- 网格着色器不能带流输出。网格管线的建着色器入口、管线状态与绘制归[网格与放大着色器](../../advanced/mesh-shaders/README.md)（`D12-ADV-MESH`），本模块不收网格程序；网格管线的管线状态在带流输出声明时拒绝。
- 工作图的 `D3D12DDI_STATE_SUBOBJECT_TYPE_STREAM_OUTPUT` 不在本模块：归工作图与通用程序模块。
