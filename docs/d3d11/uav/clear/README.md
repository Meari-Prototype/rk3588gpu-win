---
id: D11-UAV-CLEAR
title: 清除
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UavClearPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UavClearPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
---
# 清除

按整数与浮点清除可读写资源视图，按视图格式换算，写进视图的字节范围。

## 职责

- 负责：`pfnClearUnorderedAccessViewUint` 与 `pfnClearUnorderedAccessViewFloat` `[SDK: um/d3d10umddi.h:2363-2366、:2548-2549]`。
- 负责：`ClearView` 清到无序访问视图时的换算与填写。入口在[D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/design.md#按矩形清视图)的 `ClearView11_1`。
- 负责：按整数与浮点两种取值清除，并按视图的格式换算。
- 负责：缓冲与纹理两类资源，范围就是视图自己声明的范围。`ClearView` 还可以只清矩形内的元素。
- 不负责：视图的建与删，归[视图对象](../views/README.md)（`D11-UAV-VIEW`）。清除按视图进行，没有视图无法清除。
- 不负责：追加与消耗的隐藏计数缓冲。清除不重置它，`CopyStructureCount` 归[计数器](../counters/README.md)（`D11-UAV-CNT`）。
- 依赖：`D11-UAV-VIEW`（视图的格式与范围）、`D3D-RES`（资源与格式）。

## 两个入口

| 入口 | 签名 | 取值 | 适用的视图格式 |
|---|---|---|---|
| `ClearUnorderedAccessViewUint` | `(HDEVICE, UAV, CONST UINT[4])` | 4 个 32 位整数 | 全部有类型格式；原始与结构化缓冲也成立 |
| `ClearUnorderedAccessViewFloat` | `(HDEVICE, UAV, CONST FLOAT[4])` | 4 个浮点 | 只收浮点、UNORM、SNORM 格式 |

- 两个都是 `void`：参数非法时运行时在 API 层拦住，驱动回不了错。驱动自己的拒绝只写日志，不做事。
- 清除不要求视图先绑定，直接对视图句柄调用。
- 两个入口都遵守谓词：设了谓词且谓词为假时不清 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:17834-17846]`。清除走 `clear_buffer`、`texture_subdata` 与映射写，驱动的 `render_condition` 管不到这几条路；谓词由入口开头调 `Query.cpp` 的 `CheckPredicate` 判断，跳过时那里写一行日志。

## 整数清除的换算

按通道位数取低位。元素的第 n 个通道取 `Values` 里对应分量的低 N 位，N 是该通道的位宽；分量与通道的对应关系是 D3D 的 R、G、B、A。元素里没有对应通道的分量（格式只有一两个通道）不写。

| 情况 | 换算 | 例子 |
|---|---|---|
| 原始与结构化缓冲 | 每个 32 位字写 `Values[0]` | `Values = {1,2,3,4}` 时整段缓冲每个字是 1 |
| 32 位通道 | 整个分量原样写入 | `R32_UINT` 写 `Values[0]` |
| N 位通道（N < 32） | 取低 N 位 | `R10G10B10A2_UINT` 的 A 通道只留低 2 位 |
| 通道数少于 4 | 多余的分量丢掉 | `R8_UNORM` 只写 `Values[0]` |
| 只有 A 通道 | 取 `Values[3]` | `A8_UNORM` |
| 打包格式 | 按各通道的位宽与位移拆开 | `R10G10B10A2`、`R11G11B10` |

- 不做缩放：`R8G8B8A8_UNORM` 上用整数清除，`Values[0] = 0xFF` 写进通道就是 0xFF，代表 1.0。
- 依据是 D3D11 的 `ClearUnorderedAccessViewUint` 规则：对齐到通道位宽取低位，原始与结构化缓冲按 32 位字写 `Values[0]` `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-clearunorderedaccessviewuint]`。

## 浮点清除的换算

只对每个通道都是浮点、UNORM 或 SNORM 的格式成立。UINT 与 SINT 格式拒绝：D3D11 规定浮点清除不用于整数格式 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-clearunorderedaccessviewfloat]`。

| 通道类型 | 换算 | 例子 |
|---|---|---|
| 浮点（32 位、16 位） | 按通道位宽化成 IEEE 位型 | `R32_FLOAT` 写 0.25 的位型；`R16G16B16A16_FLOAT` 写半精度位型 |
| 11 / 10 位浮点 | 按打包格式的浮点位型 | `R11G11B10_FLOAT` |
| UNORM | 夹到 `[0, 1]`，乘通道最大值并四舍五入 | `R8G8B8A8_UNORM` 的 0.25 → 0x40、0.75 → 0xBF |
| SNORM | 夹到 `[-1, 1]`，乘通道最大值并四舍五入，负数按补码写 | `R8G8B8A8_SNORM` 的 -1.0 → 0x81 |

- 换算用 util 的 `util_format_pack_rgba`，它按格式描述选整数、有符号或浮点的打包函数，UNORM / SNORM 的缩放与夹范围都在里面。
- 浮点的 0.25 / 0.75 在 8 位 UNORM 上是 64 / 191，与半格有距离，比对不依赖舍入方向。

