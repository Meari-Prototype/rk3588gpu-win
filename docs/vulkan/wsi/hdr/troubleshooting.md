# HDR 与 10 位交换链的排障

本文件写 HDR 格式没有出现时的判读方法。

## HDR 打开后格式表没有 HDR10 与 scRGB

现象：在 Pixio 上打开 HDR 之后，`vkswap -list` 的格式表只有 3 行（`B8G8R8A8_SRGB`、`B8G8R8A8_UNORM`、`A2B10G10R10_UNORM_PACK32`，都是 `colorSpace 0`）；`vkswap -fmt fp16 -cs scrgb` 与 `-fmt rgb10 -cs hdr10` 以 `surface-format-unsupported exit=4` 结束。

格式表的两个 HDR 行要求硬件呈现路线、实例启用 `VK_EXT_swapchain_colorspace`，并且窗口所在的显示器打开 HDR（见 [design.md](design.md)）。第 3 行出现说明硬件路线可用；`vkswap -list` 的 `probe:` 一行写 `VK_EXT_swapchain_colorspace listed (enabled)` 说明扩展已启用。其余三种原因按下表区分：

| 原因 | 怎样看出 | 处理 |
|---|---|---|
| 系统状态不是 HDR | 会话 1 里 `advcolor.ps1` 的 Pixio 一行不是 `activeColorMode=HDR(2)`；`vkswap -list -monitor <Pixio>` 的 `window monitor DXGI` 一行 `ColorSpace 0`，WSI 的 `is SDR` 一行显示器是 Pixio、`ColorSpace 0` | 问题在显示输出一侧，见[显示输出](../../../display/README.md)。会话 0 里 `advcolor.ps1` 报 `QueryDisplayConfig rc=5`，读数与设置都无效，要在会话 1 运行 |
| 窗口不在 HDR 显示器上 | WSI 的 `is SDR` 一行显示器名不是 Pixio；`vkswap` 的 `window monitor` 一行也不是 Pixio | 加 `-monitor <Pixio 的设备名>` 重新运行。扩展模式下窗口缺省开在主显示器上，主显示器可能是 Linkr |
| WSI 读到的色彩空间不是 HDR | `advcolor.ps1` 是 `HDR(2)`、`window monitor` 是 Pixio，但 `window monitor DXGI` 或 WSI 的 `is SDR` 一行 `ColorSpace` 不是 12 | 看 WSI 有没有 `treating the display as SDR` 一行（某一步失败）；两者都没有时记下 `GetDesc1` 的读数与 `advcolor.ps1` 的全行，按系统一侧的读数不一致处理 |

- WSI 的两行（`has HDR on` 与 `is SDR`）写在进程的标准错误，格式见 [reference.md](reference.md) 的"日志行"一节。
- `vkswap` 的 `window monitor DXGI` 一行由测试程序自己读 `IDXGIOutput6::GetDesc1`，与 WSI 不共用代码；两者读数不同时先怀疑窗口位置不同。
