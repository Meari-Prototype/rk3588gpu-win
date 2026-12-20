# DXIL 译成 SPIR-V 的设计

上级：[DXIL 转 NIR](README.md)。函数与日志行见 [reference.md](reference.md)。

`d3d12_shader_dxil_translate` 做一次翻译。输入是已经接受的 DXIL 程序，以及根签名。根签名可以为空。输出是 SPIR-V、编译后的入口名、工作组三维，失败时还有第一条错误。

## 步骤

成功时按下面的次序做。任一步失败后，不再做后面的翻译步骤，并写一行失败日志。

1. 程序指针为空、程序已被拒绝、位码指针为空或长度为 0：拒绝，不调用翻译库。
2. 根签名非空时读取它的布局。推常量双字数大于 64：拒绝，不调用翻译库。
3. 在本线程打开翻译库的分配器上下文，并安装日志回调。回调保留第一条错误。
4. `dxil_spv_parse_dxil` 解析位码。
5. 建立转换器。加入八个恒设的选项，再按设备的着色器能力加入至多三个选项，取值见"选项"。
6. 根签名非空时，按它的布局把根描述符的个数与根常量段的字数交给转换器。
7. 安装 SRV、采样器、UAV、CBV 四个回调。四类都按根签名映射。
8. `dxil_spv_converter_run`。计算阶段随后按固定子组宽 16 核对波大小要求，不符时拒绝。
9. 复制 SPIR-V 与编译后的入口名，并读取工作组三维。
10. 释放转换器与解析结果，卸下日志回调，关闭分配器上下文。
11. 落盘开关打开时，把 DXIL 程序与 SPIR-V 写成文件。成败都各写一行。

失败时按相反次序释放已经建立的转换器与解析结果，再关闭上下文。调用方得不到 SPIR-V 与入口名。

阶段名用在失败日志里：`parse` 是解析，`convert` 是建立转换器、加选项、设置回调与 `run`，`wave size` 是计算阶段的波大小核对，`get result` 是取 SPIR-V、入口名或工作组。

## 推常量

推常量排成三段（根描述符、根常量、描述符表偏移，见[根签名的布局](../../binding/root-signature/design.md)）。翻译库按两个数声明推常量块：

| 设置 | 取值 | 用处 |
|---|---|---|
| `dxil_spv_converter_set_root_descriptor_count` | 根描述符的个数 | 推常量块开头的 `u32x2` 成员数 |
| `dxil_spv_converter_set_root_constant_word_count` | 推常量字数 − 2 × 根描述符个数 | 推常量块里标量成员的个数 |

根描述符的个数取自根参数的声明：类型是 CBV、SRV 或 UAV 的根参数各算一个，每项占 2 个双字，从块首连续排列。两个入口在根签名为空时不调用，翻译库不声明推常量块。

## 四个回调

每个回调收到翻译库传来的一项资源：阶段（翻译库按入口的执行模型填进绑定）、种类、空间、寄存器、范围大小与对齐。UAV 另有计数器标志。回调把这项资源与这次的根签名交给 `d3d12_dxil_bindings.h` 的映射函数（缓冲类与纹理的规则见[资源访问降低](../resource-lowering/design.md)，采样器与可见性匹配见[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)）：

- 四类映射命中时，把绑定复制进翻译库的输出结构并返回真：SRV、UAV、CBV 各填自己的绑定，采样器填表内采样器堆或静态采样器那一套的绑定。
- 没有根参数覆盖、寄存器越过范围与类别不符时，映射函数给出原因；回调把原因留作这次翻译的第一条错误，写一行 `remap failed: <原因>` 日志并返回假。同一类别、种类、空间与寄存器仅写第一行，之后同一四元组仅计数。记录表有 32 项。表满时仍写行，避免新的寄存器从日志里消失。
- 回调从不返回真却不填绑定，也从不留空：留空时翻译库按"空间即集、寄存器即绑定"映射，带资源的着色器能编完但绑定与根签名不一致。

