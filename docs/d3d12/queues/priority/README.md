---
id: D12-QUE-PRIO
title: 队列优先级
paths:
  - mesa:src/panfrost/d3d12/d3d12_queue_rules.h
  - mesa:src/panfrost/d3d12/d3d12_queue.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_rules_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c
---
# 队列优先级

建队列的创建标志映射到交给后端的优先级；全局实时优先级退回普通并记一次。

## 职责

- 负责：把 `D3D12DDIARG_CREATECOMMANDQUEUE_0050` 的 `QueueCreationFlags` 映射成交给后端的优先级与"是否退回"（纯函数 `d3d12_queue_priority_from_creation_flags`）。
- 负责：前端按映射结果把优先级交给后端；`GLOBAL_REALTIME_PRIORITY` 置位时按 MEDIUM 建，并写一次退回行。
- 负责：队列建成行的 `priority <LOW|MEDIUM|HIGH>` 一项。
- 不负责：API 的普通与高优先级。DDI 没有这两档的字段，运行时经内核按上下文设置。
- 不负责：内核的组优先级（`RKG_CTX_PRIV.GroupPriority`）与 REALTIME 的拒绝，归 kmod 与内核；本模块只按 MEDIUM 请求。
- 不负责：硬件调度组，归内核的硬件调度路径。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_queue_rules.h` | 创建标志到优先级的映射与优先级的日志名 |
| mesa 的 `src/panfrost/d3d12/d3d12_queue.c` | 前端按映射结果传优先级、写退回行，建成行补优先级 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | 1062、1067 两处注释的理由 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_rules_test.c` | 映射与日志名的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_test.c` | 前端传优先级与退回行只写一次的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c` | 假 kmod 记下的 `RKG_CTX_PRIV.GroupPriority` 为 MEDIUM 的用例 |

## 本目录的文件

- [design.md](design.md)：优先级映射、为什么都是 MEDIUM、退回行与内核的组优先级。
- [reference.md](reference.md)：映射函数、常量、日志行与内核的组优先级。
- [testing.md](testing.md)：单测的用例表与开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[PanVK 后端接口](../../backend/README.md)（`D12-PVK`）
被依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
<!-- docs-tree:deps:end -->
