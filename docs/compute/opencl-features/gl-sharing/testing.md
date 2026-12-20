# OpenGL 共享的测试

- 文档号：`CMP-FEAT-GLSH`。

本文件写 `cl_khr_gl_sharing` 的互操作测试：用哪个程序、每项判什么、什么情况下记 `SKIP`、在哪里看结论。做法与理由见 [design.md](design.md)；接口、错误码与日志行见 [reference.md](reference.md)；规范与 mesa 的 GL 互操作接口、WGL 的外部规则见 [platform.md](platform.md)。

## 测试程序 clinterop

五项在 `mesa/tests/clinterop/clinterop_gl.c`，与 D3D10、D3D9 两组编进同一个 `clinterop`：

| 文件 | 内容 |
|---|---|
| `clinterop.c` | 主文件：载入与入口解析、平台与设备、LUID、外部内存、图像映射、D3D11 的项，以及本模块五项在 `main` 里的登记 |
| `clinterop_gl.c` | `glctx`、`glbuf`、`gltex`、`glsync`、`glreject` 五项 |
| `clinterop.h` | 各源文件共用的入口表、报告函数与设备信息 |

入口全部运行时解析，不链 `OpenCL.lib`，`dumpbin /dependents` 里没有 `OpenCL.dll`。GL 一侧链 `opengl32.lib`（GL 1.1 的入口）与 `gdi32.lib`（像素格式）；GL 1.2 起的入口经 `wglGetProcAddress` 取。`dumpbin /dependents` 里因此有 `OPENGL32.dll` 与 `GDI32.dll`，两者都在系统 DLL 白名单里（`opengl32.dll` 由程序表的 `ExtraDlls` 放行）。

程序不显示画面：WGL 上下文建在一个 1×1、`WS_POPUP` 的隐藏窗口上，窗口从不 `ShowWindow`，也不调用 `SwapBuffers`；五项只读写离屏的缓冲、纹理与渲染缓冲。

| 载入方式 | 命令 | 用途 |
|---|---|---|
| 加载器 | `clinterop -loader` | 走系统目录的 `OpenCL.dll`，与多数应用的路径相同。开发板上用这一种 |
| 直连 | `clinterop -icd <DLL 路径>` | 直接载入一份 ICD，入口经平台对象的分派表取。只编了一份 DLL 时用它 |

编译：

```
pwsh -File mesa\tests\build-tests.ps1 -Arch arm64 -Src <源码树>
```

结果：末行 `BUILD-TESTS PASS arch=arm64 … warnings=0`；产物是 `mesa\tests\out\arm64\clinterop.exe`。x64 换 `-Arch x64`。

`cl_khr_gl_sharing` 在 Windows 上缺省报出，开发板上不设 `RUSTICL_FEATURES` 就能测：

```
clinterop.exe -loader
```

要验证关掉的写法时写 `gl=0`，扩展不再报出，五项都记 `SKIP`：

```
$env:RUSTICL_FEATURES = 'gl=0'
clinterop.exe -loader
```

`RUSTICL_FEATURES` 在每个进程里只读一次，改完要重新启动进程。开关只认 Windows；缺省报出仍要设备有 UUID、屏要能按句柄导入、进程里有 `opengl32.dll` 的 WGL 入口，不是软件设备，见 [README.md](README.md) 的"开关"。

输出每项一行 `TEST <名字> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n>`；退出码 0 表示没有 `FAIL`，1 表示有 `FAIL`，64 表示命令行用法错。失败行写哪一步（`step`）、对象（`object`）、参数（`param`）与错误码（`err`）。

## 五项共同的跳过条件

每项先过前提，缺一条就记 `SKIP` 并打印原因，不算失败：

