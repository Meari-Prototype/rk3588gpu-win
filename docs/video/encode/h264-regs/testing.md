# H.264 编码寄存器库的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `rkvenc_wtab` | 可写区段与地址表的不变量、写表的初始化与追加、排序、内核规则的八步本地核对（12 个原因码、判定顺序、字段名与取值，含空写表与单元 3 两种格式的整表齐备） | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录>` |
| `rkvenc_h264_ps` | 位写入器与防竞争字节、level 选档、SPS 与 PPS 的字节与解析回来的字段、布局与参数集的拒绝；每帧的控制段与基础段、调优段、入口与结果判定 | 同上（`-Suites rkvenc` 只运行本目录的三组） |
| `rkvenc_vectors` | 真实输入互证：用 `vencprobe -dump -c` 写出的数据头重建两帧的输入，写表逐字节比较；头里的可写区段表与地址表与本库的表逐项相同 | 同上 |
| `rkvenc_ext` | 外部参数集入口：十六个字段的核对与十六个原因码、三组字段的两个寄存器、五个帧的片头三个寄存器与当前帧作参考位、同一帧两条路径的写表、不推进序列状态的结果判定；片头改写：六组片 NAL 的逐字节改写与七个原因码；D3D12 编码枚举的换算：level、码率模式、参数集与一帧的换算和拒绝、mesa 的六组 HEVC 配置 | 同上 |

用例在 `src/rockchip/venc/venc_test.c`、`venc_h264_test.c`、`venc_vectors_test.c` 与 `venc_ext_test.c`，只包含本目录的头与静态库，不访问设备、不建窗口。运行结果应为 `venc_wtab: all passed`、`venc_h264_ps: all passed`、`venc_vectors: all passed`、`venc_ext: all passed`；失败时逐条打印 `FAIL 文件:行: 说明`，末行为 `<组名>: N failure(s)`。

### 真实输入互证

探测程序 `vencprobe -dump -c <文件>` 把首段前两帧的输入、写表、参数集与两张表写成 C 数组，文件就是本目录的 `venc_h264_vectors_data.h`（生成文件，不手改）。数据是 base_176x144 段（Baseline、176×144、QP 30、行距 176）的 IDR 与第一个 P 帧；七块假地址从 `0x20000000` 起，在开发板实测的预留区 `[0x200000, 0x10200000)` 之外；码流缓冲 103,552 字节。

| 项 | 数据里的取值 | 期望 |
|---|---|---|
| 两帧的写表 | 头里的宽高、profile、行距、帧类型、QP、去块、序列状态与七个地址 | 各 1341 条、其中 13 条带地址；`venc_h264_build` 写出的 16,400 字节与头里的表逐字节相同（条目数之后的字节也不写） |
| 两帧的参数集 | IDR 21 字节（SPS 13 + PPS 8），level 11 | 库写进码流开头的字节与头里的参数集字节相同；P 帧不写（`HeaderLen` 0），码流缓冲不动 |
| 布局 | 宽、高、profile、行距 | 色度起点等于头里两个输入地址之差；输入 38,016 字节；码流最小值 103,552 |
| 可写区段表 | 29 段 `{ 起点, 终点 }` | 与 `venc_wtab_segment` 逐项相同；覆盖 1341 个偏移 |
| 地址表 | 32 个 | 与 `venc_wtab_address` 逐项相同 |

验收：同一份数据另在 `test\hosttest_core.c` 的 `VID-ENG-VALID venc` 组里过一遍内核的作业校验（单元 3、格式号 `0x100`、16,400 字节的私有数据、同一预留区）：两帧的写表连 16 字节的头整块拷进 `RKG_VID_SUB_PRIV_VEPU580`，头的 magic、版本、单元号、格式号与条数按库写出的原样核对，两帧都通过校验；数据里的两张表与内核的 `RkgVidValidVepu580Writable`、地址区间逐项相同。这样库写表与内核校验用同一份数据互证，不靠两边的宏各自自证。

数据头入库两份，字节相同：本目录的 `venc_h264_vectors_data.h`（本库的 `rkvenc_vectors` 包含）与主仓库的 `mesa/tests/vencprobe/vencprobe_dump_data.h`（内核单测包含）。两份都由 `vencprobe -dump -c` 生成，不手改；`mesa\tests\build-tests.ps1` 的 x64 档编完 `vencprobe` 之后重新生成一份，与两份逐字节比对（只把 CRLF 换成 LF），不同时构建失败。库的写表改了之后，用 `vencprobe -dump -c` 重新生成两份。


### 每帧的入口与结果

主用例是 176×144 Baseline 的 IDR 与第一个 P 帧：配置 QP 30、去块全开、两个偏移 0；序列状态从 0、0、0、0 起；地址取开发板第一块分配 `0x10200000` 与它之后的四块，码流 `0x14000000`、容量 103,552（布局的最小值），预留区 `[0x200000, 0x10200000)`。两帧的写表都是 1341 条，逐条核对偏移、值与地址标志。

