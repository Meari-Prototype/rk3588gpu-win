# 解码器与输出视图的测试

上级：[解码器与输出视图](README.md)。

本文件写解码器一侧的电脑单测、解码表面共享打开的开发板测试与验证记录。设计见 [design.md](design.md)。

## 单元测试

上表的单测登记在 mesa 源码树的 `src/rockchip/vcore/meson.build`（套件 `rkvcore`；`d3d10umd_video_resource_slot` 仍登记在 `src/panfrost/lib/kmod/meson.build`），只在 x64 主机上运行，不需要安装本驱动。在 `rk3588gpu-win` 目录下运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <x64 构建目录>
```

结果在构建目录的 `meson-logs\testlog.txt`，末尾的汇总行 `Fail: 0`。

| 组名 | 被测的头 | 覆盖 |
|---|---|---|
| `d3d10umd_video_decoder_state` | `VideoDecoderState.h` | 表面号表、库的 128 项表面表、作业槽环、一帧缓冲集合的核对，明细见 [design.md](design.md) 的"单测"一节；码流块里片数据的改排，见下 |
| `d3d10umd_video_vp9_state` | `VideoVp9State.h` | VP9 的缓冲集合与取帧、表面号表、各块大小、等关键帧、结束帧组出的库输入（三段向量逐字节核对）与 profile 2 的位深和紧凑区布局，明细见 [design.md](design.md) 的"单测"一节 |
| `d3d10umd_video_hevc_state` | `VideoHevcState.h` | HEVC 的缓冲集合、片的复制计划、表面号表到库表面表、各块大小、等 IRAP 帧、结束帧组出的库输入（三段 22 帧向量重放，写表与私有表三段逐字节核对），明细见 [design.md](design.md) 的"单测"一节 |
| `d3d10umd_video_resource_slot` | `VideoResourceSlot.h` | 视频格式资源的槽清零与平面别名的引用成对，见下 |
| `d3d10umd_video_vp9_state` | `VideoVp9State.h` | VP9 的缓冲集合、取帧、表面号表、块大小与等关键帧，明细见 [design.md](design.md) 的"单测"一节 |
| `d3d10umd_video_av1_state` | `VideoAv1State.h` | AV1 的缓冲集合、位深与纹理号、等关键帧、CDF 的源纹理号、在途作业与输出布局，真实输入是八段 libaom 码流，明细见 [design.md](design.md) 的"单测"一节 |

`d3d10umd_video_resource_slot`（`VideoResourceSlot_test.cpp`）用带计数的假对象代替 pipe 资源，引用函数的语义与 `pipe_resource_reference` 相同，并统计计数减到 -1 的次数。销毁按 `DestroyResource` 的次序模拟：`so_target` 非空就减引用，`views` 非空、`tiled` 或 `tile_pool` 为真各算走错一次分支。用例：

- 槽的清零：运行时交来的槽内容未定，开发板日志没有记录槽的原始内容。单测按四种取值各输入一遍：全 `0x00`、全 `0xCD`、全 `0xFF`、上一个对象销毁后留在同一块内存里的内容（`so_target` 指向计数为 0 的已销毁对象，`views` 指向别处，`tiled`、`tile_pool` 为真）。挂接之后核对销毁路径读的每个字段为空值、亮度别名计数 2、色度别名计数 1；销毁之后两个别名计数 0、各销毁一次，没有走错分支，没有计数减到 -1。
- 两台设备的次序：建资源、第二台设备打开共享表面、建解码输出视图、解码、拷贝、销毁打开的资源、销毁视图、销毁建方的资源。每一步核对两组别名的计数；打开方销毁前后建方的计数保持 2 与 1。
- 单平面格式：只有亮度别名，同一块槽内存连续建、毁 64 轮，隔轮写回上一个对象的遗留内容。
- 没有视频私有区的槽：`SlotDetach` 什么都不做。

程序末行 `VideoResourceSlot_test: 1666 checks, 0 failures`。把 `SlotAttach` 里的清零去掉后，同一程序在"上一个对象的遗留内容"一轮写出 `so_target`、`views` 等多行 `FAIL`，随后以 `0xC0000005` 退出。

`d3d10umd_video_decoder_state` 里片数据改排的用例（`test_slice_pack`，规则见 [帧提交与同步的设计](../submit/design.md) 的"片数据的改排"一节）：

- 两条调用路径各一组，片长取向量数据里 High 段三帧（每帧四片）与 Main 段第一帧（一片）的片表。直接调用的一组各片首尾相接；系统 H.264 解码器的一组每片从 128 字节的倍数处开始、片后补零，`SliceBytesInBuffer` 计与不计补的零各输入一遍。系统解码器一组的码流长度与开发板实测相同：High 段第一帧 2048 字节，Main 段第一帧 384 字节。改排之后两组的码流逐字节相同，长度是 1806 与 298 字节，片表与向量数据相同；新长度之后直到原长度与 16 字节对齐处都是零，其后的字节不动。
- 四字节起始码、第一片之前的 SEI、两片之间一个不在片表里的片：写出的是三字节起始码，片表之外的字节不进新排法。
- 码流占满容量时对齐尾部的清零不越界。
- 不能改排的片表：没有片、码流长度为 0、长度超过容量、位置在码流之外、片表次序与缓冲相反、两片重叠、位置处不是起始码（指在 NAL 头上、起始码之前只有一个零、整片是零、字节数只够起始码）。每种情形核对状态、是哪一片与它的位置，缓冲与片表不变。

片的内容是合成的（起始码、NAL 头、其后全是非零字节）：向量数据只有片表与长度，没有码流字节；改排只看起始码、片尾的零与片表。

### 按单元建视频上下文的参数

建视频上下文的参数核对与私有数据填写在 kmod 的纯判定里（`pan_wddm_kmod_video.h` 的 `pan_wddm_kmod_video_ctx_args_ok`、`pan_wddm_kmod_video_fill_ctx_priv_unit`），单测是 `pan_wddm_kmod_video_test`（`pan_wddm_kmod_video_test.c` 第 4、5 节），程序末行 `RESULT PASS`：

| 用例 | 期望 |
|---|---|
| 节点序 1、2、3、5 与单元号 1～5 的每种组合，私有数据 16 字节 | 都通过（不要求节点序与单元号对应） |
| 节点序 63、单元号 1 | 通过（节点序上限） |
| 节点序 0、64、`0xFFFFFFFF`；单元号 0、6（VEPU121）；私有数据 15、17 字节 | 都不通过 |
| 单元号 1、2 的私有数据 | `Magic` 为 `'VKGR'`、`Version` 为 1、`Unit` 为 1 与 2、`Flags` 与 `Reserved` 为 0 |
| 节点序 2、单元号 3（AV1 关、编码开时节点 2 是编码核） | 参数核对通过；私有数据 `Unit` 为 3，魔数与版本照旧 |

D3D11 一侧按节点映射取节点序、按单元存上下文、主上下文与作业上下文的分工（`VideoDecoder.cpp` 与公共层 `src/rockchip/vcore/vcore_decode.cpp`）要调 kmod 的内核接口，电脑上没有本驱动的适配器，只能在开发板上核对，见下一节"AV1"一段的判据与内核日志里建上下文的拒绝行。

## 开发板测试

工具是解码探针的 `-d3d11dec` 组（步骤与各项的含义见 [解码探针的测试](../../testing/vdecprobe/testing.md)）。一致性码流经本解码器的运行方式（`vdecprobe -via d3d11`、运行脚本的 `-Mode d3d11`）与判据在 [一致性码流测试的测试](../../testing/conformance/testing.md) 的「开发板短判据（D3D11 后端）」一节。与共享打开有关的一项是 `dec_shared_open`：

1. 在解码的设备上把向量第一帧解进一块 `D3D11_RESOURCE_MISC_SHARED` 的单层 NV12 表面，读回并算 CRC32。
2. 同一适配器上建第二台设备，`OpenSharedResource` 打开这块表面，拷到第二台设备自己的暂存纹理，读回并算 CRC32。
3. 依次释放暂存纹理、打开的纹理、第二台设备的上下文与设备，再释放解码一侧的对象。

判据，三个架构（ARM64、x64、x86）相同：

- `INFO  dec_shared_open: crc … on the decoding device, … on the second device, expected …` 三个值相同，`TEST dec_shared_open PASS`。
- 它后面的 `dec_counters`、`dec_reject` 运行并通过，进程以 `RESULT` 行正常退出。第 3 步出错时进程在 `dec_shared_open` 的 `INFO` 行之后中止，后两项不运行。
- 第二台设备的用户态驱动日志里有 `video: OpenResource #<n>: opened fmt=103 …`，释放之后有 `video: DestroyResource #<n>: … opened=1 luma-refs=2 chroma-refs=1`；建方的表面销毁时同一行为 `opened=0 luma-refs=2 chroma-refs=1`。日志里没有 `ResourceDetachViews` 的行，没有中止钩子的栈。
- 内核日志 E 级 0 行，视频作业失败计数不变。

