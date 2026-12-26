# AV1 的测试

- 文档号：`VID-REG-AV1`。

本文件写 AV1 解码寄存器库的主机单测覆盖的项、当前结果、开发板验证的状态与浏览器播放的开发板判据。算式的依据见 [reference.md](reference.md)，设计理由见 [design.md](design.md)。

## 主机单测

七个可执行文件，只在 x64 注册，不需要设备（前四个共用测试头 `vcodec_av1_test.h`）：

| 程序 | 覆盖的项 |
|---|---|
| `vcodec_av1_test` | 寄存器字段的位与宽度（前后两半）、单元号 2 与格式号 17 的本地核对；缓冲布局的尺寸界、位深、tile 列数与行距；默认 CDF 的组装与四档；每参考帧 CDF 的 prepare 与 finish；胶片颗粒段；入口的写表、地址标志、码流补零、超时的固定值与覆盖值、每条拒绝规则（程序 `rkvcodec_av1`） |
| `vcodec_av1_state_test` | 表面表与跨帧推导；参考帧段（含帧内帧与缩放上限）；运动矢量投影段（程序 `rkvcodec_av1_state`） |
| `vcodec_av1_frame_test` | 序列与帧头参数段、tile 段、分段与环路滤波段、CDEF 与环路恢复段；错误恢复位与参考 6、7 的调整（程序 `rkvcodec_av1_frame`） |
| `vcodec_av1_gm_test` | 全局运动段；后处理器输出段（程序 `rkvcodec_av1_gm`） |
| `vcodec_av1_cdf_test` | 默认 CDF 表的布局与四档整表 CRC32、若干表首项；prepare 与 finish 在帧内与帧间、两种 `disable_frame_end_update_cdf`、默认 intrabc 组与源为空时的结果 |
| `vcodec_av1_fg_test` | 高斯序列、随机数、亮度与色度颗粒块、自回归滤波、三张 scaling LUT、颗粒缓冲的打包与寄存器；固定种子的若干样本与按规范手算相同 |
| `vcodec_av1_vectors_test` | 真实输入：`vdecprobe -dump -c` 的八段码流（共 36 个提交帧、42 项）逐帧重建库的输入，CDF 输入表、写表与出参逐字节相同；第一段关键帧与第一个帧间帧的参数段、地址段逐字段核对 |

### 入口的用例

