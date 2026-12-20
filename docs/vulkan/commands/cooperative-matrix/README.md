---
id: VK-CMD-CMAT
title: 协作矩阵
paths:
  - mesa:src/panfrost/vulkan/panvk_nir_lower_cooperative_matrix.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_cmat_emul.c
  - mesa:src/panfrost/vulkan/panvk_nir.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/compiler/nir/nir_lower_cooperative_matrix.c
  - mesa:src/panfrost/compiler/bifrost/valhall/ISA.xml
  - mesa:src/compiler/spirv/vtn_cmat.c
  - mesa:src/panfrost/vulkan/tests/panvk_cmat_lower_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_nir_simt.c
---
# 协作矩阵

VK_KHR_cooperative_matrix：移植上游 PanVK 的 4×4 块降低；v10 没有 MMUL 指令，用子组洗牌加乘加模拟，缺省不报（`RK_VK_CMAT=1` 才报），v11 及以后用 MMUL、缺省报出。

## 职责

- 负责：把应用声明的协作矩阵形状切成硬件指令能处理的 4×4 块。入口是 `panvk_nir_lower_cooperative_matrix`（`panvk_nir_lower_cooperative_matrix.c`），先调公共的 `nir_lower_cooperative_matrix_flexible_dimensions`（分块粒度为 M = N = 4、K = 4 或 16），再把矩阵类型换成每线程持一个向量的类型，最后把 `cmat_*` 内部指令降成对这个向量的读写与乘加。
- 负责：`cmat_load`、`cmat_store` 的读写布局。每个线程按 ℓ 只读自己持有的矩阵元素，缓冲的行距、行列主序由指令的 `matrix_layout` 决定。行距以指针目标为单位：换算成寻址的元素时按目标的字节数除以元素的字节数（`uvec2` 目标是 4 个 fp16、`uint` 目标是 2 个、标量的 `float16_t` 目标是 1 个），不是按目标的向量分量数——fp16 的协作矩阵可以从 32 位整数类型的目标读、两个半精度打在一个字里，ncnn 的 `*_cm.comp` 一族就这样取数。
- 负责：`cmat_muladd` 的打包。fp32 每线程一个 32 位寄存器；fp16 的 A 沿 K、B 沿 N 每线程打包两个半精度；8 位整数沿 K 每线程打包四个字节。累加矩阵不打包，每线程一个元素；MMUL 的累加器在硬件上是 32 位 fp32，所以累加矩阵声明成 `float16_t` 时乘加前扩到 f32、算完收敛回 f16 再存回（fp16 的两个操作数相乘在 f32 里精确，累加按 f32 舍入）。乘法的符号取 `OpCooperativeMatrixMulAddKHR` 操作数上的符号位，不取声明类型。
- 负责：v10 上的乘加模拟。`panvk_nir_lower_cmat_emul`（`panvk_nir_lower_cmat_emul.c`）把每条 `cmat_muladd_pan` 换成 8 次子组洗牌加标量乘加（8 位整数用 `sdot_4x8_iadd` 或 `udot_4x8_uadd`）。v11 及以后不运行，保留 MMUL。
- 不负责：SPIR-V 到 NIR 的转换。`OpTypeCooperativeMatrixKHR`、`OpCooperativeMatrixLoadKHR` 一族由上游 `src/compiler/spirv/vtn_cmat.c` 转成 `cmat_*` 内部指令，并置 `info.cs.has_cooperative_matrix`。
- 不负责：MMUL 指令的编码与寄存器分配（`src/panfrost/compiler/bifrost/`），归 [Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）的 [Mali 编译器](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC-COMP`）。
- 不负责：`VK_KHR_cooperative_matrix` 的扩展与特性报出、`RK_VK_CMAT` 开关、`vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR` 的属性表，归 [设备档案](../../device-memory/profiles/README.md)（`VK-DEV-PROF`）。
- 不负责：开发板的 `vkcompute -cmat` 探针与切片，归 `TST-BRD-PROBE` 与 [测试](testing.md)。

## 边界

- 只在计算阶段。规范要求 `cooperativeMatrixSupportedStages` 只能有计算位；驱动也只在这个阶段运行本降低。
- 只有子组范围（`gl_ScopeSubgroup`）。工作组的线程网格与子组无关。
- 子组大小为 16（`pan_subgroup_size`，v9 起）。协作矩阵指令按规范在子组一致的控制流里执行；工作组大小不是 16 的倍数时末尾子组不满，结果未定义。规范与一致性测试都用满子组。
- 模拟的正确性以"读、乘加、写三步合起来等于矩阵乘加"为准：模拟保留上游的块布局，只把硬件 MMUL 换成洗牌加乘加，不另立一套读写。
- 报出与否按架构：v10 缺省不报、`RK_VK_CMAT=1` 才报，v11 及以后缺省报出、`RK_VK_CMAT=0` 关闭。理由见"开关"一节；关闭时扩展不报出，`vkcompute -cmat` 写 `SKIP reason=no-extension`。取值的判定、日志行与属性表的完整对照见本文件"开关"一节与 [reference.md](reference.md)。

## 开关

`RK_VK_CMAT` 是协作矩阵的总开关。v10 缺省不报、恰好是 `1` 时才报；v11 及以后照 `RK_VK_RT` 的约定，不设与空串打开、恰好是 `0` 时关闭、其余文本打开。v6～v9 一律不报（子组不是 16，模拟的前提不成立）。建物理设备时读一次，判定由纯函数 `panvk_cmat_enabled_for_arch`（`panvk_cmat_switch.h`）完成。日志只写一行：

```
panvk: cooperative matrix support <enabled|disabled|not supported> (v<n>, RK_VK_CMAT=<值或 unset>); MMUL is <available|emulated with subgroup shuffles>
```

v10 没有 MMUL，乘加由子组洗牌加乘加模拟，日志写 `emulated with subgroup shuffles`；v11 及以后写 `available`。不报时扩展 `VK_KHR_cooperative_matrix`、特性 `cooperativeMatrix` 与 `vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR` 的六个属性组都不报，属性里的 `cooperativeMatrixSupportedStages` 为 0。六组属性与开关取值的完整表见 [reference.md](reference.md)。

理由：v10 上的协作矩阵乘加是模拟出来的，一条 4×4×4 的 fp16 乘加要 8 次 CLPER 洗牌、半字拆包与 4 次 ffma（二十条左右的指令）才顶一条 MMUL；报出扩展之后 ncnn 的 `*_cm.comp` 与 llama.cpp 的协作矩阵后端会从它们自己调好的内核换到这条路上，板上实测慢一到两个量级（提示处理 0.37 t/s，CPU 对照 76.65 t/s）。v11 及以后有 MMUL，同一条路快得多，缺省报出。开关本身保留，用来在开发板上打开与关掉对照。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_nir_lower_cooperative_matrix.c` | 分块、矩阵类型重映射、`cmat_*` 内部指令的降低（由上游 mesa 的同一文件移植） |
| `src/panfrost/vulkan/panvk_nir_lower_cmat_emul.c` | v10 的乘加模拟：8 次洗牌、标量乘加、8 位点积 |
| `src/panfrost/vulkan/panvk_nir.h` | 两个降低的声明 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | `panvk_lower_nir` 在描述符与显式 IO 降低之前调这两个降低 |
| `src/compiler/nir/nir_lower_cooperative_matrix.c` | 公共的分块降低（上游，只读）：`nir_lower_cooperative_matrix_flexible_dimensions` |
| `src/panfrost/compiler/bifrost/valhall/ISA.xml` | MMUL 的语义（上游定义）：4×4、每线程一个元素或一组打包元素、D 不得与 A、B 同寄存器 |
| `src/compiler/spirv/vtn_cmat.c` | 上游的 SPIR-V 转换 |
| `src/panfrost/vulkan/tests/panvk_cmat_lower_test.c` | 主机单测，见 [testing.md](testing.md) |
| `src/panfrost/vulkan/tests/panvk_nir_simt.c` | 主机单测用的 NIR 子组执行器：16 个线程同步执行降低后的直线 NIR，核对开发板用例的乘加结果 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[AI 推理验证](../../../compute/ai-inference/README.md)（`CMP-AI`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）、[光栅化补齐](../../raster/README.md)（`VK-RAST`）、[Vulkan 窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../../wsi/session-display/README.md)（`VK-WSI-SESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：4×4 块里线程号与（行，列）的对应、模拟的取法与理由、精度。
- [reference.md](reference.md)：`RK_VK_CMAT` 的取值、日志行、六组属性的 M/N/K 与类型。
- [testing.md](testing.md)：主机单测的四项检查（含按开发板用例执行降低后的 NIR）、输入与期望值、运行命令，以及开发板探针 `vkcompute -cmat` 的判据。
- [board-checks.psd1](board-checks.psd1)：开发板切片 `VK-CMD-CMAT:cmat` 的判据。
