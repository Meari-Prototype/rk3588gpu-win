---
id: D12-LAYR-DML
title: DirectML 与 Windows ML
paths:
  - mesa/tests/dmlprobe/dmlprobe.cpp
  - mesa/tests/ortdmlprobe/ortdmlprobe.c
  - mesa/tests/build-tests.ps1
---
# DirectML 与 Windows ML

DirectML 是微软建在 D3D12 上的机器学习算子库。它由系统或应用自带，本项目不写它的代码。本模块只记它对驱动的要求、在 Windows on ARM 上的使用者，以及在本 GPU 上能否运行。

## 职责

- 记录 DirectML 与 Windows ML 对 D3D12 驱动的要求。
- 验证 DirectML 与 ONNX Runtime 的 DirectML 后端在本 GPU 上运行。

## 边界

| 不管什么 | 归谁 |
|---|---|
| D3D12 的 DDI、计算队列、着色器编译 | [D3D12 用户态驱动](../../loading/README.md) |
| OpenCL 与 RK3588 的 NPU | [计算](../../../compute/README.md) |

## 代码位置

本模块不写产品代码。DirectML 是 `DirectML.dll`，由系统或应用的再发行包提供 `[网页: https://github.com/microsoft/DirectML]`。本模块的代码是两个测试程序。

| 文件 | 内容 |
|---|---|
| mesa 的 `tests/dmlprobe/dmlprobe.cpp` | `dmlprobe`：四个 DirectML 算子与 CPU 参照逐位比对 |
| mesa 的 `tests/ortdmlprobe/ortdmlprobe.c` | `ortdmlprobe`：ONNX Runtime 的 CPU 与 DirectML 两个执行提供程序运行同一个图 |
| mesa 的 `tests/build-tests.ps1` | 两个程序的程序表；含 `.cpp` 的程序按 C++17 编译 |

## 依赖

- 依赖：D3D12 用户态驱动至少做到计算子集；能执行 DXIL 计算着色器。
- 被依赖：ONNX Runtime 的 DirectML 后端、Windows ML 的 DirectML 执行提供程序，以及经它们的应用。

## 现状

- 两个探针：`dmlprobe` 在电脑的 WARP 上四项全过，末行 `RESULT pass=4 fail=0 exit=0`；`ortdmlprobe` 在电脑上用 1.24 的 `onnxruntime.dll` 两项全过，末行 `RESULT pass=2 fail=0 exit=0`。
- `dmlprobe` 已在开发板上运行，读数与结论见 [testing.md](testing.md) 的验证记录表。`ortdmlprobe` 12-15 在开发板上通过（三份 DLL 复制到程序目录后运行）。
- 本驱动的等级缺省上限是 11_0，不设 `RK_D3D12_LEVEL` 与取 `11_0` 时能力都按 11_0 回答；开关只作上限。DirectML 的设备等级由调用方给；官方样例先建 `1_0_GENERIC`，这一档缺省不回答，取 `RK_D3D12_LEVEL=generic` 时 1007 回答这一档。驱动报 11_0 时样例按 `1_0_GENERIC` 的第一次建设备能否成功，本机参考查不到，开发板上未验证；失败时样例回落到 `1_0_CORE`。
- 元命令的回答是不支持，归[元命令](../../advanced/metacommands/README.md)（`D12-ADV-META`）。元命令只给厂商专用算子使用，DirectML 的标准算子不使用它。
- 限制：本 GPU 没有 FP64。fp16 张量是否可用以设备对 `DML_FEATURE_TENSOR_DATA_TYPE_SUPPORT` 的回答为准；开发板上的回答是支持（`DMLP-CAPS fp16 hr=0x00000000 supported=1`），读数见 [testing.md](testing.md) 的验证记录表。

## 本目录的文件

- [design.md](design.md)：DirectML 与 ONNX Runtime 对驱动的要求、设备与等级、探针的设计选择。
- [testing.md](testing.md)：两个探针的运行方法、结果行、判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：探针出过的问题的现象、原因、查法与处理。