| 条件 | 不满足时打印的原因 |
|---|---|
| 设备报 `cl_khr_gl_sharing` | `the device does not report cl_khr_gl_sharing (RUSTICL_FEATURES must contain gl and the device must be a hardware device with a UUID; software devices do not report it)` |
| 六个 CL 入口取得到：`clCreateFromGLBuffer`、`clCreateFromGLTexture`、`clCreateFromGLRenderbuffer`、`clEnqueueAcquireGLObjects`、`clEnqueueReleaseGLObjects`、`clGetGLContextInfoKHR` | `the cl_khr_gl_sharing entry points are not resolvable through the extension lookup` |
| 隐藏窗口与 WGL 上下文建得出来，且 GL 3.0 起要用的入口（缓冲、FBO、渲染缓冲、`glTexImage3D`）取得到 | `RegisterClassW failed …`、`CreateWindowExW failed …`、`ChoosePixelFormat returned 0 …`、`SetPixelFormat failed …`、`wglCreateContext failed …`、`wglMakeCurrent failed …`、`the GL entry <名字> is not resolvable; the GL group needs OpenGL 3.0` |
| 带 `CL_GL_CONTEXT_KHR` 与 `CL_WGL_HDC_KHR` 的 CL 上下文与命令队列建得出来 | `the OpenCL context with CL_GL_CONTEXT_KHR and CL_WGL_HDC_KHR could not be created` 或 `the command queue of the GL context could not be created`，前面一行 `FAIL step=clCreateContext …` 写出错误码 |

`glctx` 是例外：设备报告扩展而这些前提不满足时它记 `FAIL`，不记 `SKIP`——这一项本身就是核对上下文建得出来。

## 每项的判据

| 项 | 做什么 | 判据 |
|---|---|---|
| `glctx` | 在 1×1 隐藏窗口上按 `ChoosePixelFormat` 建 WGL 上下文并设为当前；调 `wglMesaGLInteropQueryDeviceInfo`（`version=4`）；`clGetGLContextInfoKHR` 查 `CL_CURRENT_DEVICE_FOR_GL_CONTEXT_KHR` 与 `CL_DEVICES_FOR_GL_CONTEXT_KHR`；带 `CL_GL_CONTEXT_KHR`、`CL_WGL_HDC_KHR` 建 CL 上下文 | 两项查询都回 `CL_SUCCESS`、`param_value_size_ret` 是一个 `cl_device_id` 的大小、返回的设备是被测设备；CL 上下文建成；`wglMesaGLInteropQueryDeviceInfo` 取不到时写出入口名并记 `FAIL`，取得到时回 `MESA_GLINTEROP_SUCCESS` |
| `glbuf` | GL 缓冲 16384 字节，`glBufferData` 写入图样；`clCreateFromGLBuffer` 建对象；取得、内核 `addone` 每字节加 1、释放、`clFinish`；`glGetBufferSubData` 读回 | 16384 字节等于图样每字节加 1 |
| `gltex` | 64×64 `GL_RGBA8` 单级二维纹理；`clCreateFromGLTexture(GL_TEXTURE_2D, miplevel=0)` 建对象；取得、内核 `drawtex` 用 `write_imagef` 按坐标写图案、释放、`clFinish`；`glGetTexImage` 读回 | 16384 字节等于图样，逐字节严格相等 |
| `glsync` | 64×64 `GL_RGBA8` 二维纹理挂到 FBO 上，`glClearColor` 设成 0.2、0.4、0.6、0.8 后 `glClear`；不 `glFinish`、上下文保持当前；`clCreateFromGLTexture` 建对象、取得、`clEnqueueReadImage` 读回 | 每个像素都等于清除色换成的 UNORM8 值 51、102、153、204。取得时实现要在应用线程上等 `GLsync`；读到旧内容说明同步没有排上 |
| `glreject` | 二维数组纹理 4 层、2 级 mip；4 采样的渲染缓冲。数组优先用 `glTexStorage3D` 建不可变纹理，再用 `glTextureView` 建出 `view_numlevels=2` 的视图；本机没有纹理视图时改用普通多级 mip 纹理 | 数组纹理回 `CL_INVALID_GL_OBJECT`（多层纹理的级数不能证明只有一级，见 [design.md](design.md) 的"多层纹理的 mip 级数"）；渲染缓冲按规范回 `CL_INVALID_OPERATION`（本项目的实现可能回 `CL_INVALID_GL_OBJECT`，两者都收）。数组纹理被拒、渲染缓冲也被拒或 GL 一侧无法创建时不判这一小步，`TEST` 行尾写 `rejected` |

