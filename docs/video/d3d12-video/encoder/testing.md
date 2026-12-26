# 视频编码的测试

本文件写视频编码模块的单测程序与覆盖、开发板判据，以及验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`，套件为 `d3d12`，只在 x64 档编与运行。设备、适配器与后端用假运行时、假后端与假的 gdi32 视频事实建出；装表经 `pfnFillDDITable`，与运行时的调用路径相同；编码作业的提交与 0xE0A 用假 kmod（真的 kmod 层只换传输表的 Escape）。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_caps_test` | 视频能力 56 类分派与编码 15 类：开发板 `-vcaps` 与 `-venc` 五项在 `DPB=0`（首帧 IDR 运行时核对）与 `DPB=1`（协商与 P 帧）下的 `SUPPORT` / `SUPPORT1` 答复、`SuggestedProfile`（H.264 8×8 变换返回 `HIGH`）与 `SuggestedLevel`（720p 返回 9/4、1080p 返回 11/5、352×288 返回 4、60fps 与高码率升档）、单项查询与综合查询逐位一致不变量（不支持的码率标志/参数、空配置或空 GOP 描述均置对应 `ValidationFlags` 且不置 `GENERAL_SUPPORT_OK`）、综合查询不以 `MaxReferenceFramesInDPB` 判支持（输入取开发板 hmftenc 一次会话的两组查询：上游 d3d12 驱动的探测组 `GOP {1, 0, 0, 0, 0}`、4096×2304、60/1 的全帧内 GOP 收下、只按找不到级别置 0x40，同一 GOP 在 320×240 时第 41、45 类都回 0x303 与验证位 0，`PPicturePeriod` 2 置 0x800，无限 GOP `{0, 0}` 置 0x800；HEVC 的同一组探测输入（配置标志 0x1、GOP `{1, 0, 0}`、CQP 25、60/1，320×240 与 4096×2304）第 45 类回 0x303 与 0，`PPicturePeriod` 2 置 0x800；设输出类型时的 `MaxReferenceFramesInDPB` 16 与取 0、1、2 的支持结论逐项相同，只有建议级别不同（16 为 2.2，0～2 为 1.3），第 41 类与第 45 类的回答相同，大于 `MaxDPBCapacity` 时写一行说明、摘要行包含 `dpb=`，它不掩盖子区域方式与 GOP 的拒绝；HEVC 1080p 填 15 时建议 5、填 1 时建议 4）、建议级别（`case_encode_level`：级别函数对开发板 320×240 DPB 16 给 2.2、DPB 0 给 1.3，1080p DPB 16 给 5.1，HEVC 1080p DPB 15 给 5，4096×2304 30 帧/秒最低 5.2、60 帧/秒找不到、不按帧率时 5.1，1b 只由 `level_fits` 判、`min_level` 跳过，两张级别表覆盖到 6.2；清单 `{128×720, 64×1080}` 建议 2.1 且两项限制都覆盖预填的 0xCD；4096×2304 60 帧/秒在第 41、45 类置 0x40 不报支持并写一行原因，30 帧/秒建议 5.2；DPB 17 不否决支持、建议 5.2；旧版第 41 类 1080p30 的 `TargetLevel` 1.0 建议 4 并置 0x400 不报支持，`TargetLevel` 4 与 5.2 时建议值即 `TargetLevel` 无 0x400，`TargetProfile` MAIN 却请求 8×8 变换置 0x10 与 0x400；旧版第 41 类 176×144、15 帧/秒、CBR 100 kbit/s 的 `TargetLevel` 1b 不置 0x400、报支持、建议 1b，`TargetLevel` 1.0 置 0x400、建议 1.1；帧率上限 fR：H.264 320×240 在 172 帧/秒最低 3.1，173 帧/秒 5.2 容纳不下、6 容纳得下，240 帧/秒求不出级别并在第 41、45 类置 0x40、原因写 `level-for-rate`，分数帧率 344/2 容纳、345/2 不容纳，HEVC 320×240 在 300 帧/秒最低 3.1、301 帧/秒求不出；`TargetLevel` 不合法的 `(level)` 行与求不出级别的 `(level-for-rate)` 行先后都写出）、39 号 `ENCODER_HEAP_SIZE` 的 L0 总容量（输入副本面、POC 类型 2 暂存、16 槽元数据与临时重建帧区）、回答不改 `HeapDesc`、堆描述的拒绝（开发板实测的 H.264 MAIN、级别枚举 14、320×240 容量 757760，`Flags=1`、两项清单、4096×2304 的级别 1.0 不支持，5.1 与 5.2 支持；`pResolutionList` 为空写 `(resolution-list)`，65×64 写 `(resolution)`，先后两行都写出），32/40/42/44 号输出描述保留，以及 HEVC 的非对称运动分割（40 号的答复把支持位 0x98 写入调用方的结构，含 `ASYMETRIC_MOTION_PARTITION_SUPPORT` 0x10、不含 `_REQUIRED` 0x20；入参支持位带 0x10 时回答支持并写入 0x98，带 0x20 时回答不支持、支持位不改、原因行写 `(support-flags)` 与 `SupportFlags=0x20`；综合查询的配置标志 0x10 与 0x14 通过、回 0x343，0x30（另带变换跳过）与 0x18（另带长期参考）置配置位 0x10） |
| `d3d12_video_enc_test` | 编码器与编码器堆的私有内存大小、建拆；建编码器与建堆的核对次序（标准、profile、输入格式、运动估计精度、配置、level、tier、分辨率清单、能力）；堆描述在 39 号能力查询与建堆两处成对核对（`case_encoder_heap_desc`：开发板实测的 H.264 MAIN、级别枚举 14、320×240 两处都通过且容量 757760，同一描述 `Flags=1` 两处都拒绝；清单 `{4096×64, 64×2304}` 两处都拒绝，两项单独时容量 1769472 与 2969600；H.264 4096×2304 的级别 1.0 两处都拒绝并写出最低级别 5.1，建堆的原因行写明帧率与码率只由综合查询核对、建堆与录制不核，5.1 与 5.2 通过；HEVC 4096×2304 的 5.2 两处都拒绝并写出最低级别 6，6 通过；两处的结论与容量逐项相同，能力查询不改 `HeapDesc`），HEVC 两项清单的建堆拒绝；编码器堆的 L0 块字节数汇总与重建帧每片布局（含 HEVC 的同位运动矢量）；不透明元数据的大小与前 96 字节的字段偏移；`EncodeFrame` 录制的参数核对与拷贝、资源核对（含输入纹理带 `VIDEO_ENCODE_REFERENCE_ONLY` 时拒绝、开发板实测的输入纹理 `Flags=0x10` 仍然录下，P 帧 `ReferenceFrames.pSubresources = NULL` 与未置 `USED_AS_REFERENCE_PICTURE` 的 IDR/P 帧 `pReconstructedPicture = NULL`）、元数据偏移与对齐、HEVC 的 PPS 编号、拒绝后的列表状态；上游前端的 IDR 与 P 帧（描述符 2 条、参考表 2 张、`pSubresources` 为空、`RATE_CONTROL_CHANGE`），HEVC 的参考 POC 随 L0；全帧内的 GOP（`{1, 0}`）下 H.264 与 HEVC 的 IDR 帧与非 IDR 的帧内帧都录成记录（I 帧库的帧类型为 I、不取参考纹理）、无限 GOP `{0, 0}` 按 `PPicturePeriod` 拒绝、B 帧按 `FRAME_TYPE` 拒绝、L0 下标落在描述符表外由编码库按 `REF` 拒绝，描述符表与参考纹理表条目数不等的两个方向；输入直读判定（四个尺寸直读、放在大堆里直读、行距对齐、两个平面越界）；码率换算（含 1920×1080、4 Mbit/s、30/1、GOP 60 的 CBR 换算及首帧初始预算与起始帧 QP）与各种拒绝；解析录制的核对（含 `case_encode_resolve_same_list`：复现 Edge 158 单命令列表 `EncodeFrame(READBACK bitstream) -> ResourceBarrier -> ResolveEncoderOutputMetadata(READBACK resolved md)`，核对同一伴随命令缓冲内的 `TRANSFER_WRITE -> TRANSFER_READ` 屏障、屏障失败错误传播以及独立解析列表 0 屏障）；HEVC 配置标志带 `USE_ASYMETRIC_MOTION_PARTITION`：0x14（SAO 加 AMP）与 0x10 建成、记下的配置标志是原值 0x14，0x24（SAO 加变换跳过）按 `ConfigurationFlags=36 (0x24)` 拒绝，0x14 的编码器上 IDR 帧录成、配置标志原样交给编码库，外部参数集 SAO 1、`AmpEnabled` 1、深度 0/0 |
| `d3d12_video_enc_exec_test` | 编码记录的执行：一帧 H.264 IDR、HEVC IDR、HEVC 的参考核对（按执行次序 IDR(0)、参考 POC 1 的 P、参考 IDR 的 P：第二帧不提交硬件、元数据带错误位、日志写出参考的 POC 与可参考的图，第三帧正常编成）、未置 `USED_AS_REFERENCE_PICTURE` 的 IDR/P 帧无重建纹理（写入堆内临时重建帧区）、输入副本面的两段区域与逐行分支、失败与超时、提交失败按设备丢失、逐帧的用户序号与堆重建后继续增长、POC 类型 2 的片头改写（CAVLC 与 CABAC 两组、余量不足、起始码不符）与 POC 类型 0 不经暂存、码率控制的 CBR 60 帧逐帧 QP 与重配置、开发板 1920×1080 4 Mbit/s 30/1 GOP 60 首帧 IDR 超标重编（H.264 首遍 1,467,872 字节升至帧 QP 33 并执行完 60 帧总位数在 ±10% 窗口内且帧 QP 全程低于 51，HEVC 首遍 1,161,145 字节升至帧 QP 32）、解析在第二条编码队列上的 96 字节拷贝与两段先后 |
| `d3d12_video_enc_e2e_test` | 端到端：一条编码队列与一条解析队列上，H.264 POC 类型 0 的 IDR、H.264 POC 类型 2 的 P 帧、HEVC CBR 的 IDR、HEVC 1080p 4 Mbit/s CBR 首帧超标重编各执行一帧，读可读元数据的 96 字节逐字段核对；第三例的"输入不能直读"是用例造出来的条件（建纹理时把色度平面起点改到映射末尾），正常资源上直读恒为真；第四例把解析抢在编码队列整批之前执行，假件按操作串报次序错；另有 `case_h264_ltr_l1t2_single_list` 端到端覆盖 Edge 158 单命令列表 3 帧 L1T2 序列（Frame 0 IDR 长期标记 -> Frame 1 T1 非参考 P `recon=NULL` -> Frame 2 T0 参考 P 跨 `frame_num` 缺口），核对伴随传输屏障、POC 2 改写与可读元数据；`case_h264_ltr_resolution_rebuild` 覆盖"同一台设备上换分辨率重建编码器 + L1T2 长期参考"：1280×720 的 IDR/T1/T0 之后拆编码器与堆、按 960×540 重建，重建后第一帧给 P 帧按 `SESSION`/`FrameType` 拒绝，随后 IDR/T1/T0 逐帧从改写后的片 NAL 里读回 `nal_unit_type`、`long_term_reference_flag` 与 MMCO（IDR `0x03C8 = 0x2` 且无 MMCO、T1 片头没有 `dec_ref_pic_marking`、T0 是 `adaptive = 1` + MMCO `[4, 6]`），再用 MMCO 2 指向本会话没建立的长期帧索引 1 按 `SESSION`/`long_term_pic_num` 拒绝；`venc_ext_test` 的 `test_d3d12_h264_ltr_state` 按同一规则逐条核状态推进（含同一帧重录两遍不推两格） |

