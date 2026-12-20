# DXBC 翻译接入的接口

上级：[DXBC 翻译接入](README.md)。设计见 [design.md](design.md)，测试见 [testing.md](testing.md)。

四个函数声明在 mesa 的 `src/panfrost/d3d12/d3d12_shader_dxbc.h`，实现在同名的 `.c`。

## `d3d12_shader_dxbc_build`

```
int d3d12_shader_dxbc_build(const struct d3d12_dxil_program *program,
                            const struct d3d12_shader_info *info,
                            void **bytes_out, unsigned *size_out,
                            char *reason, size_t reason_size);
```

把程序的令牌流与着色器对象的两组 DDI 签名条目合成一个临时 DXBC 容器。

| 参数 | 含义 |
|---|---|
| `program` | `d3d12_dxil_program_read` 成功的结果，`bytecode` 须为 DXBC，`token` 指向令牌流 |
| `info` | 同一份代码建成的着色器对象的内容，取 `input_signature`、`input_count`、`output_signature`、`output_count` 与 `hash`；两项条目数可以为 0（计算着色器即如此，仍写 16 字节的空部件） |
| `bytes_out`、`size_out` | 成功时交出容器指针与字节数；失败时置空指针与 0 |
| `reason`、`reason_size` | 失败原因，以 0 结尾；可以为空 |

返回 0 表示成功，-1 表示失败。容器用 `malloc` 分配，调用方用 `d3d12_shader_dxbc_free` 释放。容器的大小上限是 `D3D12_DXBC_CONTAINER_MAX_SIZE`。

失败原因按下面的次序判断，第一个不满足的写出：

| 条件 | 原因串的开头 |
|---|---|
| `bytes_out` 或 `size_out` 为空 | 返回 -1，不写原因 |
| `program` 为空 | `shader container: program=NULL` |
| `program->bytecode` 不是 DXBC | `shader container: the program is not a DXBC token stream`，写出字节码种类与程序版本 |
| `program->token` 为空或 `token_size` 为 0 | `shader container: token=NULL or token_size=0`，写出程序版本 |
| `info` 为空 | `shader container: the shader signatures are not available`，写出令牌流字节数 |
| 条目数非 0 而条目指针为空 | `shader container: signature entries are NULL`，写出两组条目数 |
| 签名部件写不出 | `d3d12_dxbc_signature_write` 的原因 |
| 容器超过上限 | `shader container: container needs <字节数> bytes`，写出上限与令牌流字节数 |
| 分配失败 | `shader container: out of memory for the <字节数>-byte container` |
| 容器写不出 | `d3d12_dxbc_container_write` 的原因 |

## `d3d12_shader_dxbc_free`

```
void d3d12_shader_dxbc_free(void *bytes);
```

释放 `d3d12_shader_dxbc_build` 交出的容器。指针为空时不做任何事。

## `d3d12_shader_dxbc_translate`

```
const char *d3d12_shader_dxbc_translate(
   const struct d3d12_dxil_program *program,
   const struct d3d12_shader_info *info,
   const struct d3d12_root_signature *root_signature,
   struct d3d12_shader_dxil_output *out);
```

把计算阶段的 DXBC 令牌流译成 SPIR-V。与 `d3d12_shader_dxil_translate` 同形，多带着色器对象的内容。成功返回空指针，失败返回 `out->reason`；`out` 为空时返回字面量 `output=NULL`。转换器、选项、根签名设置、四个重映射回调与结果提取都由 `d3d12_shader_dxil.c` 的共用部分做（`d3d12_shader_dxil_translate_dxbc`）。

拒绝条件在共用部分的前置校验里，原因写进 `out->reason`：

