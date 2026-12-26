---
id: D11-UAV-VIEW
title: 视图对象
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavViewPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavViewPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
---
# 视图对象

可读写资源视图的创建与销毁，以及追加与计数标志分配的隐藏计数缓冲。

## 职责

- 负责：`pfnCalcPrivateUnorderedAccessViewSize`、`pfnCreateUnorderedAccessView`、`pfnDestroyUnorderedAccessView` `[SDK: um/d3d10umddi.h:2357-2362、:2545-2547]`。
- 负责：建视图的参数：格式、资源维度、按维度的切片；缓冲包含首元素、元素数与标志 `[SDK: um/d3d10umddi.h:2240-2284]`。
- 负责：追加与计数标志分配隐藏计数缓冲。
- 不负责：把视图绑到计算阶段与输出合并阶段，归[绑定](../binding/README.md)（`D11-UAV-BIND`）。
- 不负责：清除与计数拷贝，归[清除](../clear/README.md)（`D11-UAV-CLEAR`）与[计数器](../counters/README.md)（`D11-UAV-CNT`）。
- 不负责：视图格式的能力位，归[格式能力位](../format-caps/README.md)（`D11-UAV-FMT`）。
- 依赖：`D3D-RES`（资源与格式）。视图指向的缓冲与纹理由资源模块创建。

## 支持的视图

视图对象不申请 pipe 侧对象。gallium 的 `pipe_image_view` 是值，建视图时把模板存进 `UnorderedAccessView`；绑定阶段原样交给 `pipe->set_shader_images`。

| 维度 | 资源形状 | 切片字段 | 图像 |
|---|---|---|---|
| `BUFFER` | 缓冲 | `FirstElement`、`NumElements`、`Flags` | 缓冲图像 |
| `TEXTURE1D` | 1D、1D 数组 | `MipSlice`、`FirstArraySlice`、`ArraySize` | 1D 或 1D 数组图像 |
| `TEXTURE2D` | 2D、2D 数组、立方体、立方体数组 | 同上 | 2D 或 2D 数组图像；立方体资源按 6 × N 层的二维数组 |
| `TEXTURE3D` | 3D | `MipSlice`、`FirstW`、`WSize` | 3D 图像，层范围就是 W 切片，按 `MipSlice` 那一级的深度核 |

- 1D 数组与 2D 数组用 `TEXTURE1D` / `TEXTURE2D` 维度加 `ArraySize` 表示，DDI 没有单独的数组维度 `[SDK: um/d3d10umddi.h:2240-2284]`。
- `UNKNOWN`、`TEXTURECUBE`、`BUFFEREX` 不是 UAV 的视图维度，拒绝：运行时不会把 UAV 的视图维度设为 `TEXTURECUBE` `[SDK: um/d3d10umddi.h:2275]`。立方体资源上的 UAV 用 `TEXTURE2D` 维度，功能规范允许把立方体看作二维数组，每个面是一层 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:2738、:2748]`。
- 3D 视图的 W 切片范围按 `MipSlice` 那一级的深度 `max(depth0 >> MipSlice, 1)` 核：`WSize` 不超过该级深度减 `FirstW` `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:3050-3056]`（`UavViewPolicy.h` 的 `TextureViewLayers`）。
- 3D 的单层 W 切片表示为 3D 图像上的 `first_layer == last_layer`，不标 `is_2d_view_of_3d`：着色器声明仍是 `RWTexture3D`，按 2D 看会让坐标维度对不上。
- 图像访问标志是读写（`PIPE_IMAGE_ACCESS_READ_WRITE`）。槽位号由绑定阶段决定，约定见[可读写资源的声明与读取](../../sm5/uav-load/README.md)（`D11-SM5-ULOAD`）。

## 缓冲视图的三种

| 种类 | 判定输入 | 图像格式 | 元素大小 | 标志 |
|---|---|---|---|---|
| 原始 | `Flags` 带 `RAW`，格式 `UNKNOWN` 或 `R32_TYPELESS` | `R32_UINT` | 4 字节 | 只允许 `RAW` |
| 结构化 | 格式 `UNKNOWN`，资源是结构化缓冲 | `R32_UINT` | 资源的 `ByteStride` | `APPEND`、`COUNTER` 及其组合 |
| 有类型 | 具体格式，资源不是结构化的 | 视图格式 | 格式的块字节数 | 不许带 `APPEND` / `COUNTER` |

- 原始与结构化是 `R32_UINT` 的缓冲图像，按 32 位字访问。槽位与格式的约定见[可读写资源的声明与读取](../../sm5/uav-load/README.md)（`D11-SM5-ULOAD`）第 1 条。原始视图的元素就是 32 位字，结构化视图按步长把元素折成字。
- `image.u.buf.offset` 与 `size` 是字节：首元素乘元素大小、元素数乘元素大小。`NumElements = 0xFFFFFFFF` 表示到缓冲末尾，按剩余字节折算。
- `RAW` 与 `APPEND` / `COUNTER` 不能组合；`APPEND` / `COUNTER` 只对结构化缓冲成立 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_buffer_uav]`。`D3D11_BUFFER_UAV_FLAG_*` 的位值见 `[SDK: um/d3d10umddi.h:2246-2248]`。
- 原始视图的元素是 4 字节，结构化步长必须是 4 的倍数；有类型视图的元素大小就是格式的字节数，1、2 字节的格式（`R8`、`R16`、`R8G8` 一类）也收：有类型缓冲视图的格式与 1D/2D/3D 视图一样自由，4 字节的要求只对原始与结构化成立 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:3204-3209]`。元素数不能为 0，范围不能越过缓冲。
- `clear_format` 是有类型视图的格式，原始与结构化视图为 `PIPE_FORMAT_NONE`（清除模块对这两种按 32 位字处理）。

## 隐藏计数缓冲

`Flags` 带 `APPEND` 或 `COUNTER` 时，建视图时分配一块隐藏计数缓冲。

| 项 | 取值 |
|---|---|
| 资源形状 | `PIPE_BUFFER`，宽 4 字节，单层 |
| 格式 | `PIPE_FORMAT_R8_UINT`，与前端建的缓冲相同，`CopyStructureCount` 的区域拷贝要求两边块字节数相同；着色器按着色器缓冲访问，不看格式 |
| 绑定 | `PIPE_BIND_SHADER_BUFFER`，不加图像绑定 |
| 数据布局 | 偏移 0 起 4 字节，小端序的 32 位无符号计数 |
| 初值 | 建视图时写 0；绑定阶段给的初始计数覆盖它 |

- 计数器接着色器缓冲槽，不占图像槽，一个槽一个 32 位计数。约定见[可读写资源的声明与读取](../../sm5/uav-load/README.md)（`D11-SM5-ULOAD`）第 3 条。
- 建视图时把这块缓冲写成 0：D3D11 的追加与消费视图从 0 号元素起算，第一次以空初始计数数组绑定也不能沿用未初始化的显存。初值与绑定覆盖的规则见[计数器](../counters/README.md)。
- 绑定阶段把初始计数写进这块缓冲；`-1` 表示保持当前值。`CopyStructureCount` 从偏移 0 拷 4 字节到目的缓冲。
- 追加与消耗在着色器里对这块缓冲做原子加减 1，追加返回的旧值就是元素下标。
- 视图销毁时放掉这块缓冲的引用。

## 拒绝

建视图的失败经 `pfnSetErrorCb` 回 `E_OUTOFMEMORY`，对象留空，绑定与销毁都安全。运行时只把 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED` 当可恢复错误，别的码当致命错误移除设备。

