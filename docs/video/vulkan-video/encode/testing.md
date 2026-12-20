# 视频编码的测试

本文件写视频编码的主机单测、探针命令、开发板步骤与验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 主机单测

十三个编码单测与解码的十六个单测同在 `panfrost` 套件，只在 Windows x64 主机上编与运行。测试文件在 `src/panfrost/vulkan/tests/`，可执行文件在构建目录的 `src/panfrost/vulkan/` 下。每个程序的末行都是 `<名>: all checks passed`。

一次运行整套：

```
meson test -C <构建目录> --suite panfrost
```

只编列出的目标再直接运行可执行文件：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <源树> -BuildDir <构建目录> -DriverDir <驱动目录> -Target "<目标…>"
```

| 目标 | 覆盖 |
|---|---|
| `panvk_video_enc_rules` | 视频事实的编码两项、两种格式报不报的六项与原因短词、profile 受理与未定取值、能力数值与质量级别逐项、H.264 按 profile 收窄的掩码、`RK_VK_VIDEO` 的三种取值；setup 槽的有无（`maxDpbSlots` 0 不给 setup 槽照收，16 不给按 VUID-08377 拒，setup 槽缺图像资源拒）；H.265 编码尺寸七例（开发板实测的 FFmpeg SPS 1920×1088 加下边 4、codedExtent 1920×1080 照收且编码尺寸 1920×1088；同一 SPS 无裁剪窗拒；640×480；1368×768 加右边 1；宽 1366 不是 8 的倍数；左边窗非 0；1920×1152 超出访问粒度）。 |
| `panvk_video_enc_family` | 族表按报出的种类依次编号（起点、只有 GPU、GPU 与编码、三者齐、非 Windows 的 GPU 与 BIND）、换算函数越界、建设备时族 1 建的是编码队列。 |
| `panvk_video_enc_physical` | 编码扩展的报出、编码族的属性与编解码操作位、DPB 槽数不少于 FFmpeg 缺省 `async_depth` 同时占住的 4 个、能力查询的缺结构与 profile 拒绝、质量级别 0 与 1、视频格式的编码输入与 DPB、两个 profile 的 DPB 回 0 个格式、`ENCODE_DST` 拒绝、编码就绪位三档；格式特性里的视频位（NV12 与 P010 按就绪位三档、`RK_VK_VIDEO=0` 与非视频格式，设备入口的 `VkFormatProperties3` 与旧结构的 32 位字段）。 |
| `panvk_video_enc_image` | 第 1 节 20 行的四块偏移与合计、层数 1 与 2、`codedExtent` 小于图像时的偏移、编码输入与解码图像逐项相同、DPB 图像的层距与 64 KiB 内存要求、1920×1080 16 层分层 DPB 的总大小（16 × 层距）与第 15 层的块在 32 位视频窗口与编码核地址上限之内（整窗与退回 `[1 GiB, 4 GiB)` 时的窗口，各取最低与最高的映射起点）、七类建图像拒绝；FFmpeg 给输入帧建 `VIDEO_ENCODE_SRC` 视图（帧池图像 NV12 1920×1080，用途与标志照 `hwcontext_vulkan`）：图像带这一位时成功，不带时回 `VK_ERROR_VALIDATION_FAILED`、写一行原因、进程不结束（两轮）；FFmpeg 解码帧池在格式特性报编码输入之后建的图像（解码 profile 列表，用途 `TRANSFER_SRC|TRANSFER_DST|STORAGE|SAMPLED|DECODE_DST|DECODE_DPB|ENCODE_SRC`，标志 `MUTABLE_FORMAT|ALIAS|EXTENDED_USAGE|VIDEO_PROFILE_INDEPENDENT`，NV12 1920×1080）：能建成，视频布局、各平面行距与偏移、内存要求与只有解码用途的图像逐项相同。 |
| `panvk_video_enc_queue` | 编码队列的两个角色都在 VEPU580、解码队列角色表不变；一帧编码的次序是执行后信号 `X`、内部 GPU 队列零提交；只含屏障与查询复位的一段；提交字节数 16408 与解码的 3088；非工作线程调提交；拆除时两段按序信号。 |
| `panvk_video_enc_session` | 两种格式各按 64×64、1920×1080、4096×2304 建拆；槽与参考数的界与配对（槽数取能力上限 16 建成，FFmpeg 的取法；17 拒绝）；两个格式与未定取值；标头版本；`useMaxLevelIdc` 的界与未定取值；只编帧内的会话内存一项及大小；六类绑定的忽略与 `VK_SUCCESS`；两个会话同时；设备丢失后拆；解码会话照旧。 |
| `panvk_video_enc_params` | FFmpeg 缺省参数集的 H.264（POC 类型 0 与 2、High；类型 2 不改、`hasStdSPSOverrides` 为假，类型 1 改成 0 且位宽取 5）与 H.265 覆盖逐字段；全等参数集不置位；模板带位图；更新只置新项；取回的三态与未越写；超过 256 字节的合法 SPS（大 VUI/HRD，544 字节：查长度报的字节数等于运行时直接写的字节数、写出的内容逐字节相同、尾字节是 `rbsp_trailing`）；未定取值与隔行 SPS 拒绝；维护 2 列出的字段在覆盖前后相同。 |
| `panvk_video_enc_cmd` | 录制、结束、复位、再录制；`ENCODE`、`CONTROL`、`BEGIN_CODING` 的次序与载荷；录制返回后改写应用结构与数组记录不变；`CONTROL` 的 `RESET|ENCODE_RATE_CONTROL`、三种码率拒绝与质量级别；`BEGIN_CODING` 的码率核对；七种录制拒绝与原因行（`codedOffset` 按 `codedOffsetGranularity` (0, 0) 判）；覆盖位（参数集与片头两部分）。 |
| `panvk_video_enc_rc` | 第 8 节九例的换算与拒绝；`useMinQp`、`useMaxQp`；虚拟缓冲只记日志；`DISABLED` 的 QP 界与未定帧类型；`DEFAULT` 回 26；被拒的 `CONTROL` 整份回退；改码率的 `CONTROL` 保留 I 帧附加修正（开发板实测 H.264 IDR 11,742,976 位之后为 256，改 2 Mbit/s 后仍是 256，经 `DEFAULT` 去掉模型后再开 CBR 为 0）；两条 60 帧序列与直接调库逐帧对照；重编一次、不重编与最多两遍；前置字节数按 8 计入；失败帧不进帧结束；`RESET` 回 `DEFAULT`。 |
| `panvk_video_enc_exec` | 一帧的十四步：写表与开发板向量的地址逐条核对、提交 16408 字节、反馈字节数与状态；连续三帧与跨队列的用户序号；片头改写（头要求改写时映射码流缓冲、调改写接点、放回映射，反馈字节数取改写后的；改写回 1 得 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`、映射失败与接点表没有改写得 ERROR）；有 DPB 槽而没有 setup 槽按 VUID-08377 拒绝；九种拒绝（未初始化、只编帧内未绑内存、层距不够、`codedExtent` 不同、码流偏移、`codedOffset`、地址上限等）；写表被拒、提交失败、设备丢失；等超时、结果判定与出参不符；溢出与长度越界；内核按判定 2 上报的码流溢出（`Status` `0x10`（开发板实测）、`0x11` 与 `0x30` 得 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`、不调结果判定与帧结束、码率一侧跳过这一帧（`frame_valid` 为假），不含溢出位的 `0x20` 得 ERROR）与溢出之后的下一帧正常 COMPLETE；重编的第二遍；未定判定；参考核对被拒与参考状态不变；层号按视图换算（两层图像上单层视图、起始层 1：`baseArrayLayer` 0 时输入亮度与重建帧 FBC 头都落在第 1 层，`baseArrayLayer` 1 超出视图的 `layerCount` 而拒绝，原因行带视图的两项）。 |
| `panvk_video_enc_h264` | 开发板 H.264 向量的两帧往返（EXT_PS、帧字段、写表）；写表缓冲复用；FFmpeg 的 30 帧（POC 类型 2 不覆盖，EXT_PS 给类型 2 与 `Log2MaxPocLsbMinus4` 12，头要求改写片头）；POC 类型 2 的片头改写（开发板实测的 FFmpeg `h264_vulkan` 参数：High、CABAC、QP 18、`pic_init_qp` 18：IDR 与 P 改写后按类型 2 读回，`slice_qp_delta` 0、`cabac_init_idc` 0 与改写前相同，片数据逐字节相同，字节数与位数换成改写后的；暂存区不够回 1）；第 6 节 A 到 F 六组，另加 FFmpeg 取槽次序的 G 组（只编 P 帧、`async_depth` 2 时槽号 0、1、2、3 轮转，六帧都通过参考核对）；拒绝（SPS 宽不符、未定 picture type、IDR 的两种不符、非 IDR 的 I、B、参考列表与参考槽不同、P 帧没有参考、参数对象是 H.265 的、setup 槽 16 与参考槽 16、-1 越出 `[0, maxDpbSlots)`，槽 15 正常录下）；未定取值三例。 |
| `panvk_video_enc_h265` | FFmpeg 缺省参数集的 30 帧 EXT_PS 逐项与库的固定十项；尺寸三组与第 5 节相同；第 6 节 A 到 F 六组，另加 FFmpeg 取槽次序的 G 组（只编 P 帧、`async_depth` 2 时槽号 0、1、2、3 轮转，POC 逐帧加 1，六帧都通过参考核对）；FFmpeg 的 SPS 1920×1088 加下边 4 的裁剪窗（开发板实测）照收、头的编码尺寸 1920×1088、库写表不拒，无裁剪窗时按 `conf_win_bottom_offset` 拒；拒绝（SPS 宽高裁剪后与 codedExtent 不符、未定 `pic_type`、非 IDR 的 I、B、IDR 的两种不符、P 帧没有参考、参考不在状态的两处、参考列表不同、参数对象是 H.264 的、setup 槽与参考槽越出 `[0, maxDpbSlots)`）；`Log2MaxPocLsbMinus4` 的界；`EXT_PS.Profile` 取会话的 profile（SPS 的 `general_profile_idc` 为 Main、为 0（开发板实测）、没有 `profile_tier_level`、为 `STD_VIDEO_H265_PROFILE_IDC_INVALID`（`0x7FFFFFFF`）四种都得 1 且写表不拒，为 Main 10 时录制即拒并写出取值 2）。 |
| `panvk_video_enc_query` | 反馈池的建立（`encodeFeedbackFlags` 0x1、0x2、0x3、0x7 与含不支持位的 0x8；`queryCount` 1 与 1024；0 位池子）；第 7 节十二种组合的取值个数与字节数；三种状态的 32 与 64 位表示；不可用（不写反馈值、状态写 0）、`PARTIAL`、复位；两条查询按 `stride` 定位（64 位 `stride` 24、FFmpeg 的 32 位 `stride` 12、`vkvenc` 的 64 位 `stride` 32，第 1 条取开发板实测的一帧：偏移 0、481 字节、COMPLETE）；一次读两条、第 0 条可用第 1 条不可用（回 `VK_NOT_READY`，不可用那条的反馈值不写、状态 0 在第 `feedback_count` 个槽，64 位 `stride` 24 与 32 位 `stride` 12 都不错位）；另一线程 2.2 秒后写入时带 `WAIT` 的读取等到可用、读到写入的值、设备不丢失；`BEGIN_QUERY` 与 `END_QUERY` 之间 0 与 1 条编码；内联查询；3D 队列拷贝的结果与状态字；反馈值为偏移 0、字节数、覆盖位，失败时写 0。 |

真实输入：0xE0A 的出参取开发板实测的一帧（判定 1、完成位 1、233 字节、QP 和 2970）；写表核对取开发板导出的 H.264 向量；参数集按 FFmpeg 的填法组织；节点映射与开关取开发板读数与开发板判据（编码开关的板上读数是 missing，按关）；码率序列与编码库的单测同一内容模型。

同时持有多块 32 位映射由 kmod 的两个单测覆盖（`kmod` 套件）：`pan_wddm_kmod_video` 第 11b 组与 `pan_wddm_kmod_paging` 第 20s 组按开发板实测的 640×480 NV12 一份 589824 字节连续映射 70 块（超过 `vkvenc` 一组的 60 份输入、8 份码流缓冲与 1 份分层 DPB），逆序解映射时每块按登记取回原分配句柄并解除钉住，登记表扩容失败时映射回滚并写一行原因。输入与判据见 [设备与显存的测试](../../../umd-common/kmod-win/device-memory/testing.md)。

## 探针 `vkvenc`

探针 `vkvenc` 归视频测试模块，说明写在本文件。程序在 `mesa/tests/vkvenc/vkvenc.c`，用法段在 `mesa/tests/README-board.txt`。只经 Vulkan 加载器装载 `vulkan-1.dll`，不链导入库；离屏、无窗口、屏幕上不绘制任何内容。源画面在 CPU 上生成（横向渐变底色加一个每帧右移的灰色方块，NV12），经暂存缓冲写进编码输入图像，同一份数据写进 `-out` 目录的 `.nv12` 供开发板上比峰值信噪比。

构建：

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Only vkvenc -Arch x64 -Src <源树>
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Only vkvenc -Arch arm64 -Src <源树>
```