- 写表覆盖单元 2 可写表的 218 个偏移，按偏移升序、每个偏移一条；带地址标志的恰是地址表中本帧用到的低半寄存器。帧内帧（KEY、INTRA_ONLY，且不是帧内块复制）17 条地址，帧间帧与帧内块复制 38 条，分段启用时加段图 1 条，`apply_grain` 为 1 时加颗粒 1 条。
- 码流：`StreamSize = align(StreamLength, 16)`，载荷长度写寄存器 6、补齐长度写 258；`StreamLength` 到 `StreamSize` 的字节清 0，补齐之后不动。
- 超时：`TimeoutThreshold` 为 0 时，1856×1088、1920×1088、2048×1152、4096×2304 四种尺寸的寄存器 318、319 都是 `0x8FFFFFFF`（周期数 `0xFFFFFFF`、覆盖位 bit31 为 1），期望值取自主线与 MPP 的 VDPU981（见 [reference.md](reference.md) 第 13.5 节）；`TimeoutThreshold` 给 1 时两个寄存器是 `0x80000001`，给 `0xFFFFFFFF` 时周期字段截成 `0x7FFFFFFF`、寄存器是 `0xFFFFFFFF`。
- 拒绝：输入、图像参数、tile 表、写表指针、表面表、码流指针为空；`seq_profile` 不是 0；`bitdepth` 不是 8 与 10；`mono_chrome`；`subsampling_x`、`subsampling_y` 不全为 1；`CurrPicTextureIndex` 无效；尺寸超范围；tile 控制项数与 `tiles.cols × tiles.rows` 不同或超过 128；`anchor_frame` 既不是 0 也不是 255；tile 越出码流、重叠或不按光栅次序；`superres_denom` 不在 8～16；后处理器行距与对齐高度不足；当前帧的三个地址为 0（`ADDR`）；码流容量不足；地址落在预留区或超过 32 位。
- 写表核对层的拒绝：预留区盖住解码器级块时第一条落进区内的地址条目是全局运动（偏移 `0x14C`），`vcodec_av1_build_ex` 的出错结构给出 `Reg` = `0x14C`、`SubCode` = `IOVA_RESV`；其它原因码下两项为 0。`vcodec_wtab_test` 另核对 `vcodec_wtab_vdpu981_writable` 给出的 218 条与 MPP 寄存器结构列出的表逐项相同、按偏移升序。
- 解码器级布局：352×288、tile 列 1 建解码器，同尺寸的关键帧与帧间帧的写表与不给布局时逐条相同；本帧的高 296、宽 368、位深 10、`tiles.cols` 2 各按 `DECODER` 拒绝并写出字段与取值；编码宽 60 按 `LAYOUT` 拒绝（`coded_width`）；640×480、tile 列 2 建解码器、送 352×288 的帧，五类行缓冲、tile 信息与 MC 同步的地址取解码器布局的偏移。
- 后处理器行距按放大宽核对：超分辨率帧（放大宽 352、分母 16、编码宽 176）的行距 192 在两条路径上都按 `LAYOUT` 拒绝，352 通过。
- primary ref 的表面 `Valid` 为 0 时出参用默认 CDF；槽号 8、纹理号 `0xFF`、`primary_ref_frame` 为 7 时同样。
- 段图：分段启用、primary ref 与本帧同为 352×288 时寄存器 81 是该表面的 mv 区、`use_temporal3_mvs` 为 1；primary ref 的 MI 网格是 44 × 36（176×144）时寄存器 81 指向全 0 段图区并标地址标志，该区整块为 0、区外不动，`use_temporal3_mvs` 为 0。
- 错误恢复位：帧间帧 `primary_ref_frame` 为 7、`use_ref_frame_mvs` 为 1 时写 0，时间运动矢量位为 1；`use_ref_frame_mvs` 为 0 时写 1；SWITCH 帧与显示的关键帧恒为 1。
- 两处推不出真值的位（`test_error_resilient_and_ref_adj`）：错误恢复位按规范 5.9.2 能确定的三条与推断的那一条取（帧间帧 `primary_ref_frame` 为 7 时写 1、不是 7 时写 0），帧头段与分段段共用同一推导；参考 6、7 的环路滤波调整按主线的次序写进寄存器 49 的下半（`ref_deltas[6]` 在 bit0～6、`ref_deltas[7]` 在 bit7～13，6 写 7、7 写 −8 时整字 `0x00003C07`）。反向对照跑过：把这两处临时改成 MPP 的写法（参考 6、7 对调），`rkvcodec_av1`（这条用例现在在 `rkvcodec_av1_frame`）当场失败（`FAIL …: ref adj 6=120 7=0x7 word 0x000003F8`）。这两处曾各留一个只供 A/B 的环境变量（`RK_VDEC_AV1_ERRRES`、`RK_VDEC_AV1_QADJ` 与 `vcodec_av1_test_switch`），板上两段各解一次整段 MD5 与逐帧分面摘要完全没动，两个开关已删掉、库里不留只供测试的分支。

### 各段的用例（与本次规则有关的几条）

- 环路恢复：方式 2、1、3，单位 log2 6、7、8 写 1、2、3；亮度 64、`lr_uv_shift` 为 1（色度 log2 5）时色度两个平面写 0；使用恢复时 log2 为 0、9、4 各按 `LR_UNIT` 拒绝并写出平面，拒绝时 `Set` 不动；三个平面都不用恢复时单位都写 3，不看 log2。
- 超分辨率不缩放（关闭、分母 8、分母 0、17、255）：两个步长与两个反向步长都是 14，寄存器 51 为 `0x0003800E`、298 为 `0x000E000E`，初值 0。
- tile 的 `anchor_frame`：1 与 254 按 `ANCHOR` 拒绝，出错结构给出字段与取值；0 照常建表；255 照常建表并提交，取值按开发板实测的取值（1280×720、8 位、tile 列数上限 20、本帧 1 个 tile、码流 2241 字节，`anchor_frame` 255）。
- tile_size_bytes：用例按真实的组内布局在码流缓冲里写大小字段（组内最后一个 tile 前不写）。两个组各两个 tile、字段 4 字节写 4；同样布局、字段 2 字节（相邻间隙 0、5、0）写 2；一个组四个 tile、字段 1 字节写 1；每组一个 tile（码流里没有大小字段）写 4；最后一个 tile 前的字节偶然按 1 字节相符时按票数 2 比 1 写 2，平票时取较大的 2；字段与 `DataSize − 1` 不符时不计票、写 4；`DataSize` 300 时 1 字节放不下、不按 1 字节读；`Stream` 为空时以 `POINTER` 拒绝、字段 `stream`。开发板实测回归：Argon `test1115` 的码流前 6 字节 `00 C5 02 F9 B4 6B`、两个 tile（偏移 3、长 710；偏移 713、长 157）、码流 870 字节，写 2（`dec_tile_size_mag` = 1，与 MPP 相同）。
- 布局：解码器级块的总长含全 0 段图区（与 mv 区一样大，按 4 KiB 取整），紧接 MC 同步。

