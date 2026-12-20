# DirectML 与 ONNX Runtime 对驱动的要求

本文件写 DirectML 与 ONNX Runtime 的 DirectML 执行提供程序怎样使用 D3D12、它们对驱动的要求与每项要求在本驱动上的现状，以及两个探针的设计选择。运行方法、结果行与验证记录见 [testing.md](testing.md)，组件介绍与使用者见 [README.md](README.md)。

## 概述

DirectML 是建在 D3D12 上的机器学习算子库。应用按固定次序使用它：建一台 D3D12 设备，用 `DMLCreateDevice1` 建 DirectML 设备，建算子并把算子编译成执行程序，建初始化器，建描述符堆与绑定表，建命令记录器，把派发记录到 D3D12 命令列表上，最后读回结果 `[参考: ext-src\ms-directml-samples\Samples\HelloDirectML\main.cpp:133]`、`:176`、`:232`、`:270`、`:324`、`:328`。DirectML 把这些步骤实现为普通的 D3D12 调用，驱动看到的是计算队列、描述符堆、根签名、UAV 与命令列表，没有 DirectML 专用的 DDI。

DirectML 编译出的着色器是 DXIL 计算着色器。核心级设备上，运行时把应用的 SM 5.x 着色器转成 DXIL，驱动只需处理 SM 6.x；图形管线与缓冲以外的资源在核心级不可用。

ONNX Runtime 的 DirectML 执行提供程序把 ONNX 图转成 DirectML 算子，另有一份 CPU 执行提供程序供对照。它同样只用公开的 D3D12 接口，设备号按 DXGI 的适配器序号解释。

## 对驱动的要求

