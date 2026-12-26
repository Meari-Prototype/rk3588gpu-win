# 纹理拷贝的测试

本文件写纹理拷贝在开发板上的判据与判据汇总表。三种组合的判定与录制见 [design.md](design.md)，日志行见 [reference.md](reference.md#日志行)。

## 开发板判据

切片 `D12-DRAW-TCOPY:copy`（判据文件 `board-checks.psd1`）在每个探针架构上各运行一次 `d3d12probe -draw` 与 `d3d12probe -pred`，离屏，不需要有人在场。运行器给这两步设 `RK_D3D12_VERBOSE=1`，取回进程自己的用户态驱动日志。`CopyTextureRegion` 的三种组合各由一个子测试走到：

| 组合 | 子测试 | 数据的判定 | 驱动日志里的录制行 |
|---|---|---|---|
| 纹理到缓冲 | `-draw` 的 `draw_tcopy`（三例：方框拷进更宽的足迹、BC1 整拷到带起点的足迹、三维整拷到深一片的足迹） | 逐元素比对足迹里目的坐标处的数据 | `copied <n> region(s) image to buffer` |
| 缓冲到纹理 | `-draw` 的 `draw_tcopy_bc`（BC1、BC7 各 64×64 与 62×62 的上传） | 上传之后再读回，逐块比对 | `copied <n> region(s) buffer to image` |
| 纹理到纹理 | `-pred` 的 `pred_copy`（两端都按子资源下标的整子资源拷贝） | 谓词为执行时目的与源相同，为跳过时目的保持清除色 | `copied texture <p> subresource 0 to texture <p> subresource 0` |

判据：

1. `-draw` 末行 `RESULT pass=<n> fail=0 exit=0`；`draw_tcopy`、`draw_tcopy_bc`、`draw_rcopy` 每个本驱动的适配器各一行 `PASS`，三项的读数行都是 `removed=0x00000000`。
2. `-draw` 的驱动日志有缓冲到纹理与纹理到缓冲两种录制行；两个方向的足迹与计划行（`destination footprint` 与 `source footprint`，每类第一次）只记录，供核对按行拆段与片距。
3. `-pred` 末行 `fail=0`，`pred_copy` 每个适配器一行 `PASS`；驱动日志有纹理到纹理的录制行，两端偏移都是 0，范围是整子资源。
4. 两份驱动日志都没有 `the copy is skipped` 与 `the copy is not recorded`；两步的内核日志都没有 E 级行、页错误与超时恢复。

两组里其余子测试的失败只记录，不计入本模块的判定。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-DRAW-TCOPY:copy`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_tcopy_rules.h`、`mesa:src/panfrost/d3d12/d3d12_cmd_tcopy.c`、`mesa:src/panfrost/d3d12/d3d12_cmd_tcopy.h` | — |
| `copy` | 切片 | `D12-DRAW-TCOPY:copy` | — |

- `code` 取前端的判定与录制三处。后端表与转接（`d3d12_cmd_backend.h`、`d3d12_device.h`、`d3d12_draw_panvk.c`、`panvk_d3d12_draw.c`）是各绘制模块共用的文件，写进这一行会让别的模块的改动把本模块的读数判旧，不写进来。
- 本表暂不列 `L2` 行：单测 `d3d12_tcopy_rules_test.c` 与 `d3d12_cmd_tcopy_test.c` 在 mesa 的 D3D12 档构建目录里运行。
