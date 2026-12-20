# OpenGL 4.x 的设计

本文件写 OpenGL 库报告的版本怎样得出、4.0 与 4.1 各依赖什么、双精度的实现与判法，以及设计选择。职责与代码位置见 [README.md](README.md)。

## 版本怎样得出

### mesa 的版本判定

`compute_version`（`src/mesa/main/version.c`）对 4.0～4.6 每一级写一组条件，条件之间是"且"：一串扩展位、一串常量下限、一个 GLSL 版本下限。每一级再与上一级相与，因此报告的是全部条件都满足的最高一级。

各级新增的条件如下。

| 级 | 常量下限 | 扩展位与 GLSL |
|---|---|---|
| 4.0 | 无 | 11 个扩展位；GLSL 400 |
| 4.1 | 最大纹理 16384、最大渲染缓冲 16384、立方体 15 级、三维 12 级、数组 2048 层 | `ARB_ES2_compatibility`、`ARB_shader_precision`、`ARB_vertex_attrib_64bit`、`ARB_viewport_array`；GLSL 410 |
| 4.2 | 无 | 9 个扩展位；GLSL 420 |
| 4.3 | 顶点着色器的 uniform 块不少于 14 个 | 15 个扩展位；GLSL 430 |
| 4.4 | 顶点属性的最大步长不少于 2048 字节 | 6 个扩展位；GLSL 440 |
| 4.5 | 无 | 7 个扩展位；GLSL 450 |
| 4.6 | 无 | 9 个扩展位；GLSL 460 |

- 扩展位由 `st_extensions.c` 从 pipe 能力换成。`ARB_gpu_shader5` 仅看 GLSL 版本不低于 400；`ARB_gpu_shader_fp64` 与 `ARB_vertex_attrib_64bit` 仅看 `caps.doubles`；`ARB_tessellation_shader` 要求细分控制着色器的 `max_instructions` 大于 0。
- 常量也由 `st_init_limits` 从 pipe 能力换算：`MaxTextureSize` 取 `max_texture_2d_size` 再钳到 `1 << 16`；`MaxRenderbufferSize` 取 `MaxTextureSize`；立方体与三维的层级数钳到 `MAX_TEXTURE_LEVELS`（17）。
- 判定用的 GLSL 下限取自屏的 `glsl_feature_level`，zink 报 460，因此 4.1～4.6 的 GLSL 条件不构成缺口。
- 上下文建好之后，`_mesa_compute_version` 按 `ctx->Version * 10` 覆写写给应用的 GLSL 版本。因此 `GL_SHADING_LANGUAGE_VERSION` 随报告的版本一起变化，不是独立的能力位；版本停在 4.0 时它会显示 4.00。

### zink 的换算

- 细分与几何着色器：`zink_init_shader_caps` 仅在 Vulkan 报 `tessellationShader` 且驱动有 `VK_KHR_maintenance2` 时填写细分控制与细分求值两级的着色器能力；几何着色器要求 `geometryShader`。能力为 0 时，`st_extensions.c` 不打开对应的扩展位。
- 图像上限（`zink_screen.c` 的屏初始化）：
  - `max_texture_2d_size = MIN3(maxImageDimension1D, maxImageDimension2D, 16384)`。
  - `max_texture_3d_levels = 1 + log2(maxImageDimension3D)`。
  - `max_texture_cube_levels = 1 + log2(maxImageDimensionCube)`。
  - `max_texture_array_layers = maxImageArrayLayers`。
- 双精度：`caps->doubles` 恒为真。Vulkan 不报 `shaderFloat64` 时，`zink_compiler.c` 把 `nir_options.lower_doubles_options` 置为全部位，双精度运算在编译期全部换成软件实现。

### 本项目的 GPU 上的取值

下表的"放开前"是开发板实测的取值（`glprobe -caps`），"放开后"是按代码换算的结果。

