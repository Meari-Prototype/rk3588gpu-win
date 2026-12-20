---
id: D11-VAL-APPS
title: 示例程序与实际应用
paths:
  - tools/board/d11-apps.ps1
  - tools/board/r-edge-webgpu.sh
  - mesa/tests/webgl/webgpu-compat.html
---
# 示例程序与实际应用

DirectX SDK（June 2010）的 D3D11 示例、Unigine 基准与 Edge 的 WebGPU 兼容模式的运行脚本。判定写成纯函数，单测在电脑上离线回放。

## 职责

- 负责：`tools/board/d11-apps.ps1` 的三个命令 `prepare`、`run`、`list`：安装或解包 DirectX SDK 的 D3D11 示例与 Unigine 基准，在会话 1 运行一个程序并收集证据，打印程序清单。
- 负责：`tools/board/r-edge-webgpu.sh` 与 `mesa/tests/webgl/webgpu-compat.html`：Edge 以兼容模式请求 WebGPU 适配器，画一帧静止的三角形，并从 Edge 的日志取结果行。
- 负责：程序清单、安装方式、运行方式、画面说明、判据与验证记录，见 [testing.md](testing.md)。
- 不负责：驱动侧的行为。功能等级的报档与能力归[功能等级上报](../../feature-level/reporting/README.md)（`D11-FL-REP`）；曲面细分、计算着色器与可读写资源的实现归各自的中模块；探针与回归归[测试与验证](../README.md)（`D11-VAL`）。
- 不负责：D3D9 实际程序的脚本 `tools/board/d9-apps.ps1` 与它的清单。本模块的脚本照它的结构写，公共部分没有抽出。

## 文件

| 文件 | 内容 |
|---|---|
| `tools/board/d11-apps.ps1` | 三个命令与判定；程序清单、安装、运行与证据抽取的函数。 |
| `tools/board/r-edge-webgpu.sh` | 会话 1 起 Edge、Linkr 截图、从日志取 WebGPU 兼容模式的结果行。 |
| `mesa/tests/webgl/webgpu-compat.html` | 请求兼容模式的适配器，画一帧静止的三角形，`console.log` 写结果行。 |

## 代码位置

| 项 | 文件与位置 |
|---|---|
| 程序清单、判定与安装 | `tools/board/d11-apps.ps1`：`Get-D3d11AppCatalog`、`Get-D3d11AppVerdict`、`Invoke-BoardPrepare`、`Invoke-BoardRun` |
| 会话 1 的 cmd 行 | `tools/board/d11-apps.ps1`：`Get-RunCmdString` |
| 运行参数 | `tools/board/d11-apps.ps1`：`Get-Dxut11AppArgs`、`Get-D3d11AppArgs` |
| Edge 与静态网页 | `tools/board/r-edge-webgpu.sh`、`mesa/tests/webgl/webgpu-compat.html` |

## 测试

- 离线判定校验：`d11-apps.ps1` 的十七个纯函数按开发板日志行格式构造输入，覆盖通过、崩溃、超时、挂住、没走 D3D11 入口、等级不是 11_0/11_1、建设备失败、控制台程序的输出失败与 Unigine 的到时判失败形态，另加清单、参数、解包移动对、cmd 行、日志段落、内核日志轮转、MSI 看门狗、预约拦截、退出码注记、崩溃事件摘要、运行库检查与 Unigine 主程序的候选位置。
- 要预约的程序：`run` 不带 `-Reserved` 时拒绝并以退出码 1 结束，见 [testing.md](testing.md) 的"可见画面"与"脚本"两节。
- 清单：`pwsh -NoProfile -File tools\board\d11-apps.ps1 list`。
- 开发板测试的步骤、判据与验证记录见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
