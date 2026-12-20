# 设计

有类型 UAV 读的附加格式由三处配合：能力类型 129 的一位、逐格式能力位的读集合、翻译给 TGSI 的格式。

## 能力位

`D3D11DDICAPS_SHADER`（129）的回答里报 `TYPED_UAV_LOAD_ADDITIONAL_FORMATS`（`0x20`）`[SDK: um/d3d10umddi.h:7288]`。应答在 `UmdPolicy.h` 的 `D3D11CapsAnswer`：最终最高档不低于 11_0 时（缺省 11_1）与计算位 `0x2`、模板参考值位 `0x10` 一起报，只到 10_x 时报 0。

运行时的判据是三项同时成立：管线等级不低于 11_0、接口序号不小于 7（WDDM 2.0）、这一位置位。序号与地址见 [WDDM 2.x 接口表 › 设计](../ddi-2-x/design.md)的"运行时判据"表。因此：

- 接口 11.1（序号 5）上运行时不读这一位，应用看到的 `D3D11_OPTIONS2.TypedUAVLoadAdditionalFormats` 仍为 0。
- 接口 2.0 起（序号 7 以上）这一位为 1，应用看到的字段为 1。
- 管线等级是 10_1 时驱动报 0，运行时即使接口够高也把字段置 0。

## 有类型读的格式集合

设备报出这一位之后，15 个成组格式必须可读 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/typed-unordered-access-view-loads]`：

| 位宽 | 格式 |
|---|---|
| 128 | `R32G32B32A32_FLOAT`、`R32G32B32A32_UINT`、`R32G32B32A32_SINT` |
| 64 | `R16G16B16A16_FLOAT`、`R16G16B16A16_UINT`、`R16G16B16A16_SINT` |
| 32 | `R8G8B8A8_UNORM`、`R8G8B8A8_UINT`、`R8G8B8A8_SINT` |
| 16 | `R16_FLOAT`、`R16_UINT`、`R16_SINT` |
| 8 | `R8_UNORM`、`R8_UINT`、`R8_SINT` |

其余格式是可选的，由驱动按格式逐个报 `D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD`（`0x40`）。本驱动报 11_0 的 40 个有类型 UAV 写格式里除 `A8_UNORM` 之外的 39 个：

- 这 39 个格式在 Mali 的 v10 格式表里都带 `PAN_BIND_STORAGE_IMAGE`，能当存储图像；读的结果由图像描述符按视图格式转换，不需要额外的硬件能力。
- `A8_UNORM` 在 v10 表里没有存储图像位，写位与读位都不报。逐格式列表与 Mali 规则见[格式能力位](../../uav/format-caps/README.md)（`D11-UAV-FMT`）。

格式位与能力位是两件事：能力位说的是"附加格式的读可用"，格式位说的是"这个格式可读"。运行时把两者合起来给应用看：能力位为 0 时，只有三种 R32 的 `UAV_TYPED_LOAD` 位有效。

## 翻译

`ShaderTGSI_uav.h` 的 `uav_typed_format` 给 `ld_uav_typed` 的 TGSI 内存指令选格式：

| 返回类型 | 读的格式 |
|---|---|
| `FLOAT` | `PIPE_FORMAT_NONE` |
| `UNORM` | `PIPE_FORMAT_NONE` |
| `SNORM` | `PIPE_FORMAT_NONE` |
| `UINT` | `PIPE_FORMAT_R32G32B32A32_UINT` |
| `SINT` | `PIPE_FORMAT_R32G32B32A32_SINT` |

- 浮点与归一化格式带 `NONE`：视图可以是同族的任意一个格式（FLOAT 读配浮点视图，UNORM / SNORM 读配归一化视图），元素格式与分量数由图像描述符按视图转换，指令不写死格式。带 `NONE` 还让"先读后写"的写入不被 `nir_opt_shrink_stores` 截成一个分量。
- 整数两种带四个分量的纯整数格式：`tgsi_to_nir` 按格式的第一个通道定图像指令的数据类型，`NONE` 的类型是 `float`。整数读带 `NONE` 会把读回的值当浮点再转回整数，位样变了。描述符仍按视图格式转换，视图可以是 1、2、4 个分量的整数格式。格式必须带四个分量：`tgsi_to_nir` 的图像变量由第一条访问建、格式取那一条，`nir_opt_shrink_stores` 按变量的分量数截写入；单分量的 R32 会让同槽先读后写的写入只写第一个分量（见[可读写资源 › 有类型 UAV 的格式](../../uav/design.md)）。
- 三个使用方（`tgsi_to_nir`、panfrost 编译器、softpipe）怎样用这个格式，见[可读写资源 › 有类型 UAV 的格式](../../uav/design.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力位按报告的最高档报，不按接口档另判 | 运行时在接口 2.0 起才读这一位，11.1 上报了也不改应用看到的字段；驱动侧只看最高档一个输入，不引入第二处接口判断 | 按 `RK_UMD_DDI` 的取值再门一次 | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/typed-unordered-access-view-loads]` |
| 读集合取 39 个格式（15 个成组加 24 个可选） | 这 39 个都能当 Mali 存储图像，读由描述符转换，上报的位真能用 | 只报 15 个成组格式 | 本文件"有类型读的格式集合" |
| 浮点与归一化格式的读带 `NONE` | 视图格式由图像描述符决定；`NONE` 不截写入的分量 | 按返回类型带 `R32_FLOAT`、`R8G8B8A8_UNORM`、`R8G8B8A8_SNORM` | 本文件"翻译" |
| 整数两种的读带四个分量的纯整数格式 | 图像指令的数据类型按格式取，`NONE` 是 `float`；四个分量让同槽先读后写的写入不被截成一个分量 | 五种返回类型都带 `NONE`；或整数读带单分量 R32 | `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c:2986-2999]` |

## 已知限制

- 软件屏（softpipe）按指令的格式读，`NONE` 读不出值，浮点与归一化格式的有类型读在软件屏上结果未定义。整数格式的读带四个分量的纯整数格式，`util_format_read_4` 按视图读四个分量。`opt_tuav_set` 在软件屏上应记 SKIP。这一条只影响电脑上的软件屏。
- 同一槽的**第一条**访问是有类型原子时，图像变量仍是单分量（原子按规范只带 `R32_UINT`/`R32_SINT`），之后同槽的 `store_uav_typed` 仍会被 `nir_opt_shrink_stores` 截成一个分量。D3D 的有类型原子只定义在 R32 视图上，多分量整数视图上出现"原子 + 写"本身就越界；这条只记边界，不在本次修。