| 项 | 输入 | 期望 |
|---|---|---|
| 条数 | 上述两帧 | 1341 条，等于 `venc_wtab_writable_count()`，等于 83 + 1258 |
| 可写区段的覆盖 | 同上 | 29 段的每个偏移都有一条，没有区段之外的偏移；升序、不重复 |
| 本地核对 | 同上 | `venc_wtab_check` 通过（入口内部已核一遍，用例再核一遍） |
| 地址条数 | 同上 | 13 条；恰是 `0x280`、`0x284`、`0x288`、`0x28C`、`0x290`、`0x294`、`0x298`、`0x2A4`、`0x2A8`、`0x2B0`、`0x2B4`、`0x2B8`、`0x2BC` |
| IDR 的参数集 | 同上 | `HeaderLen` 21；码流开头的 21 字节等于 SPS 与 PPS 的字节，其后一个字节未写 |
| IDR 的片头 | 同上 | NAL 的 `nal_ref_idc` 3、类型 5；片类型 2；`frame_num` 0；`idr_pic_id` 0；`poc_lsb` 0；QP 30、偏移 4；去块 0、0、0 |
| IDR 的地址 | 同上 | 参考读与缩略帧读都指向本帧的重建帧 `0x11000000`；码流写起点是 `0x14000015`（起点加 21）；看门狗 116,000（50 毫秒 × 2320） |
| P 帧的片头 | 同上 | 类型 1；片类型 0；`frame_num` 1；`idr_pic_id` `0xFFFF`；`poc_lsb` 2；`HeaderLen` 0，码流开头未写 |
| P 帧的地址 | 同上 | 重建写 `0x12000000`、参考读 `0x11000000`；缩略帧写 `0x13800000`、读 `0x13000000`；码流写起点 `0x14000000` |
| IDR、I、P | 176×144 Main：IDR（帧号 0、POC 0），I（帧号 1、POC 2、写第二份重建帧、`HaveIdr` 1），P（帧号 2、POC 4、写第一份）；另一例 I 帧 `HaveIdr` 0 | I 帧：`HeaderLen` 0、码流开头未写，`nal_ref_idc` 3、`0x3B0` 的 `nal_unit_type` 1、片类型 2、`idr_pic_id` `0xFFFF`，参考读与缩略帧读都指本帧写的 `0x12000000`、`0x13800000`；P 帧参考读 `0x12000000`；`HaveIdr` 0 的 I 帧码 7 `SEQ`、字段 `seq.have_idr`、取值 0 |

### 入口的原因码

| 项 | 输入 | 期望 |
|---|---|---|
| QP 的边界 | QP 0、51 | 通过（写表仍 1341 条、核对通过） |
| QP 越界 | QP 52、63 | 码 5，`Field` 为 `qp` |
| 帧类型 | 2 | 码 4，`Field` 为 `frame.type` |
| 去块号 | 3 | 码 6，`Field` 为 `deblock.idc` |
| 两个偏移 | -7、7 | 码 6，`Field` 为 `deblock.beta`、`deblock.alpha`，值是该取值 |
| 入参为空 | `In`、`Out`、`Priv` 各为 NULL | 码 1，`Field` 依次为 `encode`、`out`、`priv` |
| profile | 0、65、78、101 | 码 2，`Field` 为 `profile`，内层码是布局的 `PROFILE` |
| 尺寸的边界 | 64×64、4096×2304（P 帧） | 通过 |
| 宽的方向 | 0、63、65、4097 | 码 2，`Field` 为 `width`，值是该取值 |
| 高的方向 | 0、63、65、2305 | 码 2，`Field` 为 `height`，值是该取值 |
| 行距小于宽 | 176×144，行距 160 | 码 2，`Field` 为 `stride`，内层码 `STRIDE_MIN` |
| 行距不对齐 | 200 | 码 2，内层码 `STRIDE_ALIGN` |
| 行距写不进 16 位 | 65,552 | 码 2，内层码 `STRIDE_MAX` |
| 码流容量小于最小值 | 103,551（176×144 的最小值是 103,552） | 码 8，`Field` 为 `stream.cap` |
| IDR 没有 CPU 指针 | `StreamCpu` 为 NULL | 码 9，`Field` 为 `stream.cpu` |
| 重建帧的编号 | `RecnIndex` 2 | 码 7，`Field` 为 `seq.recn` |
| P 在 IDR 之前 | P 帧，`HaveIdr` 0 与 2（`frame_num` 5）；序列全 0 的 P 帧 | 码 7，`Field` 为 `seq.have_idr` |
| `frame_num` 越界 | 65,536 | 码 7，`Field` 为 `seq.frame_num` |
| `poc_lsb` 越界 | 65,536 | 码 7，`Field` 为 `seq.poc_lsb` |
| IDR 不看序列 | IDR，`frame_num` 7、`poc_lsb` 8 | 通过；片头的两项都是 0 |
| 拒绝时不写码流 | 上面每个拒绝 | 码流缓冲的前 64 字节仍是输入时的 `0xAA`；出参的条数与参数集长度为 0 |

### 结果判定

