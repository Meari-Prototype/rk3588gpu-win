---
id: VK-CMD-SPV
title: SPIR-V 能力
paths:
  - mesa:src/panfrost/vulkan/panvk_nir_lower_shared.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_shared.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_ray_queries.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_mesh.c
  - mesa:src/compiler/spirv/vtn_variables.c
  - mesa:src/compiler/nir/nir_lower_explicit_io.c
  - mesa:src/vulkan/util/vk_physical_device_spirv_caps_gen.py
  - mesa:src/vulkan/registry/vk.xml
---
# SPIR-V 能力

VK_KHR_workgroup_memory_explicit_layout 与 VK_KHR_shader_untyped_pointers：工作组内存按显式布局与别名排布、无类型指针；前端用上游的 SPIR-V 转换，驱动负责共享内存的布局与大小。

## 职责

- 负责：工作组内存的排布与降低。共享变量降成显式类型与 32 位偏移的显式 IO，随后删掉已无引用的共享变量。显式布局（块的成员带显式偏移、块之间可别名）由 `nir_lower_explicit_io.c` 的 `nir_assign_shared_var_locations` 从当前的共享内存大小起排位置；普通布局由 `lower_vars_to_explicit` 按 std430 排。两处共用 `panvk_nir_lower_shared.c` 的 `panvk_lower_shared_memory`。
- 负责：与光线查询共享栈的排布次序。光线查询的计算着色器在预处理时先降一次共享变量，此时 `info.shared_size` 是应用已占的共享内存，共享栈排在它之后；`panvk_lower_nir` 的第二次降低不改变这个大小。排布次序见 [design.md](design.md)。
- 负责：无类型指针在驱动侧的落点。`SPV_KHR_untyped_pointers` 的指令由上游的 SPIR-V 前端转成 NIR 的指针与访问链，驱动只按 32 位偏移降共享内存、按 64 位地址降全局内存。
- 不负责：SPIR-V 到 NIR 的转换。显式布局块的接口类型、`info.shared_memory_explicit_layout` 的置位，以及 `OpUntypedVariableKHR`、`OpUntypedAccessChainKHR` 一族指令的解析都在上游的 `src/compiler/spirv/vtn_variables.c`。
- 不负责：SPIR-V 能力的开关。`WorkgroupMemoryExplicitLayoutKHR` 与 `UntypedPointersKHR` 由 `vk_physical_device_spirv_caps_gen.py` 按 `vk.xml` 从特性位生成，物理设备报出特性位之后自动打开，本模块不改能力表。
- 不负责：特性位与设备扩展的报出，归[设备档案](../../device-memory/profiles/README.md)（`VK-DEV-PROF`）。
- 不负责：共享内存的显存分配与每核实例数，归[计算](../compute/README.md)（`VK-CMD-COMP`）。

## 边界

- 显式布局按扩展只适用于计算着色器的 `Workgroup` 存储类；网格与任务阶段用普通布局。两段都在 `panvk_lower_nir` 里按同一处降低，网格主段降低在它之后追加自己的计数字节（见 [design.md](design.md) 的"网格与任务着色器"）。
- 无类型指针只在 v9 起报。上游只在 Valhall 及以后报出这一能力：Bifrost（v6、v7）上 8 位向量经无类型指针读取有问题，v9 之前的架构不启用。
- 驱动的共享内存大小是排位置的结果，不是应用的声明值：别名块只占一次，非别名块依次排在其后。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_nir_lower_shared.c`、`panvk_nir_lower_shared.h` | 共享变量的降低：显式类型、32 位偏移的显式 IO、删掉已无引用的共享变量；`panvk_shared_type_info` 按向量与标量换算字节数与对齐 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | `panvk_preprocess_nir`（光线查询的计算着色器先降一次共享变量，再降光线查询），`panvk_lower_nir`（用工作组内存的阶段降一次） |
| `src/panfrost/vulkan/panvk_nir_lower_ray_queries.c` | 光线查询共享栈的放置：`init_ray_query_vars` 把栈排在 `info.shared_size` 之后并加大 `shared_size` |
| `src/panfrost/vulkan/panvk_nir_lower_mesh.c` | 网格与任务主段的降低在主段之前完成共享变量的降低，主段在应用共享内存之后 8 字节放两个计数 |
| `src/compiler/spirv/vtn_variables.c` | 上游：显式布局的接口类型与 `shared_memory_explicit_layout`，无类型变量与无类型访问链的转换 |
| `src/compiler/nir/nir_lower_explicit_io.c` | 上游：`nir_assign_shared_var_locations`、`lower_vars_to_explicit`、显式 IO 的降低与 `nir_remove_dead_variables` 的配合 |
| `src/vulkan/util/vk_physical_device_spirv_caps_gen.py` | 上游：按 `vk.xml` 从物理设备的特性位生成 SPIR-V 能力 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 设备与内存](../../device-memory/README.md)（`VK-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[AI 推理验证](../../../compute/ai-inference/README.md)（`CMP-AI`）、[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`）、[光栅化补齐](../../raster/README.md)（`VK-RAST`）、[Vulkan 窗口显示与应用验证](../../wsi/README.md)（`VK-WSI`）、[窗口表面与交换链](../../wsi/swapchain/README.md)（`VK-WSI-SWAP`）、[桌面会话中的显示](../../wsi/session-display/README.md)（`VK-WSI-SESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：共享内存的排布次序、两次降低为什么可重入、与 RADV 的对照、网格与任务阶段的先后。
- [testing.md](testing.md)：主机单测的四个输入、运行命令与开发板测试的九项判据。
- [board-checks.psd1](board-checks.psd1)：开发板切片 `spv-caps`（`vkcompute -wgexp -untyped`）。
