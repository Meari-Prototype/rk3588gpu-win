---
id: D12-DXIL-CPSO
title: 计算管线
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_shader.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_program.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_trace.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_pipeline_test.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
---
# 计算管线

计算管线状态与它引用的着色器对象。

运行时建设备时先建一个空根签名，再用它建一个计算着色器与一个计算管线状态。着色器是 DXIL 程序开头的整段代码，入口名 `cs`，`numthreads(1,1,1)`。开发板上运行时在管线状态建成之后立即销毁着色器对象，因此着色器对象不引用运行时的代码缓冲，管线状态也不引用着色器对象的内存。

着色器对象只校验字节码与入口种类，把代码复制进运行时给的私有内存，再复制两组签名条目，不翻译。两种字节码都收：DXIL 程序整段复制，DXBC 复制令牌流（直接传入的，或容器里 `SHEX`/`SHDR` 部分的数据；[DXBC 容器与签名](../../gfx-shaders/dxbc-container/README.md)）。像素、顶点与计算三种着色器共用一个对象布局与一份校验。管线状态的创建从这份副本出发：先译成 SPIR-V 并判定工作组的上限，再在内部逻辑设备上编成 Mali 二进制，最后判定编译结果的工作组与共享内存上限，对象里只留编译结果与一份摘要。资源覆盖仅在翻译时核对：翻译库为每项资源调用重映射回调，回调核对该项资源有根参数覆盖，并按类别累计资源个数。没有覆盖时回调返回失败，翻译随之失败。两种字节码的着色器都能建出计算管线状态：翻译按字节码种类取入口，DXBC 的令牌流先合成临时容器再交翻译库。翻译由 [DXIL 转 NIR](../dxil-to-nir/README.md) 与 [DXBC 翻译接入](../../gfx-shaders/dxbc-spirv/README.md) 做，编译由 [编译接入](../compile-hook/README.md) 做。字节码的读取与拒绝规则归 [DXIL 容器](../dxil-container/README.md)与 [DXBC 容器与签名](../../gfx-shaders/dxbc-container/README.md)。

## 职责

- 负责：`pfnCalcPrivateShaderSize` 按字节码的种类接受像素、顶点与计算三种着色器（DXIL 程序或 DXBC 令牌流），回答着色器对象的私有内存字节数（对象头、按 8 字节取整的代码字节数、输入与输出两组签名条目的副本）。其余种类写原因并回 0。
- 负责：`pfnCreateVertexShader`、`pfnCreatePixelShader` 与 `pfnCreateComputeShader` 校验字节码与入口种类、复制代码（DXIL 整段、DXBC 令牌流）与两组签名条目、记下根签名句柄、`Flags`、`ShaderCodeHash`、程序版本、种类与字节码种类，写一行建成行（DXBC 多写 `bytecode=DXBC` 与版本令牌），并把存活着色器数加一。
- 负责：拒绝经核心层回调 `pfnSetErrorCb` 交给运行时：字节码被拒绝、入口种类与字节码种类不符时回 `E_INVALIDARG`，`LibraryReference.hLibrary` 非空时回 `E_NOTIMPL`。建着色器没有返回值，这是唯一的报错路径。
- 负责：`pfnDestroyShader` 三种种类共用，把存活着色器数减一；对象没有建成标记时只写原因，不改计数。
- 负责：`pfnCalcPrivatePipelineStateSize` 校验建管线状态的参数并回答私有内存（计算路径为 `sizeof(struct d3d12_pipeline)`，与计算参数无关；有顶点或网格着色器时走图形路径，大小取图形对象，见[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)）；`pfnCreatePipelineState` 按校验、取代码、翻译、工作组上限、编译、编译结果上限的次序建出计算管线状态，翻译按着色器对象的字节码种类取入口（DXIL 用 `d3d12_shader_dxil_translate_caps`，DXBC 用 `d3d12_shader_dxbc_translate`，令牌流先合成临时容器），写一行建成行（含翻译时累计的各类资源个数），并把存活管线状态数加一；`pfnDestroyPipelineState` 把 PanVK 的着色器对象交回后端销毁、把计数减一。
- 负责：计算管线状态的拒绝与返回码：计算与顶点两个着色器句柄都给或三者（计算、顶点、网格与放大）都不给回 `E_INVALIDARG`，只有放大着色器回 `E_INVALIDARG`，只有网格着色器时走图形路径，只有顶点着色器时走图形路径；库引用与计算路径上像素、域、外壳、几何、网格、放大着色器句柄回 `E_NOTIMPL`；`NodeMask`、`Flags`、根签名句柄、翻译失败（含资源映射失败：没有根参数覆盖、越过范围、类别不符）、工作组与共享内存超限回 `E_INVALIDARG`，资源映射失败的日志行以 `pfnCreatePipelineState: translate failed:` 开头，原因串写出类别、种类、空间与寄存器；编译时内存不足回 `E_OUTOFMEMORY`，其余回 `E_FAIL`。两种字节码的着色器都能建成，DXBC 不因字节码种类被拒。
- 负责：按区填表时换着色器的五项与计算管线状态的三项；几何、外壳、域、网格、放大五种建着色器入口由各自的模块实现（网格与放大见[网格与放大着色器](../../advanced/mesh-shaders/README.md)）。
- 不负责：SPIR-V 的生成与 PanVK 一侧的编译细节。归 [DXIL 转 NIR](../dxil-to-nir/README.md) 与 [编译接入](../compile-hook/README.md)。
- 不负责：资源绑定与根签名的布局。归[资源访问降低（计算）](../resource-lowering/README.md) 与[描述符与根签名](../../binding/root-signature/README.md)。
- 不负责：图形阶段的翻译、阶段链接与图形管线状态。归[图形阶段编译](../../gfx-shaders/stage-compile/README.md)（`D12-GSH-COMP`）、[阶段链接与插值](../../gfx-shaders/linkage/README.md)与图形管线状态（`D12-PSO`）；本模块的着色器对象只负责顶点与像素两种着色器的对象与签名副本。
- 不负责：管线库与缓存的管线状态。归`D12-CACH`；`LibraryReference.hLibrary` 非空时本模块拒绝。

