---
id: UMC-CC-DISK
title: 磁盘着色器缓存
paths:
  - mesa:src/util/disk_cache.c
  - mesa:src/util/disk_cache.h
  - mesa:src/util/disk_cache_os.c
  - mesa:src/util/disk_cache_os.h
  - mesa:src/util/mesa_cache_db.c
  - mesa:src/util/mesa_cache_db.h
  - mesa:src/util/mesa_cache_db_multipart.c
  - mesa:src/util/mesa_cache_db_multipart.h
  - mesa:src/util/mesa_cache_db_win32.c
  - mesa:src/util/mesa_cache_db_win32.h
  - mesa:src/util/tests/cache_test.cpp
  - mesa:src/util/tests/mesa_cache_db_test.cpp
  - mesa:src/gallium/drivers/panfrost/pan_disk_cache.c
  - mesa:src/gallium/drivers/panfrost/pan_public.h
  - mesa:src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.c
  - mesa:src/gallium/drivers/panfrost/pan_shader_cache.h
  - mesa:src/gallium/targets/d3d10umd/d3d10_panfrost.c
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_cache_uuid.h
  - mesa:src/panfrost/vulkan/panvk_shader_compile_env.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/gallium/drivers/zink/zink_screen.c
  - mesa/build.ps1
  - mesa/x4-panfrost.ps1
  - mesa/build-opencl.ps1
  - mesa/tools/zlib-packagecache.ps1
---
# 磁盘着色器缓存

在 Windows 上把 mesa 的磁盘着色器缓存用于 D3D9、Vulkan、OpenGL 与 OpenCL：存放目录、大小上限、按驱动版本失效。

## 职责

- 负责：mesa 磁盘缓存在 Windows 上的操作系统一层：缓存目录、索引文件的映射、数据库后端的文件操作（打开、建议锁、截断、删除、建目录）。
- 负责：三处接入——D3D9 与 OpenCL 的 gallium panfrost 屏、Vulkan 的 PanVK 物理设备与 OpenGL 的 zink 屏：打开时机与驱动标识串。OpenCL 一侧三个缓存的关系见 [rusticl 的磁盘着色器缓存](../../../compute/rusticl-win/disk-cache/README.md)（`CMP-RCL-DCACH`）。
- 负责：换驱动包后旧条目一律不命中。三处驱动的标识串在 Windows 上计入模块文件的最后写入时间；PanVK 的 `pipelineCacheUUID` 与 `shaderBinaryUUID` 同样计入，`driverUUID` 不变。
- 不负责：D3D10/11 与 D3D12 的运行时缓存（系统组件 D3DSCache 管存放、上限与清理），见 [D3D11 运行时着色器缓存](../../../d3d11/optional/shader-cache/README.md)（`D11-OPT-CACHE`）与 [D3D12 着色器缓存回调](../../../d3d12/cache/shader-cache/README.md)（`D12-CACH-SHC`）。这两种驱动的设备不打开本模块的缓存。
- 不负责：应用自己管理的 `VkPipelineCache` 与 `vkGetPipelineCacheData` 取出的数据，归 Vulkan 运行时与 PanVK 的着色器二进制序列化。
- 不负责：磁盘清理的处理程序。系统的"D3D Shader Cache"处理程序只清 D3DSCache 自己的目录；本模块的缓存有大小上限，用户可以直接删除目录。
- 不负责：zlib 的取得与打包，归 [安装与发布 › 驱动包构建](../../../install/package/build/README.md)（`INS-PKG-BUILD`）。

## 各 API 用哪一种

| API | 缓存 | 打开位置 |
|---|---|---|
| D3D9 | mesa 磁盘缓存 | `D3D9Adapter.cpp` 的 `CreateDevice` 建屏时传 `open_disk_cache = true`，`d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen` 在建出 panfrost 屏之后、`debug_screen_wrap` 之前调 `panfrost_screen_open_disk_cache` |
| Vulkan | 应用缓存仍是 `VkPipelineCache`；驱动的隐式缓存是 mesa 磁盘缓存 | `panvk_physical_device.c` 的 `init_shader_caches` |
| OpenGL（zink） | mesa 磁盘缓存 | `zink_screen.c` 的 `disk_cache_init` |
| OpenCL（rusticl） | mesa 磁盘缓存（屏的缓存，另有 rusticl 自己的缓存） | `pipe_loader_wddm.c` 的 `wddm_create_screen` 在建出 panfrost 屏之后调 `panfrost_screen_open_disk_cache` |
| D3D10/11 | 运行时缓存（缓存会话与四个回调） | 不打开本模块的缓存 |
| D3D12 | 运行时缓存（扩展特性表） | 内部物理设备置 `skip_disk_cache`，不打开 |

