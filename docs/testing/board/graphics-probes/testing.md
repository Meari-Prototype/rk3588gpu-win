# 图形测试程序的验证记录

本文件记图形测试程序在开发板上的验证记录与探针输出原文。程序、参数与判据见[图形测试程序](README.md)（`TST-BRD-PROBE`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.805 | `d3d11probe -presentcaps`，旧路径，适配器是本项目的只渲染适配器。会话 0：合成交换链无法创建，返回 `0x887a0022`，共享句柄一段打 `n/a`；其余两段仍然，`RESULT pass=4 fail=0`。会话 1：合成交换链建成；缓冲 0 的两个共享句柄调用都返回 `0x80070057`、句柄为空；`supported=1 indep_flip=0`；1080p 拷贝平均 1.129 ms，读回一致；`RESULT pass=4 fail=0` |
| 2026-10-24 | 0.0.1024.805 | `vkswap` 会话 1，旧路径，主显示器是虚拟显示器。`-show -frames 600`（256×256）999.40 帧/秒；`-show -frames 300 -size 1920x1080` 87.56 帧/秒，实际交换链 1920×1061。两次都是 FIFO，`d3d11=no dcomp=no` |
| 2026-11-03 | —（电脑实测） | 缺省选适配器的规则在电脑上运行：五个适配器全部被排除，本机没有可选的适配器。`d3d11probe -presentcaps` 退到 `adapter[0]` 并打 `NOTE`；`fmtprobe` 与 `fl11probe` 报 `no adapter selected` 退出 2；`opmprobe` 把显示器视为别人的，判 `SKIP`。实测适配器类型位：NVIDIA 主适配器 `type=0x031b`，Intel `type=0x2323`，两个 NVIDIA 间接显示适配器 `type=0x0342`，基本渲染驱动 `type=0x0105` |
| 2026-11-03 | —（电脑实测） | `opmprobe` 判显示器是否属于选中的适配器改为只比 LUID：缺省路径与 `-luid` 用同一个选中的 LUID，`reason=` 写 LUID 相同与否。本机五个适配器全部被排除、没有选中的 LUID，显示器判 `ours=0 reason=no adapter selected, so no monitor is ours`；`TEST opm_not_initialized SKIP`、`RESULT monitors=1 ours=0 outputs=2 started=2 exit=0` |
| 2026-11-28 | —（电脑实测） | `d3d11probe -stereo`（v1.45）主机自测。WARP（`-warp`）：适配器没有输出口，`modes` 打 `outputs=0`、这项按 SKIP 计；两层数组纹理跨进程共享建得出、子进程 `OpenSharedResource1` 返回 `0x00000000`；`RESULT pass=4 fail=0 exit=0`。NVIDIA（`-luid`）：`windowed_enabled value=0`；输出口 0 报 277 条模式、`stereo=0`（本机没有立体显示器）；`array_share` 三个 HRESULT 全 0；`RESULT pass=5 fail=0 exit=0` |
| 2026-12-06 | 32.0.1206.651 | `d3d11probe -hwfq` 由切片 `DSP-SCAN-HWFQ:queue-late` 在开发板上运行与判定，全项通过：`RESULT pass=5 fail=0 exit=0 fl=11_1 adapter="RK3588 Mali-G610 GPU"`，三段共 283 帧按叠加平面出（`hwfq mode composed=0 overlay=283 none=0 failure=0 n/a=1`），段内间隔相符数 173/175 与 88/95，`present failures 0`。`GetFrameStatisticsMedia` 这一步返回 `0x887a000b`，探针按 `counting n/a` 计，统计数据取自呈现计数。原文见下节代码块。出处 `20261206-0715-board-run/DSP-SCAN-HWFQ/queue-late/hwfq.txt` 第 33～87 行与同目录 `summary.txt` 第 24～35 行（日志不入库） |
| 2026-12-12 | 30.26.1212.1450 | `d3d11probe -pdur` 由切片 `TST-BRD-PROBE:pdur` 在会话 1 运行与判定，全项通过：`RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="RK3588 GPU"`，四次查询都回 `0x00000000` 且 `smaller 0 larger 0`，用户态驱动没有可设的呈现时长，`TEST pdur_present` 记为 SKIP（切片判 PASS 或 SKIP 都算过），没有 `pdur_setup` 失败；内核日志没有 E 级行、页错误与超时恢复。原文见下节代码块。出处 `20261212-1457-board-run/TST-BRD-PROBE/pdur/pdur.txt` 第 36～48 行与同目录 `summary.txt` 第 23～26 行（日志不入库） |

