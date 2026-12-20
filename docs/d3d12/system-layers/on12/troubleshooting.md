# D3D11On12 与 D3D9On12 的故障排查

上级：[D3D11On12 与 D3D9On12](README.md)。本文件按"现象 → 原因 → 检查方法 → 处理"记录映射层路线上的故障。探针的判据见 [testing.md](testing.md)。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `9on12states` 的深度偏移相 `st_read[7] depthbias` 在 `(128,145)` 读回底色 `0x00404040`，不带偏移的红三角也不在；同一进程里超大深度偏移相通过；`PANVK_DEBUG=nofpk` 与 `PANVK_DEBUG=sync` 都不改变结果 | 两个渲染通道之间缺附件写入屏障（开发板确认）。D3D9On12 先以带整幅矩形的 `ClearDepthStencilView` 清深度，再按同一深度模板视图绘制，两者之间不插屏障。驱动把清除与绘制录成两个渲染通道；两个通道之间没有屏障时，PanVK 让后一个通道的分块作业不等前一个完成，绘制通道预载到清除写回之前的深度。驱动现在每个渲染通道结束后按附件录附件写入屏障，规则见[渲染通道推断的设计](../../render-targets/pass-inference/design.md)的"通道结束后的附件写入屏障" | 打开 D3D12 用户态驱动详细日志，从该相的 `pfnClearDepthStencilView: … clear rendering pass opened: color slots 0, depth 1, stencil 1` 一行看到之后的第一行 `d3d12_cmd_pass_open_for_draw: … rendering pass opened`，其间应有 `attachment writes ordered before the next pass: stages 0x300->0x300, access 0x400->0x600`。屏障行排在 `depth stencil view 256x256 cleared with a single-attachment pass` 之前，因为入口在小通道结束之后才写这一行汇总；不要从汇总行开始看 | 窗口里没有屏障行时，检查用户态驱动是否为新构建。核对掩码时按所在通道的附件区分：只有颜色附件的通道是 `stages 0x400->0x400, access 0x100->0x180`，不取日志里的第一条屏障行。核对方法见 [testing.md](testing.md) 的"深度偏移相读回底色的原因" |
