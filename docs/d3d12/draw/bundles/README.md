---
id: D12-DRAW-BNDL
title: Bundle
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_bundle.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
---
# Bundle

Bundle 在 CPU 侧记录参数副本，执行时按次序重放；继承调用方的根签名、根参数与资源绑定，不继承管线状态、图元拓扑与视图实例掩码，Bundle 里设的状态留在调用方。

## 本目录的文件

- [design.md](design.md)：命令包与块链、状态门与四处接线、允许与不允许的入口、重放的次序与继承规则、设计选择。
- [reference.md](reference.md)：建列表与重放的表项、命令包的类型表与参数布局、录制入口到命令包的对应、状态表、日志行与查询函数。
- [testing.md](testing.md)：电脑上的单测分组、上板时要核对的项与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）、[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：[高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）、[12_x 命令与状态扩展](../../cmd-12x/README.md)（`D12-X12`）、[几何、细分与流输出接线](../../gs-tess-so/README.md)（`D12-GTS`）、[系统组件验证](../../system-layers/README.md)（`D12-LAYR`）
<!-- docs-tree:deps:end -->