会话 1 的 `-presentcaps` 三段原文：

```
    comp_swapchain CreateSwapChainForComposition=0x00000000 buffers=2 size=1920x1080 flip=FLIP_SEQUENTIAL
    buf0_shared   GetSharedHandle=0x80070057 handle=null CreateSharedHandle=0x80070057 handle=null
    presentation  dcomp.dll=loaded CreatePresentationFactory=0x00000000 supported=1 indep_flip=0
    copy1080p     n=20/20 avg=1.129 ms max=5.950 ms readback=match ok    164.029 ms
```

`vkswap` 两组 STATS 原文，先 256×256、后 1920×1080：

```
STATS frames=600 wall_ms=600.360 fps=999.40 cpu_per_frame_ms=0.547 present_avg_ms=0.769 present_max_ms=3.367 acquire_avg_ms=0.002 acquire_max_ms=0.017 mode=FIFO size=256x256 d3d11=no dcomp=no
STATS frames=300 wall_ms=3426.417 fps=87.56 cpu_per_frame_ms=9.167 present_avg_ms=11.117 present_max_ms=25.513 acquire_avg_ms=0.006 acquire_max_ms=0.025 mode=FIFO size=1920x1061 d3d11=no dcomp=no
```

`d3d11probe -stereo`（v1.45）电脑自测原文。WARP（`-warp -stereo`，省略适配器枚举与步骤行）：

```
D11P-STEREO windowed_enabled value=0
TEST stereo_windowed PASS
D11P-STEREO modes outputs=0 (the selected adapter has no outputs) SKIP reason=no_outputs
TEST stereo_modes   SKIP
    child pid=33284 deadline=8000 ms exit=0x0
    child: STEREOCHILD open=0x00000000 step=open_shared_resource1 hr=0x00000000 fl=11_1
D11P-STEREO array_share create=0x00000000 handle=0x00000000 open=0x00000000
TEST stereo_array_share PASS
RESULT pass=4 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

NVIDIA RTX 4070 SUPER（`-luid 0:126c9 -stereo`，同上省略；`first8` 行的重复条目是驱动报的原样）：

```
D11P-STEREO windowed_enabled value=0
TEST stereo_windowed PASS
D11P-STEREO modes output=0 device="\\.\DISPLAY1" hr=0x00000000 count=277 stereo=0 first8=640x480@60/1,640x480@100/1,640x480@100/1,640x480@120/1,640x480@120/1,640x480@59940/1000,640x480@119880/1000,640x480@119880/1000
TEST stereo_modes   PASS
    child pid=65996 deadline=8000 ms exit=0x0
    child: STEREOCHILD open=0x00000000 step=open_shared_resource1 hr=0x00000000 fl=11_1
D11P-STEREO array_share create=0x00000000 handle=0x00000000 open=0x00000000
TEST stereo_array_share PASS
RESULT pass=5 fail=0 exit=0 fl=11_1 adapter="NVIDIA GeForce RTX 4070 SUPER"
```

- 板上缓冲 0 的两个共享句柄调用与电脑参照一样返回 `0x80070057`。
- 板上 `indep_flip=0`，与 WARP 相同。
- 1080p 的帧率基线与它的含义见[桌面会话中的显示 › 验证记录](../../../vulkan/wsi/session-display/testing.md#验证记录)。

## `-hwfq` 的板上原文

`d3d11probe -hwfq` 是硬件翻转队列的排队探针，用法、画面与判据见[图形测试程序](README.md)的 `-hwfq` 一节。开发板上由[硬件翻转队列](../../../display/scanout/hw-flip-queue/testing.md)模块的切片 `DSP-SCAN-HWFQ:queue-late` 运行与判定（它的 `hwfq` 一条）。下面是那一片在开发板上的探针输出原文（驱动包 32.0.1206.651，读数见上表）：

```
    hwfq dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    hwfq window  borderless primary monitor 1920x1080 at (0,0)
    hwfq swapchain 1920x1080 buffers=6 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1 max frame latency 6
    hwfq picture  background=0.10,0.10,0.12 block=48x48 color=0.00,0.80,0.70 speed=220 px/s
    hwfq media GetFrameStatisticsMedia failed, hr=0x887a000b; counting n/a
    hwfq seg 1 last present count 182
    hwfq seg 1 interval 1: presents 182, stats 182, spacing ok 173/175, present failures 0