失败查法：

- 进程在 `dec_separate` 通过之后、`dec_shared_open` 的 `INFO` 行之前中止，输出 `Assertion failed: dst_resource->height0 == src_resource->height0, file …/d3d10umd/Resource.cpp`：整份拷贝（`CopyResource`）两边 pipe 资源的高度不同。视频格式资源的 `Resource::resource` 是亮度别名，它的 `height0` 应等于应用给的 `Height`。查法：看日志里拷贝之前的 `CopyEntry #<n>: ResourceCopy dst=… <宽>x<高>x<深> … | src=… <宽>x<高>x<深>` 一行，两边的高不同的一边是按对齐高度建的别名；再核对 `VideoResource.cpp` 里建资源与打开共享资源两处导入别名时传的是 `Height` 而不是布局的对齐高度（规则见 [视频格式资源布局的设计](../formats/design.md) 的"逻辑高度与对齐高度"）。`dec_shared_open` 第 1 步的读回与 `dec_array`、`dec_separate` 用区域拷贝（`CopySubresourceRegion`），不经过这条断言；经过它的只有第 2 步的整份拷贝。
- 判别高度取错还是布局取错：`video: OpenResource #<n>: opened fmt=103 320x240 array=1 pitch=512 size=196608` 里的尺寸是逻辑尺寸，`size` 是按对齐高度算的分配大小（512 × 256 × 1.5）；这一行正常而断言中止时是别名的高度取错。

