# 视频队列与解码的测试

本文件写本模块的主机单测、探针命令、开发板步骤与验证记录。探针的说明见 [Vulkan 视频探针](../../testing/vkvdec/README.md)（`VID-TEST-VKV`）。

## 主机单测

十六个目标都只在 Windows x64 host 上编与运行，测试套件名为 `panfrost`。一次运行整套：

```
meson test -C <构建目录> --suite panfrost
```

只运行单个目标时直接运行构建目录 `src/panfrost/vulkan/` 下的可执行文件。每个程序的末行都是 `<名>: all checks passed`。

| 目标 | 可执行文件 | 覆盖 | 末行 |
|---|---|---|---|
| `panvk_video_rules` | `panvk_video_rules_test.exe` | 视频事实的文本、四个开关各态、报告计划叠就绪位与环境变量、十种 profile 受理与拒绝、能力数值与视频格式、解码尺寸界。 | `panvk_video_rules: all checks passed` |
| `panvk_video_format` | `panvk_video_format_test.exe` | 10 位两个平面格式映射到 `R16_UNORM`、`RG16_UNORM`，两平面格式不报 `DISJOINT`，带 `DISJOINT` 的查询被拒。 | `panvk_video_format: all checks passed` |
| `panvk_video_physical` | `panvk_video_physical_test.exe` | 队列族计划（就绪位全 0、只有 H.264、全部格式）、编解码操作位、能力回填、视频格式查询、图像格式查询的视频用途、离线设备的扩展与族属性。 | `panvk_video_physical: all checks passed` |
| `panvk_video_image` | `panvk_video_image_test.exe` | 公共层布局的 16 组尺寸与 1、9、17 层；建图像入口的受理与八类拒绝；离线设备的 8 位与 10 位图像布局、64 KiB 对齐。 | `panvk_video_image: all checks passed` |
| `panvk_video_memory` | `panvk_video_memory_test.exe` | 同一块内存只映射一次、失败两次后第三次成功、映射结果为 0、偏移越过 4 GiB、释放时的解映射次序、两个线程同时要地址、设备对象的建拆。 | `panvk_video_memory: all checks passed` |
| `panvk_video_queue` | `panvk_video_queue_test.exe` | 一次提交的五步次序、工作线程的 CPU 等 `P` 与信号 `X`、空提交不取段号、连续 100 段严格递增、任务失败仍信号 `X`、五步各自失败时的丢失、拆除时按序信号、没有 VDPU981 时的角色表，以及一次 CPU 等待的上限（等满 10 秒超时、队列置丢失、此后的等待回 `-ENODEV`；`point` 为 0 与已到点不进分片）、`P` 不来的上限（任务不执行、`X` 照常信号）与段的应用信号 `A` 不来的上限（作业跑完、`X` 照常信号，等满上限写原因、队列置丢失；`A` 在分片之间到点时回 0、队列不置丢失）。 | `panvk_video_queue: all checks passed` |
| `panvk_video_gpu` | `panvk_video_gpu_test.exe` | 内部命令缓冲的状态机与码流拷贝的范围判定（0、等于块大小、大 1 字节、`VK_WHOLE_SIZE`）。 | `panvk_video_gpu: all checks passed` |
| `panvk_video_session` | `panvk_video_session_test.exe` | 六种 profile 各按 64×64、1920×1088 与尺寸界建拆；块分配失败时逆序放净；两个会话同时在；设备丢失后拆；标准头版本不符；DPB 槽 0、17、18；没有视频队列的设备建会话；内存报 0 个绑定。 | `panvk_video_session: all checks passed` |
| `panvk_video_cmd` | `panvk_video_cmd_test.exe` | 视频族的池分出的命令缓冲带视频 `ops`、GPU 族的不带；录制的各态与 11 种记录的次序与载荷；录制返回之后改应用数组记录不变；3D 命令缓冲经入口层转到下一层；时间戳只写一行。 | `panvk_video_cmd: all checks passed` |
| `panvk_video_decode` | `panvk_video_decode_test.exe` | 三种 8 位格式各解一帧真实帧；输出目标的地址、行距与对齐高度；表面号表写回；未初始化、RESET 两次、RESET 失败、槽号越界与重复、层号按视图换算（两层图像上单层视图、起始层 1：`baseArrayLayer` 1 超出视图而拒绝，`baseArrayLayer` 0 的目标地址是第 1 层的）、`codedOffset` 非 0、行距不等、码流大于块、提交失败、设备丢失。 | `panvk_video_decode: all checks passed` |
| `panvk_video_query` | `panvk_video_query_test.exe` | 结果状态查询池的建、写、读与复位；ERROR 的符号扩展；BEGIN/END 之间 0、1、2 条解码命令；内联查询与越界查询；非结果状态的池子被拒；事件。 | `panvk_video_query: all checks passed` |
| `panvk_video_h264` | `panvk_video_h264_test.exe` | 六段真实 H.264 向量的逐帧换算；片与位域的边界例子；缩放表的四种来源；量化矩阵不越界（`DXVA_Qmatrix_H264` 之后 256 字节尾部哨兵）、8×8 两份的取法（6 份各填 `0x10 + k` 时 DXVA 两份为 `0x10`、`0x11`）；参考 0、1、16 项；长期参考、不存在帧、顶场与底场；没有重建槽；枚举的未定取值。 | `panvk_video_h264: all checks passed` |
| `panvk_video_h265` | `panvk_video_h265_test.exe` | 三段真实 H.265 向量的逐帧换算；像素尺寸按最小编码块；两个位域字；参考集槽号与下标的三种对应；缩放表；非均匀 tile；IRAP 的三种 NAL；枚举的未定取值。 | `panvk_video_h265: all checks passed` |
| `panvk_video_vp9` | `panvk_video_vp9_test.exe` | 三段真实 VP9 向量的逐帧换算；三个偏移的四例；参考槽 -1；分段与 error_resilient；帧内与仅帧内帧；改尺寸的两帧。 | `panvk_video_vp9: all checks passed` |
| `panvk_video_b10` | `panvk_video_b10_test.exe` | 10 位转换着色器的 C 参照与公共层的逐字节对照；紧凑面字节数；推常量布局；行末不满一组、满组与多组。转换着色器本身：取驱动建管线用的同一份 NIR，建出并通过 NIR 校验；把推常量、调用号与读到的内存字代成常量后折叠，逐调用求出它写的字，每个平面的结果与公共层逐字节相同，越出平面的调用不写，读写都落在两个平面之内（两个平面的模拟地址在 4 GiB 以上）；经离线设备走运行时与驱动建计算管线的同一对函数编出 v10 二进制（已启用特性全部关闭与全部支持两组）。 | `panvk_video_b10: all checks passed` |
| `panvk_video_av1` | `panvk_video_av1_test.exe` | 三段真实 AV1 向量的逐帧换算；tile 1、2、128、129；胶片颗粒开关与逐项；关键帧、仅帧内帧、切换帧；`primary_ref_frame` 0、6、7；超分辨率；序列头的两路取法。 | `panvk_video_av1: all checks passed` |

