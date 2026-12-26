---
id: D12-PRES-DXGI
title: DXGI 函数表
paths:
  - mesa:src/panfrost/d3d12/d3d12_present_area.c
  - mesa:src/panfrost/d3d12/d3d12_dxgi.c
  - mesa:src/panfrost/d3d12/d3d12_dxgi.h
  - mesa:src/panfrost/d3d12/d3d12_present_rules.h
  - mesa:src/panfrost/d3d12/tests/d3d12_dxgi_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_present.h
  - mesa:src/panfrost/d3d12/d3d12_present_backend.h
---
# DXGI 函数表

D3D12 的 DXGI 表各项：Gamma 能力、显示模式、资源优先级、让出与收回、Blt 等。

## 本目录的文件

- [design.md](design.md)：DXGI 三版表的大小与项数、呈现区的装表、十三个已实现入口的取值与做法、八个不经过的入口、句柄的解释、日志行与待开发板确认的项。
- [testing.md](testing.md)：开发板判据（运行时调了哪几项、交来什么取值、回调是否受理）与判据汇总表。

## 职责

- 负责：DXGI 表的装表，以及表里各项的判定与回答。呈现与 Blt 走命令列表表的 `pfnPresent` 与 `pfnBlt`，不在这张表上。
- 负责：多平面能力的装表与回答的取舍：能力查询按内核的答案转、组能力与能力查询共用一次内核查询并由组 0 回答、颜色空间核对报 `Supported=FALSE`；折算、适配器与显示源的取法归[直接翻转与多平面能力](../direct-flip/design.md)（`D12-PRES-DFLIP`）。
- 不负责：可显示资源的判定与计划，归[可显示资源](../displayable/README.md)（`D12-PRES-DISP`）；呈现的出参与同步间隔，归 [flip 呈现](../flip-present/README.md)（`D12-PRES-FLIP`）；直接翻转条件与多平面能力的内核一侧，归[直接翻转与多平面能力](../direct-flip/README.md)（`D12-PRES-DFLIP`）。
- 不负责：让出与收回的实现，归内存与缓冲资源的让出与收回（`D12-MEM-OFFER`）；本模块只把 DXGI 的资源数组换算后转交。
- 不负责：D3D10 与 D3D11 的 DXGI 表，归 D3D 用户态驱动。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_present_area.c` | 呈现区的填表：DXGI 两个版本各判非空后装本模块已实现的项 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxgi.c` | 已实现的入口：伽马能力、自定义呈现时长的核对、驻留集修剪、显示模式、资源优先级、资源驻留、两个让出入口、两个收回入口、三个多平面叠加入口，以及八个不经过的入口 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxgi.h` | 上述入口的声明，以及单测换 gdi32 多平面入口用的结构 |
| mesa 的 `src/panfrost/d3d12/d3d12_present_rules.h` | 伽马能力的取值、呈现时长的回答、修剪标志的换算、显示模式与驻留的判定、让出的标志与参数换算、收回结果的换算、多平面能力的折算与格式表、不支持入口的理由（纯函数，header-only） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxgi_test.c` | 本模块的单测（`D12-PRES-DXGI`） |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_api_present.h` | 内部接口的"呈现"与"Blt 类呈现的拷贝程序"两节（子头，只经伞头 `panvk_d3d12.h` 包含） |
| mesa 的 `src/panfrost/d3d12/d3d12_present_backend.h` | 设备后端表的 present 子表 `struct d3d12_present_backend`：本模块的 `cmd_blit_image` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->