语料的采样器经像素着色器的采样指令走到回调。采样器回调与另外三个使用同一套判断，单测也直接调用。

## 选项

下表八个选项恒设，计算与图形两条路径相同：

| 选项 | 取值 | 原因 |
|---|---|---|
| `PHYSICAL_STORAGE_BUFFER` | 启用 | 根描述符与堆外的缓冲访问改用缓冲设备地址 |
| `SSBO_ALIGNMENT` | 4 | PanVK 报告的存储缓冲最小对齐是 4 字节 |
| `SCALAR_BLOCK_LAYOUT` | `supported` 为真 | PanVK 报告标量块布局为真。逐分量鲁棒性保持关闭 |
| `BINDLESS_TYPED_BUFFER_OFFSETS` | 启用 | 堆里的类型化缓冲从辅助数组读元素偏移与个数（取值见[资源访问降低](../resource-lowering/design.md)的"辅助数组的字节位置"） |
| `BINDLESS_OFFSET_BUFFER_LAYOUT` | `D3D12_DXIL_BINDING_AUX_LAYOUT_*` | 偏移数组的定位：原始与类型化各在哪一对 32 位字，每下标跨几对 |
| `PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING` | 同一套辅助数组布局 | UAV 计数器从辅助数组的 16～23 字节读 64 位地址 |
| `SUBGROUP_PROPERTIES` | 上下限都是 16 | PanVK 在 Valhall 上报的子组宽是 16，波操作按它生成 |
| `TYPED_UAV_READ_WITHOUT_FORMAT` | `supported` 为真 | PanVK 的 v10 报告 `shaderStorageImageReadWithoutFormat` 为真，该特性随内部逻辑设备的启用特性表按报告取交集打开；D3D12 的类型化 UAV 读不带格式声明 |

另有三个选项按设备上的着色器能力打开，计算与图形两条路径相同。能力结构为空或能力不足时不加，也不写原因：

| 选项 | 打开条件 | 规则所在 |
|---|---|---|
| `MIN_PRECISION_NATIVE_16BIT` | 内部设备启用了 `shaderFloat16`、`shaderInt16` 与 `storageBuffer16BitAccess` | [16 位与 64 位运算](../../sm6/int64-fp16/design.md)的"原生 16 位" |
| `SHADER_I8_DOT` | 内部设备启用了 `shaderIntegerDotProduct` | [SM 6.1～6.4](../../sm6/sm61-64/design.md)的"6.4 的打包点积与变量速率着色" |
| `DENORM_PRESERVE_SUPPORT` | 能力结构的 `shader_denorm_preserve_float32` 为真 | [SM 6.1～6.4](../../sm6/sm61-64/design.md)的"6.2 的反规格化数模式" |

任一选项不被库识别，或加选项失败：阶段为 `convert`，原因写出选项名。

计算阶段在 `run` 之后、取 SPIR-V 之前核对波大小要求：没有要求、要求恰为 16 或要求的区间含 16 时放行，其余拒绝，阶段为 `wave size`。GPU 的子组宽固定为 16，与 `SUBGROUP_PROPERTIES` 的上下限相同。放行与拒绝的完整规则见[波操作扩展](../../sm6/wave-ext/design.md)的"计算着色器的波大小核对"。

## 数据归属

函数不保留位码指针。调用方在函数返回前保持程序缓冲有效。

SPIR-V 与入口名是 `malloc` 得到的副本。调用方调用 `d3d12_shader_dxil_output_free` 释放。失败时二者为空。`reason` 放在结果结构里，释放函数不改它。

落盘的 DXIL 字节从位码指针向前回溯。位码位于程序起点之后的 `8 + bitcode_offset` 处。写出的长度是这段前缀加位码长度。开发板实测的内部着色器因此是 848 字节，与运行时传入的程序相同。

## 落盘

环境变量 `RK_D3D12_DUMP_SHADERS` 的字符长度恰为 1 且内容是 `1` 时打开。`0`、`11`、`true`、带空格的 `1` 以及未设置都不打开。