| 项 | 输入 | 期望 |
|---|---|---|
| 通过 | `0x02C` = 9（完成位与片完成位）、`0x4000` 1000、`0x402C` 任意、容量 103,552 | 通过；`FrameBytes` 1021；两个模都是 65,536；序列推进成 1、2、1、1，`HaveIdr` 1 |
| 没有完成位 | `0x02C` = 4（只有安全清除完成位）、0 | 码 2，`Field` 为 `status.reg`，值是读数；序列不动 |
| 每个错误位 | `0x02C` = 1 或上 `0x10`、`0x20`、`0x40`、`0x80`、`0x100`、`0x200` 各一遍 | 码 3，`Err.Bits` 是该位；序列不动 |
| 错误位组合 | `0x02C` = 1 或 `0x3F0` | 码 3，`Err.Bits` 为 `0x3F0` |
| 长度为零 | `0x4000` 为 0 | 码 4，`Field` 为 `status.length`，`Err.Limit` 是容量 |
| 长度超过容量 | `0x4000` = 容量 − 21 + 1 | 码 5，`Err.Value` 是该值、`Err.Limit` 是容量；序列不动 |
| 长度恰好到容量 | `0x4000` = 容量 − 21 | 通过；`FrameBytes` 等于容量 |
| 写指针溢出 | `0x402C` = `0x14000065`（bit0 为 1） | 码 6，`Field` 为 `status.writeptr`，值是读数；序列不动 |
| 入参为空 | `Status`、`Out`、`Seq` 各为 NULL | 码 1，`Field` 依次为 `status`、`out`、`seq` |
| `Out` 不是入口的出参 | 两个模为 0；只有 `MaxFrameNum` 非 0 | 码 1，`Field` 依次为 `out.max_frame_num`、`out.max_poc_lsb` |

### 外部参数集入口

期望值取自另写的参考实现：它把本库自己写出的一份参数集字节解析回字段，按 `vepu580_regs.h` 的位域重算 `0x3B4`、`0x3B8`、`0x3BC`、`0x3C0`，与 `vencprobe -dump -c` 的数据头里同一帧的写表逐值相同之后，再按同一份位域计算下面三组字段的寄存器取值。

| 组 | `Profile` | `PocType` | 长度位（帧号/POC） | `EntropyCabac` | `Transform8x8` | `ConstrainedIntra` | `PpsId` | `0x3B4` | `0x3B8` |
|---|---|---|---|---|---|---|---|---|---|
| A `ext-high-cabac-poc2` | 100 | 2 | 4 / 5 | 1 | 1 | 0 | 0 | `0x000000B4` | `0x01000D03` |
| B `ext-main-cavlc-poc0` | 77 | 0 | 0 / 2 | 0 | 0 | 1 | 3 | `0x00000050` | `0x01000D04` |
| C `ext-main-cabac-max` | 77 | 0 | 12 / 12 | 1 | 0 | 0 | 255 | `0x0000019C` | `0x01000D01` |

未列的字段取 `Direct8x8` 1、两个参考列表 1、`PicInitQp` 26、两个色度偏移 0、`WeightedPred` 0、`DeblockPresent` 1。

