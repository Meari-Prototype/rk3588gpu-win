# 图形阶段编译的测试

上级：[图形阶段编译](README.md)。步骤与理由见 [design.md](design.md)。

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-DXIL-CPSO` | `d3d12_shader_test` | 着色器对象：`d3d12_shader.c` 与 `d3d12_pipeline_area.c`，含顶点、几何与像素三种对象 |
| `D12-LOAD-DDI (trace)` | `d3d12_pipeline_trace_test` | 参数行：`d3d12_pipeline_trace.c`，含两组签名条目的逐条格式 |
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test` | 三种阶段的翻译、变体键与拒绝；用例 9～12 与几何段见本文"图形三阶段"一节 |

两个用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行分别是：

```
d3d12_shader_test: PASS (0 checks failed)
d3d12_pipeline_trace_test: PASS (0 checks failed)
d3d12_shader_dxil_test: PASS (0 checks failed)
```

## 图形三阶段

`d3d12_shader_dxil_test` 的用例 9～12 走 `d3d12_shader_dxil_translate_gfx`，输入是 `tests/dxil/` 里 dxc 编出的程序（`gen_dxil_corpus.py` 生成）。着色器形状：顶点着色器 `vs_6_0`、没有输入、只输出 `SV_Position`（4 个分量，与开发板实测的内部着色器同形）；像素着色器 `ps_6_0`、没有输入、只输出 `SV_Target0`；几何着色器三份，见下表。

| 用例 | 输入 | 核对 |
|---|---|---|
| 顶点段与像素段各译一次 | 同形顶点着色器配阶段 1、点拓扑的键；常量颜色像素着色器配阶段 0 的键；两份再各配空键 | 都成功，`stage` 为 1 / 0，`unsupported` 为假，`entry_point` 为 `main`，SPIR-V 魔数正确；顶点的 SPIR-V 有 `BuiltIn Position`，像素的有 `Location 0` 装饰且没有 `BuiltIn Position`；图形的工作组三维为 0 |
| 点图元与三角形图元的键 | 同一份顶点着色器配 `point_topology` 为真与为假的两个键 | 两份 SPIR-V 逐字相同（选项与拓扑无关）；两个键不相等；同内容的副本相等；改动表项的位置号后不相等 |
| 资源映射成功 | 带 `cbuffer b0`、`Texture2D t0`（`Load`）、`RWTexture2D u0`、`Texture2D t0 + SamplerState s0` 的四份像素着色器各配覆盖对应资源的根签名（根 CBV；SRV 表；UAV 表；视图表加采样器表各一张），读 `cbuffer b0` 的顶点着色器配根 CBV | 都成功：`unsupported` 为假，SPIR-V 魔数正确，日志没有 `remap failed`（原拒绝用例改期望） |
| 可见性不符拒绝 | 根 CBV 只对顶点可见（`ShaderVisibility=1`），像素着色器读同一个 `b0` | 拒绝，`unsupported` 为假，`spirv` 与 `entry_point` 为空，原因串含 `class=CBV`、`space=0, register=0`、`no root parameter covers it for stage=5 (PIXEL)` 与 `parameter[0] covers the register with visibility=1 (VERTEX)` |
| 系统值检查 | 按 DDI 签名条目的 `SystemValue` 逐值（见[像素着色器系统值的测试](../ps-sysvals/testing.md)） | 五项拒绝、其余放行；读渲染目标数组下标与视口数组下标的语料仍能译出 |
| 阶段种类拒绝 | 计算语料 `cs_empty` 交给图形入口 | 拒绝，`unsupported` 为真，原因串含 `kind=5` 与 `pixel 0, vertex 1, geometry 2, hull 3 and domain 4` |
| 资源个数按阶段累计 | 五份带资源的图形语料（顶点读 CBV 一份、像素的 CBV、SRV、UAV、SRV 加采样器各一份）配覆盖的根签名 | 都成功，翻译结果里的 `srv`、`uav`、`cbv`、`sampler` 与语料表一致 |
| 几何段各译一次（`case_gfx_geometry`） | `gfx_gs_passthrough`、`gfx_gs_point_quad`、`gfx_gs_viewport` 各配阶段 2 的键 | 都成功，`stage` 为 2，SPIR-V 的执行模式为 `Geometry`，输出顶点数与程序一致；写 `SV_ViewportArrayIndex` 的一份译出 `ShaderViewportIndex` 能力 |

