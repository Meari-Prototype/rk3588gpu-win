# 窗口显示的测试

本文件写窗口显示的开发板测试步骤、验证记录，以及写测试程序时要遵守的两条要求。

## 开发板测试

1. 装含 OpenGL 库与 Vulkan 驱动的驱动包。验证所用的驱动包见"验证记录"表。
2. 在开发板会话 1 运行可见窗口的探针，起动后第 8～32 秒每 4 秒截一张 Linkr。仓库里没有现成的可见窗口脚本（`wgltri` 用隐藏窗口），第 3～5 步是验证记录里那次验证的做法。
3. 做法：经 `x8-run1.ps1` 在会话 1 起 Windows PowerShell（ARM64），用 C# 调系统 `opengl32.dll`，经 ICD 注册加载本项目的 OpenGL 库。
4. 设置窗口：256×256 客户区，固定在屏幕坐标 (64,64)，置顶。画面是深灰底（64,64,64）上一个绿色大三角形，静止；测帧率时同一幅画面反复交换；最后只换一次三角形颜色为蓝色。画面不闪烁。
5. 屏上取点：每次交换后处理窗口消息约 500 ms，调三次 `DwmFlush`，用整屏 DC 的 `GetPixel` 取三角形中心（客户区 (128,160)）与窗口角（客户区 (8,8)），每通道容差 ±8。做法同 `d3d9probe -tri`。

结果原文：

```
GL_VENDOR Mesa | GL_RENDERER zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK)) | GL_VERSION 2.1 Mesa 26.0.8 (git-837faf365e)
wsi: device: present path d3d11, reason: none, step result 0x00000000, session 1 (this reason 1 times)
screen[first]: in=(128,160)@(200,255) = 0,255,0 want ~0,255,0; corner=(8,8)@(80,103) = 64,64,64 want ~64,64,64 (tol 8)
fps interval=1 (wglSwapIntervalEXT ok): 300 frames in 4.861 s = 61.7 fps, SwapBuffers TRUE 300/300
fps interval=0 (wglSwapIntervalEXT ok): 300 frames in 0.381 s = 787.2 fps, SwapBuffers TRUE 300/300
screen[single]: in=(128,160)@(200,255) = 0,0,255 want ~0,0,255; corner=(8,8)@(80,103) = 64,64,64 want ~64,64,64 (tol 8)
RESULT pass=13 fail=0
```

6. 核对 Linkr 截图：第 20～28 秒的截图里窗口是深灰底加绿色三角形（`linkr-24s.jpg`），第 32 秒是蓝色三角形（`linkr-32s.jpg`）。

- `wgltri` 的 `-single` 选项测单缓冲。
- 只交一帧的画面 500 ms 内上屏。同一天 D3D9 的 Blt 交帧在这一项上落后一帧（开发板实测）；OpenGL 经 Vulkan 硬件呈现，没有这个问题。
- 帧率是 256×256、每帧一个三角形的数字，只说明交换本身的开销。交换间隔 1 时由 WGL 前端按刷新率在 CPU 上等待，约 60 帧/秒。

## 写测试程序时的要求

1. 用 P/Invoke 调 OpenGL 的程序，在 `SetPixelFormat` 之前先 `LoadLibrary("opengl32.dll")`。当缺少这一步时，`SetPixelFormat` 返回成功，`wglCreateContext` 却返回空、错误码 2000（`ERROR_INVALID_PIXEL_FORMAT`）；加上之后正常（开发板实测）。原因没有继续核查，一种可能是 gdi32 只在 `opengl32.dll` 已载入时才把像素格式请求交给 ICD `[推断]`。C 程序链接 `opengl32.lib`，启动时就载入了，`wgltri` 不受影响。
2. 选择像素格式：`ChoosePixelFormat` 对 24 位深、8 位模板的请求选到 43 号（`flags 0x8225`），能用。那次验证的探针改为列举后取第一个不含 `PFD_GENERIC_FORMAT` 的 32 位色、24 位深双缓冲格式（27 号）。共 708 个格式，其中 672 个不含 `PFD_GENERIC_FORMAT`。

## 单元测试

无。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.2054 | 会话 1 的系统 opengl32、256×256 可见窗口：屏上取点与 Linkr 截图颜色正确；只交一帧时 500 ms 内上屏；交换间隔 1 为 61.7 帧/秒，间隔 0 为 787.2 帧/秒。`RESULT pass=13 fail=0`。 |
| 2026-10-11 | — | 会话 1 双缓冲 `SwapBuffers -> TRUE (err 0)`，一帧 256×256 用 1.526 ms，判色 5 项通过。 |
| 2026-10-11 | — | 会话 0 呈现失败，交换链被锁存失败。双缓冲在呈现之前读回，仍能判渲染。 |