步骤与理由见 [design.md](design.md)。接口、日志行与计数见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c` | 着色器对象的五个设备核心表项、程序头与入口种类的校验、私有内存的布局、拒绝与建成行 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader.h` | 着色器对象与内容结构的声明、五个入口与查询函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.c` | 计算管线状态的三个设备核心表项、校验、翻译与编译的接线、上限判定、失败收尾、销毁次序与建成行 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c`、`.h` | 翻译：四个资源回调核对根参数覆盖，并在映射成功时按类别累计资源个数 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_program.h` | 计算阶段的上限纯函数 `d3d12_dxil_program_check_limits` |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.h` | 管线状态对象与摘要结构的声明、三个入口与查询函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | `d3d12_ddi_area_pipelines`：本模块的八项换成实现；几何、外壳、域、网格、放大的入口也已换成实现（归各自的模块） |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_trace.c`、`.h` | 代码两种头的解析与参数行的格式化；详细开关下前 8 次调用写参数全文 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_test.c` | 着色器对象的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_pipeline_test.c` | 计算管线状态的单测 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 源文件登记（父级）与单测登记（`tests/meson.build`） |

## 本目录的文件

- [design.md](design.md)：为什么建着色器时不翻译、两处对象的私有内存布局、两处的校验与拒绝、管线状态的创建次序（翻译、编译与上限）与失败收尾、销毁次序、两项计数、参数日志、设计选择。
- [reference.md](reference.md)：八个入口对照 DDI 的原型与结构、查询函数、返回码、日志行、计数。
- [testing.md](testing.md)：两个用例的输入与核对、改动的编译单元、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[描述符与根签名](../../binding/README.md)（`D12-BIND`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）、[绑定层级 3 与着色器模型 6.x](../../sm6/README.md)（`D12-SM6`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 着色器对象 | 运行时给的私有内存里的一个对象：对象头、代码副本与两组签名条目的副本。三个建着色器入口之一建，`pfnDestroyShader` 拆 |
| 管线状态对象 | 运行时给的私有内存里的一个对象：对象头里有编译结果的不透明指针与一份摘要。`pfnCreatePipelineState` 建，`pfnDestroyPipelineState` 拆 |
| PanVK 着色器对象 | 内部逻辑设备上编出的 Mali 二进制，由 PanVK 一侧分配（持有该设备上的 GPU 内存）。前端只存不透明指针，拆管线状态时交回后端 |
| 程序头 | DXIL 程序开头的 8 字节加 16 字节位码头：程序版本、以双字计的长度、`DXIL`、DXIL 版本、位码偏移与大小 |
| 代码副本 | 着色器对象头之后的整段代码，按 8 字节对齐。不是运行时的 `pShaderCode` |
| 库引用 | 参数结构的 `LibraryReference.hLibrary`。非空表示代码取自管线库，本驱动不支持 |
