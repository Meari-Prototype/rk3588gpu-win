---
id: TST-CONF
title: 合规测试
paths: []
---
# 合规测试

用项目外的工具检查驱动的合规性：Driver Verifier 查内核合规，VK-GL-CTS 查 Vulkan 与 OpenGL 的一致性，无窗口的 Edge 查 WebGL 与 WebGPU 的一致性，CodeQL 查内核驱动的静态缺陷，HLK 查硬件认证。本中模块写各套件的分工、共用的前提与做法差别；各套件的命令与判据见小模块的文档。

## 三个套件的分工

| 小模块 | 检查什么 | 用什么 | 记录 |
|---|---|---|---|
| [Driver Verifier 运行](verifier/README.md) | 池、IRQL、死锁、DDI 合规 | Windows 自带的 `verifier` | 小模块的 `testing.md` 验证记录 |
| 硬件认证测试（HLK） | 显卡测试：TDR 韧性、运行时电源；另有 D3D 用户态驱动分配日志与 D3D 功能级别。当前 HLK 没有 XPS 光栅化测试 | HLK 控制器与客户端 | 本仓库不带 HLK 的排测脚本，文档只写要求 |
| [API 一致性测试](cts/README.md) | Vulkan 必测项；D3D 一致性与 XPS | VK-GL-CTS 与 HLK | 文档只写要求 |
| [OpenGL 一致性测试](gl-cts/README.md) | KHR-GL 的 mustpass 用例 | VK-GL-CTS 的 `glcts`，与 Mesa 的 zink 结果比对 | 小模块的 `testing.md` 验证记录 |
| [WebGL 与 WebGPU 一致性测试](web-cts/README.md) | WebGL 的页面与 WebGPU 的用例文件 | 无窗口的 Edge | 同上 |
| [静态分析与驱动验证日志](static-analysis/README.md) | 内核驱动的 CodeQL 规则；HLK 要的驱动验证日志 | CodeQL 与微软的静态工具 | 同上 |

- Verifier 在驱动加载时检查，不运行功能测试；功能判据归各测试模块。
- D3D 一致性测试归硬件认证测试，不另建流程；当前 HLK 的显卡测试里没有 XPS 光栅化测试。
- 三个套件都不改驱动代码，结果只用于自查或验收。

## 共用的前提

- 板上装测试签名的驱动包，正式签名不实施。
- HLK 测试期间开 TESTSIGNING。这个模式下任何测试证书签的内核驱动都能加载。
- 开发板是 ARM64。HLK 客户端与显卡测试对 ARM64 的支持未确认。

## Driver Verifier 的做法

- 设置与清除都要重启才生效，`/bootmode oneboot` 让设置只对下一次启动生效。设置、清除与判据的完整步骤见 [verifier/testing.md](verifier/testing.md)。
- Verifier 不另设测试：打开后运行[内核测试工具](../board/kmt-tools/README.md)的 `kmtprobe` 与 `kmtsmoke`。
- 回归脚本只在基线读一次 `verifier /query`，在汇总里记一行 INFO，不设置 Verifier。
- `/query` 看本次启动的运行态，`/querysettings` 看下一次启动的持久设置。

## HLK 与一致性测试：现状

- 有脚本的项：Vulkan CTS 的构建、运行与比对，OpenGL 的构建、运行与比对，网页两套的运行与比对，CodeQL 分析与驱动验证日志。
- 没有脚本的项：HLK 与 D3D 一致性测试。测试由 HLK 控制器与客户端运行，本项目仅准备驱动包与开发板。
- 驱动侧没有专用代码。测试由外部工具运行。
- 要哪些软件、要下载什么、用什么判据，写在各自小模块的 `README.md`。未核实的条目写"未确认"。
- 结论按模块文档的约定写进小模块的 `testing.md` 验证记录。已有记录的小模块：Driver Verifier 运行、OpenGL 一致性测试、WebGL 与 WebGPU 一致性测试、静态分析与驱动验证日志。

## 下级模块

<!-- docs-tree:begin -->
- [Driver Verifier 运行](verifier/README.md)（`TST-CONF-VRF`）：在 Driver Verifier 下运行全部测试。
- [Vulkan 一致性测试](cts/README.md)（`TST-CONF-CTS`）：运行 Vulkan CTS。
- [OpenGL 一致性测试](gl-cts/README.md)（`TST-CONF-GLCTS`）：VK-GL-CTS 的 KHR-GL 组在开发板上运行与基线比对。
- [WebGL 与 WebGPU 一致性测试](web-cts/README.md)（`TST-CONF-WEB`）：在 Edge 里运行 WebGL CTS 与 WebGPU CTS。
- [静态分析与驱动验证日志](static-analysis/README.md)（`TST-CONF-SA`）：CodeQL 驱动规则与代码分析，生成 HLK 静态工具测试要的驱动验证日志。
<!-- docs-tree:end -->
