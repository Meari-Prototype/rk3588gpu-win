# 旧格式与 JPEG 解码的测试

本文件写旧格式与 JPEG 的单测程序与覆盖、真实输入、电脑上的检查、探针与开发板判据，以及验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`（公共层在 `src/rockchip/vcore/`），套件为 `d3d12`，仅在 x64 档编与运行，用假运行时与假后端。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_dec_rules_test` | 十八个格式号的四份结构大小（旧格式与 JPEG 的结构、霍夫曼表为 0 的格式）；MPEG-2、MPEG-4、VP8 与 MJPEG 的帧参数核对与份数；JPEG 交片控制的 `slice-size`、霍夫曼表两项与大小不符的 `huff-count`、`huff-size`、非 JPEG 交种类 3 的 `arg-type`；`roles_of` 十八项与表外值；`status_of` 的 `native-copy`、`chroma-fill`；四类格式的宏块数（MPEG-2 的 8,160、VP8 175×143 的 99、JPEG 227×149 的 150 与 4096×4096 的 65,536） |
| `d3d12_video_dec_test` | MPEG-2 与 MPEG-4 的图像参数按 D3D12 运行时放行的取值给出（去块输出号 `0xFFFF`、后处理各项为 0，见 [design.md](design.md)"运行时对图像参数中后处理项的核对"）。旧格式一组：MPEG-2 的堆按格式绑到 `SHADOW_LEG`，两帧各提交一次；参考不按应用纹理改记；跨堆参考按 `ref-heap` 拒绝；VDPU121 的计数判出复位窗口时原位补提；后端没有计数项时仍然解；解过三个表面号之后拆堆；`keep_va` 为 1 时驱动自有的堆一块都不拆。JPEG 一组：MJPEG 4:2:0 一帧提交到 `SHADOW_JPG`。拷贝一组：1920×1080、175×143、720×576、352×288、48×48 的两趟字数、行数、组数与推常量；源装不下末行时 `source-size`、状态 `CONTINUE` 且表面号表仍然写回；MPEG-4 的 N-VOP 一次 `cmd_copy_buffer` 后接 `native_copy`、没有视频提交；拷贝的提交注入设备丢失时 `lost` 并置设备的已移除标记。输出一组：4:2:2 写 YUY2 的唯一平面（色度地址 0、行距 3,840）；4:0:0 灰度图的填充字数为 6,144 与 2,097,152，开发板实测的单分量 JPEG（图像 227×149、堆 228×150、输出纹理 228×160）为 6,144；填充的提交失败时阶段 `chroma-fill`、状态 `CONTINUE_SKIP_DISPLAY` 且不提交视频作业。后处理一组（`case_legacy_post`）：MPEG-4 176×144 不开转换（三个分量）、开转换带 4 层参考纹理的层 3、开转换参考为空、不开转换且输出为 4 层数组的层 2 四组，拷贝两趟的目的分别是输出纹理、参考纹理的层 3、堆内原生面与输出纹理的层 2，直方图累计的源与转换两份参数块的输入是同一地址，派发序列里拷贝两趟在前；MJPEG 4:2:0 灰度图 227×149 开转换且参考为空，单元直写目标的亮度地址等于堆内原生面的 32 位地址，色度填充（6,144 字）、直方图与转换都取这一块；输出纹理 176×64（对齐高度 64）而帧高 144 时拷贝按 `dest-height` 拒绝、原因行写 `dst_pitch=256 dst_rows=64`、状态 `CONTINUE`、直方图不做 |
| `d3d12_format_support_test` | 配置 A 的节点映射下，全部报出的解码 profile × 各自的输出格式逐一核对 `DECODER_OUTPUT` 与运行时要求的其余视频位；三类判定的 `decode_yuy2_reported` 为 1、0、0 三组下 YUY2 的该位；现装开关的节点映射下 NV12、P010、YUY2 的回答与改动之前逐位相同 |
| `d3d12_video_caps_test` | profile 计划与格式能力回答用同一份三类判定：配置 A 下报出的 profile 数与每个格式的 `DECODE_FORMATS`；`decode_yuy2_reported` 在配置 A 为 1、在其他两组为 0 |
| `d3d12_video_queue_rules_test` | 解码计划的十组节点映射：`1,2,3,4,5` 的六项全表；`1,2,3,0,0`；`1,0,0,0,0`；`0,0,0,1,2`；`0,0,0,0,1`；`1,0,0,3,0`；`0,2,0,0,0` 与 `0,0,0,0,0` 的拒绝；全节点但解码能力为 0 的拒绝；配置 A 的实测映射 `1,2,0,3,4`。另有一组编码队列的计划 |
| `d3d12_queue_test`、`d3d12_video_deferred_test` | 建组按计划建六个视频上下文与两条 PanVK 队列；两个新角色的作业栅栏；工作线程收 `SHADOW_LEG` 与 `SHADOW_JPG`，其余角色与表外值拒绝并写一行原因 |
| `d3d12_internal_shader_test` | `video_copy_rows` 的推常量偏移 0、8、16、20、24、28 与总长 32 字节 |
| `d3d12_tcopy_rules_test`（纹理拷贝的套件 `d3d12-draw`） | JPEG 4:2:2 输出 YUY2 的读回足迹（开发板实测 `layout=1 format=107 physical=1280x736x1 pitch=2560 slice=1884160`）：原样解足迹按行距不足拒；换成别名纹素后为 640×736、`bufferRowLength` 640、末字节 1884160；奇数像素坐标拒绝 |