## ClearView 清到无序访问视图

`ClearView` 的颜色始终是 4 个浮点。清到无序访问视图时，换算按视图格式分成两条 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11_1/nf-d3d11_1-id3d11devicecontext1-clearview]`。

| 格式 | 换算 |
|---|---|
| 浮点、UNORM、SNORM | 与上面的浮点清除相同，`PackClearFloat` |
| UINT、SINT | 把浮点当成该通道的整数值。向零取整，越界与正负无穷夹到通道范围，NaN 为 0。再按整数清除的位段写入 |
| 原始与结构化缓冲 | `Color[0]` 按 32 位无符号整数收，每个字写这个值 |

- 235.0 落到 235。235.7 同样落到 235，不进位到 236。
- `R8G8B8A8_UINT` 上，-1 与 NaN 写成 0，大于 255 的值写成 255。
- `R8G8B8A8_UNORM` 上，0.25、0.4、0.6、1.0 写成 `0x40 0x66 0x99 0xFF`。

矩形与层：

- 矩形表为空，或个数为 0 时，清整段视图。个数为 0 时不读指针。
- 空矩形与倒置矩形跳过。越界部分不清。
- 纹理矩形按像素。缓冲矩形的 `top` 为 0、`bottom` 为 1，`left` 到 `right` 是元素范围 `[left, right)`。
- 数组的每一层都清同一块矩形。
- 3D 纹理写资源 `target` 的原值后不做。

填写沿用上面的缓冲与纹理路径。子矩形只写框内的字节。

## 用哪个格式

换算按视图格式（`UnorderedAccessView::clear_format`），不按资源格式。

- 有类型视图的 `clear_format` 是视图建好时翻出来的 pipe 格式；原始与结构化视图是 `PIPE_FORMAT_NONE`，整数清除按 32 位字处理，浮点清除拒绝。
- 资源格式与视图格式可以不同：TYPELESS 资源在 gallium 里映成某个有类型格式，例如 `R32_TYPELESS` 映成 `R32_FLOAT`，而视图是 `R32_UINT`。
- 纹理清除要求两种格式的块字节数相同，否则行距对不上，拒绝并写原因。D3D11 只允许同族格式之间建视图，正常用法不会遇到。

## 缓冲与纹理的写法

| 类型 | 写入范围 | 路径 |
|---|---|---|
| 缓冲 | `image.u.buf.offset` 起 `size` 字节 | 有 `clear_buffer` 就用它，没有就映射写 |
| 纹理 | 视图的 mip 与层范围，整层宽高 | 有 `texture_subdata` 就逐层传，没有就映射逐行写 |

- 缓冲的 `clear_buffer` 按元素字节数重复元素模式。panfrost 与 llvmpipe 都有（panfrost 是 `u_default_clear_buffer`），它按 `PIPE_MAP_DISCARD_RANGE` 映射，上一批还在用这块缓冲时驱动换一块新的给这次写，不会与 GPU 上的写并发。softpipe 没有 `clear_buffer`，退到映射写：软件屏在 CPU 上按程序顺序执行，上一批的写已经落地。这个做法与绑定时写初始计数相同 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_resource.c:3136-3137；mesa/src/mesa-26.0.8/src/gallium/drivers/llvmpipe/lp_surface.c:521；mesa/src/mesa-26.0.8/src/gallium/drivers/softpipe/sp_texture.c:509]`。
- 不用 `pipe->clear_texture`：它收 `pipe_color_union`，只能按浮点或整数通道值填色，表达不了整数清除"按通道位宽截取 `Values` 低 N 位"的字节语义；`texture_subdata` 直接传 policy 计算的精确字节。逐层 `PIPE_MAP_DISCARD_RANGE` 只换这一层，其它层的内容不动；panfrost 对子框更新走整块拷贝分支，拷贝保留其余层 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_resource.c:2200-2215]`。
- 纹理的行距按视图格式算：`util_format_get_stride(视图格式, 层宽)`。一层暂存的字节数是行字节数乘行数，用 64 位算；放不进 32 位时（例如 16384×16384 的 `R32G32B32A32` 一层正好 4 GiB）按"范围不符"拒绝并写出宽、高与行字节数，不让乘积回绕成一块过小的暂存、再按整层写出它。逐层 `texture_subdata`，`u_default_texture_subdata` 自己加 `PIPE_MAP_DISCARD_RANGE`，范围就是这一层，不改动的层不受影响 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_transfer.c:74-93]`。
- 视图范围在清除时再钳一次：偏移已在资源外就拒绝；大小越过资源末尾就钳到末尾。
- 清除不动隐藏计数缓冲。D3D11 的清除只改数据，追加与消耗的计数由初始计数与原子操作维护。

## 拒绝

两个入口都是 `void`，拒绝就是不做事，并写一行原因：视图句柄、资源句柄、视图格式名与值、`clear_format`、缓冲的偏移与大小或纹理的 mip 与层范围、资源格式，最后是判定原因。

