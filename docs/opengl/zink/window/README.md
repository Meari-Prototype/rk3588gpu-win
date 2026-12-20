---
id: GL-ZINK-WIN
title: 窗口显示
paths:
  - mesa:src/gallium/frontends/wgl/stw_framebuffer.c
  - mesa:src/gallium/frontends/wgl/stw_st.c
  - mesa:src/gallium/targets/wgl/wgl.c
  - mesa:src/gallium/drivers/zink/zink_kopper.c
  - mesa/tests/wgltri/wgltri.c
---
# 窗口显示

把 OpenGL 窗口的画面送到屏幕：WGL 前端在 `SwapBuffers` 时调 zink，zink 经 kopper 把后备缓冲送到 Vulkan 交换链，之后与 Vulkan 程序的窗口同一条路。

## 职责

- 负责：`SwapBuffers` 的调用链、交换间隔，以及单缓冲与双缓冲的差别。
- 负责：窗口画面在开发板上的现状与验证步骤。
- 不负责：OpenGL 到 Vulkan 的转换，归 [zink 转换](../translation/README.md)（`GL-ZINK-XLAT`）。
- 不负责：程序怎样加载本项目的 OpenGL 库，归[OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）。
- 不负责：交换链与呈现本身，归 [Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）。

## SwapBuffers 的调用链

| # | 组件 | 动作 | 依据 |
|---|---|---|---|
| 1 | gdi32、gdi32full | `SwapBuffers` 转到 `OPENGL32` 的 `wglSwapBuffers` | `gdi32full` 的反汇编，见[程序与 dwm](../../../external/apps-dwm/README.md#系统%20opengl32%20怎样选%20ICD) |
| 2 | opengl32 | 程序自带的 Mesa opengl32 直接调 `DrvSwapBuffers`；系统 opengl32 在 `OpenGLFlags` bit0 为 1 时调 ICD 的 `DrvSwapBuffers` | `[参考: src/gallium/targets/libgl-gdi/stw_wgl.c:112]` |
| 3 | WGL 前端 | 双缓冲：flush 当前上下文，按交换间隔在 CPU 上等待，再交换 | `[参考: src/gallium/frontends/wgl/stw_framebuffer.c:708]` |
| 4 | WGL 前端 | 没有 winsys 帧缓冲、`compose` 为空，调 `stw_winsys->present` | `[参考: src/gallium/frontends/wgl/stw_framebuffer.c:653；src/gallium/targets/wgl/wgl.c:243]` |
| 5 | wgl 目标 | 调 zink 的 `flush_frontbuffer` | `[参考: src/gallium/targets/wgl/wgl.c:194]` |
| 6 | zink | `zink_kopper_present_queue` 到 `vkQueuePresentKHR` | `[参考: src/gallium/drivers/zink/zink_screen.c:1859；src/gallium/drivers/zink/zink_kopper.c:787]` |
| 7 | Vulkan 驱动 | 见[桌面会话中的显示](../../../vulkan/wsi/session-display/README.md) | — |

- 单缓冲：不交换，只 flush 前缓冲，同样经 kopper 呈现 `[参考: src/gallium/frontends/wgl/stw_framebuffer.c:737]`。
- kopper 在建后备缓冲时用窗口句柄创建 `VkWin32SurfaceKHR` 与交换链 `[参考: src/gallium/frontends/wgl/stw_st.c:135；src/gallium/drivers/zink/zink_kopper.c:117]`。深度模板缓冲也经 kopper 创建 `[参考: src/gallium/frontends/wgl/stw_st.c:228；src/gallium/frontends/wgl/stw_pixelformat.c:201]`。
- 交换间隔缺省 1。等待时间按 `EnumDisplaySettings` 报告的刷新率计算，钳在 30～120 Hz `[参考: src/gallium/frontends/wgl/stw_device.c:73]`。

## 现状

| 项 | 结果 | 依据 |
|---|---|---|
| 会话 1 双缓冲 | `SwapBuffers -> TRUE (err 0)`，一帧 256×256 用 1.526 ms；判色 5 项通过 | 开发板实测 |
| 会话 0 | 呈现失败，交换链被锁存失败。`mesa/tests/wgltri/wgltri.c` 在呈现之前读回，仍能判渲染 | 开发板实测 |
| 版本 | 按 4.6 请求时核心与兼容两种配置都报 4.6：`4.6 (Core Profile) Mesa 26.0.8`、`4.6 (Compatibility Profile) Mesa 26.0.8`，GLSL `4.60`；各级的验证见 [OpenGL 4.x](../gl4/testing.md) | 开发板实测 |
| 可见窗口的画面 | 会话 1、系统 opengl32、256×256 可见窗口：屏上取点与 Linkr 截图颜色正确；只交一帧时 500 ms 内上屏 | 开发板实测 |
| 帧率 | 交换间隔 1：61.7 帧/秒；交换间隔 0：787 帧/秒（256×256，同一幅画面交 300 帧） | 开发板实测 |

- 本模块经 Vulkan 驱动的[硬件呈现](../../../vulkan/wsi/hw-present/README.md)上屏，不需要另外改动。可见窗口那次的日志是 `wsi: device: present path d3d11`，开发板实测。
- 板上验证的做法与原文见 [testing.md](testing.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| `DrvSwapBuffers`、交换间隔、present 分派 | mesa 源码 `src/gallium/frontends/wgl/stw_framebuffer.c`、`stw_st.c`（上游代码） |
| 选 zink、`wgl_present` | `src/gallium/targets/wgl/wgl.c`（上游代码） |
| kopper | `src/gallium/drivers/zink/zink_kopper.c`（上游代码） |
| 测试程序 | `mesa/tests/wgltri/wgltri.c`；可见窗口与帧率的验证做法见 [testing.md](testing.md)，脚本不在仓库里 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
被依赖：[OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）
<!-- docs-tree:deps:end -->

## 依赖的原因

- 依赖 [Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）：kopper 用它的窗口表面与交换链呈现后备缓冲；缺了它，`SwapBuffers` 交不出去。
- 依赖 [zink 转换](../translation/README.md)（`GL-ZINK-XLAT`）：呈现的是 zink 转出来的后备缓冲；缺了它，没有可呈现的内容。

## 本目录的文件

- [testing.md](testing.md)：可见窗口的画面与帧率的验证记录、开发板测试步骤、写测试程序的两条要求。