文件名是 `d3d12umd-<进程号>-<哈希>.dxil` 与 `.spv`。哈希是程序里复制的 16 字节 `ShaderCodeHash`，写成 32 位小写十六进制。

目录：环境变量 `RK_D3D12_DUMP_DIR` 非空时写进该目录，相对路径按进程的当前目录解释（探针在自己的工作目录下运行时，文件随探针的输出一起取回）；未设置或为空串时写进日志目录 `C:\rock5t\tmp`。目录加文件名超过 `MAX_PATH` 时不写，日志写一行原因。

次序：`.dxil` 在交翻译库之前写，`.spv` 在翻译结束之后写。翻译库在翻译中途结束进程时（拦截之外的情形，见 [dxil-spirv 接入的设计](../dxil-spirv/design.md)的"翻译库内的断言"），`.dxil` 与它的 `written to` 日志行已经在盘上。

没有 SPIR-V 时不创建 `.spv`，日志写明没有字节。写文件失败时日志写出路径与 `GetLastError`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 四个回调按根签名映射 | 回调未安装或不填绑定时，翻译库把寄存器空间写入描述符集，把寄存器号写入绑定，带资源的着色器能译完但绑定与根签名不一致 | 不安装回调；回调返回真但不填绑定 | `d3d12_dxil_bindings.h`、[资源访问降低](../resource-lowering/design.md) |
| 阶段取翻译库在绑定里给的值 | 绑定结构里的阶段由翻译库按入口的执行模型填，图形与计算同一写法；程序头的种类只作绑定指针为空时的退路 | 回调各按程序头推阶段 | `dxil_converter.cpp` 的 `get_remapping_stage` |
| 类型化 UAV 的无格式读打开 | 选项恒打开（`supported` 无条件置真）：内部逻辑设备只在 PanVK v10 上建，v10 恒报告 `shaderStorageImageReadWithoutFormat`，启用特性表（`panvk_d3d12_internal_enabled_features` 按报告取交集）已含这一项，翻译发出的无格式读在设备上可用 | 按着色器里有无无格式读分路 | `d3d12_shader_dxil.c` 的 `add_common_options`；`panvk_d3d12_device.c` 的 `panvk_d3d12_internal_enabled_features`；[参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\panvk_vX_physical_device.c:432] |
| 输出的入口名是 DXIL 一侧的名字，仅写入日志；编译入口使用码流里的 `main` | `dxil_spv_converter_get_compiled_entry_point` 给出 DXIL 元数据里的入口名（开发板实测的内部着色器是 `cs`，自写计算着色器是 `main`），管线状态不保存它。SPIR-V 码流里的入口点由翻译库固定写成 `main`，是另一个量；`vk_spirv_to_nir` 按码流里的名字查找入口 | 把翻译给出的名字传入编译入口 | `dxil_spv_converter_get_compiled_entry_point`；[编译接入](../compile-hook/design.md) 的"入口名" |
| 存储缓冲对齐取 4 | PanVK 物理设备把 `minStorageBufferOffsetAlignment` 报告为 4 | 使用翻译库的缺省对齐 | [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\panvk_vX_physical_device.c:960] |
| 标量块布局标为支持 | PanVK 把 `scalarBlockLayout` 报告为真。逐分量鲁棒性这次不打开 | 两个布尔都设为真 | [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\panvk_vX_physical_device.c:506] |
| 落盘开关恰为 `1` | 其他取值不写文件。每次翻译都落盘会在日志目录留下成对的二进制文件 | 只要变量非空就落盘 | `d3d12_log_side_path`（`d3d12_log.c`） |
| 同一资源仅写第一行 | 重复翻译同一个着色器时，相同的种类、空间与寄存器会占满日志。第一行已经带取值，其后仅计数 | 每次回调都写一行 | `d3d12_shader_dxil_translate` |

## 术语

本模块的术语见 [README.md](README.md) 的术语表。
