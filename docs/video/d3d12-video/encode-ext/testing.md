# 编码扩展的测试

本文件写编码扩展的单测程序与覆盖、探针里本模块新增的五项、开发板判据与判读，以及验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

配置块的格式与生成在编码库的单测里，QP 图的录制与执行在 D3D12 前端的单测里，结果项的版本与 0xE0A 的分版本在 GPU 内核驱动的主机单测里。

| 程序 | 覆盖 |
|---|---|
| `venc_roi_test` | `venc_roi_size` 的五个尺寸与两种标准（项数、两块字节数、QP 行距：H.264 1920×1080 基础 65,280、QP 16,320；HEVC 1920×1080 基础 32,640、QP 130,560、行距 192）；H.264 全 0 相对图两块全 0；(119, 67) 取 −10 时基础块偏移 65,272 的 8 字节为 `0x4000000000000000`、QP 块偏移 16,318 为 `0x7600`；352×288 的 (21, 17) 取 +5 时下标 429 的 QP 项为 `0x0500`、图外各项为 0；1280×720 绝对全 30 时每个图内宏块的 QP 项为 `0x9E00`、基础字 bit62 为 1；绝对 0 一项为 `0x8000` 且调整位为 1；HEVC 64×64 均匀 +5 时 85 项为 `0x0500`、基础第 13～15 字为 `0xFFFFFE00`、`0xFFFFFFFF`、`0x3FFFFFFF`，没有 `force_split`；HEVC 64×64 光栅第 0 个 cu16 取 −8 时下标 0～3 与 64 为 `0x7800`、`force_split` 位 420 与 424；HEVC 1920×1080 的 (5, 6) 取 +3 时字节偏移 6,098 的 QP 项为 `0x0300`；HEVC 1280×720 最后一行图块取 +4 时 CTU 第 11 行越出画面的三行 cu16 取 +4、该 CTU 行没有因裁剪置 `force_split`；拒绝路径（项数 8,159、相对 52、绝对 −1、基础容量少 1 字节、宽 4,098）的原因码与 `Err` 的字段与取值 |
| `venc_ext_test` | 写表的 ROI 段：`Roi` 为空时与改动前逐条相同；H.264 1920×1080 固定 QP 30 给同一个 `Roi` 时 `0x02C8` 与 `0x02CC` 的地址（带地址标志）、`0x0300` 的 bit1、`0x0390` 的 bit0、八个区的 0～51 与 `qpmap_mode`、地址条目数多 2；码率控制开时八个区取码率出参；HEVC 同一组；拒绝（地址 0、地址未按 8 对齐、下限大于上限、上限大于 51）；`venc_d3d12_h264_frame` 的 QP 图项数（8,160 通过、8,159 按 17 拒绝且字段为 `QPMapValuesCount`、0 通过）；`venc_d3d12_rc_mode` 对 `ABSOLUTE_QP_MAP` 返回固定 QP 模式、对 QVBR 仍按 19 拒绝 |
| `venc_h265_frame_test` | HEVC 写表的 ROI 段：两块地址与两个使能、八个区的上下限取 `VENC_ROI` 的两个值、`qpmap_mode` 为 1，不开时逐条相同 |
| `venc_vectors_test` | 不开 ROI 时逐帧写表与向量数据逐字节相同（向量数据不改） |
| `venc_rc_test` | 码率控制的既有用例（CBR、VBR 与重配置）不改期望即通过；八个区的上下限取码率出参一条在 `venc_ext_test` 与 `venc_h265_frame_test` 里核对 |
| `d3d12_video_caps_test` | 综合查询的支持位 0x343 与 `_0080_2` 的 0x43；`QPMapRegionPixelsSize` 两种标准都报 16；第 36 类收 `ABSOLUTE_QP_MAP`、不收 QVBR；QP 图随启用的视频特性版本：码率模式 0～4 在版本 0、30（开发板实测）、40、41、44 下各查一遍，低于 41 时第 36 类回 `ABSOLUTE_QP_MAP` 不支持并写 `qp-map-video-version` 原因行，第 41 类支持位 0x303、块边长 0，`ENABLE_DELTA_QP` 判 0x40；第 45 类取开发板实测的 `RateControl mode=0 flags=0x0 bytes=4`（指针为空）在版本 44 下收、在版本 30 下判 0x20，指针非空而 `DataSize` 8 判 0x40；第 54 类取 CPU 缓冲的 QP 图照 45 类回答，GPU 纹理 QP 图、脏区域、运动搜索、帧分析分别置 0x2000、0x4000、0x8000、0x10000；码率标志收 `ENABLE_DELTA_QP` 与 `ENABLE_QP_RANGE`、仍拒 `FRAME_ANALYSIS`；第 39 类的 L0 含 ROI 两槽（H.264 1920×1080 为 13,619,200、HEVC 为 7,286,784） |
| `d3d12_video_enc_test` | 录制：H.264 1920×1080、CQP 30、`ENABLE_DELTA_QP`、8,160 项（左半 +10）的记录为 8,160 项、相对、八个区 0～51；8,159 项、空指针、第 100 项取 52 三条都置 `E_INVALIDARG` 并写字段、期望值或下标与取值；没有标志而带图时不置错误、记录不带图、原因行只写一次；`ABSOLUTE_QP_MAP` 全 34（1280×720、3,600 项）的记录为绝对、帧 QP 34；`ABSOLUTE_QP_MAP` 的参数描述取开发板实测的 `DataSize` 4、指针为空时仍正常录制，指针非空而 `DataSize` 8 时置列表错误并写字段与取值；`ABSOLUTE_QP_MAP` 而项数为 0 时置列表错误；建堆的第四块为两槽（H.264 2 × 81,920、HEVC 2 × 737,280），第四块创建失败时前三块逆序拆掉并写原因 |
| `d3d12_video_enc_exec_test` | 执行：取槽、写两块、`MemoryBarrier()` 之后交 `VENC_ROI`；槽里的字节与直接调用 `venc_roi_build` 相同，提交的写表按下发的 32 位地址读到这一槽；结果取回后槽空闲；提交失败、0xE0A 失败、`finish_ext` 失败、`venc_roi_build` 失败四条路径之后两槽都空闲；两槽占满时等到 2,500 ms 后该帧元数据错误位为 1、原因行写 ROI 槽、两槽复原；超标重编的两遍用同一个槽与同一份内容；统计换算（IDR 帧 8,160 与 0、P 帧之和 8,160、HEVC 的各级 CU）；有效位掩码（`PnumI16` 为 `0xFFE00010` 时取 `0x10`）；内核回版本 2 时两项为 0 且原因行一次 |
| `d3d12_video_enc_e2e_test` | 端到端：带图的一帧从录制走到解析（H.264 1280×720，CQP 26，`ENABLE_DELTA_QP`，左半 +6 的 3,600 项图）：槽里的两块与直接调用 `venc_roi_build` 相同，写表按槽的两个 32 位地址读到两块，平均 QP 为 29，两项计数填入；不带图的既有用例不改期望即通过 |
| `pan_wddm_kmod_video_test` | 0xE0A 以 96 字节出参调用，内核的 `Version` 3 与 2 都原样交出；版本 2 的 64 字节只含前 64 字节的字段，与不追加计数的布局逐字节相同 |
| `hosttest_core` | 结果项的偏移（`UserSeq` 56、`PnumP64` 64 至 `PnumI4` 92）与 96 字节；填一项时前 64 字节与版本 2 逐字节相同、八个计数按原值存；出参容量 64 与 96、128 的分版本；JPEG 编码核的八个计数为 0；没有读到时八个计数为 0 |