| 要求 | 来源 | 本驱动现在的回答 | 归属模块 |
|---|---|---|---|
| `D3D12CreateDevice` 能在任意功能等级建出设备，`DMLCreateDevice` 接受任何等级的设备；设备能力不足时只有部分算子不可用 | `[网页: https://learn.microsoft.com/en-us/windows/desktop/api/directml/nf-directml-dmlcreatedevice]` | 不设 `RK_D3D12_LEVEL` 时按逐项判定报出最高等级（开发板上是 11_1），请求的等级不高于它时都能建出设备；开关只作上限，取 `11_0` 时能力按 11_0 回答，取 `core` 时按核心级回答 | [加载与设备](../../loading/README.md)（`D12-LOAD`） |
| 官方样例先建 `1_0_GENERIC` 设备，失败后再建 `1_0_CORE` | `[参考: ext-src\ms-directml-samples\Samples\DirectMLNpuInference\main.cpp:76]`、`:89` | `1_0_GENERIC` 缺省不回答；取 `RK_D3D12_LEVEL=generic` 时 1007 回答这一档。驱动报 11_1 时样例按 `1_0_GENERIC` 的第一次建设备能否成功，本机参考查不到，开发板上未验证；失败时样例回落到核心级 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| 核心级设备只有计算与复制队列、只有缓冲资源；SM 5.x 着色器由运行时转成 DXIL，驱动支持 SM 6.x | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/core-feature-levels]` | 核心级按这一档回答；1012 报 5.1 与 6.0～6.8 | [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）、[着色器模型报告](../../sm6/sm-caps/README.md)（`D12-SM6-CAPS`） |
| 算子编译产出执行程序与元命令；元命令只给厂商专用算子使用 | `[参考: ext-src\ms-directml-samples\Samples\HelloDirectML\main.cpp:176]` | 元命令的回答是不支持；标准算子不使用它 | [元命令](../../advanced/metacommands/README.md)（`D12-ADV-META`） |
| 计算队列、描述符堆、根签名、UAV 与命令列表按普通 D3D12 接口提供 | 同一参考的调用次序 | 由 D3D12 前端提供 | [绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[绑定与描述符](../../binding/README.md)（`D12-BIND`） |
| fp16 张量：设备对 `DML_FEATURE_TENSOR_DATA_TYPE_SUPPORT` 的回答决定这一项可用与否 | `[SDK: um/DirectML.h 的 DML_FEATURE_TENSOR_DATA_TYPE_SUPPORT]` | 以设备回答为准；Mali-G610 由 PanVK 报告 FP16，核心级与 11_0 两种设备都回答支持（开发板实测 `DMLP-CAPS fp16 hr=0x00000000 supported=1`） | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）、[16 位与 64 位运算](../../sm6/int64-fp16/README.md)（`D12-SM6-I64`） |

- `1_0_GENERIC` 是 D3D12 给 ML 设备的档，DXCore 有对应的 `D3D12_GENERIC_ML` 属性 `[SDK: um/d3dcommon.h:96-97][SDK: um/dxcore_interface.h:235]`。
- 推论 `[推断]`：只用 D3D12 的计算队列就能运行 DirectML，不需要图形功能等级。
- 本 GPU 没有 FP64。缺哪些算子：未查到。

## 探针的设备与等级

- 适配器缺省取 DXGI 按 GPU 偏好枚举出的第一个有渲染能力（`KMTQAITYPE_ADAPTERTYPE` 的 `RenderSupported` 为 1）、且不是虚拟显示器（`IndirectDisplayDevice` 为 0）的硬件适配器，`-luid <高>:<低>` 可直接指定。不按名称、厂商与设备号或 DXGI 序号 0 选：开发板实测，本驱动同时报出一个与本 GPU 同名同 ID 的虚拟显示器，它的序号在前，本 GPU 是 1 号。
- 探针建设备时请求的等级缺省为核心级（`D3D_FEATURE_LEVEL_1_0_CORE`），环境变量 `RK_D3D12_LEVEL` 为 `11_0` 时按 11_0 请求。这是探针请求的最低等级，不是驱动报的等级：等级缺省上限是 11_0，探针缺省请求核心级也得到最高等级 11_0 的设备。建好后打印设备实际支持的最高等级。
- DirectML 设备经 `DMLCreateDevice1` 建，最低等级 `DML_FEATURE_LEVEL_1_0`，另查 `DML_FEATURE_FEATURE_LEVELS` 打印 DirectML 支持的最高等级。样例用 `DML_FEATURE_LEVEL_5_0` 建 `[参考: ext-src\ms-directml-samples\Samples\DirectMLNpuInference\main.cpp:147]`。
- 判据是逐位相等，不是容差比较。各组的输入生成式使乘积与部分和都是 2 的负幂的整数倍、绝对值远小于 fp32 的精确范围，GPU 上任何累加次序与是否用 FMA 都得出同一个值；fp16 一项的输入与和都能被半精度精确表示。

## 算子编译失败时设备被移除

DirectML 编译算子时建计算管线状态，驱动的 `pfnCreatePipelineState` 收到 DirectML 生成的 DXIL 计算着色器。驱动翻译这个着色器失败时，应用看到的是"编译一步设备被移除"。各步的先后与依据：

1. 驱动写一行原因（`d3d12_shader_dxil_translate: convert failed: …` 与 `pfnCreatePipelineState: translate failed: …`），建管线状态回 `E_INVALIDARG`，规则见[计算管线](../../shaders/compute-pso/README.md)（`D12-DXIL-CPSO`）。
2. 运行时收到驱动建管线状态的失败，以 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`（`0x887A0020`）移除设备。开发板实测，运行时对建管线状态回的 `E_INVALIDARG` 与 `E_NOTIMPL` 都这样处理，不经 DirectML、由 `d3d12probe` 直接建管线状态时也一样（[图形 PSO 组装](../../gfx-pipelines/graphics-pso/design.md)的"拒绝会移除设备"）。设备移除不需要 DirectML 参与。
3. DirectML 把 `DXGI_ERROR_DEVICE_REMOVED`（`0x887A0005`）作为编译的结果交回应用；D3D12 设备与 DirectML 设备的 `GetDeviceRemovedReason` 都是 `0x887A0020`（开发板实测 `DMLP-REMOVED d3d12=0x887a0020 dml=0x887a0020`）。DirectML 在编译失败时是否另外移除设备，本机参考查不到：DirectML 样例、D3D12 的 SDK 文档与 DirectML 的 SDK 头文件里按 `RemoveDevice`、`DXGI_ERROR_DEVICE_REMOVED`、`device removal` 搜过，没有写这一项。上一步已能解释这两个读数。
4. 运行时移除设备时不通知驱动 `[推断]`。这次翻译失败到拆队列之间，驱动只收到销毁着色器、栅栏、命令列表、命令记录器与命令池五类调用，没有一次返回移除码（开发板实测）。这些入口里没有等待。驱动只在之后某个调用失败时才判为移除。拆队列前的 CPU 等待是驱动第一次等待 GPU 进度，它回 `VK_ERROR_DEVICE_LOST`（`VkResult -4`），驱动日志因此写 `first seen at pfnDestroyCommandQueue`。这一行写的是驱动发现移除的地方，不是设备移除的原因。
5. 拆队列这一步进入的是"等待"分支，而不是"kmod 已判为移除、跳过等待"的分支（`panvk_d3d12_queue.c` 的 `panvk_d3d12_internal_queue_destroy`），说明此前没有任何内核调用得到 `STATUS_DEVICE_REMOVED`。等待为什么回 `-4`（运行时把栅栏推到 `UINT64_MAX`，还是内核等待回 `STATUS_DEVICE_REMOVED`）没有查明：日志不写这次等待的原始返回码 `[推断]`。