| 条件 | 原因串 |
|---|---|
| 程序为空 | `program=NULL` |
| 程序已被拒绝 | `shader code already rejected: <原原因>` |
| 字节码是 DXBC 而 `info` 为空 | `shader signatures are not available for the DXBC token stream` |
| 字节码是 DXBC 而种类不是计算（5） | `compute shader: stage kind=<种类> is not compute (5), version token 0x<版本令牌>` |
| 字节码是 DXIL（交给本入口） | `the shader object holds a DXIL program, the DXBC entry takes DXBC token streams` |
| 推常量超过 64 个双字 | `root signature push_constant_dwords=<个数> exceeds 64` |
| 容器合成失败 | `d3d12_shader_dxbc_build` 的原因 |
| 翻译库解析或转换失败 | 翻译库的第一条错误；没有时报驱动补写的原因 |

## `d3d12_shader_dxbc_translate_gfx`

```
const char *d3d12_shader_dxbc_translate_gfx(
   const struct d3d12_dxil_program *program,
   const struct d3d12_shader_info *info,
   const struct d3d12_root_signature *root_signature,
   bool dual_source_blending,
   unsigned sample_count,
   struct d3d12_shader_dxil_output *out);
```

把顶点或像素阶段的 DXBC 令牌流译成 SPIR-V。与 `d3d12_shader_dxil_translate_gfx` 同形，多带着色器对象的内容。

| 参数 | 含义 |
|---|---|
| `program` | `d3d12_dxil_program_read` 成功的结果，`bytecode` 须为 DXBC |
| `info` | 同一份代码建成的着色器对象的内容，取两组签名条目与 `hash` |
| `root_signature` | 建管线状态时交来的根签名，可以为空 |
| `dual_source_blending` | 混合状态的目标 0 是否用双源混合因子，只对像素阶段起作用 |
| `sample_count` | 光栅器采样数，0 表示不设该选项，只对像素阶段起作用 |
| `out` | 结果：SPIR-V、入口名、阶段、`unsupported` 与失败原因 |

成功返回空指针，失败返回 `out->reason`。成功时 `out->stage` 是程序头的种类（0 像素、1 顶点），工作组三维为 0。顶点输入的位置号回调、选项、根签名设置与结果提取与 DXIL 的图形入口是同一份实现（`d3d12_shader_dxil_translate_dxbc_gfx`）。

在 `d3d12_shader_dxbc_translate` 的拒绝条件之外另有一条：程序种类不是像素（0）与顶点（1）时拒绝，原因是 `graphics shader: stage kind=<种类> is not built by this segment (pixel 0 and vertex 1 only)`，`unsupported` 置真。系统值不在本入口里检查，由图形管线状态在翻译之前调 `d3d12_shader_dxil_check_gfx_sysvals`（[design.md](design.md) 的"DXBC 的系统值检查"）。

## 失败行

DXBC 的失败行与 DXIL 同格式，另写三项。同一阶段只写第一次失败行，其后只计数：

```
d3d12_shader_dxil_translate: <阶段> failed: dxil_spv_result=<码>, hash=<32 位十六进制>, bytecode=DXBC, sm=<主>_<次>, reason=<原因>, translator=<第一条翻译库错误>
```

| 项 | 取值 |
|---|---|
| `bytecode=DXBC` | 字节码种类；DXIL 的行没有这一项 |
| `sm=<主>_<次>` | 令牌流版本令牌的位 7:4 与位 3:0，例如 `sm=5_0`、`sm=5_1` |
| `translator=<第一条错误>` | 翻译库的第一条 ERROR 级日志；翻译库没有报错而由驱动补写原因时是那段原因；缓冲为空时写 `(none)` |

## 落盘开关

`RK_D3D12_DUMP_SHADERS` 恰为 `1` 时，每次翻译把字节写到单测或驱动的工作目录：

| 后缀 | 内容 |
|---|---|
| `<哈希>.dxbc` | 这次合成的容器（DXIL 写 `<哈希>.dxil`，整段程序） |
| `<哈希>.spv` | 译出的 SPIR-V |

容器合成失败时没有字节可写，落盘写一行原因。开关在每次翻译时读，不是启动设备时读。
