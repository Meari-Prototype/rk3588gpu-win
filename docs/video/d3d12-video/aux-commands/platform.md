# 视频辅助命令的平台事实

本文件写规范的原文、内核对视频节点时钟标定与解码结果的现状、开发板读数，以及一项无法查到来源的规范要求。机制与设计选择见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 规范的要求

三类视频队列都要支持谓词、时间戳查询与 history buffers：

> Predication, timestamp queries, and history buffers must be supported with the decode queue type.

同一句话在处理队列与编码队列一节重复 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:109、130、148]。

编码列表的谓词可以在编码操作之间设置：

> There must be support for using the Video Encode Command List function SetPredication in between encode operations defined in this API.

时间戳查询在同页另有一句要求 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:4134、4144]。

本模块的做法：

- 谓词：解码与编码列表在 CPU 上判定，处理列表用 3D 列表的条件渲染区间。
- 时间戳：写的是节点 0 的时间基；视频单元没有命令处理器，视频队列的时间戳由伴随的 Mali 队列写。
- history buffers：无法查到所指的做法，未实现，记录见本文末节。

## 谓词的规则

> AlignedBufferOffset is a multiple of 8 bytes.

> ResolveQueryData, BeginQuery and EndQuery are not predicated.

因此谓词的缓冲偏移按 8 字节对齐；查询、立即写入、标记与屏障不受谓词管，只有工作命令受管 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/predication.md:37、64]。

D3D12 的谓词语义：缓冲里的 64 位值与操作数比较，条件成立时其后的命令不执行。`EQUAL_ZERO` 在值为 0 时成立，`NOT_EQUAL_ZERO` 在值非 0 时成立。

## 视频解码统计的字段与状态

`NumMacroblocksAffected`：

> If Status is not 0, this member contains the accelerator's estimate of the number of super-blocks in the decoded frame that were adversely affected by the reported problem.

`BitRate`：

> For all other Status values, BitRate is set to zero.

`Status` 的取值：`OK` 0、`CONTINUE` 1、`CONTINUE_SKIP_DISPLAY` 2、`RESTART` 3、`RATE_EXCEEDED` 4。`RESTART` 的含义是"重新开始整个解码过程，从序列或随机访问入口开始" [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ns-d3d12video-d3d12_query_data_video_decode_statistics.md]；状态枚举见同目录的 `ne-d3d12video-d3d12_video_decode_status.md`。

本驱动报 `OK`、`CONTINUE`、`CONTINUE_SKIP_DISPLAY` 或 `RESTART`：作业完成且解码核没有报告码流错误报 `OK`，报告了码流错误报 `CONTINUE` 或 `CONTINUE_SKIP_DISPLAY`，失败报 `RESTART`；`BitRate` 与 `FrameRate` 报 0。`NumMacroblocksAffected` 不知道时取 `D3D12DDI_VIDEO_DECODE_MACROBLOCKS_AFFECTED_UNKNOWN_0032`（`0xffffffff`）[SDK: d3d12umddi.h:5090]。

## 内核现状

### 视频节点的时钟标定

视频单元自身没有按节点的时钟计数器，与 GPU 共用 GPLL。内核的 `CalibrateGpuClock` 对节点 0 与所有已报告的视频节点都受理，返回节点 0 的同一组读数；引擎序不为 0、节点序超出已报告的节点范围时拒绝（`RkgVidCalibrateSupported`，`driver/video_node_calc.h`）。请求的判定次序是设备句柄、输出缓冲指针、节点序、引擎序。

因此三类视频队列都能从运行时取得时间戳频率与标定：运行时按队列所在节点查询内核，视频节点回的是节点 0 的读数。

### 解码作业的结果读回

解码作业的判定与硬件读数写进所属解码上下文的 16 项结果环，条件是提交的私有数据为 3096 字节（`RKG_VID_SUB_DEC_PRIV`：3088 字节的写表加 8 字节用户序号）且用户序号非 0。内核接受 3088 与 3096 两种长度：旧调用方交 3088 字节，不写结果环；需要统计的调用方交 3096 字节。

