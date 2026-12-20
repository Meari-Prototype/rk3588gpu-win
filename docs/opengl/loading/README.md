---
id: GL-LOAD
title: OpenGL 加载方式
paths:
  - mesa/build.ps1
  - mesa/cross/i686-clangcl.txt
  - mesa/package.ps1
  - umdfwd/wglshim.c
  - umdfwd/shimcore.h
  - umdfwd/build-umdfwd.ps1
  - driver/rk3588gpu.inf
  - tools/build.ps1
  - mesa/tests/wgltri/wgltri.c
---
# OpenGL 加载方式

本中模块决定进程里加载哪一份 OpenGL 库。目标库是 `libgallium_wgl.dll`，内含 WGL 前端与 zink。

三条加载路按进程形态分开。[程序自带 opengl32](app-local/README.md)（`GL-LOAD-LOCAL`）在程序目录放 Mesa 的 `opengl32.dll`；[系统 opengl32 使用 GPU](system-icd/README.md)（`GL-LOAD-SYS`）由系统自带的 `opengl32.dll` 经 ICD 注册加载；[32 位程序](x86/README.md)（`GL-LOAD-X86`）为 x86 与 x64 模拟进程另备一套映像。加载之后的转换与窗口显示归 [OpenGL 转换与窗口](../zink/README.md)（`GL-ZINK`）。

## 怎样选择加载方式

| 进程情况 | 采用的加载方式 | 现在的行为 |
|---|---|---|
| ARM64 程序，程序目录放了 Mesa 的两个 DLL | [程序自带 opengl32](app-local/README.md) | 用 GPU 渲染 （开发板实测） |
| ARM64 程序，程序目录没有 | [系统 opengl32 使用 GPU](system-icd/README.md) | 用 GPU 渲染：会话 1 里经系统 opengl32 加载的程序渲染器含 zink，可见窗口判色通过 （开发板实测） |
| x86 与 x64 模拟程序 | [32 位程序](x86/README.md) | 已上板验证：x86 的 `wgltri` 用 GPU 渲染 （开发板实测） |

- 选择发生在进程加载 `opengl32.dll` 时：Windows 加载器先找程序目录。`opengl32.dll` 不在 KnownDLLs 里，这一点记在 `mesa/tests/wgltri/wgltri.c` 的文件头。
- 程序目录有 Mesa 的 `opengl32.dll` 时，gdi32full 经 `LoadLibraryExA("OPENGL32")` 取到的也是同一个模块，GDI 程序不改调用就进入 GPU 路（依据 `gdi32full` 的反汇编）`[推断]`。
- 程序目录没有时，系统 opengl32 在第一次设像素格式或交换时按窗口的 HDC 选一次 ICD，见 [怎样生效](system-icd/README.md#怎样生效)。

## 产物落到哪里

| 路 | 产物 | 落点 | 依据 |
|---|---|---|---|
| 程序自带 | `opengl32.dll`、`libgallium_wgl.dll` | 程序 exe 所在目录，手工从驱动包 `vulkan\` 复制 | [程序自带 opengl32](app-local/README.md#怎样用) |
| 系统 ICD | 注册值 `OpenGLDriverName`、`OpenGLVersion`、`OpenGLFlags` | 渲染适配器的设备软件键，写在 GPU 内核驱动的 INF 的 `[Gpu_Software_AddReg]` 段 | [系统 opengl32 使用 GPU](system-icd/README.md#现状) |
| 32 位 | 四个 `*Wow` 注册值与另一套映像 | 同一段软件键与驱动包 `wddm\` | [32 位程序](x86/README.md) |

- 注册值已迁到 GPU 内核驱动的 INF，归[图形接口注册迁移](../../install/package/api-registration/README.md)。系统选 ICD 的条件见 [要满足的条件](system-icd/README.md#要满足的条件)；迁移后经系统 opengl32 用上 GPU，开发板实测见 [系统 opengl32 使用 GPU](system-icd/README.md)。

## 共用的规则

- 两条路加载的是同一份 `libgallium_wgl.dll`。环境变量 `GALLIUM_DRIVER` 可指定 Gallium 驱动名，但只编了 zink `[参考: src/gallium/targets/wgl/wgl.c:113]`。
- OpenGL 库没有软件光栅化。当进程里没有可用的 Vulkan 时，`DrvCreateContext` 失败，程序无法获得上下文，画面不退回 GDI Generic。`mesa/build.ps1` 的 OpenGL 档只编 zink。
- 加载成功后，调用转换与窗口显示见 [OpenGL 转换与窗口](../zink/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/build.ps1` | `-Gl` 档的 meson 参数与产物检查；`-Arch x86` 与 `-Gl -Arch x86` 两个 32 位档 |
| `mesa/cross/i686-clangcl.txt` | x86 的 meson 交叉文件 |
| `mesa/package.ps1` | `-WithGl` 把两个 DLL 放进包；`-WithX86` 收 x86 实体与 i686 清单，改写清单的 `library_path` |
| `umdfwd/wglshim.c`、`umdfwd/shimcore.h` | 注册名 `libgallium_wgl.dll` 的 ARM64X 垫片，由 `umdfwd/build-umdfwd.ps1` 生成 |
| `driver/rk3588gpu.inf` | `[Gpu_Software_AddReg]` 段的三个 OpenGL 注册值与四个 `*Wow` 值；`[Gpu_CopyFiles]` 段的收件行 |
| `tools/build.ps1` | `Test-ShimDll`、`Test-IcdShim` 核对垫片的两个视图；ICD 清单的 DriverStore 改写 |
| `mesa/tests/wgltri/wgltri.c` | 本中模块的测试程序，三条路都用它 |

## 边界

- 加载之后的调用转换与窗口显示归 [OpenGL 转换与窗口](../zink/README.md)（`GL-ZINK`）。
- 注册值写进哪个 INF 归[图形接口注册迁移](../../install/package/api-registration/README.md)。
- 驱动包的整包组法归 [驱动包](../../install/package/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [程序自带 opengl32](app-local/README.md)（`GL-LOAD-LOCAL`）：程序目录中放本项目的 opengl32.dll 时使用 GPU。
- [系统 opengl32 使用 GPU](system-icd/README.md)（`GL-LOAD-SYS`）：系统自带的 opengl32 经 ICD 注册加载本项目的驱动。
- [32 位程序](x86/README.md)（`GL-LOAD-X86`）：为 32 位程序提供 OpenGL 和 Vulkan 驱动。
<!-- docs-tree:end -->