两项拒绝都在通过时打一行 `reject reason:`，写明目标、层数、级数或采样数与原因。数组纹理这一项是本项目的限制（规范允许导入 mip 0，见 [platform.md](platform.md)），别的驱动收下这张纹理不算错误；在电脑上只核对程序本身。

## 测试程序一侧的取值

- 缓冲与纹理都取 64×64、每像素 4 字节：行距正好 256 字节，没有行尾填充，比对可以严格相等。
- 图样四个通道是 `(x*3)%251`、`(y*5)%249`、`(x*7+y*3)%247`、`200`；内核写这些值除以 255 的浮点数，`UNORM8` 按就近取整存回来就是原值。主机与内核两侧各写一遍同一算式。
- `glsync` 的清除色取 0.2、0.4、0.6、0.8：换成 UNORM8 是 51、102、153、204，都不落在舍入的 0.5 中点上，不同驱动的取整方式不影响判据。
- `glbuf` 的期望值是图样每字节加 1（`addone` 内核做的），与 D3D11 一项的 `ExpectedFill` 同一算式。
- `glreject` 的数组纹理取 4 层、2 级 mip：级数大于 1 且层数大于 1，正好触发导入侧的层距判定。纹理视图要求底层纹理不可变，因此先用 `glTexStorage3D` 建；`glTexStorage3D` 或 `glTextureView` 不可用时退回 `glTexImage3D` 建 2 级 mip 的普通数组纹理，导入侧按"分配比一级布局大"拒，输出写 `reject target 1: a plain multi-mip 2D array texture …`。
- 多重采样渲染缓冲取 4 个采样。GL 一侧无法创建时不判这一小步，打一行 `NOTE`，数组那一项照判。

## 开发板判据

开发板上判五项，写成同目录 [board-checks.psd1](board-checks.psd1) 的两个切片：`clinterop-gl` 用程序目录里本项目的 OpenGL 库，`clinterop-gl-sys` 用系统的 `opengl32.dll`。期望值取自上文"每项的判据"表、[README.md](README.md) 的"开关"与 [design.md](design.md) 的"取得与释放"两行日志，不另立门槛。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `clinterop-gl` | 带 `CL_GL_CONTEXT_KHR` 与 `CL_WGL_HDC_KHR` 的上下文上的五项：`glctx`、`glbuf`、`gltex`、`glsync`、`glreject`；**不设** `RUSTICL_FEATURES`（扩展缺省报出），只在 arm64 上运行 | 日志里没有 `cl_khr_gl_sharing is turned off` 那一行；`glctx`、`glbuf`、`gltex`、`glsync` 记 `PASS`，`glreject` 记 `PASS rejected`；`clEnqueueAcquireGLObjects` 的成功行不少于 3 行且写 `sync path = gl sync`，`clEnqueueReleaseGLObjects` 的成功行不少于 3 行；程序写出 `RESULT` 行，自报的 `exit` 与进程退出码一致；内核日志干净 |
| `clinterop-gl-sys` | 同样的五项，程序目录里不放 GL 库，由系统的 `opengl32.dll` 经 ICD 注册装载驱动包的 OpenGL 库；在会话 1 运行，只在 arm64 上运行 | 程序目录里没有 DLL；隐藏窗口上的 GL 渲染器是 zink；其余同 `clinterop-gl` |

