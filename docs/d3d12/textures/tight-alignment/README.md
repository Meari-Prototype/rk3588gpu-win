---
id: D12-TEX-TALN
title: 紧密放置对齐
paths:
  - mesa:src/panfrost/d3d12/d3d12_resource_rules.h
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
  - mesa:src/panfrost/d3d12/d3d12_resource.c
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
---
# 紧密放置对齐

紧密放置对齐：放置资源按实际大小对齐。


## 职责

- 负责：判定一份资源描述是否按紧密对齐处理（带 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`、不带跨适配器位、不是两种 64 KiB 平铺布局）。
- 负责：缓冲的分配信息、放置大小与放置偏移的对齐（数据对齐 `max(限制, 256)`、数据大小等于 `Width`、放置大小 `align(Width, 256)`、偏移 256 字节）。
- 负责：纹理的收紧判定（非多重采样按"限制不大于 4096"、多重采样按"不大于 65536"走小资源那一支，结果取与限制的较大者）。
- 负责：已建资源的分配信息按建立时记下的对齐回答。
- 负责：能力 1089 回答 `TIER_1`，1090 与 1092 回答不支持。
- 不负责：缓冲的其余规则（堆的类别、驻留、地址映射）与分配大小的合成，归[内存与缓冲资源](../../memory/buffers/README.md)（`D12-MEM-BUF`）。
- 不负责：纹理的对齐与分配信息的其余分支、布局类别与修饰符，归[纹理布局](../layouts/README.md)（`D12-TEX-LAYT`）。
- 不负责：DDI 0111 的版本表、核心表与三个入口的前缀复制，归[加载与版本](../../loading/versions/README.md)（`D12-LOAD-VER`）。

规则见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。


## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。规则是一组纯函数（header-only，`static inline`）：不分配内存、不写日志、不加锁；接入在两个资源入口与能力表里。x64 档在电脑上单测，开发板上由探针 `-mem` 的四项核对。

| 文件 | 内容 |
|---|---|
| `d3d12_resource_rules.h` | `d3d12_resource_rules_tight`、`d3d12_resource_allocation_info`、`d3d12_resource_placement_size`、`d3d12_resource_placement_alignment`、`d3d12_resource_placement_valid`；缓冲描述的已知标志位 |
| `d3d12_layout_rules.h` | `d3d12_layout_rules_alignment` 的收紧分支 |
| `d3d12_resource.c` | 缓冲的分配信息、建立与打开路径的大小和偏移、已建资源的分配信息 |
| `d3d12_texture.c` | `d3d12_texture_check_allocation_info` 与已建纹理的分配信息 |
| `d3d12_caps.c` | 能力 1089、1090、1092 |
| `tests/d3d12_resource_rules_test.c`、`tests/d3d12_layout_rules_test.c` | 规则的单测（`D12-MEM-BUF`、`D12-TEX-LAYT (rules)`） |
| `tests/d3d12_resource_test.c`、`tests/d3d12_texture_test.c`、`tests/d3d12_heap_test.c`、`tests/d3d12_caps_test.c` | 接入、放置偏移、已建资源与能力的单测 |


## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-TALN` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：是否收紧、缓冲与纹理的规则、能力与设计选择。
- [reference.md](reference.md)：纯函数、常量、能力与日志行。
- [testing.md](testing.md)：单测的输入与用例、开发板上探针四项的判读与验证记录。
- [troubleshooting.md](troubleshooting.md)：开发板上出现过的故障的现象、原因与处理。