## 测试程序

`mesa/tests/dmlprobe` 是本模块的探针，产物是 `dmlprobe.exe`。它建一台 D3D12 设备，经 DirectML 运行四个算子，结果与 CPU 参照逐位比对。不开窗口。

| 子测试 | 内容 | 判据 |
|---|---|---|
| `dml_add` | fp32 逐元素加，2^20 个元素，`a[i]=((7i)%1000)/8-62.5`、`b[i]=((13i)%997)/16-31` | 每个元素等于 CPU 的 `a+b`；抽样 `out[0]=-93.5`、`out[1]=-91.8125`、`out[1023]=-52.25`、`out[65535]=31.9375`、`out[1048575]=-59.6875`，double 累加的总和 `64653.3125` |
| `dml_gemm` | fp32 矩阵乘，M=N=K=64，`A[m][k]=((3m+5k)%17-8)/4`、`B[k][n]=((7k+11n)%13-6)/8`，无转置，alpha 1、beta 0 | 逐元素相等；`C[0][0]=3.625`、`C[17][42]=0.125`、`C[63][63]=1.59375`，总和 `-9.96875` |
| `dml_conv` | fp32 互相关，输入 1×1×8×8、滤波器 1×1×3×3（水平 Sobel 核除以 4）、步长 1、无填充，输出 6×6 | 逐元素相等；`out[0][0]=2.375`、`out[2][3]=0.125`、`out[5][5]=2.375`，总和 `11.25` |
| `dml_add_f16` | fp16 逐元素加，4096 个元素，`a[i]=((5i)%249)/4-31`、`b[i]=((3i)%127)/4-15.75` | 设备不支持 fp16 张量时记 `SKIP` 并写出 `DML_FEATURE_TENSOR_DATA_TYPE_SUPPORT` 的返回码；支持时逐元素相等，抽样 `out[0]=-46.75`、`out[1]=-44.75`、`out[4095]=-9.25` |

- 判据是逐位相等，不是容差比较。各组的输入生成式使乘积与部分和都是 2 的负幂的整数倍、绝对值远小于 fp32 的精确范围，GPU 上任何累加次序与是否用 FMA 都得出同一个值；fp16 一项的输入与和都能被半精度精确表示。抽样值与总和另由程序核对，用来确认程序里的生成式与期望值脚本算的是同一个数列。
- 适配器缺省取 DXGI 按 GPU 偏好枚举出的第一个有渲染能力（`RenderSupported` 为 1）、且不是虚拟显示器（`IndirectDisplayDevice` 为 0）的硬件适配器，依据是 `D3DKMTQueryAdapterInfo` 的 `KMTQAITYPE_ADAPTERTYPE`。不按名称、厂商与设备号或 DXGI 序号 0 选：本驱动同时报出一个与本 GPU 同名同 ID 的虚拟显示器，序号在它前面。
- 探针建设备时请求的等级缺省为核心级（`D3D_FEATURE_LEVEL_1_0_CORE`），环境变量 `RK_D3D12_LEVEL` 为 `11_0` 时按 11_0 请求；这是探针请求的最低等级，不是驱动报的等级。建好后打印设备实际支持的最高等级（缺省上限 11_0，不设开关时报 11_0）。DirectML 设备经 `DMLCreateDevice1` 建，最低等级 `DML_FEATURE_LEVEL_1_0`，另打印 DirectML 支持的最高等级。
- DirectML 的入口全部动态取：`DirectML.h` 只有 C++ 接口 `[SDK: um/DirectML.h:2338]`，程序因此用 C++，运行时不链接 `DirectML.lib`，用 `LoadLibraryW` 载入 `DirectML.dll` 后取 `DMLCreateDevice1`。
- 张量都是 4 维：元素级算子、GEMM 与卷积的张量描述都要求 4 维（`[网页: https://learn.microsoft.com/en-us/windows/win32/api/directml/ns-directml-dml_element_wise_add_operator_desc][网页: https://learn.microsoft.com/en-us/windows/win32/api/directml/ns-directml-dml_gemm_operator_desc][网页: https://learn.microsoft.com/en-us/windows/win32/api/directml/ns-directml-dml_convolution_operator_desc]`），张量按打包存放，绑定范围就是元素数与元素大小的乘积。

