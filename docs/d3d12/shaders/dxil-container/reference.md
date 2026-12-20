# DXIL 程序头的接口

上级：[DXIL 容器](README.md)。读取步骤见 [design.md](design.md)。

## 程序头

DXIL 程序从程序头开始，共 24 字节。其后是位码。位码偏移从第 8 字节的位码头起算。位码的绝对位置是 8 加该偏移。

| 偏移 | 字节数 | 字段 |
|---|---|---|
| 0 | 4 | 程序版本 |
| 4 | 4 | 以双字计的长度。乘 4 是程序字节数 |
| 8 | 4 | FourCC，小端值为 `0x4C495844`（`DXIL`） |
| 12 | 4 | DXIL 版本。开发板实测与 `dxc` 写出的值是 `0x100` |
| 16 | 4 | 位码偏移，从第 8 字节起算 |
| 20 | 4 | 位码字节数 |

位码的前 4 字节须为 `0x42`、`0x43`、`0xC0`、`0xDE`（`BC` `C0` `DE`）。

开发板实测的内部计算着色器：程序版本 `0x00050060`，212 个双字（848 字节），DXIL 版本 `0x100`，位码偏移 16，位码 824 字节。

DXBC 容器的前 32 字节是头：4 字节 `DXBC`、16 字节摘要、2 字节主版本、2 字节次版本、4 字节总大小、4 字节部分数。其后每个部分一个 4 字节偏移。部分的前 8 字节是 4 字节 FourCC 与 4 字节数据大小。名为 `DXIL` 的部分，其数据是上面的程序。

## 程序版本

解码按头文件的宏，不按文件前部注释里的 8 位主次版本。注释写次版本占低 8 位、主版本占其上一字节。宏把主版本放在位 7 至 4，次版本放在位 3 至 0 [SDK: um/d3d12TokenizedProgramFormat.hpp:56-60]、[SDK: um/d3d12TokenizedProgramFormat.hpp:89-96]。

| 位 | 含义 |
|---|---|
| 31 至 16 | 类型 |
| 15 至 8 | 宏不使用。不为 0 时，低 16 位大于 `0x0069`，程序被拒绝 |
| 7 至 4 | 主版本 |
| 3 至 0 | 次版本 |

`0x00050060` 的高 16 位是 5，低 16 位是 `0x0060`，即计算着色器 6.0。主版本 6，次版本 0。

接受低 16 位在 `0x0060`～`0x0069` 之内（6.0～6.9）。5.1 的低 16 位是 `0x0051`，6.10 是 `0x006a`。这两档都拒绝。

DXIL 版本不参与这次比较。结果里仍有该字段。

## 类型

数值与 `D3D10_SB_TOKENIZED_PROGRAM_TYPE` 相同 [SDK: um/d3d12TokenizedProgramFormat.hpp:63-80]。

| 值 | 类型 |
|---|---|
| 0 | 像素 |
| 1 | 顶点 |
| 2 | 几何 |
| 3 | 外壳 |
| 4 | 域 |
| 5 | 计算 |
| 13 | 网格 |
| 14 | 放大 |
| `0xFFF0` | 头文件里的 `D3D11_SB_RESERVED0` |
| `0xFFFF` | 头文件的枚举里没有这一取值 |

调用方传入入口要求的类型。计算入口传入 5。高 16 位与该值不同则拒绝。6 至 12 是光线追踪状态对象用的类型，本函数不单列；计算入口同样拒绝它们。

## 函数

`d3d12_dxil_program_read(code, avail, entry_kind, shader_code_hash, out)`

| 参数 | 含义 |
|---|---|
| `code` | `pShaderCode`。空指针则拒绝 |
| `avail` | 从 `code` 起连续可读的字节数。调用方给出，本函数不探测内存 |
| `entry_kind` | 入口要求的类型 |
| `shader_code_hash` | 16 字节。对应 `D3D12DDI_SHADERCACHE_HASH` [SDK: um/d3d12umddi.h:4243-4246]。空指针则拒绝 |
| `out` | 结果。不可为空 |

成功返回 `NULL`，`out->reason` 也为 `NULL`。失败返回 `out->reason`。

| 结果字段 | 含义 |
|---|---|
| `kind` | 类型，即程序版本的高 16 位 |
| `model_major`、`model_minor` | 位 7 至 4、位 3 至 0 |
| `program_version` | 程序头第 1 个双字 |
| `dxil_version` | 程序头的 DXIL 版本 |
| `bitcode` | 位码指针，指向调用方的缓冲 |
| `bitcode_size` | 位码字节数 |
| `bitcode_offset` | 从第 8 字节起算的偏移 |
| `hash` | 复制的 16 字节。哈希指针为空时保持 0 |
| `reason` | 失败时指向 `reason_text`，成功时为 `NULL` |