| 命令 | 组与期望 |
|---|---|
| `vkvenc.exe -caps` | 九项：`caps-extensions`（编码三个扩展）、`caps-encode-queue`（带 `VIDEO_ENCODE` 的族）、`caps-h264` 与 `caps-h265`（能力逐项：DPB 槽 16、活动参考 1、尺寸界、粒度、两个对齐 8、级别 15 与 10、参考数、QP、掩码、头版本）、`caps-h264-formats` 与 `caps-h265-formats`（视频格式与 `ENCODE_DPB` 的用途与创建位）、`caps-dpb-two-profiles`（两个 profile 的 DPB 回 0 个格式）、`caps-quality-h264` 与 `caps-quality-h265`（`DEFAULT`、层 0、GOP 60、QP 26、L0 1、L1 0）。 |
| `vkvenc.exe -params` | 两项：`params-poc0` 与 `params-poc2`（FFmpeg 缺省参数集、POC 类型 0 与 2 各一组）。取回码流后用自带的位读取器解析 SPS、PPS，逐字段比对覆盖表的改后值与不改项，比对 `hasStdSPSOverrides`、`hasStdPPSOverrides`、`hasOverrides`；POC 类型 2 一组的 SPS 保持类型 2（驱动改写片头，不覆盖 SPS）。 |
| `vkvenc.exe -h264 -out <目录>` | 五组：`h264-640x480-layered`、`h264-1920x1080-layered`、`h264-640x480-nonref`、`h264-640x480-intra`、`h264-640x480-separate`。参数集用 FFmpeg 缺省的写法（POC 类型 2）。编码之前先核取回的参数集：SPS 的 `pic_order_cnt_type` 与按应用输入计算的期望相同（类型 2 保持 2，驱动不覆盖、编码之后按类型 2 改写片头），`hasStdSPSOverrides` 与期望相同（类型 2 时为假），`hasStdPPSOverrides` 与期望相同；SPS 一项不符时该组判失败并写出取回值、期望与应用给的 POC 类型，不再编码。以 CQP 26 编 60 帧（IDR 周期 30）；每帧用反馈查询取状态、偏移、字节数与覆盖位（覆盖位的判法见表下"逐帧反馈的判定"），从码流缓冲读回片，按 SPS 的 POC 类型解析片头到 `slice_qp_delta`：NAL 类型、`slice_type`、`frame_num`、`pic_order_cnt_lsb` 与期望比较，`SliceQPY` 须在 0～51、`cabac_init_idc` 须在 0～2（片头与参数集错位时这两项越界）；与取回的参数集拼成 `<名>.h264`，源画面写 `<名>.nv12`。 |
| `vkvenc.exe -hevc -out <目录>` | 六组 + 两个参考计划组（脚本第 6 节的 C、F）：与 `-h264` 同名的五组加 `hevc-1366x768-size`（应用 1366×768 的 SPS 覆盖成 1368×768、右侧裁剪 1），再加 `hevc-ref-c` 与 `hevc-ref-f` 两个固定计划组——C 三帧全 `COMPLETE`、F 四帧里第 4 帧 `ERROR`，用来在板上触发解码端 DPB 的两项。前六组取回的 VPS、SPS、PPS 按序拼在片之前写 `<名>.hevc`，片头解析换成 H.265 的字段，逐帧反馈与 `-h264` 同一判法；两个参考计划组只核查询状态、不写文件。会话有 DPB 槽，每帧都给 setup 槽，`-nonref` 一组的不作参考帧也给（VUID-vkCmdEncodeVideoKHR-pEncodeInfo-08377），与 `-h264` 同一写法。 |
| `vkvenc.exe -rc` | 四组各带一条码率判据，都是 1920×1080、30/1、GOP 与 IDR 周期 30：`rc-cbr-h264`、`rc-cbr-h265`（CBR 4 Mbit/s、270 帧）、`rc-vbr-h264`（平均 4、峰值 6 Mbit/s、270 帧）、`rc-change-h264`（CBR 4 Mbit/s 270 帧，第 270 帧用 `CONTROL` 改到 2 Mbit/s 再编 270 帧，共 540 帧）。超过 60 帧的组只建 8 份输入图像、每批复用（每帧一份时 540 帧的 1080p 输入要 1.6 GB）。四组的源画面都在渐变与方块上逐像素加逐帧不同的小幅噪声（亮度 ±12、色度 ±6，按帧号作种子）：只有渐变与方块的 1080p 画面在 QP 降到下限 10 时每个 P 帧也只有约 90 字节，到不了 4 Mbit/s（每帧约 16.7 KB），规范对 CBR 只要求尝试恒定码率，编码库照 MPP 不写填充数据，判据要测的是码率控制而不是静止画面的压缩率。按反馈字节数算实际码率并打印误差；CBR 每段整段判 ±10%，改码率的一组前后两段各自按自己的目标判，另打印每段第一个 GOP（30 帧）的码率与误差，只记录、不判；VBR 判 270 帧的整段累计码率不超过 `maxBitrate`，相对 `averageBitrate` 的误差、最大 1 秒窗口（30 帧）的码率与单帧最大字节数只打印、不判。门槛与统计窗口一起取自编码库的开发板判据（[码率控制的测试](../../encode/rate-control/testing.md)"开发板测试"第 1 条：每份配置 270 帧，CBR 累计码率误差 ±10%，峰值受限 VBR 累计码率不超过峰值），与编码探针的 VBR 判据同一口径。Vulkan 对 VBR 只要求在虚拟缓冲（漏桶）窗口内不超过 `maxBitrate`、同时尽量接近 `averageBitrate`，没有给平均值的容差，也没有单帧上限 [参考: ext-src/vulkan-docs/proposals/VK_KHR_video_encode_queue.adoc:497-498][参考: ext-src/vulkan-docs/chapters/video/encode.adoc:2878-2909]；带噪声的画面上一帧 IDR 有 100～260 KB（开发板实测 CBR 4 Mbit/s 一组），按单帧折算的码率本来就远高于峰值，因此不判单帧。按 1 个 GOP 统计时这个门槛没有出处：帧级模型在建立或改码率重建之后的第一个 GOP 里仍在收敛（见 [design.md](design.md) 的"码率"），开发板实测 4→2 Mbit/s 改码率之后第一个 GOP 为 −11.2%，同一份读数按参考模型重放与 MPP 的模型逐步相同。 |
| `vkvenc.exe -bad` | 三项，输入是带噪声的 1080p 画面（同 `-rc` 的 CBR 组），DPB 是两张单层图像、每槽一张（setup 与参考的 `baseArrayLayer` 都是 0，`baseArrayLayer` 相对图像视图）：`bad-range`（1080p IDR 的码流范围只有 4096 字节，期望 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`；同一画面、范围足够的帧 0 的字节数必须大于 4096，否则测法不成立，同样判 `FAIL`）、`bad-stale-reference`（第 6 节 C 组的陈旧参考，期望 ERROR）、`bad-non-idr-i`（非 IDR 的 I，期望 ERROR）。每项之后再编一帧 IDR 要求 COMPLETE，核设备没有丢失、状态恢复。 |
| `vkvenc.exe -sync` | 一项 `sync`：码流缓冲建在非主机可见内存，先由 3D 队列填 0xFF；3D 队列写输入 → 编码队列编码（二值信号量）→ 3D 队列把码流拷进主机可见缓冲（时间线信号量，先提交等待、后信号）；同一帧另编一份直接写进主机可见的码流缓冲，两份逐字节比较。100 帧，`fail=0`。本组全 IDR、会话没有 DPB 槽，录制时不给 DPB 视图；记录函数只在一帧要 setup 槽或参考槽时取 DPB 视图，要用而没给时这一项判 `FAIL`，说明行写 "needs DPB image views ... dpb_views=NULL"。设备本地的码流缓冲不映射，建缓冲的函数此时收 NULL 的映射指针。 |
| `vkvenc.exe -all` | 依次运行 `-caps`、`-params`、`-h264`、`-hevc`、`-rc`、`-bad`、`-sync`，最后一行 `RESULT pass=<n> fail=<n> skip=<n>`。 |
| `vkvenc.exe -selftest` | 只处理数据、不打开 Vulkan：`selfcheck-slice-nals`（四字节起始码与一帧一片）、`selfcheck-slice-header-poc`（SPS 为 POC 类型 2 而片头按类型 0 写 16 位 POC 低位时，按类型 2 解析出的 `SliceQPY` 越界；CABAC 的 P 片读出 `cabac_init_idc` 与 `slice_qp_delta`）、`selfcheck-h264-sps-poc-kept`（编码各组的参数集核对：应用 POC 类型 2、取回类型 2 且 `hasStdSPSOverrides` 为 0 时通过，与开发板实测的取回值相同；取回类型 0 时失败，原因写出两种取值；应用类型 1 时期望改成 0 且置覆盖位）、`selfcheck-pps-more-rbsp-data`（3 字节 PPS 的 `more_rbsp_data`）、`selfcheck-level-idc` 与 `selfcheck-h265-level-idc`（两张级别表的换算）、`selfcheck-h265-parsers`（VPS、SPS、PPS 与片段头）、`selfcheck-h264-overrides`（覆盖位期待：FFmpeg 写法的参数集加探针的 IDR、P 片头期待 0，与开发板实测的取回值 0 相同；片头 `cabac_init_idc` 为 1、`num_ref_idx_active_override_flag` 为 1、应用 POC 类型 1 使 SPS 被改，三种各期待 1，来由写对应的一项）、`selfcheck-h265-overrides`（`-hevc` 各组的参数集因 SPS 被改期待 1，与开发板实测的取回值 1 相同；参数集都未改、片段头取硬件写的取值期待 0；`MaxNumMergeCand` 为 5 期待 1）。与其它组同给时只运行自检。 |
| `vkvenc.exe -any` | 选枚举到的第一台物理设备（电脑上用）；缺省按适配器名选 Mali 或 RK3588。 |

每项一行 `TEST <名> PASS|FAIL|SKIP <说明>`，字符串英文；末行 `RESULT pass=<n> fail=<n> skip=<n>`。退出码 0 表示没有 FAIL，1 表示有 FAIL，2 表示命令行参数不认识。缺省组是 `-caps`。`-out` 给码流与源画面的目录，不给时 `-h264` 的五组与 `-hevc` 的前六组记 SKIP；`hevc-ref-c`、`hevc-ref-f` 两个固定计划组仍正常运行（只核查询状态、不写文件）。

反馈查询的读法：`-h264`、`-hevc`、`-rc`、`-bad`、`-sync` 都用同一个读取函数，一次读一批查询，标志是 `VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_STATUS_BIT_KHR | VK_QUERY_RESULT_WAIT_BIT`，`stride` 是一条结果的字节数（启用的反馈值个数加状态一个，每个 8 字节：池子三位时 32、两位时 24）。读之前用 `0xCDCDCDCDCDCDCDCD` 填满结果缓冲，读回后逐条核对状态槽；仍是填充值时判 `FAIL`，说明行写哪一条查询、哪一槽、`stride` 与 "the driver did not write it"，以区分"驱动没写"与"写了 0"。另核两处，避免驱动只写低 32 位被掩盖：状态槽按规范是有符号整数，64 位结果的高 32 位必须是低 32 位的符号扩展，不符时说明行写 "is not a sign-extended 32-bit value" 与原值；状态为正时，各反馈值（偏移、字节数、覆盖位都受码流缓冲范围限制，远小于 4 GiB）的高 32 位必须为 0，不符时说明行写 "has a non-zero high half"、哪一槽与原值。状态为负时规范规定反馈值未定义，不核反馈值 [参考: ext-src\vulkan-docs\chapters\queries.adoc:1265-1271、3403-3404]。

逐帧反馈的判定（`-h264`、`-hevc` 与 `-rc` 的编码组）：

- 状态、偏移、字节数三项一起判：状态为 `COMPLETE`、偏移为 0、字节数大于 0 且不超过码流缓冲范围。不成立时写一行 `frame <n>: status … offset … bytes … overrides …` 与一项失败，这一帧不写文件、不核片头。
- 覆盖位（`BITSTREAM_HAS_OVERRIDES`）单独判：期待值按这一帧的输入计算，规则见驱动设计文档"反馈"一节（[design.md](design.md)）。查询只回 0 或 1，下列任一项成立即期待 1，否则期待 0：
  - H.264：这一帧用到的 SPS 或 PPS 被驱动改过（由探针里覆盖表的拷贝按应用输入计算）；片头 `num_ref_idx_active_override_flag` 不为 0；片头 `cabac_init_idc` 不为 0。
  - H.265：这一帧用到的 VPS、SPS 或 PPS 被驱动改过；片段头 `num_ref_idx_active_override_flag` 不为 0、`collocated_from_l0_flag` 不为 1、`MaxNumMergeCand` 不为 2；图像信息 `slice_temporal_mvp_enabled_flag` 不为 0、`short_term_ref_pic_set_sps_flag` 不为 0。与驱动一样不按片类型区分。
  - 片头取探针录制这一帧时交给 `vkCmdEncodeVideoKHR` 的那一份（由同一个填写函数给出）。
- 覆盖位不符时写一行 `frame <n>: overrides <取回值>, expected <期待值> (<来由>)`，来由列出改过的参数集或与硬件取值不同的片头项；只记一项失败，这一帧仍然写文件、核片头。原因：覆盖位不符不影响码流能否解码，跳过整帧会把一项期待错放大成整组没有码流。
- 现有各组的期待：`-h264` 与 `-rc` 的 H.264 组用 FFmpeg 写法的参数集，驱动不改 SPS 与 PPS，片头两项都是 0，期待 0；`-hevc` 与 `-rc` 的 H.265 组的 SPS 有被改的项，片段头的 `collocated_from_l0_flag` 为 0、`MaxNumMergeCand` 为 5，期待 1。

本驱动以外的设备：`caps-extensions` 与 `caps-encode-queue` 照实判 PASS 或 SKIP；编码能力、视频格式、质量级别、参数集与各编码组只打印、记 SKIP。本驱动建不起设备时 `TEST device FAIL`（不记 SKIP，免得把驱动缺陷报成不适用）。

## 开发板步骤

驱动包只换 Vulkan ICD（三架构）与随 `libpanvk` 变动的 D3D12 用户态驱动，内核与上一个包相同。适配器键的开关：`VideoEnable` = 1、`VideoEnc` = 1、`VideoEncodeH264` = 1、`VideoEncodeHevc` = 1。探针写出的码流与源画面放在 `C:\rock5t\tmp\vkvenc\`。全部步骤离屏，没有可见画面。

1. `vkvenc-arm64.exe -caps`。期望：末行 `RESULT pass=<n> fail=0`；队列族多一个带 `VIDEO_ENCODE` 的；两种格式的能力逐项与 [reference.md](reference.md) 的能力表相同。
2. `vkvenc-arm64.exe -params`。期望：取回的 SPS、PPS 解析之后，被覆盖字段与覆盖表相同，`hasOverrides` 与表一致（POC 类型 2 一组的 `pic_order_cnt_type` 保持 2，SPS 不置覆盖位）。
3. `vkvenc-arm64.exe -h264 -out C:\rock5t\tmp\vkvenc`。期望：五组各项 `PASS`；随后 `ffmpeg -v error -i <码流> -f null -` 不输出任何行；`ffmpeg -i <码流> -s <宽>x<高> -pix_fmt nv12 -f rawvideo -i <源> -lavfi psnr -f null -` 的平均 Y 峰值信噪比不低于 35 dB。
4. `vkvenc-arm64.exe -hevc -out C:\rock5t\tmp\vkvenc`。期望：前六组同第 3 条（码流换成 `.hevc`）；`hevc-ref-c` 三帧全 `COMPLETE`、`hevc-ref-f` 第 4 帧 `ERROR`，两项 `PASS`。
5. `vkvenc-arm64.exe -rc`。期望：`rc-cbr-h264`、`rc-cbr-h265` 270 帧的整段码率在 ±10% 以内；`rc-vbr-h264` 270 帧的整段码率不超过 6000 kbit/s（`judged: whole run <= peak`），相对平均 4000 kbit/s 的误差、最大 1 秒窗口与单帧最大字节数只记录；`rc-change-h264` 前 270 帧按 4 Mbit/s、后 270 帧按 2 Mbit/s 各自整段在 ±10% 以内，两段 `first GOP` 的读数只记录；`fail=0`。
6. `vkvenc-arm64.exe -bad`。期望：`bad-range` 的查询回 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`，`bad-stale-reference` 与 `bad-non-idr-i` 回 ERROR；三项之后设备不丢失，下一帧 IDR 仍然 COMPLETE。
7. `vkvenc-arm64.exe -sync`。期望：码流缓冲先由 3D 队列填 0xFF，编码后的两份逐字节相同，100 帧 `fail=0`。
8. 前后各取一次 `gpudiag state`。期望：编码节点的 `Submit`、`Done` 增量等于各项帧数加重编遍数，`Fail` 增量 0。
9. 与第 8 步同一时间读内核日志。期望：没有页错误与超时复位。
10. 开发板上的 FFmpeg 有 `h264_vulkan`、`hevc_vulkan` 编码器时：`ffmpeg -init_hw_device vulkan -i <源> -c:v h264_vulkan -frames:v 60 out.h264` 与 `hevc_vulkan` 各一次成功，产物按第 3 条判。没有编码器时删去这一步，以探针与软件解码回读为准。
11. 在开发板上运行 x64 的 `vkvenc.exe -all`（装载 `vulkan_panfrost_x64.dll`）。期望：判据与第 1 到 7 步相同，末行 `RESULT pass=<n> fail=0`。
12. 设 `RK_VK_VIDEO=0` 后运行 `vkvenc-arm64.exe -caps`，期望报没有视频编码族、`RESULT` 为跳过；再运行 `vkvdec-arm64.exe -caps`，期望与解码的上板结果相同（族号换算没有改变解码族）。

