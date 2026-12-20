---
id: GL-LOAD-LOCAL
title: 程序自带 opengl32
paths:
  - mesa/build.ps1
  - mesa/package.ps1
  - mesa/tests/wgltri/wgltri.c
---
# 程序自带 opengl32

程序目录里放 Mesa 的 `opengl32.dll` 与 `libgallium_wgl.dll` 时，OpenGL 调用经 zink 转换成 Vulkan 调用，由 GPU 执行。

## 职责

- 负责：程序目录中两个 DLL 的取用，以及薄壳 `opengl32.dll` 到 `libgallium_wgl.dll` 的调用链。
- 负责：本方式不写注册表值；取用哪份库只由程序目录的文件决定。
- 不负责：不经程序目录、由系统 opengl32 加载的方式，归[系统 opengl32 使用 GPU](../system-icd/README.md)（`GL-LOAD-SYS`）。
- 不负责：x86 与 x64 模拟进程的映像，归 [32 位程序](../x86/README.md)（`GL-LOAD-X86`）。
- 不负责：加载之后的调用转换与窗口显示，归 [zink 转换](../../zink/translation/README.md)（`GL-ZINK-XLAT`）与 [窗口显示](../../zink/window/README.md)（`GL-ZINK-WIN`）。

## 怎样工作

- 程序加载 `opengl32.dll` 时，加载器先找程序目录。`opengl32.dll` 不在 KnownDLLs 里，这一点记在 `mesa/tests/wgltri/wgltri.c` 的文件头。
- Mesa 的 `opengl32.dll` 是薄壳：导出 WGL 与 GL 1.1 的入口，链接 `libgallium_wgl.dll` `[参考: src/gallium/targets/libgl-gdi/meson.build:13]`。`wglSwapBuffers` 直接调 `DrvSwapBuffers` `[参考: src/gallium/targets/libgl-gdi/stw_wgl.c:112]`。
- `libgallium_wgl.dll` 创建 zink 屏。环境变量 `GALLIUM_DRIVER` 可指定 Gallium 驱动名 `[参考: src/gallium/targets/wgl/wgl.c:113]`。
- zink 经系统的 `vulkan-1.dll` 加载器找到本项目的 Vulkan 驱动。`mesa/package.ps1` 打包时核对两个 DLL 的依赖：除系统 DLL 外只允许 `vulkan-1.dll` 与包内另一支 DLL。
- `gdi32full` 的 `SwapBuffers` 用 `LoadLibraryExA("OPENGL32")` 取 `wglSwapBuffers`（依据 `gdi32full` 的反汇编）。当进程已加载程序目录里的 `opengl32.dll` 时，这次加载取得的是同一个模块 `[推断]`。

## 怎样用

1. 从驱动包的 `vulkan\` 目录复制 `opengl32.dll` 与 `libgallium_wgl.dll`。
2. 放到程序的 exe 所在目录。
3. 启动程序。

结果：程序报告 `GL_RENDERER zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))`（开发板实测）。

限制：OpenGL 库只编了 zink。当进程里没有可用的 Vulkan 时，程序无法创建上下文。

## 现状与限制

| 项 | 结果 | 依据 |
|---|---|---|
| 渲染 | 判色 5 项通过 | 开发板实测 |
| 版本 | 传统上下文报告 2.1 | 开发板实测 |
| 架构 | 只有 ARM64 版的两个 DLL | `mesa/package.ps1` 的 x86 段只核对 `opengl32.dll`，不进包 |

- 窗口显示的现状见 [窗口显示](../../zink/window/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/targets/libgl-gdi/` | 薄壳 `opengl32.dll`（mesa 上游代码） |
| `src/gallium/targets/wgl/`、`src/gallium/frontends/wgl/` | `libgallium_wgl.dll`：WGL 前端与目标（mesa 上游代码） |
| `mesa/build.ps1` | `-Gl -Arch arm64` 档，构建目录 `mesa/build/gl-arm64` |
| `mesa/package.ps1` | `-WithGl` 段：两个 DLL 进驱动包的 `vulkan\` |
| `mesa/tests/wgltri/wgltri.c` | 本方式的测试程序 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenGL 转换与窗口](../../zink/README.md)（`GL-ZINK`）
被依赖：无
<!-- docs-tree:deps:end -->

## 依赖的原因

- 依赖 [zink 转换](../../zink/translation/README.md)（`GL-ZINK-XLAT`）：两个 DLL 只含 zink 一个 Gallium 驱动，转换由它完成；缺了它，本方式加载的库无法执行任何 GL 调用。
- 依赖 [窗口显示](../../zink/window/README.md)（`GL-ZINK-WIN`）：画面要经 kopper 与交换链上屏；缺了它，本方式只能在后台渲染，看不到画面。

## 测试

- 回归脚本 `tools/run-stage2-t4b.ps1` 里在会话 0 运行 `<包>\vulkan\wgltri.exe -t 20000` 的那一步：同目录放两个 DLL，`-GlExpect pass` 时判退出码 0、`fail=0`、渲染器含 zink。
- 同一脚本里加 `-Session1` 时，在会话 1 运行同一程序的双缓冲，另判 `SwapBuffers -> TRUE`。

## 本目录的文件

- 本目录只有本文件。
