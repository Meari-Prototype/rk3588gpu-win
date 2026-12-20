---
id: VRT-LNX-ZINK
title: OpenGL（zink）
paths:
  - tools/wsl/glprobe-linux.c
  - tools/wsl/build-panvk-linux.ps1
  - tools/wsl/install-panvk-linux.ps1
  - mesa/winshim/include/xf86drm.h
---
# OpenGL（zink）

上级：[Linux 来宾](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本小模块让 OpenGL ES 运行在 Linux 版 PanVK 上：zink 把 OpenGL 调用翻成 Vulkan 调用，Vulkan 一侧就是本项目的 PanVK。本模块写构建选项、mesa 构建条件里为来宾所做的调整、GL 探针 `glprobe-linux` 与验证方法。

## 职责

- 写出让 zink 用上本 GPU 的构建选项与环境变量。
- 提供 GL 探针 `tools/wsl/glprobe-linux.c`：建 OpenGL ES 2 上下文，离屏画一个三角形并核对像素。
- 写出验证顺序：先确认 PanVK 能用，再确认 zink 装上并画对。

## 边界

- 不改 zink 与 PanVK 的驱动逻辑。zink 是上游 mesa 的 gallium 驱动，PanVK 的改动归 [kmod dxg 后端](../kmod-dxg/README.md)。
- 不影响 Windows 的 OpenGL：Windows 上的 `libgallium_wgl.dll` 是另一条通路，与本模块无关。
- 来宾没有 X 或 Wayland，不提供窗口系统；只用 EGL 的 surfaceless 平台。
- 不出画面：探针画在 64×64 的离屏帧缓冲上，只读回像素，屏幕上不显示任何内容，因此没有闪烁风险。以后若加窗口验证，按[测试画面的防闪烁规则](../../../testing/display-safety.md)执行。

## 需要的组件

| 组件 | 作用 | 来源 |
|---|---|---|
| zink（gallium 驱动） | 把 OpenGL 调用翻成 Vulkan | 与 PanVK 同一档构建，`-Dgallium-drivers=zink`，编进 `libgallium-<mesa 版本>.so` |
| `libEGL.so.1` | EGL 入口，带 surfaceless 平台 | 同一档构建，`-Degl=enabled -Dglvnd=disabled`：来宾不装 libglvnd，产物自带 EGL |
| `libGLESv2.so.2` | OpenGL ES 2 入口 | 同一档构建，`-Dgles2=enabled` |
| Linux 的 Vulkan 加载器 | zink 打开它，再经它找 ICD | 发行版的 `libvulkan.so.1`；开发板的来宾里已装 |
| PanVK 与它的 ICD 清单 | zink 用的 Vulkan 驱动 | [PanVK 的 Linux 构建与打包](../panvk-linux/README.md) |
| `glprobe-linux` | 主验证：打印 EGL 与 GL 的厂商、版本与渲染器，画三角形并核对像素 | 本项目，`tools/wsl/glprobe-linux.c`，与 PanVK 同一套交叉工具链编出 |
| `eglinfo` | 可选：另一份 EGL 与 OpenGL 信息 | 包 `mesa-utils-extra`，来宾里缺省没有，要另外下载 |

三件 GL 库都按 SONAME 命名。`libEGL.so.1` 与 `libGLESv2.so.2` 依赖 `libgallium-<mesa 版本>.so`；来宾里三件放在 `/usr/lib/rk3588gpu-gl/`（本项目自己的目录，不覆盖发行版的文件），运行时由 `LD_LIBRARY_PATH` 让动态链接器找到它们。zink 打开 Vulkan 加载器时用名字 `libvulkan.so.1` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/zink/zink_screen.c:78]`。

## 构建

PanVK 与 zink 合成一档，由 `tools/wsl/build-panvk-linux.ps1` 构建，选项见 [PanVK 的 Linux 构建与打包的设计](../panvk-linux/design.md)的"构建"一节。相对只编 PanVK 的选项，差别是：

```
-Dgallium-drivers=zink -Dopengl=true -Degl=enabled -Dgles2=enabled -Dglvnd=disabled
```

`-Dplatforms=` 保持为空：surfaceless 不是 `platforms` 的合法取值，打开 EGL 时 mesa 自动加入 surfaceless 平台，运行时用 `EGL_PLATFORM` 选。

本项目的 mesa 树为无 DRM 的来宾档调整了三处构建条件（上游默认 Linux 有 KMS/DRM）：

| 位置 | 调整 | 原因 |
|---|---|---|
| 顶层 `meson.build` 的 `with_dri` | 来宾档也成立 | EGL 的 surfaceless 平台要 DRI 驱动框架（`egl_dri2` 与 gallium 的 dri 目标）；来宾档没有 DRM，原条件不成立，EGL 在配置阶段就被判为不可用 |
| 顶层 `meson.build` 的 `with_gallium_kmsro` | 来宾档不成立 | kmsro 的 winsys 要 `xf86drm.h`，来宾没有 libdrm |
| `src/gallium/frontends/dri/meson.build` | 来宾档也编 `dri2.c` | `dri_util.c`、`drisw.c` 与 `kopper.c` 引用其中的函数；用 libdrm 的部分已由 `HAVE_LIBDRM` 守卫，来宾档不定义它 |

产物在 `out\linux-aarch64\gl\`：`libEGL.so.1`、`libGLESv2.so.2`、`libgallium-<mesa 版本>.so`，已 strip，机器类型为 AArch64；探针在 `out\linux-aarch64\tests\glprobe-linux`。

驱动包的 wddm 一份带上这四件，INF 只把它们当普通文件放进驱动库目录（Windows 不加载它们）。INF 的文件清单写死了 `libgallium-<mesa 版本>.so` 的文件名：换 mesa 版本时要同时改 `driver/rk3588gpu.inf` 里注释带 `Linux guest GL payload` 的那几行，否则 `tools/build.ps1` 核对文件名不符就停。

## 安装

`tools/wsl/install-panvk-linux.ps1` 装 PanVK 时可一并装 GL：

- `-WithGl`：从驱动库目录取四件，开发板上用这一种。
- `-GlDir <宿主目录>`：从宿主目录取，例如电脑上的 `out\linux-aarch64\gl`；探针先找该目录，再找 `..\tests\`。

装后的位置：三件 GL 库在 `/usr/lib/rk3588gpu-gl/`（权限 644），探针是 `/usr/local/bin/glprobe-linux`（权限 755）。

## 验证

按顺序做，前一步不过就不看后一步。

1. 确认 PanVK 能用：

   ```
   VK_DRIVER_FILES=/usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json vkcompute-linux
   ```

   结果：末行 `RESULT … pass=256 fail=0`。

2. 用 GL 探针确认 zink 装上并画对：

   ```
   VK_DRIVER_FILES=/usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json \
   LD_LIBRARY_PATH=/usr/lib/rk3588gpu-gl EGL_PLATFORM=surfaceless GALLIUM_DRIVER=zink \
   glprobe-linux /usr/lib/rk3588gpu-gl
   ```

   四个环境变量缺一不可：

   | 变量 | 作用 |
   |---|---|
   | `VK_DRIVER_FILES` | 让 Vulkan 加载器只用本项目的 PanVK 清单 |
   | `LD_LIBRARY_PATH` | 让动态链接器找到 `libgallium-<mesa 版本>.so`（两个 GL 库依赖它，自身不带可用的搜索路径） |
   | `EGL_PLATFORM=surfaceless` | 选 surfaceless 平台；来宾没有窗口系统 |
   | `GALLIUM_DRIVER=zink` | 让软件探测这一步建 zink 屏幕 |

   结果：`INFO GL_RENDERER=` 一行含 `zink Vulkan` 与本 GPU 的名字（形如 `Mali-G610 MC4`），格式是 `zink Vulkan <版本>(<设备名> (<驱动名>))` `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/zink/zink_screen.c:182]`；5 行 `PIXEL … ok`；末行 `RESULT pass=5 fail=0`，退出码 0。

3. 可选：装上 `mesa-utils-extra` 后，用同一组环境变量运行 `eglinfo -B`，渲染器一行与第 2 步相同。

### 为什么要 `GALLIUM_DRIVER=zink`

来宾没有 `/dev/dri`。EGL 先按硬件设备探测 surfaceless 平台，找不到设备就失败；`eglInitialize` 随即以软件方式重试 `[参考: mesa/src/mesa-26.0.8/src/egl/main/eglapi.c:697-711]`。软件方式的驱动名是 swrast `[参考: mesa/src/mesa-26.0.8/src/egl/drivers/dri2/platform_surfaceless.c:343、:394]`，屏幕由 `sw_screen_create_vk` 建，第一个候选取 `GALLIUM_DRIVER` 环境变量，取值为 `zink` 时建 zink 屏幕 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/target-helpers/sw_helper.h:61、:77]`。