| 项 | 输入 | 期望 |
|---|---|---|
| 三组字段 | 上表 | `venc_h264_ext_ps` 通过；宽高、宏块数与裁剪照自写参数集的算法；两个长度 0；两个寄存器与上表相同 |
| 边界 | `PicInitQp` 51、两个色度偏移 -12 与 12、`PpsId` 255 | 通过；`0x3B8` 的三个字段按 6 位与 5 位补码写 |
| A 组的六帧 | 176×144、QP 30：`idr`（帧号 0、POC 0、`idr_pic_id` 0）、`p1`（1、2）、`p-nonref`（2、4、不作参考）、`p-wrap`（17、34）、`idr-id7`（0、0、`idr_pic_id` 7）、`idr-nonref`（0、0、不作参考） | 都通过、1341 条、全覆盖；`0x3B0`、`0x3BC`、`0x3C0` 依次是 `00000017 00000002 00000000`、`00000007 00010000 0002FFFF`、`00000004 00020000 0004FFFF`、`00000007 00110000 0022FFFF`、`00000017 00000002 00000007`、`00000017 00000002 00000000`；`p-nonref` 的 `0x300` 当前帧作参考位是 0，其余五帧是 1（`idr-nonref` 的 `NonRef` 为 1 也写 1） |
| B 组的六帧 | 同上（帧号按 16 回绕：`p-wrap` 的帧号给 1，POC 34 取低位 34） | `0x3BC` 依次 `0000000E`、`0001000C`、`0002000C`、`0001000C`、`0000000E`、`0000000E`；`0x3C0` 同 A 组 |
| 同一帧两条路径 | `venc_h264_build`（176×144、profile 66、QP 30、IDR）与 `venc_h264_build_ext`（字段取前者读出的值、`PpsId` 0、`PocType` 0；`Stream` 是前者的 `Stream` 加 `HeaderLen`，`StreamCap` 减 `HeaderLen`） | 两张写表排序后逐条相同，只有 `0x02B4`、`0x02B8`（码流的起点与读地址）各差参数集长度：外部参数集入口的码流从参数集之后开始 |
| 参数集的每个原因码 | 码 1～16 各一例，含 profile 66 加 CABAC、8×8 变换加 profile 77、`NumRefIdxL0` 2、`PpsId` 256、`ChromaQpOffset` -13、`PocType` 1、长度位 13 | 码、字段名与取值；被拒时参数集全为 0 |
| 判定的次序 | `PocType` 1 且 `PpsId` 256 | `POC_TYPE`（先判） |
| 每帧入参的拒绝 | IDR 的 `FrameNum` 1；P 帧的 `FrameNum` 256（等于 `MaxFrameNum`）；`IdrPicId` 65,536；帧类型 3（三种帧类型之外）；QP 52；`PsOut` 为空 | `SEQ`、`SEQ`、`SEQ`、`TYPE`、`QP`、`INPUT`，字段与取值 |
| IDR 带 `NonRef` 1 | 176×144、QP 30；`idr-nonref`（帧号 0、POC 0）与同一帧带 `RefMark.LongTermReferenceFlag` 1 | 收下并当作参考写片头：`0x3B0` 是 `00000017`（`nal_ref_idc` 3、`nal_unit_type` 5）、`0x300` 当前帧作参考位 1、出参的 `Slice.NalRefIdc` 3；带长期标记时 `0x03C8` 的 bit1 仍写 1。修前这一帧按帧类型拒绝（`TYPE`、字段 `non_ref`） |
| 全帧内的四帧（A 组） | 176×144、QP 30：`a-idr`（帧号 0、POC 0、`idr_pic_id` 5）、`a-i1`（I、1、2）、`a-i2`（I、2、4）、`a-i3-nonref`（I、3、6、不作参考） | 都通过、1341 条、全覆盖；`0x3B0`、`0x3BC`、`0x3C0` 依次是 `00000017 00000002 00000005`、`00000007 00010002 0002FFFF`、`00000007 00020002 0004FFFF`、`00000004 00030002 0006FFFF`（I 帧 `nal_unit_type` 1、`slice_type` 2、`idr_pic_id` 写 0xFFFF）；第四帧当前帧作参考位 0 |
| 全帧内的四帧（B 组） | 同上，`idr_pic_id` 0，第四帧 POC 70（位宽 6，取低位 6） | `0x3BC` 依次 `0000000E`、`0001000E`、`0002000E`、`0003000E`；`0x3C0` 依次 `00000000`、`0002FFFF`、`0004FFFF`、`0006FFFF` |
| IDR 与 I 的写表 | A、B 两组各一对：同一组入参（帧号 0、POC 0）的 IDR 帧与 I 帧 | 只有 `0x3B0` 与 `0x3C0` 不同，其余 1339 条逐条相同（参考读指本帧、预测运动矢量范围 0、调优段取 I 片的表） |
| I 帧的拒绝 | 码率出参的帧类型是 P；`FrameNum` 256 | 码 12 `RC`、字段 `rc.frame_type`、取值 1；`SEQ`、字段 `frame_num` |
| 改前的写表 | 六帧 IDR 与 P（三种 profile、POC 类型 0 与 2、不作参考的 P、1080p）经外部参数集入口 | 整张写表的 FNV-1a 64 摘要与补非 IDR 帧内帧之前的库计算的值逐个相同（改前改后两份库各编一次同一组入参取得） |
| 外部参数集的拒绝 | `PocType` 1 | 码 13 `EXT_PS`、字段 `poc_type`、`Err.Inner` 是 `POC_TYPE` |
| 容量小于布局的最小值 | `StreamCap` 4096（176×144 的最小值是 103,552） | 通过 |
| 结果判定 | `0x02C` 9、`0x4000` 1000；没有完成位；错误位 `0x10` 与 `0x3F0`；`0x4000` 0；`0x4000` 等于容量加一与等于容量；`0x402C` 的 bit0；`Status`、`Out` 为空；`Out` 的两个模为 0 | 原因码与 `venc_h264_finish` 相同；通过时 `FrameBytes` 是 `0x4000` 的读数（1000、容量）；出参的两个模与条数不动 |

真实输入：参数集的字段来自参考实现从本库自己写出的参数集字节读回的值，这份字节与 `vencprobe -dump -c` 的数据头逐字节相同；外部参数集入口的字段本身还没有开发板上的取值，编码核第一次上电后由编码探针的 `venc_h264_cqp` 段反查。

### 片头改写（POC 类型 2）

期望值取自另写的参考实现：它按 7.3.3 与 7.4.1 生成"硬件按 POC 类型 0 写出的片 NAL"与"改写后的片 NAL"两份字节，两者逐字节比较。片 NAL 的公共字段是 POC 类型 2、去块参数存在；长度位在表里写位宽（加 4 之后的值）。

