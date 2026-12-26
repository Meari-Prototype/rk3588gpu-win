---
id: VID-ENC-HMFT
title: 硬件 MFT
paths:
  - mesa/build.ps1
  - mesa/tests/hmftprobe/hmftprobe.c
  - mesa/tests/hmftprobe/hmfttest.c
  - mesa/tests/hmftprobe/hmfttest.def
  - mesa/tests/hmftprobe/hmftreg.h
  - mesa/tests/hmftprobe/hmftenc.c
  - mesa:src/gallium/frontends/mediafoundation/mftransform.cpp
  - mesa:src/gallium/frontends/mediafoundation/encode.cpp
  - mesa:src/gallium/frontends/mediafoundation/encode_h264.cpp
  - mesa:src/gallium/frontends/mediafoundation/encode_hevc.cpp
  - mesa:src/gallium/frontends/mediafoundation/mfpipeinterop.cpp
  - mesa:src/gallium/frontends/mediafoundation/hmft_entrypoints.h
  - mesa:src/gallium/frontends/mediafoundation/IDL/dx12enchmft_p.h
  - mesa:src/gallium/drivers/d3d12/d3d12_video_enc.cpp
  - mesa:src/gallium/drivers/d3d12/d3d12_video_enc.h
  - mesa:src/gallium/drivers/d3d12/d3d12_video_screen.cpp
---
# 硬件 MFT

用 mesa 上游的 Media Foundation 编码前端编出硬件编码 MFT，MFT 经 D3D12 用户态驱动使用编码核。前端只在必需处改动（例如没有设备管理器时也接受输出、输入类型，见 [platform.md](platform.md) 的 Chromium 一节）；本小模块负责构建档、端到端编码探针与查证。注册与随驱动包打包归 [MFT 注册](../registration/README.md)。

- 文档状态：部分现状。已写：平台规则、设计、测试。

## 职责

