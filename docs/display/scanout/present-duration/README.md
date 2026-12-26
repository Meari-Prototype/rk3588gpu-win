---
id: DSP-SCAN-PDUR
title: 呈现时长与 48 Hz 刷新
paths:
  - driver/dispout_vrr.h
  - driver/dispout_vrr_calc.c
  - driver/dispout_vrr.c
  - driver/dispout_flip.c
  - driver/escape.c
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_uapi.h
  - tools/kmtprobe_abi.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
---
# 呈现时长与 48 Hz 刷新

本模块按一帧的时长回答两个最接近的可达时长，并在翻页带时长时把帧长固定成其中一项，使 24 帧每秒的片源在 60 Hz 的显示器上按 48 Hz 一类刷新率输出。

## 职责

- 内核按本口的名义时序与链路范围计算可达帧长集合，回答不大于与不小于请求值的两个时长。
- 三版设扫描地址的 `Duration` 非 0 且本源每个目标都支持可变刷新率时，把帧长固定成与请求最接近的一项，下一次帧开始写入。
- 新增渲染类 Escape `0xC42`，用户态驱动按源号与请求的时长取得同一对答案与原因码。
- 三个用户态驱动（D3D11 的 DXGI 1.3 表、D3D12、D3D9）的 `pfnCheckPresentDurationSupport` 只转发请求，取不到回答时回 0/0。

## 边界

- 链路能力的判定与帧长的写入归[可变刷新率](../vrr/README.md)；本模块只用它记下的名义时序、最长帧与唯一的写点。
- 名义时序的写入归[视频端口与图层](../../hdmi/vp-layers/README.md)与[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)。
- 系统何时发 `Duration`、翻页项怎样完成归[翻页](../flip/README.md)与 [flip 类 Present](../../present/flip-present/README.md)。
- 窗口呈现与 48 Hz 的帧节奏归[D3D 用户态驱动](../../../d3d-umd/loading/d3d11-1/README.md)、[D3D12 的 DXGI DDI](../../../d3d12/present/dxgi-ddi/README.md)与[D3D9 的呈现](../../../d3d9/present/mpo/README.md)。
- 别处的 `CheckPresentDurationSupport` 入口（D3D11 的 DXGI 1.3 表之外）不在本模块。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 可达时长 | `DSP-SCAN-PDUR-CALC` | 可达帧长集合、两个最接近值、最近一项、`k` 的上限、`DURATION_MAX` 与 `D` 为 0 | `driver/dispout_vrr.h` 的 `RkgVrrCalcDuration`、`RkgVrrCalcPdurSource`、`RkgVrrCalcPdurReasonName`、`RKG_PDUR_*`；`driver/dispout_vrr_calc.c` |
| 翻页带时长与查询码 | `DSP-SCAN-PDUR-KMD` | 本源判定、固定模式的进入与退出、Escape `0xC42` 的载荷与分发、结果行 | `driver/dispout_flip.c` 的三版入口；`driver/dispout_vrr.c` 的 `RkgDispVrrQueryDuration`、`RkgDispVrrFlipSync`；`driver/escape.c` 的 `RkgEscPresentDurationQuery`；`driver/rk3588gpu_wddm.h` 的码表；`driver/rk3588gpu_uapi.h` 的载荷 |
| 三个用户态驱动的回答 | `DSP-SCAN-PDUR-UMD` | 三个入口的转发与失败处置、原因串、日志限频 | `mesa/src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `pan_wddm_present_duration_query`；`mesa/src/gallium/frontends/d3d10umd/DxgiFns.cpp` 的 `_CheckPresentDurationSupport`；`mesa/src/gallium/frontends/d3d10umd/common/UmdPolicy.h` 的 `PresentDurationAnswerFor`；`mesa/src/panfrost/d3d12/d3d12_dxgi.c`；`mesa/src/gallium/frontends/d3d10umd/d3d9/D3D9Mpo.cpp` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/dispout_vrr.h` | `RKG_PDUR_MAX_K`、原因码、源判定与可达时长的纯函数原型 |
| `driver/dispout_vrr_calc.c` | 可达集合的计算、两个最接近值、源的判定与原因名 |
| `driver/dispout_vrr.c` | 翻页路径按 `Duration` 进入固定模式；帧开始按固定帧长写入；查询接口 |
| `driver/dispout_flip.c` | 三版入口把 `Duration` 交给引擎 |
| `driver/escape.c` | `0xC42` 的校验、查询、原因行 |
| `driver/rk3588gpu_wddm.h` | `RKGPU_ESC_TABLE` 里 `PRESENT_DURATION_QUERY` 一行（`0xC42`、载荷 24 字节） |
| `driver/rk3588gpu_uapi.h` | `RKG_PRESENT_DURATION_QUERY` 与大小、偏移的编译期断言 |
| `tools/kmtprobe_abi.h` | 工具侧的同源镜像 |
| `mesa/src/panfrost/lib/kmod/` | `pan_wddm_present_duration_query` 与它的头 |
| `mesa/src/gallium/frontends/d3d10umd/` | D3D11 的 `_CheckPresentDurationSupport`（上游原有的 `DxgiFns.cpp`）、D3D9 的入口（`d3d9/D3D9Mpo.cpp`）与两者共用的判定 `common/UmdPolicy.h` |
| `mesa/src/panfrost/d3d12/` | D3D12 的 `pfnCheckPresentDurationSupport` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 本目录的文件

- [design.md](design.md)：三个微模块的触发条件、流程、并发与设计选择。
- [platform.md](platform.md)：系统的呈现时长规则、VOP2 的帧长与刷新率、两台 HDMI 显示器的判读。
- [reference.md](reference.md)：开关、`0xC42` 的载荷与原因码、日志行原文、计数与常量。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