假后端的视频纹理：查询、建立与子资源三项由 `d3d12_fake_backend_video_images` 换上，按建图像参数的行距、平面起点与平面高度回答，与 PanVK 的口径相同（子资源的大小是一个平面的字节数，查询的大小是全部平面的末尾）。前端建成纹理之后核对两者相等（`d3d12_shared_verify_image`），两个量不是同一算法得出时纹理建不成。

端到端单测的假队列不执行命令缓冲，用例按假后端录下的拷贝参数重放元数据、片与解析三次拷贝；拷贝的参数、元数据的字节、写表与用户序号都由驱动给，重放的只有"GPU 执行拷贝"这一步。

真实输入：

- 0xE0A 的出参取开发板实测的一帧（判定 1、完成位 1、233 字节、QP 和 2970），其余用例按同一形状改分辨率与字节数；判定的"未定"取值（0、5）与失败的几个取值各输入一遍。
- GOP、图像控制与码率参数按 mesa 的填法抄；CBR 的目标码率与帧率取上游 MFT 的缺省（2 Mbit/s、30/1）。
- POC 类型 2 的两组片 NAL 原样取编码库单测的输入与期望数组。
- 综合查询的 `MaxReferenceFramesInDPB`：取 16 与探测组的 GOP（`GOPLength` 1、`PPicturePeriod` 0、POC 类型 0、两个长度位 0）、CQP 25、60/1、4096×2304 取自开发板 hmftenc 一次会话的驱动日志（开发板实测）；设输出类型那次查询的其余字段日志没有写出，按上游 mesa 源码推出（`case_encode_support_dpb` 的注释分开写明两类来源）。
- 建议级别的期望值按 ITU-T H.264 表 A-1 与 A.3.1、ITU-T H.265 表 A.8 与 A.4.2 用脚本计算；开发板实测的综合查询（`MaxReferenceFramesInDPB` 16、320×240、CQP、GOP 30/1、POC 类型 2）原样作输入，期望建议 2.2（枚举 7）且置 `GENERAL_SUPPORT_OK`。
- 节点映射、视频位与设备接口版本取开发板实测值，与[视频队列与执行](../queue/testing.md)的单测相同。