### 真实输入的用例

- `vcodec_av1_vectors_test` 按 `vcodec_av1_vectors_data.h` 重建表面表（十项各三个地址与一份 12,544 字节的 CDF 副本）、码流、DXVA 两结构、tile 表、解码器级块、每作业块与预留区，逐帧先调 `vcodec_av1_cdf_prepare` 再调 `vcodec_av1_build_ex`；CDF 输入表、整张写表与出参（primary ref、是否用默认 CDF、缺失参考、tile 数、`tile_size_bytes`、颗粒）与数据文件逐字节相同 [参考: mesa/src/rockchip/vcodec/vcodec_av1_vectors_test.c:625][参考: mesa/src/rockchip/vcodec/vcodec_av1_vectors_data.h:224]。dump 不解码，CDF 输出表按输入表原样填，再按 finish 的规则写回本帧表面的副本，与板上同一条路径。
- 八段向量共 36 个提交帧、42 项（6 个 `show_existing_frame` 项不提交）：66×66（2 帧）、196×196（2 帧）、CDF 更新（2 帧）、运动矢量投影（4 帧）、8 位胶片颗粒（11 帧）、10 位量化（2 帧）、10 位胶片颗粒（11 帧）、帧内块复制 1920×1080（2 帧）。假地址从 `0x20000000` 起按 4 KiB 排，开发板预留区 `[0x200000, 0x10200000)` 判通过。
- 入口的解码器级布局与 dump 相同：按这一段的最大尺寸、位深与 tile 列数算一份传入，解码器级块按它的大小分配。
- 第一段的第一个帧间帧 `primary_ref_frame` 为 7、`use_ref_frame_mvs` 为 1：寄存器 5 的错误恢复位为 0（`0x0005FF80`）。
- 第一段（`av1-1-b8-01-size-66x66`）的关键帧与第一个帧间帧另逐字段核对参数段与地址段（偏移、值、地址标记）：关键帧的 17 条地址与帧间帧的 38 条地址全部核对，参数段核对时钟门控、解码方式、宽高单位、帧头开关、码流长度、量化与量化矩阵、块尺寸与补零、环路恢复方式与单位、skip 参考、寄存器 50 与 56（写 0，与 MPP 的 HAL 对同一码流写出的值相同）、总线与对齐、超时；手算依据写在用例注释里 [参考: mesa/src/rockchip/vcodec/vcodec_av1_vectors_test.c:437][参考: mesa/src/rockchip/vcodec/vcodec_av1_vectors_test.c:531]。

### 当前结果

- `meson test`（x64）：`Ok: 152 Fail: 0 Skipped: 1`，其中 `rkvcodec_av1`、`rkvcodec_av1_cdf`、`rkvcodec_av1_fg` 与 `rkvcodec_av1_vectors` 都通过。
- `vcodec_av1_test.c` 拆成四个程序以后，d12-x64 构建目录上 `-Suites rkvcodec` 为 `Ok: 25`、`Fail: 0`，新增的 `rkvcodec_av1_state`、`rkvcodec_av1_frame`、`rkvcodec_av1_gm` 都通过。
- `vcodec_av1_vectors_test` 输出 `vectors: 8 segments, 36 frames, 42 items` 与 `vcodec_av1_vectors: all passed`。
- H.264、VP9 与 HEVC 的单测条数与结果与加入 AV1 之前相同。

