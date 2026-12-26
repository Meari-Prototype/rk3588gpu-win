---
id: CMP-FEAT-EXT
title: 扩展
paths:
  - mesa:src/gallium/drivers/panfrost/pan_device_id.h
  - mesa:src/gallium/drivers/panfrost/pan_subgroup_caps.h
  - mesa:src/gallium/drivers/panfrost/pan_compute_caps.h
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_tex2d_from_buf.h
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_device_id_test.c
  - mesa:src/gallium/drivers/panfrost/pan_subgroup_caps_test.c
  - mesa:src/gallium/drivers/panfrost/pan_tex2d_from_buf_test.c
  - mesa:src/gallium/frontends/rusticl/core/device.rs
---
# 扩展

让 OpenCL 实现按硬件实际能力报告扩展：设备标识、线性图像与子组，并说明不报的项及原因。

## 职责

- 负责：设备标识（设备 UUID、驱动 UUID、LUID 与 `CL_DEVICE_LUID_VALID_KHR`）。
- 负责：子组、整数原子与图像能力的报告。
- 负责：不报的项与原因。`cl_khr_fp64` 不报，原因是硬件没有。
- 不负责：能力上限的取值（每组线程数、共享内存大小），归 [panfrost 计算能力](../../rusticl-win/panfrost-caps/README.md)（`CMP-RCL-PCAPS`）。
- 不负责：这些能力是否真的可编内核、可运行，归 [clprobe](../../opencl-testing/clprobe/README.md)（`CMP-CTS-PROBE`）。
- 依赖：`CMP-RCL`。rusticl 建出平台与设备之后，设备信息才有可报的项。
- 依赖：`CMP-RCL-PCAPS`。每组线程数与共享内存的取值由它确定，本模块报告的项以这些上限为准。

## 报什么

rusticl 按 gallium panfrost 报的能力与标识决定报哪些项。实现的代码在 `src/gallium/drivers/panfrost/pan_screen.c`。