用户态经转义 `0xE0B` 按上下文句柄与用户序号取回一项。出参 `rkgpu_video_dec_result` 为 56 字节、版本 2（`driver/rk3588gpu_wddm.h`），字段依次为：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 结构长度，56 |
| 4 | `Version` | 结构版本，2 |
| 8 | `Found` | 1 = 在本上下文的结果环里找到该用户序号；0 = 没有找到，是内核的正常回答 |
| 12 | `Fence` | 作业的提交栅栏号 |
| 16 | `Verdict` | 判定：0 无判定、1 完成、2 失败、3 超时、4 页错误 |
| 20 | `Status` | 判定所用的单元状态读数（VDPU381 为 `0x380`） |
| 24 | `MmuStatus` | 判定所用的 IOMMU 中断状态读数 |
| 28 | `ReadOk` | 1 = `Status` 与 `MmuStatus` 来自硬件中断判定；0 = 没有硬件读数 |
| 32 | `UserSeq` | 提交时的用户序号（64 位） |
| 40 | `ErrRead` | 1 = `StreamErr` 与 `ErrMbs` 来自解码核的出错状态字（VDPU381，判定为完成、失败或超时）；0 = 没有这组读数，两个字段为 0 |
| 44 | `StreamErr` | `RKGPU_VDEC_SERR_*` 位的组合；0 = 解码核没有报告码流错误 |
| 48 | `ErrMbs` | 解码核报告的这一帧出错宏块数（VDPU381 `0x39C`） |
| 52 | `Reserved` | 保留，为 0 |

用户态的这一层在 `pan_wddm_kmod_video_dec_result_dev`（按 kmod 设备发转义）。长度、版本或用户序号与本驱动读的布局不符时（内核驱动与用户态驱动不是同一个驱动包里的），这一层写一行字段、取值与期望值，回 `PAN_WDDM_KMOD_VIDEO_DEC_RESULT_LAYOUT`，并把内核写回的字节交给调用者；解码统计据此写一行布局不符的原因（见 `reference.md`）。

## 开发板读数

开发板实测（含视频节点时钟标定的改动；`d3d12probe -vaux`）：

| 项 | 读数 |
|---|---|
| 解码队列的时间戳频率 | 24000000 Hz |
| 编码队列的时间戳频率 | 24000000 Hz |
| 处理队列的时间戳频率 | 24000000 Hz |
| `CalibrateGpuClock` 节点 0 | 状态 `0x00000000`，频率 24000000 Hz |
| `CalibrateGpuClock` 节点 1 | 状态 `0x00000000`，频率 24000000 Hz |
| `CalibrateGpuClock` 节点 3 | 状态 `0x00000000`，频率 24000000 Hz |

三类视频队列的时间戳频率与校准都取得，节点 1 与节点 3 的回执与节点 0 同值；`calib_cpu` 换算后落在参考队列（计算队列）的校准窗口内。

上板结论：

- 三类视频队列的时间戳可用。`d3d12probe -vaux` 的时间戳一项在两个适配器上都通过，频率 24000000 Hz，换算后的时刻落在参考队列（计算队列）的两次校准之间。
- 解码作业的结果读回对好帧返回"完成"与 `Status` 0。把 H.264 切片中间的 16 字节取反后，VDPU381 仍把这一帧解完：`0x380` = `0x00000107`，出错状态字 `0x384`～`0x39C` 为 `00000000 00000000 00000000 00000000 00000000 00000001 00000000`（片数 1、出错宏块数 0）。这种损坏硬件读数里没有任何错误，查不出来。VDPU381 的出错状态字与出错宏块数（reg225～reg231）见 [design.md](design.md) 的"解码核的码流错误"。

## history buffers

规范要求解码、处理、编码三类视频队列都支持 history buffers。本机资料里无法查到所指的做法。查证范围：

- DirectX-Specs 全目录的 `D3D12_Video_Motion_Estimation.md` 与其余视频规范。
- WDK 的 `d3d12umddi.h` 全目录。
- `ms-sdk-api-d3d12video` 的 372 页；在该目录搜索 `histor` 没有结果。
- 搜索词：`history buffers`、`history buffer`、`histor`。

没有已知的公开来源，因此本模块未实现这一项。