## 开发板

D3D11 一侧的 AV1 解码已在开发板上通过：解码探针的 `dec_av1_array`、`dec_av1_separate`、`dec_av1_10bit`、`dec_av1_counters` 四项 PASS，八段向量的显示帧与参照 MD5 逐帧相同，隐藏帧各提交一次解码、`show_existing_frame` 不提交（开发板实测）。浏览器播放的判据见下文"浏览器播放（Edge）"。寄存器规则里要专门的码流或专门的做法才能单独核对的五项，各由下表最后一列判：

| 项 | 做法 | 判据 | 由谁判 |
|---|---|---|---|
| 色度环路恢复单位 32 | 一段亮度单位 64、`lr_uv_shift` 为 1 的码流逐帧解码 | 输出与参考解码的 MD5 相同 | 切片 `argon-regs`：Argon 的 `test656` |
| 尺寸不同的 primary ref 的段图 | 一段中途变分辨率且启用分段的码流 | 输出与参考的 MD5 相同，页错误 0 | 切片 `argon-regs`：Argon 的 `test219` |
| 错误恢复位的推断 | 帧间帧 `primary_ref_frame` 为 7、`use_ref_frame_mvs` 为 1 的码流，错误恢复位分别写 0 与写 1 各解码一次 | 比较两次的输出 MD5，写 0 的一次与参考相同 | 切片 `errres` |
| 多个 tile 组 | 一段多个 tile 组的码流 | 输出与 libaom 参考相同；同时说明硬件是否读 `dec_tile_size_mag` | 切片 `VID-TEST-CONF:argon-smoke`：libaom 的 `av1-1-b8-22-svc-L1T2` 与 `-L2T2` 首帧 3 个 tile 组，两段都要 `pass`（整段与逐帧 MD5 与上游相同） |
| 本帧大于建解码器时的尺寸 | 用 352×288 建解码器、送 640×360 的帧 | 入口按 `DECODER` 拒绝、写出字段与取值，没有提交、没有页错误 | 主机单测（下文） |
| 参考缩放开关的两种写法（寄存器 5 的 bit0） | 同一段有参考缩放的码流（Argon `test219`，193×564、10 位、解 9 帧）与一段七个参考都不缩放的码流各解两次：一次按主线的「按实际缩放写」，一次按 MPP 的「恒写 1」 | 两种写法的输出帧数相同、逐帧 MD5 都与上游套件定义相同；有一处不同时记下第几帧、哪一位（寄存器 5 的 bit0）与差在哪一帧，据此改库的写法 | 已判（12-14）：写 0 的包 `30.26.1213.1932` 与写 1 的包 `30.26.1214.613` 两段的逐帧分面 MD5 一一相同（`test656` 六帧、`test219` 五帧），这一位对这两段的输出没有影响；库保留与 MPP 相同的恒写 1，两段的不符另有原因（见本目录 `board-checks.psd1` 的 `argon-regs` 切片与[写表对照](reference.md)） |
| 单色序列（`mono_chrome=1`，寄存器 7 的 bit30） | 库里放开 `mono_chrome` 的拒绝、寄存器 7 的 bit30 写 1，用 `av1-1-b10-24-monochrome`（libaom 单色 10 位）解一遍 | 亮度面逐帧 MD5 与套件的逐帧清单相同、没有 E 级日志与超时恢复；色度面按寄存器 322 的输出格式判，不参与比较 | 待开发板实测 |
| 两处推不出真值的位：帧间帧的错误恢复位（寄存器 5 的 bit2）与参考 6、7 的环路滤波调整的次序（寄存器 49 的 `0x0C4`） | 两处都按规范与主线取：错误恢复位按 5.9.2 能确定的三条与推断的那一条（帧间帧 `primary_ref_frame` 为 7 时写 1），参考 6、7 按主线的次序写（`ref_deltas[6]` 在 bit0～6）。这两处曾各留一个只供 A/B 的环境变量 | 整段 MD5 回到上游套件定义的 `result`；改这两处里的任一处都要看这一条 | 已判（12-14）：两处各解一次两段，整段 MD5 仍是 `6755db21…`（test219）与 `c2b204ec…`（test656），每帧 `default-moved=no`，两处都不决定这两段的输出；开关已删，取值留在推断与主线的那一支，`test_error_resilient_and_ref_adj` 锁住它 |

