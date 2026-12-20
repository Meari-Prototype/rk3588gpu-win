# HEVC 编码的测试

- 文档号：`VID-ENC-HEVC`。

本文件写 HEVC 编码寄存器库的主机单测、期望值的来历、运行命令与当前结果、上板时要核对的项与验证记录。接口与取值见 [reference.md](reference.md)，设计理由见 [design.md](design.md)。

## 主机单测

五个可执行文件，只在 x64 注册，不需要设备。用例只包含本目录的头与静态库，不建窗口、不访问硬件。

| 程序 | 测试名 | 覆盖的项 |
|---|---|---|
| `venc_h265_test` | `rkvenc_h265_layout` | 配置检查：头文件的上下限、边界两侧与表外值共 24 个输入，逐个核原因码、字段名与取值，并核判定的次序（宽的下限先于高、高的上下限先于奇偶、奇偶先于 profile）；通过时字段名与取值也清零。两个短名函数逐码核对，含表外的码与各码的宏值。布局：九组尺寸（64×64、66×66、176×144、1280×720 两种行距、1920×1080、1918×1078、4096×2304、4096×64 配最大行距 65520）逐字段核对全部 20 个字段；行距三项（小于宽、不是 16 的倍数、超过 16 位）与配置的拒绝逐个核对，含 `Out` 或 `Err` 传 NULL 的用法与拒绝时 `Out` 全部为 0 |
| `venc_h265_ps_test` | `rkvenc_h265_ps` | level：每档的边界两侧共 21 组编码尺寸（含正好等于 1 级取样率、正好等于 5 级两个上限、宽的平方要 64 位的尺寸）；十三档的合法性与表外值；下限与 `VENC_H265_LEVEL_MPP_DEFAULT`；参数集原因码的短名与宏值。字段：八组输入（六组尺寸、一组带 level 下限、66×66）逐字段核对，五个拒绝输入核原因码、字段名与取值，拒绝时 `Ps` 全部为 0。字节：七组输入的 VPS、SPS、PPS 逐字节比对，核长度、没有多写、缓冲不足时给出所需字节数、正好够时通过与三种拒绝。语法寄存器：六组尺寸的 `0x3B4`、`0x3B8`，第一组逐字段读回；每个字段单独置满时落在的位；21 对宏的取值与互不重叠 |
| `venc_h265_parse_test` | `rkvenc_h265_parse` | 读取器自检：指数哥伦布码（`ue(v)` 与 `se(v)`）与读过头的检测。禁用序列：起始码只有三字节、内部有 `00 00 01` 与 `00 00 00`、`00 00 03` 之后是 `04`、末字节是 `00` 都拒绝；合法的防竞争字节与不在 `00 00` 之后的 `03` 都接受。读回：七组输入按规范语法读回 VPS、SPS、PPS，逐字段与 `VENC_H265_PS` 和规范规定的常数比较，`profile_tier_level` 走兼容位第 2 位为真的一支，防竞争字节的位置是 VPS 的 14、19、22 与 SPS 的 11、16、19，PPS 没有 |
| `venc_h265_frame_test` | `rkvenc_h265_frame` | 数值表：缩放表的首末项与帧内两处的表项（栅格 (3,4)、(0,7)，都是 2^16/24）、色度 KLUT 与三张 λ 表、AQ 两张表的首末项。平坦缩放的正反量化抽查四个位置：m 由规范缺省列表经式 7-45 映射的栅格值给出（17、91、24、24），表项按 round_half_up(2^16/m) 先算再与 MPP 的表比对。调优段：I 帧与 P 帧各写一张空表（格式 0x101），核条目数 1321、每条偏移都在 HEVC 的可写表里、偏移升序不重复；码率段预分析、参数段、帧内预分析、RDO 段、缩放段与 OSD 的关键寄存器逐个读回；两帧只有 `0x1900`～`0x19CC` 的逐 QP λ 不同，同一输入重写一遍逐条相同。每帧的控制段与基础段：五组尺寸（176×144、1280×720、1920×1080、1918×1078、4096×2304）的 `0x310`、`0x314` 与 `0x300` 的 log2 按参考脚本核对，条目数 98、每条在可写表里且升序，`0x370` 与 `0x378`（含行缓冲宽度）照 MPP 的算式由参考脚本计算后核对；1280×720、QP 30 的 IDR 与第一个 P 帧的 `0x378` 整字都是 `0x0052A057`；1920×1080、QP 30 的 I 帧与 P 帧逐寄存器读回（`0x3B4` = `0x001C0001`、`0x3B8` = `0x00222D40`、NAL 与片类型、SAO 开、去块覆盖与 TMVP 关、片头 QP 与 slice_qp_delta 4、地址与地址标志、码率段固定 QP 与 ROI 的 QP 上下限、参考集 `0x3CC` = `0x21`）；POC 按 65536 回绕两例；写表里不出现 `0x304`；每帧写表加调优段合在一张表核全覆盖（1419 条，`venc_wtab_finish` 与 `venc_wtab_complete` 通过）。拒绝路径：空指针、帧类型、QP 上界、重建帧编号、码流容量、地址越界、写表满各核原因码、字段名与取值，核拒绝时写表不动与 `Err` 传 NULL 的用法。每帧的入口：176×144 的 IDR 合成 1419 条且全覆盖，码流开头的三个 NAL 与 `venc_h265_write_headers` 的输出逐字节相同（70 字节、之后没有多写），接着的 P 帧 POC 1、参考读 IDR 的重建帧；“IDR、I、P”三帧（I 帧 POC 1、`0x3B0` 写 21、`0x3C4` 的 POC 低位 1、`0x3CC` 为 0、码流开头没有参数集、参考读指本帧写的那一份；之后的 P 帧 POC 2、NAL 类型 1、参考读 I 帧写的那一份）；新序列直接给 P 帧按 `SEQ` 拒绝；入口的每个原因码各一例（空指针、尺寸、行距、profile、level、码流容量与指针、基础段的码流上界越界、预留区重叠的 `TABLE`），内层码与 `Detail` 原样核对；POC 从 65535 回绕到 0。码率接入：给固定 QP 的决定与不给的写表与出参逐字节相同；CBR 1920×1080 的码率段 15 条与 `venc_rc_hw_params_h265` 的出参相同（`0x350` = rc_en、aq_en、aq_mode 1 与 30 个 CTU），片头的 QP 字段（`0x300`、`0x3C0`）等于帧 QP；码率出参被拒的五类（帧类型、帧 QP、QP 上下限、目标位数、开关）各核原因码、字段、取值与内层码。结果判定：完成（`0x02C` = `0x9`）、只有安全清除位、六类错误位、长度为 0、长度超过容量一字节、长度恰好等于容量、`0x402C` 的溢出位各一例，被拒时序列状态不动；`venc_h265_rc_result` 核位数（1070 字节 = 8560 位）、QP 和原样传入与块数（176×144 是 22 × 18 = 396 个 8×8 块）与四个拒绝；块数按编码尺寸核五组（1920×1080 与 1918×1078 是 32400、176×144 是 396、1280×720 是 14400、4096×2304 是 147456），1920×1080 输入开发板实测的 QP 和 324000，平均 QP 为 10。四个原因码短名函数逐码核对，含表外的码 |
| `venc_ext_test` | `rkvenc_ext` | 外部参数集入口：三组字段的两个语法寄存器、编码宽高的三例（1088 拒绝、1918×1078 通过）、三帧的片头与参考集、POC 按时宽取低位、参考帧 POC 的两例拒绝、十二个原因码各一例与判定次序、同一帧两条路径的写表、不推进任何状态的结果判定；另含 H.264 一侧的外部参数集入口与片头改写（见 H.264 编码寄存器的测试） |

