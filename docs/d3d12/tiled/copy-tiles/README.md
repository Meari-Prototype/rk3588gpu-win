---
id: D12-TILE-COPY
title: 块拷贝
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_tile_copy.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/d3d12_tile_rules.h
---
# 块拷贝

命令列表的 `CopyTiles`：在保留资源的标准块与线性缓冲之间，按规范的线性布局逐块拷贝，两个方向都支持。


## 本目录的文件

- [design.md](design.md)：判定次序、方向、线性布局、每块的拷贝、屏障与谓词、失败、已知限度。
- [reference.md](reference.md)：入口与函数、计划的结构、标志、日志行。
- [platform.md](platform.md)：规范的线性布局、打包块的限制、`NO_HAZARD`、谓词、开发板上的入参。
- [testing.md](testing.md)：单测的分组与末行、探针 `-tile` 的块拷贝子测试、开发板验证记录。


## 职责

- 负责：命令列表表下标 12 `pfnCopyTiles`：入参行、录制态核对、两端资源核对、计划、屏障、谓词区间内的后端拷贝、失败的报告。
- 不负责：块号空间与每块像素盒的计算规则（规则头 `d3d12_tile_rules.h`，由[保留资源与平铺布局](../reserved/README.md)（`D12-TILE-RSVD`）维护）。
- 不负责：块的映射，归[块映射](../tile-mappings/README.md)（`D12-TILE-MAP`）。
- 不负责：后端的缓冲与图像拷贝本身，归[后端内部接口](../../backend/internal-api/README.md)（`D12-PVK-API`）。
- 边界：打包块与普通资源之间的拷贝由应用经普通拷贝入口完成（`CopyTextureRegion` 等），不经本入口。


## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_cmd_tile_copy.c`、`.h` | 入口、计划 `d3d12_cmd_tile_copy_prepare`、纹理与缓冲两侧的拷贝、屏障 |
| `d3d12_cmd_area.c` | 装表 |
| `d3d12_tile_rules.h` | `d3d12_tile_copy_plan`、`d3d12_tile_copy_flags_valid`（纯函数） |
| `tests/d3d12_cmd_tile_copy_test.c` | 本模块的单测（`D12-TILE-COPY (copy tiles)`） |


## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TILE-COPY` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：无
<!-- docs-tree:deps:end -->
