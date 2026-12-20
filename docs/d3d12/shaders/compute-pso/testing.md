# 计算管线的测试

上级：[计算管线](README.md)。步骤与理由见 [design.md](design.md)。

两个用例，套件都是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-DXIL-CPSO` | `d3d12_shader_test` | 着色器对象：`d3d12_shader.c` 与 `d3d12_pipeline_area.c` |
| `D12-DXIL-CPSO (pipeline state)` | `d3d12_pipeline_test` | 计算管线状态：`d3d12_pipeline.c` 与 `d3d12_pipeline_area.c` |

两个用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行分别是：

```
d3d12_shader_test: PASS (0 checks failed)
d3d12_pipeline_test: PASS (0 checks failed)
```

退出码非 0 表示失败。参数日志的格式由 `D12-LOAD-DDI (trace)` 用例核对，见[函数表的测试](../../loading/ddi-tables/testing.md)。

## 设备

### 着色器对象的用例

用例不经模拟运行时的适配器与设备创建路径，只取它的核心层回调表。设备对象在用例里就地构造，只填着色器模块读的两项：运行时设备句柄与核心层回调表（取自 `d3d12_fake_rt.c`）。模拟的运行时的 `pfnSetErrorCb` 把每次收到的错误码按次序记下，用例核对拒绝的码。

着色器的私有内存由用例自备：一块 8 字节对齐的静态缓冲。日志经 `d3d12_log_set_sink` 换成收集钩子，不写真实日志文件。

### 计算管线状态的用例

管线状态的创建要调设备后端表的编译入口，因此设备经假后端建出：`d3d12_fake_backend_install` 装表，`d3d12_device_create` 按五步建出设备对象，编译入口交回固定取值（二进制 4096 字节、工作组 8×8×1、共享内存 1024 字节、着色器对象一个哨兵指针）。`d3d12_fake_backend_set_shader_compile_result` 换掉编译交回的工作组与共享内存，用于在管线状态层触发上限拒绝；`d3d12_fake_backend_reset` 恢复缺省取值。根签名用 `d3d12_root_signature_create` 建出开发板实测的空签名（1.2 版、0 个参数、0 个静态采样器、`Flags=0`、`NodeMask=1`）。翻译走真的翻译库，建成行的 `translate` 一项是真实耗时。

假后端把编译成功的 PanVK 着色器记进设备的存活着色器计数（真后端记的是 D3D12 着色器对象）。用例因此在一处写成"着色器对象一笔，假后端替编译结果记的一笔"两项，拆完之后都归零。

## 输入

### 着色器对象

| 用例 | 输入 | 核对 |
|---|---|---|
| 开发板实测的参数与 cs_empty | 语料里自编的 `cs_empty`（888 字节 DXIL 程序，程序版本 `0x00050060`）。根签名 `0000028087172A90`、着色器 `0000028087194840`、`ShaderCodeHash` 从 `0x29` 到 `0xf0`、`IOSignatures` 非空、`Flags=0x0`、`LibraryReference.hLibrary=NULL`、`PipelineIndex=0`（开发板实测） | 私有内存 = `d3d12_shader_private_size(888)`，是 8 的倍数且比代码大至少 8 字节；建成行原文；对象里代码 888 字节、程序版本 `0x00050060`、根签名与哈希；代码副本不等于运行时的缓冲，改写缓冲后副本不变；存活着色器 0→1→0 |
| 开发板实测的内部顶点着色器 | `vs_6_0` 程序版本 `0x00010060`、程序头 1064 字节、位码 1040 字节、`ShaderCodeHash` `d4d971d33763af7a2354fa0e1614dc04`、`IOSignatures` 的 `in=0 out=1`；输出条目 `SV_Position`（系统值 1、寄存器 0、掩码 `0xf`、分量类型 3、最小精度 0）（开发板实测） | 私有内存 = `d3d12_shader_private_size_with_signatures(1064, 0, 1)`，比只有代码时多一组条目；建成行 `vs_6_0 (0x00010060)`、1064 bytes、`in=0 out=1`；对象里的种类 1、程序版本、代码副本；输出条目逐字段等于开发板实测值，且改写运行时的签名数组后副本不变 |
| 顶点对象带一组输入签名 | 程序头同上，`in=1 out=0`，输入条目取设想值（系统值 0、寄存器 1、掩码 `0x7`、分量类型 3） | 私有内存 = `d3d12_shader_private_size_with_signatures(1064, 1, 0)`；输入条目复制进对象，输出组为空 |
| 像素对象 | `ps_6_0` 程序版本 `0x00000060`、两份签名都是 0 项（设想值，开发板未送像素着色器） | 私有内存 = `d3d12_shader_private_size(1064)`；建成行 `ps_6_0 (0x00000060)`、`in=0 out=0`；种类 0 |
| 入口种类不符 | 顶点程序交 `pfnCreatePixelShader`、计算程序交 `pfnCreateVertexShader` | 私有内存仍按程序头回答；`pfnSetErrorCb` 收到 `E_INVALIDARG`；原因串写两个种类与程序版本；计数不变 |
| 几何程序 | `gs_6_0` 程序版本 `0x00020060` 交 `pfnCalcPrivateShaderSize` | 回 0；日志 `shader kind=2 is not pixel (0), vertex (1) or compute (5)` |
| 空指针 | `pShaderCode=NULL` | 私有内存 0；`pfnSetErrorCb` 收到 `E_INVALIDARG`；日志 `pShaderCode is NULL`；计数不变 |
| 长度 | 程序头的长度字段是 5 个双字（20 字节，小于 24 字节的头） | 同上，日志 `program size is smaller than the 24-byte header` |
| 类型 | 顶点着色器 6.0（`0x00010060`）交给计算入口 | 私有内存按程序头的种类回答（848 字节）；`pfnCreateComputeShader` 仍回 `E_INVALIDARG`，日志 `shader kind=1 does not match entry kind=5` |
| 着色器模型 | 计算 5.1（`0x00050051`） | 私有内存 0；日志 `shader model 5.1` |
| 位码魔数 | 位码首字节改成 `X` | 同上，日志 `bitcode magic is not BC C0DE` |
| 库引用 | 程序合法，`LibraryReference.hLibrary` 非空、`PipelineIndex=7` | 私有内存仍然回答；`pfnSetErrorCb` 收到 `E_NOTIMPL`（0x80004001）；日志写出库句柄与序号；计数不变；随后销毁该句柄只写原因 |
| 取整 | 合成程序 849 与 852 字节 | 849 字节多 8 字节；852 与 856 字节同档；0 字节也放得下对象头 |
| 着色器 Flags | `Flags=0x3` | 建成；日志一行 `known flags are 0x1 shader tracing and 0x2 disable optimization` |
| 计数 | 两个对象依次建、拆 | 存活着色器 0→2→1→0；销毁全零的对象只写 `no created marker` |
| DXBC 语料的四份对象 | tests/dxbc 语料（fxc 编出）的 DDI 形式：cs_5_0 走计算入口、vs_5_0 与 vs_5_1 走顶点入口、ps_5_0 走像素入口，签名条目用语料保存的（ps 输入 `SV_Position`、输出系统值 0 的 `SV_Target0`） | 私有内存 = `d3d12_shader_private_size_with_signatures(令牌流字节数, in, out)`；建成行含 `bytecode=DXBC` 与版本令牌（如 `cs_5_0 (0x00050050)`）；对象记字节码种类 DXBC、令牌流整段复制（改写缓冲后副本不变）、两组条目逐项复制；拆后计数归零 |
| DXBC 入口种类不符 | vs_5_1 的令牌流交 `pfnCreateComputeShader` | 私有内存按令牌流回答；`pfnSetErrorCb` 收到 `E_INVALIDARG`；日志 `shader kind=1 does not match entry kind=5` |
| DXBC 种类不在 0、1、5 | 几何（种类 2、版本 `0x00020050`）的令牌流交 `pfnCalcPrivateShaderSize` | 回 0；日志 `shader kind=2 is not pixel (0), vertex (1) or compute (5)` |

合成程序按 DXIL 程序头的格式构造：程序版本 `0x00050060`、`0x00010060` 或 `0x00000060` 等、以双字计的长度、`DXIL`、DXIL 版本 `0x100`、位码偏移 16、位码以 `BC` `C0` `DE` 开头。顶点与像素用例的签名条目按 `D3D12DDIARG_SIGNATURE_ENTRY_0012` 就地构造，字段顺序与 WDK 头相同。

### 计算管线状态

建管线状态的参数取开发板实测值（`42-umd-arm64.log` 第 39～40 行）：`hComputeShader` 非空，其余五个着色器、混合、光栅化、深度模板、元素布局、网格与放大着色器的句柄都为 NULL；`SampleMask=0xffffffff`、`IBStripCutValue=0`、`PrimitiveTopologyType=0`、`NumRenderTargets=0`、`RTVFormats` 全 0、`DSVFormat=0`、`SampleDesc=1/0`、`NodeMask=0x1`、`LibraryReference.hLibrary=NULL`、`PipelineIndex=0`、`ViewInstanceCount=0`、`Flags=0x0`。

| 用例 | 输入 | 核对 |
|---|---|---|
| 开发板实测的管线状态 | 上面的参数与 cs_empty、空根签名（1.2 版、0 参数、0 静态采样器） | 私有内存 = `d3d12_pipeline_private_size()` 且与参数无关；建成行原文（`CS sm 6.0`、哈希 `29a4312707fb6d52260225ae95006af0`、`workgroup 8x8x1`、`shared 1024 bytes`、`binary 4096 bytes`、`push 0 dwords`、`resources srv=0 uav=0 cbv=0 sampler=0`、两段耗时都有）；后端收到的 SPIR-V 非空且是 4 的倍数、入口名 `main`（码流里的，见[编译接入](../compile-hook/design.md)的"入口名"）、推常量 0 字节；摘要的程序版本 `0x00050060`、哈希、工作组、共享内存、二进制、推常量与根签名布局 |
| 不引用着色器对象的内存 | 建成之后拆掉着色器对象，再把它的整块私有内存改写成 `0x5a` | 管线状态的摘要与改写前逐字节相同；拆管线状态时后端收到的仍是编译时交出的那个句柄 |
| NodeMask | 0、1、2 | 0 与 1 建成；2 私有内存回 0、创建回 `E_INVALIDARG`，原因写出 `NodeMask=0x2`；拒绝的那次不调编译 |
| Flags | 0、0x4、0x8、0xc、0x10 | 0 什么都不写；0x4、0x8、0xc 各建一次，图形两位的说明只写一行；0x10 回 `E_INVALIDARG`，原因写出 `0x10` 与已知位 `0xc` |
| 库引用 | `hLibrary` 非空、`PipelineIndex=7` | 私有内存回 0；创建回 `E_NOTIMPL`（0x80004001）；日志写出库句柄与序号；不调编译；随后销毁只写 `no created marker` |
| 着色器句柄 | 计算与顶点句柄都不给；两者都给；只有 `hVertexShader`（清零的内存）；计算句柄之外再给 `hMeshShader` 与 `hAmplificationShader`；只给 `hMeshShader`；只给 `hAmplificationShader` | 前两项回 `E_INVALIDARG`，原因串分别写 `neither hComputeShader nor hVertexShader is set` 与 `are both set`；只有顶点时走图形路径，回 `E_INVALIDARG`，原因串写 `hVertexShader=` 与 `is not a created shader object`；计算句柄之外带网格与放大句柄仍走计算路径，回 `E_NOTIMPL`，日志写出这两个句柄；只有网格句柄时走图形路径，按未建成的对象拒绝，原因串写 `hMeshShader=`；只有放大句柄时回 `E_INVALIDARG`，原因串写 `only compiled together with a mesh stage`；私有内存回 0；不调编译 |
| 根签名句柄 | `hRootSignature` 为空 | 回 `E_INVALIDARG`，日志写 `hRootSignature is NULL`；不调编译 |
| 未建成的着色器对象 | 把全零的缓冲当作 `hComputeShader` | 回 `E_INVALIDARG`，日志写 `is not a created shader object` |
| 映射失败 | 带资源的 `cs_root_uav_raw` 配开发板实测的空根签名（没有根参数覆盖 `u0`） | 回 `E_INVALIDARG`，日志以 `pfnCreatePipelineState: translate failed:` 开头，写出 `class=UAV`、`kind=11 (RAW_BUFFER)`、`space=0, register=0` 与哈希；不调编译；存活管线状态与对象内容都不变 |
| 资源个数进建成行 | `cs_table_structured` 配一张表（结构化 SRV `t0` 与原始 UAV `u0`，各 4 个寄存器） | 建成；建成行含 `push 1 dwords, resources srv=1 uav=1 cbv=0 sampler=0`（翻译时累计）；存活管线状态 1→0 |
| 不覆盖的 SRV | `cs_table_structured` 配开发板实测的空根签名（第一项结构化 SRV `t0` 没有根参数覆盖） | 回 `E_INVALIDARG`；原因写出 `class=SRV`、`kind=12 (STRUCTURED_BUFFER)`、`space=0, register=0`；不调编译 |
| 不覆盖的 CBV | `cs_root_cbv` 配只覆盖 `u0` 的根 UAV（CBV `b0` 没有根参数覆盖） | 回 `E_INVALIDARG`；原因写出 `class=CBV`、`kind=13 (CONSTANT_BUFFER)`、`space=0, register=0`；不调编译 |
| 工作组的上限 | 语料 `cs_limits`（1024×1×1，8192 个 `uint` 的 `groupshared`）配根 UAV `u0` | 建成；日志没有 `compute shader limits:`，建成行含 `resources srv=0 uav=1 cbv=0 sampler=0`。假后端回 8×8×1 与 1024 字节共享内存，编译后的上限判定通过。超限的逐值判定在 `D12-DXIL-CONT` 的上限用例 |
| 编译结果的上限 | 假后端把编译交回的工作组换成 (1025,1,1)、(1,1,65)、(32,32,2)，共享内存换成 32772 | 四次都回 `E_INVALIDARG`；原因写出越限项、取值与上限（`workgroup x=1025 exceeds 1024`、`workgroup z=65 exceeds 64`、`2048 threads`、`shared memory 32772 bytes exceeds 32768 bytes`）；编译结果已交回后端；恢复缺省取值后同一个着色器对象建成。另以 `cs_entry_cs`（DXIL 入口函数名 `cs`）在新设备上换 (1025,1,1) 一次：原因行写 `entry point "cs" (DXIL), SPIR-V entry "main"`，没有 `entry point "main"` |
| 编译失败 | 假后端注入 `E_OUTOFMEMORY`、`E_FAIL`、`0x887A0005` | 前一个返回 `E_OUTOFMEMORY`，后两个返回 `E_FAIL`；日志 `compile failed:` 写出编译器返回码、DXIL 一侧的入口名（`cs_empty` 为 `main`）与码流里的入口名 `main`、SPIR-V 字节数与返回的码；恢复成功路径后同一个对象建成。`cs_entry_cs`（DXIL 入口函数名 `cs`）注入 `E_OUTOFMEMORY` 时失败行写 `entry point "cs" (DXIL), SPIR-V entry "main"`；失败与恢复后建成的两次，后端收到的入口名都是 `main` |
| 销毁次序与计数 | 两个着色器 + 一个管线状态，按任意次序拆着色器 | 拆着色器不影响管线状态；存活管线状态 1→0，存活着色器回到只剩假后端的一笔；再拆一次只写 `has no created marker`；空句柄只写原因；拆设备之后的未释放行五项都是 0 |
| DXBC 着色器建管线状态 | tests/dxbc 的七份计算语料（DDI 形式，`pShaderCode` 交完整容器）各建成着色器对象与计算管线状态，配覆盖其资源的根签名 | 七份都建成；建成行的 `resources` 与 `workgroup` 两项与同形 DXIL 语料相同（空着色器对 `cs_empty`，原始 UAV、结构化 SRV 加原始 UAV、类型化 UAV、根常量加原始 UAV、根 CBV 加原始 UAV 各对 `cs_root_uav_raw`、`cs_table_structured`、`cs_table_typed`、`cs_root_constants`、`cs_root_cbv`）；空间 1 的语料在 DXIL 一侧没有空间 1 的条目，计数按一个根 UAV 加一个根 CBV 核，工作组与空语料 `cs_empty` 比；拆着色器后计数归零 |

## 对照 DDI

用例把八个入口赋给 DDI 的函数指针类型（`PFND3D12DDI_CALC_PRIVATE_SHADER_SIZE_0026`、三个 `PFND3D12DDI_CREATE_SHADER_0026`、`PFND3D12DDI_DESTROYSHADER`、`PFND3D12DDI_CALC_PRIVATE_PIPELINE_STATE_SIZE_0099`、`PFND3D12DDI_CREATE_PIPELINE_STATE_0099`、`PFND3D12DDI_DESTROY_PIPELINE_STATE`），赋值在编译期核对类型。两个参数结构各按 WDK 头写一份镜像结构，核对整体大小与每个字段的偏移；另核对 `D3D12DDI_CREATE_SHADER_FLAGS` 与 `D3D12DDI_PIPELINE_STATE_FLAGS` 的取值、`LibraryReference` 的字段偏移、`ShaderCodeHash` 的 16 字节与签名条目的 20 字节及五个字段的偏移。

按区填表用一张全零的设备核心表核对：八项换成实现，几何、外壳、域、网格、放大的建着色器入口也已换成实现；表指针为空时不崩溃。管线状态用例核对管线状态三项的取值，着色器用例核对着色器五项与管线状态三项已经不是空指针。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_shader.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline_area.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline_trace.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_shader_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_pipeline_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_pipeline_trace_test.c` | x64 | 退出码 0、`warning:` 0 行 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。缺了它报 `d3d12umddi.h file not found`，与警告无关。ARM64 的命令另把 `vcvarsall` 的架构换成 `x64_arm64`。

