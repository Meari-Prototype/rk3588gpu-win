---
id: VID-TEST-APPS
title: 回归与应用验证
paths:
  - tools/board/vid-regress.ps1
  - mesa/tests/vdecprobe/vdecvecgen.c
  - mesa/tests/vdecprobe/vdecprobe_gen.h
  - tools/board/vid-apps.ps1
  - tools/board/r-vid-apps.sh
  - tools/board/vid-av1web.py
  - tools/board/paint-screen.ps1
---
# 回归与应用验证

回归一步；Media Player、Edge、Chrome；WebRTC 与录屏编码。

本目录写硬件视频的两类板上验证：回归一步把现有的视频探针串成一条命令，在开发板上运行完并核对作业计数与内核日志；应用验证用浏览器与播放器放本项目生成的测试内容，证明真实程序走到了本驱动的硬件解码与编码。

## 职责

- 回归一步（`tools/board/vid-regress.ps1`）：
  - 在开发板上一次运行 vdecprobe 的 `D3DKMT`、D3D11、D3D9 各组与 x64、x86 两个架构，vencprobe 的拒绝、固定 QP 与码率各组，再做故障注入与收尾核对；可选 D3D12 视频各组、硬件编码 MFT 与上一次回归的对照。
  - 每次调用只按探针自己的 `RESULT` 行判定；另按 `gpudiag state` 的作业计数增量判硬件确实完成了作业、没有失败与超时，按内核日志判没有新的错误种类。
  - 按运行状态推期望：AV1 与编码有没有节点取 `gpudiag state` 的 `video_jobs_inflight` 行，H.264 与 HEVC 的专利开关读适配器类键。不写注册表、不重启 GPU 设备。
  - 探针都不开窗口，D3D9 各组在会话 1 建不显示的窗口化设备。可见画面只有会话 1 的三次调用各起的一个控制台窗口（深色背景、浅色标题栏，没有文字），出现与消失各一次。
  - 视频模块全部结束时单独运行，作为这个模块的完整回归；跨模块的整套回归会在视频轮调用它。
- 应用验证：
  - 测试内容：`vdecvecgen -mp4` 在电脑上写的三份短片（H.264、HEVC、AV1）与四张测试页（本地播放、MSE、WebRTC 回环、录制），画面只有一种不闪烁的图样；另有 `tools/board/vid-av1web.py` 用本机 FFmpeg 生成的四段合成 AV1 片源（8 位与 10 位、带与不带胶片颗粒、720p 与 1080p），画面是缓慢平移的深灰渐变上一个 48×48 的灰色方块，由 AV1 解码寄存器库的开发板切片 `VID-REG-AV1:edge-av1web` 在 Edge 里各放一遍。
  - 盖板：运行器缺省让每一项都先在主屏开一块静止的深灰全屏窗口（`paint-screen.ps1`），浏览器或播放器整项在它下面运行，屏上不出现画面未核实的窗口；Media Player 第一次启动的向导与录屏一项的按键也由运行器自动完成，开发板切片 `VID-TEST-APPS:apps` 不需要预约与有人在场。电脑侧为 Linkr 截图运行时给 `-NoCover`，先遮住显示器与 Linkr 预览窗口、只用采集卡截图判读。
  - 板上运行器（`tools/board/vid-apps.ps1`）：在会话 1 启动 Edge、Chrome 或 Windows Media Player 运行清单里的一项，以内核的作业计数增量为主证据，另收页面的结果行、浏览器经开发者工具协议（CDP）报的解码器名与视频能力、关闭 GPU 沙箱时的用户态驱动日志，判 `pass`、`fail` 或 `info`。
  - 电脑侧脚本（`tools/board/r-vid-apps.sh`）：把页面、短片与运行器复制到开发板，逐项运行并按时刻拍 Linkr 截图。
  - 有可见窗口，要控制台用户已登录，不进回归一步。

## 边界

- 各探针的组、每一项的含义与判据归[解码探针](../vdecprobe/README.md)与[编码探针](../vencprobe/README.md)；回归一步只调用它们、读它们的 `RESULT` 行。
- `gpudiag state` 的计数行格式归[视频平台诊断](../../platform/diagnostics/reference.md)。
- 两个专利开关的位置与取值规则归[D3D11 视频能力](../../d3d11-video/caps/reference.md)。
- 浏览器选硬件编码 MFT 的条件归[硬件 MFT 的系统规则](../../encode/hmft/platform.md)。
- 一致性码流的逐帧比对、电脑上的寄存器对照、持续负载与长循环不在回归一步里；相机应用录像与 Xbox Game Bar 录屏不在应用验证里（开发板没有装 Game Bar，见 [platform.md](platform.md)）。

## 代码位置