单独设 `MESA_LOADER_DRIVER_OVERRIDE=zink` 不起作用：EGL 读到它后只在硬件探测这一步用 `[参考: mesa/src/mesa-26.0.8/src/egl/main/eglapi.c:686]`，硬件探测失败后转入软件方式前又把它清掉 `[参考: mesa/src/mesa-26.0.8/src/egl/main/eglapi.c:707]`，而这一档没有编 llvmpipe 与 softpipe，软件方式没有可用的驱动，`eglInitialize` 报 `EGL_NOT_INITIALIZED`。

### 探针的输出

| 行 | 含义 |
|---|---|
| `INFO egl_client_extensions=…` | 客户端扩展，应含 `EGL_MESA_platform_surfaceless` |
| `INFO EGL_VENDOR=…`、`INFO EGL_VERSION=…` | EGL 的厂商与版本 |
| `INFO GL_VENDOR=…`、`INFO GL_RENDERER=…`、`INFO GL_VERSION=…` | OpenGL ES 的厂商、渲染器与版本 |
| `PIXEL region=<clear 或 triangle> x=… y=… rgba=… ok` | 一处像素核对通过 |
| `MISMATCH region=… x=… y=… got=… expect=…` | 一处像素不符 |
| `FAIL step=<步骤> <字段>=<取值>` | 某一步失败，例如 `FAIL step=eglInitialize egl_error=0x3001`（`EGL_NOT_INITIALIZED`） |
| `RESULT pass=<n> fail=<m>` | 末行；`pass` 是通过的像素核对数（共 5 处），`fail` 是失败的像素核对与失败的步骤数 |

