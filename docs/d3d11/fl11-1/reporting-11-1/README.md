---
id: D11-F111-REP
title: 11_1 上报
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/FormatCaps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavFormatCaps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavBindPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/FlLimitCheck.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
---
# 11_1 上报

报告功能等级 11_1 的级别位。

- 设计见 [design.md](design.md)；接口、开关与日志行见 [reference.md](reference.md)；测试见 [testing.md](testing.md)。

## 职责

- 负责：功能等级测试开关打开时，`GetCaps` 的 `D3D11DDICAPS_3DPIPELINESUPPORT`（类型 130）报到 11_1，值为 `0xF`。
- 负责：`CreateDevice` 从 `Flags` 取出运行时选中的等级，接口行与等级行写 11_1。
- 负责：核对按 `Device::pipeline_level` 分档的每一处，11_1 与 11_0 同样处理。
- 不报告：12_0 与 12_1。平铺资源 Tier 2、保守光栅化与光栅化有序视图没有硬件支持。
- 不负责：11_0 的定档与必需能力自查，见[功能等级上报](../../feature-level/reporting/README.md)与[必需能力自查](../../feature-level/limits-check/README.md)。
- 不负责：缺省最高档的取值与两个关闭开关的判定，见[功能等级上报](../../feature-level/reporting/README.md)与[必需能力自查](../../feature-level/limits-check/README.md)。开关不设时也按它们给出的最高档上报，档位行、等级行与自查行按原样写。
- 依赖：`D11-FL-REP`（功能等级上报）。11_1 的级别位加在同一套上报里，开关的取值与日志口径同它。
- 依赖：`D11-FL-LIMIT`（必需能力自查）。测试开关打开时预核只写日志；缺省改档后按预核结论降档。

## 代码位置

| 项 | 位置 |
|---|---|
| 类型 130 的值 | `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` 的 `PipelineSupportCaps` |
| 等级取出与日志名 | 同文件的 `Extract3DPipelineLevel`、`Fl3DPipelineLevelName` |
| 能力应答与预核说明行 | `src/gallium/frontends/d3d10umd/Adapter.cpp` 的 `GetCaps` |
| 开关读取与开关行 | `src/gallium/frontends/d3d10umd/common/X3Smoke.cpp` 的 `d3d10umd_fl11_enabled` |
| 等级存设备、接口行与等级行 | `src/gallium/frontends/d3d10umd/Device.cpp` 的 `CreateDevice` |
| 按等级分档的使用点 | `FormatCaps.h`、`UavFormatCaps.h`、`UavBindPolicy.h`、`FlLimitCheck.h`、`Uav.cpp` |
| 单元测试 | `src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp`（测名 `d3d10umd_umd_policy`） |

以上路径相对 mesa 源码根目录。

## 本目录的文件

- [design.md](design.md)：级别位的取值、上报流程与设计选择。
- [reference.md](reference.md)：开关、能力应答、日志行与等级编码。
- [testing.md](testing.md)：单元测试、电脑上的整链与开发板判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
