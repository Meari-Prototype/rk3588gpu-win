---
id: D12-CACH-PLUG
title: 离线编译插件
paths:
  - mesa:src/panfrost/d3d12/plugin/d3d12_plugin.c
  - mesa:src/panfrost/d3d12/plugin/d3d12_plugin_caps.c
  - mesa:src/panfrost/d3d12/plugin/d3d12_plugin_compile.c
  - mesa:src/panfrost/d3d12/plugin/d3d12_plugin.h
  - mesa:src/panfrost/d3d12/plugin/d3d12_plugin_ddi.h
  - mesa:src/panfrost/d3d12/rk3588gpu_d3d12plugin.def.in
  - mesa:src/panfrost/d3d12/rk3588gpu_d3d12plugin.rc.in
  - mesa:src/panfrost/d3d12/d3d12_compile_device.c
  - mesa:src/panfrost/d3d12/d3d12_asd.c
  - mesa:src/panfrost/d3d12/d3d12_asd_ddi.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_offline.c
  - mesa:src/panfrost/d3d12/tests/d3d12_plugin_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_plugin_e2e_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_compiler_rt.c
  - mesa/build.ps1
---
# 离线编译插件

不依赖适配器的编译插件 DLL，供安装时或云端预编译管线状态。

## 职责

- 负责：以 `D3D12OpenCompilerDDI` 为唯一导出，交出插件 DDI 的五项入口（销毁、版本查询、选定版本、取表、设回调表）。
- 负责：版本协商。只报告 `D3D12DDI_COMPILER_SUPPORTED_0002` 一个版本，两步查询；选定版本之前拒绝取表。
- 负责：能力表的七项回答：能力查询、适配器族枚举、族的 ABI 版本枚举、族的编译器版本、应用配置版本、格式支持、多重采样质量档。
- 负责：编译表的九项回答：编译器对象的求大小、建立、销毁，管线状态的编译，以及状态对象的五项。状态对象不编：两个求大小返回 0、两个编译返回 `E_NOTIMPL`、销毁为空操作。
- 负责：按键存值。每个阶段存一份目标代码值，值类型按 `ValueTypeFlags` 取目标代码、编译器元数据或两者；交一次 `SetObjectValueKeys`，键按阶段号升序。
- 负责：在没有适配器、没有显示栈的机器上工作：打开插件不建 GPU 环境；插件对象上的编译设备到第一次查能力、查格式或查多重采样时才建，建编译器对象时另建一台由该对象独占的设备。
- 不负责：着色器缓存本身的键、值格式与命中判定，归[着色器缓存](../shader-cache/README.md)（`D12-CACH-SHC`）。插件调用同一组拼键函数，值的格式与用户态驱动 `0118` 版逐字节相同。
- 不负责：编译设备与离线传输的实现，归[着色器缓存](../shader-cache/design.md)的"编译设备"与[任务提交](../../../umd-common/kmod-win/submission/README.md)的"不连适配器的离线传输"。
- 不负责：能力、格式与多重采样的回答本身，归[能力回答](../../loading/caps/README.md)与[格式表](../../textures/formats/README.md)；插件经同一组函数取得回答。

做法与理由见 [design.md](design.md)。外部规则与参考资料见 [platform.md](platform.md)。导出、函数表与日志行见 [reference.md](reference.md)。单测与判据见 [testing.md](testing.md)。

## 谁调用插件

调用方是微软随 Advanced Shader Delivery 发布的编译运行时（State Object Compiler）与同一下载包的命令行工具，不是 D3D12 运行时 `D3D12Core.dll` [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:373-375]。应用在建管线状态时仍由 D3D12 运行时调 D3D 用户态驱动，不加载本插件。运行时的应用侧接口把编译请求交给编译运行时，编译运行时加载插件、协商版本、交出缓存会话回调，再把编出的值存进缓存会话 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:375]。

## 不进驱动包

插件不写进 INF，也不安装到开发板：驱动包只装 D3D 用户态驱动与内核驱动。构建产物放在 `mesa\out\<时间>-d3d12\<架构>\`，与 `rk3588gpu_umd12.dll` 同一目录，另写一份 `source.txt` 记下源码目录、提交与改动数。ARM64 版供将来在设备上预编译时使用，x64 版供电脑上的编译与单测。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/plugin/d3d12_plugin.c` | 导出 `D3D12OpenCompilerDDI`、插件对象、版本协商、取表、设回调表、日志与原因计数 |
| mesa 的 `src/panfrost/d3d12/plugin/d3d12_plugin_caps.c` | 能力表七项 |
| mesa 的 `src/panfrost/d3d12/plugin/d3d12_plugin_compile.c` | 编译表九项，含 `pfnCompilePipelineState` 的判定次序与状态对象五项 |
| mesa 的 `src/panfrost/d3d12/plugin/d3d12_plugin.h`、`d3d12_plugin_ddi.h` | 插件对象、原因种类、日志入口；正式插件头的包含处理与编译期布局断言 |
| mesa 的 `src/panfrost/d3d12/rk3588gpu_d3d12plugin.def.in`、`rk3588gpu_d3d12plugin.rc.in` | 导出表与版本资源 |
| mesa 的 `src/panfrost/d3d12/d3d12_compile_device.c`、`.h` | 离线编译设备：在离线传输上建设备、建管线状态，交出每阶段的键与序列化字节 |
| mesa 的 `src/panfrost/d3d12/d3d12_asd.c`、`.h`、`d3d12_asd_ddi.h` | 适配器族名表、ABI 版本与编译器版本；用户态驱动一侧的 `0118` 版 DDI 类型 |
| mesa 的 `src/panfrost/lib/kmod/pan_wddm_offline.c`、`.h` | 不连适配器的传输：设备查询、主机内存分配、假句柄、提交计数 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_plugin_test.c`、`d3d12_plugin_e2e_test.c` | 插件的单测与端到端单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_compiler_rt.c`、`.h` | 假编译运行时：扮演调用方，提供内存里的缓存会话 |
| `rk3588gpu-win` 的 `mesa/build.ps1` | `-D3d12` 档把插件 DLL 与 `.pdb` 复制进产物目录 |

## 几个名称

- 适配器族：一族可以共用预编译着色器的适配器，以字符串标识；本驱动只有 `Mali-G610` 一族 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:330-332]。
- ABI 版本：族内编译产物的二进制接口版本。驱动报告自己支持的 ABI 范围，插件报告自己能编出的 ABI 版本；版本不在驱动的范围里时，预编译的产物不能给这个驱动用 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:342-346]。
- 编译器版本：族内编译器输出的四段版本号。它变化表示编译结果可能变化。
- 应用配置版本：驱动按应用调整优化或规避问题时的版本号；本驱动没有按应用的配置，恒为 0 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:348-350]。

## 本目录的文件

- [platform.md](platform.md)：插件 DDI 的外部规则与原文、参考资料的本机路径、参考待补三条的现状、跨机编译的约束。
- [design.md](design.md)：插件做什么、版本协商、能力表与编译表、键与值、离线传输与编译设备、构建与发布、设计选择与推断处。
- [reference.md](reference.md)：导出与函数表的成员、回调表、返回值、日志文件与日志行、依赖的 DLL。
- [testing.md](testing.md)：五个单测目标与末行、端到端单测的做法、真实输入、开发板判据与不在开发板验收的理由。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
被依赖：无
<!-- docs-tree:deps:end -->
