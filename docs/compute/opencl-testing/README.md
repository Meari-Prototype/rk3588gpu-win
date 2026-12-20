---
id: CMP-CTS
title: OpenCL 测试与一致性
paths: []
---
# OpenCL 测试与一致性

本模块判断 OpenCL 这条链在电脑上和开发板上是否成立：实现能不能列出平台与设备、编出内核、结果与参考一致，以及一致性测试集与实际程序能否运行通过。三个小模块按验证的先后排列。

先后是这样的：[clprobe](clprobe/README.md)（`CMP-CTS-PROBE`）最先，它按路径直接载入一个 ICD，不需要注册，六项测试逐项判定。[一致性测试](cts/README.md)（`CMP-CTS-CTS`）排在注册之后，在板上运行 OpenCL CTS 并与基线比对。[回归与实际程序](apps/README.md)（`CMP-CTS-APPS`）最后运行回归的 OpenCL 段，以及 clinfo、clpeak、CLBlast 三个实际程序。

## 共用什么

| 共用 | 内容 | 写在哪 |
|---|---|---|
| 判据的末行 | `RESULT pass=<n> fail=<n> exit=<n>`。电脑上整链自测只看 `fail=0` 且 `exit=0` | [clprobe › 测试](clprobe/testing.md)（`CMP-CTS-PROBE`）与[构建档](../opencl-build/profile/reference.md)（`CMP-BLD-PROF`） |
| 实现从哪来 | clprobe 按路径直接载入 DLL；另外两个小模块要在实现注册之后做 | [OpenCL 注册与多架构](../opencl-reg/README.md)（`CMP-REG`） |
| 设备的能力上限 | 设备信息里报告的最大工作组 1024、本地内存 32768 字节 | [panfrost 计算能力](../rusticl-win/panfrost-caps/README.md)（`CMP-RCL-PCAPS`） |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 驱动本身的缺陷 | [rusticl Windows 移植](../rusticl-win/README.md)（`CMP-RCL`）与 [OpenCL 功能与互操作](../opencl-features/README.md)（`CMP-FEAT`） |
| 实现的注册值 | [OpenCL 注册与多架构](../opencl-reg/README.md)（`CMP-REG`） |
| 性能分析与驱动侧的性能修改 | [AI 推理验证 › 计算性能修复](../ai-inference/perf-fixes/README.md)（`CMP-AI-PERF`） |
| 板上整机回归里显示、渲染等其它段 | [测试 › 开发板测试](../../testing/board/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [clprobe](clprobe/README.md)（`CMP-CTS-PROBE`）：列平台与设备、编内核、向量加并读回；拒绝写原因。
- [一致性测试](cts/README.md)（`CMP-CTS-CTS`）：OpenCL CTS 的构建、板上运行与基线比对。
- [回归与实际程序](apps/README.md)（`CMP-CTS-APPS`）：回归的 OpenCL 段；clinfo、clpeak、CLBlast。
<!-- docs-tree:end -->