源文件与五组单测登记在同目录的 `meson.build`，测试块只在 x64 主机编译。

失败时每个失败的断言输出一行 `FAIL <文件>:<行号>: <断言原文>`，末行是 `<名字>: <n> failure(s)`，退出码 1。`venc_h265_ps_test` 的字节比对不同时另输出 `FAIL <组名> VPS:`（或 `SPS:`、`PPS:`）与 `got`、`want` 两行十六进制，按第一处不同的字节找到对应的语法元素。

## 期望值的来历

字节、level、布局大小与寄存器值由另写的参考实现计算：它按规范的语法表写字节、按厂商驱动的算式计算布局，不调用本库。参考实现写出的字节另按规范语法独立读回自检。

单测里的读回由 `rkvenc_h265_parse` 再做一遍：读取器按规范 7.3.1～7.3.3 的语法（含本库不走的条件分支）自写，不调用 `venc_bits.h`。当读回与写入共用代码时，写错的地方读回也一样错，单测查不出。因此，读回不共用写入一侧的代码。

调优段的期望值来自两处。数值表由 `venc_tables_import.py` 从 MPP 生成，`--check` 开关核对重新生成的内容与提交的 `venc_tables_data.c` 相同；缩放表按规范 7.4.5 节的缺省缩放列表（第 94 页，经 6.5.3 节的 scan 与式 7-45 映射到栅格）推出每项 round_half_up(2^16/m)，与 MPP 的表逐项比对，384 项全部一致（MPP 的表就是规范的缺省列表）。调优段的寄存器取值是 MPP 每帧写出的最终值（设置函数加调优补丁的场景标志 2 一行），单测按偏移逐个读回。每帧的控制段与基础段的期望值来自两处。尺寸相关的五行按 reference.md 第 8 节的算式算：`0x310` 的 `pic_wd8_m1` = `CodedW / 8 − 1`、`pic_hd8_m1` = `CodedH / 8 − 1`（`CodedW`、`CodedH` 按 8 向上对齐），`0x314` 的 `pic_wfill` = `CodedW − Width`、`pic_hfill` = `CodedH − Height`，`0x300` 的 `log2_ctu_num` = `ceil(log2(CTU 数))`，`slice_qp_delta` = 本帧 QP − 26，POC 按 65536 取模；算式取自 MPP 的 `hal_h265e_v580_gen_regs`（见 reference.md 第 8 节的出处）。其余寄存器取值是 MPP 每帧写出的最终值（gen 加片头、参考与地址各设置函数，`0x378` 另加提交前的 `vepu580_h265_set_me_ram`）。运动搜索与缓存的取值照 `vepu580_h265_set_me_regs` 与 `vepu580_h265_set_me_ram` 逐行计算（C 的整除向零取整）：1280×720、1920×1080、1918×1078 与 4096×2304 是 11 × 7 块，176×144 是 2 × 2 块；`0x378` 依次是 `0x0052A057`、`0x007AA07F`、`0x007AA07F`、`0x01036087` 与 `0x000C4006`（见 reference.md 第 10.2 节的表）。同一算式也算 `venc_h265_rc_result` 的块数。两个语法寄存器用参数集一包定下的 `0x001C0001` 与 `0x00222D40`。