系统值的识别方法见 [design.md](design.md) 的"不支持的写法与识别"；资源的映射规则见 [图形资源访问降低](../gfx-lowering/design.md)。

## 设备

着色器对象的用例不经适配器与设备创建路径，只取模拟运行时的核心层回调表。设备对象在用例里就地构造，只填着色器模块读的两项：运行时设备句柄与核心层回调表（取自 `d3d12_fake_rt.c`）。模拟运行时的 `pfnSetErrorCb` 把每次收到的错误码按次序记下，用例核对拒绝的码。着色器的私有内存由用例自备：一块 8 字节对齐的静态缓冲。日志经 `d3d12_log_set_sink` 换成收集钩子。

参数行的用例直接调用格式化函数，收集器按行存放；`VirtualQuery` 的可读字节数用例另有独立的一页内存。

## 输入

### 着色器对象

| 用例 | 输入 | 核对 |
|---|---|---|
| 开发板实测的内部顶点着色器 | `vs_6_0` 程序版本 `0x00010060`、程序头 1064 字节、位码 1040 字节、`ShaderCodeHash` `d4d971d33763af7a2354fa0e1614dc04`、`IOSignatures` 的 `in=0 out=1`；输出条目 `SV_Position`（系统值 1、寄存器 0、掩码 `0xf`、分量类型 3、最小精度 0）（开发板实测） | 私有内存 = `d3d12_shader_private_size_with_signatures(1064, 0, 1)`，比只有代码时多一条输出条目；建成行 `vs_6_0 (0x00010060)`、1064 bytes、`in=0 out=1`；种类 1、程序版本、代码副本；输出条目逐字段等于开发板实测值；改写运行时的代码与签名数组后副本不变；存活着色器 0→1→0 |
| 顶点对象带一组输入签名 | 程序头同上，`in=1 out=0`，输入条目取设想值（系统值 0、寄存器 1、掩码 `0x7`、分量类型 3） | 私有内存 = `d3d12_shader_private_size_with_signatures(1064, 1, 0)`；输入条目复制进对象，输出组为空 |
| 像素对象 | `ps_6_0` 程序版本 `0x00000060`、两份签名都是 0 项（设想值，开发板未送像素着色器） | 私有内存 = `d3d12_shader_private_size(1064)`；建成行 `ps_6_0 (0x00000060)`、`in=0 out=0`；种类 0 |
| 入口种类不符 | 顶点程序交像素入口、计算程序交顶点入口 | 私有内存仍按程序头回答；`pfnSetErrorCb` 收到 `E_INVALIDARG`；原因串写两个种类与程序版本；计数不变 |
| 几何程序 | `gs_6_0` 程序版本 `0x00020060`、两份签名各 2 项（输入为 `SV_Position` 与寄存器 1 的 xy，输出同形），交 `pfnCalcPrivateShaderSize` 与 `pfnCreateGeometryShader` | 私有内存 = `d3d12_shader_private_size_with_signatures(1064, 2, 2)`；建成行 `gs_6_0 (0x00020060)`、`in=2 out=2`；种类 2、代码与签名副本逐字节等于输入；销毁后计数归 0 |
| 计算着色器的回答 | 语料里的 cs_empty（888 字节）与开发板的参数 | 私有内存、建成行、拒绝与计数与改动之前逐项相同 |

合成程序按 DXIL 程序头的格式构造：程序版本、以双字计的长度、`DXIL`、DXIL 版本 `0x100`、位码偏移 16、位码以 `BC` `C0` `DE` 开头。签名条目按 `D3D12DDIARG_SIGNATURE_ENTRY_0012` 就地构造。

### 参数行