| 项 | 报的条件 | 取值 |
|---|---|---|
| `cl_khr_device_uuid` | gallium panfrost 给了设备 UUID 与驱动 UUID 两个回调 | 见本文[设备标识](#设备标识) |
| `CL_DEVICE_LUID_VALID_KHR` 为 `CL_TRUE` | Windows 下 gallium panfrost 给了 LUID 回调 | 适配器 LUID，见本文[设备标识](#设备标识) |
| `cl_khr_image2d_from_buffer` | 线性图像的行距对齐与基址对齐都不为 0 | 两者都取 64，见本文[线性图像的对齐](#线性图像的对齐) |
| `__opencl_c_subgroups` | 计算能力的最大子组数大于 0、子组宽列表恰好一项、屏报的子组运算含 BASIC 位 | 子组宽 16、每组最多 64 个子组，见本文[子组](#子组) |
| `cl_khr_subgroup_shuffle` | 子组能力成立，且子组运算含 SHUFFLE 位 | 子组运算那一组含 SHUFFLE，见本文[子组](#子组) |
| `cl_khr_subgroup_shuffle_relative` | 子组能力成立，且子组运算含 SHUFFLE_RELATIVE 位 | 子组运算那一组含 SHUFFLE_RELATIVE，见本文[子组](#子组) |

rusticl 判 `cl_khr_device_uuid` 的条件是两个回调都在，判 `CL_DEVICE_LUID_VALID_KHR` 的条件是屏给了 LUID 回调，判 `cl_khr_image2d_from_buffer` 的条件是上面两个对齐都不为 0，三处都在 `src/gallium/frontends/rusticl/core/device.rs` 与 `api/device.rs` 里。它报子组类的三项要看三个条件，同样写在这两个文件里。

## 设备标识

三个标识都照 Vulkan 驱动的口径取，应用靠它们判断同一块 GPU 上的 OpenCL 设备、Vulkan 设备与 D3D 适配器是不是同一块。拼法是 `src/gallium/drivers/panfrost/pan_device_id.h` 里的纯函数，`pan_screen.c` 的回调逐个调它们。设备 UUID 与 LUID 两侧逐字节相同；驱动 UUID 两侧必然不等，原因见下文。

### 设备 UUID

16 字节，与 PanVK 报告的逐字节相同：Arm 厂商号 `0x13B5` 占第 0～1 字节，第 2～3 字节是结构体填充的 0，设备号占第 4～7 字节，第 8～15 字节全 0。设备号取内核报的 GPU ID 原值，开发板实测为 `0xa8670005`，因此开发板上这 16 字节是 `b5 13 00 00 05 00 67 a8 00 00 00 00 00 00 00 00`。

- 拼法依据 PanVK 的匿名结构体 `{ uint16_t vendor_id; uint32_t device_id; uint8_t pad[8]; }`，两边大小都是 16 字节，见 `src/panfrost/vulkan/panvk_vX_physical_device.c`。
- 设备号取 `props.gpu_id`，与 PanVK 取 `properties->deviceID` 的来源相同，见同一个文件。

### 驱动 UUID

对串 `"rk3588gpu-opencl " PACKAGE_VERSION MESA_GIT_SHA1` 算摘要，取摘要的前 16 字节。串里的空格是驱动名的一部分，提交号取不到时串里只剩驱动名与版本号。好处与代价见[外部内存与信号量的做法](../external/design.md)的"驱动 UUID 的取法"一节。

摘要用 mesa 的 `_mesa_sha1_compute`。这个函数在本版 mesa 里算的是 BLAKE3，共 32 字节，函数名仍叫 sha1 是历史原因 `[参考: src/util/sha1/sha1.h:17]`。用途不受影响：驱动 UUID 只要求同一棵树得到的值一致，不要求与外部工具计算的 SHA-1 相同。同一棵树编出的三种架构 DLL 都调同一个函数，因此报同一个值。

同一个提交编出的三种架构 DLL 报同一个值；源码一变，值就变。它与本项目 Vulkan 驱动的驱动 UUID 永远不相等：两侧参与摘要的串前缀不同，OpenCL 一侧以 `rk3588gpu-opencl ` 开头，Vulkan 一侧以 `panvk-win ` 开头，前缀不同已经保证两侧的值不等，见 `src/panfrost/vulkan/panvk_instance.c`。本项目 Vulkan 驱动不导出内存，这条差异没有实际影响，见[设备内存 › 同步](../../../vulkan/device-memory/sync/README.md)。

### LUID 与 `CL_DEVICE_LUID_VALID_KHR`

LUID 8 字节，取打开适配器用的那个 LUID，按内存序原样拷进 `CL_DEVICE_LUID_KHR`。开发板实测这个 LUID 是 `00000000:0000ac59`，拷出的 8 字节是 `59 ac 00 00 00 00 00 00`。

- 取法同 PanVK：它把打开适配器用的 LUID 按内存序拷进 `deviceLUID`，见 `src/panfrost/vulkan/panvk_physical_device.c`。
- 只在 Windows 装这个回调，Linux 上没装。
- LUID 为 0 表示这个内核设备对象不走 WDDM 后端，此时不装回调，rusticl 报 `CL_DEVICE_LUID_VALID_KHR` 为 `CL_FALSE`。真正的适配器 LUID 不会是全零，见 `src/panfrost/lib/kmod/pan_wddm_kmod.h`。
- 另一次启动的开发板实测 LUID 是 `00000000:0000abc4`。
- 节点掩码 `CL_DEVICE_NODE_MASK_KHR` 跟着 LUID 走：LUID 有效时报 1（单 GPU 节点，与 Vulkan 驱动的 `deviceNodeMask` 同值），LUID 为 0 时报 0。判定与三项查询的对应关系见[设备探测的设计](../../rusticl-win/device-probe/design.md)的"LUID 与节点掩码的查询"一节。

## 线性图像的对齐

`CL_DEVICE_IMAGE_PITCH_ALIGNMENT_KHR` 与 `CL_DEVICE_IMAGE_BASE_ADDRESS_ALIGNMENT_KHR` 都报 64，`cl_khr_image2d_from_buffer` 随之报出。

| 查询项 | 取值 | 依据 |
|---|---|---|
| `CL_DEVICE_IMAGE_PITCH_ALIGNMENT_KHR` | 64（像素） | 单位是像素 `[参考: docs/gallium/screen.rst:160-162]`。每像素至少 1 字节，64 像素换算成字节恒是 64 字节的整数倍，满足 Mali v7 起线性布局最严一档的 64 字节行距对齐（平面 YUV 回 16，10 位平面格式回 1，64 是其余格式的取值）`[参考: src/panfrost/lib/pan_layout.h:218-235]`，也满足 Vulkan 驱动按 NT 句柄导入线性纹理时只收 64 字节整数倍行距的要求，见 `src/panfrost/vulkan/panvk_ext_mem_win32.h`。每像素多于 1 字节的格式比硬件要求严，例如 16 字节像素的格式要求行距是 1024 字节的整数倍 |
| `CL_DEVICE_IMAGE_BASE_ADDRESS_ALIGNMENT_KHR` | 64（像素） | 单位按规范是像素 `[参考: docs/gallium/screen.rst:163-165]`，rusticl 把这个值当字节数核 `host_ptr` 的对齐，见下文。64 字节与 Vulkan 驱动报的缓冲内存对齐同值 `[参考: src/panfrost/vulkan/panvk_buffer.c:47-55]`，也与线性图像切片对齐同值 `[参考: src/panfrost/lib/pan_layout.h:165-172]`。驱动自建的缓冲由 WDDM 按页分配与映射，起点恒满足这个对齐 |

- OpenCL 的行距对齐按像素计，rusticl 据此要求行距（字节）是 `64 × 每像素字节数` 的整数倍，见 `src/gallium/frontends/rusticl/api/memory.rs`。这个值恒是 64 字节的整数倍，硬件要求因此恒被满足。
- 同 IP 的 freedreno 也报 64 与 64 `[参考: src/gallium/drivers/freedreno/freedreno_screen.c:523-524]`。
- 基址对齐只在应用用 `CL_MEM_USE_HOST_PTR` 建缓冲时被 rusticl 拿去判 `host_ptr` 的对齐，见 `src/gallium/frontends/rusticl/api/memory.rs`。

## 二维图像建在缓冲上

报出 `cl_khr_image2d_from_buffer` 之后，应用可以用 `clCreateImage` 把一段缓冲当作二维图像，内核里仍然用 `read_image*`、`write_image*` 与 `get_image_width`、`get_image_height`。驱动一侧要把这类视图当作二维纹理处理。

### 视图的三种类别

gallium 的采样视图与图像视图各带一个联合体，按视图的类别取其中一个成员：

| 类别 | 资源目标 | 标志 | 联合体成员 | 着色器取大小的分量数 |
|---|---|---|---|---|
| 纹理上的视图 | 一维、二维、二维数组、三维、立方体等纹理 | 无 | `u.tex`：mip 级与层 | 由着色器指令的维度定 |
| 一维纹素缓冲 | `PIPE_BUFFER` | 无 | `u.buf`：字节偏移与字节数 | 1 |
| 缓冲上的二维图像 | `PIPE_BUFFER` | 采样视图的 `is_tex2d_from_buf`；图像视图 `access` 的 `PIPE_IMAGE_ACCESS_TEX2D_FROM_BUFFER` | `u.tex2d_from_buf`：像素偏移、按像素计的行距、宽、高 | 2 |

后两类的资源目标相同。只比资源目标会把缓冲上的二维图像当成一维纹素缓冲：描述符发成一维，联合体按 `u.buf` 读出错误的宽度，取大小的系统值在断言 `dim == 1` 处失败。OpenCL 一致性测试的二维图像内核读写在设备报出这个扩展后会多运行一轮"图像建在缓冲上"的读写，内核第一句就用 `get_image_width` 取宽，正落在这条断言上。

驱动里判"缓冲上的视图"的各处都经 `pan_view_kind`（`pan_tex2d_from_buf.h`）取类别，不直接比资源目标：

| 位置 | 缓冲上的二维图像怎样处理 |
|---|---|
| `panfrost_create_sampler_view_bo` | 按二维纹理发射纹理描述符：用视图给的宽、高、行距与偏移建一份线性、单级、单层的临时图像，只在发射期间使用 |
| `panfrost_emit_images`（Valhall 起，图像经纹理描述符） | 图像视图先换成采样视图，再走上一行；换的时候把 `u.tex2d_from_buf` 整个成员补齐，gallium 的换算函数对缓冲资源只拷前两个成员 |
| `emit_image_bufs`（v7 及以前，图像经属性缓冲） | 写一条线性的属性缓冲记录与一条三维续记录，宽、高、行距取视图给的值 |
| `panfrost_upload_txs_sysval`、`panfrost_upload_image_size_sysval` | 宽与高取视图给的值；断言分量数是 2 且不是数组 |
| `panfrost_set_sampler_views` | 纹素缓冲的掩码只收一维纹素缓冲 |

二维图像与二维数组图像建在纹理资源上，属于第一类，处理不变。一维纹素缓冲的处理也不变，断言 `dim == 1` 保留。

### 布局的换算与核对

`pan_tex2d_from_buf_layout_init`（`pan_tex2d_from_buf.h`）把按像素计的四个值换成字节布局，并核对它能否写进描述符：

| 核对项 | 条件 | 不满足时日志里的原因 |
|---|---|---|
| 格式 | 每像素字节数不为 0 | `format block size` |
| 尺寸 | 宽与高都不为 0 | `extent` |
| 行距 | 不小于宽 | `row_stride smaller than width` |
| 行距对齐 | 行距（字节）是硬件行距对齐的整数倍，Mali v7 起是 64 | `row_stride alignment` |
| 起点对齐 | 偏移（字节）是同一对齐值的整数倍 | `offset alignment` |
| 范围 | 偏移加上"行距 ×（高 − 1）+ 宽 × 每像素字节数"不超过缓冲大小 | `range exceeds buffer` |

- 最后一行只算到宽度，缓冲不必在其后留满一个行距。
- 行距取应用给的值，不按宽度重算：缓冲里的行是按它排的。
- rusticl 建图像时已按设备报的两个对齐值与缓冲大小核过一遍，正常的应用走不到拒绝。图像建在子缓冲上时偏移是子缓冲的起点；rusticl 要求子缓冲的起点按 `CL_DEVICE_MEM_BASE_ADDR_ALIGN` 对齐，这个值是 128 字节（设备没有 64 位整数时是 64 字节），见 `src/gallium/frontends/rusticl/core/device.rs` 的 `mem_base_addr_align_bytes`，"起点对齐"一项因此恒被满足。
- 不通过时驱动写一行 `panfrost: 2D image from buffer rejected (<原因>): buffer <指针> size <字节数> B, format <格式>, offset <像素> px, row_stride <像素> px, width <宽>, height <高> (line <第几条>)`，前 8 条全写，之后每 256 条写一条。采样视图与 Valhall 的图像换成 1×1 的空纹理，v7 及以前的图像留空记录。

## 子组

OpenCL 报子组宽 16、每个工作组最多 64 个子组，支持子组的阶段只有计算阶段，支持的运算共 10 项。取值来自 `src/gallium/drivers/panfrost/pan_subgroup_caps.h` 的纯函数 `pan_subgroup_caps_for_arch`，`pan_screen.c` 用它填四个能力字段，主机单测调同一个函数。

| 查询项 | 取值 | 依据 |
|---|---|---|
| `CL_DEVICE_SUB_GROUP_SIZES_KHR` | 16 | 与 Vulkan 驱动报的 `subgroupSize` 用同一个函数 `pan_subgroup_size(arch)`。Mali-G610 是 arch 10，该函数回 16 `[参考: src/panfrost/compiler/pan_compiler.h:364-375]`，见 `src/panfrost/vulkan/panvk_vX_physical_device.c` |
| `CL_DEVICE_MAX_NUM_SUB_GROUPS` | 64 | 每个工作组的线程上限 1024 除以子组宽 16，线程上限取 `pan_compute_limits_for_arch` 的返回值，见 `src/gallium/drivers/panfrost/pan_compute_caps.h`；取值见 [panfrost 计算能力](../../rusticl-win/panfrost-caps/README.md) |
| 支持子组的阶段 | 计算 | 见本文[只报计算阶段](#只报计算阶段) |
| 支持的运算 | BASIC、VOTE、ARITHMETIC、BALLOT、SHUFFLE、SHUFFLE_RELATIVE、CLUSTERED、QUAD、ROTATE、ROTATE_CLUSTERED | 与 Vulkan 驱动报的 10 位逐个相同，见本文[支持的运算](#支持的运算) |

这四项成立后，rusticl 报出 OpenCL C 特性 `__opencl_c_subgroups` 与两个扩展 `cl_khr_subgroup_shuffle`、`cl_khr_subgroup_shuffle_relative`，见 `src/gallium/frontends/rusticl/core/device.rs`。`cl_khr_subgroups` 本身不报，原因见[不报的项](#不报的项)。

### rusticl 的三个条件

rusticl 判子组开关要三个条件同时成立，缺一个就一项都不报：

1. 计算能力结构的 `max_subgroups` 大于 0。这一项报 64。
2. 子组宽的列表恰好一项。屏填的 `subgroup_sizes` 是按 log2 记的位掩码，取值 16 还原成一个子组宽 16，列表正好一项。
3. 屏的子组运算含 BASIC 位。这一位在报的那一组里。

两个扩展另看 SHUFFLE 与 SHUFFLE_RELATIVE 两位。判法都在 `src/gallium/frontends/rusticl/core/device.rs`。

### 只报计算阶段

Vulkan 驱动报片元与计算两个阶段，见 `src/panfrost/vulkan/panvk_vX_physical_device.c`。本驱动只报计算阶段。OpenCL 只在计算阶段用子组，rusticl 不读阶段这个字段；多报一个阶段对 OpenCL 没有用处，而且这个字段 OpenGL 一侧会读，多报就多一处将来会变的地方。

### 支持的运算

报的那一组与 Vulkan 驱动相同，硬件能力相同，两边用同一个 Mali 编译器编内核。位值与 Vulkan 的 `VkSubgroupFeatureFlagBits` 逐个相同，见 `src/panfrost/vulkan/panvk_vX_physical_device.c`；`pan_screen.c` 用 `STATIC_ASSERT` 与 pipe 的同名位值核对，位值改一边不改另一边时编译不过。

| 运算 | Vulkan 的位 | 报 |
|---|---|---|
| BASIC | 0x001 | 是 |
| VOTE | 0x002 | 是 |
| ARITHMETIC | 0x004 | 是 |
| BALLOT | 0x008 | 是 |
| SHUFFLE | 0x010 | 是 |
| SHUFFLE_RELATIVE | 0x020 | 是 |
| CLUSTERED | 0x040 | 是 |
| QUAD | 0x080 | 是 |
| PARTITIONED | 0x100 | 否，Vulkan 驱动不报 |
| ROTATE | 0x200 | 是 |
| ROTATE_CLUSTERED | 0x400 | 是 |

10 位合起来是 `0x6ff`，主机单测按这一个数核对。

### OpenGL 一侧与 D3D 用户态驱动不受影响

报子组只加三个字段：屏能力的 `shader_subgroup_supported_stages`、`shader_subgroup_supported_features`，与计算能力的 `max_subgroups`。mesa 树的 `src/gallium/frontends/d3d10umd/` 与 `src/gallium/auxiliary/` 都不读这三个字段，`subgroup_size`、`subgroup_sizes`、`subgroup_supported_stages`、`subgroup_supported_ops`、`max_subgroups`、`shader_subgroup` 六个词在这两个目录里只有下面这些用法。

| 目录 | 命中处 | 结论 |
|---|---|---|
| `src/gallium/frontends/d3d10umd/` | 只有 `ShaderSM5_test.c` 的一个 `"subgroup"` 字符串，是 DXIL 的 scope 名 `[参考: src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c:5701]` | 与屏能力无关。驱动读屏能力只有两处：视口数上限与双源混合的渲染目标数上限，见 `Rasterizer.cpp` 与 `Device.cpp`，没有子组字段 |
| `src/gallium/auxiliary/` | 三处：`nir/gsi_to_nir.c`、`nir/nir_to_tgsi.c`、`gallivm/lp_bld_nir.c` `[参考: src/gallium/auxiliary/nir/gsi_to_nir.c:4002；src/gallium/auxiliary/nir/nir_to_tgsi.c:2527；src/gallium/auxiliary/gallivm/lp_bld_nir.c:73]` | 三处都不读屏能力：第一处填 NIR 信息结构自己的布尔，第二处是内建函数 `load_subgroup_size` 的一个分支，第三处是 llvmpipe 按自己的向量宽度算子组宽 |

mesa 全树读那两个屏能力字段的只有三处：

- `st_extensions.c` 把它们填进 GL 的常量 `[参考: src/mesa/state_tracker/st_extensions.c:637-645]`。报 `GL_KHR_shader_subgroup` 还要屏报 `shader_subgroup_size` 不为 0 `[参考: src/mesa/state_tracker/st_extensions.c:1131]`。本驱动不设这个字段。OpenGL 报的扩展与 GLSL 内建函数都不变。
- GLSL 的子组内建函数另要 `GL_KHR_shader_subgroup` 成立才可用：编译器先看这个扩展在当前 API 与版本上是否支持，再看当前阶段在屏报的支持阶段位里、对应的运算位已置 `[参考: src/compiler/glsl/glsl_parser_extras.cpp:676-684]`。本驱动不报这个扩展，内建函数因此不可用。
- `spirv_capabilities.c` 在 `glSpecializeShader` 时按这两位填 SPIR-V 的能力表 `[参考: src/mesa/main/spirv_capabilities.c:101-116]`。本驱动不报 `GL_ARB_gl_spirv`：屏能力的 `gl_spirv` 从不赋值，这条路走不到。
- rusticl 的三处，见本文[rusticl 的三个条件](#rusticl%20的三个条件)。

`GL_ARB_shader_ballot` 与 `GL_ARB_shader_group_vote` 另看屏能力的 `shader_ballot` 与 `shader_group_vote`。`src/gallium/drivers/panfrost/` 下没有给这两个字段赋值的代码，因此不受影响。

`max_subgroups` 与 `subgroup_sizes` 全树只被 rusticl 读，位于 `src/gallium/frontends/rusticl/core/device.rs`、`api/device.rs` 与 `api/kernel.rs`。D3D 用户态驱动与 OpenGL 一侧都不读，三份 DLL 的行为不变。

## 不报的项

| 项 | 不报的原因 |
|---|---|
| `cl_khr_fp64`、`__opencl_c_fp64` | Mali-G610 没有双精度浮点硬件，见[计算接口 › 算力与带宽](../../README.md#算力与带宽)。gallium panfrost 从不把屏能力的 `doubles` 字段置真。设了 `RUSTICL_FEATURES=fp64` 也不报：rusticl 报 `cl_khr_fp64` 要求开关打开并且屏报双精度两个条件都成立，见 `src/gallium/frontends/rusticl/core/device.rs` |
| `cl_khr_subgroups` | 上游把这条报扩展的语句注释掉了，要求实现能保证独立前进；本项目的计算队列用同一条硬件队列，给不出这个保证，本模块也不报，见 `src/gallium/frontends/rusticl/core/device.rs` |
| 64 位整数原子扩展 | rusticl 上游没有这一项，本项目不做。整数 64 位本身照屏能力报 `__opencl_c_int64`，见 `src/gallium/frontends/rusticl/core/device.rs` |

`fp64_supported` 先看 `RUSTICL_FEATURES` 里的 `fp64`，再看屏能力的 `doubles`。`panfrost_init_screen_caps` 只在建屏时清零过的能力结构体上逐个赋值，`src/gallium/drivers/panfrost/` 下没有给 `doubles` 赋值的代码，这个字段恒为假。因此开关打开之后只是前一个条件成立，`cl_khr_fp64` 与 `__opencl_c_fp64` 仍不报，`CL_DEVICE_DOUBLE_FP_CONFIG` 与 `CL_DEVICE_NATIVE_VECTOR_WIDTH_DOUBLE` 也仍报 0，见 `src/gallium/frontends/rusticl/api/device.rs`。

`cl_khr_fp64` 被应用用来判断内核能不能用双精度。开发板判据两项：`clinfo` 的设备扩展列表里没有 `cl_khr_fp64`；`CL_DEVICE_LUID_KHR` 等于 `kmtprobe enum` 报的 GPU 适配器 LUID。

## 测试

主机单测 `pan_device_id` 覆盖三个拼法（`src/gallium/drivers/panfrost/pan_device_id_test.c`）：

| 用例 | 输入 | 判据 |
|---|---|---|
| 设备 UUID | 板上的 GPU ID `0xa8670005`，以及一组别的取值 | 与 PanVK 那份结构体逐字节相同；再与写死的 16 字节比对 |
| 设备 LUID | 板上两次启动的 LUID `00000000:0000ac59` 与 `00000000:0000abc4`，以及高 32 位非 0 的值 | 小端 8 字节与 PanVK 的 `deviceLUID` 相同；从字节读回 u64 与输入相同 |
| 节点掩码 | 开发板实测的三个 LUID `00000000:0000b7da`、`00000000:0000ac59`、`00000000:0000abc4`，只有高 32 位非 0 的值，以及 0 | LUID 非 0 时掩码是 1 且恰有一位为 1；LUID 为 0 时掩码是 0、判为无效 |
| 驱动 UUID | 版本号 `26.0.8` 与一类提交号后缀 | 串以 `rk3588gpu-opencl ` 开头；摘要前 16 字节与写死的值相同；换提交号后值变；取不到提交号时串里只剩版本号 |

运行：

```
pwsh -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir mesa\build\x64-test
```

结果：本模块新增的两项 `panfrost - mesa:pan_device_id` 与 `panfrost - mesa:pan_subgroup_caps` 都通过（起点 58 项）。整轮计数是 `Ok: 60`、`Fail: 1`、`Skipped: 1`，共 62 项；那一项跳过与那一项失败都与本模块无关。

- 跳过的一项是既有的 `util - mesa:u64_free_order`：这个用例只在 32 位指针下有意义，x64 档上程序自己打 `SKIP` 并回 77，见 `src/util/tests/hash_table/u64_free_order.c`。
- 失败的一项是既有的 `panfrost - mesa:pan_wddm_umdetw`：它注册不上 ETW provider，与本模块无关。

子组能力另有一个主机单测 `pan_subgroup_caps`（`src/gallium/drivers/panfrost/pan_subgroup_caps_test.c`），与 Vulkan 驱动报的子组运算逐项对照：

| 用例 | 输入 | 判据 |
|---|---|---|
| 支持的运算 | 板上架构 10，子组宽 16 | Vulkan 驱动报的 10 位逐个都在，PARTITIONED 位与表外的位都不在，合计 `0x6ff` |
| 子组宽与最大子组数 | 同上 | 子组宽列表恰好一项且等于 16；最大子组数 64；两者之积等于每组线程上限 |
| 各架构 | 架构 5、6、7、8、9、10、13，子组宽取 `pan_subgroup_size` 的返回值 | 子组宽照架构取 1、4、8、8、16、16、16；最大子组数取 0、256、128、128、64、64、64 |
| Midgard | 架构 1～5，子组宽 1 | 子组宽掩码不为 0（rusticl 查 `CL_DEVICE_PREFERRED_WORK_GROUP_SIZE_MULTIPLE` 时无条件取第一项）；最大子组数、阶段与运算都是 0 |

视图类别与缓冲上二维图像的布局另有一个主机单测 `pan_tex2d_from_buf`（`src/gallium/drivers/panfrost/pan_tex2d_from_buf_test.c`）：

| 用例 | 输入 | 判据 |
|---|---|---|
| 视图类别 | 开发板实测：一致性测试在 `CL_LUMINANCE CL_SIGNED_INT32` 与 `CL_DEPTH CL_UNORM_INT16` 上取图像大小的三种图像，即二维图像（`PIPE_TEXTURE_2D`）、二维数组图像（`PIPE_TEXTURE_2D_ARRAY`）与建在缓冲上的二维图像（`PIPE_BUFFER` 带二维标志）；另加一维纹素缓冲 | 前两种是纹理上的视图，不限定分量数；第三种是缓冲上的二维图像，分量数 2；一维纹素缓冲的分量数仍是 1 |
| 全部资源目标 | `pipe_texture_target` 的每个取值，带与不带二维标志 | 缓冲以外的目标恒是纹理上的视图 |
| 布局换算 | 48×32、行距 64 像素，每像素 4 字节与 2 字节（上面两种格式），偏移 0 与 64 像素；缓冲恰好装到最后一个像素；宽 65472、高 65535 | 行距、偏移、字节数逐项相等；恰好装下时通过；最大尺寸的字节数不在 32 位里回绕 |
| 拒绝 | 宽为 0、高为 0、行距小于宽、行距 100 字节、偏移 32 字节、缓冲少 1 字节、偏移在缓冲之外、每像素字节数为 0 | 各回上一节表里对应的原因 |

把 `pan_view_kind` 改成只看资源目标时，这个单测在"视图类别"一项失败，输出 `2D image from buffer: kind 1, want 2` 与 `2D image from buffer: size dims 1, want 2`。

图像建在缓冲上的开发板判据：OpenCL 一致性测试的 `Images (Kernel 2D int)`、`Images (Kernel 2D uint)`、`Images (Kernel 2D float)` 三组不再在 `Assertion failed: dim == 1` 处崩溃，三组里 `2D image from buffer` 的读与写各有结果。

开发板判据：`clinfo` 报 `cl_khr_device_uuid`，`CL_DEVICE_LUID_VALID_KHR` 为真，`CL_DEVICE_LUID_KHR` 等于 `kmtprobe enum` 报的 GPU 适配器 LUID；扩展列表含 `cl_khr_image2d_from_buffer`、`cl_khr_subgroup_shuffle`、`cl_khr_subgroup_shuffle_relative`，没有 `cl_khr_fp64` 与 `cl_khr_subgroups`；OpenCL C 特性含 `__opencl_c_subgroups`；`CL_DEVICE_SUB_GROUP_SIZES_KHR` 是 16，`CL_DEVICE_MAX_NUM_SUB_GROUPS` 是 64。

以上判的是能力取值。子组运算的执行由 OpenCL CTS 的 `Subgroups` 组判，写成判据切片 `CMP-FEAT-EXT:cts-subgroups`，判法见 [testing.md](testing.md) 的"开发板判据"一节。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/drivers/panfrost/pan_device_id.h` | 设备 UUID、驱动 UUID 与 LUID 的拼法，LUID 是否有效与节点掩码的判定；只依赖标准头，主机单测包含它 |
| `src/gallium/drivers/panfrost/pan_subgroup_caps.h` | 子组宽、最大子组数、支持阶段与支持运算的取值；只依赖标准头，主机单测包含它 |
| `src/gallium/drivers/panfrost/pan_compute_caps.h` | 每组线程数与共享内存的取值，最大子组数由它推导 |
| `src/gallium/drivers/panfrost/pan_screen.c` | 把上面的取值填进屏能力与计算能力，装三个标识的回调 |
| `src/gallium/drivers/panfrost/pan_tex2d_from_buf.h` | 视图类别的判定与缓冲上二维图像的布局换算；依赖标准头与 `pipe/p_defines.h`，主机单测包含它 |
| `src/gallium/drivers/panfrost/pan_cmdstream.c`、`pan_context.c` | 按视图类别发射采样视图、图像描述符与取大小的系统值，维护纹素缓冲的掩码 |
| `src/gallium/drivers/panfrost/pan_device_id_test.c`、`pan_subgroup_caps_test.c`、`pan_tex2d_from_buf_test.c` | 三个主机单测 |
| `src/gallium/frontends/rusticl/core/device.rs`、`api/device.rs` | 按屏的能力与回调决定报哪些扩展与特性 |

## 已知限制

- 驱动 UUID 与 Vulkan 驱动不相等，原因见[驱动 UUID](#驱动%20UUID)。要让两边相等得改 PanVK，不在本模块的改动范围。
- 图像建在缓冲上（`cl_khr_image2d_from_buffer`）的描述符路径只在主机单测与三档构建上核对过，开发板上未验证执行，判据见本文[测试](#测试)。
- 子组运算在开发板上未验证执行，判法见 [testing.md](testing.md) 的"开发板判据"一节。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：无
<!-- docs-tree:deps:end -->