## 真实输入

- 旧格式与 JPEG 的 DXVA 结构与码流取 `src/rockchip/vcore/VideoLegacyState_test.cpp`、`VideoJpegState_test.cpp` 与 `vcore_decode_legacy_test.cpp`、`vcore_decode_jpeg_test.cpp` 的用例里的那几帧；它们取自开发板上运行通过的码流。
- 单分量 JPEG 的尺寸取开发板实测：`d3d12probe -vdecjpeg` 的 `jpeg-gray` 一图，驱动日志 `chroma fill words=6144`、`gray=1`、`result=0 status=0`。
- D3D12 一侧的入参按运行时与探针的写法组织：参考数组即纹理数组，表面号即层号，输出纹理的布局取视频资源的布局函数。
- 尚未上板的 DDI 枚举各输入一遍：帧参数种类 0～3 与表外的 4、`0xFFFFFFFF`。
- 节点映射取开发板实测：配置 A 是 VDPU381 = 1、VDPU981 = 2、VEPU580 = 0、VDPU121 = 3、RKJPEGD = 4；未取到的配置 B 在单测里写待取标记。

## 命令

在仓库根目录构建并运行（`mesa\src\mesa-26.0.8` 是源树，`<构建目录>` 是 x64 构建目录）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target "d3d12_video_dec_rules_test d3d12_video_dec_test d3d12_format_support_test d3d12_video_caps_test d3d12_video_queue_rules_test d3d12_queue_test d3d12_video_deferred_test d3d12_internal_shader_test"
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_dec_rules_test.exe
```

其余七个程序逐一运行，路径与上面相同。末行都是 `: PASS (0 checks failed)`；`d3d12_queue_test` 的末行按该程序的写法。

ARM64 仅核驱动产物能否链接：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src mesa\src\mesa-26.0.8 -BuildDir <ARM64 构建目录> -DriverDir driver -Target rk3588gpu_umd12
```

结果为 0 警告。

## 探针

`d3d12probe.exe -vdeclegacy -vdecjpeg` 经 D3D12 视频接口解 `vdecprobe` 的同一批旧格式与 JPEG 码流。用法、输出行与判读见 [D3D12 视频探针](../../testing/d3d12probe-video/README.md)与[探针的参考](../../testing/d3d12probe-video/reference.md)第 13、14 节。两组离屏运行，不建可见窗口，不绘制画面。

## 开发板判据

驱动包带本模块，驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。探针在包根，ARM64 名为 `d3d12probe.exe`；D3D12 驱动要 `RK_D3D12=1` 才接，下文命令都在 `$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'` 之后运行。

### 配置 A

开关：`VideoEnable`、`VideoAv1`、`VideoLegacy`、`VideoJpeg` 写在 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters`，都为 1；`VideoDecodeH264`、`VideoDecodeHevc` 写在适配器软件键 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0001`，都为 1；`HwSch` 为 0。改完重启一次。