## 代码位置

mesa 源码路径相对 mesa 源码树。

| 文件 | 内容 |
|---|---|
| `src/util/disk_cache.c`、`disk_cache.h` | 缓存对象、驱动键、写队列、类型选择、统计 |
| `src/util/disk_cache_os.c`、`disk_cache_os.h` | Windows 的目录次序与换根、索引文件映射、原因计数；多文件与单文件类型在 Windows 上为空实现 |
| `src/util/mesa_cache_db.c`、`mesa_cache_db.h` | 数据库后端的索引、条目、淘汰与压缩 |
| `src/util/mesa_cache_db_multipart.c`、`mesa_cache_db_multipart.h` | 分片：按空间选分片写，读时先查最近命中的分片，未命中再依次查其余分片 |
| `src/util/mesa_cache_db_win32.c`、`mesa_cache_db_win32.h` | Windows 的打开、建议锁、截断、删除、建目录与分片上限 |
| `src/util/tests/cache_test.cpp`、`src/util/tests/mesa_cache_db_test.cpp` | 单测 |
| `src/gallium/drivers/panfrost/pan_disk_cache.c` | gallium panfrost 的标识串、打开入口 `panfrost_screen_open_disk_cache` |
| `src/gallium/drivers/panfrost/pan_public.h` | `panfrost_screen_open_disk_cache` 的声明，d3d10umd target 与 pipe-loader 共用 |
| `src/gallium/auxiliary/pipe-loader/pipe_loader_wddm.c` | OpenCL 的打开处 |
| `src/gallium/drivers/panfrost/pan_shader_cache.h` | 驱动标识串的纯函数 `panfrost_shader_cache_driver_key` |
| `src/gallium/targets/d3d10umd/d3d10_panfrost.c` | D3D9 的打开处（建屏函数按 `open_disk_cache` 打开） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp` | D3D9 建屏时要求打开（`open_disk_cache = true`） |
| `src/panfrost/vulkan/panvk_physical_device.c` | PanVK 的驱动标识串与 `init_shader_caches` |
| `src/panfrost/vulkan/panvk_cache_uuid.h` | 把模块标识计入 `pipelineCacheUUID` 与 `shaderBinaryUUID` 的纯函数 |
| `src/panfrost/vulkan/panvk_shader_compile_env.h` | 编译环境：由物理设备与进程决定的各项（含 `subgroupSupportedStages`）进两个 UUID 的散列 |
| `src/panfrost/vulkan/panvk_d3d12_device.c` | D3D12 的内部物理设备置 `skip_disk_cache` |
| `src/gallium/drivers/zink/zink_screen.c` | zink 屏的标识与打开 |
| `mesa/build.ps1`、`mesa/x4-panfrost.ps1`、`mesa/build-opencl.ps1` | 构建参数；目录里存的选项与本次要求不同时运行 `meson configure` |
| `mesa/tools/zlib-packagecache.ps1` | 核对 zlib 源码包与补丁在源码树的 `subprojects\packagecache` 里 |

做法与理由见 [design.md](design.md)。Windows 与系统组件的规则见 [platform.md](platform.md)。开关、目录布局与日志行见 [reference.md](reference.md)。单测与开发板判据见 [testing.md](testing.md)。

## 本目录的文件

- [design.md](design.md)：缓存类型、目录次序与换根、路径编码、建议锁、分片上限、索引文件、三处驱动的标识与打开时机、失败处理、设计选择。
- [platform.md](platform.md)：Windows 的 D3DSCache、强制锁与文件映射、已知文件夹、驱动包隔离规则，以及其他厂商与开源实现的目录做法。
- [reference.md](reference.md)：五个环境变量、目录与文件布局、原因行与统计行。
- [testing.md](testing.md)：单测组与命令、开发板判据、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[管线与绘制](../../../d3d-umd/pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[DXIL 着色器与计算管线](../../../d3d12/shaders/README.md)（`D12-DXIL`）、[着色器翻译](../../../d3d9/shaders/README.md)（`D9-SHD`）、[Vulkan 命令执行](../../../vulkan/commands/README.md)（`VK-CMD`）
<!-- docs-tree:deps:end -->