VBR 平均码率远低于目标的判读：VBR 一组改用带噪声的画面之前，开发板实测 `VBR 60 frames 81 kbit/s vs average 4000 (-98.0%)`。这是探针的画面过于简单，不是驱动的缺陷：

- 换算正确：`VBR` 取 `VENC_RC_MODE_PEAK_VBR`，`TargetBps` 取第 0 层的 `averageBitrate`，`PeakBps` 取 `maxBitrate`，帧率的分子与分母按原样传入，单位都是 bit/s（见 [design.md](design.md) 的码率一节与 [reference.md](reference.md) 的换算表）。编码库的峰值受限 VBR 按峰值分配、按平均值修正，与 MPP 的 `RC_VBR` 相同（[码率控制的设计](../../encode/rate-control/design.md)的"模式"一节）。
- 码率控制的方向正确：驱动日志逐帧的 `average QP` 从首个 IDR 的 15 逐步降到第 32 帧的 10，此后 28 帧都停在下限 10（库的缺省 QP 下限）；P 帧在下限上仍只有 79～97 字节，IDR 787～1084 字节。即使从第一帧起就在下限，渐变与方块的画面也只有每秒约 30 kbit 的码率，任何不写填充数据的码率控制都到不了 4 Mbit/s。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 未上板 | — | 尚未上板，待执行上一节第 1～12 步 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-VKV-ENC[:<切片名>]` 与 `VID-VKV-DEC:caps`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_video_enc*`、`!mesa:src/panfrost/vulkan/tests/`、`gpu-win:mesa/tests/vkvenc/` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panfrost` | `^meson test 退出码 0（` |
| `selftest` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only vkvenc -Src {mesa-src} && mesa\tests\out\x64\vkvenc.exe -selftest` | `^RESULT pass=[1-9][0-9]* fail=0 skip=0$` |
| `probe` | 切片 | `VID-VKV-ENC:probe` | — |
| `streams` | 切片 | `VID-VKV-ENC:streams` | — |
| `all-x64` | 切片 | `VID-VKV-ENC:all-x64` | — |
| `novideo` | 切片 | `VID-VKV-ENC:novideo` | — |
| `dec-caps` | 切片 | `VID-VKV-DEC:caps` | — |
| `cts-encode` | 切片 | `VID-VKV-ENC:cts-encode` | — |