每帧的入口与结果的期望值来自三处。IDR 帧的码流开头直接取 `venc_h265_write_headers` 的输出逐字节比对（它的字节由 `rkvenc_h265_ps` 与 `rkvenc_h265_parse` 另行核过），长度 70 是 reference.md 第 5.4 节表里 176×144 的一行；POC 的回绕取 `hevc_frame_ref.py` 的 `poc_lsb` 一行（poc 65535 -> 65535、poc 65536 -> 0）；码率段的期望取 `venc_rc_hw_params_h265` 的出参（它的取值在码率控制包的单测里按参考模型核过），`0x350` 的开关字与块数按位手工核。结果判定的状态寄存器取值照 H.264 单测的同一组（通过 `0x02C` = `0x9`，完成位加片完成位的典型读数；错误位 bit4～bit9 与 `0x402C` 溢出位照 H.264 的输入）：编码核结果状态按 H.264 单测的口径输入；开发板实测的编码核状态寄存器读数另见各验证记录。

### 外部参数集入口

期望值按 `vepu580_regs.h` 的位域把本库缺省参数集的两个寄存器拆成字段，再按同一份位域重算下面三组字段的 `0x3B4`、`0x3B8`，POC 低位按时宽取模；三组的取值是 mesa 的 Media Foundation 配置与 D3D12 规范第 6.0.1 节的期望值。