| 组 | `Ps` | 输入 | 期望 |
|---|---|---|---|
| `idr-cabac` | 帧号 8 位、POC 9 位、CABAC | `00 00 00 01 65 b8 02 00 07 ff 9c 00 00 05 31 00 00 03 00 7e 80` | `00 00 00 01 65 b8 02 0f ff 9c 00 00 05 31 00 00 03 00 7e 80`（21 字节变 20） |
| `p-cabac` | 同上 | `00 00 00 01 61 e0 20 21 22 00 00 03 01 e5 40 00 00 03 02 c0` | `00 00 00 01 61 e0 22 45 00 00 03 01 e5 40 00 00 03 02 c0`（20 字节变 19） |
| `p-cabac-nonref` | 同上（PPS 编号 2、`nal_ref_idc` 0） | `00 00 00 01 01 d8 10 10 ff 11 22 00 00 03 03 80` | `00 00 00 01 01 d8 11 ff 11 22 00 00 03 03 80`（16 字节变 15） |
| `p-cavlc-shift` | 帧号 4 位、POC 5 位、CAVLC | `00 00 00 01 61 ea a0 da 28 00 00 0d 60 00 00 10 00 0b c0` | `00 00 00 01 61 ea 1b 45 00 00 03 01 ac 00 00 03 02 00 01 78`（19 字节变 20，多两个防竞争字节） |
| `idr-cavlc-shift` | 帧号 4 位、POC 6 位、CAVLC | `00 00 00 01 65 b4 04 00 11 21 6c 00 00 03 00 70 a8` | `00 00 00 01 65 b4 04 04 48 5b 00 00 03 00 1c 2a`（17 字节变 16） |
| `p-cavlc-aligned` | 帧号 4 位、POC 8 位、CAVLC | `00 00 00 01 61 ee 1c 29 80 00 06 0c` | `00 00 00 01 61 ee 29 80 00 06 0c`（12 字节变 11，去掉一个整字节） |
| `i-cabac` | 帧号 8 位、POC 9 位、CABAC；`nal_unit_type` 1 的 I 片、作参考（没有 `idr_pic_id`、没有 `cabac_init_idc`，有 `adaptive_ref_pic_marking_mode_flag`） | `00 00 00 01 61 b8 08 08 4f 12 00 00 03 03 e5 80` | `00 00 00 01 61 b8 08 9f 12 00 00 03 03 e5 80`（16 字节变 15） |
| `i-cavlc-nonref` | 帧号 4 位、POC 5 位、CAVLC；`nal_unit_type` 1 的 I 片、不作参考 | `00 00 00 01 01 b9 99 fb 38 c0` | `00 00 00 01 01 b9 bf 67 18`（10 字节变 9） |

| 项 | 输入 | 期望 |
|---|---|---|
| 八组 | 上表 | `Dst` 逐字节相同，`*DstLen` 等于括号里的后一个数 |
| 容量不足 | `p-cavlc-shift` 的 `DstCap` 19 | 码 7 `BUFFER`，字段 `dst_cap`，取值 20 |
| POC 类型 | `Ps->PocType` 0 | 码 2 `POC_TYPE`，字段 `ps.poc_type` |
| 起始码 | 开头的四字节不是 `00 00 00 01`；在一个完整的片 NAL 之后再接 `00 00 00 01 61` | 码 3 `START_CODE` 两例，字段 `start_code`，取值分别是 0 与接上的起始码的位置 |
| NAL 头 | 头字节 `0x66`（类型 6）；`0x05`（类型 5 而 `nal_ref_idc` 0）；只有起始码与头字节 `0x66`（5 字节） | 码 4 `NAL` 三例，字段依次为 `nal_unit_type`、`nal_ref_idc`、`nal_unit_type`，取值依次为 6、0、6（头字节在就先判 NAL） |
| 判定次序（NAL 先于长度） | 只有起始码（4 字节，连 NAL 头字节都没有） | 码 5 `TRUNCATED`，字段 `nal_unit_type`，取值 4（`SrcLen`） |
| 片头读不完 | `idr-cabac` 截到前 7 字节 | 码 5 `TRUNCATED`，字段是正在读的 `pic_order_cnt_lsb`，取值 16（已读的位数） |
| 片头的取值 | `p-cabac` 的 `num_ref_idx_active_override_flag` 改成 1 | 码 6 `FIELD`，字段 `num_ref_idx_active_override_flag`，取值 1 |
| 原地改写 | `Src` 与 `Dst` 是同一块 | 码 1 `INPUT`，字段 `src`，取值是重叠的字节数 |
| 入参为空 | `Ps`、`Src`、`Dst`、`DstLen` 各为 NULL | 码 1，字段依次为 `ps`、`src`、`dst`、`dst_len`，取值都是 0 |
| 判定的次序 | `PocType` 1 且 `SrcLen` 3 | 码 2（先判） |
| 原因码的短名 | 八个码 | `INPUT`、`POC_TYPE`、`START_CODE`、`NAL`、`TRUNCATED`、`FIELD`、`BUFFER`，0 与未知码是 `?` |

`num_ref_idx_active_override_flag` 一例的输入由另写的脚本从 `p-cabac` 改出来：去掉防竞争字节、把 RBSP 里从 0 数第 20 位置 1（片头的 1 + 1 + 1 位与 8 位帧号、9 位 POC 之后就是它）、再重新转义，得到 `00 00 00 01 61 e0 20 29 22 00 00 03 01 e5 40 00 00 03 02 c0`。

真实输入：六组输入是按规范生成的，没有取编码核在开发板上写出的片 NAL。编码核在开发板上编码的结果见[编码探针的测试](../../testing/vencprobe/testing.md)；取一段 CABAC 与一段 CAVLC 的 P 帧片 NAL 补成用例，这一步没有做。

### D3D12 编码枚举的换算

用例在 `venc_ext_test.c` 的 `test_d3d12_levels`、`test_d3d12_rc_modes`、`test_d3d12_h264_ps`、`test_d3d12_hevc_ps`、`test_d3d12_h264_frame`、`test_d3d12_hevc_frame` 与 `test_d3d12_unsupported_values`；期望值取自 D3D12 头的枚举与 [reference.md](reference.md) 第 9 节的表。

