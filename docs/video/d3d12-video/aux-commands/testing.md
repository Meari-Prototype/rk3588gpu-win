# 视频辅助命令的测试

本文件写单测程序与覆盖、电脑上的检查、开发板判据与验证记录。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`，套件为 `d3d12`，仅在 x64 上构建与运行。入口按运行时同一条路装进三张视频命令列表表之后调用；设备用假后端与假运行时建出。

| 程序 | 覆盖 |
|---|---|
| `d3d12_video_aux_test` | 五个入口的录制与执行、三张表装上的实现、谓词状态与判定、整字拷贝 |
| `d3d12_query_heap_test` | 视频解码统计堆的内部缓冲、映射、建堆清零、只读查询与销毁；反向：遮挡堆、时间戳堆与流输出统计堆上，统计堆的三项访问器（缓冲、GPU 地址、CPU 映射）都回空 |
| `d3d12_video_caps_test` | 三个"已实现"常量的三种门、`FEATURE_AREA` 与 VIDEO 扩展特性的报出 |
| `d3d12_caps_test` | 1006 的 `WriteBufferImmediateQueueFlags` 视频三位按三个"已实现"常量回答（`case_d3d12_options_wbi_video`，见[能力回答的测试](../../../d3d12/loading/caps/testing.md)） |
| `d3d12_video_facts_test` | 视频事实与实验开关的读取；与常量的报出无关 |
| `d3d12_ddi_tables_test` | 三张视频命令列表表的成员名单与装表 |

### `d3d12_video_aux_test` 的覆盖

| 内容 | 核对的取值 |
|---|---|
| 解码列表的立即写入（`DEFAULT` 与 `MARKER_OUT`） | 一次调用记两条：伴随段一条、立即写入一条，后者带两项的地址、值与模式；屏障录在第二项之前 |
| 编码列表的立即写入，模式数组为空 | 两项都按 `DEFAULT`，不录屏障 |
| 处理列表的立即写入 | 装 3D 列表实现，后端调用次数与取值相同 |
| 三类列表各两次时间戳结束查询（下标 0 与末项） | 解码与编码录进伴随段，后端写时间戳的池与下标逐项核对，紧接着一次复制查询结果（池、下标、1 项、步长 8，目的为堆的内联缓冲的偏移 0 与 24）与一道屏障（传输写 → 传输读写）；处理列表照 3D 列表直接录，后端调用相同 |
| 下标等于堆的个数、堆类型是遮挡、时间戳的开始查询、目的为空、清除谓词 | 各写一行原因、忽略，列表不进入出错态、不追加记录 |
| 模式取 3 与 0x80000000、地址不在任何缓冲里、地址越过缓冲末尾、查询类型取表外值 | 各写一行原因并跳过，列表仍可继续录制 |
| 解码列表的统计结束查询，判定为完成 | 记下最近一条 `DecodeFrame`；该项写 `Status` 0、宏块数 0 |
| 判定为完成而带码流错误（H.264 1920×1080，整帧 8160 块） | 开发板实测的取反帧（`0x380` = `0x107`，`StreamErr` 0）写 0、0；缓冲空 `0x10` 写 2、`0xFFFFFFFF`；整帧出错 `0x01` 写 2、8160；`0x06` 加出错宏块 12 写 1、12；`0x22` 加出错宏块 9000 写 1、8160；`ErrRead` 0 时不看位，写 0 |
| 判定为失败、超时、页错误、无判定、枚举外的 5，以及环里没有这一项 | 都写 `Status` 3 与整帧块数；原因带判定与读数 |
| HEVC 的失败 | CTB 64 的整帧块数 510 |
| 本列表上没有 `DecodeFrame` 就录统计 | 该项写全 0、一行原因、不追加记录 |
| 编码列表与处理列表录解码统计 | 写原因忽略、不追加记录 |
| 作业栅栏等不到 | `Status` 3 与整帧块数、一行原因 |
| 作业结果不可得的三种原因：那一帧没有提交（用户序号 0）、组里没有那一帧角色的上下文、设备取不到 kmod 设备（物理设备与 kmod 设备两个指针都为空、没有注入结果）；同一张列表执行四次、其间不清日志计数 | 四次都写 `Status` 3 与整帧块数；`reason=notSubmitted`、`reason=noContext` 与 `reason=noDevice` 各一行，第三次再出现 `notSubmitted` 不多写 |
| 时间戳的汇集（下标 0～1 到偏移 0） | 伴随段一次缓冲拷贝，源是堆的内联缓冲的偏移 0、16 字节，目的缓冲与偏移 0；随后一道屏障（传输读 → 传输写）；不复制查询池 |
| 统计的汇集（下标 0～2 到偏移 72） | 伴随段一次缓冲拷贝，96 字节，源是内部缓冲的偏移 0 |
| 目的偏移 4、区间越过堆、目的区间越过缓冲、查询类型取表外值 | 各写一行原因、忽略，不追加记录、不开伴随段 |
| 统计之后紧接汇集 | 汇集的伴随段段号更晚，等待 P 排在前一段的等 X 之后 |
| 处理列表的时间戳汇集 | 经 3D 列表的汇集录一次缓冲拷贝（源是内联缓冲的偏移 8、16 字节，目的偏移 8）与一道屏障 |
| 同一个时间戳堆跨列表：解码列表结束下标 2，处理列表汇集下标 2 | 结束复制进内联缓冲的偏移 16；汇集从同一块内联缓冲的偏移 16 复制 8 字节到目的偏移 0 |
| 设谓词两次、清除一次 | 快照格地址与操作进记录；偏移 8 与 `NOT_EQUAL_ZERO`；清除只清状态；之后的帧带 active 为 0 的快照 |
| 设谓词的偏移不对齐、越过缓冲、操作取 2、资源没建出 | 各写一行原因、不追加记录、原来的谓词不变 |
| 整字拷贝的字数换算 | 96、233、236、0 字节换算成 24、59、59、0 个字；233 字节派发 59 组、推常量 6 个双字；0 字节不派发；源不对齐写原因 |
| 受管期间录的查询与立即写入 | 记录仍然追加，写入、`MARKER_OUT` 屏障与时间戳各录进一段伴随段并仍然提交；其后的帧值 0 时跳过，统计项由 0xff 写全 0 并写原因，值 5 时不跳过 |

谓词下"跳过就不提交"的执行一侧另在 `d3d12_video_dec_test` 与 `d3d12_video_enc_exec_test` 里核对。

受谓词管的拷贝失败在 `d3d12_video_enc_exec_test` 的 `case_predicate_copy_fail` 里核对，帧不跳过（谓词值 5），每行重开一次环境：

| 注入 | 期望 |
|---|---|
| 编码：片的目的地址不按 4 字节对齐（派发拒绝）；第 2 次 W 专用队列提交回 `E_OUTOFMEMORY`（片的提交） | 设备不移除；暂存槽里本帧的元数据 `EncodeErrorFlags` 为 `0x1`、`Reason` 为 `0x200`、字节数、子区域大小与平均 QP 为 0，判定仍为完成；元数据仍然派发；原因行写出失败的步骤 |
| 编码本身失败（结果判定 `RKGPU_VID_ENC_RD_FAIL`、状态 `0x11`）且片的目的地址不按 4 字节对齐 | 设备不移除；元数据 `EncodeErrorFlags` 为 `0x1`，`Reason` 保留编码失败的原因码 `VENC_H264_FINISH_REJ_ERROR`，不是 `0x200`；字节数为 0 |
| 编码：元数据资源为空；取命令缓冲回 `E_OUTOFMEMORY`；第 3 次提交回 `E_OUTOFMEMORY`（元数据的提交） | 设备移除，移除码为 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`；原因行写出失败的步骤 |
| 编码：第 3 次等待回 `DXGI_ERROR_WAIT_TIMEOUT` | 设备移除 |
| 解析：目的地址为 0；取命令缓冲回 `E_OUTOFMEMORY`；第 2 次提交回 `E_OUTOFMEMORY` | 设备移除，移除码为 `DXGI_ERROR_DRIVER_INTERNAL_ERROR` |
| 解析：第 2 次等待回 `DXGI_ERROR_WAIT_TIMEOUT` | 设备移除 |

