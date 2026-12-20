# 图形 PSO 组装的排障

本文件列出图形 PSO 组装的已知故障：现象、原因与处理。行为见 [design.md](design.md)，日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| 没有像素着色器的管线状态绘制时，驱动日志写 `render target slot 0 has format 28 but pipeline state ... declares format 0, the contents are undefined`。开发板实测：管线状态在 DDI 上 `RTVFormats[0]=28`，绑定的渲染目标格式也是 28。 | 没有像素着色器时摘要把渲染目标格式改记为 `UNKNOWN`（0），绘制时的格式比对用的是这份改记的格式，不是应用声明的格式。 | 摘要另存应用声明的格式（`declared_render_target_formats`），格式比对与日志行用它；没有像素着色器的管线状态不比对格式，声明与绑定不同时只在详细开关下写一行说明（[design.md](design.md) 的"渲染目标与深度格式"）。核对：`d3d12_cmd_draw_test` 的 `case_draw_render_target_format_no_pixel`。 |
