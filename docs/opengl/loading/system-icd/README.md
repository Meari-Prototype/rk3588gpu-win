---
id: GL-LOAD-SYS
title: 系统 opengl32 使用 GPU
paths:
  - driver/rk3588gpu.inf
---
# 系统 opengl32 使用 GPU

系统自带的 `opengl32.dll` 经 ICD 注册加载本项目的 OpenGL 库 `libgallium_wgl.dll`，程序目录里不放 Mesa 的 `opengl32.dll`。

## 职责

- 负责：本方式要满足的注册值与条件，以及每条条件在哪一步判定。
- 负责：每个进程只选一次 ICD 造成的限制。
- 不负责：系统 opengl32 与 dxgkrnl 的选路规则本身，归[程序与 dwm](../../../external/apps-dwm/README.md)（`EXT-DWM`）。
- 不负责：注册值写在哪个 INF，归[图形接口注册迁移](../../../install/package/api-registration/README.md)（`INS-PKG-APIR`）。
- 不负责：加载后的窗口显示，归 [窗口显示](../../zink/window/README.md)（`GL-ZINK-WIN`）。
- 不负责：程序目录放 Mesa `opengl32.dll` 的方式，归[程序自带 opengl32](../app-local/README.md)（`GL-LOAD-LOCAL`）。

## 怎样生效

1. 系统 opengl32 在进程第一次设像素格式或交换时，按当时窗口的 HDC 选一次 ICD。
2. 它向 HDC 所属的适配器查询 `KMTQAITYPE_UMOPENGLINFO`。
3. 当适配器是虚拟显示器（IDD）时，查询转到配对的渲染适配器。
4. dxgkrnl 从渲染适配器的设备软件键读取 `OpenGLDriverName`、`OpenGLVersion`、`OpenGLFlags`，作为这次查询的结果。
5. opengl32 加载名字指向的 DLL，核对必需导出，调 `DrvValidateVersion`。

## 现状

- 注册值写在 GPU 内核驱动的 INF 的 `[Gpu_Software_AddReg]` 段，落到渲染适配器的设备软件键。`OpenGLDriverName` 是 `%13%\libgallium_wgl.dll`（REG_SZ），`OpenGLVersion` 为 2，`OpenGLFlags` 为 1。
- 注册值写在只显示的显示驱动（KMDOD）的 INF 时不生效：dxgkrnl 把对它的查询转到 WARP，也不读它的软件键。依据：`dxgkrnl.sys` 中 `DxgkpGetPairingAdapters` 与 `DpiGetAdapterInfo` 的反汇编。
- 开发板实测：桌面在只显示的 KMDOD 上时（已退役的旧显示路径），系统 opengl32 仅能使用 GDI Generic（GL 1.1）。
- 注册值所在的渲染适配器软件键与 dxgkrnl 读值的键一致。开发板实测：会话 1 中经系统 opengl32 加载的程序使用本 GPU（渲染器含 zink），256×256 可见窗口判色通过，见[窗口显示的测试](../../zink/window/testing.md)。

## 要满足的条件

| 条件 | 怎样满足 | 依据 |
|---|---|---|
| 值写在渲染适配器的软件键 | 已写进 GPU 内核驱动的 INF 的 `[Gpu_Software_AddReg]` 段 | `driver/rk3588gpu.inf` 的该段 |
| 新路径：HDC 属于 GPU 适配器 | dxgkrnl 返回 GPU 自己的值 | `dxgkrnl.sys` 的反汇编 |
| 旧路径：HDC 属于虚拟显示器 | opengl32 与 dxgkrnl 都转到配对的渲染适配器；配对的渲染适配器是本项目 GPU [推断] | `opengl32.dll` 与 `dxgkrnl.sys` 的反汇编 |
| `OpenGLDriverName` | DriverStore 全路径，REG_SZ 或 REG_MULTI_SZ | `opengl32.dll` 与 `dxgkrnl.sys` 的反汇编 |
| `OpenGLVersion` | 任意 REG_DWORD；Mesa 的 `DrvValidateVersion` 恒返回真 | `[参考: src/gallium/frontends/wgl/stw_device.c:290]` |
| `OpenGLFlags` | REG_DWORD，bit0 必须为 1；bit1 置位时交换前不调 `glFinish`。现取值 1，bit1 不置位，交换前调 `glFinish`；bit1 置位对帧率的影响没有开发板实测值 | `opengl32.dll` 的反汇编 |
| 必需导出 | `libgallium_wgl.dll` 导出 19 个 `Drv*`，包含全部必需项 | `[参考: src/gallium/targets/wgl/gallium_wgl.def.in:2]` |
| 改值后生效 | 重启 GPU 设备：dxgkrnl 只在适配器初始化时读一次 | `dxgkrnl.sys` 的反汇编 |

## 限制

- 每个进程只选一次 ICD。当程序第一个 GL 窗口落在别的适配器的显示器上时，整个进程都是 GDI Generic。
- OpenGL 库只编了 zink。当进程里没有可用的 Vulkan 时，`DrvCreateContext` 失败，程序无法获得上下文，画面不退回 GDI Generic `[参考: src/gallium/targets/wgl/wgl.c:113]`。
- 系统装了 GLOn12 映射层（`Microsoft.D3DMappingLayers`）时，它可能先于本项目的 ICD 加载。开发板是否安装该映射层未确认。
- 32 位与 x64 模拟进程读另一套值或要另一种映像，见 [32 位程序](../x86/README.md)。

## 代码位置

- 本模块没有自己的代码：ICD 是 OpenGL 库的 `libgallium_wgl.dll`，注册值写在 INF。
- 注册值在 `driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` 段，收件行在 `[Gpu_CopyFiles]` 段。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenGL 转换与窗口](../../zink/README.md)（`GL-ZINK`）
被依赖：无
<!-- docs-tree:deps:end -->

## 依赖的原因

- 依赖 [OpenGL 转换与窗口](../../zink/README.md)（`GL-ZINK`）：注册值指向的 `libgallium_wgl.dll` 由它提供；缺了它，注册值指不到可用的库，加载后创建不了上下文。
- 依赖[图形接口注册迁移](../../../install/package/api-registration/README.md)（`INS-PKG-APIR`）：注册值要落在渲染适配器的软件键上，本方式才生效。

## 测试

- 回归脚本 `tools/run-stage2-t4b.ps1` 里把 `wgltri` 单独拷到临时目录再运行的那一步：目录里没有 GL 的 DLL，只能经系统 opengl32 加载。会话 0 运行时，这一步只存档，记 INFO。带 `-Session1` 运行时，这一步判渲染器是否含 zink，不受 `-GlExpect` 影响；判定在 `Get-SystemGlVerdict`（由 `Get-Session1Verdict` 调用）。
- `wgltri -diag` 打印 HDC 所属适配器、各适配器的 `umopengl` 查询结果，以及像素格式里有没有 ICD 格式。

## 本目录的文件

- 本目录只有本文件。