### 命令

构建并运行（在仓库根目录，`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target "venc_roi_test venc_ext_test venc_h265_frame_test venc_vectors_test venc_rc_test d3d12_video_caps_test d3d12_video_enc_test d3d12_video_enc_exec_test d3d12_video_enc_e2e_test pan_wddm_kmod_video_test"
```

```powershell
<构建目录>\src\rockchip\venc\venc_roi_test.exe
```

其余程序逐一运行，路径按所在目录取：编码库在 `src\rockchip\venc\`，D3D12 前端在 `src\panfrost\d3d12\`，kmod 在 `src\panfrost\lib\kmod\`。末行分别是 `venc_roi: all passed`、`venc_ext: all passed`、`venc_h265_frame: all passed`、`venc_vectors: all passed`、`venc_rc: all passed`、`d3d12_video_caps_test: PASS (0 checks failed)`、`d3d12_video_enc_test: PASS (0 checks failed)`、`d3d12_video_enc_exec_test: PASS (0 checks failed)`、`d3d12_video_enc_e2e_test: PASS (0 checks failed)`、`RESULT PASS`。

驱动产物的 ARM64 只核链接，结果为 0 警告：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src mesa\src\mesa-26.0.8 -BuildDir <ARM64 构建目录> -DriverDir driver -Target rk3588gpu_umd12
```