- 负责：用 mesa 上游的 Media Foundation 编码前端编出硬件编码 MFT，维护构建档与上游前端的必需改动，并提供枚举探针、测试 MFT 与端到端编码探针来查证枚举、激活与编码。
- 不负责：MFT 的注册键与随驱动包打包，归 [MFT 注册](../registration/README.md)（`VID-ENC-REG`）。
- 不负责：编码指令、码率控制与寄存器写表，归 [D3D12 视频接口](../../d3d12-video/ddi/README.md)（`VID-D12V-DDI`）与各编码寄存器模块。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/build.ps1` 的 `-Hmft` 档 | 从上游源码编出 `msh264enchmft.dll` 与 `msh265enchmft.dll`（ARM64 与 x64），产物与 `source.txt` 进 `mesa/out/<时间>-hmft/<架构>/` |
| `mesa/tests/hmftprobe/hmftprobe.c` | 枚举探针：枚举与激活硬件视频编码 MFT；在开发板上注册与注销测试 MFT；电脑上的自测 |
| `mesa/tests/hmftprobe/hmfttest.c`、`hmfttest.def` | 最小测试 MFT：一个进程内 COM 类，只实现 `IMFTransform`，不编码 |
| `mesa/tests/hmftprobe/hmftreg.h` | 两个编码 MFT 的 CLSID、友好名、文件名与注册值；`hmftprobe` 与 `hmftenc` 共用 |
| `mesa/tests/hmftprobe/hmftenc.c` | 端到端编码探针：直接装 MFT 的 DLL、经系统枚举激活或经 Sink Writer 选编码器，编一段 H.264 或 HEVC，核对帧数、语法与 H.264 的 PSNR |
| mesa 的 `src/gallium/frontends/mediafoundation/` 下 `mftransform.cpp`、`encode.cpp`、`encode_h264.cpp`、`encode_hevc.cpp`、`mfpipeinterop.cpp`、`hmft_entrypoints.h`、`IDL/dx12enchmft_p.h`；`src/gallium/drivers/d3d12/` 下 `d3d12_video_enc.cpp`、`d3d12_video_enc.h`、`d3d12_video_screen.cpp` | 上游 Media Foundation 编码前端与 gallium d3d12 驱动里本驱动必需的改动（相对 `mesa-26.0.8` 修改过的文件，改了什么用 `git diff mesa-26.0.8 gpu-win -- <文件>` 看） |

## 已知限制

- 测试签名的驱动包下，缺省设置的 Edge 与 Chrome 的 WebRTC 与 `MediaRecorder` H.264 编码不用本驱动的 MFT，退回软件编码器 OpenH264：浏览器的 GPU 进程降权后只装载微软签名的映像，查编码能力时激活本 MFT 要装 `rk3588gpu_hmft_*.dll`，映射时被拒（代码完整性事件 3033，`Status=0xC0000428`），H.264 一个支持档也不报。驱动包经微软签名（例如 attestation 签名）后不受签名策略所限，但仍受下一条限制。签名由系统在映射映像时核对，驱动与 mesa 改不了。开发板判据里带 GPU 沙箱的两项只记录、关 GPU 沙箱的两项必须通过，见[应用验证的已知限制](../../testing/apps/README.md#已知限制)；WebGPU 的同类限制见 [WebGPU 的已知限制](../../../d3d12/system-layers/webgpu/README.md#已知限制)。
  - 开发板读数：`CIEVENT edge` 行`msedge.exe` 拒装 `rk3588gpu_hmft_h264.dll` 七次、`rk3588gpu_umd12.dll` 三次，均为 `RequestedPolicy=8 ValidatedPolicy=1 Status=3221226536`（即 `0xC0000428`，`STATUS_INVALID_IMAGE_HASH`）。MFT 即使装上，建 D3D12 设备还要装 `rk3588gpu_umd12.dll`，同样被拒。
  - Chromium 源码：沙箱进程的启动后缓解含 `MITIGATION_FORCE_MS_SIGNED_BINS`，例外只有 `--allow-third-party-modules` 与四类不含 GPU 的进程 [参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:501-510]；启动后缓解在 `LowerToken` 的最后一步打开 [参考: ext-src\chromium-gpu-sandbox-2\sandbox\win\src\target_services.cc:126-153]；Windows 上 GPU 进程查编码能力依次试 D3D12 与 Media Foundation 两个工厂 [参考: ext-src\chromium-media-select\gpu_video_encode_accelerator_factory.cc:221-250]；Media Foundation 激活编码器失败只写 `DVLOG`，这一编码器不报支持档 [参考: ext-src\chromium-mf-encode\mf_video_encoder_shared_state.cc:45-50]。
- 浏览器能建 D3D12 设备时（关 GPU 沙箱、带 `--allow-third-party-modules`，或驱动包取得微软签名之后），Edge 158 的 WebRTC H.264 编码仍退回 OpenH264：浏览器先选它自己的 D3D12 H.264 编码器，不用本 MFT。编码器工厂先试 D3D12、后试 Media Foundation，特性 `D3D12VideoEncodeAccelerator` 缺省打开；本驱动的 D3D12 用户态驱动报 H.264 编码（本 MFT 就经它编码，不能不报），浏览器因此选中 D3D12 编码器。该编码器初始化时要求驱动报长期参考帧（第 42 类 `CODEC_PICTURE_CONTROL_SUPPORT` 的 `MaxLongTermReferences` 不为 0）与不小于 2 的 DPB 容量，本驱动报 0 与 1（[D3D12 视频接口的设计](../../d3d12-video/ddi/design.md)"编码 15 类的回答"），初始化失败之后浏览器不再试 Media Foundation，WebRTC 换软件编码器。消除这一限制要驱动实现 H.264 的长期参考帧与两帧以上的 DPB，或浏览器在报支持档时就核对这两项。开发板判据里关 GPU 沙箱的两项另带 `--disable-features=D3D12VideoEncodeAccelerator`，编码走 Media Foundation，判的仍是本 MFT；`edge-rtc-h264-3p` 保留缺省特性，只记录（[应用验证的已知限制](../../testing/apps/README.md#已知限制)）。
  - 开发板实测（Edge 158.0.4370.61）：关 GPU 沙箱与只撤掉签名策略的两次，代码完整性事件 3033 都是 0 条，`chrome_debug.log` 各有 5 行 `d3d12_video_encode_h264_delegate.cc` 的 `EncoderStatus::The given encoder configuration is not supported by the encoder.: D3D12VideoEncoder doesn't support long term reference for H264` 与 WebRTC 的 `[VESFW] Hardware encoder initialization failed with error code: WEBRTC_VIDEO_CODEC_FALLBACK_SOFTWARE`，编码计数 +0。同一次开机 Chrome 155 关 GPU 沙箱选了本 MFT（`MediaFoundationVideoEncodeAccelerator (Microsoft AVC DX12 Encoder HMFT)`，编码计数 +560）。
  - 依据：编码器工厂的次序 [参考: ext-src\chromium-media-select\gpu_video_encode_accelerator_factory.cc:219-250]；特性缺省打开 [参考: ext-src\chromium-media-apps\media_switches.cc:1580-1583]。本机没有 `d3d12_video_encode_h264_delegate.cc` 的源码，要求取自本机安装的 Edge 158.0.4370.61 与 Chrome 158.0.8127.108（x64）的反汇编：`InitializeVideoEncoder` 查第 42 类（H.264）之后，`MaxLongTermReferences` 为 0 即返回上面那条原因（源码第 622 行，与开发板日志的行号相同）；接着核对 `MaxDPBCapacity`，两条分支所需容量都不小于 2（原因串 `D3D12VideoEncoder only support DPB capacity %u, got %u` 与 `D3D12VideoEncoder require DPB size >=2 to support manual reference control, got %u`，源码第 642、650 行）。初始化在工厂已返回这一编码器之后才失败，所以工厂不接着试 Media Foundation（失败之后没有 Media Foundation 编码器的日志）[推断]。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [platform.md](platform.md) | Media Foundation 对没有优先级证书的硬件 MFT 的枚举、排序、按适配器归属、激活与核验规则；Chromium 的选择条件；上游前端注册的结果；其它系统使用者 |