`argon-regs` 一片的两段码流由写表扫描挑出：在 Argon 的 CORE 套件里对扫描为 `ok` 的段跑 `vdecprobe -scan -av1 -file <段> -obu annexb -regs -mem`，`test656`（72×300、10 位、6 帧）有两帧寄存器 19（`0x04C`）的 U 或 V 单位写 0（32 像素）而寄存器 18（`0x048`）同一平面的方式不为 0；`test219`（193×564、10 位、解 9 帧输出 5 帧）有两帧寄存器 81（`0x144`）的段图读地址落在解码器级块的全 0 段图区（primary ref 的 MI 网格与本帧不同，[reference.md](reference.md) 7.2 节）。两段都没有局部扭曲（寄存器 5 的 bit18 为 0），避开[一致性码流测试](../../testing/conformance/testing.md)"开发板短判据（Argon）"一节登记的两种扭曲偏差；`test219` 有参考缩放，若它的全局运动落在缩放的参考上，整段 MD5 不符时先按那一节的偏差判读。库现在对参考缩放直通 wmtype 与 wmmat（曾有的恒等覆写已回退），不再把这类参考改写成方式 0。名单是 `tools/board/vconf-av1-regs.txt`，上板之前在生成驱动包的工作树里生成上传件：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ..\ext-src -Names tools\board\vconf-av1-regs.txt -PackTo tmp\vconf\vconf-av1-regs
python -I tools\vconf\zip-vconf-suite.py --suite tmp\vconf\vconf-av1-regs --out mesa\tests\out\vconf\vconf-av1-regs.zip
```

末行分别是 `NEW-VCONF-SUITE: OK suites=1 entries=2 missing=0 ambiguous=0 nomd5=0 framemd5=0` 与 `ZIP-VCONF: OK files=7 …`。切片的判据：包里的探针扫描两段，`test656` 至少一帧 `lr-uv32`、`test219` 至少一帧 `segmap-zero`（这一包的库对这两段确实写出了被测的规则）；`run-vconf.ps1` 解码方式末行 `ran=2 … pass=2 fail=0`，两段的输出帧数等于扫描的 `output=`、整段 MD5 等于上游套件定义（`AV1-ARGON-PROFILE0-CORE-ANNEX-B.json`）的 `result`；内核日志没有 E 级行、页错误与超时恢复。

`errres` 一片先按库的写法运行 `vdecprobe -av1`（八段每帧与向量头的参照 MD5 相同，即写 0 的一次与参考相同），再运行 `vdecprobe -av1 -av1exp errres1`：探针在提交之前把这类帧的错误恢复位改成 1，每改一帧写一行 `exp: error_resilient 0 -> 1`（[解码探针的参考](../../testing/vdecprobe/reference.md)）。判据是第一次末行 `fail=0`、内核日志干净，第二次至少改了第一段 `av1-1-b8-01-size-66x66` 的那一帧；第二次各帧的 `TEST` 行、末行与内核日志只作记录：`FAIL` 说明硬件读这一位、输出不同，`PASS` 说明不受影响。库按规范 5.9.2 写 0 是必然的结论，这一片只取硬件见到推断错的组合时的读数，不改库的写法。

`argon-regs` 一片的判据只有整段 MD5（`run` 一步的末行与两段各一条 `ROW`，期望值是上游套件定义的两个 `result`），`frames` 一步只取逐帧分面摘要、用来整段不符时在本机上找首个不符的输出帧。两处推不出真值的位（错误恢复位、参考 6、7 的调整次序）曾在这片上加一个 `ab` 一步，各用一个只供测试的环境变量在板上比一次：两段的整段 MD5 与缺省逐字相同，每帧 `default-moved=no`，两处都不决定这两段的输出，所以这一步与库里那两个环境变量（`RK_VDEC_AV1_ERRRES`、`RK_VDEC_AV1_QADJ` 与 `vcodec_av1_test_switch`）一并删掉，取值留在推断与主线的那一支。`lib` 一步另取缓冲线的逐帧读数：探针对每个提交帧多打一行 `DUMP <段> frame <号>: buffers: …`，切片把它转成 `BUF <段> frame=<号>: buffers: …`，含 CDF 的来源（默认表还是 primary ref 那一帧的副本、那个副本的纹理号、primary ref 的参考名与槽号）、`refs=` 本帧的参考帧数（寄存器 4 的 bit0～3，帧内帧为 0，帧内块复制帧按库写 1）、两张 CDF 表与段图的地址、运动场（colmv）的写回地址、七个参考的读取地址、本库表面表里这七个参考自己的 mv 区地址（写表应与它逐项相同）、三组投影的开关字与寄存器 9。这一行只作读数、不进判据：用它核"由哪一帧写回、由哪一帧读取、地址对不对得上槽位"。帧内帧也有一行（七个参考填的是当前帧），所以那一行里参考自己的 mv 区地址与写表不同、`refs=0`，两处一起看就不必靠人记这一条。

本帧大于建解码器时的尺寸不上开发板：拒绝发生在寄存器库的入口、提交之前，开发板上能看到的只有"没有作业"。`vcodec_av1_test`（`rkvcodec_av1`，判据汇总表的 `unit` 一行）用 352×288 的解码器级布局逐项核对高、宽、位深与 tile 列数超出时按 `VCODEC_AV1_BUILD_REJ_DECODER` 拒绝并写出字段与取值；用户态驱动把建解码器时的布局交给库，由 D3D 用户态驱动的 `D3D9VideoState_test` 核对。

`dec_tile_size_mag` 一项的开发板实测：一组两个 tile 的 Argon 帧（`test1115`，帧头 `tile_size_bytes` 为 2）写 4 与写 2 时输出逐字节相同，硬件按 tile 信息块取 tile 的起止 [推断]。

这几条规则在主机上另由单测核对：库的写表由 `vcodec_av1_vectors_test` 逐字节核对，内核的作业校验由 `VID-ENG-VALID` 用同一段的两帧写表核对（见[作业校验的测试](../../engine/validation/testing.md)）。

### 浏览器播放（Edge）

切片 `VID-REG-AV1:edge-av1web`（同目录 `board-checks.psd1`）：Edge 在控制台用户的会话 1 里把四段合成 AV1 片源各放一遍，经 Chromium 的 `D3D11VideoDecoder` 走本驱动的 D3D11 视频接口到 VDPU981。判定全部取读数，不靠看屏；整项在深灰盖板下运行，浏览器的窗口不出现在屏上，不需要有人在场，也不需要遮挡 Linkr 画面，开发板空闲时即可运行。

#### 片源

由 `tools/board/vid-av1web.py` 用本机 FFmpeg 的 libaom-av1（v3.15.3）生成，产物不入库：四段 `.mp4` 与清单 `av1web-manifest.txt` 在 `mesa/tests/out/vidapps/av1web/`，连同运行器、播放页与盖板脚本打成 `mesa/tests/out/vidapps/av1web.zip`。每段 10 秒、30 帧每秒、300 帧，AV1 Main（`seq_profile` 0），关键帧间隔 150 帧（第 0、150 帧），编码器的缺省分层带隐藏帧与 `show_existing_frame`。

| 文件 | 尺寸 | 位深 | 胶片颗粒 | tile | `seq_level_idx` | 显示帧 | 要解码的帧（隐藏帧） | 字节数 |
|---|---|---|---|---|---|---|---|---|
| `av1web-720p-8bit.mp4` | 1280×720 | 8 | 无 | 1×1 | 5 | 300 | 310（144） | 22,855 |
| `av1web-1080p-8bit-grain.mp4` | 1920×1080 | 8 | 有 | 2×1 | 8 | 300 | 310（144） | 42,845 |
| `av1web-720p-10bit-grain.mp4` | 1280×720 | 10 | 有 | 1×1 | 5 | 300 | 310（144） | 31,000 |
| `av1web-1080p-10bit.mp4` | 1920×1080 | 10 | 无 | 2×1 | 8 | 300 | 310（144） | 26,441 |

- 帧数取自码流头：FFmpeg 的 `trace_headers` 逐个帧头数 `show_existing_frame` 为 0 的帧（要解码，每帧一个硬件作业）与显示的帧（`show_frame` 为 1 的帧加 `show_existing_frame` 为 1 的帧，134 个）。`ffprobe -count_frames` 与 libdav1d 解码都是 300 帧，时长 10.000 秒。字节数与 SHA-256 写在清单里，重新生成时以清单为准。
- 为什么取这四段：本驱动按位深输出 NV12（8 位）与 P010（10 位）；胶片颗粒由后处理器施加，颗粒块与 scaling LUT 是单独的一段（[reference.md](reference.md) 第 12 节）；解码器级的行缓冲按最大尺寸、位深与 tile 列数分配，1080p 两列 tile 是网页 1080p 片源的常见写法。三个因素各取两档，每档各出现两次，任一段失败时可以从另外三段的结果分辨是哪个因素。
- 画面（防闪烁规则见[测试画面的防闪烁规则](../../../testing/display-safety.md)）：深灰的余弦渐变背景（亮度 40～96，8 位刻度，只有灰色），每帧向左平移宽度的 1/300，300 帧首尾相接；一个 48×48、亮度 180 的灰色方块，水平每帧 4 像素、垂直每帧约 2.7 像素往返。两段带颗粒的亮度噪声不超过 ±8 级（8 位刻度）、均值接近 0。生成脚本用 libdav1d 解出全部帧逐像素核对：相邻两帧（含末帧接回首帧）亮度差超过 24 级的像素最多 738 个（上限 64×64 = 4,096），方块的外框 48×48，帧均值 66.5～68.4 级、相邻两帧之差不超过 0.26 级。读数与设计见[应用验证的设计](../../testing/apps/design.md)"AV1 网页片源"一节。

#### 步骤与判定

| 步骤 | 做什么 | 判定 | 门槛的出处 |
|---|---|---|---|
| 前提 | 不写开关、不重启 GPU 设备：AV1 按驱动缺省上电（`Parameters\VideoAv1` 没写时即上电，写成 0 才不上电）。切片带的 `Preflight` 在整批开始时读这一项，不是没写或 1 时四个切片都判 `INVALID` | 那一项的值写成 0、读不出或键不在，四个切片都不运行 | [注册表与诊断](../../../kmd/diagnostics/registry/reference.md) |
| `stage` | 上传 `av1web.zip`，展开到 `C:\rock5t\tmp\vidapps-av1web\`，打印每个文件的字节数与 SHA-256、清单原文 | `STAGE DONE <n> file(s)` 一行 | — |
| 四段各一步 | `vid-apps.ps1 run edge-av1web-<片源>`：开盖板，等盖板已在屏上才启动 Edge，页面只放一遍片源 | 末行 `APP <项> RESULT pass`：页面帧数等于清单的 `shown`（300）；`gpudiag state` 的 `video_jobs_av1` `done` 增量等于清单的 `coded`（310）；各段 `fail`、`timeout`、`reset`、`fault` 增量为 0；CDP 报的解码器名不是软件解码器 | 帧数与作业数取自片源的码流头（上一节）；其余同[应用验证](../../testing/apps/testing.md)"判据" |
| 同上 | 同一步期间的内核日志 | 没有 `E` 级行，没有页错误与超时恢复事件（`klog-clean`） | 判据库的通用规则 |
| 同上 | 运行器在浏览器结束之后撤盖板 | 有 `COVER-REMOVED <项>` 一行 | — |
| `device` | 读 GPU 设备的问题码与状态 | 问题码 0、状态 `OK`（没有设备移除） | — |
| `snap` | Linkr 截一张图 | 只记录（应是桌面，没有残留的盖板或浏览器） | — |

- 只记读数、不判定的：每段的 `jobs:` 各行（计数增量）、`cdp:` 一行（解码器名、`kIsPlatformVideoDecoder`）与 `cdp sysinfo:` 一行（Edge 报的视频解码能力表）。
- 作业数要求相等而不是"不少于"：页面只放一遍、不循环，播放器既不跳转也不重放，要解码的帧各解一次。少了说明有帧没有走硬件，多了说明有帧重复提交，两者都要查。`show_existing_frame` 只显示已解出的帧、不提交解码，D3D11 一侧的开发板实测与此相同；Chromium 一侧照此处理 [推断]。

#### 运行

1. 电脑上（`rk3588gpu-win` 目录）生成或核对片源并打包：`python -I tools/board/vid-av1web.py`。片源已在时只核对、重写清单并重新打包；运行器、播放页或盖板脚本改过之后要再运行一次。末行 `AV1WEB PASS 4 clip(s), zip <路径> <字节数> bytes`。
2. 板上要有：已装的驱动包（`gpudiag.ps1` 在包根），控制台用户已登录。片源、页面、运行器与盖板脚本由 `stage` 一步上传，不必事先放。
3. 运行：`pwsh -NoProfile -File tools/ci/board-run.ps1 -Run -Module VID-REG-AV1:edge-av1web`（`Upload` 相对的目录是缺省的 `mesa\tests\out`；运行器用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。只看计划：`pwsh -NoProfile -File tools/ci/board-run.ps1 -List -Module VID-REG-AV1:edge-av1web`。

#### 关沙箱的诊断项

切片 `VID-REG-AV1:edge-av1web-nosb` 用 720p 8 位一段片源，以 `--disable-gpu-sandbox` 再放一遍，画面与判定同上。

- 用途：沙箱里的 GPU 进程写不出用户态驱动日志（`C:\rock5t\tmp\d3d10umd-<pid>.log`）。上一切片失败时，用这一项取驱动一侧的原文。
- 运行器把命中的日志复制进它在板上的输出目录 `C:\rock5t\tmp\vidapps-av1web\out\edge-av1web-720p-8bit-nosb-<时间>\`。

#### 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-04 | 30.0.1204.629 | 不通过：四段片源与关沙箱一项都是页面 `media_error_3`，AV1 作业增量 0。用户态驱动日志第一帧 `EndFrame FAIL … field=tile.anchor_frame value=255 code=TILE`：Edge 按 DXVA 规定给非大尺度 tile 写 255，寄存器库把非 0 当大尺度 tile 拒绝。之后 D3D11 设备被移除（`0x887A0020`），GPU 进程重启 |
| 2026-12-05 | 30.0.1205.146 | 通过：切片 `VID-REG-AV1:edge-av1web` 四段片源各一行 `APP <项> RESULT pass frames=300 (want 300)`，每段 `video_jobs_av1 submit +310, ok +310, … fail +0, timeout +0, reset +0, reject +0, fault +0`，解码器 `D3D11VideoDecoder`；`VID-REG-AV1:direct` `RESULT pass=48 fail=0 exit=0`，`VID-REG-AV1:d3d11dec` 全部判据 PASS |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-REG-AV1[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

共用的 `vcodec_layout.*`、`vcodec_bits.h`、`vcodec_rbsp.h` 与写表规则写在[公共层](../common/testing.md)的表里，本表不重复：它们一改，公共层与用到它们的格式都要重跑，各自的读数由各自的表判。关沙箱的诊断项 `edge-av1web-nosb` 只在上一切片失败时取驱动日志，不进本表。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/vcodec/vcodec_av1*`、`mesa:src/rockchip/vcodec/vdpu981_regs.h`、`!mesa:src/rockchip/vcodec/*_test.c`、`!mesa:src/rockchip/vcodec/*_data.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkvcodec` | `^meson test 退出码 0（` |
| `direct` | 切片 | `VID-REG-AV1:direct` | — |
| `d3d11dec` | 切片 | `VID-REG-AV1:d3d11dec` | — |
| `edge-av1web` | 切片 | `VID-REG-AV1:edge-av1web` | — |
| `argon-regs` | 切片 | `VID-REG-AV1:argon-regs` | — |
| `errres` | 切片 | `VID-REG-AV1:errres` | — |
| `argon-smoke` | 切片 | `VID-TEST-CONF:argon-smoke` | — |

- `VID-REG-AV1:d3d11dec` 与 H.264、HEVC、VP9 的同名切片共用 `Share = 'vdec-d3d11dec'`，同批只运行一次 `vdecprobe -d3d11dec`（开发板实测 18.5 s，预算 30 s），各片只判本格式的项。
- `argon-regs`、`errres` 与 `argon-smoke` 判"开发板"一节表里的四项寄存器规则（色度恢复单位 32、尺寸不同的 primary ref 的段图、错误恢复位、多个 tile 组）；`argon-smoke` 是[一致性码流测试](../../testing/conformance/testing.md)的切片，它的十五段里 libaom 的两段可伸缩层码流一帧有 3 个 tile 组。第五项（本帧大于建解码器时的尺寸）由 `unit` 一行判。
