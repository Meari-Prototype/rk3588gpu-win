# DXBC 容器与签名的测试

上级：[DXBC 容器与签名](README.md)。

本模块的单测是三套，共用一份语料 `mesa 的 src/panfrost/d3d12/tests/d3d12_dxbc_corpus.h`（生成脚本 `tests/dxbc/gen_dxbc_corpus.py`，来历与逐份的形状见 [reference.md](reference.md) 的"语料"）。三套的名称、被测函数与用例如下；通过时输出的原文也见 [reference.md](reference.md) 的"测试"。

| 单测（套件 `d3d12`） | 被测代码 | 覆盖 |
|---|---|---|
| `D12-GSH-DXBC` | `d3d12_dxbc_program.h`、`d3d12_dxil_program.h` 的分路 | 识别 |
| `D12-GSH-DXBC (signature)` | `d3d12_dxbc_signature.c` | 签名部件的合成与读回 |
| `D12-GSH-DXBC (container)` | `d3d12_dxbc_container.c` | 容器的合成 |

着色器对象收 DXBC 的用例在 `d3d12_shader_test`（`D12-DXIL-CPSO` 套件里，[计算管线](../../shaders/compute-pso/testing.md) 的单测表）；翻译一侧的用例归 [DXBC 翻译](../dxbc-spirv/README.md)。

## 语料的生成

语料由 fxc 手工生成（不进入构建），命令与核对见 [reference.md](reference.md) 的"语料"。生成脚本对每份语料核对：容器总大小与文件长度相同、令牌流的版本令牌与目标着色器模型相同、签名条目的个数与各字段符合脚本里的预期表（`EXPECTED_SIGNATURES`）——语料变了而预期没改时脚本报错。

## 识别（`D12-GSH-DXBC`）

三组用例：

1. 语料的两种形式：十六份语料的 DDI 形式（令牌流）与 fxc 的完整容器，`d3d12_dxbc_program_read` 与 `d3d12_dxil_program_read` 都交出字节码种类 DXBC、种类、版本与令牌流长度；容器里取出的令牌流与语料保存的字节相同；入口种类不符按同一条原因串拒绝；哈希在 DXBC 路径上同样复制。
2. 令牌流的规则：主版本 3～6 与种类 0～15 的全组合（收 4、5 与 0～5，其余拒绝）、种类 `0xFFF0`、长度 0、1、2 与越界、可读字节不足 8；经 `d3d12_dxil_program_read` 时可读字节不足 12 仍按头不完整拒绝（原因串不变）。
3. 容器的规则：`SHEX` 部分装合法令牌流时收下，装主版本 6 的令牌流时拒绝；令牌流长度越出部分数据时拒绝；三种部分都没有时拒绝；`DXIL` 部分按 DXIL 分类；容器头不完整时按容器头拒绝。

## 签名部件的合成（`D12-GSH-DXBC (signature)`）

六组用例：

1. 语料对照：每份语料的 `ISGN`/`OSGN` 部件（24 字节条目）逐字段解出，与 DDI 条目合成 `ISG1`/`OSG1`、读回后对照。基础四份语料（cs_5_0、vs_5_0、ps_5_0、vs_5_1）严格对照——流号、语义号、系统值、分量类型、寄存器、掩码双字（含使用掩码半字节）、最小精度与名字都相同，规范名规则恰好复现 fxc 对这几份语料的写法。像素十二份按合成规则对照——使用掩码半字节按方向记（输入 = 声明、输出 = 声明之外；fxc 对只读部分分量的输入记实际读取的分量，例如 `ps_5_0_depth` 的 `SV_Position` 只读 x，fxc 记 `0x010f`，合成记 `0x0f0f`），名字取近似值（专有输出寄存器 −1 的浮点记 `SV_Depth`、无符号记 `SV_Coverage`，非系统值条目记 `RKS`；fxc 记的 `SV_DepthGreaterEqual`、`SV_StencilRef`、`TEXCOORD` 一类名字 DDI 带不来）。fxc 的原部件（24 字节条目的读回分支）也直接读回，与解出结果逐字段相同。
2. 条目数：0 个（空部件，cs_5_0 的两组签名就是 0 项）、32 个收下；33 个拒绝，读回遇到 33 条同样拒绝。
3. 系统值逐个取值：`D3D10_SB_NAME` 的 0～25 与 64～70 每个取值各合成一条，部件系统值与规范名按换算表核对（细分因子 11～22 换成 6 个组值，其余同值）；表外取值（26～63、71、`0xFFFFFFFF`）拒绝并写原因。
4. 取名与语义号：像素输出签名的 UNDEFINED 条目按寄存器取名（`SV_Target` 语义号 = 寄存器；寄存器 −1 的浮点 x 记 `SV_Depth`、无符号 x 记 `SV_Coverage`）；其余非系统值条目取 `RKS`，语义号 = 寄存器 × 4 + 最低分量；同名系统值条目的语义号按出现次序。
5. 掩码方向：输入侧使用掩码 = 声明掩码，输出侧 = 声明之外（fxc 两侧的含义）；分量类型 0～3 与最小精度 0、1、2、4、5 每个取值收下，表外取值（分量类型 4～9、最小精度 3 与 6+）拒绝；掩码字节高于 `0x0f` 拒绝。
6. 读回的拒绝路径：标签不是签名部件、部件头的大小与给定不符、条目数越出数据、名字偏移越界、名字没有结尾 0、缓冲不足 16 字节、条目缓冲为空而容量非 0。

## 容器的合成（`D12-GSH-DXBC (container)`）

三组用例：

1. 语料合成容器：十六份语料各自把令牌流加两组 DDI 条目（经 `d3d12_dxbc_signature_write` 合成 `ISG1`/`OSG1`）装进容器，交翻译库的 DXBC 入口 `dxil_spv_parse_dxil_blob` 解析成功，阶段正确（像素 0→PIXEL、顶点 1→VERTEX、计算 5→COMPUTE，来自令牌流的种类）且入口名是 `main`；容器里的程序数据部件与 fxc 原容器的 `SHEX` 部件逐字节相同；合成容器经 `d3d12_dxbc_program_read` 认回 DXBC，令牌流与语料相同；头里的摘要与 DDI 给的 `ShaderCodeHash` 相同；版本 1.0、部件数 3；容量恰好够写一次成功、少一字节拒绝。
2. 外壳的 `PSG1`：用种类 3 合成的 `PSG1` 部件进容器（部件数 4），读回字段与输入相同；hash 为 NULL 时头里的摘要写 16 个 0。
3. 合成容器的拒绝：令牌流为空、不足 8 字节、不是 4 的倍数、超过 64 MiB；输入或输出签名为空、部件字节数不足 16 或不是 4 的倍数；`PSG1` 为空却有字节数、有指针却 0 字节、字节数不是 4 的倍数；种类 6 以上、主版本 3 与 6；容量不足；`in` 与 `result` 为空指针返回 −1。

## 运行

单测随驱动一起构建（`mesa\build\d12-dxil-x64`）。单独运行三套：

```
cd mesa\build\d12-dxil-x64
src\panfrost\d3d12\tests\d3d12_dxbc_program_test.exe
src\panfrost\d3d12\tests\d3d12_dxbc_signature_test.exe
src\panfrost\d3d12\tests\d3d12_dxbc_container_test.exe
```

随构建运行的整表（`meson test`，套件 `d3d12`）见[单测框架](../../testing/unit-harness/README.md)。`d3d12_dxbc_container_test` 链接翻译库（C++），在构建目录里随 `meson test` 运行，与 `D12-DXIL-NIR` 同一链接方式。