拷贝成功的一帧与解析仍按 `case_predicate` 核对：派发的组数依次为谓词值 2、片的字数、元数据 38，解析为 2、24，设备不移除。

片余量放不下末字另按 `case_predicate_slice_margin` 核对：目的码流缓冲宽 101 字节、偏移 32（剩 69 字节），片要拷 69 字节，按整字只能覆盖 68 字节、末尾 1 字节落不进整字。录制时一行写出剩余 69 字节与未拷的 1 字节；执行时这一帧按片没有拷成处理——片那一路不派发（派发只有谓词值 2 组与元数据 38 组两次）、应用码流缓冲保持原内容，暂存槽里本帧的元数据 `EncodeErrorFlags` 为 `0x1`、`Reason` 为 `0x200`、字节数为 0，判定仍为完成，原因行写出剩余字节、按整字能拷的字节数与未拷的字节数。

### 真实输入

- 视频事实的节点表取内核报出的 `FriendlyName` 与引擎类型：节点 0 `GPU CSF`，节点 1 `VDPU381`，节点 2 `VDPU981`，节点 3 `VEPU580`。
- `0xE08` 的读数取开发板实测的版本 2：长度 104、版本 2、节点 3、`VideoEnable` 1、`Running` 1、回填 104；视频关的一组是节点 1、`VideoEnable` 0、`Running` 0。
- 解码失败的一项取开发板实测的一次解码页错误：`Verdict` 2、`Status` 读数 0、`MmuStatus` 1、`ReadOk` 1。
- 谓词操作与查询类型各输入一遍枚举之外的取值（操作 2，查询类型取表外值）。