探针清色为蓝（0,0,255,255），三角形为绿（0,255,0,255），三角形覆盖帧缓冲中央；核对三个角落的清色与三角形内的两处。每个通道允许差 2。

### 失败时的查法

- 第 1 步不过：回 [PanVK 的 Linux 构建与打包](../panvk-linux/README.md)与 [WSL 与 /dev/dxg 探针](../wsl-probe/README.md)。
- `FAIL step=dlopen-egl`：`dlerror` 写出缺哪个库；多半是 `LD_LIBRARY_PATH` 没指 `/usr/lib/rk3588gpu-gl`。
- `FAIL step=eglInitialize egl_error=0x3001`：先查 `GALLIUM_DRIVER=zink` 与 `EGL_PLATFORM=surfaceless` 是否都设了；都设了时用 `EGL_LOG_LEVEL=debug` 与 `MESA_DEBUG=1` 再运行，看 zink 打开 Vulkan 加载器与选设备的日志。
- 进程中止，标准错误有 `driQueryOptionb: Assertion 'cache->info[i].name != NULL' failed`：建屏时按名字查了一个没有登记的驱动配置项 `[参考: mesa/src/mesa-26.0.8/src/util/xmlconfig.c:1320]`。配置项要先登记（`driParseOptionInfo`）才能查；每个设备登记的是 gallium 公共的一组加上设备的 `get_driconf` 给出的一组（`src/gallium/auxiliary/pipe-loader/pipe_loader.c` 的 `pipe_loader_load_options`）。本项目的做法是：软件设备在 `GALLIUM_DRIVER=zink` 时给出 zink 的一组（`pipe_loader_sw.c` 的 `pipe_loader_sw_get_driconf`），zink 建屏时查的三项 `dual_color_blend_by_location`、`zink_emulate_point_smooth`、`zink_shader_object_enable` 都在其中（`src/gallium/drivers/zink/driinfo_zink.h`）。再出现这条断言时，先确认三件 GL 库与探针出自同一次构建；再在 `zink_screen.c` 的 `zink_internal_create_screen` 与 `src/gallium/frontends/dri/` 里找 `driQueryOption*` 查的名字，逐个核对是否在 `driinfo_zink.h` 或 `src/gallium/auxiliary/pipe-loader/driinfo_gallium.h` 里。探针的标准输出不缓冲，中止前打印的行都会留下，可据此判断中止发生在哪一步之后。
