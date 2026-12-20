# 状态对象的测试

上级：[状态对象](README.md)。步骤与理由见 [design.md](design.md)。

一个用例，套件是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-PSO-STOBJ` | `d3d12_state_objects_test` | 三种状态对象：`d3d12_state_objects.c` 与 `d3d12_pipeline_area.c` |

用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行是：

```
d3d12_state_objects_test: PASS (0 checks failed)
```

退出码非 0 表示失败。

## 设备

用例不经模拟运行时的适配器与设备创建路径，只取它的核心层回调表。设备对象在用例里就地构造，只填状态对象模块读的两项：运行时设备句柄与核心层回调表（取自 `d3d12_fake_rt.c`）。模拟的运行时的 `pfnSetErrorCb` 把每次收到的错误码按次序记下，用例核对拒绝的码。

三种对象的私有内存由用例自备：每种两块 8 字节对齐的静态缓冲，用于计数用例。日志经 `d3d12_log_set_sink` 换成收集钩子，不写真实日志文件。

## 输入

开发板上一轮实测里三种状态对象都是桩，描述取值没有记下。用例的缺省描述按 SDK 头 `d3d12.h` 的 `D3D12_DEFAULT` 取值原样写进用例，属按 SDK 头设想的值，开发板上待记。

| 用例 | 输入 | 核对 |
|---|---|---|
| 对照 DDI | 三份描述结构按 WDK 头写镜像；枚举的边界值 | 镜像与真实结构的整体大小、每个字段的偏移都相同；`D3D12DDI_BLEND` 的 1、11、14、21，`D3D12DDI_BLEND_OP` 的 1、5，`D3D12DDI_LOGIC_OP` 的 0、4、15，比较函数与模板运算的 1、8，填充、剔除、线光栅化与保守光栅化的取值；九个入口赋给 DDI 的函数指针类型 |
| 按区填表 | 一张全零的设备核心表 | 三种状态对象九项换成实现，着色器五项与管线状态三项已填，几何、外壳、域三种入口为空；表指针为空时不崩溃 |
| 混合缺省描述 | `AlphaToCoverageEnable=0`、`IndependentBlendEnable=0`，八个渲染目标都是 `BlendEnable=0`、`LogicOpEnable=0`、`SrcBlend=2`、`DestBlend=1`、`BlendOp=1`、`SrcBlendAlpha=2`、`DestBlendAlpha=1`、`BlendOpAlpha=1`、`LogicOp=4`、`RenderTargetWriteMask=0xf` | 私有内存 = 大小函数的返回值，且不小于描述加 8 字节、是 8 的倍数；建成行第一行（末尾写 LibraryReference 两项）、八行 RT 与复用说明一行；RT[1..7] 的缺省取值也写出；描述副本逐字段相同，整份 `memcmp` 相同；改写运行时的描述缓冲后副本不变；存活混合状态 0→1→0 |
| 深度模板缺省描述 | `DepthEnable=1`、`DepthWriteMask=1`、`DepthFunc=2`、`StencilEnable=0`、正反面读写掩码都是 `0xff`、三个模板运算都是 1、`StencilFunc=8`、`DepthBoundsTestEnable=0` | 私有内存大小；建成行的各字段原文，末尾写 LibraryReference 两项；描述副本逐字段相同；改写缓冲后副本不变；存活深度模板状态 0→1→0 |
| 光栅化缺省描述 | `FillMode=3`、`CullMode=3`、`FrontCounterClockwise=0`、三个深度偏移项为 0、`DepthClipEnable=1`、`ScissorEnable=0`、`LineRasterizationMode=0`、`ForcedSampleCount=0`、`ConservativeRasterizationMode=0` | 私有内存大小；建成行的各字段原文，末尾写 LibraryReference 两项；描述副本逐字段相同；改写缓冲后副本不变；存活光栅化状态 0→1→0 |
| 独立混合 | `IndependentBlendEnable=1`，八个渲染目标的 `BlendEnable=1`、`SrcBlend` 依次 2～9 | 建成行写八行 RT，每行的字段与原值相同；没有复用说明 |
| 描述为空 | 三个大小入口与建立入口各传空指针 | 大小返回对象的字节数；建立经 `pfnSetErrorCb` 返回 `E_INVALIDARG`；私有内存一个字节也不写；计数不变 |
| 表外与未定的取值 | 混合：独立混合，`SrcBlend=12`、`DestBlend=13`、`BlendOp=0`、`BlendOpAlpha=6`、`LogicOp=16`、写掩码 0xff、一项同开混合与逻辑运算；深度模板：`DepthFunc=0`（SDK 的 `D3D12_COMPARISON_FUNC_NONE`）、`DepthWriteMask=2`、`FrontFace.StencilFailOp=0`、`BackFace.StencilFunc=9`；光栅化：`FillMode=1`、`CullMode=0`、`LineRasterizationMode=4`、`ConservativeRasterizationMode=2`、`ForcedSampleCount=2` | 三种都建成、不调 `pfnSetErrorCb`；大小等于对象字节数；描述副本与输入逐字节相同；建成行写出原值 |
| 库引用 | 三种描述各把 `hLibrary` 设为非空、`PipelineIndex` 分别为 7、3、1 | 都建成、不报告错误；建成行写出库句柄与序号；描述副本里是原值（图形管线状态回 `E_NOTIMPL` 的用例在图形管线状态的单测） |
| 计数 | 每种建 2 个、拆 1 个再拆 1 个；销毁全零的对象；销毁时句柄为空 | 三种计数各自 0→2→1→0；未建成的对象只写原因，计数不变；空句柄只写原因 |

## 对照 DDI

用例把九个入口赋给 DDI 的函数指针类型（`PFND3D12DDI_CALCPRIVATEBLENDSTATESIZE_0010`、`PFND3D12DDI_CREATEBLENDSTATE_0010`、`PFND3D12DDI_DESTROYBLENDSTATE`；`PFND3D12DDI_CALCPRIVATEDEPTHSTENCILSTATESIZE_0095`、`PFND3D12DDI_CREATEDEPTHSTENCILSTATE_0095`、`PFND3D12DDI_DESTROYDEPTHSTENCILSTATE`；`PFND3D12DDI_CALCPRIVATERASTERIZERSTATESIZE_0102`、`PFND3D12DDI_CREATERASTERIZERSTATE_0102`、`PFND3D12DDI_DESTROYRASTERIZERSTATE`），赋值在编译期核对类型。四份结构（三份描述与渲染目标混合描述）各按 WDK 头写镜像结构，核对整体大小与每个字段的偏移；另核对枚举取值域与 `D3D12DDI_SIMULTANEOUS_RENDER_TARGET_COUNT` 为 8。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元，另编前按 `build.ps1` 的做法把 WDK 的 `um` 与 `shared` 目录前插进 `INCLUDE`：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_state_objects.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_device.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline_area.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_state_objects_test.c` | x64 | 退出码 0、`warning:` 0 行 |

命令与输出对象留在自测的临时目录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | 三种状态对象接入：三组九个入口按 DDI 的 0010、0095 与 0102 校验描述、复制整份描述并写建成行，混合的八个渲染目标各自一行；描述为空或字段越出取值域时经 `pfnSetErrorCb` 返回 `E_INVALIDARG`，库引用返回 `E_NOTIMPL`。设备加三种存活计数，`pfnDestroyDevice` 的未释放行仍只写原有五项。x64 单测 205 OK、0 fail、1 skip，`d3d12` 套件 56 条；ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,653,120 字节（此前 19,641,344，增大 11,776），仍只导出 `OpenAdapter12`；`-device`、`-pso`、`-compute` 三组 WARP 探针的末行与改动前相同。改动的编译单元按原命令加 `/WX` 另编，x64 与 ARM64 各退出码 0、`warning:` 0 行。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
