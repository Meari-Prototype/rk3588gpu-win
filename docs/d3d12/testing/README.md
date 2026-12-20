---
id: D12-TEST
title: 测试与回归
paths: []
---
# 测试与回归

单测框架在电脑上模拟运行时。三类探针覆盖能力与计算、图形、12_x，各自写子命令、输出行与判定。外部测试集是 vkd3d-proton 的 D3D12 测试集：在电脑上只构建测试程序，在开发板上按组运行，再与上一次结果、WARP 参照和已知失败清单比对。回归步骤是 `d12-regress.ps1` 的一步：按模块或改动选出探针组与测试集组，逐组运行，并读内核日志这一次新写的一段。应用与样例是 16 个 DirectX-Graphics-Samples 样例与两种渲染器的 Godot 静态场景：在会话 1 运行，按画面与日志判定。

共用数据：三类探针共用同一套设备建立与结果判读；回归步骤按探针与测试集的结果判通过。边界：各功能模块自己的单元测试归各模块；本模块不写驱动代码。电脑上已运行的项目与开发板上尚未运行的项目写在各小模块的 `testing.md`。

## 下级模块

<!-- docs-tree:begin -->
- [单测框架](unit-harness/README.md)（`D12-TEST-UNIT`）：电脑上的模拟运行时：假回调表记录调用，按 DDI 顺序驱动前端。
- [探针：能力与计算](probe-compute/README.md)（`D12-TEST-PCS`）：d3d12probe 的能力、设备、内存、队列、绑定、管线与计算子命令。
- [探针：图形](probe-graphics/README.md)（`D12-TEST-PGFX`）：三角形、纹理、多重采样、几何、细分、流输出、查询、间接、呈现、Bundle 与共享。
- [探针：12_x](probe-12x/README.md)（`D12-TEST-P12X`）：平铺、SM 6.x、增强屏障、渲染通道接口与视图实例化。
- [外部测试集](suites/README.md)（`D12-TEST-SUITE`）：vkd3d-proton 的 D3D12 测试集作测试工具（LGPL，不进驱动包），运行与基线比对。
- [回归步骤](regression/README.md)（`D12-TEST-REG`）：回归脚本的 D3D12 步：缺省关时不影响其他接口；各阶段的项目。
- [应用与样例](apps/README.md)（`D12-TEST-APPS`）：DirectX-Graphics-Samples 与 Godot 的 D3D12 后端。
<!-- docs-tree:end -->
