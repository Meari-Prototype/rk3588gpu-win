---
id: DSP-PRES-FLIP
title: flip 类 Present
paths:
  - driver/ddi.c
  - driver/ddi_disp.c
  - driver/dispout_calc.c
  - driver/dispout.h
  - driver/dispout_state.h
---
# flip 类 Present

本模块接受 dwm 交来的 flip 类呈现帧。除带旋转标志的帧外，帧进来时驱动不返回失败、不写 DMA，也不生成 GPU 命令；像素由 dwm 合成后经翻页路径上屏。

## 职责

- 负责：识别 `Flags.Flip`、`Flags.FlipWithNoWait`、`Flags.RedirectedFlip`、`Flags.FlipWithMultiPlaneOverlay` 四个标志，返回成功并保持 DMA 输出字段不变。
- 负责：在显示功能打开时拒绝带 `Flags.Rotate` 的 Present，并计入旋转拒绝。
- 不负责：扫描地址的写入、垂直同步与扫描行，归[翻页](../../scanout/flip/README.md)（`DSP-SCAN-FLIP`）与[垂直同步](../../scanout/vsync/README.md)（`DSP-SCAN-VSYNC`）。
- 不负责：交换链与合成，归 D3D 用户态驱动（`D3D-PRES-FLIP`）。
- 不负责：多平面叠加的帧，归[多平面叠加](../../mpo/README.md)（`DSP-MPO`）。

## 行为

| 条件 | 返回码 | 说明 |
|---|---|---|
| 四个 flip 标志任一置位，且 `Blt`、`ColorFill` 都未置位 | `STATUS_SUCCESS` | 不写 DMA，`pDmaBuffer`、`DmaSize`、`pDmaBufferPrivateData` 保持原值；系统随后提交空包 |
| 带有 `Flags.Rotate`，且 `Dev->Disp->GpuDisplay` 为 1 | `STATUS_NOT_SUPPORTED` | 驱动不做旋转，画面由系统合成旋转；计入 `rotate` |
| `Blt` 或 `ColorFill` 置位 | 转由 [blit 与颜色填充类 Present](../blt-present/README.md) | flip 标志同时置位时也按 blt 或颜色填充处理 |

- 当 dwm 的 flip 帧返回 `STATUS_NOT_SUPPORTED` 时，系统会停用显示源，桌面不再更新。因此这一路只接受，不判断有没有可翻的显示。
- 内核没有可翻的显示：帧经 IDD 与用户态驱动读回取走，这里只让 dxgkrnl 放行。真正把交换链缓冲送达显示控制器的是直接翻转与翻页路径。
- 日志行（前 16 条逐条、之后每 256 条一条）：

```text
I ddi: Present #N (flip) context <ctx> flags 0x<f> interval <n> dma <p> size <n> allocs src <n> dst <n> src <l,t,r,b> -> STATUS_SUCCESS (no DMA written; no display to flip)
```

- 计数：`PresentCalls` 每帧加一，`PresentKinds[FLIP]` 只加在 flip 类。停设备时 `disp present counts` 的 `flip` 一格是它的值。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi.c`、`driver/ddi_disp.c` | `RkgDxgkPresentStub` 的标志分派、旋转拒绝与 flip 日志（`ddi_disp.c`）；`RkgDiagLogCounters` 的 `disp present counts`（`ddi.c`） |
| `driver/dispout_calc.c` | `RkgDispCalcPresentClass` 按标志分类；`RkgDispCalcFlipSpan` 判断整面字节数 |
| `driver/dispout_state.h` | `RKG_DISP_PRESENT_*` 分类常量与 `RKG_DISP` 的 `Present.PresentCalls`、`Present.PresentKinds[]`、`Present.RotateReject`；只经 `driver/dispout.h` 包含 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）、[呈现与 DXGI](../../../d3d12/present/README.md)（`D12-PRES`）、[Miracast 无线投屏](../../miracast/README.md)（`DSP-MIRA`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）
<!-- docs-tree:deps:end -->

## 测试

- 主机单测 H11 覆盖 `RkgDispCalcPresentClass`：`Blt`、`ColorFill`、四种 flip 标志与其它标志各判一次。
- 开发板：dwm 正常工作后，`disp present counts` 的 `flip` 随帧增长，`rejected` 不因 flip 帧增长。
- 开发板：flip 帧之后的空提交 `dma … size` 为 0，行尾是 `no-op, retired in order`；没有 `blt/fill record executed`。
- 开发板：Linkr 能出登录画面与桌面，说明 flip 帧被接受、源没有被停用。

## 排障

现象一列按日志原文写。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 用户态日志反复出现 `CreateResource present/primary`、`SetDisplayMode ok`、`DestroyResource`，没有 `_Present` | dwm 没有走到呈现，交换链建立或取回输出的某一步失败后重试同一轮；源的活动状态为假时 `SetDisplayMode` 也返回成功，不写扫描地址 | 数用户态日志里 `_Present` 的行数；`gpudiag disp` 的 `flip` 只有开机那两次 | 先按 [blit 类 Present 的排障](../blt-present/troubleshooting.md) 处理被拒的内核态位块呈现 |
| `Present #n: … path=flip_present_cb src=0x…/0x…` 之后没有 `PresentCb` 行，进程无响应 | 用户态 `_Present` 在回调前失败或设备丢失 | 看同一文件的 `PresentCb FAILED #n: hr=…` 或设备丢失检查点 | 收集内核日志，按[主表面的排障](../primary/troubleshooting.md)处理 |
| `PresentCb FAILED #n: hr=…` | `pfnPresentCb` 被系统拒绝 | 看 hr：`0xC000000D` 一类是参数问题，`0x887A0005` 是设备移除；看内核日志有没有对应的 `ddi: Present` 行 | 按 hr 处理；先确认内核侧有没有拒绝同一帧 |
| `Present #n: … path=gdi_readback src=0x…/0x…` 后跟 `PresentMiss #n: no window, not a shared surface -> DXGI_DDI_ERR_UNSUPPORTED` | Blt 帧没有目的资源，源也不是 flip 模型或合成交换链缓冲（`MiscFlags` 缺 `MISC_SHARED` 或 `MISC_DISPLAYABLE_SURFACE`），也没有窗口可读回 | 看同一行末尾的 `MiscFlags`、`BindFlags` 取值 | 确认资源的 `MiscFlags`；合成交换链应有 `0x20002`（`MISC_SHARED` 与 `MISC_DISPLAYABLE_SURFACE`） |

- `src` 后的两个十六进制数是源资源的 `MiscFlags` 与 `BindFlags`。
