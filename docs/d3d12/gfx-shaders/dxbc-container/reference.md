# DXBC 识别与签名合成的接口

上级：[DXBC 容器与签名](README.md)。规则与理由见 [design.md](design.md)。

## 版本令牌

`d3d12TokenizedProgramFormat.hpp` 的编码：高 16 位是种类（`D3D10_SB_TOKENIZED_PROGRAM_TYPE`），位 7:4 是主版本，位 3:0 是次版本。种类 0 像素、1 顶点、2 几何、3 外壳、4 域、5 计算；6 到 12 是状态对象用的种类，13 网格、14 放大、`0xFFF0` 保留。

`SHEX` 与 `SHDR` 按小端读成的 32 位值分别是 `0x58454853` 与 `0x52444853`；SM 5.x 的程序数据在 `SHEX`，SM 4.x 在 `SHDR`。

## `d3d12_dxbc_program_read`

```
const char *d3d12_dxbc_program_read(const void *code, size_t avail,
                                    struct d3d12_dxbc_program *out);
```

`code` 是 `pShaderCode`，`avail` 是从它起连续可读的字节数。成功（返回 `NULL`）时 `out` 里是：

| 字段 | 含义 |
|---|---|
| `bytecode` | 字节码种类：`D3D12_DXBC_BYTECODE_DXIL` 或 `D3D12_DXBC_BYTECODE_DXBC` |
| `kind` | 版本令牌高 16 位 |
| `model_major`、`model_minor` | 版本令牌位 7:4 与位 3:0 |
| `program_version` | 版本令牌（第 1 个双字） |
| `code_size` | 字节码长度：DXBC 为令牌流的字节数，DXIL 为程序头里的长度（第 2 个双字乘 4） |
| `token` | 字节码为 DXBC 时的令牌流起点；DXIL 时为 `NULL` |

`token` 指向调用方的缓冲（直接传入的令牌流，或容器里 `SHEX`/`SHDR` 部分的数据），调用方须保持该缓冲。按 DXIL 分类时位码与 DXIL 版本不在这里读：`d3d12_dxil_program_read` 的结果里另有一位码指针、位码长度与 DXIL 版本。

## `d3d12_dxil_program_read` 的分路

DXBC 令牌流经 `d3d12_dxil_program_read` 接受时，结果里 `bytecode` 为 DXBC、`token` 与 `token_size` 指向令牌流，位码与 DXIL 版本的字段为 0 或空。入口种类与令牌流种类不符时的原因串与 DXIL 相同。

## 签名部件的合成

部件格式与字段映射见 [design.md](design.md) 的"签名部件的合成"。实现在 `d3d12_dxbc_signature.c`，声明在 `d3d12_dxbc_signature.h`。

```
int d3d12_dxbc_signature_write(const D3D12DDIARG_SIGNATURE_ENTRY_0012 *entries,
                               unsigned count, unsigned chunk_fourcc,
                               unsigned kind, unsigned char *buf, size_t cap,
                               struct d3d12_dxbc_signature_result *result);
int d3d12_dxbc_signature_read(const unsigned char *buf, size_t size,
                              struct d3d12_dxbc_sig_entry *entries,
                              unsigned cap, unsigned *count_out,
                              struct d3d12_dxbc_signature_result *result);
```

`d3d12_dxbc_signature_write` 把一组 DDI 条目合成一份部件字节（`chunk_fourcc` 取 `D3D12_ISG1_FOURCC`、`D3D12_OSG1_FOURCC` 或 `D3D12_PSG1_FOURCC`；`kind` 是版本令牌高 16 位的种类，像素输出条目的取名按它分路）。成功返回 0，`result->size` 是部件字节数（含 8 字节部件头）；失败返回 −1，`result->reason` 指向原因串。`count` 为 0 时写出空部件（16 字节）。部件字节的上限是 `D3D12_DXBC_SIGNATURE_MAX_SIZE`（1876 字节：32 条 32 字节条目加名字），调用方按它备缓冲。

`d3d12_dxbc_signature_read` 读回一份部件：标签收 `ISGN`、`OSGN`、`ISG1`、`OSG1`、`PSG1`、`PCSG` 与 `OSG5`，按标签取条目字节数（24 或 32）。成功返回 0，`*count_out` 是条目数；每条条目交出流号、语义号、系统值（部件里的 `D3D_NAME`）、分量类型、寄存器（有符号，−1 表示无寄存器）、掩码双字（位 0～3 声明、位 8～11 使用）、最小精度与名字。名字放不进 32 字节按损坏拒绝。

读回条目的类型：