| 选项 | 作用 |
|---|---|
| `-warp` | D3D12 设备建在 WARP 适配器上，用于电脑自检 |
| `-luid <高>:<低>` | 指定 LUID 的适配器，两个字段都是十六进制 |
| `-queue compute` | 不看功能等级，强制建计算队列，用于在电脑的 WARP 上自检计算队列这一路；缺省时低于 9_1（核心级）建计算队列，否则建直接队列 |
| `-dml <路径>` | 载入该路径的 `DirectML.dll`，缺省用系统的一份 |
| `-h` | 打印用法 |

运行：

```
mesa\tests\out\x64\dmlprobe.exe -warp
mesa\tests\out\arm64\dmlprobe.exe          # 开发板，环境设 RK_D3D12=1
```

电脑上 WARP 的末行是 `RESULT pass=4 fail=0 exit=0`；WARP 不支持 fp16 张量时是 `pass=3`，另有一行 `TEST dml_add_f16 SKIP reason=fp16_unsupported ...`。开发板上要 `RK_D3D12=1`；不设 `RK_D3D12_LEVEL`（驱动按逐项判定报出最高等级，开发板上是 11_1）与 `RK_D3D12_LEVEL=11_0`（驱动等级截到 11_0，探针也按 11_0 请求）各运行一次。

输出：每步一行 `DMLP-RUN name=<项> step=<create_op|compile|init|bind|dispatch|readback> hr=<返回码>`，每个不符一项一行 `DMLP-CHECK` 或 `DMLP-SAMPLE`（首个不符的下标、期望值与实际值，含十六进制位型），每项一行 `TEST <名> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> exit=<n>`。设备被移除时打印 `DMLP-REMOVED` 与 `GetDeviceRemovedReason()`，其后的项记 `SKIP reason=device_removed`。

### ortdmlprobe

`mesa/tests/ortdmlprobe` 是 ONNX Runtime 的探针，产物是 `ortdmlprobe.exe`。它在内存里建一个 `Y = MatMul(X, W) + B` 的图（`X` 4×8、`W` 8×4、`B` 4，都是 fp32），交给 ONNX Runtime 的 CPU 与 DirectML 两个执行提供程序各运行一次，把 `Y` 与期望值逐位比对。不开窗口、不画到屏幕、不读写注册表。

| 子测试 | 内容 | 判据 |
|---|---|---|
| `ort_cpu` | CPU 执行提供程序 | 16 个 `Y` 元素的 fp32 位型与期望值相同 |
| `ort_dml` | DirectML 执行提供程序；设备号取所选适配器的 DXGI 序号 | 同上；另核对 DirectML 实际用的 D3D12 设备的 LUID 与所选适配器相同 |

