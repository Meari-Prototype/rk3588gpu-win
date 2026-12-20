# DXIL 译成 SPIR-V 的接口

上级：[DXIL 转 NIR](README.md)。步骤见 [design.md](design.md)。

## 函数

`d3d12_shader_dxil_translate`（`d3d12_shader_dxil.h`）

| 参数 | 含义 |
|---|---|
| `program` | `d3d12_dxil_program_read` 的结果。拒绝过的程序不再送进翻译库 |
| `root_signature` | 根签名。空指针表示这次不读布局。非空时须是创建成功的句柄 |
| `out` | 结果。不可为空 |

成功时返回 `NULL`。`out->spirv` 是 SPIR-V 字节，`out->spirv_size` 是字节数，`out->entry_point` 是以 NUL 结尾的入口名，`out->workgroup_x`、`y`、`z` 是工作组。`out->reason[0]` 为 0。

`entry_point` 是 DXIL 一侧的入口名（翻译库的 `dxil_spv_converter_get_compiled_entry_point` 报告的，开发板实测的内部着色器为 `cs`），仅写入日志，管线状态不保存它。SPIR-V 码流里的入口点是另一个量，恒为 `main`（`d3d12_shader_dxil.h` 的 `D3D12_SHADER_DXIL_SPIRV_ENTRY_POINT`，依据见 [compile-hook 的设计](../compile-hook/design.md) 的"入口名"）；传入编译入口的是后者。

失败时返回 `out->reason`。`spirv` 与 `entry_point` 为空，工作组为 0。`reason` 是第一条错误；日志行另外写出阶段、`dxil_spv_result` 与哈希。

`d3d12_shader_dxil_output_free` 释放 `spirv` 与 `entry_point`。它不改 `reason`。

`out` 为空时，函数返回字面量 `output=NULL`，并写一行 `parse failed`。

## 失败日志

同一阶段的第一行写出全文，其后同一阶段仅计数。单测在每个用例前清空计数。

```
d3d12_shader_dxil_translate: <阶段> failed: dxil_spv_result=<整数>, hash=<32 位十六进制或 (none)>, reason=<第一条错误>
```

阶段是 `parse`、`convert`、`wave size` 或 `get result`。`wave size` 仅出现在计算阶段，原因文本见[波操作扩展的参考](../../sm6/wave-ext/reference.md)的"日志行"。

哈希是 `ShaderCodeHash` 的 32 位小写十六进制。程序指针为空时哈希为 `(none)`。没有翻译库错误文本时，`reason` 为 `(none)`，或为下面的调用前原因：

| 原因文本 | 条件 |
|---|---|
| `program=NULL` | 程序指针为空 |
| `shader code already rejected: ...` | `program->reason` 非空 |
| `bitcode=NULL or bitcode_size=0` | 没有位码 |
| `root signature push_constant_dwords=<n> exceeds 64` | 根签名的推常量超过 64 个双字 |
| `option <名字> (<枚举值>) is not supported` | 库不识别该选项 |
| `option <名字> (<枚举值>) was rejected` | 加选项失败，且库没有另外返回错误 |

## 资源拒绝日志

重映射回调拒绝一项资源时：

```
d3d12_shader_dxil_translate: remap failed: <原因>
```

原因由 `d3d12_dxil_bindings.h` 的映射函数给出，开头是对象（`resource` 或 `root signature`），随后是要么类别、种类（编号与名字）、空间与寄存器，要么范围参数与表内下标；没有根参数覆盖时另有范围大小、对齐与有无计数器。绑定指针为空时原因是 `resource: d3d_binding=NULL`。原因同时成为这次翻译的 `reason`（第一条错误）。

同一类别、种类、空间与寄存器只写第一次，之后只计数。种类名字与翻译库枚举一致：`RAW_BUFFER` 是 11，`TYPED_BUFFER` 是 10，`STRUCTURED_BUFFER` 是 12，`CONSTANT_BUFFER` 是 13，`SAMPLER` 是 14。

## 推常量设置

| 设置 | 取值 |
|---|---|
| `dxil_spv_converter_set_root_descriptor_count` | 根描述符的个数 |
| `dxil_spv_converter_set_root_constant_word_count` | 推常量字数减 2 乘根描述符个数 |

根签名为空时两个入口都不调用（两个数保持 0）。

## 落盘日志

写成时（第一行在交翻译库之前，第二行在翻译结束之后）：

```
d3d12_shader_dxil_translate: DXIL program written to <路径>: <字节数> bytes
d3d12_shader_dxil_translate: SPIR-V written to <路径>: <字节数> bytes
```

没有字节、路径装不下、`CreateFileA` 或 `WriteFile` 失败时，对应的一行改为 `not written`，并写出原因。`.spv` 在没有 SPIR-V 时不创建文件。

文件名：

```
d3d12umd-<进程号>-<哈希>.dxil
d3d12umd-<进程号>-<哈希>.spv
```

目录：`RK_D3D12_DUMP_DIR` 非空时取它（相对路径按进程的当前目录解释）；否则路径由 `d3d12_log_side_path` 生成，目录与用户态驱动日志相同，单测可以把这个目录换成临时目录。

## 选项取值

| 结构字段 | 值 |
|---|---|
| `dxil_spv_option_physical_storage_buffer.enable` | 真 |
| `dxil_spv_option_ssbo_alignment.alignment` | 4 |
| `dxil_spv_option_scalar_block_layout.supported` | 真 |
| `dxil_spv_option_scalar_block_layout.supports_per_component_robustness` | 假 |
| `dxil_spv_option_bindless_typed_buffer_offsets.enable` | 真 |
| `dxil_spv_option_bindless_offset_buffer_layout.untyped_offset`、`.typed_offset`、`.stride` | `D3D12_DXIL_BINDING_AUX_LAYOUT_UNTYPED`、`_TYPED`、`_STRIDE` |
| `dxil_spv_option_physical_address_descriptor_indexing.element_stride`、`.element_offset` | `D3D12_DXIL_BINDING_AUX_LAYOUT_STRIDE`、`D3D12_DXIL_BINDING_AUX_LAYOUT_COUNTER` |
| `dxil_spv_option_subgroup_properties.minimum_size`、`.maximum_size` | 16、16 |
| `dxil_spv_option_typed_uav_read_without_format.supported` | 真 |

上表八项恒设。`MIN_PRECISION_NATIVE_16BIT`、`SHADER_I8_DOT` 与 `DENORM_PRESERVE_SUPPORT` 三项按设备能力打开，取值见[16 位与 64 位运算的参考](../../sm6/int64-fp16/reference.md)与 [SM 6.1～6.4 的参考](../../sm6/sm61-64/reference.md)的"翻译选项"。

## 导出

`rk3588gpu_umd12.dll` 的导出是 `OpenAdapter12` 一项。驱动入口不调用 `d3d12_shader_dxil_translate`，链接器不把 `d3d12_shader_dxil.c` 收进 DLL。两个架构的字节数与调用翻译库之前相同，增大为 0。

| 架构 | 字节数 | 增大的字节 |
|---|---|---|
| x64 | 20566528 | 0 |
| ARM64 | 17607680 | 0 |

## 术语

本模块的术语见 [README.md](README.md) 的术语表。
