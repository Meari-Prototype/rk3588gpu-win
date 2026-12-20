# 10 位输出的测试

上级：[10 位输出](README.md)。设计见 [10 位输出的设计](design.md)，接口见 [10 位输出接口参考](reference.md)。

本文件写 10 位输出在电脑上的单测、经 D3D11 视频接口的开发板测试与验证记录。

## 单元测试

都登记在 mesa 源码树的 `src/rockchip/vcore/meson.build`（套件 `rkvcore`；`d3d10umd_video_b10_nir` 一个仍在 `src/panfrost/lib/kmod/meson.build`），只在 x64 主机上运行，不需要安装本驱动。在 `rk3588gpu-win` 目录下运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <x64 构建目录>
```

结果在构建目录的 `meson-logs\testlog.txt`，末尾的汇总行 `Fail: 0`。

| 组名 | 被测的部分 | 与 10 位输出有关的覆盖 |
|---|---|---|
| `d3d10umd_video_b10_state` | `VideoB10State.h` | 解码单元的紧凑区地址与行距、每层两次绘制的规划、CPU 参照拆包（紧凑 10 位与 NV12 → P010）；输入含开发板实测的 VP9 profile 2 输出字节与宽除以 4 余 0～3 的手算行 |
| `d3d10umd_video_b10_nir` | `VideoB10Nir.h` | 转换片元着色器的拆包算式经常量折叠与 CPU 参照逐位相同；8 个变体用开发板的 GPU 号照 gallium panfrost 建片元着色器状态与编缺省变体的次序编出机器码（系统值与资源下标两步用驱动的同一份实现），途中在驱动断言 `first_ubo_is_default_ubo` 的同一处核这一位 |
| `d3d10umd_video_format` | `VideoFormat.h` | P010 解码纹理每层的紧凑区布局（176×144、1920×1080，单层与 17 层） |
| `d3d10umd_video_hevc_state` | `VideoHevcState.h` | HEVC Main10 一段（`hevc-main10-320x240`，6 帧，本机硬件编码器出的码流）按紧凑区的位深 10 组库输入，写表与数据文件逐字节相同；10 位码流而输出目标是 NV12 时拒绝，紧凑区收 8 位与 10 位 |
| `d3d10umd_video_vp9_state` | `VideoVp9State.h` | VP9 profile 2 一段（`vp9-conf-10bit-yuv420`，160×90，11 帧，与 VP9 寄存器库 profile 2 单测同一份数据）逐帧位深为 10；按 D3D11 一侧计算出的 P010 紧凑区（行距 256、对齐高度 128、色度紧接亮度）与数据文件的输出布局相同，按这份布局组出的写表与数据文件逐字节相同；NV12 输出收 10 位帧拒绝 |
| `d3d10umd_video_caps` | `VideoCaps.h` | HEVC Main10 与 VP9 profile 2 只报 P010，HEVC 受 `VideoDecodeHevc` 管 |

## 开发板测试

工具是解码探针的 `-d3d11caps` 与 `-d3d11dec` 两组（步骤与各项的含义见 [解码探针的测试](../../testing/vdecprobe/testing.md)），与 10 位输出有关的项：

- `caps_format_hevc`：HEVC Main 只对 NV12 为真，Main10 只对 P010 为真（`VideoDecodeHevc` 为 1 时；为关时加 `-expect-hevc off`）。
- `caps_format_vp9p2`：VP9 profile 2 只对 P010 为真（内核没有为视频上电时加 `-expect-video off`，三次查询都应失败）。
- `dec_hevc_main10`：10 位一段经 Main10/P010 解进 17 层 P010 数组，逐帧读回 P010 按 16 位小端字节算 CRC32，与 `-hevc` 组把紧凑 10 位拆成 P010 再算的期望相同。这一项是紧凑区 → P010 转换的逐帧判据。
- `dec_vp9p2_build`：建 1280×720 的 VP9 profile 2/P010 解码器、10 层 P010 解码纹理与每层一个输出视图，全部建成即通过。

判据：上述各项 `PASS`；用户态驱动日志里 Main10 解码器的第一帧是 `video: EndFrame hevc decoder … bits=10 compact=1`，没有 `video: EndFrame FAIL … field=video->3D`、`field=P010 convert` 与 `video: P010 convert` 的拒绝行；拆设备时的合计行 `video: P010 convert totals converted=<帧数> …` 里拒绝各项为 0。

失败查法：

- 进程在 `dec_hevc_main10` 的第一帧之后退出、标准错误有 `Assertion failed: s->info.first_ubo_is_default_ubo, file …pan_shader.c`：转换着色器的 NIR 没有置这一位（见设计的"转换的做法"）。单测 `d3d10umd_video_b10_nir` 在同一处核这一位。
- `dec_hevc_main10` 的 CRC 不符而 `-hevc` 组的同一段通过：解码单元的写法相同（同一份写表口径），差在紧凑区的地址或转换。先看 `EndFrame hevc decoder` 行的 `compact=1` 与 `bits=10`；`compact=0` 表示输出目标没有取到紧凑区（资源不是带 `BIND_DECODER` 的 P010）。再看有没有 `P010 convert` 的拒绝行。
- 只有 Y 平面对、UV 平面错，或反过来：查色度的那一次绘制（`b10PlanLayer` 的色度目标与 `R16G16_UINT`）。
- 第一帧对、之后的帧错：查参考表面的地址是否也取紧凑区（表面号表记的是输出目标回调给出的亮度地址）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-14 | 未上板 | 电脑上 x64 单测 `Ok: 169 Fail: 0 Skipped: 1`；本机 `vdecprobe -d3d11caps -d3d11dec -anyadapter` `RESULT pass=22 fail=0`（对别家显卡，核对探针一侧，本驱动的项记 `SKIP`） |
| 2026-11-14 | 30.0.1114.1357 | 不通过：能力两档通过（`HEVC Main10` 只收 P010，`caps_formats` 的 P010 有 `DECODER_OUTPUT`）；`-d3d11dec` 三个架构都在 `dec_hevc_main10` 第一帧 `BeginFrame` 之后退出，`Assertion failed: s->info.first_ubo_is_default_ubo`（`src/gallium/drivers/panfrost/pan_shader.c`），即紧凑区到 P010 的转换编着色器时；此前的 8 位各项通过，内核日志无错 |
| 2026-11-14 | 30.0.1114.1518 | 通过：`-d3d11dec` 在 ARM64、x64、x86 上 `fail=0`；HEVC Main10 经紧凑区到 P010 的转换逐帧正确；AV1 10 位由后处理器直接写 P010（`bitDepth=10 outputFormat=104 … stride=1280`），与 8 位共 58 个显示帧 MD5 都与参照相同；没有转换的拒绝行，内核日志无超时、页错误与引擎复位 |
