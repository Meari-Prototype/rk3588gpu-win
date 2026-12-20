---
id: TST
title: 测试与诊断工具
paths: []
---
# 测试与诊断工具

本大模块管单元测试、开发板测试、诊断与开发板辅助、合规测试，分别在电脑与开发板上运行。

> 警告：显示器测试绝对禁止编写任何频闪性质的测试画面。闪烁会诱发光敏性癫痫，这是 P0 安全规则，严重程度高于损坏设备和泄露凭据。判定标准、检查清单与运行规则见[测试画面的防闪烁规则](display-safety.md)。

## 下级模块怎样配合

| 中模块 | 管什么 | 入口 | 与其他模块的衔接 |
|---|---|---|---|
| [电脑上的测试](host/README.md) | 单元测试：生成驱动包之前运行内核驱动纯逻辑与显示纯函数；改过 mesa、要生成用户态驱动时另运行 mesa 单测；虚拟显示器的单测手工运行 | `test\run.ps1`、`mesa\build.ps1 -Arch x64 -Test` | 读源码，不加载驱动，不连开发板；通过后才生成驱动包 |
| [开发板测试](board/README.md) | 围绕驱动包的回归、内核接口探针、图形 API 测试、压力与启动失败注入 | `run-stage2-t4b.ps1`、`kmtprobe`、`kmtsmoke`、`d3d11probe`、`vkswap`、`stress.ps1`、`startfail.ps1` | 自己装包后在开发板上运行；结果由诊断与开发板辅助取回 |
| [诊断与开发板辅助](helpers/README.md) | 读 GPU 状态与日志、取回板上证据、改测试开关、在会话 1 运行程序、判读截图 | `gpudiag.ps1`、`fetch-logs.ps1`、`tools\x8-run1.ps1`、`tools\board\` | 给开发板测试提供取回与判读；诊断码表与 GPU 内核驱动共用 |
| [合规测试](conformance/README.md) | 用项目外工具检查内核合规与 API 一致性 | Driver Verifier、VK-GL-CTS | 用同一份驱动包与开发板，不另写驱动代码 |

## 共用哪些数据

- 驱动包：由 `tools\build.ps1` 生成，电脑上的测试在生成之前运行，开发板测试与合规测试装它。包内带回归脚本、`kmtprobe-arm64.exe`、`kmtsmoke-arm64.exe`、`gpudiag.ps1` 以及 Vulkan 与 WGL/GL 测试程序。
- 开发板日志与状态：由 `fetch-logs.ps1` 取回电脑，供判读与归档。测试结论写进被测模块 `testing.md` 的验证记录，列日期、驱动包与结论。
- 诊断码表与 Escape 链：`gpudiag.ps1`、`kmtprobe`、`kmtsmoke` 共用同一张码表与同一条链。码、字段与日志格式归[诊断与日志](../kmd/diagnostics/README.md)。

## 边界

- 电脑上的测试不加载驱动、不连开发板。开发板测试在开发板上自己装包；带 `-SkipInstall` 时只核对设备状态与版本。
- 合规测试用项目外工具运行，本项目只准备驱动包与开发板，不改驱动代码。
- 本大模块写工具的用法、参数与测试判据，不写驱动的内部码、字段与日志格式；那些归 GPU 内核驱动的[诊断与日志](../kmd/diagnostics/README.md)。
- 失败的判断与验证记录归各被测模块；本大模块只提供运行与取回的手段。

## 下级模块

<!-- docs-tree:begin -->
- [开发板测试](board/README.md)（`TST-BRD`）
- [合规测试](conformance/README.md)（`TST-CONF`）
- [诊断与开发板辅助](helpers/README.md)（`TST-HLP`）
- [电脑上的测试](host/README.md)（`TST-HOST`）
<!-- docs-tree:end -->