| 组 | `SaoEnabled` | POC 位宽减 4 | `LoopFilterAcrossSlices` | `0x3B4` | `0x3B8` |
|---|---|---|---|---|---|
| `ext-mf-sao` | 1 | 4 | 1 | `0x00040001` | `0x0020ED40` |
| `ext-nosao-nolf` | 0 | 12 | 0 | `0x000C0000` | `0x00206D40` |
| `ext-sao-poc8` | 1 | 8 | 1 | `0x00080001` | `0x0020ED40` |

未列的字段取 `SliceChromaQpOffsetsPresent` 1、`ListsModificationPresent` 0、`StrongIntraSmoothing` 0，以及 `venc_h265_ps_init` 的缺省值（`Log2MinCbMinus3` 0、`Log2DiffMaxMinCb` 3、`Log2MinTbMinus2` 0、`Log2DiffMaxMinTb` 3、两个变换层次深度 0、`AmpEnabled` 0、`LongTermRefsPresent` 0、`TransformSkip` 0、`ConstrainedIntraPred` 0、`PpsId` 0）。

| 项 | 输入 | 期望 |
|---|---|---|
| 三组字段 | 上表、1920×1080 | `venc_h265_ext_ps` 通过；编码宽高 1920×1080、裁剪 0、三个长度 0；两个寄存器与上表相同 |
| 编码宽高 | `CodedHeight` 1088（宿主按 64 对齐） | 码 8 `CODED_SIZE`、字段 `pic_height_in_luma_samples`、取值 1088 |
| 编码宽高 | `CodedWidth` 1984 | 码 8 `CODED_SIZE`、字段 `pic_width_in_luma_samples`、取值 1984 |
| 编码宽高 | 1918×1078，`CodedWidth`/`CodedHeight` 1920/1080 | 通过；裁剪右 1、下 1 |
| 三帧 | `ext-mf-sao`、1920×1080、QP 30：IDR（POC 0）、P（POC 1、参考 POC 0）、P 不作参考（POC 2、参考 POC 1） | 都通过、1419 条、15 条带地址、全覆盖；`0x3B0` 依次 19、1、1；参考集的 POC 差减一 0、使用位与负向张数 P 帧 1、IDR 0；第三帧 `0x300` 的当前帧作参考位 0、其余 1；PPS 号、片级色度 QP 偏移 0、跨片滤波 1；片头 POC 低位依次 0、1、2，`MaxPocLsb` 256 |
| POC 低位 | POC 300、位宽减 4 为 4 | `0x3C4` 的 POC 低位 44，出参的 `Slice.PocLsb` 44 |
| 参考帧的 POC | 等于当前 POC（5/5）；当前 40000、参考 0 | 码 6 `SEQ`、字段 `ref_poc`，取值 5 与 0 |
| 参数集的每个原因码 | 码 1～12 各一例，含 `MaxTrDepthInter` 2、`AmpEnabled` 2（`FLAG`；`AmpEnabled` 1 收下且写进 `Ps`）、`PpsId` 64、`Log2DiffMaxMinCb` 2、`CodedHeight` 1088 | 码、字段名与取值；被拒时参数集全为 0；短名逐个核对 |
| 判定的次序 | 编码宽高 1088 与 POC 位宽 13；POC 位宽 13 与 `MaxTrDepthInter` 2；`MaxTrDepthInter` 2 与 `PpsId` 64；`PpsId` 64 与 `SaoEnabled` 2 | 依次报 `CODED_SIZE`、`LOG2`、`FIXED`、`PPS_ID`（先判的） |
| 同一帧两条路径 | `venc_h265_build`（176×144、QP 30）与 `venc_h265_build_ext`（字段取前者读出的值；`Stream` 是前者的 `Stream` 加 `HeaderLen`，`StreamCap` 减 `HeaderLen`），IDR 与 P 各一帧 | 两张写表排序后逐条相同，只有 `0x02B4`、`0x02B8`（码流的下界与读起点）各差参数集长度 70：外部参数集入口的码流从参数集之后开始；P 帧的参数集长度是 0，两张表逐条相同 |
| 全帧内的五帧 | 1920×1080、QP 30、POC 位宽 8：IDR（POC 0）、I（POC 1）、I（POC 2）、I 不作参考（POC 3）、I（POC 300） | 都通过；`0x3B0` 依次 19、21、21、21、21（I 帧 `CRA_NUT`）；`0x3CC` 与 `0x3D0` 全 0（参考集空）；`0x3C4` 的 POC 低位 0、1、2、3、44；不作参考的一帧当前帧作参考位 0；出参的片类型 2 |
| IDR 与 I 的写表 | 同一 POC（5）的 IDR 帧与 I 帧 | 只有 `0x3B0` 不同，其余 1418 条逐条相同 |
| 改前的写表 | 五帧 IDR 与 P（1920×1080 与 320×240、不作参考的 P、POC 300 参考 299）经外部参数集入口 | 整张写表的 FNV-1a 64 摘要与补非 IDR 帧内帧之前的库计算的值逐个相同 |
| 每帧入参的拒绝 | 帧类型 3（三种帧类型之外）；IDR 的 `NonRef` 1；QP 52；`PsOut` 为空；外部参数集的 `MaxTrDepthInter` 2；`StreamCap` 4096（176×144 的最小值是 103,552） | `TYPE`、`TYPE`、`QP`、`INPUT`、`PS`（内层 `FIXED`）、通过，字段与取值 |
| 结果判定 | `0x02C` 9、`0x4000` 1000；没有完成位；错误位 `0x10` 与 `0x3F0`；`0x4000` 0；`0x4000` 等于容量加一与等于容量；`0x402C` 的 bit0；`Status`、`Out` 为空；`Out` 的 POC 模为 0 | 原因码与 `venc_h265_finish` 相同；通过时 `FrameBytes` 是 `0x4000` 的读数（1000、容量），出参的模、条数与片头字段不动 |

