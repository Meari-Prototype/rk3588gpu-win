# 与目标无关的光栅化的测试

本文写单元测试、编译结果、电脑上的探针与开发板判据。设计见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 单元测试

测名 `d3d10umd_umd_policy`，源码 `src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp` 第 21 组。覆盖：

- `ForcedSampleCount` 取 0～17 与 `0xFFFFFFFF`：panfrost 屏上只收 0、1、4、8、16（2 拒），软件屏上只收 0 与 1；`0xFFFFFFFF` 与 32 拒。
- 板上 dwm 实际送的 1（单采样目标）两种屏都收。
- 与深度模板视图、深度测试的四种组合逐值：取值 0 都不算冲突，非 0 时绑了视图或开了深度测试即冲突。
- `Is11PipelineLevel` 对等级 0～8 逐值与表外值。
- `RasterizerUsesMultisampleVariant`：开发板上 tir_cov、uavonly_fsc 的强制采样数 4 配 1 个采样绑多重采样变体；fsc1_msaa 的 1 配 4 倍目标绑多重采样变体；dwm 送的 1 配单采样目标绑原变体。另输入采样数 0 与强制采样数 3、7、32、`0xFFFFFFFF`。
- `NoAttachmentSamplesFor`：0 与 1 为 1，4、8、16 原样。`NoAttachmentFramebufferExtentFor`：等级 0～8 与表外的 9、31 逐值，各等级都非零。
- `SoftwareRasterRejectFor`：软件屏、11_x、没有颜色附件也没有深度模板、并且绑了可读写资源时给出无附件这一结果（驱动不按它返回错误）；采样数 4（以及 2、3、7、32）拒绝；只解开渲染目标、panfrost 屏与 10_x 的空帧缓冲不拒绝。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\c-x64
```

结果：`Ok: 99 / Fail: 0 / Skipped: 1`，`d3d10umd_umd_policy` 为 `OK`。

## 编译

三个架构的 D3D 用户态驱动增量构建：

| 架构 | 命令 | 结果 |
|---|---|---|
| ARM64 | `mesa\x4-panfrost.ps1 -D3d10umd -Arch arm64` | 退出码 0，`FAILED 行：共 0` |
| x64 | 同上，`-Arch x64`，`mesa\build\c-x64d3d` | 退出码 0，`FAILED 行：共 0` |
| x86 | 同上，`-Arch x86`，`mesa\build\c-x86` | 退出码 0，`FAILED 行：共 0` |

改动与新建的文件 0 警告。ARM64 增量为 0 条（`pan_cmdstream.c` 未重编）；其余告警都落在 `pan_cmdstream.c` 的编译单元（含 `pan_cmdstream.h` 等头）里，均为基线既有。x64 的构建日志里三个 panfrost 架构变体各一段，末尾都是 `7 warnings generated.`。

## 电脑上的探针

`fl11probe` 在电脑上离屏运行；`-swdll` 一列用本次构建的 x64 DLL，进程设 `RK_UMD_FL11=1` 与 `RK_D3D10_FAKE_SCREEN=pan10`。

| 命令 | 结果 |
|---|---|
| `fl11probe -warp -rep -fmt -f111 -fl 11_1` | `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1` |
| `fl11probe -warp -cs -uav -sm5 -pipe` | `RESULT pass=35 fail=0 skip=0 exit=0 fl=11_0` |
| `fl11probe -swdll <x64 DLL> -rep -fl 11_1` | `TEST device_created PASS dut=11_1 ref=11_1`；`RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1` |
| `fl11probe -swdll <x64 DLL> -cs -uav` | `RESULT pass=21 fail=0 skip=0 exit=0 fl=11_0` |

## 开发板判据

探针进程在 ssh 会话里设开关，离屏运行。开发板上的结果见"验证记录"。

- `tir_cov`：强制采样数 4、8、16 的覆盖位数与 WARP 逐像素相同；2 只打印差的像素数，不进判据。
- `uavonly_fsc`：只绑可读写资源、强制采样数 0、1、4、8、16 的结果与 WARP 逐纹素相同；大偏移一项在看门狗内完成。
- `fsc1_msaa`：4x 多重采样渲染目标配强制采样数 1，解析后与 WARP 逐像素相同，清除覆盖全部 4 个采样。
- 强制采样数 1 配 4x 目标、SampleMask=0x1：读回 4 个采样，只有 0 号被写；着色器把 `SV_Coverage` 写到输出，读回为 1。
- 10_1 设备上不绑附件的绘制：遮挡查询计数不为 0；原有三类无附件短复现仍通过。
- 进程日志里没有 `OutputMerger: ForcedSampleCount=... (undefined combination in D3D11.1, drawing anyway)` 行时，说明这几项都在没绑深度模板视图的帧缓冲上执行（预期）。
- 发射帧缓冲描述符时每种取值一行：`panfrost: framebuffer descriptor ForcedSampleCount batch=… descriptor=… fb_samples=… attachments=…`。`tir_cov` 与 `uavonly_fsc` 在强制采样数 4 时期望 `batch=4 descriptor=4 fb_samples=1`；`fsc1_msaa` 期望 `batch=1 descriptor=1 fb_samples=4`。
- 软件屏上 `uavonly_fsc` 与 `fsc1_msaa` 记 SKIP：前者是片元执行器不写覆盖，读数停在 0；后者是 softpipe 不支持 `sample_count` 大于 1（建资源回 `0x8007000e`）。`tir_cov` 在软件屏上仍因强制采样数大于 1 记 SKIP。无附件帧缓冲在软件屏上仍然装上，顶点着色器写可读写资源的项继续通过。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-05 | 0.0.1105.405 | 开关开，ARM64、x64、x86 结果相同：`tir_cov`、`uavonly_fsc`、`fsc1_msaa` 都 PASS。日志有 `batch=4 descriptor=4 fb_samples=1`（8、16 同样）与 `batch=0 descriptor=0 fb_samples=4 attachments=1`，没有 `batch=1` 行；有 `ForcedSampleCount>1 with a render target: fragment coverage widened to all samples` 行 |
| 2026-11-05 | 0.0.1105.405 | 开关不设：dwm 日志有 `ForcedSampleCount=1 accepted, rasterized at the pixel center with the single-sample variant` 与 `batch=0 descriptor=0 fb_samples=1 attachments=1`；Linkr 截图是桌面 |