## 探针命令

探针 `vkvdec` 在离屏、无窗口的条件下核对本模块。程序只经 Vulkan 加载器装载 `vulkan-1.dll`，不链接导入库；屏幕上不绘制任何内容。

| 命令 | 作用 |
|---|---|
| `vkvdec.exe -caps` | 列视频扩展、带 `VIDEO_DECODE` 的队列族，以及四种编码的能力与视频格式。 |
| `vkvdec.exe -sync` | 时间线的"先提交等待、后信号"、二值信号量在 3D 与视频队列之间各 100 轮、`vkQueueWaitIdle` 与 `vkDeviceWaitIdle`、空提交、事件、查询状态。 |
| `vkvdec.exe -h264` | 解内置 H.264 向量，逐帧读回并比对 CRC32。 |
| `vkvdec.exe -h265` | 解内置 H.265 向量（Main 与 Main 10）。 |
| `vkvdec.exe -vp9` | 解内置 VP9 向量（profile 0 与 profile 2）。 |
| `vkvdec.exe -av1` | 解内置 AV1 向量（8 位、10 位与胶片颗粒），逐个显示帧比对 MD5。带胶片颗粒的帧读输出图像；`show_existing_frame` 显示的帧读所指帧解码时的输出图像，不读重建图像。 |
| `vkvdec.exe -p010` | 只运行三种编码的 10 位段，按 10 位两平面格式读回。 |
| `vkvdec.exe -bad` | 截断码流、片偏移越界与缺参考的查询状态，并核对设备仍然可用。片偏移越界必须为 ERROR；截断码流的状态取决于视频单元，ERROR 与 COMPLETE 都通过；缺参考的帧由驱动换成灰色参考后仍然解码，必须为 COMPLETE。 |
| `vkvdec.exe -multi` | 两个 H.264 会话在同一条视频队列上交替提交。 |
| `vkvdec.exe -all` | 依次运行以上各组，最后一行 `RESULT pass=<n> fail=<n> skip=<n>`。 |
| `vkvdec.exe -any` | 选枚举到的第一台物理设备，用于在电脑上核对程序自身的枚举。 |

