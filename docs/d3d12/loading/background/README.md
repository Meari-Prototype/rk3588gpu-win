---
id: D12-LOAD-BGP
title: 后台处理
paths:
  - mesa:src/panfrost/d3d12/d3d12_background.h
  - mesa:src/panfrost/d3d12/d3d12_background.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_shader_cache.c
  - mesa:src/panfrost/d3d12/tests/d3d12_background_test.c
---
# 后台处理

本模块回答 `D3D12_FEATURE_D3D12_OPTIONS6` 的 `BackgroundProcessingSupported`，实现设备核心表第 `114` 项 `pfnSetBackgroundProcessingMode`。
它经运行时 `pfnQueueBackgroundProcessingWorkCb` 把着色器缓存存值等可克隆工作卸载到后台线程池；关闭或回退时在调用线程同步执行。

## 职责

- 负责：在能力查询 `1006`（`D3D12DDICAPS_TYPE_D3D12_OPTIONS`）结构体尺寸覆盖 `_0062` 及以上时把 `BackgroundProcessingSupported` 置 `TRUE`（输出在 [能力回答](../caps/README.md) 实现）。
- 负责：实现并登记设备核心接口表第 `114` 项 `pfnSetBackgroundProcessingMode`（`d3d12_bgp_set_mode`），校验并保存 `Mode` 与 `MeasurementsAction`，固定把 `*pbFurtherMeasurementsDesired` 置 `FALSE`。
- 负责：设备建立时保存运行时的 `pfnQueueBackgroundProcessingWorkCb` 与 `hRTDevice`，读取开关 `RK_D3D12_BGP`，提供 `d3d12_bgp_submit` 与两引用工作项包装（`clone` / `run` / `drop`），设备销毁时输出汇总并在存在未完成工作项时记录诊断。
- 负责：接入[着色器缓存回调](../../cache/shader-cache/README.md)（`D12-CACH-SHC`），让 `d3d12_shader_cache_store` 在调用线程完成序列化并经 `d3d12_bgp_submit` 把 `pfnShaderCacheStoreValueCb` 存入操作排队到运行时后台线程，禁用或回退时于调用线程内联执行。
- 不负责：后台线程的创建、优先级调节、队列调度、挂起取消或销毁排空，这些由 D3D12 运行时实现与管理。
- 不负责：运行期性能测量数据的采集，以及按运行时测量或 `COMMIT_RESULTS` 重新编译、重优化着色器或管线状态；本驱动始终向运行时回答 `*pbFurtherMeasurementsDesired = FALSE`。

做法与理由见 [design.md](design.md)。接口、日志行与开关见 [reference.md](reference.md)。外部规范、本机路径与开发板事实见 [platform.md](platform.md)。单测清单、探针 `-bgp` 与开发板判据见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_background.h` | `d3d12_bgp_submit_result`、`d3d12_bgp_ops`、`d3d12_bgp_state` 与四项模块入口声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_background.c` | 初始化与销毁收尾、工作项两引用包装与回调、`d3d12_bgp_submit` 六分支与 `d3d12_bgp_set_mode` |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | 在 `pipelines` 区将设备核心表第 `114` 项 `pfnSetBackgroundProcessingMode` 接到 `d3d12_bgp_set_mode` |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | `1006` 能力查询中报告 `BackgroundProcessingSupported = TRUE`（`_0062` 起） |
| mesa 的 `src/panfrost/d3d12/d3d12_device.c` | 设备建立末尾调用 `d3d12_bgp_init`，设备销毁先调 `d3d12_bgp_finish` 再调 `d3d12_shader_cache_finish` |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_cache.c` | 着色器缓存存入拆为调用线程准备与 `d3d12_bgp_submit` 排队提交及原子计数 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_background_test.c` | 本模块单元测试（表登记、模式参数校验、排队运行与取消、六类内联回退、并发与销毁收尾） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `d3d12-load` 套件 | 表登记、模式参数、排队与取消、内联回退、并发与销毁收尾的用例 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Test -Suites d3d12-load` |

开发板上的检查项见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../../install/package/README.md)（`INS-PKG`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）、[测试与回归](../../testing/README.md)（`D12-TEST`）、[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：设计规则、状态流转与设计选择。
- [platform.md](platform.md)：背景知识、SDK 与 WDK 路径及开发板事实。
- [reference.md](reference.md)：公开结构与函数、参数校验、计数、日志行与开关。
- [testing.md](testing.md)：单测清单、探针 `-bgp` 验证与开发板判据。
