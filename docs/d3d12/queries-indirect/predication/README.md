---
id: D12-QRY-PRED
title: 预测
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_predicate.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/internal_shaders/predicate_resolve.comp
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_predicate_test.c
---
# 预测

`SetPredication` 设下的 64 位谓词按操作解析成 32 位，被预测的命令在命令流里跳过。

## 职责

- 负责：`pfnSetPredication`。设谓词时经内部计算着色器 `predicate_resolve` 把应用缓冲里的一段 64 位值按 `D3D12DDI_PREDICATION_OP` 解析成 32 位，结果留在命令池的临时缓冲里；解析录进命令缓冲，因此取值发生在 GPU 执行到这条命令时（快照）。资源句柄为空时清掉列表的谓词。
- 负责：列表上的谓词状态与谓词区间的两个函数。被预测的录制入口在取到录制目标、处理过 Bundle 并核完参数之后设上谓词，自己的命令录完之后清掉；列表复位与销毁时清空。
- 负责：谓词开着时整视图清除走 `LOAD` 通道加 `ClearAttachments`（见[清除的设计](../../render-targets/clears/design.md)的"谓词开着时的整视图清除"）。
- 不负责：PanVK 的条件渲染本身（跳过包装、Vulkan 的两个入口、meta 覆盖）。那一段归 [CSF 条件与循环辅助](../csf-helpers/README.md)（`D12-QRY-CSF`）。
- 不负责：哪些录制入口套区间、各入口的 `cover_meta` 由各模块的入口实现；本模块只提供区间函数与列表状态。
- 不负责：谓词的来源。D3D12 没有谓词查询，应用的谓词值通常由遮挡查询或流输出统计的结果经计算着色器写成 64 位布尔（遮挡查询见[遮挡查询](../occlusion/README.md)（`D12-QRY-OCC`））。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_predicate.c`、`.h` | `pfnSetPredication`、列表上的谓词状态、区间的开始与结束、只读查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_list_state.c`、`d3d12_cmd_list.c` | 谓词状态的存放与三个访问器（`d3d12_cmd_list_state.c`，对象定义在 `d3d12_cmd_list_state.h`）；复位、销毁时的清空（`d3d12_cmd_list.c`） |
| mesa 的 `src/panfrost/d3d12/internal_shaders/predicate_resolve.comp` | 64 位值按操作解析成 32 位的内部计算着色器 |
| mesa 的 `src/panfrost/d3d12/d3d12_internal_shader.c`、`.h` | 解析着色器的派发助手与推常量结构 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_rt.c` | 谓词开着时整视图清除的那条分支 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_predicate_test.c` | 单测 `D12-QRY-PRED` |

## 本目录的文件

- [design.md](design.md)：被预测与不被预测的命令、快照与解析着色器、谓词区间的规则与各入口的 `cover_meta`、meta 覆盖、谓词下的清除、谓词的来源与屏障、与参考实现的不同、1084 的处理与运行时的实测。
- [reference.md](reference.md)：两个表项与区间函数的原型、拒绝表、日志行、后端表与 PanVK 一侧的入口。
- [testing.md](testing.md)：电脑上的单测分组、探针的一组、开发板判据各步与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->
