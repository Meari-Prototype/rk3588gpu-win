# 呈现与交换链的 DDI 规则

本文件记 D3D 运行时与 DXGI 调用户态驱动做呈现的规则。驱动怎样填这些字段、板上见到什么帧，见[呈现与 DXGI](../../d3d-umd/present/README.md)。依据里 `um/`、`shared/` 指[显存让出与收回](README.md#显存让出与收回)一节列出的编译电脑上的两个 NuGet 包。

- 文档号：`EXT-D3RT-PRES`。

## 呈现入口与参数

| 规则 | 内容 | 依据 |
|---|---|---|
| 呈现标志位 | `Blt = 0x1`、`Flip = 0x2`、`AllowTearing = 0x10`；`PreferRight`、`TemporaryMono`、`AllowFlexibleRefresh`、`NoScanoutTransform` 各占一位 | `[SDK: um/dxgiddi.h:64-81]` |
| 目的资源 | `hDstResource` 非零表示它是这次呈现的目的 | `[SDK: um/dxgiddi.h:89]` |
| 上下文不透明 | `pDXGIContext` 由运行时填，驱动原样交给交帧回调，不解释 | `[SDK: um/dxgiddi.h:91]` |
| 入参没有旋转字段 | `DXGI_DDI_ARG_PRESENT` 不带旋转；带旋转的拷贝只在 `pfnBlt` 的 `Rotate` 字段 | `[SDK: um/dxgiddi.h:84-94、:244-257]` |
| 同步间隔的去向 | 运行时把 `FlipInterval` 传入内核的呈现结构 `D3DKMT_PRESENT`；驱动侧的交帧回调结构没有这个字段，只有 WDDM 2.2.2 起的覆盖字段 | `[SDK: shared/d3dkmthk.h:751-798、um/dxgiddi.h:834-860]` |

`pfnBlt` 的参数：

| 规则 | 内容 | 依据 |
|---|---|---|
| 标志 | `Resolve = 0x1`、`Convert = 0x2`、`Stretch = 0x4`、`Present = 0x8` | `[SDK: um/dxgiddi.h:228-242]` |
| 旋转取值 | 未指定、恒等、90、180、270 五种 | `[SDK: um/dxgiddi.h:175-182]` |

## 交帧回调

| 规则 | 内容 | 依据 |
|---|---|---|
| 入参 | 源分配句柄、目的分配句柄（非零才是目的）、上下文（原样收 `pDXGIContext`）、渲染上下文、广播上下文数 | `[SDK: um/dxgiddi.h:834-860]` |
| 广播只对 flip | 头文件注明广播上下文数只对 flip 操作有效 | `[SDK: um/dxgiddi.h:840-842]` |

## 函数表版本与入口

| 规则 | 内容 | 依据 |
|---|---|---|
| 基表的版本随 D3D DDI 接口 | 10.x 接口 `Version` 过门槛才有 1.1 表（多第 8 项 `pfnResolveSharedResource`），门槛的宏与取值见[哪个接口版本有这组 DDI](README.md#哪个接口版本有这组%20DDI) | `[SDK: um/d3d10umddi.h:7978-7993]` |
| `pfnBlt1` | 1.2 表起才有；1.0 与 1.1 表只有 `pfnBlt` | `[SDK: um/dxgiddi.h:693-695、:666、:678]` |
| `pfnPresent1` | 1.3 表起才有；1.0～1.2 表只有 `pfnPresent` | `[SDK: um/dxgiddi.h:728、:658-667、:670-680、:685-703]` |
| 轮换入口 | `pfnRotateResourceIdentities` 从 1.0 表就有；运行时要求 `pResources[i]` 取 `pResources[i+1]` 的身份，最后一个取第一个的 | `[SDK: um/dxgiddi.h:97-102、:665]` |

本项目 d3d10umd 选哪张基础表、门槛怎样判，见 [D3D11.1 接口](../../d3d-umd/loading/d3d11-1/README.md)。

## 适配器的呈现形态

板上枚举到的适配器是 `WDDM render-only`，没有可翻的显示（开发板实测）。

## 术语

| 术语 | 定义 |
|---|---|
| 交帧回调 | `pfnPresentCb`，驱动把分配交给系统合成的一类回调 |
| flip 模型 | 应用经 `IDXGISwapChain` 的 flip 类交换链呈现，系统直接翻到后备缓冲 |