真实输入：参数集的字段来自 D3D12 规范第 6.0.1 节的期望值与 mesa 的 Media Foundation 配置（SAO 1、POC 位宽减 4 为 4、跨片滤波 1、片级色度 QP 偏移 1、参考表修改 0、强帧内平滑 0），编码宽高的三例取自宿主的两种对齐（按 64 对齐的 1088 与按 8 对齐的 1080）与真实尺寸 1918×1078。外部参数集入口本身还没有开发板实测：编码核第一次上电后由编码探针的 `venc_hevc_cqp`、`venc_hevc_cbr` 段反查，取到之前这一节的期望值只来自参考实现与规范。

## 命令

1. 编译五个单测程序（`<mesa 源码树>` 是 mesa 的源码目录，`<构建目录>` 是 x64 构建目录）：

   ```
   pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir <构建目录> -Target "venc_h265_test venc_h265_ps_test venc_h265_parse_test venc_h265_frame_test venc_ext_test"
   ```

2. 运行配置检查与布局的单测：

   ```
   & "<构建目录>\src\rockchip\venc\venc_h265_test.exe"
   ```

   结果：末行 `venc_h265_layout: all passed`，退出码 0。

3. 运行参数集的单测：

   ```
   & "<构建目录>\src\rockchip\venc\venc_h265_ps_test.exe"
   ```

   结果：末行 `venc_h265_ps: all passed`，退出码 0。

