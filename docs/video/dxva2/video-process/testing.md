# 视频处理与 DXVA-HD 的测试

单测在电脑上运行；视频处理与 DXVA-HD 的绘制要在开发板上核对。判据的道理见 [design.md](design.md)，日志行与原因短词见 [reference.md](reference.md)。

## 单元测试

测名 `d3d10umd_d3d9_video_state`，源码 `src/gallium/frontends/d3d10umd/video/D3D9VideoState_test.cpp` 的第 25～27 组与第 30 组；函数表的处置在 `d3d10umd_d3d9_functable`（`D3D9FuncTable_test.cpp`）。覆盖：

- 第 25 组，DXVA2 视频处理的入参核对与参数换算：扩展格式的字段位置（按 SDK 的位域布局拼一个字再逐项取回）、颜色空间换算（含未定的矩阵与范围、没有对应一档的 SMPTE240M 与 48～208、RGB 子流的 RGB 范围）、换算出的字交给绘制层的同一份对照（`MapColorSpace11` 的矩阵与范围）、样本格式的核对、子流的样本格式与九种格式、子流样本数的 0、1、7、8 与上限加一、子流样本的四类拒绝、场序与按场取行的换算（逐行设备拒绝隔行样本、bob 设备按时刻选场、单场样本、时长不大于 0、表外值、`BobField` 与 `BobRowsAt` 的顶场与底场）、场序提示的 RFF 与 TFF、ProcAmp 的 16.16 到滤镜取值（含半格与越界）、alpha 的定点到浮点、RECT 与矩形核对（320×240 的源、640×480 的输出、越界与反向）、建设备的四类拒绝、设目标的六类拒绝、一次 blt 的七类拒绝（句柄不是视频处理设备排第一）、输出状态与流状态一律取本次的字段（`VpOutputStateOf` 与 `VpSampleStreamStateOf` 不收 Changed 位：目标矩形、背景色、alpha 与子流的两个矩形、平面 alpha 首次 blt 就生效，alpha 越界裁到 [0, 1]）、格式换算与能力表判据。
- 第 26 组，DXVA-HD 的状态归类与字段核对：状态值取 SDK 头的 `DXVAHDDDI_BLT_STATE` 与 `DXVAHDDDI_STREAM_STATE` 原值，逐值核对归类（五个与十七个枚举值、`Private`、枚举以外的值）、两套类别名的唯一性、每个状态的合法值与越界值（矩形的四个边与 16384 的上限、背景色的 RGB 与 YCbCr 两组范围与 NaN、两个颜色空间字的 xvYCC 与保留值、alpha 填充的模式与流号、收缩的尺寸、帧格式、输出速率的自定帧率、平面 alpha、调色板的 0 与 256 与 257 项、亮度键的上下界、像素宽高比、旋转的四档、七个滤镜的范围与不报的三种）、`Private` 与枚举外值的原因短词，以及入口只许回的三种返回码（`HdHrValue` 的三个值与每个结论的映射）。
- 第 27 组，DXVA-HD 的状态到绘制层处理状态的换算：blt 状态与一路流状态换成 `OutputState` 与 `StreamState`，与 DXVA2 一侧同一组参数得出的处理状态逐字段相同（目标矩形、背景色、颜色空间字、alpha 填充模式与流号、帧格式、两个矩形、平面 alpha、四项滤镜），YCbCr 背景（8 位视频黑在 16 位上的值）与 DXVA2 的 AYUV16 同一颜色逐字段相同，几何、去隔行与 alpha 填充的计划也相同；blt 状态缺省的背景色不透明（`background[3]` 为 1.0，应用未设 `BACKGROUND_COLOR` 时背景不透明）；输入与输出格式的判据（六种输入、六种输出与其余不受理）。
- 第 30 组，DXVA-HD 的隔行输入：两个处理器（逐行、bob）× 三种帧格式（逐行、顶场在前、底场在前）× 两个场号 × 参考帧（无、过去 1 帧、将来 1 帧），去隔行计划与 D3D11 一侧同一组输入（参考帧数按 `PastFrames + FutureFrames`）逐项相同：有参考帧一律拒绝，逐行帧只收场号 0，隔行帧按 bob 取场；只有逐行处理器画隔行帧时 `DeinterlaceBeyondCaps` 为真（写 `NOT-APPLIED`），bob 处理器与 D3D11 的速率转换能力恒为假；能力位只有帧率转换或逆电视电影时同样为真。
- 函数表：DXVA2 视频处理 6 项与 DXVA-HD 7 项都有实现，扩展设备 3 项与叠加 6 项仍是桩；缺省编译档 140 项里 REAL 108 项、NOTIMPL 31 项、RESERVED 1 项。