| 内容 | 位置 |
|---|---|
| 回归一步：参数、前置检查、计划、会话 0 与会话 1 的调用、计数与内核日志的核对、汇总 | `tools/board/vid-regress.ps1` |
| 回归一步的纯函数：`RESULT` 行的解析与判定、`kmtsmoke` 的判定、计数行的解析与增量、计数判定、运行状态、开关读数、计划与计划行、会话 1 的 `cmd.exe` 参数、会话 1 计划任务的启动方式（动作、`LogonType`、`RunLevel`）、内核日志的 `E` 行种类、内核日志新写的一段从哪里读（含轮转）、汇总行 | 同一文件的 `Get-ProbeResult`、`Get-ProbeVerdict`、`Get-KmtsmokeVerdict`、`Get-VideoJobs`、`Get-VideoJobsDelta`、`Get-JobsVerdict`、`Get-VidRunState`、`Get-SwitchState`、`Get-VidRegressPlan`、`Format-PlanItem`、`Get-Session1CmdArgs`、`Get-Session1Launch`、`Get-EKinds`、`Get-KlogReadPlan`、`Get-RunVerdict` |
| 短片的生成与图样公式 | `mesa/tests/vdecprobe/vdecvecgen.c` 的 `-mp4`；`mesa/tests/vdecprobe/vdecprobe_gen.h` 的 `VpgClipLuma` |
| 测试页与它们的 Node 自测 | `mesa/tests/vidapps/`（`vid-common.js`、四张 `.html`、`vid-selftest.js`） |
| 应用验证的运行器：清单、参数、计划任务、计数、CDP、用户态驱动日志、判定 | `tools/board/vid-apps.ps1` |
| 运行器的纯函数 | 同一文件的 `Get-VidAppCatalog`、`Format-VidAppCase`、`Get-VidAppArgs`、`Test-PageWaitingKey`、`Get-VidAppResultLine`、`Get-VideoJobs`、`Get-VideoJobsDelta`、`Get-VidRunState`、`Get-SwitchState`、`Get-UmdSectionLines`、`Get-MftListed`、`Get-VidAppPrereq`、`Get-VidAppJobs`、`Get-CdpTargets`、`Get-CdpMediaFacts`、`Get-CdpVideoCaps`、`Get-DecoderClass`、`Get-VidAppVerdict`、`Get-PackageDir` |
| 电脑侧：复制、逐项运行、Linkr 截图、汇总 | `tools/board/r-vid-apps.sh` |
| AV1 网页片源的生成、核对、清单与打包 | `tools/board/vid-av1web.py` |
| 盖板（静止纯色的全屏置顶窗口，`-ReadyFile` 报告已在屏上） | `tools/board/paint-screen.ps1` |

## 已知限制

- 已知限制：签名策略。测试签名的驱动包下，带 GPU 沙箱的 Edge 与 Chrome 拒装测试签名的 `rk3588gpu_hmft_h264.dll`（事件 3033，`Status=0xC0000428`），WebRTC H.264 编码退回 OpenH264，原因与依据见[硬件 MFT 的已知限制](../../encode/hmft/README.md#已知限制)。因此 `edge-rtc-h264`、`chrome-rtc-h264` 两项的 `video_jobs_enc` 只记录：运行器判 `RESULT info`，原因末尾写 `known limitation: signature policy …`，切片 `VID-TEST-APPS:apps` 的 `enc-edge-rtc-h264`、`enc-chrome-rtc-h264` 两条判据只核对 `RESULT info`。关 GPU 沙箱的 `edge-rtc-h264-nosb`、`chrome-rtc-h264-nosb` 两项必须通过（`video_jobs_enc` 不少于 0.9×`framesencoded`、`encimpl` 不是 OpenH264，门槛不放松），证明本驱动的 MFT 在浏览器里可用；不过时切片判 FAIL。只撤掉签名策略的 `edge-rtc-h264-3p` 仍只记录。驱动包经微软签名（例如 attestation 签名）且下一条限制消除后，带沙箱的两项改回必须通过。
- 已知限制：D3D12 视频编码器。浏览器能建 D3D12 设备时先选它自己的 D3D12 H.264 编码器，该编码器要求驱动报长期参考帧与不小于 2 的 DPB 容量。适配器类键开关 `VideoEncodeH264Ltr` 缺省开（本驱动因此报长期参考 1、DPB 容量 2），键里显式写非 1 关闭时报 0 与 1，初始化失败后 WebRTC 退回 OpenH264、不再试 Media Foundation（开发板实测 Edge 158，当时该开关缺省关；Chrome 155 没有选这一编码器），原因与依据见[硬件 MFT 的已知限制](../../encode/hmft/README.md#已知限制)。缺省切片 `VID-TEST-APPS:apps` 关 GPU 沙箱的两项仍带 `--disable-features=D3D12VideoEncodeAccelerator` 判本驱动的 MFT，`edge-rtc-h264-3p` 判 `RESULT info`；打开 `VideoEncodeH264Ltr = 1` 时的 D3D12VEA 硬件编码路径由新切片 `VID-TEST-APPS:apps-h264ltr`（`edge-rtc-h264-d3d12`、`edge-rtc-h264-d3d12-l1t2`，加像素比对与 PLI=0 判据）验证。
- Edge 的 WebRTC 解码退回 FFmpeg（`decimpl=FFmpeg_(fallback_from:_ExternalDecoder_(D3D11VideoDecoder))`）是 Edge 自己的缺陷，与本驱动和沙箱无关，三项 Edge WebRTC 都有，判据不看 `decimpl=`：第一帧带色彩空间时 WebRTC 用新配置重新初始化解码器，Edge 的解码器外壳每次初始化都新建一个 `D3DVideoDecoder`，第一次就把支持的配置表移交出去，第二次新建的解码器配置表为空，初始化回 `DecoderStatus::202`（`kUnsupportedConfig`）。依据见 [platform.md](platform.md)"解码路径与解码器名"。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 测试内容（图样、三份短片、AV1 网页片源）、测试页、盖板、取证的分层与设计选择 |
| [reference.md](reference.md) | 回归一步、应用验证运行器与电脑侧脚本的用法、参数、步骤表与输出行 |
| [platform.md](platform.md) | 浏览器与系统的外部规则：开发板上的应用、会话 1 与计划任务、解码器名、编码器的选择、WebRTC 统计、`MediaRecorder`、MSE、自动播放与屏幕录制、命令行开关 |
| [testing.md](testing.md) | 电脑自测、开发板步骤、判读与验证记录 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：无
<!-- docs-tree:deps:end -->
