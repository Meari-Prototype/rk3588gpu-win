---
id: CMP-AI
title: AI 推理验证
paths: []
---
# AI 推理验证

本模块让 AI 推理框架（llama.cpp、ncnn 等）运行在本项目的 Vulkan 驱动上。框架是第三方程序，本模块不新增驱动接口，只管框架的要求、上板验证与按结果修改 Vulkan 驱动。

两个小模块：`CMP-AI-BENCH` 用 vkperf 在开发板的 Windows 与 Armbian 上测量 GPU 的原始能力，并写着色器转储与电脑上的重放怎样做；`CMP-AI-PERF` 按测量结果修改 Mali 编译器与 Vulkan 驱动。板上的 Vulkan 设备属性与框架要求的对照写在本文件下面两节。

## 职责

- 记录常见推理框架对 Vulkan 版本、扩展与特性的要求，对照 Vulkan 驱动报告的值。
- 用 vkperf 量 GPU 的算力与带宽，按推理框架暴露的问题修改 Mali 编译器与 Vulkan 驱动。
- 把板上暴露的 Vulkan 驱动问题移交对应模块修改。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 扩展与特性的实现 | [Vulkan 驱动](../../vulkan/README.md) |
| 计算派发、填充与拷贝 | [Vulkan 命令执行 › 计算](../../vulkan/commands/compute/README.md) |
| GPU 的算力与带宽 | [计算 › 算力与带宽](../README.md#算力与带宽) |
| NPU | 不属于本驱动，事实见[计算 › 相关硬件](../README.md#相关硬件)一节 |

## 板上的 Vulkan 设备

| 项 | 值 |
|---|---|
| 设备 | `Mali-G610 MC4`，驱动 `panvk`，类型集成 GPU |
| 版本 | 设备 Vulkan 1.4.335，一致性版本 1.4.1.2；加载器实例版本 1.3.301（开发板实测） |
| 子组 | 宽 16；片元与计算阶段，第 10 代且几何着色器模拟开关打开（`RK_VK_GS` 未设或不为 0）时另报顶点、外壳、域、几何四个阶段，网格另报（缺省开；`RK_VK_MESH=0` 时关）；BASIC、VOTE、ARITHMETIC、BALLOT、SHUFFLE、SHUFFLE_RELATIVE、CLUSTERED、QUAD、ROTATE |
| 计算限制 | 每组 1024 线程；共享内存 32768 字节；`maxStorageBufferRange` 4294967295 |
| 内存 | 1 个堆 9186 MiB；类型含 `DEVICE_LOCAL\|HOST_VISIBLE\|HOST_COHERENT\|HOST_CACHED` |
| 队列 | 1 个族，图形、计算、传输，2 个队列 |
| 推理框架 | llama.cpp 在开发板上运行通过，速度与原因见计算性能修复（`CMP-AI-PERF`）；ncnn 的 `benchncnn` GPU 档在开发板上运行通过（开发板实测） |

## 框架的要求与 Vulkan 驱动报告的特性

llama.cpp 的要求取自 `ggml/src/ggml-vulkan/ggml-vulkan.cpp` `[网页: https://raw.githubusercontent.com/ggml-org/llama.cpp/master/ggml/src/ggml-vulkan/ggml-vulkan.cpp]`；ncnn 取自 `src/gpu.cpp` `[网页: https://raw.githubusercontent.com/Tencent/ncnn/master/src/gpu.cpp]`，ncnn 没有硬性的最低 Vulkan 版本，扩展按有无开关。Vulkan 驱动一列取自 `mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c` 的 `get_physical_device_features` 与 `get_physical_device_properties`；本项目编写的代码不加依据标注。

| 要求 | llama.cpp | ncnn | Vulkan 驱动 |
|---|---|---|---|
| 实例版本 ≥ 1.2 | 硬性要求，否则报告 `Vulkan 1.2 required` | 不要求 | 满足 |
| `storageBuffer16BitAccess` | 硬性要求，否则报告 `Unsupported device` | 可选 | 报告支持 |
| FP16 运算 | 要 16 位存储、`VK_KHR_shader_float16_int8`、`shaderFloat16` | 可选 | 报告支持 |
| 整数点积 | 要扩展与 `integerDotProduct4x8BitPackedSignedAccelerated` | 只用于评分 | 报告支持 |
| 子组运算 | 各项分别开关 | 可选 | 计算阶段全报告 |
| 子组大小控制 | 可选，含 `computeFullSubgroups` | 可选 | 报告，最小与最大都是 16 |
| 协作矩阵 | 可选，要 FP16 输入、FP32 累加 | 可选 | 不报告 |
| NV 协作矩阵 2、bfloat16 | 可选 | 可选 | 不报告 |
| FP64 | 不使用 | 不使用 | 不报告 |
| 8 位存储、`shaderInt8`、`shaderInt64` | — | 可选 | 报告支持 |
| 共享内存 | 最小矩阵块放不下时报告 `Shared memory size too small` | — | 32768 字节；最小块放不放得下：未验证 |
| 单次分配 | 子分配块缺省 1 GiB，受最大分配限制 | — | 最大分配与最大缓冲都是 4 GiB−1 |

- 协作矩阵补不出来：Mali-G610 没有矩阵单元，见[计算 › 算力与带宽](../README.md#算力与带宽)。
- 在 Windows 的构建里 `get_physical_device_features` 不报告稀疏绑定，推理框架不使用它。

## 推理能到什么速度

| 项 | 内容 | 依据 |
|---|---|---|
| 生成 token | 受内存带宽限制，GPU 与 CPU 同量级；7B 的 Q4_0 模型上限约 10 token/s | `[推断]`，算法见[计算 › 算力与带宽](../README.md#算力与带宽) |
| 预填充与卷积网络 | 受算力限制，GPU 在 594 MHz 下 FP32 峰值约为 A76 四核的两倍 | `[推断]` |
| 参考数（Linux，OpenCL） | MLC LLM 在 Mali-G610 上解码：Llama-2-7B 2.5 token/s，RedPajama-3B 5 token/s | `[网页: https://blog.mlc.ai/2024/04/20/GPU-Accelerated-LLM-on-Orange-Pi]` |
| 频率差 | Windows 下缺省 594 MHz；Linux 上最高 1000 MHz | GPU 内核驱动的时钟测试记录 [testing.md](../../kmd/hw-access/power-clock/testing.md)；Mali-G610 的频率与电压档位见 [power-clock.md](../../external/mali-g610/power-clock.md) |

1.5B 模型在本板上的实测速度、慢在哪一处着色器、改掉的两处（子组归约、长派发拆成多次提交）与两项没有改的原因，见计算性能修复（`CMP-AI-PERF`）。

读带宽曾量出 3.5 TB/s，已查明不是驱动的问题：vkperf 的读着色器只写了 `layout(local_size_x_id = 0)`、没写 `local_size_x`，glslang 于是把那个特化常量的缺省值编成 1，而 `vkperf.c` 的 `LOCAL_SIZE` 是 256、派发组数按它算，不传特化数据时只派了应派线程的 1/256、只读了整块缓冲的 1/256，带宽仍按整块算，量出的数才对不上。四个 `*.comp` 现在同时写静态缺省值与 id（256/256/256/64），显式传入特化值的做法保留（两条路给出同一个工作组大小），见 `mesa/tests/vkperf/vkperf.c` 的 `init_objects`。

## 未验证

- GPU 与 CPU 生成的文本前 25 个词左右相同，之后不同。差别来自 GPU 与 CPU 的数值误差；是否还包含某个着色器的计算错误：未确认。

## 本目录的文件

两个小模块各在自己的目录里：[bench/](bench/README.md)、[perf-fixes/](perf-fixes/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [板上基准与对照](bench/README.md)（`CMP-AI-BENCH`）：vkperf 在 Windows 与 Armbian 上量算力与带宽并对照；着色器转储与电脑上的重放。
- [计算性能修复](perf-fixes/README.md)（`CMP-AI-PERF`）：子组归约、通用 shuffle 与 16 位 shuffle 改用跨车道指令 `CLPER`；长派发拆成多次提交；矩阵乘着色器的寄存器溢出改了八处；都已上板。推理速度不设目标，以 llama.cpp 固定基准指标跟踪。
<!-- docs-tree:end -->