| 项 | 输入 | 期望 |
|---|---|---|
| level 的每一档 | H.264 枚举 0～16、HEVC 枚举 0～10 | 对照表逐项相同；H.264 16 → 52、HEVC 10 → 180 |
| level 的超出 | H.264 17～19、HEVC 11、12 | 码 3 `LEVEL`，字段 `level`，取值是枚举 |
| level 按尺寸 | H.264 1920×1080、4096×2304；HEVC 同样两个尺寸 | 枚举 11、16；5、10 |
| 码率模式 | CQP、CBR、VBR、ABSOLUTE_QP_MAP、QVBR | 3、0、1、码 19 `RC_MODE`、码 19 |
| H.264 profile | MAIN、HIGH、HIGH_10 | `profile_idc` 77、100；码 2 `PROFILE` |
| H.264 配置标志 | 0x1、0x2（HIGH）、0x4、MAIN 加 0x2、0x8、0x100 | 三个字段依次置位；后三个码 5 `FLAG` |
| H.264 直接预测与去块 | 0、1、2；3；去块 0、1、2；3～6 | 通过；码 6 `DIRECT`；通过；码 7 `DEBLOCK` |
| H.264 子区域与 GOP | 子区域 1～4；GOP 30/1；GOP 1/0（全帧内，开发板实测的探测输入，POC 类型 0、两个长度位 0）；GOP 60/0 与 0/0；`PPicturePeriod` 2、POC 类型 1、两个长度位 13 | 码 9 `SUBREGION`；30/1 与 1/0 通过；60/0 码 8 `GOP`、字段 `GOPLength`；0/0 码 8 `GOP`、字段 `PPicturePeriod`（规范的约束写在 `PPicturePeriod` 上）；其余码 8 `GOP`，字段是对应的名字 |
| H.264 典型配置 | HIGH、level 枚举 9、标志 0x4 \| 0x2、去块 0、GOP 60/1、POC 类型 2、长度位 4/5、PPS 0 | 十六个字段与 9.2 相同；交 `venc_h264_ext_ps`（1920×1080）后 `0x3B4` `0x000000B4`、`0x3B8` `0x01000D03` |
| HEVC 典型配置 | MAIN、level 枚举 5、MAIN 档、标志 0x4、CU 8～64、TU 4～32、深度 0/0、GOP 60/1、POC 位宽 4、1920×1080 | `CodedWidth`/`CodedHeight` 1920/1080；交 `venc_h265_ext_ps` 后与外部参数集入口的 `ext-mf-sao` 相同（`0x3B4` `0x00040001`、`0x3B8` `0x0020ED40`） |
| HEVC 的编码宽高 | 1918×1078 | 按 8 对齐成 1920×1080 |
| HEVC 的 GOP | GOP 1/0（全帧内，POC 位宽 0，开发板实测的探测输入）；60/0 与 0/0 | 通过；60/0 码 8 `GOP`、字段 `GOPLength`；0/0 码 8 `GOP`、字段 `PPicturePeriod` |
| HEVC 的参考核对 | 按执行次序：没有可参考的图时的 P（参考 POC 0）；IDR(0)、P(1→0)、CRA(2)；CRA 之后参考 POC 1 的 P；参考 POC 2 的 P；不作参考的 CRA(4) 之后参考它的 P | 第一例与 CRA 之后参考 CRA 之前的一例、参考不作参考的 CRA 一例码 15 `REF`、字段 `RefPictureOrderCountNumber`、取值是参考的 POC；其余通过，可参考的图依次是 {0}、{0, 1}、{2}、{} |
| HEVC 的拒绝 | MAIN10、tier HIGH、level 11、标志 0x2/0x8/0x10/0x20/0x40/0x100、子区域 1～4、`PPicturePeriod` 2、POC 位宽 13、CU 与 TU 的其余尺寸、深度 1 | 各自的原因码与字段名 |
| mesa 的六组 HEVC 配置 | 逐组抄 `d3d12_video_screen.cpp` 的 `d3d12_video_encode_get_hevc_codec_support`：CU 16～32、32、32、32、8～64、8～64；TU 4～32；深度 3/3、3/3、0/0、2/2、2/2、4/4 | 六组都拒绝；第 1 组码 10 `CU` 字段 `MinLumaCodingUnitSize`，第 2～4 组码 10 字段 `MaxLumaCodingUnitSize`，第 5、6 组码 12 `TR_DEPTH` 字段 `max_transform_hierarchy_depth_inter` |
| 一帧的换算 | H.264 的 IDR、P、P 不作参考；HEVC 的同一组 | `NonRef` 依次 0、0、1；H.264 的 300 按 256 回绕成 `FrameNum` 44；HEVC 的 `RefPoc` 取参考描述符的 POC |
| 非 IDR 的帧内帧 | H.264 的 I_FRAME（L0 0、描述符 1 条与 0 条、作参考与不作参考）；HEVC 的 I_FRAME（L0 0） | 库的帧类型 I；帧号与 POC 仍按 P 帧的规则换算，`RefPoc` 与参考下标 0；带 L0 参考时码 15 `REF` |
| 一帧的描述符表 | P 帧 2 条与 17 条、L0 下标 0、1、16；IDR 帧 1 条与 2 条；HEVC 的同一组 | 通过；换算结果与 1 条时相同，参考下标与参考 POC 随 L0 |
| 一帧的拒绝 | B_FRAME 与枚举之外的 4、两个参考、L0 下标等于描述符个数、描述符表为空、P 没有参考、IDR 帧与 I 帧带参考、QP 图 1 项、`TemporalLayerIndex` 1、参考标记与列表修改各 1 | 码 13、15、17、18、16 与 14，字段是对应的名字 |
| 真实输入 | H.264 与 HEVC 每个枚举里本库不支持的取值各一遍 | 全部拒绝；编码核还没有在开发板上按 D3D12 的枚举运行过，这是 process.md 第 4 节"单测要使用真实输入"的未上板一支 |

