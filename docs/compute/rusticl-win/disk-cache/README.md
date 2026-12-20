---
id: CMP-RCL-DCACH
title: 磁盘着色器缓存
paths:
  - mesa:src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_public.h
  - mesa:src/gallium/drivers/panfrost/pan_disk_cache.c
  - mesa:src/gallium/frontends/rusticl/core/program.rs
  - mesa:src/gallium/frontends/rusticl/core/kernel.rs
  - mesa/build-opencl.ps1
---
# 磁盘着色器缓存

rusticl 经 mesa 磁盘缓存保存编译结果，依赖磁盘着色器缓存的 Windows 一层。

OpenCL 程序第二次运行同一个内核时，SPIR-V、NIR 与 Mali 二进制都从磁盘缓存取出，不再编译。缓存的 Windows 一层（目录、索引文件、建议锁、大小上限、按驱动版本失效）归[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/README.md)（`UMC-CC-DISK`），本模块只写 OpenCL 一侧在什么时候打开哪几个缓存。

## 职责

- 负责：OpenCL 建出 gallium panfrost 屏之后打开屏的磁盘缓存。打开处在 pipe-loader 的 WDDM 后端，见 [design.md](design.md) 的"打开时机"。
- 负责：OpenCL 一个进程里的三个缓存（rusticl 自己的缓存、屏的缓存、x64 自测档 llvmpipe 的缓存）的关系：各自存什么、怎样在同一目录里互不相撞。
- 负责：OpenCL 构建档打开 `shader-cache` 与 `zlib` 两个 meson 选项。参数写在 `mesa/build-opencl.ps1`，取值理由见 [构建档的设计](../../opencl-build/profile/design.md)。
- 不负责：缓存目录、索引文件、加锁、大小上限与驱动标识串的算法，归[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/README.md)（`UMC-CC-DISK`）。
- 不负责：设备探测与建屏本身，归[设备探测](../device-probe/README.md)（`CMP-RCL-PROBE`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.c` | `wddm_create_screen` 在 `panfrost_wddm_screen_create` 成功之后、`debug_screen_wrap` 之前调 `panfrost_screen_open_disk_cache` |
| `src/gallium/drivers/panfrost/pan_public.h` | `panfrost_screen_open_disk_cache` 的声明（前端与 pipe-loader 共用） |
| `src/gallium/drivers/panfrost/pan_disk_cache.c` | `panfrost_screen_open_disk_cache`：已打开时不重复打开；打不开时写一次原因 |
| `src/gallium/frontends/rusticl/core/program.rs` | rusticl 自己的缓存 `get_disk_cache`（名字 `rusticl`） |
| `src/gallium/frontends/rusticl/core/kernel.rs` | `convert_spirv_to_nir` 经 `dev.screen().shader_cache()` 用屏的缓存 |
| `mesa/build-opencl.ps1`（`rk3588gpu-win` 仓库） | 四档的 `-Dshader-cache=enabled`、`-Dzlib=enabled`，zlib 源码包核对，已有构建目录的改值 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[OpenCL 构建](../../opencl-build/README.md)（`CMP-BLD`）、[kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）
被依赖：[AI 推理验证](../../ai-inference/README.md)（`CMP-AI`）、[OpenCL 注册与多架构](../../opencl-reg/README.md)（`CMP-REG`）、[OpenCL 测试与一致性](../../opencl-testing/README.md)（`CMP-CTS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：打开时机、三个缓存的关系与互不相撞的依据、ICD 加载器与进程退出时的写队列、设计选择。
- [testing.md](testing.md)：电脑上的自测、开发板判据与验证记录（本模块没有主机单测）。
