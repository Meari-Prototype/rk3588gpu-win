---
id: DSP-PRES-PRIM
title: 主表面
paths:
  - driver/alloc.c
  - driver/dispout_calc.c
  - driver/dispout_calc.h
  - driver/dispout_calc_decls.h
  - driver/dispout_scan_k.h
  - driver/rk3588gpu_wddm.h
---
# 主表面

本模块在创建分配时识别主表面，把它放进光圈段（第 1 段），并决定上报 CPU 可见等七项。主表面是 dwm 合成与 CDD 显示共用的扫描目标，显示控制器按光圈 IOVA 扫描它。

## 职责

- 负责：把带 `RKG_ALLOC_PRIV_F_SCANOUT`（0x0008）的分配与标准分配 `SHAREDPRIMARYSURFACE` 识别为主表面。
- 负责：显示功能打开且 `vop_mmu` 就绪时，主表面放光圈段（段 1），读集合与写集合都是 `0x1`。
- 负责：按 WDDM 版本决定主表面报不报 CPU 可见。
- 负责：输出 `alloc … scanout primary: …` 行，写明段号、是否被物理访问与大小。
- 不负责：光圈段的页表映射与扫描，归[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/README.md)（`KMD-MEM-SCAN`）。
- 不负责：共享可显示资源的段选择与直接翻转能力，归[直接翻转](../independent-flip/README.md)（`DSP-PRES-IFLIP`）。
- 不负责：把主表面地址写进显示控制器，归[翻页](../../scanout/flip/README.md)（`DSP-SCAN-FLIP`）。

## 规则

| 条件 | 结果 |
|---|---|
| `Priv.Base.Flags` 带 `F_SCANOUT`，或标准分配类型是 `D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE` | 这条分配是主表面 |
| 显示功能打开（`GpuDisplay = 1`）且 `vop_mmu` 就绪 | 首选光圈段 1，读集合与写集合都是 `0x1`，主表面取 HIGH 优先级 |
| 显示功能关闭，或 `vop_mmu` 未就绪 | 首选段 1（隐式系统内存路径），读集合与写集合都是 `0x1`，与没有主表面处理时相同；未就绪时上屏分配不获得光圈映射 |
| `vop_mmu` 就绪后 | 光圈段是系统内存，分配天然对 CPU 可见，报 `FlagsWddm2.CpuVisible = 1`；`F_NO_CPU_VISIBLE` 不再改变段与可见性 |
| 分配带 `Flags.Resource`，或是主表面 | `FlagsWddm2.PermanentSysMem` 为 0；共享分配不得置这一位 |

- 主表面的优先级高于可显示候选：同一条分配两个标志都带时仍按主表面走光圈段。
- 识别与段选择在 `RkgDxgkCreateAllocation` 里完成。段选择由纯函数 `RkgDispCalcAllocSegPlan` 判定，主机单测与内核用同一份代码。
- 日志行（每块主表面一条）：

```text
I alloc <p> (#<n>): scanout primary: segment <n> only, <cpu visible|not cpu visible>, not accessed physically, size <n>
```

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/alloc.c` | `RkgDxgkCreateAllocation` 识别主表面、调用段选择纯函数、填 `PreferredSeg`、`SegSet`、`AllocationPriority`、`FlagsWddm2`，并输出 `scanout primary` 行 |
| `driver/dispout_calc.c` | `RkgDispCalcAllocSegPlan` 按主表面、可显示、显示开关与 `vop_mmu` 就绪决定首选段与读/写集合 |
| `driver/dispout_calc.h`、`driver/dispout_calc_decls.h` | `RKG_DISP_SEG_IN`、`RKG_DISP_SEG_PLAN` 与段集合常量（`RKG_DISP_SEG_APERTURE`、`RKG_DISP_SEG_APERTURE_SET`）在 `dispout_calc.h`；`RkgDispCalcAllocSegPlan` 的原型在生成的 `dispout_calc_decls.h` |
| `driver/dispout_scan_k.h` | 内核侧对两个结构的大小（各 44 字节）与段集合常量的编译期核对 |
| `driver/rk3588gpu_wddm.h` | `RKG_ALLOC_PRIV_F_SCANOUT` 的位定义 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）、[呈现与 DXGI](../../../d3d12/present/README.md)（`D12-PRES`）、[Miracast 无线投屏](../../miracast/README.md)（`DSP-MIRA`）、[多平面叠加](../../mpo/README.md)（`DSP-MPO`）
<!-- docs-tree:deps:end -->

## 测试

- 主机单测 H22 覆盖 `RkgDispCalcAllocSegPlan` 的边界值与开发板原值，包括主表面放光圈段、显示关闭或未就绪时返回段 1。
- 开发板：主表面创建后内核日志有一条 `alloc … scanout primary: segment 1 only, cpu visible, accessed physically`，同一分配的 `surf alloc` 行显示段集合 `0x1`。
- 开发板：dwm 的主表面建好后，`SetDisplayMode` 返回成功，`gpudiag disp` 的 `flip` 计数随翻页增长；桌面能出画面。
- 桌面全黑但主表面已建好时，按 [troubleshooting.md](troubleshooting.md) 查源的活动状态。

## 本目录的文件

- [troubleshooting.md](troubleshooting.md)：主表面已建好但桌面全黑、源被停用与指针位置的排查。