- `clinterop` 没有只跑一组的参数：`main` 只认 `-icd`、`-loader` 与 `-help`，一次运行全部各组。`RESULT` 行的计数含外部内存、D3D11、D3D10 与 D3D9 各组的项，不判 `fail=0`、`exit=0`，只核程序执行到收尾、自报的退出码与进程相同；五项的 `TEST` 行逐项点名判，不许 `FAIL`。
- 取得与释放各 3 行：`glbuf`、`gltex`、`glsync` 各取得、释放一次，每次一个对象。上下文在应用线程上保持当前，取得要等到 `GLsync`，写 `sync path = gl sync`；写 `none` 说明取得没有等 GL 一侧做完，`glsync` 读对了也只是碰巧。
- 程序目录要放本项目的 OpenGL 库：本项目的 `opengl32.dll` 与 `libgallium_wgl.dll` 放在程序目录时才装载，见[程序自带 opengl32](../../../opengl/loading/app-local/README.md)（`GL-LOAD-LOCAL`）。不放时装载系统的 `opengl32.dll`，它按窗口 HDC 所属的适配器经 ICD 注册选库（见[系统 opengl32 使用 GPU](../../../opengl/loading/system-icd/README.md)，`GL-LOAD-SYS`）：会话 0 没有本 GPU 的桌面，只能到 GDI Generic，进程里没有 `wglMesaGLInteropQueryDeviceInfo`；会话 1 里应装载驱动包的 OpenGL 库，这条路由 `clinterop-gl-sys` 判，程序拷进暂存目录的 `arm64-glsys\`（先清空）再运行，渲染器不是 zink 时判失败。`clinterop-gl` 的步骤先把上传的 `clinterop.exe` 与驱动包 `vulkan\` 下的这两个 DLL 拷进板上暂存目录的 `arm64-gl\`，再在那里运行 `clinterop -loader`；不往 `arm64\` 放 `opengl32.dll`，同一批别的切片也从那里运行探针。
- 驱动包 `vulkan\` 下的两个 DLL 只有 ARM64 版，所以切片只跑 arm64。x64 与 x86 的 `clinterop` 只能走系统 `opengl32.dll` 的 ICD 注册，等[32 位程序](../../../opengl/loading/x86/README.md)（`GL-LOAD-X86`）在会话 0 验证之后再加。
- 跳过条件按上文"五项共同的跳过条件"分开处理：
  - 设备不报 `cl_khr_gl_sharing`、六个入口取不到、带 GL 属性的上下文或命令队列无法创建：切片不设环境变量、扩展按缺省报出、设备是硬件设备，这三条都是本模块自己的缺陷，五项的 `TEST` 行不是 `PASS`，切片判 `FAIL`。
  - 隐藏窗口、WGL 上下文或 GL 3.0 的入口无法创建（`glctx` 写 `FAIL step=WGL setup …`，其余四项 `SKIP`）：属 OpenGL 一侧，归 `GL-LOAD-LOCAL` 与 [OpenGL 转换与窗口](../../../opengl/zink/README.md)（`GL-ZINK`），整片记 `SKIP` 并写出那一行。
  - 驱动包 `vulkan\` 里缺这两个 DLL：步骤写一行 `GLSH-MISSING`，整片记 `SKIP`。
  - `glreject` 的二维数组纹理 GL 一侧无法创建：只这一项记 `SKIP`；多重采样渲染缓冲无法创建时程序不判那一小步，`TEST` 行仍是 `PASS rejected`。
- 切片要 `opencl` 部分；板上包缺这一部分时判 `INVALID`，不判 `FAIL`。
- 隐藏窗口从不 `ShowWindow`，也不 `SwapBuffers`，不出画面，切片写 `Visible = none`。
- 预算未实测，取缺省的 60 秒：`CMP-FEAT-D3D11:clinterop-share` 在开发板上三个架构各运行一次 `clinterop` 共 27.7 秒（2026-12-07），本切片只运行 arm64 一次，另加拷两个 DLL 与 zink 建 Vulkan 设备。

## 电脑上的已知差别

- 电脑上 `clinterop -loader` 载入的 `OpenCL.dll` 列出 NVIDIA 与 Intel 两个平台，程序用平台的第一个设备（NVIDIA）。NVIDIA 报 `cl_khr_gl_sharing`，OpenGL 是 NVIDIA 的原生实现，不是 mesa 的 `opengl32.dll`。
- 在 NVIDIA 的驱动上（RTX 4070 SUPER，OpenCL 3.0 CUDA 13.3.80，GL 4.6）：`glbuf`、`gltex`、`glsync` `PASS`，说明程序本身、内核与取得时的同步都对；`glctx` `FAIL`，`wglGetProcAddress("wglMesaGLInteropQueryDeviceInfo")` 取不到（这一入口只在 mesa 的 WGL 前端里），两项查询与 CL 上下文都正常；`glreject` `FAIL`，NVIDIA 收下了 4 层 2 级 mip 的纹理视图（规范允许），4 采样的渲染缓冲回 `CL_INVALID_GL_OBJECT`（规范写 `CL_INVALID_OPERATION`，两者都收）。
- 用 `clinterop -icd <x64 档 DLL>` 并设 `RUSTICL_ENABLE=llvmpipe` 时，llvmpipe 是软件设备，不报 `cl_khr_gl_sharing`，五项都记 `SKIP` 并写出原因；设与不设 `RUSTICL_FEATURES=gl` 的 `TEST` 行相同。

## 验证记录

| 日期 | 驱动包与环境 | 结论 |
|---|---|---|
| 2026-12-06 | 电脑 | `clinterop -loader` 在 NVIDIA 驱动上 `glbuf`、`gltex`、`glsync` 通过，`glctx`、`glreject` 失败，原因见上文"电脑上的已知差别"；开发板未运行 |
| 2026-12-07 | 30.0.1207.724 | 开发板 ARM64，切片 `CMP-FEAT-GLSH:clinterop-gl`：`RESULT pass=26 fail=0 skip=10 exit=0`，OpenGL 共享 `glctx`、`glbuf`、`gltex`、`glsync`、`glreject` 五项都 `PASS`；跳过的是 D3D10 一类与本切片不运行的项 |

## 判据汇总

本表列出本模块的源码范围与开发板判据切片：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module CMP-FEAT-GLSH[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

本模块自己的代码是 rusticl 的 GL 三个文件；README 的"代码位置"表里其余几个文件（`core/memory.rs`、`core/context.rs`、`api/memory.rs`、`api/context.rs`、`core/device.rs`、`core/platform.rs`、`mesa/pipe/screen.rs`）另装着 D3D9、D3D10、D3D11 与外部内存的代码，别的模块改动会让本模块的读数变旧，因此不写进 `源码` 行。判据文件的 `Paths` 照"代码位置"表列全，改动这些文件时切片同样入选。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/rusticl/rusticl_wgl.h`、`mesa:src/gallium/frontends/rusticl/rusticl_wgl.c`、`mesa:src/gallium/frontends/rusticl/core/gl.rs` | — |
| `gl` | 切片 | `CMP-FEAT-GLSH:clinterop-gl` | — |
| `gl-sys` | 切片 | `CMP-FEAT-GLSH:clinterop-gl-sys` | — |

表里没有 `L2` 行。主机单测是 mesa 套件 `rusticl` 里的 `rusticl_wgl`（属性组合与 `MESA_GLINTEROP_*` 到 OpenCL 错误码的换算）与 `rusticl_wgl_sync`（`GLsync` 等待结果的处理），只在打开 rusticl 的构建目录（OpenCL 档）里编，见 `src/gallium/frontends/rusticl/meson.build`；运行 `meson test -C <OpenCL 档的 x64 构建目录> rusticl_wgl rusticl_wgl_sync`。`L2` 命令的占位符只有 `{root}`、`{mesa-src}` 与 `{mesa-build-x64}`，后者是当前工作树的 D3D12 档构建目录，推不出 OpenCL 档的目录，跑不了的一项不写成行。