| 项 | Vulkan 侧（放开前 → 放开后） | zink 换算 | 4.1 的下限 | 判定 |
|---|---|---|---|---|
| 最大二维纹理 | 16383 → 65536 | 16383 → 16384（钳到 16384） | 16384 | 放开前不足，放开后满足 |
| 最大渲染缓冲 | 同上 | 16383 → 16384 | 16384 | 放开前不足，放开后满足 |
| 立方体层级 | 16383 见方 → 65536 | 14 级 → 17 级 | 15 级 | 放开前不足，放开后满足 |
| 三维层级 | 512 见方 → 65536 | 10 级 → 17 级 | 12 级 | 放开前不足，放开后满足 |
| 数组层数 | 65536 | 65536 | 2048 | 满足 |

`GL_SHADING_LANGUAGE_VERSION` 不在上表：它由报告的版本反推（`ctx->Version * 10`），版本为 4.0 时显示 4.00，为 4.6 时显示 4.60。

## 4.0 由什么满足

- 细分：Mali-G610 没有细分硬件。PanVK 把外壳着色器、细分器与域着色器三段分别放在计算程序与硬件顶点着色器上执行，并向 Vulkan 报 `tessellationShader` 为真。zink 因此填写细分两级的着色器能力，`ARB_tessellation_shader` 成立。三段的编法与数据布局见[细分模拟](../../../vulkan/gs-tess-so/tessellation/README.md)。
- 几何着色器：3.2 起要求几何着色器，PanVK 用计算着色器模拟并报 `geometryShader`，zink 因此打开几何着色器的能力。
- 双精度：见下一节。PanVK 不报 `shaderFloat64`，但 zink 恒报 `caps.doubles`，`ARB_gpu_shader_fp64` 与 `ARB_vertex_attrib_64bit` 成立。
- 结论：4.0 的扩展位与 GLSL 下限都已满足。开发板上的缺口仅剩 4.1 的四项常量（开发板实测）。

## 4.1 的图像上限

### 缺口从哪来

PanVK 在 v10 上把三个 `maxImageDimension*` 按 32 位大小字段的最坏情况压低：二维与立方体取 `2^14 - 1`，三维取 `2^9`。zink 照这三个值换算，二维上限与立方体、三维的层级数都低于 4.1 的下限。最大渲染缓冲取最大二维纹理，因此同样差 1。

### 做法

1. 三个上限一律改为 `1 << 16`（65536）。
2. 每种格式的图像属性中，二维与三维的 `maxExtent` 取 65536，`maxMipLevels` 取 17。
3. 单个图像的大小仍由 `maxResourceSize`（v10 上为 `2^32 - 1` 字节）限制。建图像时超过它返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，并由 `panvk_error` 写出一行原因。

代价：报告的格式上限大于单个图像实际能分配的大小。建 65536 见方的 RGBA8 纹理会在建图像时失败，应用按规范处理 `VK_ERROR_OUT_OF_DEVICE_MEMORY`。

### 理由

Vulkan 规范要求每种图像格式的 `maxExtent` 不小于设备属性的同一上限。按 16 字节格式的最坏情况压低所有格式，会让格式属性与应用的实际需要不一致。上游改法的原话是 "Limiting using maxImageDimension\* has application compatibility problems, so let's use maxResourceSize" `[参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_physical_device.c:1057-1067]`。规范的条款见 `[参考: ext-src/vulkan-docs/chapters/capabilities.adoc:1343-1348]`。

### 被否决的做法

- 在 zink 里按 RGBA8 的格式属性取上限。否决理由：要改上游 zink，且得到的上限仅对一种格式成立，与 Vulkan 设备属性不一致。
- 停在 4.0，不报 4.1 以上。否决理由：缺口仅有四项常量；要 4.3 的程序（例如 Blender）用不了这条路。

### 结果

