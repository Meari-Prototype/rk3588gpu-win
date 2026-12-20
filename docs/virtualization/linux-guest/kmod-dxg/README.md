---
id: VRT-LNX-DXG
title: kmod dxg 后端
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_abi.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_abi_dev.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_abi_alloc.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_abi_sync.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_dxcore.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_priv.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
  - mesa:src/panfrost/lib/kmod/meson.build
  - mesa:meson.build
  - mesa:meson.options
---
# kmod dxg 后端

上级：[Linux 来宾](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本小模块把 [kmod Windows 后端](../../../umd-common/kmod-win/README.md)的内核调用移植到 Linux 来宾。设备、分配、GPU 地址、提交与同步的实现不变，只换传输层：Linux 上经 `libdxcore.so` 调同一组 `D3DKMT*` 入口。

## 职责

- 提供 Linux 上可编的 `pan_kmod` 后端，实现 18 个 `pan_kmod_ops` 入口，20 个槽中 `bo_import` 与 `bo_export` 不挂（`pan_wddm_kmod.c` 的 `pan_wddm_kmod_ops`）。
- 在 WSL 里枚举适配器、打开适配器、建设备，用 `QKGR` 应答头认出本驱动。
- 保留 Windows 后端的结构填法、错误码折算、拒绝日志与重试规则。
- 让 PanVK 在没有 DRM 节点的来宾里枚举到物理设备。

## 边界

- 不装包、不下载、不改 WSL 配置、不操作开发板。
- 不改宿主驱动与 Windows 路径上的行为：同一份源码在 Windows 上编出的代码逐字节不变。
- 不负责 ICD 清单与驱动包，归 [PanVK 的 Linux 构建与打包](../panvk-linux/README.md)。
- 不实现 D3D 用户态驱动的回调传输：来宾里只有 PanVK，回调传输的源文件不编。

## 代码位置

| 文件 | 作用 |
|---|---|
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi.h`（新建） | 按 Windows SDK 头声明用到的 `D3DKMT_*`/`D3DDDI_*` 结构与类型，带 `_Static_assert` |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi_dev.h`（新建） | 适配器与设备结构：枚举、按 LUID 打开、建设备与拆设备、查询适配器信息 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi_alloc.h`（新建） | 分配、锁、GPU 地址、驻留、分页队列与按 NT 句柄打开的结构 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi_sync.h`（新建） | 同步对象、上下文、Escape 与提交的结构 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_xport_dxcore.c`（新建） | Linux 的 KMT 传输：`dlopen`/`dlsym` 取 `libdxcore.so` 的入口，逐项转发 |
| `pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c`、`pan_wddm_fence.c`、`pan_wddm_kmod_priv.h`、`pan_wddm_xport.h`、`pan_wddm_kmod.h` | 现有实现，只把 `_WIN32` 条件与 Windows 头换成新宏与新类型头 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/meson.build` | 加一个编译档，Linux 来宾编上述文件 |
| `mesa/src/mesa-26.0.8/meson.build`、`meson.options` | 加"Linux 来宾"选项，控制后端选择、`dep_libdrm` 与 `HAVE_LIBDRM` |

## 依赖

- 运行环境：WSL 2 的来宾，`/dev/dxg` 与 `/usr/lib/wsl/lib/libdxcore.so` 由 WSL 提供。
- 编译环境：`gcc` 与 `aarch64-linux-gnu-gcc`，只用到 C 标准库与 `-ldl`；不要 libdrm 开发包。
- 依赖上游：Windows 后端的实现与 `driver/rk3588gpu_wddm.h`、`driver/rk3588gpu_uapi.h` 两个契约头（纯 C，Linux 上可直接包含）。
- 被依赖：[PanVK 的 Linux 构建与打包](../panvk-linux/README.md)用它编出 `libvulkan_panfrost.so`；[OpenGL（zink）](../zink/README.md)经 PanVK 间接用它。

## 本目录的其他文件

- [design.md](design.md)：路线选择、传输表逐项映射、Linux 上的编译条件、PanVK 的设备枚举与同步类型。
- [reference.md](reference.md)：ABI 头文件的生效范围、后端宏的判断规则、类型宽度与结构布局。
- [testing.md](testing.md)：Linux 档单文件编译的自测命令与判据、单元测试与开发板测试的位置。
