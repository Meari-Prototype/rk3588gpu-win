---
id: DSP-PROT-FBACK
title: 回退行为验证
paths:
  - mesa/tests/eme/eme-caps.html
  - mesa/tests/opmprobe/opmprobe.c
---
# 回退行为验证

内核与用户态对受保护内容的回答都是“不支持”（各处的回答见 [受保护内容](../README.md)）。应用、浏览器与硬件认证测试得到“不支持”之后能否正常退回，要在开发板上实际运行才知道。本模块不写代码：职责是把验证用的工具、步骤、判据与预期写全，板上运行完把结果记进 [testing.md](testing.md) 的验证记录。

## 用到的工具

| 工具 | 经过的接口 | 看什么 | 用法与判读 |
|---|---|---|---|
| `opmprobe` | `dxva2.dll` 的 OPM 接口 | 应用做 OPM 初始化得到哪个错误码 | [opmprobe 的测试](../opm/testing.md) |
| `kmtprobe protsess` | `D3DKMTCreateProtectedSession` | 应用建受保护会话得到哪个状态码 | [受保护会话与硬件保护分配的测试](../protected-session/testing.md) |
| `eme-caps.html` | 浏览器的加密媒体扩展（EME） | 浏览器对每个 key system 报告什么能力，Edge 与 Chrome 各运行一遍 | [testing.md](testing.md) 的 EME 能力页一节 |
| `gpudiag.ps1 hdcp` | 诊断 Escape | 显示器的 HDCP 接收端报告什么 | [接收端 HDCP 能力探测的测试](../hdcp-sink-probe/testing.md) |
| 硬件认证测试的 OPM 作业 | HLK 的 `OPM - HDCP Test`、`OPM - Protocol Test`、`OPM - HDCP CSS DVD Test` | 认证测试在不支持保护时怎样判定（basic 档跳过、premium 档失败） | 判据与结果记进 [testing.md](testing.md)；这三项在 HLK 测试名单的第 2 轮（显示与呈现），需要 HLK 环境，见下面的边界 |

`opmprobe` 与 `kmtprobe protsess` 的预期结果都是失败，判据是失败发生且原因可查；EME 页里只有对照项 `org.w3.clearkey` 必须成功，硬件级各项预期不可用。完整步骤、预期结果与验证记录见 [testing.md](testing.md)。

## 边界

- 本模块不改任何驱动的行为，也不为验证写代码：工具都是现成的探针与页面。
- 各工具自己的单测与用法归工具所在的模块（上表最后一列）；本目录只写把它们串成一次验证的步骤与预期（[testing.md](testing.md) 的开发板判据一节）。
- 硬件认证测试的 OPM 作业要 HLK 环境；本模块只写判据，结果记进 [testing.md](testing.md) 的验证记录。
- 画面安全：`opmprobe` 与 `kmtprobe` 不开窗口，EME 页是静止文字页，都符合 [测试画面的防闪烁规则](../../../testing/display-safety.md)；HLK 的 OPM 作业画面不受本模块控制。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->
