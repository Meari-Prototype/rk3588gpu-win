---
id: D12-LAYR-CLON
title: OpenCLOn12
paths:
  - mesa/tests/clprobe/clprobe.c
  - tools/board/compat-pack.ps1
---
# OpenCLOn12

OpenCL 应用经兼容包的 OpenCLOn12 运行在本项目适配器的 D3D12 计算路径上。

## 职责

- 记录 OpenCLOn12 对 D3D12 驱动的要求，以及每项要求在本驱动上的现状。
- 用 `clprobe` 选中 OpenCLOn12 平台里的本项目适配器，运行一次向量加并与 CPU 结果比对。
- 用 `tools/board/compat-pack.ps1` 的 `cl` 一项判读加载器列出的平台与设备。

## 边界

| 不管什么 | 归谁 |
|---|---|
| OpenCLOn12 自身的实现与内核编译 | 兼容包 `Microsoft.D3DMappingLayers`（第三方） |
| OpenCL ICD 加载器怎样找到兼容包 | 系统的 OpenCL 加载器，规则见 [platform.md](platform.md) |
| 本项目原生的 OpenCL 平台 | [ICD 注册](../../../compute/opencl-reg/icd/README.md)（`CMP-REG-ICD`） |
| D3D12 的计算队列、根签名与描述符堆 | [绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[绑定与描述符](../../binding/README.md)（`D12-BIND`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `tests/clprobe/clprobe.c` | 平台与设备的选择、`-platform` 与 `-device` 筛选项、向量加与读回 |
| `tools/board/compat-pack.ps1` | 定位兼容包，运行 `cl` 一项并判读 |

本模块不写产品代码。OpenCLOn12 是兼容包里的 `arm64\OpenCLOn12.dll`，由系统的 OpenCL 加载器按 AppX 包查找。

## 现状

- 兼容包 1.2608.3.0 已装在开发板上，包里 `arm64\` 有 `OpenCLOn12.dll`、`clon12compiler.dll` 与 `dxil.dll`。系统的 `C:\Windows\System32` 下没有 `dxil.dll`，因此内核编译只能用兼容包自带的一份。
- `clprobe` 的 `-platform` 与 `-device` 已实现。电脑上没有 OpenCLOn12 平台，这两项在电脑上只能核对不匹配时的行为：没有匹配时打印全部平台名或设备名并写 `reason=no_match`；`-platform` 没有匹配判失败，`-device` 没有匹配记 `SKIP`、退出码 0。
- `compat-pack.ps1 -Item cl` 在没装兼容包的电脑上记 `RESULT cl skip reason="no D3DMappingLayers package"`。
- 开发板上尚未运行 `cl` 一项，OpenCLOn12 是否列出本适配器、向量加是否一致都未验证，原因是要上板运行。

## 本目录的文件

- [design.md](design.md)：OpenCLOn12 怎样使用 D3D12、对驱动的要求与每项要求的现状、探针的设计选择。
- [platform.md](platform.md)：OpenCL 加载器找兼容包、平台与设备枚举的外部规则。
- [testing.md](testing.md)：`clprobe` 与脚本的运行方法、结果行、判据与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）
被依赖：无
<!-- docs-tree:deps:end -->