真实输入的来源：D3D12 头的枚举取值（各枚举的起始行见 [reference.md](reference.md) 第 9.1 节），没有开发板上的取值。开发板上由 `d12v-ddi` 上板时的 `d3d12probe -vcaps` 的 `vcaps_encode_h264`、`vcaps_encode_hevc` 核对，结论不符时改 `venc_d3d12.c` 的表。

### 序列状态

| 项 | 输入 | 期望 |
|---|---|---|
| P 帧的推进 | `frame_num` 1、`poc_lsb` 2、`RecnIndex` 1 | 2、4、0；`idr_pic_id` 不动 |
| 两处回绕 | `frame_num` `0xFFFF`、`poc_lsb` `0xFFFE` | 0、0 |
| 回绕之后的 P 帧 | 上一行的状态直接编 P | 通过；片头 `frame_num` 0、`poc_lsb` 0；推进成 1、2 |
| `idr_pic_id` 交替 | 两次 IDR，第一次 0、第二次 1 | 第一次之后变 1，第二次之后变 0 |
| IDR 之后的 P 帧 | 推进后的状态 | 片头 `frame_num` 1、`poc_lsb` 2；写第二份重建帧、读第一份 |

### 其余组的用例

位写入器、level、SPS 与 PPS 的用例与期望见 `venc_h264_test.c` 的 `test_bits_*`、`test_levels`、`test_bytes`、`test_roundtrip`、`test_escape_scan`、`test_rejects`；每帧的控制段与基础段见 `test_frame_*`；调优段见 `test_tune_*`；入口与结果见 `test_build_*`、`test_finish`、`test_sequence_advance`；真实输入的两帧与两张表见 `venc_vectors_test.c` 的 `test_tables`、`test_frame`；外部参数集入口见 `venc_ext_test.c` 的 `test_ext_ps_groups`、`test_ext_rejects`、`run_group_frames`、`test_build_ext_rejects`、`test_two_paths`、`test_finish_ext`；片头改写见同文件的 `test_poc2_cases`、`test_poc2_rejects`；布局见 `venc_test.c` 的 `test_layout_sizes`、`test_layout_rejects`；写表的构造与核对见 `venc_test.c` 的 `test_tables`、`test_init`、`test_sort`、`test_full_table`、`test_header_rejects`、`test_entry_rejects`、`test_address_rejects`、`test_full`、`test_names`；数值表见 `test_numeric_tables`；寄存器的位与宽度见 `test_regs_*`。

- 布局用例按 [reference.md](reference.md) 第 2 节的算式手算：64×64、66×66、176×144、352×288、1280×720、1920×1080（高按 16 取到 1088）、4096×2304 与超上限一档。布局不做裁剪：1080 的下边裁 8 行，即 4 个 2 像素单位（`frame_crop_bottom_offset` 为 4），由每帧用例 `test_frame_1920x1080_crop` 核对。
- 参数集用例的手算依据是 7.3.2.1.1、7.3.2.2 与 7.4，三种 profile 各一组字节，另测带裁剪、最小与最大尺寸、恰好落在 level 档位上的尺寸。
- 数值表的用例核对缩放表的首项与末项、λ 表与 AQ 表的条数与若干项、KLUT 权重表的两段起点；表本身由 `venc_tables_import.py --check` 与来源比较。
- 预留区 `[0x200000, 0x10200000)`、命令缓冲地址 `0x10000` 与第一块分配 `0x10200000` 取开发板实测；编码核还没有在开发板上过电，`0x02C` 的读数按真实的一类取值（完成位、片完成位、安全清除位与六个错误位）输入，`0x4000` 与 `0x402C` 按 0、边界值与任意非零值输入。

## 开发板测试

本模块是纯逻辑，不直接访问设备。写表在开发板上的提交、启动与完成由编码探针与[作业执行与完成](../../engine/jobs/testing.md)的测试覆盖；本模块只保证产出的写表能通过内核的作业校验，并且参数集与寄存器字段一致。

- 判据：`vencprobe -h264e` 的每段第一帧能启动并完成（`0x02C` 有 bit0、没有错误位），`0x4000` 不为 0；`vencprobe -dump` 打印的每帧条数应为 1341、地址条数 13，与主机上的用例相同。
- 片头的核对：探针把码流解析回来，片类型、`frame_num`、`idr_pic_id`、`poc_lsb`、换算后的 QP 与去块三项与 `VENC_H264_OUT` 的 `Slice` 逐项相同；不一致时先查 `0x3B4`、`0x3B8` 与 `0x3BC`、`0x3C0`、`0x3C4` 的取值。
- 码流的核对：系统 MF 的软件解码器逐帧解出的图像与源图样的 PSNR 不低于下限；长度取自 `0x4000` 加参数集长度。
- 片头改写的单测输入是按规范生成的六组，没有取硬件写出的片 NAL。取到之后补进 `venc_ext_test.c` 的六组，并核改写后的 NAL 能被软件解码器解开、PSNR 不低于同档下限；判据在编码探针的 `venc_h264_cqp` 一段（High、CABAC、POC 类型 2）。
- 非 IDR 的帧内帧的片头：见下一节。
- 没有可见画面：本模块不绘制任何内容。

