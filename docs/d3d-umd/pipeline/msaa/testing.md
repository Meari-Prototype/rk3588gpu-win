# 多重采样的测试

## 单元测试

没有。前端没有把多重采样的判断抽成纯函数，资源创建与光栅化态变体都要真的建设备才能执行到 [推断]。

## 开发板测试

工具是包内的 `d3d11probe`（`mesa/tests/d3d11probe/d3d11probe.c`），用 `-fl101` 套。四个项都只在 10.1 设备上运行；软件屏没有 4x 多重采样时记 SKIP。

| 探针项 | 覆盖什么 |
|---|---|
| `fl101_msaa_caps` | 8 个常用格式在 4x、8x 下的档数，以及 `MULTISAMPLE_RENDERTARGET`、`MULTISAMPLE_LOAD`、`MULTISAMPLE_RESOLVE` 三个能力位 |
| `fl101_ms_depth` | 4x 多重采样深度纹理：清 0.75、左半画 0.25，再当 `Texture2DMS` 逐采样读回 |
| `fl101_sampleinfo` | 4x 纹理的 `GetDimensions` 采样数与 `GetSamplePosition` 的位置，应为 D3D 标准样式 |
| `fl101_raster_ms` | 4x 渲染目标上取光栅化器的采样数与采样位置，再解析到单采样目标逐像素比对 |

1. 运行功能等级套。

   ```
   d3d11probe -fl101 -t 60000
   ```

   结果：`FL101-MSAA R8G8B8A8_UNORM     q4=1 q8=1 ms_rt=1 ms_load=1 ms_resolve=1`、`TEST fl101_msaa_caps PASS`、`FL101 sampleinfo: count 4, positions = D3D standard 4x`、`FL101 raster_ms: rasterizer count 4 + standard positions, resolved`、`RESULT pass=12 fail=0 exit=0 fl=10_1`。

- 深度格式的 `ms_load` 与 `ms_resolve` 为 0 是设计如此：深度格式只报告多重采样渲染目标，不报告当纹理读与解析的能力。
- `fl101_sampleinfo` 失败时的样子：`FL101 fl101_sampleinfo: px(0,0) got … want …`，坐标是采样号、`want` 是 D3D 标准样式在该点的值。
- 软件档（`-swdll`）没有 4x 多重采样，四个项记 SKIP。

2. 加 `-ms16` 再运行一次，另判 16x 的两项。

   ```
   d3d11probe -fl101 -ms16 -t 60000
   ```

   结果：`TEST fl101_sampleinfo16 PASS`（`FL101 sampleinfo: count 16, positions = D3D standard 16x`）、`TEST fl101_raster_ms16 PASS`（`FL101 raster_ms: rasterizer count 16 + standard positions, resolved`），末行 `RESULT pass=14 fail=0 exit=0`。两项先各打印一行 `16x MSAA levels (R8G8B8A8_UNORM) = <n>`，`n` 为 0 时判 FAIL。期望的 16 个位置取 D3D 标准 16x 样式，与 panfrost 的 D3D 16x 栅格同表；电脑上 `-fl101 -ms16 -warp` 是 `RESULT pass=14 fail=0`。不加 `-ms16` 时项数与第 1 步相同。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D3D-PIPE-MSAA[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。`fl101-ms16` 一片运行上面第 2 步，4x 的 12 项与 16x 的 2 项都要 PASS。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/d3d10umd/Resource.cpp`、`mesa:src/gallium/frontends/d3d10umd/Rasterizer.cpp`、`mesa:src/gallium/frontends/d3d10umd/OutputMerger.cpp`、`mesa:src/gallium/frontends/d3d10umd/Device.cpp` | — |
| `fl101-ms16` | 切片 | `D3D-PIPE-MSAA:fl101-ms16` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.2204 | `fl101_msaa_caps`、`fl101_ms_depth` 通过；`fl101_indep_blend` 失败；`fl101_sampleinfo` 断言 `Invalid sysval` 退出，套件 exit 10；`fl101_raster_ms` 未执行 |
| 2026-10-22 | 0.0.1022.1122 | 多重采样四项全过，`-fl101` 套 12/12 |