日志按"拒绝要写原因"的规则记一行：视图句柄、资源句柄、格式名与值、维度与判定原因，并按维度打印切片字段。`BUFFER` 维打印 `Flags`、`FirstElement`、`NumElements`、资源的 `ByteStride` 与 `bufBytes`（缓冲字节数）；`TEXTURE1D` / `TEXTURE2D` 打印 `MipSlice`、`FirstArraySlice`、`ArraySize` 与资源的层数；`TEXTURE3D` 打印 `MipSlice`、`FirstW`、`WSize` 与 `MipSlice` 那一级的深度。

```
CreateUnorderedAccessView #3: REJECT fmt=R8G8B8A8_UNORM(27) dim=BUFFER(1) flags=0x7 first=0 num=64 ByteStride=0 bufBytes=4096 hResource=... hView=...: the buffer flags are not a valid combination
CreateUnorderedAccessView #1: REJECT fmt=UNKNOWN(0) dim=TEXTURE2D(3) mip=0 first=2 num=4 layers=4 hResource=... hView=...: the texture view format is UNKNOWN (a concrete format is required)
```

拒绝原因分七类：维度不是 UAV 维度、视图维度与资源形状不相容、格式不能用作该视图、资源是否结构化与视图种类不符、标志组合非法、元素范围越过缓冲、切片越过资源。七类原因各用一个限频计数器，同一个原因只在限频窗口内打第一次（前 3 次全打，之后每 1024 次一行）。

资源句柄不活、或计数缓冲分配失败，也各写一行原因并拒绝。纹理视图的格式不能是 `UNKNOWN`：D3D11 的纹理 UAV 要具体格式，资源的格式是 TYPELESS 或 NONE 时也按格式拒绝并写原因。原始（`RAW`）视图即使送 `UNKNOWN` 格式，也只按原始处理，不同时标成结构化。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/Uav.cpp` | 三个入口：私有区大小、建、删；计数缓冲分配；拒绝日志 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/UavViewPolicy.h` | 纯逻辑：维度、缓冲标志、元素范围、切片判定 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/UavViewPolicy_test.cpp` | 上者的 PC 单测 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/State.h` | `UnorderedAccessView` 结构与 `CastUnorderedAccessView` |

## 测试

- PC 单测 `d3d10umd_uav_view`（`src/panfrost/lib/kmod/meson.build`）：视图维度 0～6 逐个；缓冲标志 `RAW` / `APPEND` / `COUNTER` 的八种组合与枚举外的位；结构化、原始、有类型三种的范围折算；3D 的 W 切片与 2D 数组层范围；3D 各级深度、1 与 2 字节的有类型缓冲视图、立方体资源上的二维数组视图。输入取自探针 `fl11probe -uav` 的实际值（结构化 64 字节、步长 4、16 元素；原始 512 字；追加 64 元素；初始计数 8 元素）。
- 整链 `fl11probe -swdll <x64 DLL> -uav`：十个子测试从整组跳过转为实际运行。视图都建起来了；写入结果依赖绑定与清除，见那两个模块的文档。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