1. 运行 `.\d3d12probe.exe -vcaps`，查看两个适配器的 `qi_video_device`。
2. 查看驱动日志的 `pfnGetCaps(video): Type=10`、`Type=1` 与 `pfnCheckFormatSupport: format <n>` 各行。要看的行：每个报出 profile 的输出格式都有一行格式查询；`format 107` 的回答包含 0x20；格式查询之后没有设备拆除的行。
3. 取一次 `gpudiag state`，运行 `.\d3d12probe.exe -vdeclegacy -vdecjpeg`，再取一次。要看的行：`gpudiag state` 的 `vdec0 node 1 max 1, av1 node 2 max 0, enc no node, vdpu121 node 3 max 0, rkjpegd node 4 max 0`；驱动日志的 `video: caps summary node-map VDPU381=1 VDPU981=2 VEPU580=0 VDPU121=3 RKJPEGD=4`；两组各段（各图）的 `TEST` 行与末行 `RESULT`；`vleg_counters`、`vjpg_counters` 的增量。
4. 查看 `vjpg_ticket267-yuy2` 一项与驱动日志：`TEST vjpg_ticket267-yuy2 PASS`（亮度与色度都不低于 40 dB）；驱动日志有一行 `packed 4:2:2 copy converted from pixels to image texels: footprint format=107 layout=1 width divided`，没有 `pitch: layout=1 format=107 ... the copy is skipped`。
5. 查看驱动日志：每个格式一行 `video: DecodeFrame exec codec=<名>`；有 `video: DecodeFrame native copy luma=<字>x<行> chroma=<字>x<行> words`、`video: DecodeFrame block copy bytes=<字节数>`（有 N-VOP 时）与 `video: DecodeFrame chroma fill words=<字数>`（有灰度图时）；上下文的建成行有 `role SHADOW_LEG` 与 `role SHADOW_JPG`，各行写出节点序与单元号。
6. 运行 `.\d3d12probe.exe -vdec`，查看八项与末行 `RESULT`。
7. 运行 `.\vdecprobe.exe -d3d11legacy`，把 MPEG 各帧的 `crc` 与第 3 步的 D3D12 各帧逐帧对比。两条路径读同一份原生缓冲布局，`crc` 应相同。

### 配置 B

开关：`VideoEnable` = 0、`VideoLegacy` = 1、`VideoJpeg` = 1；`VideoAv1`、两个专利开关与 `HwSch` 不改。改完用 `tools/board/reboot-wait.sh reboot` 与 `wait 600` 各一次重启。

1. 运行 `.\d3d12probe.exe -vcaps`，查看 `qi_video_device`。
2. 运行 `.\d3d12probe.exe -vdeclegacy -vdecjpeg -vdec`。要看的行：`-vdeclegacy` 与 `-vdecjpeg` 各段（各图）的 `TEST` 行；`-vdec` 各项按"没有报出该 profile"记 `SKIP`。
3. 查看驱动日志的上下文建成行：`MAIN` 落在 VDPU121 的节点上，没有 `no decode unit has a node` 的拒绝行。
4. 测完把开关改回配置 A 并重启一次。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-28 | —（电脑） | `d3d12_tcopy_rules_test` 按开发板实测的 YUY2 读回足迹通过（`d3d12_tcopy_rules_test: ok`），`d3d12_cmd_tcopy_test: ok`；ARM64 的 `vulkan_panfrost`、`rk3588gpu_umd12` 链接 0 警告。开发板判据待下一个驱动包 |
| 2026-12-22 | `30.26.1222.1751`（发布档、开发证书签名的本地包，源码提交 `1222e3f6b`，mesa `09e3c342c`） | 开发板，Windows 26300.10251，缺省开关：`-vdeclegacy` 在 ARM64、x64、x86 上都没有失败项，MPEG-2、MPEG-4 Part 2 与 VP8 十八段通过，MPEG-1 的两段码流经 `MPEG1_AND_MPEG2` 通过，`vleg_mpeg1-zelda` 记 `SKIP reason=profile_not_reported`；`-vdecjpeg`（仅运行 ARM64）没有失败项。命令与合计见[接口与能力回答的验证记录](../ddi/testing.md#验证记录) |
