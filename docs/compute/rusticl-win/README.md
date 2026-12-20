---
id: CMP-RCL
title: rusticl Windows 移植
paths: []
---
# rusticl Windows 移植

把 mesa 的 rusticl OpenCL 前端从 Linux 移植到 Windows，在 Mali-G610 上产出一个能加载的 ICD。这里写 5 个小模块怎样配合、共用哪些数据、边界在哪里。

## 五个小模块怎样配合

1. [POSIX 收口](posix/README.md)（CMP-RCL-POSIX）处理 rusticl 从 Linux 引入的 POSIX 设施，把 Rust 部分改成能在 MSVC 目标上编译和链接，产出静态库 `librusticl.a`。
2. [设备探测](device-probe/README.md)（CMP-RCL-PROBE）给 pipe-loader 加一个 WDDM 后端，按 LUID 枚举本驱动的适配器，建 kmod 设备与 panfrost 屏。
3. [panfrost 计算能力](panfrost-caps/README.md)（CMP-RCL-PCAPS）给出建屏时填进 `pipe_compute_caps` 的工作组上限，与 Vulkan 驱动报值对齐。
4. [目标库与导出](target/README.md)（CMP-RCL-TGT）把上三步的产物链成 `RusticlOpenCL.dll`，定导出表、版本资源与文件名。
5. [上游修复回移](backports/README.md)（CMP-RCL-BPORT）把 mesa 26.0.8 到 26.2 之间 rusticl 与 panfrost 的修复回移进来。

## 共用什么

| 共用 | 内容 | 写在哪 |
|---|---|---|
| 一个 `pipe_loader_device` | 设备探测建的每项设备，rusticl 按驱动名取用 | [设备探测 › 探测流程](device-probe/design.md#探测流程) |
| kmod 设备与 panfrost 屏 | 设备探测建屏、panfrost 计算能力填上限、目标库链接 winsys 都围绕这两样 | [设备探测 › 建屏流程](device-probe/design.md#建屏流程) |
| `librusticl.a` 与 winsys 库 | 目标库的 DLL 目标 `link_whole` 静态库、`link_with` winsys | [目标库与导出 › 代码位置](target/README.md#代码位置) |
| CLC 归属 | `idep_mesaclc` 只在 DLL 目标里包含一次，Rust 静态库不含 | [POSIX 收口 › 构建期接线](posix/design.md#构建期接线) |
| 三个 ICD 导出名 | 导出表与其它平台的版本脚本导出同样三个名字 | [目标库与导出 › 导出表](target/design.md#导出表) |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 两档 meson 参数、工具链与产物拷贝 | [构建档](../opencl-build/profile/README.md)（CMP-BLD-PROF）与[工具链](../opencl-build/toolchain/README.md)（CMP-BLD-TOOL） |
| ICD 注册进系统、x64 与 x86 多架构、打包 | [OpenCL 注册与多架构](../opencl-reg/README.md)（CMP-REG） |
| 设备的识别与 D3DKMT 细节、屏内部的能力与资源 | GPU 内核驱动的用户态后端与 gallium panfrost，见 [kmod Windows 后端](../../umd-common/kmod-win/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [POSIX 收口](posix/README.md)（`CMP-RCL-POSIX`）：dlfcn 垫片；关掉 GL 共享与栅栏 fd；系统级 SVM 不报。
- [设备探测](device-probe/README.md)（`CMP-RCL-PROBE`）：pipe-loader 的 WDDM 设备：按 LUID 建 kmod 设备与 panfrost 屏。
- [目标库与导出](target/README.md)（`CMP-RCL-TGT`）：RusticlOpenCL.dll 的导出表与版本资源。
- [panfrost 计算能力](panfrost-caps/README.md)（`CMP-RCL-PCAPS`）：每组 1024 线程与共享内存，与 Vulkan 驱动报的上限对齐。
- [上游修复回移](backports/README.md)（`CMP-RCL-BPORT`）：mesa 26.0.8 到 26.2 之间 rusticl 与 panfrost 的修复。
- [磁盘着色器缓存](disk-cache/README.md)（`CMP-RCL-DCACH`）：rusticl 经 mesa 磁盘缓存保存编译结果：OpenCL 建屏后打开屏的磁盘缓存，构建档打开 shader-cache 与 zlib；缓存的 Windows 一层归磁盘着色器缓存模块。
<!-- docs-tree:end -->
