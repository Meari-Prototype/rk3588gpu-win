---
id: D12-GSH-DXBC
title: DXBC 容器与签名
paths:
  - mesa:src/panfrost/d3d12/d3d12_dxbc_program.h
  - mesa:src/panfrost/d3d12/d3d12_dxbc_signature.c
  - mesa:src/panfrost/d3d12/d3d12_dxbc_container.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_program.h
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/tests/dxbc/gen_dxbc_corpus.py
  - mesa:src/panfrost/d3d12/tests/d3d12_dxbc_corpus.h
  - mesa:src/panfrost/d3d12/tests/d3d12_dxbc_program_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxbc_signature_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxbc_container_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_test.c
---
# DXBC 容器与签名

SM 4/5 令牌流与 DXBC 容器的识别、DXBC 着色器进着色器对象、由 DDI 签名条目合成签名部件（`ISG1`、`OSG1`、`PSG1`），以及翻译前合成临时 DXBC 容器。翻译入口不属本模块，见 [DXBC 翻译接入](../dxbc-spirv/README.md)（`D12-GSH-DBSPV`）。

- 代码在 mesa 的 `src/panfrost/d3d12/d3d12_dxbc_program.h`（识别的纯函数）、`d3d12_dxbc_signature.c`、`.h`（签名部件的合成）、`d3d12_dxbc_container.c`、`.h`（容器的合成）、`d3d12_dxil_program.h`（两种程序头的分路）与 `d3d12_shader.c`（着色器对象收 DXBC）。

DXBC 令牌流：SM 4/5 着色器的令牌序列，第 1 个双字是版本令牌，第 2 个双字是以双字计的长度。fxc 对 SM 5.x 的输出把它装在容器的 `SHEX` 部分（SM 4.x 在 `SHDR` 部分）。

DXBC 容器：以 `DXBC` 开头的容器。运行时交来 DXBC 时，程序数据在 `SHEX` 或 `SHDR` 部分，签名在 `ISGN`/`OSGN`（SM 5.0 与 5.1）或 `ISG1`/`OSG1` 部件里；DDI 的签名条目不带语义名，容器合成的规则见[设计](design.md)。

## 职责

- 负责：识别三种形式并交出字节码种类（DXIL、DXBC）、种类、版本与长度：第三双字为 `DXIL` 的程序头、可读字节数不少于 8 的令牌流，以及 DXBC 容器（有 `DXIL` 部分时按 DXIL 分类，没有 `DXIL` 部分而有 `SHEX` 或 `SHDR` 部分时取其中的令牌流）。识别的纯函数不写日志，原因串交给调用方。
- 负责：着色器对象收 DXBC。`pfnCalcPrivateShaderSize` 与三个建着色器入口接受 DXBC 令牌流（直接传入的，或容器里 `SHEX`/`SHDR` 部分的数据），复制令牌流与两组签名条目，对象记字节码种类与版本令牌，建成行写出 `bytecode=DXBC`。
- 负责：识别的拒绝。主版本不是 4 或 5、种类不在 0～5、长度小于 2 个双字或越出可读范围、容器里三种部分都没有、令牌流读不全，都写原因拒绝；入口种类与令牌流的种类不符同样拒绝。
- 负责：签名部件的合成。`d3d12_dxbc_signature_write` 把一组 DDI 签名条目合成一份 `ISG1`、`OSG1` 或 `PSG1` 部件字节（字段的映射、语义名与语义号的规则见[设计](design.md)的"签名部件的合成"），`d3d12_dxbc_signature_read` 读回（含 fxc 的旧形式 `ISGN`/`OSGN`/`PCSG`）。条目数上限 32、掩码、分量类型、最小精度与系统值的表外取值写原因拒绝。
- 负责：容器的合成。`d3d12_dxbc_container_write` 把令牌流与三组签名部件装进一个临时 DXBC 容器（头里的摘要写 DDI 的 `ShaderCodeHash`，翻译库解析时不核摘要，[设计](design.md)的"容器的合成"），交翻译库的 DXBC 入口。
- 不负责：位码与着色器模型 6.0 的核对。DXIL 的读法与拒绝归 [DXIL 容器](../../shaders/dxil-container/README.md)（`D12-DXIL-CONT`），本模块只做两种程序头的分类。
- 不负责：DXBC 的翻译。运行时交来的容器在翻译时重新合成（由 DDI 签名合成签名部件），交翻译库的 DXBC 入口；这一部分与翻译共用转换器的做法归[DXBC 翻译接入](../dxbc-spirv/README.md)（`D12-GSH-DBSPV`）与 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)。
- 不负责：DXBC 着色器建管线状态。着色器对象收下 DXBC 之后，计算与图形管线状态的翻译入口接上之前，建管线状态写原因回 `E_NOTIMPL`（[计算管线](../../shaders/compute-pso/README.md)与[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)）。
- 限制：开发板上运行时在核心级与 `11_0` 普通级设备上都把 SM 5.x 转成 DXIL 再交，本模块的识别与容器合成在开发板上没有被调到（[platform.md](platform.md)）。识别对令牌流与容器两种形式都收，由主机单测覆盖。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_dxbc_program.h` | 识别的纯函数 `d3d12_dxbc_program_read`：版本令牌、长度、`SHEX`/`SHDR` 部分与字节码种类 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxbc_signature.c`、`.h` | 签名部件的合成：`d3d12_dxbc_signature_write` 与 `d3d12_dxbc_signature_read` |
| mesa 的 `src/panfrost/d3d12/d3d12_dxbc_container.c`、`.h` | 容器的合成 `d3d12_dxbc_container_write` |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_program.h` | 两种程序头的分路：只有令牌流与容器里没有 `DXIL` 部分时交给识别，DXIL 的读法不变 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c`、`.h` | 着色器对象收 DXBC：私有大小按令牌流与签名条目回答、令牌流整段复制、建成行带 `bytecode=` |
| mesa 的 `src/panfrost/d3d12/tests/dxbc/` | 语料的 HLSL 与生成脚本 `gen_dxbc_corpus.py`（fxc 编出，参数 `--fxc`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxbc_corpus.h` | 单测用的语料：完整容器与 DDI 形式（令牌流加 `D3D12DDIARG_SIGNATURE_ENTRY_0012` 签名条目） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxbc_program_test.c` | 识别的单测（套件 `d3d12`，名称 `D12-GSH-DXBC`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxbc_signature_test.c` | 签名部件合成的单测（名称 `D12-GSH-DXBC (signature)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxbc_container_test.c` | 容器合成的单测（名称 `D12-GSH-DXBC (container)`，链接翻译库） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_test.c` | 着色器对象收 DXBC 的用例（`D12-DXIL-CPSO` 套件里的第 9 组） |

## 本目录的文件

- [design.md](design.md)：三种形式的识别规则、与 DXIL 读法的分路、着色器对象收 DXBC、签名部件的合成（部件格式、字段映射、语义名、查证三小条）、容器的合成与运行时交来形式的现状。
- [reference.md](reference.md)：版本令牌、函数、结果字段、原因串与语料。
- [testing.md](testing.md)：三套单测的用例清单与语料的生成。
- [platform.md](platform.md)：运行时交来的 DXBC 字节码形式与开发板实测（运行时代转 DXIL）。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
<!-- docs-tree:deps:end -->
