# 蓝屏画面的参考

本文件写 `DxgkDdiSystemDisplayEnable` 与 `DxgkDdiSystemDisplayWrite` 的入参、出参、返回码与锁存字段。

## 接口

两个 DDI 在 `GpuDisplay` 为 1 时挂到 `DRIVER_INITIALIZATION_DATA`（`driver/ddi.c`）。外壳在 `dispout_core.c`，只计 DDI 次数后转调本体。

### `DxgkDdiSystemDisplayEnable`

| 参数 | 方向 | 含义 |
|---|---|---|
| `MiniportDeviceContext` | 入 | `PGPU_DEVICE` |
| `TargetId` | 入 | 0 = 第一个口（端口 0），1 = 第二个口（端口 1），2 = 目标 2（DP）；`D3DDDI_ID_UNINITIALIZED` 按 0 处理，其它值返回 `STATUS_NOT_SUPPORTED` |
| `Flags` | 入 | 系统保留位，本模块不用 |
| `Width` | 出 | 锁存的主目的源宽度（像素） |
| `Height` | 出 | 锁存的主目的源高度（像素） |
| `ColorFormat` | 出 | 恒为 `A8R8G8B8`（蓝屏缓冲的格式） |

目标 1 的进入条件是 PortMask 含端口 1 且 Tgt[1].Connected 为 1（与改动前相同）；目标 2（DP）的进入条件是它已点亮（DpAppliedValid）。当其余的一路时该目标要在出画面：目标 1 还要求第二个口已点亮、目标 2 要已点亮。源取为该目标提供画面的那一个（`Tgt[].Feed`），`Feed` 未填写时退回同号源。清单由纯函数 `RkgDispCalcBsPick` 给出：主目的地在最前，其余仍在出画面的目标按目标号升序，最多三路。返回码见 [design.md](design.md#返回码)。失败时三个出参是 0 与 `D3DDDIFMT_UNKNOWN`。

目的地是 PASSIVE 路备好的蓝屏缓冲（IOVA `0x0100_0000`）：缓冲不存在、主目标的模式为 0 或整面装不下时返回 `STATUS_UNSUCCESSFUL`，否则清单里每口按自己的模式与锁存值的较小者写一张线性整表，出参的宽高是主目标的模式宽高、格式是 `A8R8G8B8`（见 [design.md](design.md#顺序)）。

### `DxgkDdiSystemDisplayWrite`

| 参数 | 含义 |
|---|---|
| `MiniportDeviceContext` | `PGPU_DEVICE` |
| `Source` | 源图起点，非分页内存。文档允许 `R8G8B8` 或 `A8R8G8B8`，本驱动按 32 位处理 |
| `SourceWidth`、`SourceHeight` | 源图宽高（像素） |
| `SourceStride` | 源图行距（字节） |
| `PositionX`、`PositionY` | 源图左上角在屏幕上的位置（像素） |

本 DDI 没有返回值。Enable 没有成功时本次调用不做任何事。所有口扫同一块蓝屏缓冲，源图按锁存的几何裁一次、写一遍。

> 注意：`DxgkDdiSystemDisplayWrite` 页允许源图为 `R8G8B8`（24bpp）或 `A8R8G8B8` [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_write]，
> `DxgkDdiSystemDisplayEnable` 页却写源图恒为 `X8R8G8B8` [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_enable]，两页矛盾。
> 本驱动的取舍：Enable 返回蓝屏缓冲的格式 `A8R8G8B8`；Write 把源图与目的都按 32 位像素处理，24bpp 源不复制。

## 锁存字段

| 字段 | 内容 | 写方 | 读方 |
|---|---|---|---|
| `BsActive` | 1 = 主目的地已锁存 | Enable 用 `InterlockedExchange` | Write 用 `InterlockedCompareExchange` |
| `BsSource` | 锁存的源号（0、1 或 2；复制模式下可能其它目标共用一个源） | Enable | 排障用，Write 不用 |
| `BsVa` | 蓝屏缓冲的系统映射 | Enable | Write 用 `ReadPointerAcquire` |
| `BsWidth`、`BsHeight` | 主目标模式的宽高（像素） | Enable | Write 用于裁剪 |
| `BsPitch` | 主目标模式宽 × 4（字节） | Enable | Write 用于逐行定位 |
| `BsFormat` | 恒为 `A8R8G8B8` | Enable | 返回给系统，也是排障字段 |
| `BsOtherActive[]` | Enable 一律清 0：所有口扫同一块缓冲，没有第二目的地 | Enable 用 `InterlockedExchange` | Write 用 `InterlockedCompareExchange`，为 0 时跳过 |
| `BsOtherVa[]` | Enable 一律置空 | Enable | Write 不用（`BsOtherActive` 为 0） |
| `BsOtherWidth[]`、`BsOtherHeight[]`、`BsOtherPitch[]` | Enable 不写 | — | Write 不用 |

Enable 先清 `BsActive` 与每一路 `BsOtherActive`，再写其余字段，加屏障之后最后置 `BsActive`（`RkgDispPostSystemDisplayEnable`、`RkgDispPostBsEnableIova`，`driver/dispout_post.c`）。

## 蓝屏时写的寄存器

Enable 在锁存之前写两类寄存器，都不等待、不拿锁、不分配、不写日志：

| 写点 | 内容 | 函数 |
|---|---|---|
| 叠加窗口 | 两个口上还开着的叠加窗口的 `WIN_EN` 清 0，再写本口 `CFG_DONE` | `RkgDispMpoBsClose`（`driver/dispout_mpo.c`） |
| 切到蓝屏缓冲 | 清单里每个目标写一张线性整表：MST = `0x01000000`、窗口宽高取该口模式与锁存值的较小者、行距锁存宽 × 4、格式 `A8R8G8B8`；两个 HDMI 口走本口桌面窗口的整表，目标 2 走 CLUSTER0 整表，再写本目标的 `CFG_DONE`（目标 2 写 VP0 的 `0x00018001`）。不读 MST、不改 `DeskState` | `RkgDispPostBsEnableIova`、`RkgDispPostBsPinIova`、`RkgDispPostBsPinDp`（`driver/dispout_post.c`）、`RkgDispVop2BsDeskTable`（`driver/dispout_vop2.c`） |

以上写都不读回、不轮询提交位自清，也不改 `DeskState`。

## 注册表开关

无。本模块没有自己的开关，跟随 `GpuDisplay`。

## 日志

两个 DDI 不写日志。它们在任意 IRQL 运行，日志被丢弃（`driver/log.c`）。排障时从 DDI 计数与蓝屏截图倒推；目的地是蓝屏缓冲的 IOVA，不是 `disp.flip:` 日志里的 `ScanPa`。

蓝屏缓冲的备与放在 PASSIVE 的提交与交回路径上，写 `disp.post:` 行（取到、释放、备不了的原因），见 [README.md 的“日志”](README.md#日志)。

## 计数器

两个 DDI 的调用次数进 0xE01 的 DDI 计数表，槽名 `SystemDisplayEnable`、`SystemDisplayWrite`（`driver/ddi.c`）。