### 命令

构建并运行（在仓库根目录，`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -D3d12 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Target "d3d12_video_enc_test d3d12_video_enc_exec_test d3d12_video_enc_e2e_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_enc_e2e_test.exe
```

另两个程序逐一运行，路径相同。三个程序的末行都是 `: PASS (0 checks failed)`。端到端单测的第四例会写一行 `video order error: …`，这是它要核对的现象，不影响通过。

驱动产物的 ARM64 只核链接：`-Target rk3588gpu_umd12`，结果为 0 警告。本模块的改动同时进 x64 与 ARM64 两份前端库。

## 探针 `-venc`

用法与判据见[D3D12 视频探针](../../testing/d3d12probe-video/README.md)。探针离屏运行，不建可见窗口，不绘制画面。

```powershell
d3d12probe.exe -venc -expect-h264e on -expect-hevce on
```

- `venc_h264_cqp`、`venc_h264_cbr`、`venc_nonref`、`venc_hevc_cqp`、`venc_hevc_cbr` 五项判 `PASS`；CBR 两项的码率误差在 ±10% 以内。
- 明细行的 `psnr_min=` 与 `vencprobe` 同配置的读数相差不超过 1 dB。
- 驱动日志里每帧一行工作线程的完成行，没有作业失败行；`gpudiag state` 的编码计数随帧数增加，`EncFail` 不变。

