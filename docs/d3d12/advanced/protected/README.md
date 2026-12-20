---
id: D12-ADV-PROT
title: 受保护内容
paths:
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_memory_area.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_list_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_resource_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
---
# 受保护内容

受保护资源会话（protected resource session）：应用要求驱动为受保护内容单独建一个会话，会话里建的资源只有被授权的一方可以访问。本驱动只如实回答"没有受保护资源会话"：三项能力都报 0，建资源时拒绝非空会话，三维命令列表的设会话入口对非空句柄写原因并把列表置入出错态。

## 职责

- 负责：能力 1057（受保护资源会话的支持）、1072（会话类型的个数）与 1073（会话类型数组）的回答。
- 负责：`pfnCreateHeapAndResource` 对非空受保护资源会话的拒绝。
- 负责：三维命令列表的 `pfnSetProtectedResourceSession`：空句柄静默接受，非空句柄写原因并置列表错误。
- 不负责：真正的内容保护。GPU 与显示链路都不提供受保护内存或受保护输出通道，本模块只回答"没有"。
- 不负责：会话对象的建立与销毁。驱动不建会话，运行时在建会话这一侧就会失败，驱动收不到会话对象。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | 1057、1072、1073 的回答 |
| mesa 的 `src/panfrost/d3d12/d3d12_memory_area.c` | 建资源入口对非空会话的拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_list.c`、`.h` | 三维命令列表的 `pfnSetProtectedResourceSession` |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_area.c` | 设会话入口装进命令列表表 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_list_test.c` | 命令列表入口的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_resource_test.c` | 建资源拒绝的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_caps_test.c` | 三项能力的单测 |

## 本目录的文件

- [design.md](design.md)：三项能力的回答、建资源的拒绝、命令列表入口，以及为什么不依赖内核与显示。
- [testing.md](testing.md)：单测的用例、探针 `-adv` 的步骤与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