DirectML 与运行时的处理是预期的结果，这一类失败要修在翻译一侧。半精度加法的那一例见[资源访问降低](../../shaders/resource-lowering/troubleshooting.md)（`D12-DXIL-LOWER`）的故障表：偏移数组绑定原来按堆填，翻译库报 `SSBO offset buffer must be a bindless buffer.`。

### 为什么只在核心级设备上出现

- 核心级设备只有原始缓冲与结构化缓冲，没有类型化缓冲；结构化缓冲的步长可以是 2，用于 16 位数据：“Supported resource dimensions: raw and structured buffers only (no typed buffers, texture1d/2D, etc.)”，“stride must be 2 or a multiple of 4. The case for a stride of 2 is for apps with 16 bit data, particularly given there is no support for typed buffers in D3D_FEATURE_LEVEL_1_0_CORE” `[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\core-feature-levels.md:40]`、`:65`。
- 开发板实测，两种设备上 DirectML 交来的半精度加法着色器不同：

  | 设备的最高等级 | 着色器 | 根签名 | 结果 |
  |---|---|---|---|
  | 核心级（`1_0_CORE`） | `cs_6_2`，1716 字节 | 一个描述符表（3 个描述符）加 46 个根常量 | 翻译失败 |
  | 11_0 | `cs_6_2`，2768 字节 | 一个描述符表（3 个描述符）加 3 个根常量 | 建成，`resources srv=0 uav=3 cbv=1` |