## 开发板判据

驱动包带本模块，D3D12 用户态驱动换成本模块的产物。内核开关 `VideoEnable` = 1、`VideoEnc` = 1、`HwSch` = 0 写在服务键 `Parameters`；专利开关 `VideoEncodeH264` = 1、`VideoEncodeHevc` = 1 写在适配器键；进程环境 `RK_D3D12_VIDEO_CAPS=1`、`RK_D3D12_LEVEL=11_0`。驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。全部步骤离屏，无可见画面。

1. 能力：`d3d12probe-arm64.exe -vcaps -expect-h264e on -expect-hevce on`。判据：H.264 编码的支持位多出 0x2、0x100、0x200；`RESOURCE_REQUIREMENTS` 的 `MaxEncoderOutputMetadataBufferSize` 等于元数据结构的 152 字节；HEVC 编码协商一行（`negotiated codec=HEVC …`）的 `set_flags=0x98`，含 `ASYMETRIC_MOTION_PARTITION_SUPPORT`（0x10）、不含 `_REQUIRED`（0x20）；末行 `fail=0`；其余与上一版相同。x64 进程同样运行一次，判据相同。
2. 编码：`d3d12probe-arm64.exe -venc -expect-h264e on -expect-hevce on`。判据同"探针"一节；另读回驱动日志里每帧的直读行与完成行，以及 `gpudiag state` 的三个编码计数（两个编码核都上电时按两核之和计）。
3. 解码回读：`-venc` 各项的 `psnr_min=` 与 `vencprobe -h264e`、`-h265e` 同配置的读数相差不超过 1 dB，两边的值记入验证记录。
4. 上游 MFT（驱动包另加 `-WithHmft`）：`hmftenc.exe -codec h264 -enum -frames 60 -qp 26`，再用 x64 的 `hmftenc.exe` 运行一次；`hmftenc.exe -codec h264 -sinkwriter -manager d3d11 -expect-ours -frames 60`。Sink Writer 一次交 D3D11 设备管理器：交 D3D12 设备管理器时 Windows 的 Sink Writer 不配硬件 MFT、选中系统的软件编码器，不经过本驱动的 D3D12 视频编码（[硬件 MFT 的系统规则](../../encode/hmft/platform.md)的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"）。判据：三次末行 `hmftenc: PASS (...)`；驱动日志里没有 `pfnEncodeFrame` 的拒绝行，上游 MFT 的栅栏共享成功。下面三种编码能力查询的拒绝行可以出现：它们是上游 d3d12 驱动的枚举与每帧的协商，不影响编码。
   - `Type=45 … encode query not supported (rate-control-config) RateControl mode=1 flags=0xc0 bytes=16`：上游每帧先带质量档标志查一次，不支持时去掉标志再查一次。
   - `Type=38 … encode query not supported (subregion) Codec=0 SubregionMode=4`。
   - `Type=36 … encode query not supported (rate-control-mode) Codec=0 RateControlMode=4`。

   `Type=45: MaxReferenceFramesInDPB=16 is above MaxDPBCapacity=1 …` 是说明行，同样不影响建立。