TEST hwfq_seg1      PASS
    hwfq seg 2 last present count 278
    hwfq seg 2 interval 2: presents 96, stats 96, spacing ok 88/95, present failures 0
TEST hwfq_seg2      PASS
    hwfq seg 3 interval 1: presents 6, present failures 0
TEST hwfq_exit      PASS
    hwfq mode composed=0 overlay=283 none=0 failure=0 n/a=1
RESULT pass=5 fail=0 exit=0 fl=11_1 adapter="RK3588 Mali-G610 GPU"
```

- `hwfq seg 2 last present count 278` 是两次呈现的累计（段 1 的 182 加段 2 的 96），不是段 2 自己的帧数。
- `spacing ok <相符>/<可判>` 的两个数是相符次数与可判次数，两者不等说明有几次提交的间隔落在判据允许的窗口之外。

## `-vrr` 的板上原文

`d3d11probe -vrr` 是带撕裂许可的直接翻转探针，用法、画面与判据见[图形测试程序](README.md)的 `-vrr` 一节。板上运行一次之后，把下面几组原文抄进上面的验证记录表与本节的代码块：

- `vrr tearing`、`vrr window`、`vrr swapchain`、`vrr picture` 四行。
- 四档各一行 `vrr band <帧率> fps`。
- `TEST vrr_49`、`TEST vrr_52`、`TEST vrr_55`、`TEST vrr_58` 与末行 `RESULT`。

```
    vrr band 49 fps for 2 s: presents <帧数>, stats <有统计的帧数>, present count step median <增量>, sync qpc interval median <间隔> us, samples <样本数>, present failures <次数>
TEST vrr_49          PASS
TEST vrr_52          PASS
TEST vrr_55          PASS
TEST vrr_58          PASS
```

## `-pdur` 的板上原文

`d3d11probe -pdur` 是呈现时长的查询与设置探针，用法、画面与判据见[图形测试程序](README.md)的 `-pdur` 一节。开发板上由切片 `TST-BRD-PROBE:pdur` 运行与判定（见“判据汇总”）。下面是那一片在开发板上的探针输出原文（驱动包 30.26.1212.1450，读数见上表）：

```
    pdur media QueryInterface(IDXGISwapChainMedia)=0x00000000
    pdur query duration 416667: hr=0x00000000 smaller 0 larger 0
    pdur query duration 417083: hr=0x00000000 smaller 0 larger 0
    pdur query duration 333333: hr=0x00000000 smaller 0 larger 0
    pdur query duration 200000: hr=0x00000000 smaller 0 larger 0
    pdur set skipped: the user-mode driver answers smaller 0 for 416667, so there is no present duration to set
TEST pdur_query      PASS
TEST pdur_present    SKIP
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="RK3588 GPU"
```

- 四个 `smaller` 都是 0 时没有可选的最短呈现时长，探针不设时长、那一段不提交 `pdur present` 与 `pdur reset duration 0` 两行，`TEST pdur_present` 记 SKIP。本驱动当前就是这个状态。

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/d3d11probe/d3d11probe.c` | `—` |
| `pdur` | 切片 | `TST-BRD-PROBE:pdur` | `—` |

- `code` 只取 `-pdur` 所在的 `d3d11probe.c`，与本表唯一的切片对应。
- `pdur` 在会话 1 运行 `d3d11probe -pdur`：`IDXGISwapChainMedia` 取得到，四次查询都返回 `S_OK`（`TEST pdur_query PASS`），`TEST pdur_present` 为 PASS 或 SKIP（用户态驱动回 0/0 时 SKIP），没有 `pdur_setup` 失败，末行 `fail=0`，内核日志没有 E 级行、页错误与超时恢复。画面是盖满主显示器的深灰底与一个平移的小方块，约 2 秒，不做整屏换色；判据只读探针的输出，不需要人看屏。