- 推断 `[推断]`：核心级的那份用元素为 `half` 的结构化缓冲（步长 2）。翻译库只对步长不是 4 的倍数的结构化缓冲读偏移数组，原始缓冲的访问对齐恒为 16（[资源访问降低的设计](../../shaders/resource-lowering/design.md)的"翻译库在堆模式下怎样读辅助数组"）。因此只有这一份读到取值错误的偏移数组绑定；11_0 的那份用类型化缓冲或原始缓冲，不读偏移数组。驱动日志不记缓冲种类；要确认时设 `RK_D3D12_DUMP_SHADERS=1` 取出两份 DXIL，用 `dxc -dumpbin` 看 Resource Bindings 一表。
- DirectML 按什么选这两份着色器（设备的功能等级，还是类型化缓冲的支持），本机参考查不到。
- 驱动不设 `RK_D3D12_LEVEL` 时报 11_0，探针缺省请求核心级也得到最高等级 11_0 的设备，不经过核心级这一路。要在开发板上核核心级设备，设 `RK_D3D12_LEVEL=core`（[testing.md](testing.md)）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `dmlprobe` 用 C++，运行时不链接 `DirectML.lib` | `DirectML.h` 只有 C++ 接口；入口经 `LoadLibraryW(L"DirectML.dll")` 取 `DMLCreateDevice1`，导入表保持只有系统 DLL | 链接 `DirectML.lib`；用 C 写探针 | `[SDK: um/DirectML.h:2338]` |
| DirectML 探针单独成程序 | `d3d12probe` 是 C 程序，收不进 C++ 接口 | 并入 `d3d12probe` | `[SDK: um/DirectML.h:2338]` |
| ONNX Runtime 探针另成一个程序 | 它要链接 ONNX Runtime 的 DLL，不能进 `d3d12probe`；两个执行提供程序的对照也在同一进程里完成 | 并入 `dmlprobe` | ONNX Runtime 1.24.4 的 `onnxruntime_c_api.h` |
| 入口全部动态取，不链 `onnxruntime.lib` 与 `DirectML.lib` | 导入表只有系统 DLL，构建不需要外部库 | 链接两个 `.lib` | 同上 |
| 命令队列按设备的最高功能等级选：低于 9_1（核心级）建计算队列，11_0 及以上建直接队列 | 核心级设备只有计算与复制队列，运行时对直接队列回 `E_INVALIDARG`（开发板实测 `hr=0x80070057`，驱动没有拒绝行）；DirectML 的算子只用计算、拷贝与屏障；本驱动建计算队列不看功能等级（`d3d12_queue.c` 的 `pfnCreateCommandQueue` 只核对队列描述） | 一律建直接队列；一律建计算队列（11_0 下就测不到直接队列这一路） | `[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\core-feature-levels.md:71]`、`[参考: ext-src\ms-directml-samples\Samples\DirectMLNpuInference\main.cpp:133]` |
| 适配器按 LUID 或渲染能力选 | 同名虚拟显示器排在本 GPU 之前，按名称或序号 0 会选错 | 序号 0、名称或厂商号 | 开发板实测 |
| ONNX Runtime 用模型编辑接口在内存里建图 | 不依赖外部 `.onnx` 文件，判据只看数值 | 读外部模型文件 | `[SDK: onnxruntime_c_api.h 的 OrtModelEditorApi]` |
| `ortdmlprobe` 先把 `DirectML.dll` 钉进进程再载入 `onnxruntime.dll` | ONNX Runtime 按程序目录优先装载，程序目录里的 1.15.4 先于系统自带的 `DirectML.dll` 被装载 | 让 ONNX Runtime 自行选择 | `[推断]`：`DirectML.dll` 不在 KnownDLLs 里，未核对 |

## 已知限制

- `dmlprobe` 已在开发板上运行，读数见 [testing.md](testing.md) 的验证记录；`ortdmlprobe` 12-15 在开发板上通过（三份 DLL 复制到程序目录）。
- `1_0_GENERIC` 缺省不回答，取 `RK_D3D12_LEVEL=generic` 时 1007 回答这一档；缺省（不回答）时只按 ML 档建设备的样例第一次建不成、回落到核心级，核心级上 DirectML 四项通过；开关为 generic 时 ML 档设备建得成，但 DirectML 在 ML 档设备上只走元命令，本驱动对元命令回答不支持，编算子返回 `DXGI_ERROR_UNSUPPORTED`（12-15 开发板读数见 [testing.md](testing.md)），所以这个开关对 DirectML 没有用处。这一档归[加载与设备](../../loading/README.md)（`D12-LOAD`）。
- 元命令的回答是不支持，厂商专用算子因此不可用；标准算子不受影响。
- ONNX Runtime 的 DirectML 执行提供程序没有取到官方文档，接口以 NuGet 包 `build\native\include\` 的头文件为准；DirectML 缺哪些算子未查到。
