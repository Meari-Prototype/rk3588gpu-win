---
id: D12-INTG-ENBL
title: 缺省开放与等级上限
paths:
  - mesa:src/panfrost/d3d12/d3d12_policy.cpp
  - mesa:src/panfrost/d3d12/d3d12_caps_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/tests/d3d12_policy_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_caps_test.c
---
# 缺省开放与等级上限

D3D12 缺省打开，功能等级缺省报 `11_0`；需要回退时用关闭文件把某一条路径关掉或压低等级。

## 职责

- 负责：D3D12 的缺省打开与三处关闭开关；功能等级缺省上限定为 `11_0`；需要回退时用哪些文件。
- 不负责：放行的判定与日志，归[开关与放行](../../loading/policy/README.md)（`D12-LOAD-POL`）。
- 不负责：等级上限的读取与 1007、1074 的回答，归[能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）。
- 不负责：驱动包里四件 D3D12 文件的写入与打包，归[驱动包](../../../install/package/README.md)与驱动包的打包流程（`INS-PKG`）。

## 策略

| 项 | 缺省 | 回退开关 | 生效时机 |
|---|---|---|---|
| 放行 | 打开 | `RK_D3D12=0`、`C:\rock5t\rk_d3d12_off.txt`、DLL 同目录 `rk_d3d12_off.txt` | 每次 `OpenAdapter12` |
| 功能等级上限 | `11_0` | `RK_D3D12_LEVEL=core` / `generic` / `11_0`，或两处 `rk_d3d12_fl11_off.txt` | 每次 `OpenAdapter12` 读一次，建设备前定下最终等级 |

- 关闭开关与等级上限的取值、次序与日志行见 [reference.md](reference.md)；设计与理由见 [design.md](design.md)。
- 回退不靠"换一个不带 D3D12 的包"：关掉 D3D12 用关闭文件，压低等级用等级开关或关闭文件，包本身仍然带四件文件。
- `RK_D3D12=1` 与旧打开文件 `rk_d3d12_on.txt` 不改变结果；旧打开文件存在时日志写一行说明。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_policy.cpp` | 缺省打开、三处关闭开关与等级上限的判定 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_rules.h` | 等级上限与能力回答的纯函数规则 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c` | 1007、1074 等能力回答 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_policy_test.c` | 放行与等级的单元测试 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_caps_test.c` | 能力回答的单元测试 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `d3d12-load` 套件 | 放行与等级上限的单测 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Test -Suites d3d12-load` |
| L3 | `D12-INTG-ENBL` 切片 | 缺省打开与回退开关 | `pwsh -NoProfile -File tools/ci/board-run.ps1 -Run -Module D12-INTG-ENBL` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[命令列表与计算命令](../../commands/README.md)（`D12-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：缺省打开与等级上限的设计、回退开关的次序与理由。
- [reference.md](reference.md)：开关一览、日志行与回退步骤。
- [testing.md](testing.md)：单测覆盖、自测命令与上板判据。
