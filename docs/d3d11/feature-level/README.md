---
id: D11-FL
title: 功能等级上报与格式
paths: []
---
# 功能等级上报与格式

本中模块收三个小模块：功能等级上报、新格式、必需能力自查。三者围绕报告哪一档配合：必需能力自查在打开适配器时逐项核对，功能等级上报按核对结果定档；新格式的能力位随对应的档一起报告。当前驱动报告的功能等级与依据，见[功能等级上报](reporting/README.md)（`D11-FL-REP`）。

## 边界

| 不管什么 | 归谁 |
|---|---|
| D3D11.0、11.1 驱动接口与 DXGI 1.2、1.3 函数表的填报 | [D3D11.1 接口](../../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`） |
| 各格式渲染、混合与采样能力的其余部分 | [格式能力](../../d3d-umd/resources/formats/README.md)（`D3D-RES-FMT`） |

## 下级模块

<!-- docs-tree:begin -->
- [功能等级上报](reporting/README.md)（`D11-FL-REP`）：定报哪几档；进程级测试开关 RK_UMD_FL11；最后改缺省并留关闭开关。
- [新格式](formats/README.md)（`D11-FL-FMT`）：BC6H 与 BC7 的六个格式翻成 BPTC 格式，格式问答按屏的真实能力回答。
- [必需能力自查](limits-check/README.md)（`D11-FL-LIMIT`）：打开适配器时按 11_0、11_1 的上限与必需格式逐项核对，不足的写日志并不报该档。
<!-- docs-tree:end -->