4. 运行读回测试：

   ```
   & "<构建目录>\src\rockchip\venc\venc_h265_parse_test.exe"
   ```

   结果：末行 `venc_h265_parse: all passed`，退出码 0。

5. 运行调优段的单测：

   ```
   & "<构建目录>\src\rockchip\venc\venc_h265_frame_test.exe"
   ```

   结果：末行 `venc_h265_frame: all passed`，退出码 0。

6. 运行外部参数集入口的单测：

   ```
   & "<构建目录>\src\rockchip\venc\venc_ext_test.exe"
   ```

   结果：末行 `venc_ext: all passed`，退出码 0。

7. 核对数值表与提交的文件相同（MPP 的源码根由脚本按仓库布局或环境变量 `ROCKCHIP_MPP` 找）：

   ```
   python -I <mesa 源码树>\src\rockchip\venc\venc_tables_import.py --check
   ```

   结果：`<文件>: identical to the content regenerated from MPP`，退出码 0。

## 当前结果

五个程序的末行（退出码都是 0）：

```
venc_h265_layout: all passed
venc_h265_ps: all passed
venc_h265_parse: all passed
venc_h265_frame: all passed
venc_ext: all passed
```

## 上板时要核对的项

本库没有可以单独上板的项。下面三条都没有可见画面。

### 码流可解

在 HEVC 每帧写表与编码探针的 HEVC 一项可用、编码核已在开发板上通过之后核对。

开发板上的前提：`Parameters\VideoEnable` = 1、`Parameters\VideoEnc` = 1、`HwSch` 为 0；`gpudiag state` 的输出有 `video_jobs_enc` 一行；以管理员运行。

1. 在开发板上编码并留下码流：

   ```
   vencprobe-arm64.exe -h265e -save <证据目录>
   ```

2. 把证据目录复制回电脑。
3. 在电脑上用 MF 的软件模式与电脑上每一块硬件适配器各解一次：

   ```
   mesa\tests\out\x64\vencprobe.exe -verify <复制回来的证据目录>
   ```

判据：每段解出的帧数与编出的相等，VPS、SPS、PPS 被解码器接受。尺寸至少覆盖 176×144、1920×1080 与 1918×1078（带裁剪窗）；4096×2304 一段的 level 6（`general_level_idc` 180）被解码器接受。

### 非 IDR 帧内帧的片头

本库为 HEVC 的 I 帧写 `CRA_NUT`（21），CRA 的片头要有 `no_output_of_prior_pics_flag`、`slice_pic_order_cnt_lsb` 与短期参考集（H.265 7.3.6.1），硬件按哪一个字段决定写不写这几项没有参考（[design.md](design.md)），由这一项在开发板上裁定。没有可见画面；前提与“码流可解”相同。

1. 开发板上：`vencprobe-arm64.exe -h265e -save <证据目录>`。判据：`TEST h265e_hevc_intra_352x288 PASS`、`TEST h265e_hevc_intra_352x288-syntax PASS`、`TEST h265e_hevc_intra_352x288-qp PASS`、`TEST h265e_hevc_intra_352x288-determinism PASS`，末行 `RESULT pass=<n> fail=0 exit=0`。`-syntax` 按规范逐项读每一帧的片头，核 NAL 类型、片类型、POC 低位、短期参考集的项数、片 QP 与片头末尾的 `byte_alignment()`，硬件多写或少写一项都判为失败。
2. 同一输出里四行 `INFO  h265e hevc_intra_352x288 frame <k> (<类型>): ...` 是片头的读数，期望：

   | 帧 | `nal_unit_type` | `no_output_of_prior_pics_flag` | `slice_type` | `slice_pic_order_cnt_lsb` | 短期参考集的项数 | `byte_alignment` |
   |---|---|---|---|---|---|---|
   | 0（IDR） | 19 | 0 | 2 | 0（片头没有这一项） | 0 | `ok` |
   | 1（I） | 21 | 0 | 2 | 1 | 0 | `ok` |
   | 2（I） | 21 | 0 | 2 | 2 | 0 | `ok` |
   | 3（P） | 1 | `absent` | 1 | 3 | 1 | `ok` |