5. HEVC 的 MFT：`hmftenc.exe -codec hevc -enum -frames 60 -qp 26`，ARM64 与 x64 两种进程各一次；`-codec h264` 同一命令各一次。判据：四次末行都是 `hmftenc: PASS (...)`；详细档驱动日志没有 `encode query not supported (gop)` 行（上游 d3d12 驱动的全帧内 GOP 探测 `{GOPLength 1, PPicturePeriod 0}` 收下）；内核日志 E 行 0。
6. 判读：

   | 现象 | 先查 |
   |---|---|
   | 建编码器失败 | 驱动日志 `pfnCreateVideoEncoder` 的拒绝行（字段与取值）；`-vcaps` 的协商一步 |
   | 每帧元数据错误位为 1 | 工作线程的失败行：判定、原因码、0x02C 原值；内核日志编码核的 `E` 行 |
   | 1080 行的项失败而 720 行的项通过 | 这条判据没有区分度：正常资源上两者都直读。先查直读行与伴随段的拷贝行、编码库的布局拒绝行 |
   | POC 类型 2 的项解码回读失败而 POC 类型 0 的通过 | 片头改写的原因行（短名、字段、取值） |
   | 上游 MFT 在设输出类型一步失败，`hr=0x80004005` | 驱动日志第 45 类的行：两条 `video_encode` 队列建成之后的第一条拒绝行。上游前端在这一步取参数集时经 d3d12 驱动发综合查询，驱动拒绝时前端统一返回 `E_FAIL`。摘要行 `answer=support1 … dpb=` 写出收到的 `MaxReferenceFramesInDPB` |
   | 上游 MFT 在编码循环失败（`MEError`，或送入若干帧后没有输出） | 驱动日志 `pfnEncodeFrame` 的拒绝行（字段与取值） |
   | MFT 在激活之后失败 | 上游 MFT 的判据表 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-21 | 30.0.1121.1722（开发板） | `-vcaps` 无 0x887A0020，H.264 / HEVC 的 `SuggestedLevel` 报告为 16 / 10（`SUPPORT1` 先清零输出覆盖了同址分辨率表）；`-venc` 建编码器通过，五项在首帧 `EncodeFrame` 因运行时传入 `DPB=0` 被 `SUPPORT1` 拒收而在 `close_list` 返回 0x80070057。已将编码判据统一收入 `d3d12_video_enc_rules.h`，`ENCODER_HEAP_SIZE` 计入元数据与临时重建帧块，并支持 P 帧空 `pSubresources` 与未置 `USED_AS_REFERENCE_PICTURE` 的帧空重建纹理；x64 四项单测全部通过，本机 NVIDIA RTX 4070 SUPER 上 `d3d12probe -vcaps/-venc/-vaux -debuglayer` 通用编码项全部通过且 0 条调试层错误 |