| 用例 | 输入 | 核对 |
|---|---|---|
| 开发板实测的一份输出签名 | 上面顶点着色器的 `out=1` 与那一条输出条目 | 行里 `in=0 out=1`，`out[0]=SystemValue=1 Register=0 Mask=0xf RegisterComponentType=3 MinPrecision=0`，没有 `in[` 一段 |
| 一组输入签名 | 一条设想的输入条目（系统值 0、寄存器 1、掩码 `0x7`、分量类型 3） | 行里同时有 `in[0]=...` 与 `out[0]=...` |
| 计算着色器 | 两份签名都是 0 项 | 行里只有 `in=0 out=0`，没有条目段；与改动之前逐字相同 |

## 对照 DDI

用例把十一个入口赋给 DDI 的函数指针类型（`PFND3D12DDI_CALC_PRIVATE_SHADER_SIZE_0026`、`PFND3D12DDI_CALC_PRIVATE_GEOMETRY_SHADER_WITH_STREAM_OUTPUT_0026`、`PFND3D12DDI_CREATE_SHADER_0026`、`PFND3D12DDI_CREATE_GEOMETRY_SHADER_WITH_STREAM_OUTPUT_0026` 与 `PFND3D12DDI_DESTROYSHADER`），赋值在编译期核对类型。参数结构按 WDK 头写一份镜像结构，核对整体大小与每个字段的偏移；签名条目核对 20 字节的整体大小与五个字段的偏移，另核对 `SystemValue=1`、`RegisterComponentType=3`、`MinPrecision=0` 三个取值。

按区填表用一张全零的设备核心表核对：着色器十四项（算大小三项、多个创建入口与销毁入口）换成实现，网格与放大的入口也换成实现；表指针为空时不崩溃。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`。本模块改动的单元在两份构建日志里都没有 `warning:` 行：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_shader.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline_area.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline_trace.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_shader_dxil.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_shader_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_pipeline_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_pipeline_trace_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_shader_dxil_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_dxil_program_test.c` | x64 | 退出码 0、`warning:` 0 行 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。ARM64 的命令另把 `vcvarsall` 的架构换成 `x64_arm64`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | PanVK 一侧的两段编译与链接接入：单测 `D12-GSH-COMP`（`d3d12_gfx_shader_compile_test`，假 kmod 设备，图形码流由翻译入口现译）。同形顶点着色器按点拓扑单独编（顶点 128 字节、片元为空、点大小一位为假）；顶点加常量颜色像素两段一起编（各 128 字节）；点与三角形拓扑编出的二进制字节数相同；参数、状态与码流截断的拒绝各一遍。拆除后假传输的 8 个分配全部销毁。x64 单测 209 OK、0 fail、1 skip，`d3d12` 套件 60 条；`-device` pass=1、`-pso` pass=8、`-compute` pass=8。 |
| 2026-11-12 | —（未上板） | 顶点与像素着色器对象、签名副本、入口种类不符的拒绝与参数行的签名条目接入；计算着色器的回答与改动之前相同。x64 单测 204 OK、0 fail、1 skip，`d3d12` 套件 55 条；ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,642,880 字节，仍只导出 `OpenAdapter12`；`-device`、`-pso`、`-compute` 三组 WARP 探针的末行与改动前相同。改动的编译单元按原命令加 `/WX` 另编，x64 与 ARM64 各退出码 0、`warning:` 0 行。 |
| 2026-11-12 | —（未上板） | 图形两阶段的翻译入口与变体键接入：同形顶点着色器与常量颜色像素着色器各译一次，点图元与三角形图元的键比较，带 CBV/SRV/UAV/采样器的像素着色器、带 `SV_Coverage` 的像素着色器与计算语料按原因拒绝。x64 单测 208 OK、0 fail、1 skip，`d3d12` 套件 59 条；ARM64 的 `-D3d12` 档退出码 0，导出仍只有 `OpenAdapter12`；改动的编译单元另编 0 警告；提交后的 ARM64 复构建（`git_sha1.h` 变化触发 `panvk_vX_physical_device.c` 与 `panvk_physical_device.c` 重编）另有既有的两类警告共 11 行（`-Wc23-extensions` 5 行、`-Wunused-function` 6 行），再加链接器 1 行 `-Wl,-Bsymbolic` 的既有提示，合计 12 行；文件都不在本模块改动范围。探针两次都 up to date；`-device` pass=1、`-pso` pass=8、`-compute` pass=8，末行不变。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