四项常量放开后，zink 换算得到 16384、16384、17 级、17 级，4.1 的常量全部满足。开发板上 `-caps` 没有扩展缺口，4.2～4.6 的扩展位条件都已满足，因此按逐级累加判定报告 4.6 `[推断]`。实际版本由开发板的 `-caps` 核实，见 [testing.md](testing.md#验证记录)。

## 双精度

### 实现

- Mali-G610 没有双精度单元，PanVK 不报 `shaderFloat64`。zink 仍报 `caps.doubles`，因此 OpenGL 4.0 的 `ARB_gpu_shader_fp64` 与 4.1 的 `ARB_vertex_attrib_64bit` 成立。
- 降低时，加、减、乘、取整、取小数、比较等运算由 `nir_lower_double_ops` 换成对 64 位整数的软件实现。加减乘与取整写在 `float64.glsl` 里，是 SoftFloat（以两个 32 位字表示 64 位有效数字的一版）的移植，舍入方式为就近舍入、平局取偶。
- 舍入集中在 `__roundAndPackFloat64`：舍去部分放在 `zFrac2`，最高位为 1 时进位；只有舍去部分正好是一半（`zFrac2 == 0x80000000`）时，进位后再清最低位取偶。次正规数的结果走同一判定，判定按有符号数看 `zFrac2` 的最高位。SoftFloat 原文写作 `zSig1 &= ~((zSig2 + zSig2 == 0) & roundNearestEven)`，按 C 的运算符优先级是 `(zSig2 + zSig2) == 0`。上游 mesa 的移植写成 `zFrac2 + (zFrac2 == 0)`，舍去部分为奇数时会把进位结果的最低清掉，比正确结果小 1 ulp；次正规数一支写成无符号的 `zFrac2 < 0u`，恒不进位。本项目的实现按上面的判定。加、减、乘、`fma` 与 64 位整数转双精度都经这个函数，一并得到正确舍入。
- 除法先取单精度的倒数，再做若干次牛顿迭代；平方根先用单精度的倒数平方根估计，再迭代到双精度。这两项与 `fma` 因此不保证与 IEEE 逐位相同（`nir_lower_double_ops.c` 的 `lower_rcp`、`lower_sqrt_rsq`）。
- 64 位顶点属性由 `glVertexAttribLPointer` 传入，属性值在顶点着色器里仍是双精度。

### 判法

| 运算 | 判法 |
|---|---|
| 加、减、乘、`floor`、`fract`、`float(a)`、整数转双精度、`a0 + 1e-10` | 与 IEEE 754 双精度的期望位型逐位相同 |
| 除、平方根、`fma` | 逐位相同，或相对误差不超过 2^-40 |
| 期望值是次正规数的一项 | 精确值或 0 都接受（规范允许把次正规数冲刷成 0） |
| 第 1 组的 `a/b` | 必须是正无穷 |

- 逐位相同的依据：OpenGL 4.6 附录 C.6 的表 C.3 规定加、减、乘与类型转换"Correctly rounded"，附录 C.5 规定双精度的精度不低于单精度。`float64.glsl` 按就近舍入实现，结果应与 IEEE 754 双精度逐位相同。
- 2^-40 的依据：规范对双精度的精度下限与单精度相同，为 2^-23（OpenGL 4.6 附录 C.5）。2^-40 远严于它，能认出被降成单精度的结果。第 0 组的 `a0 + 1e-10` 在单精度下与 `a0` 相同，专门用于这一判断。
- 第 1 组的 `a/b` 用正无穷与最大有限数区分：软件实现若在溢出时返回最大有限数，该项即失败。

### 每组耗时

每组单独派发一次，读回前调 `glFinish`。电脑上的取值（NVIDIA GeForce RTX 4070 SUPER，硬件双精度）：

| 组 | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| 耗时（ms） | 2.375 | 0.128 | 0.113 | 0.051 | 0.063 | 0.070 |

- 第 0 组含着色器的首次编译，其余各组是稳定的派发耗时。
- 耗时仅作性能参照，不判。开发板上为软件实现，耗时以开发板实测为准。

## 纹理视图的整数读回

`gl43_texture_view` 建 `GL_RGBA8` 的不可变纹理与它的 `GL_RGBA8UI` 视图，再以 `GL_RGBA_INTEGER`、`GL_UNSIGNED_INT` 读回视图。下面写这次读回经过的路径、读回为 0 的根因与修正。路径按本项目 mesa 树中的代码写；与上游不同之处在相应一步写明。

### 路径

1. 建视图：`st_TextureView`（`src/mesa/state_tracker/st_cb_texture.c`）让视图与原纹理共用同一个 pipe 资源（格式仍是 `R8G8B8A8_UNORM`），视图只置 `surface_based`，并把 `surface_format` 记为 `R8G8B8A8_UINT`。
2. 读回走 blit：zink 的 `texture_transfer_modes` 含 `PIPE_TEXTURE_TRANSFER_BLIT`（`zink_init_screen_caps`，`src/gallium/drivers/zink/zink_screen.c`），`st_GetTexSubImage`（`st_cb_texture.c`）因此先试 blit。视图格式 `R8G8B8A8_UINT` 与 `GL_RGBA_INTEGER`、`GL_UNSIGNED_INT` 不匹配，`create_dst_texture` 建一张 `R32G32B32A32_UINT` 的纹理（用途 `PIPE_USAGE_STAGING`，绑定 `PIPE_BIND_RENDER_TARGET`），`pipe->blit` 把视图 blit 进去，再由 `copy_to_staging_dest` 映射这张纹理、逐行拷贝读出。
3. zink 的 blit（`zink_blit`，`src/gallium/drivers/zink/zink_blit.c`）：
   - `try_copy_region` 不成：两种格式的块大小不同。
   - `blit_native` 不成，不用 `vkCmdBlitImage`：源图像的 Vulkan 格式 `R8G8B8A8_UNORM` 与 blit 源格式 `R8G8B8A8_UINT` 对应的 Vulkan 格式不同。
   - 于是用 `u_blitter` 画一次。画之前，`zink_format_needs_mutable` 判源图像要换成可变格式图像，调 `zink_resource_object_init_mutable`；暂存纹理的格式与 blit 目标格式相同，不换。暂存纹理整幅被覆盖，先经 `invalidate_resource` 丢弃原内容。
   - `util_blitter_blit` 以 `R8G8B8A8_UINT` 的采样视图为源、暂存纹理为渲染目标。zink 的 `zink_draw_rectangle` 只在剪裁与最近点过滤同时打开时把矩形扩成一个三角形；这次 blit 不开剪裁，矩形不变。`blitter_draw`（`src/gallium/auxiliary/util/u_blitter.c`）在 zink 不设 `use_index_buffer` 时画一个四顶点的 `MESA_PRIM_TRIANGLE_FAN`。
   - 与上游的差别：上游 `blitter_draw` 另有 `single_triangle_active` 一支，把四顶点的矩形改成一个三顶点的大三角形 `[参考: ext-src/mesa-main/src/gallium/auxiliary/util/u_blitter.c:1414]`；zink 只在驱动带 `inconsistent_interpolation` 时打开它，上游只对 AMD、Intel 与 Turnip 带这一项 `[参考: ext-src/mesa-main/src/gallium/drivers/zink/zink_screen.c:3412-3424]`。本项目的树没有这一支，对 PanVK 而言两者都画三角形扇。
4. 映射暂存纹理：暂存纹理是最优排布（不是线性），`zink_image_map`（`src/gallium/drivers/zink/zink_resource.c`）建一块暂存缓冲，由 `zink_copy_image_buffer`（`zink_context.c`）以 `vkCmdCopyImageToBuffer` 拷入，等完成后映射这块缓冲。

格式与读回格式相同的读回（例如 `GL_RGBA8` 纹理以 `GL_RGBA`、`GL_UNSIGNED_BYTE` 读回，或 `GL_RGBA32UI` 纹理以 `GL_RGBA_INTEGER`、`GL_UNSIGNED_INT` 读回）不走第 2、3 步：`st_GetTexSubImage` 见 `_mesa_format_matches_format_and_type` 成立即转非 blit 一支，计算着色器读回 `st_GetTexSubImage_shader` 对同一条件也返回失败，最后由 `_mesa_GetTexSubImage_sw` 直接映射原图像读出（映射同样走第 4 步的拷贝）。

### 根因：片段输出的类型与渲染目标不符

第 3 步 `u_blitter` 用的片段着色器由 `util_make_fragment_tex_shader`（`src/gallium/auxiliary/util/u_simple_shaders.c`）以 TGSI 写成：采样视图声明为 `UINT`，以 `TXF` 取数，结果原样写进 `COLOR[0]`。TGSI 的输出不带数值类型，`tgsi_to_nir`（`src/gallium/auxiliary/nir/tgsi_to_nir.c`）把颜色输出一律声明成 `vec4`（浮点），并置 `info.fs.untyped_color_outputs`，表示输出的数值类型由驱动按渲染目标的格式决定；上游的做法相同 `[参考: ext-src/mesa-main/src/gallium/auxiliary/nir/tgsi_to_nir.c:351-388、2166]`。st/mesa 自己用 NIR 写的内置着色器同样置这一项（`st_nir_finish_builtin_nir`，`src/mesa/state_tracker/st_nir_builtins.c`）。

直接编译 NIR 的驱动认这一项：panfrost 的 OpenGL 驱动按渲染目标格式改写混合描述符的寄存器格式（`pan_cmdstream.c`），Bifrost/Valhall 编译器在这一项置上时给 `BLEND` 指令用 `AUTO` 寄存器格式（`bifrost_compile.c` 的 `nir_intrinsic_blend_pan` 一支）。zink 不认这一项：它把 NIR 转成 SPIR-V 交给 Vulkan 驱动，`untyped_color_outputs` 在 SPIR-V 里没有对应，输出变量照 `vec4` 写成 `OpTypeVector %float 4`。电脑上取到的这次 blit 的 SPIR-V：

```
%_ptr_Output_v4float = OpTypePointer Output %v4float
      %out_0 = OpVariable %_ptr_Output_v4float Output
         %21 = OpTypeImage %uint 2D 0 0 0 1 Unknown
         %45 = OpImageFetch %v4uint %44 %40 Lod %41
         %46 = OpBitcast %v4float %45
               OpStore %out_0 %46
```

Vulkan 规定片段输出的数值类型须与颜色附件的格式相符："If the type of the values written by the fragment shader does not match the format of the corresponding color attachment, the resulting values are undefined for those components." `[参考: ext-src/vulkan-docs/chapters/interfaces.adoc:556-558]`。这次的附件是 `R32G32B32A32_UINT`，输出是浮点，结果未定义：

- NVIDIA 的 Vulkan 驱动原样写出位型，电脑上读回正确。Vulkan 校验层（`VK_LAYER_KHRONOS_validation`，SDK 1.4.363.0）不报这一类不符。
- PanVK 在 SPIR-V 转出的 NIR 里见到浮点输出，`pan_nir_lower_fs_outputs`（`src/panfrost/compiler/pan_nir_lower_fs_outputs.c`）给 `blend_pan` 记 `src_type=float32`，编译器据此给 `BLEND` 指令 `F32` 寄存器格式（`bi_reg_fmt_for_nir`，`bifrost_compile.c`）。Mali-G610（v10）的混合单元按 `F32` 读入寄存器、再换成渲染目标的 `UINT32` `[推断]`：128 与 255 的位型作浮点数是极小的次正规数，换成整数为 0，与开发板上四个通道（含 A 通道）全为 0 的读数相符。

修在 zink：`zink_shader_init`（`src/gallium/drivers/zink/zink_compiler.c`）在拆分输出、按 `src_type` 重建输出变量之前运行 `type_untyped_fs_outputs`。片段着色器带 `untyped_color_outputs` 时，它按写进每个颜色输出的值由哪条指令产生补上类型：

1. 纹理取数取 `dest_type`，即采样视图声明的返回类型。
2. `mov`、`vecN`、`bcsel` 不改变值的位型，各来源类型一致时取这个类型。
3. 位运算与移位不区分数值类型，定不下。其余 ALU 取操作码的输出类型；带 `dest_type` 的读取指令取 `dest_type`。
4. 同一输出的各次写入类型一致、且为整数时，把输出变量改成同长度的 `uvec`/`ivec`，`store_output` 的 `src_type` 一并改写；定不下、类型冲突或为浮点的输出保持浮点。

同一次 blit 的 SPIR-V：

```
%_ptr_Output_v4uint = OpTypePointer Output %v4uint
      %out_0 = OpVariable %_ptr_Output_v4uint Output
         %45 = OpImageFetch %v4uint %44 %41 Lod %42
               OpStore %out_0 %45
```

为什么按取数指令定类型，而不按渲染目标格式编译变体：

- `util_make_fragment_tex_shader` 断言采样视图的返回类型与目标格式同为浮点或同为整数（`stype == FLOAT` 当且仅当 `dtype == FLOAT`），`u_blitter` 的 `dtype` 取自目标格式。这类着色器的取数类型就是目标格式的类型，在着色器本身就能定下，不需要渲染状态。
- 按渲染目标格式编译变体要在 zink 的着色器键里加每个渲染目标的类型。zink 的优化键（`zink_shader_key_optimal`）的片段部分 16 位已经用满，加键要同时改优化键、图形管线库与着色器对象三条编译路径，改动面远大于问题本身。
- 定不下的输出保持浮点，与改动前相同，不引入新的不符。

与上游的差别：上游 zink 同样不认 `untyped_color_outputs`（`ext-src/mesa-main/src/gallium/drivers/zink/` 中没有这一项），这次 blit 的输出在上游也是浮点；上游在 NVIDIA、AMD 等原样写出位型的驱动上不出错。本项目在 zink 一侧补类型，理由是规范把这一不符定为结果未定义，应由产生 SPIR-V 的一侧修正，不在 PanVK 里按附件格式猜测着色器的意图。

经过这段代码的着色器：zink 收到的全部带 `untyped_color_outputs` 的片段着色器，即经 `tgsi_to_nir` 转来的 TGSI 着色器（`u_blitter`、st/mesa 的 ARB 程序与位图、绘制像素等辅助着色器、HUD）与 st/mesa 的 NIR 内置着色器。不经 zink 的驱动不受影响。

遗留：输出为有符号整数、目标为无符号整数（或相反）的拷贝，`util_make_fragment_tex_shader` 先以 `IMAX` 或 `UMIN` 钳到两种类型都能表示的范围，补上的类型取钳位指令的类型，与目标的符号可能不同。钳位之后的值在两种类型下位型相同 `[推断]`。

### 开发板上的读数

两个架构、各种开关下读数相同（`PANVK_DEBUG=noafbc`、`ZINK_DEBUG=noreorder`、`PANVK_DEBUG=sync`、`PANVK_DEBUG=linear`、`ZINK_DEBUG=nir`）：两次整数读回 `4096 of 4096`、第一处 `value=0,0,0,0`；经视图采样与两次按原格式读回都为 0。由此已经排除换可变格式图像、视图本身、AFBC、命令重排与图像排布；这些开关都不改变着色器的输出类型，读数不变与上述根因一致。

### `MESA_COMPUTE_PBO=1` 一支

`MESA_COMPUTE_PBO` 置上后，`st_GetTexSubImage`（`st_cb_texture.c`）开头即转到非 blit 一支，由 `st_GetTexSubImage_shader`（`src/mesa/state_tracker/st_pbo_compute.c`）以计算着色器读视图写缓冲，不经 `u_blitter`，也不经片段输出。修正前这一支的读数与 blit 一支逐字相同（`raw_first_mismatch=4096 of 4096`、第一处 `value=0,0,0,0`），原因与 blit 一支不同，与 PanVK 无关：电脑上经 NVIDIA 的 Vulkan 驱动运行同样失败。

根因：转换参数 `struct pbo_data` 的布局与着色器的取法不一致。

- CPU 一侧把 `struct pbo_data` 整个作为常量缓冲上传（`download_texture_compute` 的 `cb.buffer_size = sizeof(pd)`）。着色器一侧（`init_pbo_shader_data`）把常量声明为一个 `uvec4`，按 `STRUCT_OFFSET` 与固定的位偏移从这 16 字节里取各字段：第 11 字节取 `clamp_uint`～`dst_bit_size`，第 12～15 字节取 `channels`、`bits1`、`normalized`、`integer`、`bits2`～`bits4`。
- mesa-26.0.8 把 `alignment` 写成 `uint16_t alignment : 2`，夹在 `uint8_t` 位域之间。本项目的 Windows 构建用 `clang-cl`，按 MSVC 的规则排位域：类型不同的相邻位域不共用存储单元。实测布局（`clang-cl -Xclang -fdump-record-layouts`）：`alignment` 另占第 12～13 字节，`dst_bit_size` 移到第 14 字节，`channels` 起的一组移到第 16～19 字节，`sizeof(struct pbo_data)` 为 20。按 GCC 的规则这些位域挤进同一存储单元的空位，结构仍为 16 字节，用 GCC 构建时不出错 `[推断]`。
- 着色器在第 12～15 字节读到的是 `alignment` 与 `dst_bit_size`，`integer`、`normalized` 为 0，`channels` 与各通道位数也错，整数格式的转换结果为 0。这与采样器的类型无关：只改采样器类型时读数不变。

本项目照上游把 `alignment` 改为 `uint8_t`，并加 `static_assert(sizeof(struct pbo_data) == 16, ...)`，布局再超出一个 `uvec4` 时在编译期报错 [参考: ext-src/mesa-main/src/mesa/state_tracker/st_pbo_compute.c:187] [参考: ext-src/mesa-main/src/mesa/state_tracker/st_pbo_compute.c:207]。MSVC 布局下 `alignment`、`dst_bit_size` 在第 11 字节的高 4 位，`channels` 起的一组在第 12～15 字节，结构为 16 字节，与着色器的取法一致。上游的其余差异（`copy_converted_buffer` 的参数、着色器缓存的空指针检查）与本缺陷无关。

计算着色器以浮点类型的采样器取 `R8G8B8A8_UINT` 视图（`create_conversion_shader` 用 `ST_PBO_CONVERT_FLOAT`，取数 `dest_type=float32`），SPIR-V 中为 `OpTypeImage %float`，与视图的整数格式不符；上游相同。改正布局后经 NVIDIA 读数正确，这一处不改。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 照上游放开 PanVK 的图像上限到 65536，资源大小由 `maxResourceSize` 限制 | 规范要求每种格式的 `maxExtent` 不小于设备上限；按 16 字节格式的最坏情况压低会让格式属性与实际需要不一致，上游同样改为按资源大小限制 | 在 zink 里按 RGBA8 取上限；停在 4.0 | `panvk_physical_device.c` 的 `get_image_format_properties`；`panvk_image.c` 的大小判定 |
| 双精度继续由 zink 的软件实现提供，PanVK 不报 `shaderFloat64` | Mali-G610 没有双精度单元；不让 Vulkan 应用以为有硬件双精度，与 D3D11、D3D12 的立场一致；zink 恒报 `doubles`，4.0 因此成立 | 在 PanVK 打开 `shaderFloat64` 并在编译器里软件实现 | `zink_screen.c` 的 `caps->doubles`；`zink_compiler.c` 的降低选项 |
| 版本要求表由脚本从 `version.c` 与 `extensions_table.h` 生成 | 表与 mesa 的判定逐项一致；mesa 更新后重新生成即可；手写会遗漏 | 手写版本要求表 | `gen_glprobe_reqs.py` |
| 核心配置要求 `GL_VERSION` 等于按表得出的最高级 | 表与驱动不一致（少报或多报）必须能发现 | 仅打印版本串，不作比较 | `glprobe.c` 的 `run_caps_profile` |
| 除法、平方根与 `fma` 按相对误差 2^-40 判 | 软件实现的倒数与平方根经迭代，不保证逐位相同；2^-40 仍能认出被降成单精度 | 全部逐位比较 | `nir_lower_double_ops.c`；OpenGL 4.6 第 7.12 节 |
