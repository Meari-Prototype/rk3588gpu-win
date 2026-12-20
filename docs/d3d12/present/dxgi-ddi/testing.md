# DXGI 函数表的测试

本文件写 DXGI 函数表在开发板上的判据与判据汇总表。各入口的取值与日志行见 [design.md](design.md#日志)，待开发板确认的项见 [design.md](design.md#待开发板确认)。

## 开发板判据

本模块的入口只由运行时调用，探针不能直接调。切片 `D12-PRES-DXGI:entries`（判据文件 `board-checks.psd1`）在控制台会话里运行一次 `d3d12probe -present`，等级截到 `11_0`，取这个进程的用户态驱动日志（运行器给这一步设 `RK_D3D12_VERBOSE=1`），按 design.md 的日志行核对运行时调了哪几项、交来什么取值。画面是 `-present` 的探针窗口：固定底色，每帧整清同一底色，在固定的一行画一个移动的方块，不闪烁（见[图形探针](../../testing/probe-graphics/README.md)）。

1. 探针运行到末行 `RESULT pass=<n> fail=<n> exit=<n>`，`present_create` 为 `PASS`（建过交换链）。其余子测试的结论只记录：开着详细日志时 `present_interval` 的帧间隔会超出判据，子测试的判定归图形探针。
2. 十三个已实现入口与八个不经过的入口，运行时调用了哪几项，按各自的取值行只记录：伽马能力、呈现时长的核对、驻留集修剪的 `TrimFlags`、显示模式的 `SubResourceIndex` 与 `PrivateDriverFormatAttribute`、资源优先级的 `Priority`、资源驻留、让出（`pfnOfferResources` 还是 `pfnOfferResources1`）、收回、多平面能力的三个入口（含 `reporting 0 planes` 的原因行）与命令列表的 `pfnBlt`。运行时不调用的项日志里没有那一行，不判失败。
3. 调用了的项，回调都受理、取值都在约定之内：没有显示模式、优先级、驻留与让出的回调失败行，没有驻留状态不在三个取值之内的行，没有 `pfnBlt` 的后端失败行。收回一项另判同步回调：既没有 `pfnReclaimAllocationsCb failed for`，也没有回调表缺 `pfnReclaimAllocationsCb` 的行；运行时调用了收回时，回调之前的 `reclaimed synchronously through pfnReclaimAllocationsCb` 与成功行 `reclaimed as their heaps through pfnReclaimAllocationsCb` 都出现，即 WDDM 2.x 的 dxgkrnl 受理同步收回。
4. 运行期间的内核日志没有 E 级行、页错误与超时恢复。

第 3 条判 FAIL 时按 design.md“待开发板确认”对应的一项处理；只出现收回的回调失败行时，按那一项改用分页队列收回。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-PRES-DXGI:entries`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_present_area.c`、`mesa:src/panfrost/d3d12/d3d12_dxgi.c`、`mesa:src/panfrost/d3d12/d3d12_dxgi.h`、`mesa:src/panfrost/d3d12/d3d12_present_rules.h` | — |
| `entries` | 切片 | `D12-PRES-DXGI:entries` | — |

- 本表暂不列 `L2` 行：单测 `d3d12_dxgi_test.c` 在 mesa 的 D3D12 档构建目录里运行。