- `code` 取 [README.md](README.md)"代码位置"表里编码自己的文件 `src/panfrost/vulkan/panvk_video_enc*`（公共头、规则、会话、参数集、录制、码率、执行与两种格式的换算），`tests/` 下的主机单测文件名同样以 `panvk_video_enc` 开头，排除；探针 `vkvenc` 的说明写在本文件，一并写进来。共用文件里的编码一支（能力查询、视频事实、队列、命令缓冲等）与解码共用，写进来会让解码一侧的改动把本模块的读数判旧，不写；判据文件的 `Paths` 另把能力查询、视频事实、报告计划与队列几份列进来，改动它们时要重跑本模块的切片。编码库 `src/rockchip/venc/` 归别的模块。
- `unit` 运行 `panfrost` 套件：本模块"主机单测"一节的十三个编码单测都在这个套件里，套件里还有解码与 PanVK 的其余单测，那些失败时这一项同样不通过。要 mesa 的 x64 构建，未在本机实跑；末行取 `mesa/build.ps1` 的 `meson test 退出码 <rc>（明细：…）`。
- `selftest` 编 x64 的 `vkvenc` 并运行 `-selftest`（只处理数据、不打开 Vulkan），末行 `RESULT pass=<n> fail=0 skip=0`，不写死项数。
- 各切片在同目录的判据文件 `board-checks.psd1` 里，都离屏、不写开关、不重启 GPU 设备、不需要有人在场；前提由模块顶层的 `Preflight` 读四个视频开关判（`VideoEnable`、`VideoEnc` 为没写或 1，适配器类键的 `VideoEncodeH264`、`VideoEncodeHevc` 为 1），不满足时判 `INVALID`。
- `probe`（"开发板步骤"第 1、2、5～8 步）：ARM64 的 `vkvenc` 依次运行 `-caps`、`-params`、`-rc`、`-sync`、`-bad`，各项逐项点名 `PASS`、末行 `skip=0`；`-params` 之前与 `-sync` 之后各读一次 `gpudiag state` 的 `video_jobs_enc`，`submit` 增量不为 0、`done` 增量等于 `submit` 增量，`fail`、`timeout`、`reset`、`reject`、`fault` 的增量为 0；`-bad` 有意让作业溢出与被拒，放在第二次读数之后。
- `streams`（第 3、4、10 步）：ARM64 的 `vkvenc -h264`、`-hevc` 把码流与源画面写进清空过的 `C:\rock5t\tmp\vkvenc`，开发板上的 FFmpeg（`C:\rock5t\tools\ffmpeg.exe` 或 PATH 上的 `ffmpeg.exe`）逐个软件解码：没有错误行、解出的帧数等于源画面的帧数、与源画面的平均 Y 峰值信噪比不低于 35 dB；FFmpeg 有 `h264_vulkan`、`hevc_vulkan` 编码器时各以 CQP 26 编一份同样判。要判的码流数由探针判 `PASS` 的组推出。开发板上没有 FFmpeg 时依赖它的各项记 `SKIP`，探针一侧照判。
- `all-x64`（第 11 步）：x64 的 `vkvenc -all -out C:\rock5t\tmp\vkvenc-x64` 在开发板上经仿真运行（装载 `vulkan_panfrost_x64.dll`），末行 `fail=0`、`skip=0`，选中的是本驱动。
- `novideo`（第 12 步的前半）：只对这一个进程设 `RK_VK_VIDEO=0`，`vkvenc -caps` 仍选中本驱动而编码扩展与编码族两项都是 `SKIP`、末行 `pass=0 fail=0`。后半"编码族加进来之后解码族不变"由 `dec-caps`（`VID-VKV-DEC:caps`，在编码缺省开着的开发板上运行解码的 `-caps`）判。
- `cts-encode` 的 `crash` 一步：只取 `dEQP-VK.video.encode.{h264,h265}.query_with_status_*` 八条（CTS 里带 `VK_QUERY_RESULT_WITH_STATUS_BIT_KHR` 读编码反馈查询的那一族：四条的源布局是 `_src_video_layout`，正是崩掉的四条；另外四条 `_src_general_layout` 在 CTS 里先被 `unifiedImageLayoutsVideo` 挡住，作对照），`run-deqp-vk.ps1` 用 `-Jobs 1 -BatchSize 1` 一条用例一个进程跑，因此每条各自的结果与退出码分得开。判据 `crash.gone` 要这八条里没有 `Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError`；这一步还是取证入口：`attempt ... exit <码>` 行给出崩溃进程的退出码（`-1073741819` = 0xC0000005 访问越界、`-1073740791` = 0xC0000409 栈溢出/快速失败、`-1073741676` = 0xC0000094 除零），`CRASH-STDERR` 行给出该进程 stderr 的尾巴（驱动自己的 `panvk:` 原因行写在这里），`CRASH-STDOUT` 行给出 deqp 在崩溃前打印的最后几行（`Test case '<用例>'..` 一类的开头行）。要以调试器取栈与崩溃地址时在板上用 `cdb -c "k;q" -o <deqp-vk.exe> <同上的参数>`（需要 Windows SDK 的调试工具；本步骤不写注册表、不开 WER 的 LocalDumps）。