内核的主机单测（仓库根目录下）：

```powershell
pwsh -NoProfile -File test\run-core.ps1
```

结果在 `test\out\core\hosttest_core.txt`，末行是通过的 `RESULT` 行。

### 真实输入

- QP 图按上游 mesa 的 d3d12 驱动的填法构造：项数按 `QPMapRegionPixelsSize` 向上取整，取值夹在 ±51 [参考: ext-src/mesa-main/src/gallium/drivers/d3d12/d3d12_video_enc.cpp:5278-5326]。H.264 一侧的图是 8 位、范围 −51～51 [参考: ext-src/mesa-main/src/gallium/drivers/d3d12/d3d12_video_enc_h264.cpp:385-405]。
- 0xE0A 出参的前 64 字节取开发板实测的一帧，与[视频编码的测试](../encoder/testing.md)的"真实输入"同一组值。
- 编码库不收的取值各输入一遍：码率模式 `ABSOLUTE_QP_MAP`（枚举首值 0）与 QVBR、码率标志 0。
- 八个分块计数的期望值按设想值与边界值构造（例如 IDR 帧 {8,160, 0, 0, 0, 0, 0x1FE0, 0x7F, 0x1}）。

## 探针 `-venc`

用法与判据见[D3D12 视频探针](../../testing/d3d12probe-video/README.md)。探针离屏运行，不建可见窗口，不绘制画面。

```powershell
d3d12probe.exe -venc -expect-h264e on -expect-hevce on
```

新增五项：

| 项 | 配置 | 判据（每帧读元数据） |
|---|---|---|
| `venc_h264_qpmap` | H.264 1920×1080，CQP 30，`ENABLE_DELTA_QP`，图左半（块列 0～59）取 +10、右半 0，10 帧 IPPP | 每帧 `AverageQP` 为 35；第一帧字节数小于同配置不带图的对照；回读解码的 PSNR 不低于该档下限减 3 dB |
| `venc_hevc_qpmap` | HEVC 1920×1080，其余同上 | 每帧 `AverageQP` 为 35；另两条同上 |
| `venc_h264_absmap` | H.264 1280×720，`ABSOLUTE_QP_MAP`，图全 34，10 帧 | 每帧 `AverageQP` 为 34 |
| `venc_stats_h264` | H.264 1920×1080，CQP 26，10 帧 | IDR 帧 `IntraCodingUnitsCount` 为 8,160、`InterCodingUnitsCount` 为 0；P 帧两项之和为 8,160；`SkipCodingUnitsCount` 与两个运动矢量均值都为 0 |
| `venc_stats_hevc` | HEVC 1920×1080，CQP 26，10 帧 | IDR 帧 `InterCodingUnitsCount` 为 0 且 `IntraCodingUnitsCount` 大于 0 |

- 能力里没有 `RATE_CONTROL_DELTA_QP_AVAILABLE`（0x40）时，`venc_h264_absmap` 写 `SKIP reason=absolute_qp_map_not_reported`，其余四项写 `SKIP reason=qpmap_not_reported`，不判失败。开发板运行时启用视频特性版本 30 时就是这一支：本驱动只在启用的版本不低于 41 时报 QP 图，开发板实测 30，Mesa 的 D3D12 编码驱动同一条判定也按 41 分界，见 [platform.md](platform.md) 的“运行时对 QP 图的核对”。
- 别家显卡上五项写 `SKIP reason=driver_specific_value`。
- 明细行写每帧的 `AverageQP`、两项计数与字节数（英文）。
- 原五项（`venc_h264_cqp`、`venc_h264_cbr`、`venc_nonref`、`venc_hevc_cqp`、`venc_hevc_cbr`）的判据与用法见同一文档。

## 开发板判据

驱动包带本模块的内核与 D3D12 用户态驱动。内核开关 `VideoEnable` = 1、`VideoEnc` = 1 写在服务键 `Parameters`；专利开关 `VideoEncodeH264` = 1、`VideoEncodeHevc` = 1、`VideoDecodeH264` = 1、`VideoDecodeHevc` = 1 写在适配器键。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。全部步骤离屏，无可见画面。