### 非 IDR 帧内帧的片头

本库为 I 帧写 `nal_unit_type` 1、`slice_type` 2，硬件按哪一个字段决定片头的写法没有参考（[design.md](design.md)），由这一项在开发板上裁定。没有可见画面。

1. 开发板上（前提与“码流可解”相同：`VideoEnable` = 1、`VideoEnc` = 1，以管理员运行）：

   ```
   vencprobe-arm64.exe -h264e -save <证据目录>
   ```

   判据：`TEST h264e-intra_352x288 PASS`、`TEST h264e-intra_352x288-qp PASS`、`TEST h264e-intra_352x288-determinism PASS`（板上没有 MF 的 H.264 解码器时 `-decode` 记 `SKIP`），末行 `RESULT pass=<n> fail=0 exit=0`。第一项包含逐帧的语法核对：探针按规范逐项读片头，CABAC 另核片头之后到字节边界都是 `cabac_alignment_one_bit`，硬件多写或少写一项都判为失败，失败行写出第一个不符的字段。
2. 同一输出里四行 `INFO  h264e intra_352x288 frame <k> (<类型>): ...` 是片头的读数，期望：

   | 帧 | `nal_unit_type` | `slice_type` | `frame_num` | `idr_pic_id` | `pic_order_cnt_lsb` | `dec_ref_pic_marking` | `cabac_alignment_one_bit` |
   |---|---|---|---|---|---|---|---|
   | 0（IDR） | 5 | 7 或 2 | 0 | 0 | 0 | `idr` | `ok` |
   | 1（I） | 1 | 7 或 2 | 1 | `absent` | 2 | `adaptive_ref_pic_marking_mode_flag` | `ok` |
   | 2（I） | 1 | 7 或 2 | 2 | `absent` | 4 | `adaptive_ref_pic_marking_mode_flag` | `ok` |
   | 3（P） | 1 | 5 或 0 | 3 | `absent` | 6 | `adaptive_ref_pic_marking_mode_flag` | `ok` |

   `slice qp` 四帧都是 30。
3. 把证据目录复制回电脑，运行 `mesa\tests\out\x64\vencprobe.exe -verify <证据目录>`：`TEST verify-intra_352x288-sw PASS` 与每块硬件适配器的 `verify-intra_352x288-hw<k>` `PASS`（四帧都解出，PSNR 不低于 QP 30 图样 A 的 33 dB）。

判读：第 1 步失败、字段是 `slice.pic_order_cnt_lsb`、`slice.qp` 或 `slice.cabac_alignment_one_bit` 时，说明硬件为 I 片多写了 `idr_pic_id` 或按 IDR 写了参考标记（硬件按片类型写片头）；这时本库不能用 `nal_unit_type` 1 的 I 片，要另行设计（例如把非 IDR 的帧内帧改编成 IDR 并由驱动重排帧号与 POC）。

第 1～3 步是切片 `VID-ENC-H264:intra-header`（同目录 `board-checks.psd1`），三步都在开发板上做，不把证据目录复制回电脑。编码一步在会话 0 运行 `vencprobe -h264e -save C:\rock5t\tmp\venc-intra`，判本段的四项 `TEST`（片头的语法核对、平均 QP、两遍逐字节相同、存盘）与第 2 步表里四帧的片头读数，末行 `RESULT` 的 `fail=0`、`exit=0`（会话 0 没有 Media Foundation 的 H.264 解码器，`-decode` 与 `-drift` 两类记 `SKIP`）。复核一步在控制台会话运行 `vencprobe -verify C:\rock5t\tmp\venc-intra -hw`：会话 1 有 Media Foundation 的软件解码器，`-hw` 另用本驱动适配器的 D3D11 H.264 解码器，判 `verify-mf`、`verify-hw`、`verify-intra_352x288-sw` 与 `verify-intra_352x288-hw<k>` 都 `PASS`，其余六段的复核只记录。两步的内核日志都要干净。前提同第 1 步，另要适配器类键的 `VideoDecodeH264` 为 1 与控制台用户已登录；切片不写开关、不重启 GPU 设备。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENC-H264[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/venc/venc_h264.h`、`mesa:src/rockchip/venc/venc_h264.c`、`mesa:src/rockchip/venc/venc_h264_ps.c`、`mesa:src/rockchip/venc/venc_h264_frame.c`、`mesa:src/rockchip/venc/venc_h264_tune.c` | — |
| `intra-header` | 切片 | `VID-ENC-H264:intra-header` | — |

- `code` 取 [README.md](README.md)"代码位置"表里只属于 H.264 一支的文件；写表、布局、位写入器、数值表与寄存器位域是编码各格式共用的文件，不写进来。
- 单元测试在 mesa 的构建目录里运行，本表暂不列 `L2` 行。
