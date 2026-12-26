---
id: D12-PRES-DFLIP
title: 直接翻转与多平面能力
paths:
  - mesa:src/panfrost/d3d12/d3d12_dxgi.c
  - mesa:src/panfrost/d3d12/d3d12_dxgi.h
  - mesa:src/panfrost/d3d12/d3d12_present_panvk.c
  - mesa:src/panfrost/win32_umd_common/pan_wddm_display.h
  - mesa:src/panfrost/d3d12/d3d12_present_rules.h
  - mesa:src/panfrost/d3d12/d3d12_format_support.c
  - mesa:src/panfrost/d3d12/d3d12_displayable.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxgi_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_present_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dflip_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_format_support_test.c
  - mesa:src/panfrost/d3d12/d3d12_present_backend.h
---
# 直接翻转与多平面能力

按显示输出的规则回答直接翻转条件与多平面能力。

## 本目录的文件

- [design.md](design.md)：多平面能力查询哪个内核入口、适配器与显示源怎么取、平面数怎么折、取不到内核回答时怎么报，直接翻转候选的三项条件与结论的写法，以及设计选择。
- [reference.md](reference.md)：三个叠加入口的原型与参数、纯函数的入参与出参、候选条件的字段表、日志行与单测。
- [platform.md](platform.md)：dwm 的直接翻转询问、D3D 用户态驱动的判定与内核的段选择及翻页核对三处的规则，以及每处的条件与本模块的对应。
- [testing.md](testing.md)：主机单测覆盖的取值、上板要取的日志与判定。

## 职责

- 负责：`pfnGetMultiplaneOverlayCaps` 查询内核的每源叠加能力，把 `MaxPlanes` 折成 `min(MaxPlanes, MaxRGBPlanes)`（上限 8），能力组报 1 组。
- 负责：`pfnGetMultiplaneOverlayGroupCaps` 与能力查询共用一次内核查询，组 0 回平面数、两个倍率与按 SDK 头换算的能力位；本驱动只报一组 RGB 能力。要查询的显示适配器由 kmod 的 `pan_wddm_kmod_find_display_adapter` 给出。
- 负责：`pfnCheckMultiplaneOverlayColorSpaceSupport` 回 `Supported=FALSE` 并写一行原因；内核的叠加路径没有颜色空间查询，本驱动也没有颜色空间转换。
- 负责：格式能力位 `MULTIPLANE_OVERLAY` 的格式表（`B8G8R8A8`、`B8G8R8X8`、`R8G8B8A8` 三族的九个成员）。入口在[格式能力](../../textures/formats/README.md)（`D12-TEX-FMT`），判法是本模块的纯函数。
- 负责：直接翻转候选的判定。纯函数 `d3d12_displayable_direct_flip_class` 按可显示计划回答这份缓冲能不能作直接翻转的候选：dwm 的询问（与 D3D 用户态驱动共用的 `pan_wddm_dflip_check`，能扫描的格式按内核的段选择）对它回 `TRUE`、分配私有标志 0x21、表面描述过内核的 `RkgSurfValidate`。结论与不合格的第一项写进[可显示资源](../displayable/README.md)的 `displayable resource:` 行。
- 不负责：可显示资源的判定与计划，归[可显示资源](../displayable/README.md)（`D12-PRES-DISP`）；DXGI 表的装表，归[DXGI 函数表](../dxgi-ddi/README.md)（`D12-PRES-DXGI`）。
- 不负责：dwm 的直接翻转询问。询问由 D3D 用户态驱动按打开资源时还原的私有数据回答，见[D3D 用户态驱动的直接翻转](../../../d3d-umd/loading/d3d11-1/README.md)。
- 不负责：叠加窗口的布局、翻页与完成上报，归[多平面叠加](../../../display/mpo/README.md)（`DSP-MPO`）；每源报几个平面与逐平面核对的内核一侧，归[能力与核对](../../../display/mpo/caps-check/README.md)（`DSP-MPO-CHECK`）。直接翻转的段选择与翻页核对归[直接翻转](../../../display/present/independent-flip/README.md)（`DSP-PRES-IFLIP`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_dxgi.c` | 三个叠加入口：按名字取 gdi32 的三个内核入口、经后端表取显示适配器、能力与组能力共用的内核查询、折算与日志 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxgi.h` | 三个入口的声明与单测换 gdi32 入口用的结构 |
| mesa 的 `src/panfrost/d3d12/d3d12_present_panvk.c` | 后端表"呈现"一节的 `display_adapter`：转给 kmod 的 `pan_wddm_kmod_find_display_adapter` |
| mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h` | 与 D3D 用户态驱动共用的显示规则：能扫描的格式、直接翻转询问、多平面能力与组能力的折算、`MULTIPLANE_OVERLAY` 的格式表 |
| mesa 的 `src/panfrost/d3d12/d3d12_present_rules.h` | 源号范围与直接翻转候选的判定，能力折算与格式表经共用头（纯函数，header-only） |
| mesa 的 `src/panfrost/d3d12/d3d12_format_support.c` | 格式能力位 `MULTIPLANE_OVERLAY` 的装位 |
| mesa 的 `src/panfrost/d3d12/d3d12_displayable.c` | `displayable resource:` 行末尾写候选的结论与不合格的原因 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxgi_test.c` | 三个叠加入口的单测（`D12-PRES-DXGI`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_present_rules_test.c` | 平面数的折算、组能力的位换算、源号范围与格式表的纯函数单测（`D12-PRES-FLIP (rules)`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dflip_rules_test.c` | 直接翻转候选的纯函数单测（`D12-PRES-DFLIP`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_format_support_test.c` | 格式能力位 `MULTIPLANE_OVERLAY` 的单测（`D12-TEX-FMT (support)`） |
| mesa 的 `src/panfrost/d3d12/d3d12_present_backend.h` | 设备后端表的 present 子表 `struct d3d12_present_backend`：本模块的 `display_adapter` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[纹理与格式](../../textures/README.md)（`D12-TEX`）、[内核侧呈现](../../../display/present/README.md)（`DSP-PRES`）
被依赖：无
<!-- docs-tree:deps:end -->
