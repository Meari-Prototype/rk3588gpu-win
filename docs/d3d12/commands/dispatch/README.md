---
id: D12-CMD-DISP
title: 派发
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_dispatch.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_dispatch.h
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.c
  - mesa:src/panfrost/d3d12/d3d12_internal_spirv.h
  - mesa:src/panfrost/d3d12/d3d12_internal_shader.h
  - mesa:src/panfrost/d3d12/internal_shaders/gen_internal_spirv.py
---
# 派发

Dispatch：一次计算工作组派发的录制；根参数在派发前上传。

## 本目录的文件

- [design.md](design.md)：派发表项的判定次序、管线状态与根签名摘要的核对、维数的界限、根参数的上传与着色器的重绑。
- [reference.md](reference.md)：入口、原型、与命令列表和管线状态两方的接口、日志行。
- [testing.md](testing.md)：电脑上的单测与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[队列与同步](../../queues/README.md)（`D12-QUE`）、[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[系统集成与诊断](../../integration/README.md)（`D12-INTG`）、[查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`）
<!-- docs-tree:deps:end -->