开发板实测的哈希 16 字节依次为 `0x29`、`0xa4`、`0x31`、`0x27`、`0x07`、`0xfb`、`0x6d`、`0x52`、`0x26`、`0x02`、`0x25`、`0xae`、`0x95`、`0x00`、`0x6a`、`0xf0`。

## 原因串

程序输出使用英文。对象是 `shader code`。同一原因只由调用方在第一次出现时写入日志。

| 条件 | 原因串中的字段 |
|---|---|
| `pShaderCode` 为空 | `pShaderCode=NULL`，`readable` |
| 哈希指针为空 | `ShaderCodeHash=NULL` |
| 程序头或长度不合法 | `d3d12_shader_code_read_info` 的问题串，以及 `readable`、`program_version`、`size_in_dwords`、`size` |
| 容器没有 `DXIL`、`SHEX` 或 `SHDR` 部分 | `part_count`（原因串由 [DXBC 容器与签名](../../gfx-shaders/dxbc-container/reference.md)给出） |
| 只有令牌流（交给 DXBC 读法） | 原因串见 [DXBC 容器与签名](../../gfx-shaders/dxbc-container/reference.md)：种类、主版本或长度 |
| 类型与入口不符 | `shader kind`，`entry kind`，`program_version` |
| 着色器模型不在 6.0～6.9 之内 | `shader model` 的主次版本，`low16`，`program_version`（原因串含 `is outside 6.0 to 6.9`） |
| 位码不是 `BC` `C0` `DE` | `bitcode_offset`，`bitcode_size`，`first4`（不足 4 字节时为 `absent`） |

## 资源个数

资源个数不由本模块的函数给出，而是翻译结果 `struct d3d12_shader_dxil_output`（`d3d12_shader_dxil.h`）里的五项，由翻译时的四个重映射回调在映射成功时累计：

| 结果字段 | 含义 |
|---|---|
| `srv` | SRV 的个数 |
| `uav` | UAV 的个数 |
| `cbv` | 常量缓冲的个数 |
| `sampler` | 采样器的个数（表内采样器与静态采样器） |
| `uav_counter` | 带计数器的 UAV 个数，已计入 `uav` |

翻译失败时五项都为 0。

## 计算阶段的上限

`d3d12_dxil_program_check_limits(x, y, z, shared_bytes, out)`

| 参数 | 含义 |
|---|---|
| `x`、`y`、`z` | 工作组的三个维度 |
| `shared_bytes` | 共享内存字节数。0 表示还没有编译结果，只判工作组 |
| `out` | 结果。不可为空 |

成功返回 `NULL`，`out->reason` 也为 `NULL`。失败返回 `out->reason`。

| 结果字段 | 含义 |
|---|---|
| `workgroup[3]` | 三个维度，原样回填 |
| `threads` | 三个维度的乘积；超过 32 位时记 `0xffffffff` |
| `shared_bytes` | 共享内存字节数 |
| `reason` | 失败时指向 `reason_text`，成功时为 `NULL` |

上限的取值：

| 宏 | 值 | 含义 |
|---|---|---|
| `D3D12_DXIL_MAX_WORKGROUP_X` | 1024 | 工作组的 X [SDK: um/d3d12.h:774-780] |
| `D3D12_DXIL_MAX_WORKGROUP_Y` | 1024 | 工作组的 Y |
| `D3D12_DXIL_MAX_WORKGROUP_Z` | 64 | 工作组的 Z |
| `D3D12_DXIL_MAX_THREADS` | 1024 | 每组线程数。PanVK 取 kmod 的 `max_threads_per_wg`，G610 为 1024 [SDK: um/d3d12.h:750] |
| `D3D12_DXIL_MAX_SHARED_BYTES` | 32768 | 共享内存字节数。D3D12 是 8192 个双字 [SDK: um/d3d12.h:1063] |

原因串的写法：

| 条件 | 原因串 |
|---|---|
| X 越限 | `compute shader limits: workgroup x=<取值> exceeds 1024, workgroup <x>x<y>x<z>, threads=<乘积>, shared=<字节数> bytes` |
| Y、Z 越限 | 同上，字段换成 `y` 与 1024、`z` 与 64 |
| 乘积越限 | `compute shader limits: workgroup <x>x<y>x<z> is <乘积> threads, which exceeds 1024 threads per group, shared=<字节数> bytes` |
| 共享内存越限 | `compute shader limits: shared memory <字节数> bytes exceeds 32768 bytes, workgroup <x>x<y>x<z>, threads=<乘积>` |