| 2026-11-22 | 30.0.1122.105（开发板） | `-vcaps` 全部通过；`-venc` 中 `venc_h264_cqp`、`venc_nonref`、`venc_hevc_cqp` 三项通过，两项 CBR（`venc_h264_cbr`、`venc_hevc_cbr`，1920×1080、4 Mbit/s、30/1、60 帧图样 B）因首帧 IDR 按经验表取起始帧 QP 24 且硬件行级码率控制仅在 ±2 内微调，首遍产出 1,467,872 字节（avg_qp 34）与 1,161,145 字节（avg_qp 35），导致总码率偏离 +66.27% 与 +25.60% 判失败。已在编码库与执行层补齐单帧超标重编（首遍超标时重算提升帧 QP 二次提交），主机侧编码与码率控制九项单测全部通过 |
| 2026-11-22 | 30.0.1122.648（开发板） | `d3d12probe -venc -debuglayer` 五项：满足。`RESULT pass=10 fail=0 exit=0`（五项 × 两个适配器），没有 `D12P-DBG … ERROR` |
| 2026-11-22 | 30.0.1122.648（开发板） | 两项 CBR（1920×1080、4 Mbit/s、60 帧）的码率误差在 ±10% 以内：满足。H.264 `error=+9.33%`，HEVC `error=-4.87%` |
| 2026-11-22 | 30.0.1122.648（开发板） | 第一帧 IDR 的字节数（记录）：H.264 CBR `bytes=904321 avg_qp=43`，HEVC CBR `bytes=680933 avg_qp=43` |
| 2026-11-22 | 30.0.1122.648（开发板） | `psnr_min` 不低于探针的逐帧下限：满足。五项都是 `below_floor=0`；H.264 CBR y=17.45，HEVC CBR y=18.06 |
| 2026-11-25 | 30.0.1125.1200（开发板） | 视频开关打开后 `d3d12probe -vcaps` `RESULT pass=16 fail=0`、`-venc` `RESULT pass=10 fail=0`，与上一次相同；内核日志 E 行 0：满足。编码 MFT 的 HEVC 编码在设输出类型一步被拒，详细档为综合查询的 GOP 一项被拒（`GOPLength=1 PPicturePeriod=0`，`validation=0x800`） |
| 2026-12-10 | 电脑 | 新增 H.264 长期参考与 MMCO 写表/POC2 改写/开关门控单测：`venc_test`、`venc_h264_test`、`venc_ext_test`、`venc_vectors_test`、`d3d12_video_facts_test`、`d3d12_video_caps_test`、`d3d12_video_enc_test`、`d3d12_video_enc_exec_test`、`d3d12_video_enc_e2e_test`、`panvk_video_enc_h264_test`、`vencprobe_test` 与 `d3d12probe -vpure` 全通，ARM64 单文件编译 0 错误 0 警告；开关关时能力（0/1）、拒收路径与写表摘要（`venc_vectors_test` + `vencprobe -dump -c`）逐字节不变 |
| 2026-12-14 | 电脑 | 新增"重建后长期参考状态"一组：`venc_d3d12_h264_ltr_reset/_check/_next` 与会话状态落到 `d3d12_video_enc`（建编码器清零、IDR 重设、MMCO 2/3/4/5/6 核对推进、重录幂等），`venc_ext_test` 的 `test_d3d12_h264_ltr_state` 与 `d3d12_video_enc_e2e_test` 的 `case_h264_ltr_resolution_rebuild` 覆盖；本机 `meson test -C mesa/build/t283-x64` 见交回 |
| 2026-12-11 | 电脑 | 第 46 类 `ARCHITECTURE` 改为返回 `IOCoherent = TRUE`（全写合并映射安全，解决 Edge 158 `D3D12VEA error 32`），单列表 `EncodeFrame -> ResolveEncoderOutputMetadata` 复用伴随命令缓冲时补 `TRANSFER_WRITE -> TRANSFER_READ` 屏障；`d3d12_video_caps_test`、`d3d12_video_enc_test`、`d3d12_video_enc_e2e_test`、`d3d12_video_list_test`、`d3d12_caps_test` 均 `PASS (0 checks failed)`，ARM64 `d3d12umd_fe` 编译 0 错误 0 警告，`d3d12probe` 三架构编译 0 警告且 `-vpure` 与 `-venc -only` CLI 验证通过 |
| 未验证 | — | 开发板：开关 `VideoEncodeH264Ltr=1` 下的 `VID-TEST-APPS:apps-h264ltr`（`d3d12probe -vcaps` `io_coherent=1` 与 H.264 `ltr=1 dpb=2` / HEVC `0/1`、`d3d12probe -venc -only venc_h264_ltr` 30 帧片头核对、Edge 缺省特性 WebRTC L1T1/L1T2 走 D3D12VEA 且 `video_jobs_enc > 0` / `pli=0` / `pixerr<=20`）与 `D3D-PRES-CAPT:record-hwenc-h264ltr` 回归 |