## 电脑上的检查

在仓库根目录的 PowerShell 中构建并直接运行测试程序：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Target "d3d12_video_aux_test d3d12_video_caps_test d3d12_video_facts_test d3d12_ddi_tables_test d3d12_query_heap_test d3d12_caps_test"
```

```
<构建目录>\src\panfrost\d3d12\d3d12_video_aux_test.exe
```

通过时末行为 `d3d12_video_aux_test: PASS (0 checks failed)`，退出码 0。其余五份的末行同为 `PASS (0 checks failed)`。

内部着色器与生成的头用脚本核对：

```
python -I src/panfrost/d3d12/internal_shaders/gen_internal_spirv.py --glslang C:\VulkanSDK\1.4.363.0\Bin\glslangValidator.exe --check
```

通过时末行为 `gen_internal_spirv.py: <路径>/d3d12_internal_spirv.h matches the generated content`，退出码 0。

## 开发板判据

全部离屏，不绘制可见画面。内核开关 `VideoEnable` = 1、`VideoAv1` = 1、`VideoEnc` = 1、`HwSch` = 0 写在服务键 `Parameters`；专利开关 `VideoDecodeH264` = 1、`VideoDecodeHevc` = 1、`VideoEncodeH264` = 1、`VideoEncodeHevc` = 1 写在适配器键；进程环境设 `RK_D3D12_LEVEL=11_0`，不设 `RK_D3D12_VIDEO_CAPS`。

1. 运行 `d3d12probe-arm64.exe -vaux`。判据：六项全 `PASS`。
   - `vaux_wbi`：`OPTIONS3` 一行的 `WriteBufferImmediateSupportFlags` 含 `0x70`（这是运行时换成 API 位之后的值：三类都已实现时是 `0x7f`，对应驱动 1006 类回答的 `0x77`），三类列表的写入值逐个双字相同。
   - `vaux_timestamp`：后一个时间戳不小于前一个；换成微秒后落在两次参考队列（计算队列）校准之间，误差不超过 10 毫秒。
   - `vaux_decode_stats`：四段 H.264 的好帧与末尾再解的好帧（`good_after`）`Status` 都为 0；`first_mb`、`slice_type`、`drop_first`、`start_code` 四种坏帧 `Status` 为 2（作业失败或超时报 3），`slice_bytes` 为 1；其余坏帧（`inverted`、`truncated`、`drop_middle`、`drop_last`、`cut_middle`）只打印，读数按下面的"坏帧的判读"记下。
   - `vaux_resolve`：偏移 8 与 72 处与偏移 0 处逐字节相同。
   - `vaux_predication`：解码、编码、处理三类，值 0 时工作被跳过、输出仍是 `0xA5`；值 1 时正常执行，解码的 CRC 与向量相同。
2. 读驱动日志。判据：三类列表上没有本模块入口的拒绝行；谓词跳过时详细开关下每次一行，不跳过时没有。
3. 运行 `d3d12probe-arm64.exe -vdec`、`-venc -expect-h264e on -expect-hevce on` 与 `-qry`。判据：三组的末行与各自用例的期望一致；不受谓词管时的行为不因谓词判定点改变，3D 列表的查询不因查询堆新增一类而改变。
4. 运行 `d3d12probe-arm64.exe -vcaps -expect-h264 on -expect-hevc on -expect-av1 on -expect-h264e on -expect-hevce on`，不设实验开关。判据：八项全 `PASS`，`vcaps_area` 的解码与编码两类报出。
5. 上游 MFT（驱动包另加 `-WithHmft`）：运行 `hmftenc.exe -codec h264 -enum -frames 60 -qp 26`，不设实验开关。判据：末行 `hmftenc: PASS (...)`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-23 | 30.0.1123.527 | 部分通过。第 2～4 步满足：视频列表上五个入口没有原因行，谓词跳过行 8 行、执行行 4 行；`-vdec` `RESULT pass=15 fail=0`、`-venc` `pass=10 fail=0`、`-qry` `pass=8 fail=0`；`-vcaps` 两个适配器各 8 项 `PASS`，`vcaps_area` `decode=1 process=1 encode=1`。第 1 步 `RESULT pass=8 fail=2`：`vaux_queue`、`vaux_timestamp`、`vaux_resolve`、`vaux_predication` 通过；`vaux_wbi` 失败，能力回答的 `WriteBufferImmediateQueueFlags` 为 `0x7`，不含三类视频队列；`vaux_decode_stats` 失败，坏帧 `Status=0`，硬件没有报码流错误。第 5 步失败：`hmftenc: FAIL (setup did not finish within 30 s: frames_in=0 frames_out=0)`，建立阶段同一组能力查询重复约 90 轮 |
| 2026-12-12 | 30.26.1212.557 | 第 1 步通过：切片 `VID-TEST-APPS:regress-d3d12` 的 ARM64 `d3d12probe -vcaps -vdec -venc -vproc -vaux` 里 `vaux_queue`、`vaux_wbi`、`vaux_timestamp`、`vaux_decode_stats`、`vaux_resolve`、`vaux_predication` 两个适配器都 `PASS`，整次 `RESULT pass=85 fail=0 exit=0`；上一行失败的 `vaux_wbi` 与 `vaux_decode_stats` 不再失败。第 5 步不在这个切片里 |

## 坏帧的判读

`d3d12probe -vaux` 对每种坏帧打印两行（交出的片数、字节数与输出的 CRC32；`Status` 与宏块数），同一作业在内核日志里有两行：作业完成行（`decoder 0x384-0x39C = …`）与状态位行（`0x380`）。坏帧按查询号的次序各是一个作业。

| 坏帧 | 驱动的依据 | 要看的读数 | 判读 |
|---|---|---|---|
| `first_mb`、`slice_type`、`drop_first`、`start_code`、`slice_bytes` | 提交之前的片头核对 | `Status` 不为 0；用户态日志 `h264 slice header errors 0x<位>` 与 `slice-errors=0x<位>` | `Status` 为 0 时：没有 `h264 slice header errors` 行是核对没有走到，有这一行而 `Status` 为 0 是结果没有传到统计 |
| `drop_middle`、`drop_last`、`cut_middle` | 无（只打印） | `0x380` 的 bit4～bit7、`0x384`～`0x39C` | 任一位非 0：解码核能发现缺片；`stream error`、`error mbs` 与 `0x380` 各位已在 `Status` 里 |
| `truncated`、`inverted`（`main` 是 CABAC，`high` 是 CAVLC） | 无（只打印） | 同上 | 全 0 而输出 CRC32 与好帧不同：解码核检不出片数据的损坏；`high` 有读数而 `main` 没有：检不出只限 CABAC |
| 全部坏帧 | — | 作业失败或超时行、引擎复位行、`good_after` 的 `Status` 与 CRC32 | 有超时时 `Status` 为 3；`good_after` 的 `Status` 为 0、CRC32 与第 0 帧相同说明解码核恢复 |