| 字段 | 含义 |
|---|---|
| `stream` | 流号：旧形式（`ISGN`/`OSGN`/`PCSG`）读成 0 |
| `semantic_index` | 语义号 |
| `system_value` | 部件里的 `D3D_NAME` |
| `component_type` | `D3D10_SB_REGISTER_COMPONENT_TYPE` 的取值 |
| `register_index` | 寄存器号；−1 表示无寄存器（`SV_Depth` 一类） |
| `mask` | 位 0～3 声明掩码，位 8～11 使用掩码 |
| `min_precision` | `D3D11_SB_OPERAND_MIN_PRECISION` 的取值；旧形式读成 0 |
| `name` | 语义名（32 字节缓冲 `D3D12_DXBC_SIGNATURE_NAME_MAX`） |

## 容器的合成

布局与规则见 [design.md](design.md) 的"容器的合成"。实现在 `d3d12_dxbc_container.c`，声明在 `d3d12_dxbc_container.h`（令牌流的操作码、操作数类型与插值模式的常量也在这个头）。

```
int d3d12_dxbc_container_write(const struct d3d12_dxbc_container_build *in,
                               unsigned char *buf, size_t cap,
                               struct d3d12_dxbc_container_result *result);
```

`in` 里是令牌流（`token`、`token_size`）、三组签名部件字节（`input_signature`、`output_signature`、`patch_signature`，`d3d12_dxbc_signature_write` 的产出，部件字节自带部件头；`PSG1` 只有外壳与域阶段才有，其余为 `NULL` 与 0）与 DDI 的 `ShaderCodeHash`（`hash`，16 字节，为 `NULL` 时摘要写 16 个 0）。成功返回 0，`result->size` 是容器总字节数；失败返回 −1，`result->reason` 指向原因串。程序数据部分按令牌流主版本取 `SHEX`（SM 5）或 `SHDR`（SM 4）；部件次序是 `ISG1`、`OSG1`、`PSG1`（有则加）、程序数据。上限 `D3D12_DXBC_CONTAINER_MAX_SIZE`，调用方按它备缓冲。

## 原因串

程序输出使用英文。识别的原因对象是 `shader code`，签名合成的对象是 `shader signature`，容器合成的是 `shader container`。同一原因只由调用方在第一次出现时写入日志。

| 条件 | 原因串中的字段 |
|---|---|
| `pShaderCode` 为空 | `pShaderCode=NULL`，`readable` |
| 容器头或部分表不合法 | `d3d12_shader_code_read_info` 的问题串，以及 `readable`、`size`、`part_count` |
| 容器没有 `DXIL`、`SHEX` 或 `SHDR` 部分 | `part_count` |
| 容器的 `DXIL` 部分不足 8 字节，或声明的长度超过 64 MiB | 部分的字节数或双字数 |
| 令牌流不足 8 字节可读 | `readable` |
| 种类不在 0～5 | `kind`，版本令牌 |
| 主版本不是 4 或 5 | `major version`，版本令牌 |
| 长度小于 2 个双字 | `length`，版本令牌 |
| 长度越出可读范围 | `length` 的双字数与字节数，`readable`，版本令牌 |
| 种类与入口不符（经 `d3d12_dxil_program_read`） | `shader kind`，`entry kind`，`program_version` |

签名合成（对象 `shader signature`，对象是这一组签名条目）：

| 条件 | 原因串中的字段 |
|---|---|
| 部件标签不是 `ISG1`、`OSG1`、`PSG1`（合成） | `chunk fourcc` |
| 缓冲或结果指针为空（合成） | `buffer or result is NULL` |
| 条目数超过 32（合成与读回） | `entry count` |
| 条目数组为空而条目数非 0 | `entry count` |
| 掩码字节高于 `0x0f` | `mask` |
| 分量类型不在 0～3 | `component type` |
| 最小精度不是 0、1、2、4、5 | `min precision` |
| 系统值不在 0～25 与 64～70 | `system value` |
| 部件超出 1876 字节上限，或容量不足 | 需要的字节数，上限或容量 |
| 读回：缓冲、条目数或结果指针为空 | `buffer, count or result is NULL` |
| 读回：标签不是签名部件 | `chunk fourcc` |
| 读回：部件头声明的大小与给定字节数不符 | `declares`，给定字节数 |
| 读回：部件不足 16 字节 | `chunk` 的字节数 |
| 读回：条目数越出部件数据 | `entries`，需要的字节数，`declares` |
| 读回：条目数超过条目缓冲 | `entry count`，缓冲条数 |
| 读回：条目缓冲为空而容量非 0 | `entry buffer is NULL`，容量条数 |
| 读回：名字偏移越出部件 | `name offset`，部件字节数 |
| 读回：名字超过 32 字节或没有结尾 0 | 名字字节数，或 `terminating 0` |

