# DirectML 与 ONNX Runtime 的测试

本文件写两个探针的编译、运行方法、结果行、判据与验证记录。组件介绍见 [README.md](README.md)，对驱动的要求与设计选择见 [design.md](design.md)。

## 编译

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only dmlprobe -Src <mesa 源码目录>
```

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only ortdmlprobe -Src <mesa 源码目录>
```

结果：末行 `BUILD-TESTS PASS arch=<架构> programs=1 warnings=0 machine=<X64|ARM64>`。产物在 `mesa\tests\out\<架构>\`。

`ortdmlprobe` 编译时要加 `-OrtInclude <ONNX Runtime 1.24.4 的 build\native\include>`，头文件只读引用，不复制进仓库。

## `dmlprobe`

```
mesa\tests\out\x64\dmlprobe.exe -warp
```

开发板上：

```
.\dmlprobe.exe
```

开发板上 D3D12 缺省打开，不必设 `RK_D3D12`。缺省（等级上限 11_0）运行一次；`RK_D3D12_LEVEL=generic` 时探针按 ML 档（`1_0_GENERIC`）请求设备，读数见验证记录。探针缺省请求的核心级只是最低等级，缺省运行得到的设备最高等级是 11_0、建直接队列；要核核心级设备（计算队列与 DirectML 在核心级交来的着色器），另设 `RK_D3D12_LEVEL=core` 运行一次，驱动等级截到核心级。选项见 [README.md](README.md) 的表。

结果行：

- 建设备后一行 `DMLP-QUEUE type=<compute|direct> level=<等级> (0x<值>) level_from=<max_fl|request> by=<level|option>`：设备的最高功能等级低于 9_1（核心级 `1_0_core`、`1_0_generic`）时建计算队列与计算命令列表，否则建直接队列。核心级设备只有计算与复制队列 `[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\core-feature-levels.md:71]`，官方样例在核心级设备上同样建计算队列 `[参考: ext-src\ms-directml-samples\Samples\DirectMLNpuInference\main.cpp:133]`。`1_0_generic` 允许哪些队列未查到原文，按样例同样建计算队列 `[推断]`：样例先按 `1_0_GENERIC` 建设备、失败再按核心级建，两种设备上建的都是计算队列 `[参考: ext-src\ms-directml-samples\Samples\DirectMLNpuInference\main.cpp:76、:89、:133]`。`level_from=request` 表示等级查询失败，按请求的等级判断。
- `-queue compute` 不看等级、强制建计算队列，这时 `by=option`。它只供电脑自测：WARP 的最高等级是 12_0，缺省走直接队列，加这一项才能在电脑上核计算队列这一路。
- 建队列失败时一行 `DMLP-ABORT reason=CreateCommandQueue type=<compute|direct> hr=<返回码>`，四项记 `SKIP reason=no_command_queue`。
- 每步一行 `DMLP-RUN name=<项> step=<create_op|compile|init|bind|dispatch|readback> hr=<返回码>`。
- 每个不符一项一行 `DMLP-CHECK` 或 `DMLP-SAMPLE`，写首个不符的下标、期望值与实际值，含十六进制位型。
- 每项一行 `TEST <名> PASS|FAIL|SKIP`。
- 末行 `RESULT pass=<n> fail=<n> exit=<n>`。

判据：

| 子测试 | 通过的条件 |
|---|---|
| `dml_add` | 每个元素等于 CPU 的 `a+b`；抽样值与 double 累加的总和等于 [README.md](README.md) 表里的值 |
| `dml_gemm` | 逐元素相等；三个抽样值与总和等于表里的值 |
| `dml_conv` | 逐元素相等；三个抽样值与总和等于表里的值 |
| `dml_add_f16` | 设备支持 fp16 张量时逐元素相等；不支持时记 `SKIP`，并写出 `DML_FEATURE_TENSOR_DATA_TYPE_SUPPORT` 的返回码 |

- 电脑上 WARP 的末行是 `RESULT pass=4 fail=0 exit=0`；WARP 不支持 fp16 张量时是 `pass=3`，另有一行 `TEST dml_add_f16 SKIP`。
- 设备被移除时打印 `DMLP-REMOVED` 与 `GetDeviceRemovedReason()`，其后的项记 `SKIP reason=device_removed`。
- `compile` 一步回 `0x887a0005`、`DMLP-REMOVED d3d12=0x887a0020` 时，先在驱动日志里找这一步的 `pfnCreatePipelineState` 行：驱动拒绝建管线状态（例如翻译失败回 `E_INVALIDARG`）之后运行时以 `0x887a0020` 移除设备，驱动到拆队列时才记 `first seen at pfnDestroyCommandQueue`。判读见 [design.md](design.md) 的"算子编译失败时设备被移除"。
- 任一 `FAIL` 行的 `step` 指出建算子、编译、初始化、绑定、派发与读回中失败的一步，`hr` 是这一步的返回值。
- DirectML 的算子着色器是 SM 5 DXBC。运行时先转成 DXIL 再交驱动，D3D12 用户态驱动日志因此把它记作 `cs_6_0, <字节数> bytes`（开发板实测 `dml_gemm` 的第 4 个计算管线：原件 `cs_5_0`、8840 字节的 DXBC，驱动收到 7696 字节的 DXIL）。半精度加法的着色器驱动记作 `cs_6_2`（开发板实测），SM 5 没有 16 位类型，这份是 DirectML 直接交来的 DXIL `[推断]`。翻译失败时驱动写一行 `d3d12_shader_dxil_translate: <步骤> failed: ...`，建管线状态回 `E_INVALIDARG`，进程不结束，见 [dxil-spirv 接入的设计](../../shaders/dxil-spirv/design.md)的"翻译库内的断言"。
- 取驱动收到的着色器：设 `RK_D3D12_DUMP_SHADERS=1` 与 `RK_D3D12_DUMP_DIR=<目录>`（例如探针的工作目录 `.`），`d3d12umd-<进程号>-<哈希>.dxil` 在交翻译库之前写出，翻译中途进程结束时也在盘上。`dml_gemm` 着色器的离线翻译单测（原件是微软二进制、不入库，单测改用照它的形状自写、运行时经本机 fxc 与 `dxilconv` 现编的着色器）见 [dxil-spirv 接入的测试](../../shaders/dxil-spirv/testing.md)。

## `ortdmlprobe`

```
mesa\tests\out\x64\ortdmlprobe.exe -ort <x64 的 onnxruntime.dll>
```

开发板上把三份 DLL 放在 `ortdmlprobe.exe` 所在目录，再运行：

```
.\ortdmlprobe.exe
```

结果行：每步一行 `ORTP-*`（`ORTP-ADAPTER`、`ORTP-DEVICE`、`ORTP-DML-LUID`、`ORTP-Y`、`ORTP-CHECK`、`ORTP-ERROR`），每项一行 `TEST <名> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> exit=<n>`。

判据：

- `ort_cpu` 与 `ort_dml` 的 16 个 `Y` 元素的 fp32 位型与 [README.md](README.md) 写出的期望值相同。
- `ort_dml` 另要求 DirectML 实际使用的 D3D12 设备的 LUID 等于所选适配器；不同时记 `FAIL reason=dml_adapter_mismatch`。
- 载入的 `onnxruntime.dll` 没有 C API 版本 24，或是只读的最小构建时，两项记 `SKIP reason=runtime_unavailable`，并写出版本与原因。
- 电脑上 x64 用 1.24 以上、带 DirectML 执行提供程序的 `onnxruntime.dll` 时末行 `RESULT pass=2 fail=0 exit=0`；用系统自带的 1.17 时因 C API 版本不够记 `SKIP`。

## 电脑自检

- 两个架构编译各一次，末行 `BUILD-TESTS PASS arch=<架构> programs=1 warnings=0 machine=<X64|ARM64>`。
- `dmlprobe -warp` 末行 `RESULT pass=4 fail=0 exit=0`。
- `dmlprobe -warp -queue compute` 有一行 `DMLP-QUEUE type=compute … by=option`，末行 `RESULT pass=4 fail=0 exit=0`。
- `ortdmlprobe` 用 1.24 的 `onnxruntime.dll` 末行 `RESULT pass=2 fail=0 exit=0`。
- `dumpbin /dependents` 只有系统 DLL，没有 `DirectML.dll` 与 `onnxruntime.dll`。

## 验证记录

| 日期 | 驱动包 | 运行 | 现象 | 结论 |
|---|---|---|---|---|
| 2026-11-26 | 未取 | `dmlprobe -warp`，x64 | `RESULT pass=4 fail=0 exit=0` | 通过。四个算子的结果与 CPU 参照逐位相同 |
| 2026-11-27 | 未取 | `dmlprobe -warp -queue compute` 与 `dmlprobe -warp`，x64 | `max_fl=12_0 (0xc000)`；前者 `DMLP-QUEUE type=compute … by=option`，后者 `type=direct … by=level`；两次都是四项 PASS，`RESULT pass=4 fail=0 exit=0` | 通过。四个算子在计算队列上的结果与 CPU 参照逐位相同；本驱动核心级设备上的计算队列要上板核 |
| 2026-11-26 | 未取 | `ortdmlprobe`，x64，1.24 的 `onnxruntime.dll` | `RESULT pass=2 fail=0 exit=0` | 通过。CPU 与 DirectML 两个执行提供程序的 16 个元素相同 |
| 2026-11-27 | 30.0.1127.640 | 开发板 ARM64 与 x64，`dmlprobe`（缺省等级；当时的驱动缺省报核心级） | `level=1_0_core level_source=default`；`DMLP-DEVICE hr=0x00000000 request=1_0_core ... max_fl=1_0_core (0x1000)`；`DMLP-ABORT reason=CreateCommandQueue hr=0x80070057`；四项 `SKIP reason=no_command_queue`；`RESULT pass=0 fail=0 exit=1` | 不通过。探针在 1_0_CORE 设备上建直接命令队列（`D3D12_COMMAND_LIST_TYPE_DIRECT`），驱动日志没有拒绝行 |
| 2026-11-27 | 30.0.1127.640 | 开发板 ARM64 与 x64，`dmlprobe`，`RK_D3D12_LEVEL=11_0` | `max_fl=11_0 (0xb000)`；`TEST dml_add PASS`（`elements=1048576 mismatch=none`）；`DMLP-RUN name=dml_gemm step=create_op hr=0x00000000` 之后 `exit=-1073740791`，没有 `RESULT` 行。ARM64 尾行 `Assertion failed: getTypeClass(scalarTypeId) == OpTypeInt \|\| getTypeClass(scalarTypeId) == OpTypeFloat, file ...\dxil-spirv\third_party\glslang-spirv\SpvBuilder.h, line 198`；D3D12 用户态驱动日志末行是第 4 个计算管线（`cs_6_0`，7696 字节）的 `shader cache miss` | 不通过。加法算子结果正确；GEMM 算子的着色器在 DXIL 到 SPIR-V 的翻译中断言 |
| 2026-11-28 | 30.0.1128.908 | 开发板 ARM64 与 x64，`dmlprobe`（缺省等级：探针请求 `1_0_CORE`，当时的驱动缺省报核心级） | `max_fl=1_0_core (0x1000)`，`DMLP-QUEUE type=compute … by=level`；`dml_add`、`dml_gemm`、`dml_conv` `PASS`；`DMLP-CAPS fp16 hr=0x00000000 supported=1`；`DMLP-RUN name=dml_add_f16 step=compile hr=0x887a0005`，`DMLP-REMOVED d3d12=0x887a0020 dml=0x887a0020`，`TEST dml_add_f16 FAIL step=compile hr=0x887a0005`；`RESULT pass=3 fail=1 exit=1`。驱动日志：半精度着色器（`cs_6_2`，1716 字节，散列 `454e1e81adcd4db70ebaac06a20aad1e`）`convert failed: dxil_spv_result=-2, … reason=SSBO offset buffer must be a bindless buffer.`，`pfnCreatePipelineState` 回 `E_INVALIDARG (0x80070057)`；之后 `pfnDestroyCommandQueue` 拆队列前的 CPU 等待回 `VkResult -4`，`device … removed: first seen at pfnDestroyCommandQueue` | 部分通过。核心级设备上的计算队列一路正常，三个 fp32 算子与 CPU 参照逐位相同。半精度加法不通过：偏移数组绑定的取值不合翻译库的要求，驱动拒绝建管线状态，运行时随后移除设备（[design.md](design.md) 的"算子编译失败时设备被移除"）；绑定的取值已改正，要上板复核 |
| 2026-11-28 | 30.0.1128.908 | 开发板 ARM64 与 x64，`dmlprobe`，`RK_D3D12_LEVEL=11_0` | `max_fl=11_0 (0xb000)`，`DMLP-QUEUE type=direct … by=level`；四项 `PASS`，`DMLP-CHECK name=dml_add_f16 elements=4096 mismatch=none`，`DMLP-SUM name=dml_add_f16 sum=-440.5 expected=-440.5`；`RESULT pass=4 fail=0 exit=0`；输出与驱动日志都没有 `Assertion failed`。半精度着色器是另一份（`cs_6_2`，2768 字节，散列 `bafd662169f15128444d318c7f2556fa`），建成行 `resources srv=0 uav=3 cbv=1` | 通过。GEMM 着色器的翻译断言已不再出现，四个算子与 CPU 参照逐位相同 |
| 2026-12-15 | 30.26.1215.1647 | 开发板 ARM64，`RK_D3D12=1`，`dmlprobe` 缺省等级、`RK_D3D12_LEVEL=11_0`、`RK_D3D12_LEVEL=core` 与 `-dml <DirectML.dll 所在目录>\DirectML.dll`（再发行版 1.15.4）各一次 | 缺省、`11_0` 与再发行版：`DMLP-QUEUE type=direct level=11_0 (0xb000) level_from=max_fl by=level`；`core`：`DMLP-QUEUE type=compute level=1_0_core (0x1000)`；四次都是 `dml_add`、`dml_gemm`、`dml_conv`、`dml_add_f16` 四项 `PASS`，`RESULT pass=4 fail=0 exit=0` | 通过。11-28 核心级 `dml_add_f16` 编译时设备移除（偏移缓冲绑定）一项已修好 |
| 2026-12-15 | 30.26.1215.1807 | 开发板 ARM64，`dmlprobe`，`RK_D3D12_LEVEL=generic`（探针按 `1_0_GENERIC` 请求） | `DMLP-DEVICE hr=0x00000000 request=1_0_generic … max_fl=1_0_generic (0x100)`，`DMLP-QUEUE type=compute level=1_0_generic`；四项都是 `DMLP-RUN … step=compile hr=0x887a0004`、`TEST … FAIL step=compile hr=0x887a0004`，`RESULT pass=0 fail=4 exit=1` | 已知限制：ML 档设备建得成，但 DirectML 在 ML 档设备上只走元命令，本驱动对元命令回答不支持，编算子返回 `DXGI_ERROR_UNSUPPORTED`。开关缺省不回答这一档，样例按 ML 档建设备失败后回落核心级，核心级四项通过（上一行） |
| 2026-12-15 | 30.26.1215.1647 | 开发板 ARM64，`ortdmlprobe`（ONNX Runtime 1.24 与 DirectML 1.15.4 的三份 DLL 在程序目录） | `ORTP-DEVICE index=1 luid=0:2e58d95 desc="RK3588 GPU" reason=render_not_indirect`；`TEST ort_cpu PASS`；`ORTP-DML-LUID want=0:2e58d95 actual=0:2e58d95 match=1`；`TEST ort_dml PASS`；`RESULT pass=2 fail=0 exit=0` | 通过。DirectML 执行提供程序选中本 GPU，结果与 CPU 执行提供程序相同 |
