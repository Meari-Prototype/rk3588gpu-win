# 接口

两个系统值的翻译落点、能力类型 152 的结构与取值、运行时判据与日志行。

## 系统值与翻译落点

| D3D 名字 | 值 | TGSI 语义 | NIR 位置 | 类型 |
|---|---|---|---|---|
| `D3D10_SB_NAME_VIEWPORT_ARRAY_INDEX` | 8 | `TGSI_SEMANTIC_VIEWPORT_INDEX` | `VARYING_SLOT_VIEWPORT` | `int` |
| `D3D10_SB_NAME_RENDER_TARGET_ARRAY_INDEX` | 9 | `TGSI_SEMANTIC_LAYER` | `VARYING_SLOT_LAYER` | `int` |

- 声明形式是 `dcl_output_siv o<寄存器>.<分量>, <名字>`，两个都是标量；写入按普通输出走，落点由声明的分量决定。
- 顶点、域、几何三个阶段共用 `ShaderTGSI.c` 的 `DCL_OUTPUT_SIV` 通用分支，没有按阶段拒绝的代码。
- 域着色器带 DDI 签名时，输出签名里这两个系统值各占一条；翻译层对 `DCL_OUTPUT_SIV` 不按签名配对，名字直接来自字节码。

## 能力类型 152

| 项 | 值 | 依据 |
|---|---|---|
| 枚举名 | `D3DWDDM2_0DDICAPS_D3D11_OPTIONS3` | `[SDK: um/d3d10umddi.h:7234]` |
| 应答结构 | `D3DWDDM2_0DDI_D3D11_OPTIONS3_DATA`，一个 `BOOL` | `[SDK: um/d3d10umddi.h:7590-7593]` |
| 字段 | `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` | 同上 |
| 本驱动的值 | 缺省 `TRUE`（1）；`RK_GS=0` 时 `FALSE`（0） | `UmdPolicy.h` 的 `WDDM20_VP_RT_INDEX_FROM_ANY_SHADER` 与 `Wddm20CapsAnswer` |
| 应用侧字段 | `D3D11_OPTIONS3::VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` | 还要求功能等级 11_1 |

- `DataSize` 小于 4 时不写这个字，`GetCaps` 保持清零；`DataSize` 为 4 时写 1，`RK_GS=0` 时写 0。
- 应答只在接口档不低于 2.0（`RK_UMD_DDI` 取 `20`、`21`、`22`、`26`）时进入；1.3 及以下运行时不询问这一项。

## 运行时判据

运行时把接口版本折算成序号，再按序号与构建号决定是否查询类型 152：

| 接口 | 版本值 | 序号 | 构建号 | 询问类型 152 |
|---|---|---|---|---|
| 11.1 | `0x000b000f00000000` | 5 | 0 | 否 |
| 1.3 | `0x000b001000010000` | 6 | 1 | 否 |
| 2.0 | `0x000b002000090000` | 7 | 9 | 是（序号 7 且构建号不小于 7） |
| 2.1 | `0x000b002200020000` | 8 | 2 | 是（序号大于 7） |
| 2.2 | `0x000b002300050000` | 10 | 5 | 是 |
| 2.6 | `0x000b002700040000` | 15 | 4 | 是 |

- 判据的纯函数是 `UmdPolicy.h` 的 `VpRtIndexFromAnyShaderQueried`，序号换算是 `DdiVersionRank`，构建号是 `DdiVersionBuild`。
- 2.0 的构建号是 9，满足"序号为 7 且构建号不小于 7"；2.1 起序号都大于 7。1.3 及以下序号不大于 7，运行时不查询。

## panfrost 屏能力

| 字段 | 报出的条件 | 用途 |
|---|---|---|
| `vs_layer_viewport` | v10 且几何模拟开着 | 顶点程序写层号与视口号 |
| `tes_layer_viewport` | 同上 | 域程序改写成顶点程序后写层号与视口号 |
| `max_viewports` | 同上，报 16 | 多视口与逐视口裁剪 |

- 几何模拟关闭（`RK_GS=0`）或其它架构时 `max_viewports` 为 1，两个 `*_layer_viewport` 为假。

## 日志

能力应答（接口 2.0 起、运行时询问类型 152 时）：

```
GetCaps: Type=152 DataSize=4
GetCaps: WDDM 2.0 caps type=152 DataSize=4 words=1 w0=0x1 w1=0x0
```

两行都是驱动自己打的：第一行是 `Adapter.cpp` 的入口行（`GetCaps: Type=… DataSize=…`），第二行是应答行。

`RK_GS=0` 时应答行之前多一行原因（每进程一次），应答行的 `w0` 为 0（电脑上 `-swdll` 的 2.6 设备实测）：

```
GetCaps: Type=152 DataSize=4
GetCaps: caps type=152 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=FALSE: RK_GS=0 turns geometry emulation off, the screen then reports 1 viewport and no vs_layer_viewport/tes_layer_viewport (logged once per process)
GetCaps: WDDM 2.0 caps type=152 DataSize=4 words=1 w0=0x0 w1=0x0
```

层数超过 256（每进程一行）：

```
panfrost: render target layers [0, 511] (512 layers) exceed the 256-layer limit of the tiler descriptor layer fields; only the first 256 layers are bound (logged once per process)
```

内部直通几何着色器找不到空闲通用槽（限次）：

```
panfrost: the internal passthrough geometry shader for the stream output object built from domain shader bytecode NOT created (failure 1): the domain shader writes SV_RenderTargetArrayIndex or SV_ViewportArrayIndex and has no free generic varying slot to carry it (input TRIANGLES); patch draws with it are skipped
```

| 行 | 什么时候出现 |
|---|---|
| `WDDM 2.0 caps type=152 … w0=0x1` | `GetCaps` 回答类型 152 |
| `caps type=152 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=FALSE: RK_GS=0 …` | `RK_GS=0` 时第一次回答类型 152 |
| `caps type=152 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=FALSE: software screen (RK_D3D10_SW=1), answered like caps type 136 …` | 软件屏（不是 `pan10` 仿真）上第一次回答类型 152 |
| `exceed the 256-layer limit` | 绑定的视图层数超过 256，只绑前 256 层 |
| `no free generic varying slot to carry it` | 域写满 32 个通用槽且带流输出，直通程序无法创建 |
| `the domain shader writes an output the internal passthrough geometry shader cannot carry` | 旧实现在域写 `SV_PrimitiveID` 且带流输出时回这一行；现行代码已按顶点数组搬这个输出，这一行不会出现 |

- 视口号越界与层号越界按 D3D 规则约定取 0，不写日志；层号的硬件行为未单独核对。