容器合成（对象 `shader container`）：

| 条件 | 原因串中的字段 |
|---|---|
| 令牌流为空 | `token stream is NULL`，`readable` |
| 令牌流不足 8 字节 | `smaller than the 8-byte version token and length`，字节数 |
| 令牌流不是 4 的倍数 | `not a multiple of 4`，字节数 |
| 令牌流超过 64 MiB | `above the` 上限，字节数 |
| 输入或输出签名部件为空 | `signature chunk is NULL`（0 条条目的签名是 16 字节空部件） |
| 签名部件字节数不足 16 或不是 4 的倍数 | `signature chunk is <字节数> bytes`，部件名 |
| `PSG1` 为空却有字节数、有指针却 0 字节 | `patch constant signature chunk` 的状态 |
| 种类不在 0～5 | `kind`，版本令牌 |
| 主版本不是 4 或 5 | `major version`，版本令牌 |
| 容器超出上限或容量不足 | 需要的字节数，上限或容量 |

## 着色器对象

`d3d12_shader.c` 的三个建着色器入口与 `pfnCalcPrivateShaderSize` 收 DXBC 时的行为：

| 项 | 行为 |
|---|---|
| 私有内存 | 对象头、按 8 字节取整的令牌流字节数、两组签名条目（`d3d12_shader_private_size_with_signatures`） |
| 代码副本 | 令牌流整段（容器形式取 `SHEX`/`SHDR` 部分的数据），按 8 字节对齐 |
| 对象头 | 记字节码种类（`bytecode`）、种类与版本令牌；其余字段与 DXIL 相同 |
| 建成行（计算） | `pfnCreateComputeShader: shader <地址> created: cs_5_0 (0x00050050), bytecode=DXBC, <字节数> bytes, hash <32 位十六进制>` |
| 建成行（顶点与像素） | `pfnCreateVertexShader: shader <地址> created: vs_5_0 (0x00010050), bytecode=DXBC, <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>` |

种类不在 0、1、5 之内的令牌流在 `pfnCalcPrivateShaderSize` 写原因并回 0，与 DXIL 程序同一做法（`shader kind=<种类> is not pixel (0), vertex (1) or compute (5)`）。

## 语料

`tests/dxbc/gen_dxbc_corpus.py` 用 fxc 编同目录的 HLSL，生成 `tests/d3d12_dxbc_corpus.h`。手工运行，不进入构建：

```
cd mesa\src\mesa-26.0.8
python -I src\panfrost\d3d12\tests\dxbc\gen_dxbc_corpus.py --fxc <fxc.exe> --out src\panfrost\d3d12\tests\d3d12_dxbc_corpus.h
```

fxc 取 Windows SDK 10.0.26100.0 的 x64 `fxc.exe`。语料十六份（基础四份加像素十二份）：

| 名称 | 容器 | 令牌流 | 签名条目 |
|---|---|---|---|
| `cs_5_0` | 388 字节，版本令牌 `0x00050050` | 32 字节（8 个双字） | 两组都是 0 项 |
| `vs_5_0` | 456 字节，`0x00010050` | 64 字节（16 个双字） | 输入 0 项，输出 1 项（`SV_Position`） |
| `ps_5_0` | 492 字节，`0x00000050` | 64 字节（16 个双字） | 输入 1 项（`SV_Position`），输出 1 项（`SV_Target0`，系统值 0） |
| `vs_5_1` | 456 字节，`0x00010051` | 64 字节（16 个双字） | 输入 0 项，输出 1 项（`SV_Position`） |
| `ps_5_0_interp_linear` | 488 字节，`0x00000050` | 60 字节 | 输入 `TEXCOORD0`，输出 `SV_Target0` |
| `ps_5_0_interp_none` | 488 字节 | 60 字节 | 同上 |
| `ps_5_0_interp_centroid` | 488 字节 | 60 字节 | 同上 |
| `ps_5_0_interp_noperspective` | 488 字节 | 60 字节 | 同上 |
| `ps_5_0_interp_sample` | 488 字节 | 60 字节 | 同上 |
| `ps_5_0_depth` | 484 字节 | 56 字节 | 输入 `SV_Position`，输出寄存器 −1、掩码 x、浮点（OSGN 名 `SV_Depth`） |
| `ps_5_0_depth_ge` | 496 字节 | 56 字节 | 输入 `SV_Position`（centroid），输出寄存器 −1（OSGN 名 `SV_DepthGreaterEqual`） |
| `ps_5_0_depth_le` | 492 字节 | 56 字节 | 输入 `SV_Position`（centroid），输出寄存器 −1（OSGN 名 `SV_DepthLessEqual`） |
| `ps_5_0_coverage` | 468 字节 | 40 字节 | 输入 1 项，输出寄存器 −1、无符号（OSGN 名 `SV_Coverage`） |
| `ps_5_0_stencilref` | 492 字节 | 40 字节 | 输入 1 项，输出寄存器 −1、无符号（OSGN 名 `SV_StencilRef`） |
| `ps_5_0_earlydepth` | 492 字节 | 64 字节 | 输入 `SV_Position`，输出 `SV_Target0` |
| `ps_5_0_res` | 836 字节 | 172 字节（43 个双字） | 输入 `SV_Position`，输出 `SV_Target0` |