1. 能力：`d3d12probe-arm64.exe -vcaps -expect-h264e on -expect-hevce on`。先读驱动日志的 `pfnEnableExtendedFeature: video feature (2) version <n> enabled`（开发板实测 `<n>` 为 30），按运行时启用的视频特性版本分两支。版本低于 41（开发板实测为 30）时：`_0083_0`、`_0082_0` 与 `SUPPORT1` 为 0x303，`_0080_2` 为 0x03；第 36 类的 `ABSOLUTE_QP_MAP` 回答不支持；HEVC 的 `QPMapRegionPixelsSize` 为 0。版本不低于 41 时：`_0083_0`、`_0082_0` 与 `SUPPORT1` 为 0x343，`_0080_2` 为 0x43，第 36 类的 `ABSOLUTE_QP_MAP` 回答支持，HEVC 的 `QPMapRegionPixelsSize` 为 16。两支共同判第 39 类 `ENCODER_HEAP_SIZE` 的 L0 在 1920×1080 上 H.264 为 13,619,200、HEVC 为 7,286,784。依据：QP 图的答复只在启用的版本不低于 41（`D3D12DDI_FEATURE_VERSION_VIDEO_0110_0`）时置位，版本低于 41 时运行时在驱动之前拒绝带图的帧（[platform.md](platform.md) 的“运行时对 QP 图的核对”）；判定入口是 `d3d12_video_enc_rules.h` 的 `d3d12_video_enc_rule_qpmap_usable`（[design.md](design.md) 的“能力答复与依据”）。
2. 编码：`d3d12probe-arm64.exe -venc -expect-h264e on -expect-hevce on`。判据按同一版本分两支。版本低于 41（开发板实测为 30）时：`venc_h264_qpmap`、`venc_hevc_qpmap`、`venc_stats_h264`、`venc_stats_hevc` 四项写 `SKIP reason=qpmap_not_reported`，`venc_h264_absmap` 写 `SKIP reason=absolute_qp_map_not_reported`，其余五项 `PASS`，不判这五项的平均 QP、字节数与块数。版本不低于 41 时：十项全部 `PASS`。两支共同判：末行 `fail=0 exit=0`（版本 30 的板上实测为 `RESULT pass=10 fail=0 exit=0`，五项 `SKIP` 不判失败）；内核日志没有编码核的页错误行；`gpudiag state` 的 `EncFail` 不变。依据：版本低于 41 时运行时在驱动之前拒绝相对与绝对 QP 图的帧（[platform.md](platform.md) 同节），探针按 `SUPPORT1` 的 `RATE_CONTROL_DELTA_QP_AVAILABLE` 与第 36 类分别写这两个 `SKIP`（[探针的 `-venc` 设计](../../testing/d3d12probe-video/design.md)）。
3. 0xE0A 的兼容：`vencprobe-arm64.exe -h264e`（按 64 字节取结果）的末行为 `RESULT pass=<n> fail=0 exit=0`，`<n>` 是这一次通过的项数。判据是内核按 64 字节的出参容量写出 `Size` 64、`Version` 2 的前 64 字节，探针对这 64 字节的判定与版本 2 相同。
4. 结果写入本文的"验证记录"。

## 判读

| 现象 | 先查 |
|---|---|
| `venc_hevc_qpmap` 的平均 QP 不是 35，而 `venc_h264_qpmap` 是 35 | HEVC QP 块的行距：把 `venc_roi.c` 的 `ROI_HEVC_QP_STRIDE` 取 256 重编一次对照；cu8 项与 `force_split` 的写法 |
| 两种标准的平均 QP 都等于不带图的值 | 八个区的上下限仍取本帧 QP（写表的 `0x1030`～`0x103C`），或 `0x0390` 的 bit0 没有写 |
| 编码核页错误，地址落在 ROI 配置块 | 槽的大小与 32 位地址：读 ROI 行的两个地址与槽的字节数 |
| 帧内块数在 IDR 帧上不等于宏块数 | 统计的换算式；读统计行的八个原值 |
| `vencprobe` 取结果失败 | 0xE0A 的 64 字节路径 |
| 元数据错误位为 1 而日志没有编码核的错误 | ROI 的失败行：堆没有 ROI 块、取槽超时、`venc_roi_build` 被拒三种原因各一行 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 未上板 | — | 尚未上板；上板判据见上一节 |
