# 可读写资源：有类型 UAV 的格式

本文说明有类型 UAV 在写入、有类型读与原子三种用法下对格式的要求，以及着色器翻译给 TGSI 指令带的格式。

## D3D11 的规则

有类型 UAV 的元素格式由绑定的视图决定。D3D 的 `dcl_uav_typed` 只写四个分量的返回类型，不写格式。`RWTexture2D<float>` 与 `RWTexture2D<float4>` 编出同样的声明 `dcl_uav_typed_texture2d (float,float,float,float)`。因此，着色器翻译不知道视图有几个通道。

| 用法 | 指令 | 视图的格式 | 依据 |
|---|---|---|---|
| 只写 | `store_uav_typed` | 写入四个 32 位分量，按视图的格式转换后存储 | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/store-uav-typed--sm5---asm-]` |
| 有类型读 | `ld_uav_typed` | 11_0 只保证 `R32_FLOAT`、`R32_UINT`、`R32_SINT` | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/ld-uav-typed--sm5---asm-]` |
| 有类型原子 | `atomic_*`、`imm_atomic_*` | 只有 `R32_UINT`、`R32_SINT`；声明的返回类型是 `UINT` 或 `SINT` | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/atomic-iadd--sm5---asm-]`、`[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/imm-atomic-exch--sm5---asm-]` |

- 只写的格式范围是 11_0 硬件格式表里 UAV Typed Store 为 required 的格式。40 个是 D3D 表的写集合；本驱动实际报 `UAV_WRITES` 与 `UAV_READS` 的是 39 个，`A8_UNORM` 的 DDI 两位都不报，见[格式能力位](format-caps/README.md)（`D11-UAV-FMT`）。应用侧看到的 `UAV_TYPED_STORE` 是运行时按 11_0 表算的，不是 DDI 位。
- 有类型读的其余格式要设备同时报告 `TypedUAVLoadAdditionalFormats` 与该格式的 `D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD`（`0x40`）`[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/typed-unordered-access-view-loads]` `[SDK: um/d3d11.h:6289、:7680]`。本驱动报告这项能力（`TYPED_UAV_LOAD_ADDITIONAL_FORMATS`，能力类型 129 的 `0x20` 位），15 个成组格式必须可读，其余可选格式按能当存储图像的范围报，见[有类型 UAV 读的附加格式](../optional/typed-uav-load/README.md)（`D11-OPT-TUAV`）。
- 原子的格式能力位是 `D3D11_FORMAT_SUPPORT2_UAV_ATOMIC_*`（`0x1`～`0x20`）`[SDK: um/d3d11.h:6284-6289]`。
- fxc 10.1 编 `RWTexture2D<float4>` 的读时，在着色器的要求里写 "Typed UAV Load Additional Formats"。编 `RWTexture2D<unorm float>` 的读时不写这项要求。

## 翻译带的格式

`ShaderTGSI_uav.h` 的 `uav_typed_format` 按用法与返回类型给出 TGSI 内存指令的 `Memory.Format`：

| 返回类型 | 写入 | 有类型读 | 原子 |
|---|---|---|---|
| `FLOAT` | `NONE` | `NONE` | 拒绝 |
| `UINT` | `NONE` | `R32G32B32A32_UINT` | `R32_UINT` |
| `SINT` | `NONE` | `R32G32B32A32_SINT` | `R32_SINT` |
| `UNORM` | `NONE` | `NONE` | 拒绝 |
| `SNORM` | `NONE` | `NONE` | 拒绝 |

- 写入带 `PIPE_FORMAT_NONE`。当写入带单通道格式时，panfrost 只送出第一个分量。因此写入不带格式，四个分量都交给图像描述符转换。
- 有类型读的 `FLOAT`、`UNORM`、`SNORM` 也带 `NONE`：视图可以是同族的任意一个格式（FLOAT 读配浮点视图，UNORM / SNORM 读配归一化视图），元素格式与分量数由图像描述符按视图转换，指令不写死格式。
- `UINT`、`SINT` 的有类型读带 `R32G32B32A32_UINT`、`R32G32B32A32_SINT`。图像指令的数据类型按格式取（见"tgsi_to_nir"一节），`NONE` 的数据类型是 `float`；整数读带 `NONE` 会把读回的值当浮点再转回整数，位样变了。格式必须带四个分量：`tgsi_to_nir` 的图像变量由第一条访问建、格式取那一条，`nir_opt_shrink_stores` 按变量的分量数截写入；单分量的 R32 会让同槽先读后写的写入只写第一个分量（见下面"panfrost"一节）。描述符仍按视图格式转换，视图可以是 1、2、4 个分量的整数格式。
- 声明（`DCL IMAGE`）也带 `NONE`。原始与结构化 UAV 的声明与指令仍是 `R32_UINT`。
- 声明时拒绝 `MIXED`、`DOUBLE`、`CONTINUED`、`UNUSED` 与枚举外的返回类型，原因写槽位与返回类型。
- 原子拒绝 `FLOAT`、`UNORM`、`SNORM`，原因写指令、槽位与返回类型，例如：

  ```
  ATOMIC_IADD (173) on u0: a FLOAT (5) typed UAV is not R32_UINT or R32_SINT; typed atomics need return type UINT or SINT
  ```

## 三个使用方

TGSI 的格式有三个使用方：`tgsi_to_nir`、panfrost 的编译器与 softpipe。下面三节写各自怎样用这个格式，以及上表在每处为什么成立。

### tgsi_to_nir

- 图像指令的数据类型按格式的第一个通道取：纯整数格式是 `uint` 或 `int`，其余格式（含 `NONE`）是 `float` `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c:2987-2999]`。
- 写入的分量数按 TGSI 的写掩码取 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c:2751-2752]`。`store_uav_typed` 的掩码恒为 `.xyzw`，因此 `image_store` 有 4 个分量。
- 格式写进 intrinsic 的 `format` `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c:2699]`。每个槽的图像变量由这个槽的第一条访问创建，带那一条的格式 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c:1577-1603]`。
- 当 intrinsic 的格式是 `NONE` 时，换成下标形式的那一步取图像变量的格式 `[参考: mesa/src/mesa-26.0.8/src/compiler/nir/nir.c:2811-2813]`。因此，当一个槽先读后写时，写入得到读的格式。浮点与归一化格式的读带 `NONE`，变量格式是 `NONE`，写入不截分量；整数格式的读带四个分量的纯整数格式，变量格式是四个分量，写入也不截分量（单分量的 R32 曾被截成一个分量，见下面"已知限制"里已去掉的那条）。
- 整数 UAV 的写入数据类型也是 `float32`。写入的值原样传下去，不做类型转换。

### panfrost 编译器（Valhall v10）

- `bi_optimize_nir` 运行 `nir_opt_shrink_stores(nir, true)` `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c:5841]`。当图像写入的格式是 `NONE` 时，这一步不截分量；其余格式截成格式的通道数 `[参考: mesa/src/mesa-26.0.8/src/compiler/nir/nir_opt_shrink_stores.c:35-56]`。
- 图像写入发 `ST_CVT`，寄存器格式是 AUTO：转换按图像描述符里的格式做，`src_type` 只核是 32 位 `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c:1636-1652]`。因此，整数 UAV 的 `float32` 数据类型不改变写入的位样。
- 缓冲图像的写入换成 `nir_store_converted_mem_pan`，转换描述符取自纹素缓冲描述符 `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c:6566-6585]`。
- 离线编译 fl11probe 的着色器（`d3d10umd_shader_test --tgsi --nir`，设 `BIFROST_MESA_DEBUG=shaders`）的最后一条写入：

  | 着色器 | 最后一条写入 |
  |---|---|
  | `RWTexture2D<float4>`，写 `R8G8B8A8_UNORM` | `ST_CVT.slot1.v4.auto.end @r6:r7:r8:r9` |
  | `RWTexture2D<float4>`，写 `R16G16B16A16_FLOAT` | `ST_CVT.slot1.v4.auto.end @r0:r1:r2:r3` |
  | `RWTexture2D<uint>` 只写 | `ST_CVT.slot1.v4.auto.end @r2:r3:r4:r5` |
  | `RWTexture2D<uint>` 读改写 | 读 `LD_TEX_IMM.v4.u32`，写 `ST_CVT.slot2` 送四个分量（改前只送 `@r2` 一个） |

- 限制：Bifrost（v6、v7）的 `LEA_ATTR_TEX` 按 `src_type` 取寄存器格式 `[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bifrost_compile.c:1582-1585]`。在这两代上，整数 UAV 的写入会按 `float` 处理 `[推断]`。Mali-G610 是 v10，不受影响。
- 边界：同一槽的**第一条**访问是有类型原子时，图像变量仍是单分量（原子按规范只带 `R32_UINT`/`R32_SINT`），之后同槽的写入仍被 `nir_opt_shrink_stores` 截成一个分量。有类型原子只定义在 R32 视图上，多分量整数视图上"原子 + 写"本身就越界；这条只记边界。

### softpipe

- 写入格式是 `NONE` 时，softpipe 按资源的格式写 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_image.c:313-314]`。读与原子按指令的格式 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_image.c:230-271]`。
- 当纹理资源与视图的格式相同时，写入结果正确。fl11probe 的 `uav_typed` 属于这种情形。
- 限制：D3D 用户态驱动把格式为 `UNKNOWN` 的缓冲建成 `R8_UINT`（`Resource.cpp` 的 `CreateResource`）。softpipe 写有类型缓冲 UAV 时按 `R8_UINT` 写，结果错误。
- 限制：资源是 TYPELESS、视图是同族的另一格式时，softpipe 同样按资源的格式写。
- 限制：读的格式是 `NONE` 时 softpipe 按指令的格式读，`util_format_read_4` 用 `NONE` 读不出值，浮点与归一化格式的有类型读在软件屏上结果未定义。整数格式的读带四个分量的纯整数格式，`util_format_read_4` 按视图读四个分量。探针的 `opt_tuav_set` 在软件屏上应记 SKIP。
- 这几条只影响电脑上的软件屏。panfrost 按视图的描述符转换，不受影响。

## 测试

- PC 单测 `d3d10umd_shader`（`ShaderTGSI_test.c`）：五种返回类型在三种用法下的格式逐项核（读：`FLOAT`、`UNORM`、`SNORM` 是 `NONE`，`UINT`、`SINT` 是 `R32G32B32A32_UINT`、`R32G32B32A32_SINT`），`MIXED`、`DOUBLE`、`CONTINUED`、`UNUSED`、0、10 与 `0xFFFFFFFF` 三种用法都拒绝。
- 同一单测输入 fl11probe 的四个着色器（fxc 10.1 编出的原样字节码：`float4` 写 `R8G8B8A8_UNORM` 与 `R16G16B16A16_FLOAT`、`uint` 只写、`int` 读改写）。核 TGSI 的声明、写入与读的格式，`nir_opt_shrink_stores` 前后写入的分量数（四个都是 4 与 4），再经过 panfrost 编译。
- PC 单测 `d3d10umd_shader_sm5`：`ps_uav_write`、`cs_rwtexture` 的写入格式是 `NONE`、分量数 4；`FLOAT` UAV 上的原子返回错误。
- 这两个单测只在 `build-tests=true` 且带 D3D 用户态驱动的 x64 构建里编译。
- 整链 `fl11probe -swdll <x64 DLL> -uav` 与 `-warp -uav`（设 `RK_UMD_FL11=1`）：`uav_typed` 的九个变体都通过（第五个只写格式之后加了一项 `R8G8B8A8_UINT` 的先读后写）。
