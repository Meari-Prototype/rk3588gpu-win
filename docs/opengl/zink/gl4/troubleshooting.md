# OpenGL 4.x 的排障

本文件写 `glprobe -gl4` 各子测试失败时的现象、原因与处理。判定与读数的判读见 [testing.md](testing.md) 的"`-gl4` 的判定"一节，读回经过的路径见 [design.md](design.md#纹理视图的整数读回)。

| 现象 | 原因 | 处理 |
|---|---|---|
| `gl43_texture_view` 失败：`raw_first_mismatch` 与 `raw_mismatch` 都是 `4096 of 4096`、第一处 `value=0,0,0,0`，`image_mismatch` 与两项 `base_mismatch` 都为 0；`PANVK_DEBUG=noafbc`、`ZINK_DEBUG=noreorder`、`PANVK_DEBUG=sync` 都不改变读数 | 整数读回所走的 blit 中，`u_blitter` 的片段着色器以无符号整数取数，输出变量却是浮点（`tgsi_to_nir` 置 `untyped_color_outputs`，zink 转 SPIR-V 时没有按它补类型）。Vulkan 规定输出类型与附件格式不符时结果未定义；PanVK 按浮点寄存器格式写 `R32G32B32A32_UINT`，整数的位型被换成 0 | zink 的 `type_untyped_fs_outputs`（`zink_compiler.c`）按取数指令的类型把这类输出改成整数，见 [design.md](design.md#根因：片段输出的类型与渲染目标不符)。改动后读数仍为 0 时，用 `ZINK_DEBUG=spirv` 取这次 blit 的片段着色器，核对输出变量是否为 `OpTypeVector %uint 4` |
| 只在 `MESA_COMPUTE_PBO=1` 下 `gl43_texture_view` 失败，读数与上一行相同；电脑上经 NVIDIA 的 Vulkan 驱动同样失败 | 计算着色器读回一支（`st_GetTexSubImage_shader`，`st_pbo_compute.c`）的转换参数 `struct pbo_data` 在 MSVC 布局下为 20 字节：`uint16_t alignment : 2` 不与相邻的 `uint8_t` 位域共用存储单元，`channels`、`integer` 等后移到着色器所取的 16 字节之外，整数格式转换为 0。与 PanVK 无关 | 照上游把 `alignment` 改为 `uint8_t` 并加 `sizeof == 16` 的 `static_assert`，见 [design.md](design.md#MESA_COMPUTE_PBO=1%20一支)。改后仍失败时，用 `clang-cl -Xclang -fdump-record-layouts` 核对 `struct pbo_data` 的布局 |
