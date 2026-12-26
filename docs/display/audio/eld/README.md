---
id: DSP-AUD-ELD
title: ELD 与插拔通知
paths:
  - driver/dispout_eld.h
  - driver/dispout_eld.c
  - driver/dispout_audio.h
  - driver/dispout_audio.c
  - driver/dispout_child.c
---
# ELD 与插拔通知

由 EDID 的 CTA 音频数据块生成 ELD，经驱动间接口交给 HDMI 音频驱动；插拔与换模式时通知它。

- 文档状态：现状。

## 职责

- 负责：由 `Tgt[Port]` 缓存的 EDID 原始字节构造 CEA-861 第 2 版 ELD：显示器名、CTA 版本、厂商与产品码、至多 15 个短音频描述符、扬声器分配、连接类型（两个 HDMI 口写 HDMI，目标 2 写 DP，见[连接类型](#连接类型)）、音频延迟。
- 负责：判定显示器是否声明支持音频，判据是 CTA 扩展块头的基本音频位。音频包与时钟再生共用这一判定。
- 负责：登记命名回调对象 `\Callback\RkHdmiAudio`；在设备启动完成、显示器接上、拔掉、换模式、EDID 变化与设备停止时对相关的口发出状态消息；回答音频驱动的查询消息。消息格式见 [design.md › 驱动间接口](../design.md#驱动间接口)。
- 负责：从系统取得的显示器容器 ID 按口记进显示上下文，随状态消息与查询应答转发；没有取得时消息里是全 0。取得点在 `DxgkDdiGetChildContainerId`（`driver/dispout_child.c`），值的来源见 [显示器容器 ID](../../monitors/container-id/README.md)（`DSP-MON-CID`）。
- 不负责：EDID 的读取与缓存，归 [EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`）。
- 不负责：容器 ID 的生成，归操作系统；本模块转发 [显示器容器 ID](../../monitors/container-id/README.md)（`DSP-MON-CID`）取得的值。
- 不负责：Windows 侧的插孔状态与显示器信息的上报，归 [HDMI 音频驱动](../audio-driver/README.md)（`DSP-AUD-DRV`）中 `csaudiork3x` 的补丁。

## 复用什么、新写什么

| 内容 | 来源 | 说明 |
|---|---|---|
| ELD 的构造 | 移植 Linux `drm_edid.c` 的 `drm_edid_to_eld`，MIT，保留原版权声明 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5704-5776] |
| ELD 的字段偏移 | Linux `drm_eld.h`，MIT | [参考: ext-src/linux-hdmi-audio/include/drm/drm_eld.h:14-67] |
| CTA 数据块的遍历 | 复用本项目 EDID 解析器的块遍历 | 解析器现在识别 HDMI VSDB、HDMI 论坛能力块、Y420VDB，不识别音频数据块（标签 1）与扬声器分配块（标签 4），见 [EDID 读取与解析 › reference.md](../../monitors/edid/reference.md#能力块的字节位置) |
| 回调对象、消息与通知时机 | 新写 | 与 HDMI 音频驱动的补丁共用一个头文件，该头文件随补丁提交上游的 `drivers/include/` |

- EDID 缓存最多 512 字节（4 块），CTA 扩展块在其中，构造 ELD 无需重读 EDID。
- 通知在 PASSIVE 发出，发出时不持有 `Disp->Lock` 与 `Disp->Ddc.DdcLock[]`。状态在显示锁内按 `Tgt[Port]` 的快照造好（接上、换模式、拔掉与设备启停都经过这一步），随后由一个系统工作项调用 `ExNotifyCallback`。工作项以本驱动的驱动对象为 `IoObject`（`IoInitializeWorkItem`、`IoQueueWorkItemEx`），系统在工作项例程返回之前保持驱动映像加载；同一时刻至多一个工作项，设备启动时分配一份、停止时释放；工作项例程只复制本模块的快照，不读显示上下文、不取显示锁与 DDC 锁。插拔路径在热插拔线程里、换模式路径在系统的提交线程里，两者都不在回调里等待。

## 移植来源与许可

ELD 的构造与显示器名的取法移植自 Linux 的 `drivers/gpu/drm/drm_edid.c`（`drm_edid_to_eld`、`get_monitor_name`），ELD 的字段偏移取自 `include/drm/drm_eld.h`。两处都按 MIT 许可发布，原文的版权与许可声明如下。

- `drm_edid.c`：
  - `Copyright (c) 2006 Luc Verhaegen (quirks list)`
  - `Copyright (c) 2007-2008 Intel Corporation`，`Jesse Barnes <jesse.barnes@intel.com>`
  - `Copyright 2010 Red Hat, Inc.`
- `drm_eld.h`：
  - `Copyright © 2023 Intel Corporation`

许可正文：

```
Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sub license,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice (including the next
paragraph) shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT. IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

`driver/dispout_eld.h` 保留 `SPDX-License-Identifier: MIT` 与上述版权行，许可正文见本节。

## 与 Linux 的偏差

- 输入是原始 EDID 字节，不经过 Linux 的 `drm_edid` 与 `struct edid` 包装。
- 连接类型由调用方给出，不按连接器判：Linux 在 `drm_edid_to_eld` 里按 `connector_type` 写 HDMI 或 DP，本驱动的两个 HDMI 口传 HDMI、目标 2 传 DP，见[连接类型](#连接类型)。
- 描述符的遍历只覆盖基础块与 CTA 扩展块（标签 `0x02`）的 DTD 区。Linux 的 `drm_for_each_detailed_block` 还会扫 VTB 扩展块（标签 `0x10`），`cea_db_iter` 会收 DisplayID 里的 CTA 数据块；本实现不读 VTB 与 DisplayID。
- CTA 数据块的遍历规则与本项目 EDID 解析器相同：修订号小于 3 的块没有数据块集合，`d`（字节 2）不在 4～127 时整块的 DTD 区都不读。

## 代码落点

| 文件 | 内容 | 现状 |
|---|---|---|
| `driver/dispout_eld.h` | 纯函数与常量：由 EDID 原始字节造 ELD（`RkgDispEldBuildEx` 收连接类型，`RkgDispEldBuild` 固定 HDMI）、基本音频判定（`RkgDispEldCtaAudio`）、ELD 的字节偏移与结果码。不含 `ntddk.h`，进主机单测 | 已实现 |
| `driver/dispout_eld.c` | 按 `Tgt[Port]` 缓存的 EDID 造 ELD（`RkgDispEldBuildPort`，连接类型 HDMI），供回调对象使用 | 已实现 |
| `driver/dispout_audio.h` | 回调对象名、消息与状态的结构（`RKG_DISP_AUDIO_MSG`、`RKG_DISP_AUDIO_STATUS`）、`Size` 与 `Version` 检查、状态构造与查询应答的纯函数；进主机单测 | 已实现 |
| `driver/dispout_audio.c` | 回调对象的按需建立、登记与注销；状态快照与工作项通知；查询应答的回调；设备启停入口（`RkgDispAudioStart`、`RkgDispAudioShutdown`）。状态快照按三个口各一份（0、1 是两个 HDMI 口，2 是目标 2） | 已实现 |
| `driver/dispout_child.c` | `DxgkDdiGetChildContainerId` 把系统给的 GUID 按子设备号记进显示上下文（`ContainerIdValid[]`、`ContainerId[]`），三个子设备都记 | 已实现 |
| 热插拔、换模式、设备启停路径 | 调用通知入口：换模式与点亮在 `RkgDispAudioPort1Apply` 里记快照；拔掉在 `RkgDispHpdChange` 里同步；设备启停在 `RkgDispStart`、`RkgDispStop` 里调 `RkgDispAudioStart`、`RkgDispAudioShutdown`；目标 2 在 `RkgDispDpConnect`、`RkgDispDpDisconnect`、`RkgDispDpSetMode`、`RkgDispDpPowerRequest` 与 `RkgDispDpOutputStop` 里同步 | 已实现（三个口的连接状态、ELD 与音频状态都记入本模块的快照） |

- ELD 的字节布局与 Linux 的 `drm_edid_to_eld` 相同：版本 2（CEA-861D 及以下）、连接类型按口给（见[连接类型](#连接类型)）、至多 15 个 SAD、扬声器分配取最后一个块、厂商与产品码按 EDID 字节 8～11 原样复制。端口 ID 与音频同步延迟留给驱动填，本模块写 0。有效字节数是 4 + 基线块长度 × 4，最多 80 字节，交出的缓冲固定 128 字节。
- 显示器名按 Linux `get_monitor_name` 的口径：遍历基础块的四个描述符与各 CTA 扩展块的 DTD 区，后命中的 `0xFC` 覆盖先命中的，因此取最后一个；描述符的判定要求字节 0、1 与字节 2（pad1）都为 0。名字从描述符字节 5 起，最多 13 字节，只截到 `0x0A`，不裁尾部的空格。
- 基本音频的判据是 CTA 扩展块头（字节 3）的 bit6，与音频数据块是否存在无关；音频包的门判取同一个结果。开发板上三份 EDID 的该字节：Linkr `0x31`（不声明）、SAMZHE `0xF4`、Pixio `0x71`（都声明），与 `edid-decode` 的 "Basic audio support" 一行一致。
- CTA 数据块的遍历规则与 [EDID 读取与解析](../../monitors/edid/README.md)（`DSP-MON-EDID`）相同：修订号小于 3 的块没有数据块集合，`d`（字节 2）不在 4～127 时整块的 DTD 区都不读；越界的数据块停止本块。
- 只读 `Tgt[Port]` 的 EDID 缓存，不取锁、不写寄存器，在 PASSIVE 调用。测试见 [testing.md](testing.md)。

## 连接类型

ELD 字节 5 的 bit3:2 是连接类型，取值照 Linux 的 `DRM_ELD_CONN_TYPE_HDMI`（0）与 `DRM_ELD_CONN_TYPE_DP`（1）[参考: ext-src/linux-hdmi-audio/include/drm/drm_eld.h:35-41]。Linux 按连接器的类型写这两个值 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5767-5769]；本驱动没有连接器对象，改由调用方给出：

| 口 | 目标 | 连接类型 | ELD 字节 5 的 bit3:2 |
|---|---|---|---|
| 0 | 丝印 HDMI 1 | HDMI | `00` |
| 1 | 丝印 HDMI 2 | HDMI | `00` |
| 2 | DP0 | DP | `01` |

- 纯函数 `RkgDispEldBuildEx` 收连接类型，`RkgDispEldBuild` 是取 HDMI 的那一份（`driver/dispout_eld.c` 的按口入口 `RkgDispEldBuildPort` 用它，两个 HDMI 口的字节与加连接类型之前逐字节相同）；目标 2 由 `RkgDispAudioBuildStatus` 在锁内对 `Tgt[2]` 的 EDID 缓存调 `RkgDispEldBuildEx` 传 DP。
- 只有字节 5 的 bit3:2 随连接类型改，其余字节（显示器名、SAD、扬声器分配、基线块长度）逐个相同。
- 音频驱动按这个字段报 `KSJACK_SINK_INFO` 的 `ConnType`：收到 1 报 DisplayPort，其余报 HDMI（补丁在社区驱动一侧，见 [HDMI 音频驱动 › 补丁的内容](../audio-driver/README.md)）。
- 其余取值（bit3:2 为 `10`、`11`）本驱动不写：`RkgDispEldBuildEx` 对连接类型不是 0 或 1 的调用回参数错误，缓冲与信息结构都不动。

## 消息、状态与通知

- 消息与社区驱动补丁的 `RK_HDMI_AUDIO_MSG` 逐字段相同，共 168 字节：`Size`、`Version`（1）、`Type`、`Port`、`Flags`、`EldLength`、`Eld[128]`、`ContainerId`。`Port` 0、1 是两个 HDMI 口，2 是目标 2（DP0）；消息版本与布局不因第三个口改变。两个驱动各自以 `Create = TRUE`、`AllowMultipleCallbacks = TRUE` 调用 `ExCreateCallback`，再登记自己的回调；因此加载先后不影响接口，任一方不在时另一方仍然工作。
- `Flags` 的 bit0 表示"显示器已连接且 EDID 有效"，bit1 表示"显示器声明支持音频"，bit2 表示"音频状态已打开"（两个 HDMI 口取音频配置入口的结果，目标 2 取 `Tgt[2].AudioOn`，都只在 bit0 置位时置位）。没有 ELD 时 `EldLength` 为 0、`Eld` 与 `ContainerId` 全 0。
- 状态消息在以下时刻发出：设备启动完成（`RkgDispStart`）、显示器接上（`RkgDispHpdChange` 在接上入口读完 EDID 之后同步状态）、换模式（`RkgDispModeProgram` 内的音频配置）、EDID 变化（被忽略的 HPD 脉冲之后重读出不同的 EDID）、拔掉（`RkgDispHpdChange` 清 EDID 之后）与设备停止（`RkgDispStop`，三个口的 `Flags` 都为 0）。目标 2 的接入点是 `RkgDispDpConnect`（读完 EDID 并报告接上之后）、`RkgDispDpDisconnect`（清缓存并报告断开之后）、`RkgDispDpSetMode` 与 `RkgDispDpPowerRequest` 的 D0 分支（每次打开视频流、在 `RkgDispDpAudioOpen` 之后）、`RkgDispDpPowerRequest` 的 D3 分支与 `RkgDispDpOutputStop`（关流之后 `Tgt[2].AudioOn` 清 0）。同一份状态不重复发。
- 设备停止的顺序：先置停止标志（不再排新工作项、工作项不再发消息），不设超时地等工作项空闲（例程清掉排队标志之后置空闲事件），释放工作项，再由停止路径直接发三个口的 `Flags = 0` 末条状态，然后注销回调、释放对象引用。工作项没结束之前停止路径不注销回调、不返回。
- 工作项退出时，"没有待发状态"的判定与清掉排队标志在同一个自旋锁临界区内完成；判定之后才置上的状态由状态快照入口重新排一个工作项，因此不会留下"有待发状态却没有工作项"的窗口。
- 查询消息由音频驱动启动时发出（`Size` 168、`Version` 1、`Type` 2、填好 `Port`）。本驱动的回调先比 `Size` 与 `Version`，再看 `Type` 与 `Port`（0～2），在同一缓冲内填入状态并把 `Type` 改成 1。返回后 `Type` 仍为 2 表示本驱动不在，音频驱动按基本播放工作。回调只复制本模块的快照，写完立即返回；本驱动自己广播的状态（`Type` 1）与不认识的 `Type` 忽略。
- 拒绝与失败都写出对象、字段与取值：消息指针、`Size`、`Version`、`Type`、`Port`，回调对象创建或登记失败写返回码；同一原因只写第一次，之后只计数。日志字符串用英文。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）、[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：[HDMI 音频驱动](../audio-driver/README.md)（`DSP-AUD-DRV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [testing.md](testing.md)：主机单测与开发板验证的现状。