AV1 用 `-d3d11dec` 组的 `dec_av1_array`、`dec_av1_separate`、`dec_av1_10bit`、`dec_av1_counters` 四项（要内核开关 `VideoAv1` 为 1、节点 2 起来）。判据：

- 四项 `PASS`；每个显示帧一行 `INFO  <段名>-<序号>: array|separate|show_existing_frame texture index <n> md5 <got> expected <want>`，两个值相同（`dec_av1_10bit` 的两段 10 位共 12 个显示帧，P010 输出）；不归该项的段各一行 `is not decoded here`。
- 用户态驱动日志有 `video: AV1 video context created (node 2, hcontext=…)`、`video: CreateVideoDecoder AV1 <宽>x<高> bitDepth=<8|10> tileCols=… decoderBlock=… jobBlock=… referenceSurface=… stream=…` 与每个解码器第一帧的 `video: EndFrame av1 decoder slot=… frame=… fence=<节点 2 的值> node1=<节点 1 的值> entries=218 … bitDepth=<8|10> outputFormat=<103|104> …`；没有 `node 2 -> node 1 fence chain failed`、`waits for a keyframe`、`P010 convert` 的行（AV1 的 P010 不经转换）。
- `dec_av1_counters` 的 `Av1Done` 增量等于提交的帧数，`Av1Fail`、`Av1Timeout` 不变；内核日志 E 级 0 行。
- 建上下文按节点映射取节点序、私有数据填格式所在的单元号：内核日志没有 `ddi: create context on device …: node <n> refused: unit <u> != <期望> (…)` 一行；用户态驱动日志没有 `video: CreateVideoDecoder REJECT object=video decoder field=<单元名> value=0` 与 `video: CreateVideoDecoder build video context failed (object=video context field=NodeOrdinal value=<n> unit=<u> …)` 两种行。`VideoAv1` 为 0、`VideoEnc` 为 1 时节点 2 是编码核，节点映射里没有 VDPU981，能力不报 AV1，H.264、HEVC、VP9 仍在 VDPU381 的节点上解码。