每份语料存完整容器与 DDI 形式（令牌流加转成 `D3D12DDIARG_SIGNATURE_ENTRY_0012` 的签名条目）。fxc 10.0.26100.0 对 5.0 与 5.1 都写 `ISGN`/`OSGN` 部件（元素 24 字节，没有流号与最小精度字段，DDI 条目记 0）；`SV_Target` 的系统值是 0（`D3D_NAME` 没有 target 的取值），目标寄存器由 `Register` 区分。像素的插值语料用 `TEXCOORD0` 输入（fxc 的 ISGN 名），修饰符依次是无（线性）、`nointerpolation`、`centroid`、`noperspective`、`sample`；`oDepthGE`/`oDepthLE` 语料的 `SV_Position` 必须带 `centroid`，否则 fxc 拒编（`X8000`：输出 oDepthGE/oDepthLE 时位置输入须是 linear_noperspective_centroid 一类）。`oMask` 与 `oStencilRef` 语料的着色器不读 `SV_Position`，fxc 对不读的输入不写 `dcl_input_ps*` 声明（ISGN 里仍有条目）。`ps_5_0_stencilref` 的容器带 `SFI0` 部分（fxc 对含 `SV_StencilRef` 的程序写特性标志），语料照存；合成容器不放 `SFI0`。

## 测试

三套单测共用 `tests/d3d12_dxbc_corpus.h` 的语料，逐套的用例清单见 [testing.md](testing.md)。

识别由 `d3d12_dxbc_program_test`（单测名 `D12-GSH-DXBC`，套件 `d3d12`）核对，通过时输出：

```
corpus: 16 dxbc entries accepted
token rules: majors 3-6 x kinds 0-15, lengths 0/1/2/3 ok
container rules: SHEX/SHDR/none/DXIL part ok
d3d12_dxbc_program_test: ok
```

签名合成由 `d3d12_dxbc_signature_test`（单测名 `D12-GSH-DXBC (signature)`，套件 `d3d12`）核对：语料的 `ISGN`/`OSGN` 转 DDI 条目后合成 `ISG1`/`OSG1`、读回，与 fxc 原部件对照——基础四份语料逐字段严格相同（规范名规则恰好复现 fxc 对这几份语料的写法），像素十二份按合成的两条规则对照（使用掩码按方向记、专有输出与非系统值条目取近似名，见 design.md）；条目 0、32 与 33 个；系统值 0～25 与 64～70 逐个取值加表外值；取名与语义号；掩码方向、流号、分量类型与最小精度；读回的拒绝路径。通过时输出：

```
corpus: 16 dxbc entries synthesized, fields match fxc
entry counts: 0, 32 accepted, 33 rejected
system values: 0-25 and 64-70 accepted, outside values rejected
naming: pixel targets by register, dedicated by type, RKS with register*4+component
fields: mask direction, streams, component types, precisions ok
read rejects: tag, size, bounds, name offset and terminator ok
d3d12_dxbc_signature_test: ok
```

容器合成由 `d3d12_dxbc_container_test`（单测名 `D12-GSH-DXBC (container)`，套件 `d3d12`）核对：十六份语料的令牌流加 DDI 条目合成容器，交 `dxil_spv_parse_dxil_blob` 解析成功且阶段与入口 `main` 正确，程序数据部件与 fxc 原容器逐字节相同；外壳的 `PSG1` 部件与 NULL 摘要；合成的拒绝路径。通过时输出：

```
corpus: 16 containers synthesized, dxil_spv_parse_dxil_blob ok
patch signature: PSG1 in container, NULL hash zeros ok
container rejects: token, signature chunks, kind, major, capacity ok
d3d12_dxbc_container_test: ok
```

着色器对象收 DXBC 的用例在 `d3d12_shader_test`（`D12-DXIL-CPSO` 套件里），通过时输出含：

```
dxbc objects: 16 corpus entries, entry mismatch, kind 2 rejected
```
