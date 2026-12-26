# 解码设备与帧的测试

单测在电脑上运行；建解码设备、提交一帧（四种格式）、P010 的转换、两处等待与出错上报要在开发板上核对。判据的道理见 [design.md](design.md)，日志行与原因短词见 [reference.md](reference.md)。

## 单元测试

测名 `d3d10umd_d3d9_video_state`，源码 `src/gallium/frontends/d3d10umd/video/D3D9VideoState_test.cpp` 的第 15～22 组；函数表的处置在 `d3d10umd_d3d9_functable`（`D3D9FuncTable_test.cpp`）。覆盖：

- 第 15 组，解码设备与一帧的入口：`DXVADDI_CONFIGPICTUREDECODE` 逐项比较（十二个 `UINT`、两个 `USHORT`、三个加密 GUID 各改一处，报出的字段名逐字核对）；建解码设备的五类拒绝与核对次序（GUID、六个尺寸与该格式上限一档、四种格式与两种 profile 的收法、保护级别、配置）；一帧三个入口的核对次序；解码目标的层数 1、2、17。
- 第 16 组，执行的换算与核对：`D3DDDIFMT` 150～158 换 DXVA 1～9 逐值、149 与 159 换不出；偏移与长度落在后备存储里（整块、末尾、越界一字节、偏移越过后备、偏移加长度按 64 位相加）；逐条受理（落点容量的四类、大小为 0、不收的类型、本帧第二份码流）；一帧分两次 `DecodeExecute` 交齐、跨调用的第二份码流；缓冲集合的每类拒绝（图像参数、量化矩阵、片控制、码流，五种不收的类型各带出 DXVA 编号）。
- 压缩缓冲锁出的行距与层距不在第 16 组，归第 14 组的 `test_compressed_lock_span`（压缩缓冲的锁区，`CompressedLockSpanOf`）：整块锁是后备的字节数，区间锁是区间长度——`Offset` 16、`Size` 64 回 64，`Size` 为 0 到后备末尾回 192；越界不给值。整块锁的后备 208 与 1040 取开发板实测的图像参数缓冲，VP9 与 H.264 各整块锁一次。
- 第 17 组，H.264 的真实输入：首段前两帧把图像参数、量化矩阵、片表与码流按描述排进一块后备存储（偏移不为 0），按执行的六步核对、拷贝走 `DecodeStoreBuffer`，再组库输入；D3D11 一侧用同一份数据、同一组纯函数并排组一遍，128 项表面表、布局四项、改排后的码流与它的字节数、表写回后的 128 项逐字节相同，表面号等于子资源号。
- 第 18 组，结束帧的编码尺寸（`CheckCodedSize`，与 D3D11 一侧同一入口）：真实向量的第一帧在按它建的解码器上收；宽多一个宏块列时按编码宽拒绝并带出取值与界；场编码的 colmv 字节数超过每号 colmv 块时按字节数拒绝。
- 第 19～20 组，HEVC 与 VP9 的真实输入与拒绝：两个格式的首段前两帧同样两侧并排，图像参数、量化矩阵、片表、改排后的码流、128 项表面表与库输入的标量逐字节相同，`vcodec_hevc_build` 与 `vcodec_vp9_build` 的写表相同；拒绝例含图像参数按范围扩展的大小交来（执行阶段收、结束帧拒绝）、量化矩阵与片控制（VP9 没有量化矩阵这一类，落点容量为 0，执行阶段拒绝）、码流与落点的边界、一帧缓冲的其余各类。
- 第 21 组，解码设备的入参：AV1 Main 收 NV12 与 P010（尺寸到 4096×2304），profile 与输出格式不符时按格式拒绝（HEVC Main10 与 NV12、H.264 与 P010）；编码格式的归类与片数上限（AV1 的 tile 表 128 项）。P010 目标的紧凑区由第 28 组核对。
- 第 21 组之后的 `test_decode_nodes`，解码设备的两份节点上下文（`DecodeNodesOf`）：三种节点映射下 H.264 与 AV1 各取一次主上下文与作业上下文的单元与节点序——`VDPU381=1 VDPU981=2 VEPU580=3`（开发板现行设置）得 H.264 为 1/1、AV1 为 1/2；`VDPU381=1 VDPU981=0 VEPU580=2`（AV1 关、编码开）得 H.264 为 1/1、AV1 的作业上下文为 0；`VDPU381=0 VDPU981=0 VEPU580=1`（VDPU381 没有起来）两种格式全为 0。作业上下文的节点序另与公共层 `CodecNodeOrdinal` 逐项相等；没有查过节点映射时两项节点序都为 0。
- 第 22 组，同步与出错的状态表：3D 读取解码表面之前（解码之后读、视频栅栏未到点、同一个值已排过等待、又解了一帧、没有解码写过、栅栏读回饱和值、设备状态已被挡下）、Lock 之前（同一组输入；CPU 等到作业完成或设备丢失，不设上限）、读之后再解码（公共层 `VideoSyncBeforeDecode` 的提交点与已完成值）、提交之后的上报（三种结果 × 三个设备状态）、设备丢失的五个发现短词各占一位且位值不重叠。
- 第 23 组，AV1 的真实输入：首段（66×66，8 位）前两帧按 D3D9 的缓冲描述（150～158）排进后备存储，经 AV1 的缓冲集合规则核对、拷贝走 `DecodeStoreBuffer`，再用公共层的 `PrepareAv1Build` 组库输入；D3D11 一侧用同一份向量、同一组纯函数并排组一遍，图像参数、tile 表、128 项表面表、库输入的各标量与 `vcodec_av1_build_ex` 的写表逐字节相同；写表还与数据文件相同，即与 `vdecprobe -dump` 按码流实际 tile 列数建布局时的写表相同。与数据文件比较的布局按数据文件的 tile 列数（`k_dump_*_tile_cols`，首段为 1）建，并核大小等于数据文件的 `k_dump_*_dec_size`：写表里的全局运动、环路恢复、tile 信息、颗粒与 MC 同步等地址是解码器级块地址加段偏移，段偏移随 tile 列数变；驱动建解码器时码流未知，按宽度允许的上限 `MaxTileCols(width)` 建布局，单测另核这个上限不小于码流的列数。
- 第 31 组，设备一侧取视频读数的适配器（`AdapterPvPickIndex`）：枚举里有本驱动的显示侧、两台本驱动的渲染侧（LUID 不同，0xE08 读数的节点数与视频开关不同）与一台别的驱动，LUID 与适配器类型取 `docs/virtualization/umd-guest/d3d/README.md` 的实测行（`0001f471` 显示侧、`0042a1f1` 与 `0001f619` 渲染侧、`0001f52a` 别的驱动）。按建设备的那台的 LUID 取到的是那一台与它的读数；不带 LUID 时取枚举次序的第一台渲染侧；LUID 是显示侧、别的驱动、高半不同或不在枚举里时一台也不取。这一组只核选法这个纯函数：两台的"读数"是测试里按下标排的一个本地数组，取到第几台就读第几项，不经过 `D3D9VideoCapsAcquire` 的 KMT 枚举与 0xE08 查询，也不经过建设备时拷入 LUID 的 `CreateDevice` 与 `D3D9VideoCapsOfDevice`。这几步由开发板上的 `vdecprobe -d3d9dec -d3d9vp` 覆盖（只有一台本驱动适配器时，带与不带 LUID 取到的是同一台）。
- 第 28 组，锁状态与解码目标的亮度地址：同一资源的两个子资源可以同时锁，同一子资源已有映射或已被通用路径锁着时再锁被拒，NotifyOnly 在不忙时只记次数；开发板实测的 320×240 NV12（一层 196,608）与 P010（一层 491,520，紧凑区从 294,912 起）解码目标，单层与三层，销毁时枚举的每层亮度地址与结束帧取地址的 `DecodeSurfaceLumaAt` 逐项相等，也与 D3D11 一侧表面号表记的地址（`b10DecodeTarget`、`b10PlaneTarget`）逐项相等。
- 第 29 组，旧格式一族的接线（`test_legacy_wiring`）：六个旧格式归旧格式一族、前六个与起点相同；片单元与上限 MPEG 系 22、544，VP8 10、1（已上板格式按编码格式取与按族取逐项相等）；`DecodeNodesOf` 对旧格式的主、作业单元都是 VDPU121——映射 `1 2 3 4 0` 时节点序都是 4、`1 2 3 0 0`（开发板现行设置）时都是 0、`0 0 0 1 0`（vdec0 关、VDPU121 在）时主上下文仍取本单元；落点容量按各格式的缓冲规则（图像参数 44/62/1168、量化矩阵 516/0、片控制 22 × 544 与 10 × 1，码流按 1920 × 1088 的上界）；MPEG-2 一帧四类一次交齐收下，VP8 一帧收下、交量化矩阵按容量 0 拒（带出容量与下标）、片控制超过一项拒、本帧第二份码流拒；拷贝落点三种图像参数各进自己的一份、量化矩阵进共用的一份、片控制进片表副本。DXVA 里未指定的取值各输一遍：MPEG 系的 `bPicStructure` 0、MPEG-4 的 `vop_coding_type` 3（S-VOP）、VP8 的 `CurrPic.Index7Bits` 0x7F（无效号）、片控制的 `wBadSliceChopping` 1～3。
- 函数表：解码 7 项为有实现，视频处理、扩展设备、叠加与 DXVA-HD 仍为桩；返回码包装按入口计数。