3. 把证据目录复制回电脑，运行 `mesa\tests\out\x64\vencprobe.exe -verify <证据目录>`：每块硬件适配器的 `verify-hevc_intra_352x288-hw<k>` `PASS`（D3D11 的 HEVC 解码器解出四帧，PSNR 不低于 33 dB）。

判读：第 1 步 `-syntax` 失败、字段是 `slice.slice_pic_order_cnt_lsb`、`slice.short_term_ref_pic_set.num_pics`、`slice.slice_qp` 或 `slice.byte_alignment` 时，说明硬件为 CRA 省去了 POC 与参考集，或省去了 `no_output_of_prior_pics_flag`（硬件按片类型写片头）；这时本库不能用 `CRA_NUT`，要另行设计。

### 语法寄存器的接线

在 HEVC 每帧写表与编码探针的 HEVC 一项可用之后核对。在电脑上运行：

```
mesa\tests\out\x64\vencprobe.exe -dump
```

判据：HEVC 段里每帧写表的 `0x3B4` 是 `0x001C0001`、`0x3B8` 是 `0x00222D40`，与尺寸无关。`-dump` 是电脑上的离线写表，输出与设备无关；它核对的是每帧写表一层把 `VENC_H265_PS_REGS` 接进了写表，不是开发板上的硬件读数。

### 帧间预测与两遍相同

在电脑上的单测通过之后，随编码探针的 HEVC 一项上板核对。没有可见画面。

1. `vencprobe-arm64.exe -h265e -save <证据目录>`：六段的 `-determinism` 都通过；`hevc_1280x720-inter` 通过（每个 P 帧不超过 IDR 的 10%）。
2. `vencprobe-arm64.exe -h265e -fill 00 -save <目录 1>` 与 `-fill ff -save <目录 2>`：两次的码流逐字节相同。参考类缓冲（重建帧、缩略帧、同位运动矢量）在第一帧之前填成不同的字节，码流仍相同时说明 P 帧没有读到本序列没有写过的数据。
3. `vencprobe-arm64.exe -h265e -rc all`：`rc_h265_*` 的 `INFO` 行里库给的块数与探针算的块数相同（1920×1080 是 32400）。

### 能力位

编码核 0 的 `0x000` 的 `hevc_cap`（`vepu580_regs.h` 的 `VENC_580_ID_HEVC_CAP_*`，bit 9）应为 1，判据 `(id >> 9) & 1 == 1`。bit 9 的含义取自 MPP，这一条是它在开发板上的第一次核对。可以随下一次带编码核的上板同时读，读数有两条途径：

- `Parameters\VideoEnc` = 1 时，读 GPU 内核驱动的启动日志里的一行 `video: venc power-on chain done: hwid 0x<读数>, ...`，`hwid` 就是编码核的 `0x000`。
- 编码核没有上电时（`VideoEnc` 不为 1 或 2；编码核已由上电链上电时探测返回 `STATUS_DEVICE_BUSY`），在开发板上运行下面的命令（模式 1、1 次、单元 3 = 编码核 0），读输出里的一行 `venc0 id 0x<十六进制>`：

  ```
  pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 video probe 1 1 3
  ```

`gpudiag video probe` 的用法见[视频平台诊断的接口](../../platform/diagnostics/reference.md)。产品号的字段编号还没有开发板读数，诊断工具只输出原值。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.6 | `0x378` 写入粗搜索缓存与行缓冲宽度之后：编码探针 `-h265e` 五段两遍码流逐字节相同；`hevc_1280x720` 的 P 帧是 IDR 的 0.6%～1.3%（逐帧平移的噪声图样，运动搜索起作用）；探针给重建帧、缩略帧与同位运动矢量缓冲先填 0x00 或 0xFF，五段码流逐字节相同；码率结果的块数与探针按编码尺寸算的相同（1920×1080 为 32400） |