经系统 H.264 解码器解码用解码探针的 `-d3d11mf` 组，ARM64 与 x64 各运行一次。判据：

- `mf_main`、`mf_high`、`mf_counters` 三项 `PASS`；`mf_high` 三帧的 `got` 与 `want` 相同（`0x9bf94c9f`、`0xb8676d65`、`0x231f161e`）。
- 用户态驱动日志里 `mf_high` 的解码器（第二个解码器）第一帧是 `video: EndFrame decoder … slices=4 stream=2048 packed=1806`，随后四行 `video: EndFrame slice[<i>] at <位置>+<字节数> -> …`：箭头之后依次是 `0+444`、`444+425`、`869+484`、`1353+453`。`mf_main` 的解码器是 `slices=1 stream=384 packed=298`。
- 日志里没有 `video: EndFrame slice data left as submitted` 一行。
- 仍不通过时取上面的 `EndFrame decoder` 行与四行片表行：箭头之前的位置不是 0、512、1024、1536 时，系统解码器的排法与推断不同；`packed` 不是 1806 时改排没有得到与直接调用相同的码流。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-11 | 30.0.1111.1352 | `dec_shared_open` 两边 CRC32 相同（`0x6ED24332`）；随后 ARM64 进程在 `pipe_reference` 的断言 `count != -1` 处中止（退出码 `-1073740791`），x64 访问违例（`-1073741819`），x86 通过（`RESULT pass=23 fail=0`）。从代码查出的原因是打开共享表面时槽没有清零 [推断]，见 [design.md](design.md) 的"资源的槽先清零"；改后的驱动尚未上板 |
| 2026-11-11 | 30.0.1111.1352 | `-d3d11mf` 组 ARM64 与 x64：`mf_main`、`mf_counters` 通过；`mf_high` 三帧 CRC32 为 `0xf3f96307`、`0x4accfb48`、`0xe87056b1`，期望 `0x9bf94c9f`、`0xb8676d65`、`0x231f161e`，两个架构的错值相同，视频作业失败与超时计数不变。同一段经 `-d3d11dec` 组直接调用三个架构都通过。用户态驱动日志里两条路径第一帧的码流长度是 2048 与 1806 字节（都是四片）。原因是系统解码器在片与片之间补零、驱动原样交给解码单元 [推断]；驱动改为按片表改排，改后的驱动尚未上板 |
| 2026-11-12 | 30.0.1112.120 | 不通过：ARM64 `-d3d11dec`、x64 与 x86 `-d3d11caps -expect-h264 on -d3d11dec` 三个进程相同，`dec_array` 六项、`dec_array_last`、`dec_separate` 通过，随后在 `Resource.cpp` 的断言 `dst_resource->height0 == src_resource->height0` 处中止（退出码 `-1073740791`），没有 `dec_shared_open` 的 `INFO` 行，其后各项没有运行；内核日志 E 0，视频作业失败与超时计数不变。中止前的日志是 `video: OpenResource #1: opened fmt=103 320x240 array=1 pitch=512 size=196608`。原因是平面别名的高度取了对齐高度（解码纹理改为 64 行对齐后 240 行的表面是 256），第二台设备上打开的表面与 240 行的暂存纹理做整份拷贝时两边高度不同，见上面的失败查法；驱动改为别名取逻辑高度，改后的驱动尚未上板 |
| 2026-11-17 | 30.0.1117.1916 | 按单元取节点上下文，适配器键两个开关写 1。`VideoAv1` = 1、`VideoEnc` = 1：`-d3d11caps`、`-d3d11dec`、`-d3d11mf` 为 15、25、6 项通过，各项结论与上一个驱动包相同，AV1 结束帧行 `node1=` 非 0。`VideoAv1` = 0（编码节点前移到 2）：`-d3d11caps`、`-d3d11dec` 带 `-expect-av1 off` 为 15、21 项通过。`VideoEnc` = 0：带 `-expect-av1 on` 为 15、25 项通过，AV1 四项通过。`VideoEnable` = 0：`-d3d11caps -expect-video off` 10 项通过。四种设置下内核日志没有节点的单元不符的拒绝行，也没有 E 行 |