末行为 `RESULT pass=<n> fail=<n> skip=<n>`。退出码 0 表示没有 FAIL，1 表示有 FAIL，2 表示命令行参数不认识。

## 开发板步骤

驱动包只换 Vulkan ICD（三架构）与随 `libpanvk` 变动的 D3D12 用户态驱动，内核与上一个包相同。适配器键的开关取 `VideoEnable` = 1、`VideoAv1` = 1、`VideoDecodeH264` = 1、`VideoDecodeHevc` = 1。全部步骤离屏，没有可见画面。

1. 运行 `vkvdec-arm64.exe -caps`。结果：末行 `RESULT pass=<n> fail=0`；队列族多一个带 `VIDEO_DECODE` 的；四种编码各有一行能力，`maxDpbSlots` 与 `maxActiveReferencePictures` 与 [reference.md](reference.md) 的能力表相同。
2. 运行 `vkvdec-arm64.exe -all`。结果：有末行 `RESULT pass=<n> fail=0 skip=<n>`，退出码 0，输出里没有 `Assertion failed`；各编码每段的逐帧摘要与内置参照相同；错误码流一组里片偏移越界的查询为 ERROR，缺参考的查询为 COMPLETE，截断码流为 ERROR 或 COMPLETE，设备不丢失。只有末行而 `fail` 不为 0 时判不通过。
3. 运行 `vkvdec-arm64.exe -sync`。结果：时间线的"先提交等待、后信号"、二值信号量在 3D 与视频队列之间各 100 轮都通过；`TEST sync-query-good PASS a valid frame reports COMPLETE` 与 `TEST sync-query-bad PASS a slice offset beyond the buffer range reports ERROR` 两行都在；末行 `fail=0`，退出码 0。
4. 前后各取一次 `gpudiag state`。结果：节点 1 的 `Submit`、`Done` 增量等于 H.264、H.265、VP9 各段帧数之和，节点 2 等于 AV1 帧数之和，`Fail` 增量为 0；内核日志没有页错误与超时复位。
5. 在开发板上运行 x64 的 `vkvdec.exe -all`，装载 `vulkan_panfrost_x64.dll`，判据与第 2 步相同。
6. 需要第二套判据时，用本机已有的 `ffmpeg.exe` 与同一码流比较。硬件解码的命令为 `ffmpeg -hwaccel vulkan -hwaccel_output_format vulkan -i <码流> -vf hwdownload,format=nv12 -f framemd5 -`，10 位把 `format=nv12` 换成 `format=p010le`；与软件解码（`-vf format=` 取同一格式）逐帧相同。四种编码各取两段。
7. 设 `RK_VK_VIDEO=0` 后运行 `vkvdec.exe -caps`。结果：报没有视频队列族，`RESULT` 为跳过；`vkmini`、`vkgfx`、`vkcompute` 各运行一次，结果正常，用于核对加载与队列枚举没有变坏。
8. D3D12 用户态驱动只因共用 `libpanvk` 重新链接，不重测。一致性测试的子集不在本步骤内。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 未上板 | 电脑上的主机单测：量化矩阵改为 8×8 只抄两份后，`panvk_video_h264_test.exe` 末行 `panvk_video_h264: all checks passed`（含尾部哨兵与 8×8 两份取法两例）；`panvk_video_decode_test.exe`、`panvk_video_cmd_test.exe` 末行均为 `all checks passed`。改前尾部哨兵一例失败：`guard byte 0 is 0x10, want 0xa5`。 |
| 2026-12-02 | 30.0.1202.2241 | 切片 `VID-TEST-VKV:probe-fixes`：`vkvdec -all` `RESULT pass=62 fail=0 skip=0`（H.264、HEVC、VP9、AV1 各项与双会话逐帧一致），`-p010` `RESULT pass=4 fail=0 skip=0`，`-bad` `RESULT pass=5 fail=0 skip=0`（缺参考一项按规范报错不挂起）。 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-VKV-DEC[:<切片名>]` 与 `VID-TEST-VKV:probe-fixes`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_video*`、`!mesa:src/panfrost/vulkan/panvk_video_enc*`、`!mesa:src/panfrost/vulkan/tests/` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panfrost` | `^meson test 退出码 0（` |
| `probe` | 切片 | `VID-TEST-VKV:probe-fixes` | — |
| `caps` | 切片 | `VID-VKV-DEC:caps` | — |
| `sync` | 切片 | `VID-VKV-DEC:sync` | — |
| `all-x64` | 切片 | `VID-VKV-DEC:all-x64` | — |
| `novideo` | 切片 | `VID-VKV-DEC:novideo` | — |
| `ffmpeg` | 切片 | `VID-VKV-DEC:ffmpeg` | — |
| `cts-video` | 切片 | `VID-VKV-DEC:cts-video` | — |

- `code` 取 [README.md](README.md)"代码位置"表的 `src/panfrost/vulkan/panvk_video*` 各文件（视频公共头、视频事实、能力规则、物理设备入口、图像、设备级对象、队列、内部 GPU 队列、命令缓冲、入口层、会话、解码与四种格式的换算、10 位转换）。同一目录的 `panvk_video_enc*` 是视频编码的文件，`tests/` 下是主机单测（文件名同样以 `panvk_video` 开头，末段通配会选中它们），两者都排除。解码器公共层 `src/rockchip/vcore/` 与寄存器库归别的模块，不写进来。
- `unit` 运行 `panfrost` 套件：本模块"主机单测"一节的十六个目标都在这个套件里，套件里还有 PanVK 与视频编码的其余单测，那些失败时这一项同样不通过。要 mesa 的 x64 构建，未在本机实跑；末行取 `mesa/build.ps1` 的 `meson test 退出码 <rc>（明细：…）`。
- `probe`："开发板步骤"的 ARM64 `-all`、`-p010`、`-bad` 三步由 [Vulkan 视频探针](../../testing/vkvdec/README.md)的切片 `VID-TEST-VKV:probe-fixes` 运行，读数记在那个模块的表里。
- 其余各步在同目录的判据文件 `board-checks.psd1` 里，五个切片都离屏、不写开关、不重启 GPU 设备、不需要有人在场；前提由模块顶层的 `Preflight` 读四个视频开关判（`VideoEnable`、`VideoAv1` 为没写或 1，适配器类键的 `VideoDecodeH264`、`VideoDecodeHevc` 为 1），不满足时判 `INVALID`。
- `caps`（第 1 步）：ARM64 的 `vkvdec -caps`。探针的 `-caps` 一组只列数值、不自己比，切片按 [reference.md](reference.md) 的能力表逐项核：四种编码的 `maxDpbSlots` 与 `maxActiveReferencePictures`，H.265、VP9、AV1 的级别（StdVideo 的枚举值 11、12、13，即 6.1、6.1、5.1），H.264 三个 profile 的最小编码尺寸 64、两个码流对齐 1 与访问粒度 16，H.264 的视频格式为 NV12；末行 `skip=0`。
- `sync`（第 3 步）：ARM64 的 `vkvdec -sync`，时间线与二值信号量各 100 轮、队列与设备等待、空提交、事件与两项查询状态逐项点名 `PASS`，末行 `skip=0`。
- `all-x64`（第 5 步）：x64 的 `vkvdec -all` 在开发板上经仿真运行（装载 `vulkan_panfrost_x64.dll`），判据同 `probe` 的 `-all`，另核选中的是本驱动、视频族报出、末行 `skip=0`。
- `novideo`（第 7 步）：只对这几个进程设 `RK_VK_VIDEO=0`。`vkvdec -caps` 仍选中本驱动而扩展与视频族两项都是 `SKIP`、末行 `pass=0 fail=0`；`vkmini -v`、`vkgfx`、`vkcompute` 各一次，末行正常、没有 `FAIL` 行。
- `ffmpeg`（第 6 步）：开发板上的 FFmpeg（`C:\rock5t\tools\ffmpeg.exe` 或 PATH 上的 `ffmpeg.exe`）对一致性短判据套件包 `vconf-smoke.zip` 里四种编码各两段码流，Vulkan 硬件解码与软件解码各解一遍，按同一像素格式（10 位为 `p010le`，其余 `nv12`）逐帧比 `framemd5`；两边帧数相同、逐帧相同才算一致。开发板上没有带 `vulkan` 硬件加速的 FFmpeg 时判 `INVALID`（前提）；某种编码的 FFmpeg 解码器不支持 Vulkan 时这种编码记 `SKIP`。