- 输入 `X[r][c]=(((8r+c)%7)-3)/2`、`W[r][c]=(((4r+c)%5)-2)/4`、`B=[0.5,-0.25,1.0,0.0]`，期望的 `Y=[[0.375,-1.375,2.0,0.625],[-1.25,0.25,2.5,0.625],[0.625,1.0,2.125,-0.25],[1.625,0.875,0.875,-2.0]]`。乘积与部分和都是 2 的负幂的整数倍，累加次序与是否用 FMA 不影响结果；判据是逐位相等。程序另按生成式算一遍并与写死的位型核对，两者相符才开始测试。
- 建图用 ONNX Runtime 的模型编辑接口（`OrtModelEditorApi` 的 `CreateModel`、`CreateGraph`、`SetGraphInputs` 与 `SetGraphOutputs`、`AddInitializerToGraph`、`AddNodeToGraph`、`AddGraphToModel`，再经 `CreateSessionFromModel` 建会话），不读外部的 `.onnx` 文件。载入的 `onnxruntime.dll` 提供不了编译时用的 C API 版本（24，对应 ONNX Runtime 1.24）或是只读的最小构建时，两项记 `SKIP reason=runtime_unavailable`，并写出版本与原因。
- 运行文件取 NuGet 包：`onnxruntime.dll` 与 `onnxruntime_providers_shared.dll` 来自 `Microsoft.ML.OnnxRuntime.DirectML` 1.24.4 的 `runtimes\win-arm64\native\`，`DirectML.dll` 来自 `Microsoft.AI.DirectML` 1.15.4 的 `bin\arm64-win\`，三者都放在 `ortdmlprobe.exe` 所在目录。程序先按名字把 `DirectML.dll` 钉进进程（程序目录优先），再载入 `onnxruntime.dll`，两份都打印实际装载路径与文件版本。
- 入口全部动态取：用 `LoadLibraryW` 载入 `onnxruntime.dll` 后取 `OrtGetApiBase`，DirectML 执行提供程序的接口经 `GetExecutionProviderApi("DML", ORT_API_VERSION)` 取；不链 `onnxruntime.lib` 与 `DirectML.lib`，导入表只有系统 DLL。
- 适配器：`ort_dml` 的设备号是 DXGI 枚举的序号（0 起），按 `IDXGIFactory1::EnumAdapters1` 的顺序，与 ONNX Runtime 对设备号的解释一致。缺省取第一个有渲染能力（`KMTQAITYPE_ADAPTERTYPE` 的 `RenderSupported` 为 1）、不是虚拟显示器（`IndirectDisplayDevice` 为 0）、不是软件适配器的；给了 `-luid` 时按 LUID 选。不写死 0：本驱动同时报出一个与本 GPU 同名同 ID 的虚拟显示器，序号在它前面。选中的序号与 LUID 都打印。

| 选项 | 作用 |
|---|---|
| `-only cpu\|dml` | 只运行一项子测试，缺省两项都运行 |
| `-luid <高>:<低>` | 指定 LUID 的适配器，两个字段都是十六进制 |
| `-ort <路径>` | 载入该路径的 `onnxruntime.dll`，缺省按程序目录、再按系统搜索 |
| `-dml <路径>` | 载入该路径的 `DirectML.dll`，缺省按程序目录、再按系统搜索 |
| `-h` | 打印用法 |

运行：

```
mesa\tests\out\x64\ortdmlprobe.exe -ort <x64 的 onnxruntime.dll>
mesa\tests\out\arm64\ortdmlprobe.exe          # 开发板，环境设 RK_D3D12=1
```

电脑上 x64 用 1.24 以上、带 DirectML 执行提供程序的 `onnxruntime.dll` 时两项都通过，末行 `RESULT pass=2 fail=0 exit=0`；用系统自带的 `onnxruntime.dll`（1.17）时因 C API 版本不够记 `SKIP`。开发板上要设 `RK_D3D12=1`，并把上面三份 DLL 复制到程序目录；DirectML 的设备等级由 ONNX Runtime 选择，探针不改 `RK_D3D12_LEVEL`。

输出：每步一行 `ORTP-*`（`ORTP-ADAPTER`、`ORTP-DEVICE`、`ORTP-DML-LUID`、`ORTP-Y`、`ORTP-CHECK`、`ORTP-ERROR`），每项一行 `TEST <名> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> exit=<n>`。`ORTP-Y` 行给出 16 个元素的值与 fp32 位型，`ORTP-CHECK` 行写出首个不符的下标、期望位型与实际位型。DirectML 实际用的设备与所选 LUID 不同时，`ort_dml` 记 `FAIL reason=dml_adapter_mismatch`。

## 对驱动的要求

DirectML 与 ONNX Runtime 对 D3D12 驱动的要求、本驱动现在的回答与归属模块见 [design.md](design.md) 的"对驱动的要求"。

## DirectML 与 Windows ML 的现状

| 事实 | 依据 |
|---|---|
| DirectML 处于维护模式：只修安全与合规问题，新功能转到 Windows ML | `[网页: https://github.com/microsoft/DirectML][网页: https://learn.microsoft.com/en-us/windows/ai/directml/dml]` |
| Windows ML 基于 ONNX Runtime，支持 x64 与 ARM64；自带 CPU 与 DirectML（标为 legacy）两个执行提供程序 | `[网页: https://learn.microsoft.com/en-us/windows/ai/new-windows-ml/supported-execution-providers]` |
| 没有厂商执行提供程序的 GPU，Windows ML 用 DirectML 作为最后的处理 | 同上 |
| 按需下载的执行提供程序只有 AMD、NVIDIA、Intel、Qualcomm 与实验性的 WebGPU；WebGPU 那个走 Dawn 的 D3D12，期望功能等级 12_0 以上 | 同上；`[网页: https://learn.microsoft.com/en-us/windows/ai/new-windows-ml/webgpu-ep]` |
| 厂商要接入 Windows ML，按 ONNX Runtime 的插件接口写执行提供程序 | `[网页: https://onnxruntime.ai/docs/execution-providers/plugin-ep-libraries.html]` |

## Windows on ARM 上的使用者

| 使用者 | 走哪块硬件 | 本 GPU 有 D3D12 后能否受益 | 依据 |
|---|---|---|---|
| ONNX Runtime 的 DirectML 后端（NuGet） | 任意 D3D12 GPU；ARM64 要 DirectML 1.15.4、ORT 1.18 起 | 能 `[推断]` | `[网页: https://blogs.windows.com/windowsdeveloper/2024/08/29/directml-expands-npu-support-to-copilot-pcs-and-webnn/]` |
| ONNX Runtime 的 DirectML 后端（PyPI） | 只有 x64 的包 | ARM64 Python 用不上 | `[网页: https://pypi.org/project/onnxruntime-directml/]` |
| Edge、Chrome 的 WebNN | Chromium 已去掉 DirectML 目录，Windows 上走 ONNX Runtime（Windows ML） | 经 Windows ML 的 DirectML 作为最后的处理 `[推断]` | `[网页: https://chromium.googlesource.com/chromium/src/+/main/services/webnn/webnn_context_provider_impl.cc]` |
| Windows Studio Effects、照片的超分与重新打光 | NPU（Copilot+ 电脑） | 不能 | `[网页: https://learn.microsoft.com/en-us/windows/ai/apis/troubleshooting]` |
| Phi Silica | NPU；GPU 通道只支持 NVIDIA 与 AMD | 不能 | 同上 |
| Auto SR | 只支持 Snapdragon X 与 Intel Core Ultra 3 | 不能 | `[网页: https://support.microsoft.com/topic/5d6d95fa-cc02-4673-b62c-2c50f06385aa]` |
| Adobe Premiere、Capture One 等 | 经 DirectML 用 GPU 或 NPU | 程序是否有 ARM64 版、是否认本 GPU：未查到 | `[网页: https://blogs.windows.com/windowsdeveloper/2024/11/12/directml-unlocks-new-silicon-for-ai-experiences-across-windows-copilot-pcs/]` |

## 术语

| 术语 | 定义 |
|---|---|
| DirectML | 建在 D3D12 上的机器学习算子库。 |
| Windows ML | 基于 ONNX Runtime 的 Windows 推理接口。 |
| 执行提供程序（EP） | ONNX Runtime 里对接某类硬件的后端。 |
| 核心级（`1_0_CORE`） | 只计算设备的 D3D12 档。 |
| `1_0_GENERIC` | D3D12 给 ML 设备的档，用于 NPU。 |