真实输入与 D3D11 一侧同一份：四种格式的帧取自寄存器库的向量数据头；第 22 组的栅栏值取开发板实测（H.264 第一帧 `fence=4`、共享表面一次等待的 `value=16`、3D 上下文 VM 栅栏 `point=53 completed=53`），饱和值取 TDR 的 `UINT64_MAX`，设备状态按 `D3D9Lost.h` 的三个值各输入一遍。

能力与开关的纯逻辑在测名 `d3d10umd_d3d9_video_caps`（源码 `src/gallium/frontends/d3d10umd/video/D3D9VideoCaps_test.cpp`，26 组），开关读法（[reference.md](reference.md) 第 8 节）是其中的第 22 组：逐行输入 `nt`、`status`、`size`、`dword`，核对 `RegSwitchReadFromKmt` 换算后 `SwitchKindFromRead` 的种类、读到时的值与 `hr` 原值——键里没有值 `nt=0xC0000034` 归 `missing`、类型不符 `nt=0xC000000D` 归 `wrong-type`、其余非 0 的 `nt` 归 `call-failed`（`hr` 带原值）；`nt` = 0 时按回执状态判（读到 1 与别的值、缓冲不够归 `wrong-type`、回执失败归 `missing`、SDK 之外的状态归 `bad-status`）。第 22 组的 nt 取开发板实测码（见下一节第 12、13 条）。第 24 组核 VDPU121 的六行：映射 `1 2 3 0 0`（开发板现行设置）下解码组的 GUID 与次序与起点相同、六行状态 `node-unavailable`，映射 `1 2 3 4 0`（VDPU121 有节点）时十二行都报出、解码组十二个 GUID（前六行次序不变、六个旧格式按表序在后）、每行配置 1 项，汇总行两个列表逐行核对。第 26 组是 D3D11 一侧的开关读数经 `VideoCapsWire.h` 的 `SwitchKindFromRead` 换成种类（自 `VideoCaps_test.cpp` 搬来）。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d10umd -Arch x64 -Test -Src mesa\src\<源目录> -BuildDir mesa\build\<构建目录>
```

结果：196 项，194 过、1 跳过，1 项 `d3d10 - mesa:d3d10` 失败；失败项要装上本项目的 WDDM 驱动并启动引擎，是电脑环境的已知失败（原文 `PANTHOR_DEV_QUERY failed on the WDDM adapter (engine not running? run gpudiag bringup)`），与本模块无关。

单测不覆盖的部分：建解码设备时取回节点映射（`D3D9VideoCapsAcquire`）、按节点序与单元号建视频节点上下文与解码设备对象、设备销毁时上下文的拆除次序、AV1 的块与内部参考面、CDF 的取回与副本作废、节点 2 到节点 1 的接力、P010 的转换调用、提交一帧、两处等待的挂接与限频计数、`DoNotWait` 的锁回"还在画"、设备丢失的回调路径与状态门，都要真设备与内核，见下一节。

## 开发板测试

工具是探针的 D3D9 解码组（[解码探针的测试](../../testing/vdecprobe/testing.md)）与用户态驱动日志，前提与探针文档相同（`VideoEnable` = 1、以管理员运行）。已经运行的项与结论见文末的验证记录。

D3D9 一组在会话 1 运行时，用户态驱动日志按进程号各写一份，同一目录里还有桌面合成、资源管理器等进程与此前各次探针的日志。判汇总行时只读本次探针进程的那一份（文件头 `process` 一行是探针的路径、且写于本次运行期间）。

1. 建解码设备与一帧：`vdecprobe -d3d9caps -d3d9dec`。判：日志有一行 `video: DecodeEndFrame decoder slot=0 frame=1 fence=… entries=… slices=… stream=… packed=… luma=0x…`（每个解码槽的第一次成功提交写一行；`fence` 是这一帧的视频栅栏值，新上下文为 1）；没有 `video: DecodeEndFrame REJECT` 与 `video: DecodeEndFrame FAIL`。
2. 3D 读取解码表面之前：解一帧之后 `Blt` 这块表面到离屏表面再 `GetRenderTargetData` 读回，逐像素与本帧的期望比对；日志没有 `video: 3D read wait failed`。出现 `video: 3D read wait skipped … reason=no-3d-context` 说明取不到 3D 上下文的组句柄，本项不通过。同一块表面第二次读取时这个值已经排过等待，不再排一次。探针做这一步的项是 `-d3d9vp` 的 `d9_vp_decoded`：同一台设备解出第一帧后把解码目标直接交给 `VideoProcessBlt`（DXVA2 播放的主路径，视频处理在 3D 上下文上读解码目标，读之前经这一处等待），读回与 CPU 参照比对，判据见[视频处理与 DXVA-HD 的测试](../video-process/testing.md)第 1 条。`-d3d9dec` 只 Lock 解码目标（第 3 步），`-d3d9vp` 的其余项与 `-dxvahd` 的输入是 CPU 写入的表面。
3. Lock 之前：解一帧之后立即 `Lock` 解码目标读回亮度与色度平面，按 `行距 × Height` 找色度，与本帧的期望比对；日志没有 `video: Lock wait failed …`（这一行只在等待失败时写；等待不设上限，到完成或设备丢失为止）。同一帧上加 `D3DDDLOCK_DONOTWAIT` 的锁在视频栅栏未到点时应回 `D3DDDIERR_WASSTILLDRAWING`，日志有一行 `video surface lock would block … reason=decode-fence -> D3DDDIERR_WASSTILLDRAWING`。
4. 提交失败与设备丢失：运行中重启 GPU 设备或整卡复位。判：日志有一行 `video: decode device lost (object=decode device field=fence value=… nt=0x… reason=video-fence path=0x… …)`（同一个发现路径只写第一次，之后只计数），随后一行 `device removed owner=d3d9-lost source=video-decode`，之后的视频入口与渲染入口回 `D3DDDIERR_DEVICEREMOVED`。提交失败的路径写 `video: DecodeEndFrame FAIL object=decode device … field=… value=failed … -> E_FAIL`。
5. 视频不可用时：`VideoEnable` = 0 时建解码设备被拒并写原因，两处等待不出现（本设备没有解码设备就没有视频栅栏可等）。
6. AV1 Main 与 NV12：送 AV1 的 8 位首段，逐帧读回亮度与色度算 CRC32 与参照比对。判：日志有一行 `video: DecodeEndFrame av1 decoder slot=… frame=… fence=… node1=… entries=… tiles=… stream=… texture=… primaryRef=… defaultCdf=… grain=… bits=8 out=0x… stride=… aligned=…`，`bits=8`，`out` 是这一层的平面起点（`direct` 的取址）；随后的帧 `primaryRef` 与 `defaultCdf` 与码流一致。
7. AV1 Main 与 P010：送 AV1 的 10 位首段，读回 P010 按 16 位小端算 CRC32 与参照比对；`bits=10`、`out` 是 P010 的平面起点；没有 `P010 convert skipped`（后处理器直出）。
8. HEVC Main10 与 VP9 profile 2 进 P010：紧凑区到 P010 的转换逐帧正确（亮度与色度都对）；解码行的 `luma` 是紧凑区起点，日志有 `video: P010 convert layer=…` 行，没有 `P010 convert skipped` 与 `video: P010 convert REJECT`。
9. 8 位码流进 P010 目标（HEVC Main10 与 VP9 profile 2 的解码器收到 8 位码流）：转换按 8 位源拆包，读回的样值与参照相同。
10. AV1 的节点接力与失败恢复：输出资源记的栅栏是节点 1 的值（日志 `node1=` 非 0），读回不早于解码完成，上一帧的 CDF 取回不写 `pending.cdf` 的失败行；送一帧坏码流之后，后续非关键帧被拒（`waits for a keyframe`），下一个关键帧到达后写 `av1 recovery` 行、参考面与 CDF 副本作废并恢复。
11. 拒绝行：一帧正常解码时日志里没有 `REJECT` 与 `FAIL` 行；每一类拒绝只在对应条件下写第一次。
12. 开关没写（缺省配置，适配器键里没有两个开关）：`vdecprobe -d3d9caps -expect-h264 off -expect-hevc off`。判：汇总行是 `h264-switch=missing(0) hevc-switch=missing(0)`；两行 `video: reg switch VideoDecodeH264 … nt=0xc0000034 … -> missing` 与 `VideoDecodeHevc` 同形（不带 `WARNING` 以外的前缀差异，两个值各写一次）。
13. 开关写成 1：适配器键写 `VideoDecodeH264` = 1、`VideoDecodeHevc` = 1 之后 `vdecprobe -d3d9caps -d3d9dec`。判：汇总行是 `h264-switch=on(1) hevc-switch=on(1)`，`reported=` 里有 H.264 与 HEVC；`reg switch` 两行是 `nt=0x00000000 status=0 size=4 dword=1 -> on`。若这里 `nt` 不是 0，记下原值交回，不在文档里猜。测完删除这两个值，回到缺省配置：开关在每个设备第一次查询时读一次，之后新建的设备即按缺省走，不必重启 GPU 设备（见 [D3D11 视频能力 › 注册表开关](../../d3d11-video/caps/reference.md)）。
14. 按单元取节点上下文：
    - `VideoAv1` = 1、`VideoEnc` = 1：`vdecprobe -d3d9dec` 四种格式都能解码；`video: CreateDecodeDevice ok … node=<n>` 的 `n` 是作业上下文的节点序（H.264、HEVC、VP9 为 1，AV1 为 2），AV1 结束帧行的 `node1=` 非 0；没有 `field=VDPU381 value=0` 与 `field=VDPU981 value=0` 的拒绝行。
    - `VideoAv1` = 0、`VideoEnc` = 1（编码节点前移到 2），重启 GPU 设备：`vdecprobe -d3d9caps -d3d9dec -expect-av1 off` 为 `fail=0`，H.264、HEVC、VP9 仍然正常解码；AV1 不报，程序不会建 AV1 解码设备。探针推期望时按 `Nodes ≥ 3` 判 AV1 节点，这一步不给 `-expect-av1 off` 会误判。
    - `VideoAv1` = 1、`VideoEnc` = 0，重启 GPU 设备：`vdecprobe -d3d9dec -expect-av1 on` 为 `fail=0`，AV1 的各项仍然通过。
    - 做完恢复 `VideoAv1` = 1、`VideoEnc` = 1，重启 GPU 设备。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.430 | 缺省配置（视频开关关着），会话 1，带 `-expect-h264 off -expect-hevc off`：ARM64 与 x64 都是 `RESULT pass=24 fail=0 exit=0`；H.264、HEVC 与 AV1 的解码项按期望跳过，VP9 两项通过；`HD_BLT_LOG_INTERLACED` 0 行。满足。不带两个期望参数时有 10 项因视频开关关着而失败；会话 0 运行时 `Direct3DCreate9Ex` 返回 `0x8876086a` |
| 2026-11-17 | 30.0.1117.2049 | 适配器键两个开关写 1，`VideoAv1` = 1、`VideoEnc` = 1：`-d3d9caps`、`-d3d9dec`、`-d3d9mf` 为 5、19、6 项通过，各项结论与 30.0.1117.1916 相同。`VideoEnable` = 0 时 `-d3d9caps -expect-video off` 3 项通过：运行时对 `GetDecoderDeviceGuids` 返回 `0x80004005`，按"没有 GUID"判，依赖 GUID 列表的两项跳过。AV1 关、编码开时 `-d3d9caps`、`-d3d9dec` 不给 `-expect-av1` 为 5、11 项通过。 |
| 2026-11-17 | 30.0.1117.1916 | 适配器键两个开关写 1。`VideoAv1` = 1、`VideoEnc` = 1：`-d3d9caps`、`-d3d9dec`、`-d3d9mf` 为 5、19、6 项通过，各项结论与上一个驱动包相同；汇总行 `node-map VDPU381=1 VDPU981=2 VEPU580=3 VDPU121=0 RKJPEGD=0 queried=3 stop-nt=0xc000000d`，`not-reported` 里六个 VDPU121 行都是 `lib-not-ready`。`VideoAv1` = 0：`-d3d9caps`、`-d3d9dec` 带 `-expect-av1 off` 为 5、11 项通过，映射 `1 0 2 0 0`，AV1 一行 `node-unavailable`。`VideoEnc` = 0：`-d3d9dec -expect-av1 on` 19 项通过，映射 `1 2 0 0 0`。第 14 项的 `CreateDecodeDevice ok … node=` 行在缺省日志级别下不写，节点序没有按日志核对，以解码结果为判据。`VideoEnable` = 0：映射全 0、`queried=0`，驱动对 `GETDECODEGUIDCOUNT` 回答 0 个、成功，运行时随后的 `GetDecoderDeviceGuids` 返回 `0x80004005`，驱动没有再收到调用；`-d3d9caps -expect-video off` 的 `d9_caps_guids`、`d9_caps_formats`、`d9_caps_config` 因此失败，属探针的期望。 |