资源个数的累计与上限判定另改了 `d3d12_pipeline.c` 与 `d3d12_shader_dxil.c`。这两个单元与上表一样只有构建日志的结论：`/WX` 另编受环境限制未做，另编命令无法获得 `INCLUDE`（vcvarsall 的环境由 `mesa\build.ps1` 在自己的进程里建立，另编命令无法获得；自行拼一份 `INCLUDE` 会让 clang-cl 丢掉它自动探测的 SDK 与 CRT 路径，报 `windows.h` 找不到）。x64 与 ARM64 的构建日志里这两个单元 0 行 `warning:`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | 顶点与像素着色器对象接入：`pfnCalcPrivateShaderSize` 按程序头的种类接受 0、1、5，`pfnCreateVertexShader` 与 `pfnCreatePixelShader` 复制代码与两组签名条目并核对入口种类，`pfnDestroyShader` 三种种类共用；参数行逐条写出两组签名。开发板实测的内部顶点着色器（`vs_6_0`、1064 字节、`in=0 out=1`、`SV_Position` 系统值 1、寄存器 0、掩码 `0xf`、分量类型 3）建成；计算着色器的建成行、拒绝与计数不变。x64 单测 204 OK、0 fail、1 skip，`d3d12` 套件 55 条；ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,642,880 字节（此前 19,641,344，增大 1,536），仍只导出 `OpenAdapter12`；`-device`、`-pso`、`-compute` 三组 WARP 探针的末行与改动前相同。改动的编译单元按原命令加 `/WX` 另编，x64 与 ARM64 各退出码 0、`warning:` 0 行。 |
| 2026-11-10 | —（未上板） | 开发板实测（驱动包 30.0.1109.2258）：运行时建设备时调用 `pfnCreatePipelineState`，传入编译入口的是翻译报告的 DXIL 一侧名字 `cs`，码流里的入口点是 `main`，探针以 `0x80000003` 退出。修改之后传入编译入口的是码流里的 `main`：后端收到的入口名与失败行的两处断言相应改正，编译失败与编译后上限两行同时写出 DXIL 一侧与码流里的两个名字（`entry point "cs" (DXIL), SPIR-V entry "main"`）。同一假后端用例的其余断言不变。x64 单测 165 条、`Ok: 164`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 30 条。同一路径经过真编译接入的用例在 `D12-DXIL-HOOK` 里（见[编译接入的测试](../compile-hook/testing.md)）。 |
| 2026-11-09 | —（未上板） | 1004 改报波操作与 64 位整数为真之后，管线状态层不改：着色器与管线状态的建成行、拒绝与计数不变。语料的 `cs_wave` 与 `cs_int64` 各配根 UAV 编出 Mali 二进制（5,248 字节、工作组 8×8×1；512 字节、工作组 1×1×1）。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,359,744 字节（此前 19,359,232，增大 512），仍只导出 `OpenAdapter12`。不带 `-D3d12` 的 ARM64 档构建退出码 0，`vulkan_panfrost.dll` 17,472,512 字节，三个 `vk_icd*` 导出与基线相同。 |
| 2026-11-09 | —（未上板） | 加入着色器对象后，x64 单测 149 条、`Ok: 148`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 25 条（此前 24 条），新增 `D12-DXIL-CPSO` 一条。开发板实测的 848 字节计算着色器建成 `cs_6_0`、哈希 `29a4312707fb6d52260225ae95006af0`，代码整段复制，五个拒绝各收到 `E_INVALIDARG`，库引用收到 `E_NOTIMPL`。五个改动的单元按原命令加 `/WX` 另编：两个架构各退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,614,336 字节（此前 17,613,824，增大 512），仍只导出 `OpenAdapter12`。子项目检查 `d3d12-subprojects.ps1 -Check` 末行 `subprojects ok`，退出码 0。 |
| 2026-11-09 | —（未上板） | 加入计算管线状态后，x64 单测 150 条、`Ok: 149`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 26 条（此前 25 条），新增 `D12-DXIL-CPSO (pipeline state)` 一条。开发板实测的参数与同一份 848 字节计算着色器建成 `CS sm 6.0`、哈希 `29a4312707fb6d52260225ae95006af0`、`push 0 dwords`；NodeMask=2、`Flags=0x10`、根签名为空与带资源的着色器各按上表返回错误码；编译注入三次失败后恢复成功。着色器用例的按区填表判据改为核对六项已填。六次另编（x64 四个单元、ARM64 两个单元），退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,346,432 字节（此前 17,614,336，增大 1,732,096）：管线状态的创建调用翻译入口，链接器因此把翻译库拉进 DLL，此前这一份没有任何引用。仍只导出 `OpenAdapter12`。子项目检查末行 `subprojects ok`，退出码 0；`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。 |
| 2026-11-09 | —（未上板） | 资源访问降低接上之后，本用例不改：翻译失败的一例仍用开发板实测的空根签名（没有根参数覆盖 `cs_root_uav_raw` 的 `u0`），原因改由映射函数给出。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条，`D12-DXIL-CPSO (pipeline state)` 通过。`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。 |
| 2026-11-09 | —（未上板） | 加入反射与上限之后，`D12-DXIL-CPSO (pipeline state)` 的用例增至 12 项：`cs_table_structured` 的建成行给出 `resources srv=1 uav=1 cbv=0 sampler=0`，`cs_limits` 的 1024×1×1 在边界上建成；`cs_root_uav_raw` 配空根签名由反射拒绝，日志写 `reflect failed` 与 `class=UAV`、`kind=11 (RAW_BUFFER)`、`space=0, register=0`。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件仍是 27 条。`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,359,232 字节（此前 19,353,088，增大 6,144），仍只导出 `OpenAdapter12`。 |
| 2026-11-29 | 30.0.1129.801 | 整合探针通过（两个架构）：`-sm6` `RESULT pass=62 fail=0 exit=0`，`-pso` 两次 16/0，`-gfx` 两次 12/0，`-gts` 60/0，`-gsh` 26/0，`-cache` 22/0；驱动日志 `0x887A0020` 0 行。本模块没有单独的开发板项 |