| [design.md](design.md) | 构建档：开关、meson 参数与取舍、工具链、产物与 `source.txt`、依赖核对；上游前端向本驱动发出的编码能力查询与本驱动的回答；设计选择 |
| [testing.md](testing.md) | 枚举探针、测试 MFT 与端到端编码探针的用法、电脑上的自测与对照读数、开发板判据、验证记录 |
| [board-checks.psd1](board-checks.psd1) | 开发板判据 `chromium` 切片：照 Chromium 取 H.264 硬件编码器，第一个是本驱动的 MFT，设备管理器之前的能力查询成功，按 Chromium 的次序编码通过；`d3d11-input` 切片：HMFT 的 D3D11 输入路径逐帧对照；`hevc-x86` 切片：32 位进程的 HEVC 逐帧期望（逐帧片头期望整体写 `VPC_H265_NOCARE` 之后在板上重跑） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `hmftprobe selftest` | 测试 MFT 的注册、枚举与激活的 16 项核对 | `mesa\tests\out\x64\hmftprobe.exe selftest mesa\tests\out\x64\hmfttest.dll` |
| L2 | `mediafoundation 单测` | 上游前端的 gtest：软件样本编码、CodecAPI、D3D11 输入路径（每帧一张只带 `D3D11_BIND_RENDER_TARGET` 的 NV12 纹理，走拷贝面与共享栅栏；只核帧数进出与不挂起，两遍编码的降采样 blit 的等待值在电脑上开不起来，要上板用 `hmftenc -input gpu` 判） | `mesa\build\e-hmft-x64` 配 `-Dgallium-mediafoundation-test=true` 后跑 `src\gallium\targets\mediafoundation\msh264enchmft_test.exe` |
| L2 | `hmftenc` | 端到端编码：帧数、语法与 H.264 的 PSNR | `hmftenc.exe -codec h264 -enum`（HEVC 换 `-codec hevc`） |
| L3 | `VID-ENC-HMFT:chromium` | 照 Chromium 取 H.264 硬件编码器，第一个是本驱动的 MFT，按 Chromium 的次序编码 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-HMFT:chromium` |
| L3 | `VID-ENC-HMFT:d3d11-input` | HMFT 的 D3D11 输入路径：四步 `hmftenc` 各逐帧对照图样（`gpu`、1920×1080、共享纹理、Sink Writer） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-HMFT:d3d11-input` |
| L3 | `VID-ENC-HMFT:hevc-x86` | 32 位进程的 HEVC 逐帧语法（逐帧片头期望整体写 `VPC_H265_NOCARE`），同进程的 H.264 与 ARM64 的 HEVC 作对照 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-HMFT:hevc-x86` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：[D3D12 视频接口](../../d3d12-video/ddi/README.md)（`VID-D12V-DDI`）
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）
<!-- docs-tree:deps:end -->