```
ClearUnorderedAccessViewFloat #1: REJECT hView=... res=... fmt=PIPE_FORMAT_R32_UINT(90) clear_format=PIPE_FORMAT_R32_UINT level=0 layers=0..0 resFmt=PIPE_FORMAT_R32_UINT(90): the format has no float, UNORM or SNORM channel (float clear is not defined for integer formats)
ClearUnorderedAccessViewUint #1: REJECT hView=... res=... fmt=PIPE_FORMAT_R8G8B8A8_UNORM(28) clear_format=PIPE_FORMAT_R8G8B8A8_UNORM offset=0 size=4096 bufBytes=4096 raw=0 structured=0: the view byte range is outside the buffer
```

原因分六类，每个入口各一套限频计数器，同一个原因只在限频窗口内打第一次（前 3 次全打，之后每 1024 次一行）：

| 原因 | 什么时候 |
|---|---|
| 格式不能浮点清除 | 整数格式的浮点清除 |
| 通道位移取不到 | 通道位移互相重叠或越过元素（压缩、子采样、多平面布局），UAV 格式不会遇到 |
| 元素大小不可编码 | 块字节数为 0 或超过 16 字节 |
| 视图句柄不活 | 句柄为空或建视图失败后对象留空 |
| 取值数组为空 | `pValues` 为空 |
| 范围不符 | 视图范围在资源外、视图与资源的块字节数不同、一层暂存的字节数放不进 32 位、映射失败、暂存分配失败 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/Uav.cpp` | 两个入口；共用的清除主体；缓冲与纹理的填写；`UavClearViewRects`（`ClearView` 的 UAV）；拒绝日志 |
| 同目录 `UavClearPolicy.h` | 纯逻辑：整数取低位、浮点格式门与换算、`ClearView` 的整数颜色、视图类型、矩形裁剪 |
| 同目录 `UavClearPolicy_test.cpp` | 上者的 PC 单测 |
| 同目录 `State.h` | `UnorderedAccessView` 结构与 `clear_format` 字段 |

## 测试

- PC 单测 `d3d10umd_uav_clear`（`src/panfrost/lib/kmod/meson.build`）：11_0 硬件格式表有类型 UAV 写的 40 个格式逐个核。整数换算按本文的通道表逐字节比；浮点换算只对其中 21 个浮点 / UNORM / SNORM 格式成立，19 个整数格式拒绝；UNORM / SNORM 每个通道按位宽核（容差 1 LSB），浮点通道按 IEEE 位型核（`R11G11B10_FLOAT` 按整个字核 11 / 10 位位型 0x1D0340）。通道表另与 `util_format_description` 的真表逐格式核通道数、位宽、分量对应与块字节数。
- 单测还核探针的实际取值：原始缓冲 `{1,2,3,4}` 每字写 1；`R32_UINT` 写 7（探针 `cv2` 的 `{7,8,9,10}`）；`R8G8B8A8_UNORM` 的 `{0.25, 0.75, 0, 1}` 得到 0x40、0xBF、0x00、0xFF；`R32_FLOAT` 写 0.25。
- `ClearView` 另核：`R32_UINT` 的 235.7 得到 235；`R8G8B8A8_UINT` 上 -1、NaN 为 0、1e10 夹到 255；`R8G8B8A8_UNORM` 的 0.25、0.4、0.6、1.0 得到 `0x40 0x66 0x99 0xFF`；缓冲颜色 7.0 得到 7。视图类型按 `D3D11DDI_HANDLETYPE` 的 0～19 每个取值各测一次，另加 20、21、100 与 `0xFFFFFFFF`。12 是开发板实测的无序访问视图。矩形覆盖空、倒置、越界，以及个数为 0 而指针非空。深度格式核 `Z32_FLOAT` 收下、`Z24_UNORM_S8_UINT` 因带模板拒绝。
- 一层暂存的字节数另核：行字节数 262144（16384 宽的 `R32G32B32A32`）乘 16384 行拒绝、乘 16383 行得 4294705152；256 乘 64 得 16384（探针的 64×64 `R8G8B8A8`）；1 乘 `0xFFFFFFFF` 得 `0xFFFFFFFF`；2 乘 `0x80000000` 拒绝；行字节数为 0 或输出指针为空拒绝。
- 整链 `fl11probe -swdll <x64 DLL> -uav`：`uav_clear` 通过（整数清原始缓冲与 `R32_UINT` 纹理、浮点清 `R8G8B8A8_UNORM` 与 `R32_FLOAT` 纹理，逐字节一致）。`-cs` 十一项全部通过。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[资源与格式](../../../d3d-umd/resources/README.md)（`D3D-RES`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->

## 术语

- UAV：无序访问视图，D3D 的 `u#`。
- 视图格式：建 UAV 时给的格式，清除按它换算。
- 原始缓冲：`R32_TYPELESS` 格式带 `RAW` 标志的缓冲视图，按 32 位字访问。
- 结构化缓冲：带结构步长的缓冲，视图格式是 `UNKNOWN`。
