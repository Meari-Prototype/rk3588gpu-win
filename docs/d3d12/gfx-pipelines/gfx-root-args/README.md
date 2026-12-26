---
id: D12-PSO-GRARG
title: 图形根参数
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_root.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_list.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_root_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_cmd_list_test.c
---
# 图形根参数

绘制一侧的图形根参数：图形绑定点的根参数状态、命令列表表的七个设置入口与绘制前的上传。状态结构与设置规则与计算的根参数（[根参数（计算）](../../binding/root-arguments/README.md)）相同，两份状态互不相干；推常量区与着色器可见堆是两个绑定点共用的。

## 职责

- 负责：保存图形绑定点的根签名、推常量字、描述符表句柄与脏标记。结构是根参数模块的 `struct d3d12_root_state`，命令列表对象内嵌图形绑定点的这一份。
- 负责：`pfnSetGraphicsRootSignature`、`pfnSetGraphicsRootDescriptorTable`、`pfnSetGraphicsRoot32BitConstant`、`pfnSetGraphicsRoot32BitConstants`、`pfnSetGraphicsRootConstantBufferView`、`pfnSetGraphicsRootShaderResourceView`、`pfnSetGraphicsRootUnorderedAccessView` 七个命令列表表入口。参数校验与写原因在根参数模块的通用设置函数里，本模块交出入口名。
- 负责：绘制前把图形根参数交给后端（`d3d12_root_apply_graphics`）。阶段是全部图形阶段，绑定与推常量走设备后端表。
- 负责：推常量区在两个绑定点之间的归属记账。图形上传发现归属不是自己时按推常量有脏处理，重新推送。
- 不负责：计算绑定点的设置与上传。见[根参数（计算）](../../binding/root-arguments/README.md)。
- 不负责：根签名的解析与布局。见[根签名](../../binding/root-signature/README.md)。描述符堆与四套外部描述符集见[堆与表](../../binding/heap-tables/README.md)。
- 不负责：绘制入口本身与绘制前的状态刷新次序，归绘制模块。

语义见 [design.md](design.md)。入口与日志行见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_root.c`、`.h` | 通用设置函数、推常量归属、图形上传（与计算上传共用实现） |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_list.c`、`.h` | 命令列表对象内嵌的图形根参数状态（对象定义在 `d3d12_cmd_list_state.h`）与七个入口 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_area.c` | 七个入口装进命令列表表 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_root_test.c` | 通用入口与图形上传的单测（`D12-BIND-RARG` 套件） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_list_test.c` | 七个入口经命令列表表的单测（`D12-CMD-LIST` 套件） |

命令列表对象内嵌三份状态：堆状态 `struct d3d12_root_heaps`（两个绑定点共用）与计算、图形各一份 `struct d3d12_root_state`。设置函数不读命令列表句柄。

## 本目录的文件

- [design.md](design.md)：图形绑定点的状态、七个入口、推常量共用与图形上传。
- [reference.md](reference.md)：函数与 DDI 原型的对应、上传的参数、日志行。
- [testing.md](testing.md)：图形根参数的单测。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）
被依赖：[缓存与管线库](../../cache/README.md)（`D12-CACH`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
