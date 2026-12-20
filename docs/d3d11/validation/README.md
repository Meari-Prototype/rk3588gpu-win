---
id: D11-VAL
title: 测试与验证
paths: []
---
# 测试与验证

本中模块收七个小模块，测试工具是同一个程序 fl11probe。公共框架建两份设备：本项目适配器与 WARP 各一份；同一测试在两份设备上各执行一遍，读回比对。四个子命令组按功能划分，把被测功能加进同一个程序：

1. [计算与可读写资源的探针](probe-compute/README.md)（`D11-VAL-PCS`）。
2. [着色器模型 5.0 的探针](probe-sm5/README.md)（`D11-VAL-PSM5`）。
3. [曲面细分与几何的探针](probe-tess-gs/README.md)（`D11-VAL-PTESS`）。
4. [格式、上报与可选能力的探针](probe-fl/README.md)（`D11-VAL-PFL`）。

[回归脚本与判据](regression/README.md)（`D11-VAL-REG`）在每个功能模块的回归步骤里执行探针，判据取比对结果。[示例程序与实际应用](samples-apps/README.md)（`D11-VAL-APPS`）用 SDK 示例与实际程序补充验证。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 被测功能的实现 | 对应功能的中模块；本中模块只验证，不实现 |

## 下级模块

<!-- docs-tree:begin -->
- [探针公共框架与 WARP 比对](probe-framework/README.md)（`D11-VAL-PFW`）：新程序 fl11probe：同一测试在本项目适配器与 WARP 上各运行一遍，读回比对。
- [计算与可读写资源的探针](probe-compute/README.md)（`D11-VAL-PCS`）：fl11probe 的计算与 UAV 子命令。
- [着色器模型 5.0 的探针](probe-sm5/README.md)（`D11-VAL-PSM5`）：位运算、插值、导数、接口在 GPU 上与 WARP 比对。
- [曲面细分与几何的探针](probe-tess-gs/README.md)（`D11-VAL-PTESS`）：曲面细分、几何着色器 5.0 与间接绘制的子命令。
- [格式、上报与可选能力的探针](probe-fl/README.md)（`D11-VAL-PFL`）：格式、功能等级上报与可选能力的子命令。
- [回归脚本与判据](regression/README.md)（`D11-VAL-REG`）：每个模块在回归脚本里加一步，带工具自测。
- [示例程序与实际应用](samples-apps/README.md)（`D11-VAL-APPS`）：SDK 示例、Unigine 一类程序与 Edge 的 WebGPU 兼容模式的运行脚本。
<!-- docs-tree:end -->
