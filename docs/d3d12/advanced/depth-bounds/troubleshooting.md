# 深度范围测试的排障

本文件列出深度范围测试的已知故障：现象、原因与处理。行为见 [design.md](design.md)，测试见 [testing.md](testing.md)。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 带深度范围的绘制全部被丢，列表关闭失败，运行时移除设备。探针输出 `panvk: command buffer ... rejected descriptor resource table entry (set=0, status=1, ...)` 与 `draw on command buffer ... dropped: the draw state (prepare_draw) could not be set up (VkResult -13)`，D3D 用户态驱动的日志 `pfnCloseCommandList: cannot end the command buffer ... (VkResult -13, HRESULT 0x80004005)`。`status=1` 是"着色器用到的集没有绑定"。 | 序言经不带下标的输入附件变量读深度。PanVK 的输入附件降低若为这次读保留经描述符取图像的一支，描述符降低就把序言变量记成用到第 0 个集；D3D12 的命令列表不为它绑定描述符集，绘制准备因此拒绝资源表。 | 核对 `d3d12_gfx_shader_compile_test` 的深度范围描述符引用一组，片元变体 `used_set_mask` 为 0。 | 输入附件降低在映射给出、下标是常量时按编译时定下的目标只生成读瓦片缓冲的一支（[design.md](design.md) 的"序言读深度的路线"）。 |