真实输入：扩展格式的字段位置与各枚举值取 SDK 头，含"未定"一类的取值；ProcAmp 与 alpha 的 16.16 取值按 `DXVADDI_FIXED32` 的定义取 0、±1.0、0.5、半格与越界值；DXVA-HD 的两个颜色空间字按 SDK 的位域布局拼出，背景色的四个分量取 0～1 的边界、8 位视频黑与越界（含负的 Cb、Cr）各一档；格式值取 SDK 头的 `D3DDDIFORMAT` 原值。探针在开发板上运行时，用户态驱动日志里收到的入参原文补进单测作真实输入（见下一节第 3 步）。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d10umd -Arch x64 -Test -Src mesa\src\<源目录> -BuildDir mesa\build\<构建目录>
```

结果：196 项，194 过、1 跳过，1 项 `d3d10 - mesa:d3d10` 失败；失败项要装上本项目的 WDDM 驱动并启动引擎，是电脑环境的已知失败（原文 `PANTHOR_DEV_QUERY failed on the WDDM adapter (engine not running? run gpudiag bringup)`），与本模块无关。

单测不覆盖的部分：合成器的建与拆、分量视图与渲染目标面的建立、颜色管线与 bob 着色器在设备上的结果、pipe 状态的保存与还原、输出表面按层号取面、读解码表面之前的视频栅栏，都要真设备与内核，见下一节。

## 开发板测试

开发板实测：驱动包 30.0.1120.2352 上 `-d3d9vp` `pass=10 fail=0`、`-dxvahd` `pass=13 fail=0`。工具是探针的 `-d3d9vp` 与 `-dxvahd` 两组（[解码探针的测试](../../testing/vdecprobe/testing.md)），前提与探针文档相同（`VideoEnable` = 1、以管理员运行）。驱动包与开关的准备见探针文档。容差 3（逐通道），依据是电脑上 NVIDIA GeForce RTX 4070 SUPER 的实测（NV12 放大 2 倍的两项最大偏差 2，其余九项 1，见[探针的设计](../../testing/vdecprobe/design.md)的"`-d3d9vp` 与 `-dxvahd`"）。

1. DXVA2 视频处理：`vdecprobe -d3d9vp`，三个架构各一次。判：十项都 PASS（两种矩阵的 NV12 与 YUY2 各两项、`d9_vp_alpha`、`d9_vp_decoded`、平面 alpha 的 `d9_vp_alpha_planar` 与 `d9_vp_alpha_product`、视频处理硬件的 `d9_vp_rga_nv12_x8r8g8b8` 与 `d9_vp_rga_letterbox_gpu`），每一例读回的像素在容差 3 之内；其中 `d9_vp_decoded` 把解出第一帧的解码目标直接交给 `VideoProcessBlt`（播放的主路径），INFO 行写 `the input is decode target <n> of the H.264 decoder`；日志有 `video: VideoProcessorBlt draw …` 行，没有 `video: VideoProcessBlt REJECT` 与 `video: VideoProcessorBlt REJECT`。
2. DXVA-HD：`vdecprobe -dxvahd`，三个架构各一次。判：每一例在容差 3 之内；日志有 `video: VideoProcessorBlt draw …` 行，没有 `video: VideoProcessBltHD REJECT`（逐行处理器收到隔行帧时按 bob 画，只写一行 `video: VideoProcessBltHD NOT-APPLIED … processor=progressive`）。`reason=no-pipe`、`reason=surface-usage` 出现在这里说明输出表面既没有带 `VideoProcessRenderTarget` 位也没有带 `RenderTarget` 位，本项不通过。
3. 取回调用次序与入参：从用户态驱动日志摘出 `CreateVideoProcessDevice`、`SetVideoProcessRenderTarget`、`VideoProcessBlt`（DXVA2）与 `CreateVideoProcessor`、`SetVideoProcessBltState`、`SetVideoProcessStreamState`、`VideoProcessBltHD`（DXVA-HD）各行的原文与次序，写进本文；这些入参作为单测的真实输入。
4. 拒绝行：正常绘制时日志里没有 `REJECT` 与 `FAIL` 行；每一类拒绝只在对应条件下写第一次。

x64 与 x86 两种进程的第 1、2、4 步是切片 `VID-D9V-VP:vp-arch`（同目录 `board-checks.psd1`）：两个架构各在控制台会话里运行一次 `vdecprobe -d3d9vp -dxvahd`（D3D9 各组照视频回归在会话 1 运行），探针退出后按它的进程号取用户态驱动日志 `C:\rock5t\tmp\d3d10umd-<pid>.log` 里视频处理的行。判据：末行 `RESULT` 的 `fail=0`、`exit=0`，探针退出码 0；两组没有一项 `FAIL` 或 `SKIP`（前提 `d9_adapter`、`d9_device` 也算），主路径的 `d9_vp_decoded`、`d9_vp_nv12_601`、`d9_vp_rga_nv12_x8r8g8b8`、`d9_hd_nv12_601`、`d9_hd_rt_output`、`d9_hd_rga_nv12_x8r8g8b8` 逐项 `PASS`；日志有 `video: VideoProcessorBlt draw` 行，没有三个入口的 `REJECT` 行，没有 `reason=no-pipe` 与 `reason=surface-usage`；内核日志干净。第 3 步的调用次序与入参只记录（日志里摘到的建设备与设状态的行），不判。前提是视频单元按缺省上电（`VideoEnable`、`VideoRga` 没写或 1）、适配器类键的 `VideoDecodeH264` 为 1、控制台用户已登录；切片不写开关、不重启 GPU 设备。ARM64 的同两组在视频回归切片 `VID-TEST-APPS:regress` 的 `dec-d3d9` 一步里运行。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-D9V-VP[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoProcess.cpp`、`mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoState.h`、`mesa:src/gallium/frontends/d3d10umd/video/D3D9VideoCaps.h` | — |
| `vp-arch` | 切片 | `VID-D9V-VP:vp-arch` | — |

- `code` 取 [README.md](README.md)"代码位置"表里本模块的三个源文件（不含单测）。
- 单元测试一节的 `d3d10umd_d3d9_video_state` 在 mesa 的构建目录里运行，本表暂不列 `L2` 行。
