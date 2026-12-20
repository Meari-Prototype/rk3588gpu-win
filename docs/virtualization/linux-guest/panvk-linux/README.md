---
id: VRT-LNX-PANVK
title: PanVK 的 Linux 构建与打包
paths:
  - mesa/cross/linux-aarch64-gnu.txt
  - tools/wsl/build-panvk-linux.ps1
  - driver/rk3588gpu.inf
  - tools/build.ps1
  - tools/wsl/install-panvk-linux.ps1
  - tools/wsl/vkcompute-linux.c
---
# PanVK 的 Linux 构建与打包

上级：[Linux 来宾](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本小模块在电脑的 WSL 里交叉编出 aarch64 版的 PanVK，生成 Linux 的 ICD 清单，把 `.so` 与清单放进驱动包，并在板上把它们装进来宾。另编一个来宾里用的最小计算程序，供在开发板上核对。

## 职责

- 写 meson 交叉文件与构建脚本，用 `aarch64-linux-gnu-gcc` 编 `libvulkan_panfrost.so`。
- 关掉 Linux 来宾用不到的组件，避免下载用不到的源码包。
- 生成并改写 ICD 清单，`library_path` 指向来宾里的绝对路径。
- 在驱动包里增加 Linux 侧的 `.so` 与清单，并在板上用安装脚本把文件装进来宾。
- 编一个来宾里用的最小计算程序：建实例、取设备、建缓冲、提交一笔计算并读回。

## 边界

- 不改 PanVK 与 kmod 后端的代码，那是 [kmod dxg 后端](../kmod-dxg/README.md)的事。
- 不在板上装 WSL、不改可选组件，步骤写在[中模块的总体介绍](../README.md)。
- 不用 Windows 的 DLL 与 WGL 产物代替 Linux 的 `.so`：两者二进制格式不同。
- 不把 Linux 的 `.so` 注册成 Windows 驱动文件，它只是驱动包里的载荷。

## 代码位置

| 文件 | 作用 |
|---|---|
| `mesa/cross/linux-aarch64-gnu.txt`（新建） | meson 交叉文件：`system=linux`、`cpu_family=aarch64`、交叉编译器、不运行目标程序 |
| `tools/wsl/build-panvk-linux.ps1`（新建） | 在电脑的 WSL 里运行 meson 与 ninja，产出 `.so`、ICD 清单与计算程序 |
| `driver/rk3588gpu.inf` | 把 Linux 的 `.so` 与清单加到源文件表与拷贝表（只作载荷进驱动库目录，不登记注册值） |
| `tools/build.ps1` | 组包时把 `out/linux-aarch64/` 的 `.so` 与清单收进 `wddm\`，清单改名为 `panfrost_icd.linux.aarch64.json`；缺件即停。另把安装脚本与 `out/linux-aarch64/tests/vkcompute-linux` 收到包根 |
| `tools/wsl/install-panvk-linux.ps1`（新建） | 在板上把 `.so` 与清单装进来宾的发行版；随驱动包放在包根 |
| `tools/wsl/vkcompute-linux.c`（新建） | 来宾里的最小计算程序，编到 `out/linux-aarch64/tests/vkcompute-linux`，随驱动包放在包根 |

## 依赖

- 电脑的 WSL：`aarch64-linux-gnu-gcc`、meson 1.4 以上、ninja、Python 的 mako 与 yaml。
- 源码：`mesa/src/mesa-26.0.8`（同一棵源码树，含 kmod 后端的改动）。
- 被依赖：板上的[WSL 与 /dev/dxg 探针](../wsl-probe/README.md)先确认 GPU 可见；[OpenGL（zink）](../zink/README.md)用这里的产物。

## 本目录的其他文件

- [design.md](design.md)：交叉构建的做法、要装的包与大小、依赖库的取舍、ICD 的查找与打包、板上安装顺序。
- [testing.md](testing.md)：x86_64 与 aarch64 来宾档的构建命令与结果、来宾里的计算程序、安装脚本的 DryRun、Windows 三架构的核对、gcc 下的缺原型检查。
