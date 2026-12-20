# 编码探针的输出格式

本文件写 vencprobe 输出各行的格式：`TEST`、`INFO`、`DUMP` 与 `RESULT` 的行形，各组每帧的输出行，两核组的参照、帧、`match` 与三项判定的行，`-save` 的三份文件与 `.md5` 的行格式，码率组的逐帧行、累计行与窗口行，`-fill` 的启动行与用法错，`-selftest` 两项 JPEG 的行与生成数据头的脚本，`-jpege` 的用例行，`-jpegemc` 的分段与计数行，`-jdump` 的写表打印行，以及 `-dump -c` 生成的数组。每个 `TEST` 名的含义与判读见 [testing.md](testing.md)，判据的道理见 [design.md](design.md)。

## 1. 公共行形

- `TEST <名字> PASS`、`TEST <名字> FAIL <说明>`、`TEST <名字> SKIP <原因>`：每项一行；失败说明与跳过原因只写在这两类行上。
- `INFO  <文本>`（`INFO` 后两个空格）：读数与判读线索，不参与判据。
- `DUMP <段> frame <帧号>: <内容>`：只在 `-dump`、`-rdump` 与 `-jdump`，`-dump` 与 `-rdump` 每帧的配置、参数集与写表条数（带 `-regs` 时另有逐条写表的 `entry` 行，见第 8 节；`-rdump` 的写表总是逐条打印，见第 17 节），`-jdump` 每段的条数行与逐条写表（见第 16 节）。
- `DUMPMAP <段>: block <块名> gpu=0x<基址> size=<字节>` 与 `DUMPMEM <段> frame <帧号>: table <表名> …`：解码探针的块图与私有表（[vdecprobe/reference.md](../vdecprobe/reference.md) 第 28 节），`-rdump` 用同样的行形打印 ROI 的两块配置块（见第 17 节）。
- `RESULT pass=<n> fail=<n> exit=<n>`：末行汇总；退出码 0 = 没有 `FAIL`，1 = 有 `FAIL`，64 = 用法错误（此时 `pass=0 fail=0`）。
- 每组之前一行 `INFO  group <开关>`（给出 `-rc` 时那一组的行是 `INFO  group -h264e -rc`，见第 10 节；给出 `-fill` 时是 `INFO  group -h265e fill 0x<字节>`，见第 11 节）；一次运行给出多组时按 `-selftest`、`-reject`、`-h264e`、`-h265e`、`-mcore`、`-mcorefault`、`-fault`、`-jpege`、`-jpegemc`、`-jdump`、`-verify`、`-dump`、`-rdump` 的固定次序都运行，全程只有一行 `RESULT`，计数是各组的合计。
- 用法错误（未知开关、带值开关缺值、`-save` 不带编码组、`-rc` 不带 `-h264e` 或 `-h265e`、`-rc` 与 `-save` 同给、`-rc` 的取值不认识、`-fill` 的取值不成立、`-fill` 不带 `-h265e` 或与 `-rc` 同给、`-c` 不带 `-dump`、`-regs` 不与 `-dump`、`-jdump` 之一同给或与它们之外的组同给、`-hw` 不带 `-verify`、`-verify` 的目录不存在）先写一行 `vencprobe: <原因>`，再打印用法，末行 `RESULT pass=0 fail=0 exit=64`。只给 `-save` 不给组时按缺省组运行（缺省组里有 `-h264e`），不报错。`-save` 不带 `-h264e`、`-h265e`、`-jpege` 或 `-jpegemc` 的一行是 `vencprobe: -save needs -h264e, -h265e, -jpege or -jpegemc`。`-regs` 单给、与 `-dump`、`-jdump` 之外的组同给，两种情形的一行都是 `vencprobe: -regs is only valid together with -dump or -jdump`；`-dump -regs`、`-dump -c -regs` 与 `-jdump -regs` 仍然可用。

## 2. `-selftest`

每段一行 `TEST selftest-<段名>`，段名取 `vdecprobe_vectors.h` 的 `baseline`、`main`、`high`、`main-b`。每帧一行：

```
INFO  selftest <段名>: frame <帧号> (poc <POC>) crc=0x<CRC32> want=0x<CRC32> md5=<32 位十六进制>
```

判据是帧数与逐帧 CRC32 与向量相同。系统没有 H.264 解码器时该段记 `SKIP`；`CoInitializeEx` 或 `MFStartup` 失败时四段各记 `FAIL`（一帧都没有解，不能报成功）。这一组另外写一行 `INFO  selftest: <阶段> failed hr=0x<代码>`。

HEVC 的两段 8 位向量也在这一组里，经每块硬件适配器的 D3D11 解码器解（不经 Media Foundation）：每段每一块支持 HEVC Main/NV12 的适配器一项 `TEST selftest_hevc_<段名>_<适配器序号>`，段名取 `vdecprobe_hevc_vectors.h` 的 `hevc-main-320x240` 与 `hevc-main-1280x720`，序号是 DXGI 枚举序号。10 位一段不做。每段每一块适配器写一行

```
INFO  selftest <段名>: adapter <序号> "<名字>": <帧数> frame(s), <宽>x<高> visible
```

每帧一行（比 H.264 的行少了 `md5`：HEVC 的逐帧摘要由 `-verify` 写）：

```
INFO  selftest <段名>: frame <帧号> (poc <POC>) crc=0x<CRC32> want=0x<CRC32>
```

判据是帧数与逐帧 CRC32 与向量相同（裁剪后的 Y 平面与 UV 平面依次算）。一块支持 HEVC Main/NV12 的适配器都没有时写一行 `TEST selftest_hevc SKIP <原因>`；某块适配器无法创建 HEVC 视频设备时报一行 `INFO  selftest: adapter <序号> "<名字>": <原因>` 且不参与。解码中途失败时该段该适配器记 `FAIL`，说明带适配器名、帧号、阶段与 `HRESULT` 或 `HPHE_ERR` 的字段与取值。HEVC 一段不依赖 Media Foundation：`MFStartup` 失败时四段 H.264 各记 `FAIL`，HEVC 两段仍然运行。

末尾两项 JPEG（`jpege-self-single`、`jpege-self-parts3`）同样不经 Media Foundation：库写的 JFIF 头（`venc_jpeg_header`）与生成脚本写在 `vencprobe_jpege_data.h` 里的头逐字节比较，熵编码段取数据头的数组依次接上（single 一段；parts3 三段，非末段以 RST 收尾），末段按"末段 EOI 由硬件写"的推断补 `FF D9`、再调 `venc_jpeg_trailer`（推断不成立、常量为 0 时由它补）。每项一行 `TEST`，通过时另写一行：

```
INFO  selftest jpege-self-<single|parts3>: bytes <字节数> psnr Y <值> Cb <值> Cr <值> (floor <下限> <下限> <下限>)
```

判据按次序取第一条不符，`FAIL` 行写出是哪一步、期望与实际：

1. 计划：136×72 是库的小图（`venc_jpeg_plan` 给一段）；parts3 的三段计划由探针手工改写，改写前先核段行数之和与宏块宽没有变（变了说明库的计划规则变了）。
2. 头长与逐字节：计划给的头长等于数据头的长度，库写的头逐字节等于数据头的头——不符时 `FAIL` 写第一处不同的偏移与两边的字节。
3. 标记结构（`VpjMarkers`）：宽高 136×72；single 期望 Rst 0、Dri 0、App0 1，parts3 期望 Rst 2、Dri 18、App0 0。
4. 解码（`VpjWicDecode`）：系统的 WIC JPEG 解码器解成 Y、Cb、Cr 三个平面（色度保持 4:2:0），每一步失败都写出步骤名与 `HRESULT`；返回的平面必须是亮度 136×72、色度 68×36。
5. PSNR：三个平面与源图样的参照平面逐平面比，不低于 `VpjFloor` 的下限（single 45.0、45.0、45.0，parts3 35.3、32.7、32.8）。

生成脚本 `mesa\tests\vencprobe\vencprobe_jpege_gen.py`（只用 Python 标准库）生成数据头：

```
python -I mesa\tests\vencprobe\vencprobe_jpege_gen.py [-o <输出>] [--check]
```

缺省输出是脚本同目录的 `vencprobe_jpege_data.h`；`--check` 只比较生成的内容与现有文件，相同返回 0、不同返回 1（与寄存器库的 `venc_jpeg_tables_import.py` 同一口径）。脚本内嵌 T.81 附录 K 的标准表与图 A.6 的 Z 字形次序，自检四个 DHT 段的 CRC32 与两个头的长度、CRC32（single 624 字节 0x4B9BC99D、parts3 616 字节 0x87A4F698），自检不过报错退出、不生成；熵编码段的读数（single 507 字节 0x40631269，parts3 三段 4706、4863、1868 字节，CRC32 0x6E828053、0x2828D3BC、0x70BD85EF）取自参考脚本 `jpege_task_ref.py` 第 8 节，生成结果与它不同（浮点舍入恰在 0.5 处的系数）时打印各段的长度、CRC32 与末 8 字节后继续生成——探针的 PSNR 判据不受影响。数据头不手改：改脚本或表之后重新生成。

## 3. `-reject`

每项一行 `TEST reject_<规则>` 与四行 `TEST enc_result_*`，另有一项 `TEST kmt_block`。每项之前一行：

```
INFO  <项名>: submit nt=0x<NTSTATUS> seq <用户序号> priv=<字节数> cmd_len=<字节数>; log: <字节数> byte(s) in <块数> read(s)[ (the expected line did not appear)]
INFO  <项名>: completion fence <n> reached in <ms> ms
```

`log:` 之后是本步从提交前的位置起读到的日志字节数与读到文本的 `0x801 GET_LOG` 次数（每次至多 64 KiB）。期望行没有出现时紧接着另写一行期望片段与读到的最后一行（压成一行 ASCII）：

```
INFO  <项名>: expected "<期望片段>"; last line read: <日志行>
```

没有出现期望行的项，`FAIL` 行写 `no log line with "<期望片段>" (docs/video/engine/validation/reference.md section 2)`；探针的日志汇总丢弃过早先的日志时，行尾另接 `; <字节数> byte(s) of earlier log were dropped from the probe's 2097152-byte log buffer, the line may have been among them`。`reject_format` 的期望片段是 `!= 0x100 / 0x101 (H.264/HEVC encoder)`。

通过时再写一行 `INFO`：按日志原文判的项写 `"<规则说明>; the log line was written now|written by an earlier submission of this process (one line per reason, per process and unit)"`；按计数判的项写 `"<规则说明>; no job start line and the encode reject counter <a> -> <b> (this reason code is written once per process and unit)"`。计数取 `0xE08 VIDEO_STATE` 编码段的 `EncReject`（引擎 2 各原因的合计），判据是本步恰好加一；`Reject` 字段只汇总解码引擎 0，编码上下文的拒绝不计在那里。

组首一行 `INFO  reject: Escape 0xE08 VIDEO_STATE (version <n>) encode section: nodes <n>, running <0|1>, submit <n>, ok <n>, start <n>, done <n>, fail <n>, timeout <n>, reset <n>, reject <n>, fault <n>, last 0x<读数>` 写编码段的十个字段。

`enc_result_*` 四行各写一行 `INFO`，带信封状态（`0x00000000` 为成功）、该笔的用户序号与栅栏号、判定、`ReadOk`、`0x02C`、`0x4000`、片数一类的读数；原因行在不在本步之内也写出来。

`INFO  reject: unit 3 has no "range" step ...` 说明原因码 6 在单元 3 没有用例（越过上界的偏移由可写区段规则拒绝）。分配建不起来时 `kmt_block` 记 `FAIL`，其余各项仍然运行（它们的提交都被拒，编码核一笔寄存器都不写）。

单元 6 的段接在 `enc_result_*` 之后（自行再建一次 JPEG 四核的设备层），21 项 `reject-u6-<规则>`（20 条规则加最后一项 `reject-u6-valid`）。写表由寄存器库对图样 A 640×480 NV12 Q90 出一份通过的，再按规则直接改（绕过库的本地核对），交给第一个核（优先 `VEPU121-0`）。这一段没有 `VpkStep` 的两行 `INFO`；判过的项各写一行：

```
INFO  <项名>: <规则说明>; the log line was written now|written by an earlier submission of this process (one line per reason, per process and unit)
INFO  <项名>: <规则说明>; no job start line and core <段号>'s reject counter <a> -> <b> (this reason code is written once per process and unit)
```

前一种按日志原文判（单元 6 的第一源：`reject-u6-format` 的期望片段是 `format 1024 != 0x402 (JPEG encoder)`，`reject-u6-unit` 是 `unit 3 != 6 (VEPU121)`，`reject-u6-count` 是 `count 385 > 384`，`reject-u6-range` 是 `> 0x2DC`，`reject-u6-align` 是 `not 4-byte aligned`，`reject-u6-dup` 是 `at entry `，`reject-u6-flags` 是 ` flags 0x2`，`reject-u6-not-address` 是 `is kernel-owned (not-address)`，`reject-u6-iova-resv` 是 `in reservation [`，`reject-u6-iova-hi` 是 `>= 0xFFE00000`）；后一种按该核 `VIDEO_STATE` 段的 `Reject` 恰好加一判（原因码 3 的整表核对十种，`reject-u6-enc-format`、`-mb-size`、`-no-start`、`-endian-test`、`-int-timeout`、`-int-off`、`-int-clear`、`-rst-rows`、`-rst-noslice`、`-slice-norst`；同一原因每个进程每个单元只写第一次，第一源已由 `reject-u6-format` 写掉）。两种支都要求提交返回成功、本步没有作业开始行（失败行写 `the job started (...)`）。`reject-u6-valid` 不改表，通过时另写一行 `INFO  reject-u6-valid: core <下标> bytes <字节数> time <毫秒> ms status 0x<读数>; the core still encodes after the refusals`。

组首与组末各读一次 `VIDEO_STATE`，只写 `INFO` 不判一项（判据在各行）：

```
INFO  reject-u6: VIDEO_STATE version <n> (<n> bytes), core <段号> before the group: start <n>, reject <n>
INFO  reject-u6: <被拒条数> refused submission(s) and one encode later, core <段号>: start +<增量>, reject +<增量>
```

期望 start 增量 1、reject 增量等于被拒的条数（20）。四段的字段读不到时组末一行写 `the per-core counters are not readable`，按计数判的项各记 `FAIL` 并写 `... is not readable, so this step has no evidence that the submission reached the driver`。没有 VEPU121 节点或设备层建不起来时 21 项各一行 `SKIP`，组首一行 `INFO  reject-u6: the device side is not available: ...`。

映射的行（命令缓冲、探测块与各组的数据缓冲共用，`<对象>` 是 `command buffer` 或块名；地址范围为 `0x0` 表示由系统选）：

```
INFO  kmt: <对象>: the mapping is queued: nt=0x00000103 va=0x<地址> paging_fence=<n> (later queued mappings are not written)
INFO  kmt: <对象>: D3DKMTMapGpuVirtualAddress(<页数> pages, min=0x<下界> max=0x<上界>) failed: nt=0x<NTSTATUS> va=0x<地址>
INFO  kmt: <对象>: the mapping did not finish (paging fence <n>, nt=0x<NTSTATUS> va=0x<地址>)
```

第一行是映射返回 `STATUS_PENDING` 时的读数，不是失败，每个进程只写第一次；第二行是失败；第三行是分页栅栏在 5 秒内没有到达（前面另有 `VpkPageFenceWait` 的一行写栅栏的当前值）。读日志的两行各在第一次出现时写一次：

```
INFO  kmt: the probe's log buffer (<字节数> bytes) is full; <字节数> byte(s) read before this step were dropped (written once)
```

第一行之后每次丢弃只丢放下新文本所需的最少整行（从最早的行起），丢掉的累计字节数写在 `-reject` 的 `FAIL` 行里（见上文）。

```
INFO  kmt: one step read more than <字节数> bytes of log; <字节数> byte(s) were not kept (written once)
```

没有适配器或没有编码节点时整组各写一行 `SKIP`（单元 3 的 21 项与单元 6 的 21 项），原因取自 `kmt:` 的 `INFO` 行；有编码节点而没有 VEPU121 节点时只有单元 6 的 21 项各写一行 `SKIP`。

## 4. `-h264e`

每段一行 `TEST h264e-<段名>`（整段编一遍），另有 `h264e-<段名>-decode`、`h264e-<段名>-qp`、`h264e-<段名>-determinism` 三项；`main_352x288` 另有 `h264e-main_352x288-drift`；图样 B 的两段（`main_352x288`、`high_1280x720`）另有 `h264e-<段名>-inter`。每帧两行 `INFO`：

```
INFO  h264e <段名> frame <帧号>: <宽>x<高> <IDR|P> qp <QP>, <字节数> byte(s) (<写表条数> entry(ies), <地址条数> address(es)); fence <栅栏号>, avg qp <平均 QP>, 0x02C 0x<读数>
INFO  h264e <段名> frame <帧号>: psnr y <值> u <值> v <值> dB (floor <下限>), md5 <32 位十六进制>
```

- 第 1 行在提交与结果判定之后写，行内的字节数是本帧码流的总长度（参数集长度加 `0x4000`）。
- 第 2 行在解码之后写，每个平面一个值；`floor` 是这一段图样与这一帧 QP 的下限（两位小数，图样 A 是 33.00、26.00、18.00 三档，图样 B 按量化步长算，QP 30 为 28.65、QP 26 为 32.67）；`md5` 是解码器裁剪后的 NV12 的 MD5。
- 平均 QP 是 `0x400C` 的 QP 和除以宏块数。
- 段尾另写一行 `INFO  h264e <段名>: the two passes are byte for byte the same (<字节数> byte(s), a different segment encoded in between)`。
- `main_352x288` 的漂移一项写 `INFO  h264e main_352x288: psnr y frame 30 <值> dB, frame 2 <值> dB, difference <值> dB`。
- `-save` 每段写一行 `INFO  save: <目录>\<段>.264, <目录>\<段>.yuv, <目录>\<段>.md5 (<字节数> byte(s) of stream, <帧数> frame(s))`。

`-decode` 的 `FAIL` 写帧号、三个 PSNR、下限与 QP：`frame <帧号>: psnr y <值> u <值> v <值> dB is below the <下限> dB floor of qp <QP>`。

`-determinism` 的 `FAIL` 写两遍的总字节数与第一处不同：

```
TEST h264e-<段名>-determinism FAIL  the second pass gives <第二遍字节数> byte(s), the first <第一遍字节数>, and they differ first at frame <帧号> (<第一遍该帧字节数> byte(s) in the first pass, <第二遍该帧字节数> in the second) at byte <帧内偏移> of that frame (a register of the write table was not covered by the library, or the engine kept a state)
```

帧内偏移从这一帧码流的起点算（IDR 帧的起点是参数集的第一个字节）；一遍是另一遍的前缀时取较短一遍的长度。HEVC 的 `-determinism` 同一写法。

`-inter` 的 `FAIL` 写第一个不满足的 P 帧、两者的字节数与比例（千分数向下截断）：

```
TEST h264e-<段名>-inter FAIL  frame <帧号>: the P frame has <P 帧字节数> byte(s), the IDR <IDR 字节数> (<x.x>%; a P frame of this moving pattern must be at most 1/10 of the IDR, so the motion search found no match)
```

没有编码节点时每段的四项、图样 B 两段的 `-inter` 与漂移一项各写 `SKIP`。系统没有 H.264 解码器时 `-decode` 与 `-qp` 按 `SKIP` 记（`-qp` 不需要解码器，仍然运行）。

## 5. `-h265e`

每段一行 `TEST h265e_<段名>`（整段编一遍），另有 `h265e_<段名>-syntax`、`h265e_<段名>-qp`、`h265e_<段名>-determinism` 三项；图样 B 的 `hevc_1280x720` 另有 `h265e_hevc_1280x720-inter`（判法与失败行同 `-h264e` 的 `-inter`）；`hevc_4096x2304` 另有 `h265e_level6`。给出 `-fill <字节>` 时，组的启动行写成 `INFO  group -h265e fill 0x<两位十六进制>`，不给时是 `INFO  group -h265e`。`TEST` 名是 `h265e_` 接段名，段名以 `hevc_` 开头（`hevc_176x144` 等，见 [design.md](design.md) 的 HEVC 段表），因此是 `h265e_hevc_176x144` 这样的写法。每帧一行 `INFO`：

```
INFO  h265e <段名> frame <帧号>: <宽>x<高> <IDR|P> qp <QP>, <字节数> byte(s) (<写表条数> entry(ies), <地址条数> address(es)); fence <栅栏号>, avg qp <平均 QP>, 0x02C 0x<读数>
```

- 字节数是本帧码流的总长度（参数集长度加 `0x4000`）。写表条数通过时是 1419（每个可写偏移一次），地址条数按段与帧类型变。
- 平均 QP 是 `0x400C` 的 QP 和除以一帧编码尺寸里的 8×8 块数（编码宽 / 8 × 编码高 / 8，1920×1080 为 32400）。
- 语法核对通过时另写一行 `INFO  h265e <段名>: the stream parses: <NAL 数> NAL(s), <片数> slice(s), <帧数> picture(s), level <level>, coded <宽>x<高>, conf win right <右> bottom <下>`。
- 段尾另写一行 `INFO  h265e <段名>: the two passes are byte for byte the same (<字节数> byte(s), a different segment encoded in between)`。
- `-save` 每段写一行 `INFO  save: <目录>\<段>.265, <目录>\<段>.yuv, <目录>\<段>.md5 (<字节数> byte(s) of stream, <帧数> frame(s))`。

`-syntax` 的 `FAIL` 在两处取值里不符时写帧号、字段名与期望值、读到的值（参数集、NAL 的次序与帧数不属于某一帧，只写字段名与两个值）；解析失败时写解析位置（`nal`、`sps`、`pps`、`slice`）、解析器码、字段名与取值。`-qp` 的 `FAIL` 写帧号、换算出的平均 QP、块数与设定的 QP。`h265e_level6` 的 `FAIL` 写读到的 `general_level_idc` 与期望的 `180`。

没有编码节点时每段的四项、`h265e_hevc_1280x720-inter` 与 `h265e_level6` 各写 `SKIP`（共 26 项），原因取自 `kmt:` 的 `INFO` 行。这一组不解码，因此没有 PSNR 与 MD5 的行：HEVC 码流的复核在电脑上用 `-verify` 做。

## 6. `-fault`

两组各一行 `TEST fault_badaddr`、`TEST fault_hwtimeout`。每项的行：

```
INFO  fault: bad address 0x<地址> is in the mapping range [0x<下界>, 0x<上界>) and has no mapping (0xE02 PT_WALK flags 0x<标志>, levels <级数>)
INFO  fault: the four stream registers 0x2B0..0x2BC point at 0x<地址> (+<字节数> byte(s) for the top), which 0xE02 says is not mapped
INFO  <项名>: submit nt=0x<NTSTATUS> seq <用户序号> priv=<字节数> cmd_len=<字节数>; log: <字节数> byte(s) in <块数> read(s)[ (the expected line did not appear)]
INFO  <项名>: completion fence <n> reached in <ms> ms
INFO  <项名>: fence <栅栏号>: verdict <判定>, ReadOk <0|1>, 0x02C 0x<读数>, 0x4000 <字节数> byte(s), 0x402C 0x<读数>
INFO  <项名>: the driver logged: video: venc page fault group <组> addr 0x<地址> write ... pid <进程号> ...
INFO  <项名>: log: video: venc engine reset (<原因>) done: ...
INFO  <项名>: the device, the encode context and the completion fence are new (...)
INFO  <项名>: a 176x144 Baseline frame encoded after the rebuild: <字节数> byte(s), <写表条数> entry(ies)
INFO  <项名>: the process is still running; the encoder was reset and a frame encoded after the rebuild
```

提交入口拒收没有映射的地址（原因码 12，`RKG_VID_REJ_IOVA_MAP`）时，页错误行与复位两行都不出现，换成：

```
INFO  fault_badaddr: the driver refused the submission at its submit check (reason 12, RKG_VID_REJ_IOVA_MAP): the address 0x<地址> has no mapping in this process's page table, so the encoder never read it and no page fault follows
```

拒绝行本身被日志环冲掉（`INFO  <项名>: submit ... log: ... (the expected line did not appear)` 在前）时另一行：

```
INFO  fault_badaddr: the refused line was not in this step and no page fault line appeared; the encode reject counter (VIDEO_STATE EncReject) went <n> -> <m> and the job was reported failed, so the submission was refused before execution (reason 12 among the counted reasons)
```

两样都读不到时这一项判失败，原因里写 `... and the submission was not refused either (EncReject <n> -> <m>, verdict <判定>, fence <栅栏号>, 0x02C 0x<读数>)`。

`fault_hwtimeout` 的第一行换成 `INFO  fault: the watchdog register 0x038 is 1: ...`；判定要求"超时"且 `0x02C` 的 bit8 置起。页错误一行与 `log: ... done` 一行换成下面几行（复位工作项一路才有 `done` 一行的说明）：

```
INFO  fault_hwtimeout: the driver logged: video: venc job <栅栏号> failed (timeout): pid <进程号>, 0x02c = 0x00000100, ...
INFO  fault_hwtimeout: reset counters (EncReset + Ve1Reset) <n> before the job, <n> after the next frame
INFO  fault_hwtimeout: the driver reset the encoder synchronously before it reported the failed job (fence <栅栏号>): ...
```

第二行在 `VIDEO_STATE` 读不到时写 `reset counters (EncReset + Ve1Reset) not readable before the job|after the next frame`。第三行是复位路的结论，走复位工作项时写 `the encoder was reset by the reset work item after the failed job (fence <栅栏号>): an "engine reset (...) done" line appeared`。判失败时 `TEST fault_hwtimeout FAIL` 的原因是下列之一：

| 原因 | 含义 |
|---|---|
| `no "video: venc job <栅栏号> failed (...)" line (or "video: venc1 job <栅栏号> failed") for this process appeared within 10000 ms: ...` | 驱动没有写这一帧的失败行 |
| `the encoder reset after the failed job (fence <栅栏号>) failed: an "engine reset (...) failed" line appeared` | 复位工作项失败，编码核停用 |
| `the encoder reset work item started after the failed job (fence <栅栏号>) but wrote no "engine reset (...) done" line within 10000 ms` | 复位工作项开始了而没有做完 |
| `Escape 0xE08 VIDEO_STATE was not readable before the failed job or after the next frame, ...` | 判不出有没有排复位工作项 |
| `the encoder reset counters (EncReset + Ve1Reset) went up by <n> after the failed job (fence <栅栏号>), but the log has no "engine reset (...)" line for it` | 计数说排过复位工作项，日志里却没有它的行（日志丢了行，或行首变了） |

没有编码节点时两项各写一行 `SKIP`。

单元 6 的段接在两项之后（自行再建一次 JPEG 四核的设备层），三组名字：`fault-u6-badaddr`、每个找到的核一项 `fault-u6-after-<k>`（只找到一个核时坏帧落它自己）与 `fault-u6-state`。坏帧是图样 A 640×480 NV12 Q90 的一帧，`0x134`（输出码流）改到一段 `0xE02` 核实没有映射的地址、`0x0D4`（容量）保持段的 `PartCap`。`fault-u6-badaddr` 的行：

```
INFO  fault: bad address 0x<地址> is in the mapping range [0x<下界>, 0x<上界>) and has no mapping (0xE02 PT_WALK flags 0x<标志>, levels <级数>)
INFO  fault-u6-badaddr: core <下标> fence <栅栏号>: verdict <判定>, ReadOk <0|1>, 0x1B4 0x<读数>, bs_bytes <字节数>, time <毫秒> ms
INFO  fault-u6-badaddr: the page fault line: <驱动日志行>
INFO  fault-u6-badaddr: the reset line: <驱动日志行>
```

判据：提交被受理、栅栏在上限内到点、结果不是完成（`fault-u6-badaddr` 的读数行），并且下列之一成立：这一核（行首 `video: jpe<段号> `）有页错误行——`... hit an IOMMU fault (`（行里没有进程号）或 `... ended by the hardware watchdog after a page fault`（行里带进程号），10000 ms 之内有 `video: jpe<段号> engine reset (...) done: ...`；或者提交入口拒收（原因码 12）——有 `INFO  fault-u6-badaddr: the driver refused the submission at its submit check (reason 12, RKG_VID_REJ_IOVA_MAP): 0x<地址> has no mapping ... so core <下标> never read it and no page fault follows`，没有页错误与复位；拒绝行被日志环冲掉时用 `INFO  fault-u6-badaddr: neither the refused line nor a page fault line is in this step; core <下标>'s reject counter (VIDEO_STATE) went <n> -> <m> ...` 认下。失败行写第一处不符。坏帧之后重建设备（页错误上报把出事的设备置为出错，拒收时没有上报、设备也照样重建），重建设备失败时 `fault-u6-after-<k>` 各一行 `SKIP` 并写原因；成功之后每个找到的核各编一帧图样 A 640×480 NV12 Q90，判据与行形同 `-jpege` 的用例（`INFO  fault-u6 fault-u6-after-<k>: core <下标> bytes ...`）。`fault-u6-state` 组前组后各读一次 `VIDEO_STATE`，每核一行读数：

```
INFO  fault-u6-state: core <下标> "<名字>" (segment <段号>): done +<增量>, fail +<增量>, timeout +<增量>, fault +<增量>, reset +<增量>, reject +<增量>
```

判肇事核按受理方式：单元页错误时 `Fault` 与 `Reset` 增量各为 1；提交侧拒收时 `Fault`、`Reset` 增量为 0、`Reject` 增量为 1（`VIDEO_STATE` 四段按核号各有 `Jpe<n>Reject`）。两种情形下其它核的 `Fail`、`Fault`、`Reset`、`Reject` 增量都为 0（按 32 位无符号相减）。

## 7. `-verify`

首行 `TEST verify-mf`（Media Foundation 起没起来）。每段一行 `TEST verify-<段名>-sw` 与每一块硬件适配器一行 `TEST verify-<段名>-hw<n>`；`-hw` 时另有一行 `TEST verify-hw`；没有本驱动适配器时末尾另有一行 `TEST verify-hw-decoders`。适配器的行：

```
INFO  verify: adapter <枚举序号> "<名字>" luid=0x<高>:0x<低> device=0x<设备号>[ (this driver)]: a D3D11 device with video support (hardware decode)
INFO  verify: adapter <枚举序号> "<名字>" is a software adapter: not used
INFO  verify: adapter <枚举序号> "<名字>" is this driver's: not used without -hw (it needs the H.264 switch on)
INFO  verify: adapter <枚举序号> "<名字>": D3D11CreateDevice with video support failed hr=0x<代码>: not used
```

没有用到任何硬件适配器时另写一行 `INFO  verify: no hardware adapter is used: only the software decoder runs on this machine`。每帧一行：

```
INFO  verify <段名> frame <帧号> <sw|hw<n>>: md5 <32 位十六进制>, psnr y <值> u <值> v <值> (recorded y <值> u <值> v <值>)
INFO  verify <段名> frame <帧号> <sw|hw<n>>: md5 <32 位十六进制>, psnr y <值> u <值> v <值> (floor <下限>: the record has no md5 and no psnr, the board did not decode)
```

第一行是记录里有板上解码结果时的写法，按记录比 MD5 与 PSNR。第二行是记录里没有（`md5` 是 32 个 `0`，或旧写法 `md5 ` 之后为空：开发板没有 MF 的 H.264 解码器）时的写法：按 `.yuv` 源图样算三个 PSNR，不低于这一段图样与这一帧 QP 的 `VpcPsnrFloor` 下限才算过，不足时 `FAIL` 写 `<sw|hw<n>>: frame <帧号> gives psnr y <值> u <值> v <值> at qp <QP>, the floor is <下限> on every plane`；硬件解码另写一行与软件解码的对照 `INFO  verify <段名> frame <帧号>: hw<n> md5 <32 位>, sw md5 <32 位> (the same|different)`，只记录、不作判据。

硬件模式每一拍另写一行 `INFO  verify <段名> frames <首帧>..<末帧> hw<n>: output texture BindFlags 0x<值> (D3D11_BIND_DECODER present: the frames were decoded on the adapter)`；输出纹理没有 `D3D11_BIND_DECODER` 时该段的 `-hw<n>` 记 `FAIL`，说明是 `an output texture has no D3D11_BIND_DECODER: the frame was not written by a hardware decoder on this device`。

没有本驱动适配器的机器在各段之后写每块适配器一行 `INFO  verify: adapter <n> "<名字>": <a> segment(s) decoded and matched, <b> not`，再写 `TEST verify-hw-decoders`：至少一块适配器的 `<a>` 不为 0、`<b>` 为 0 时 `PASS`，并写 `INFO  verify: <k> hardware decoder(s) decoded every segment`；否则 `FAIL`。

`.md5` 文件打不开、帧记录不是这个格式、三份文件的字节数对不上、解码器解出的帧数不等、MD5 或 PSNR 不符时，对应的 `TEST` 行写 `FAIL` 与第一处不符（帧号、两个 MD5 或两组 PSNR）。Media Foundation 无法启动时只有 `verify-mf` 记 `FAIL`，各段记 `SKIP`。

### 7.1 HEVC 的段

H.264 七段的各项之后接着判 HEVC 的六段（段名以 `hevc_` 开头，因此段名里的写法是 `verify-hevc_176x144-hw0`）。解码不用 Media Foundation，用每块硬件适配器的 D3D11 HEVC 解码器。

目录里一个 `.265` 都没有时 HEVC 部分不判，只写一行

```
INFO  verify: <目录> holds no file of the <段数> HEVC segment(s): the HEVC segments are not checked (they need -h265e -save <dir> on the board)
```

有一部分时，缺文件的段写一行 `TEST verify-<段名> FAIL  cannot open <缺的文件> for reading (run -h265e -save <dir> first)`（与 H.264 一支对缺文件的处理相同，写到第一份缺的文件为止）。有文件的段每块硬件适配器一项 `TEST verify-<段名>-hw<n>`；没有可用适配器时每段一行 `TEST verify-<段名> SKIP  <原因>`。每帧一行，两种写法：

```
INFO  verify <段名> frame <帧号> hw<n>: md5 <32 位十六进制>, psnr y <值> u <值> v <值> (floor <下限>: the record has no md5 and no psnr, -h265e -save does not decode)
INFO  verify <段名> frame <帧号> hw<n>: md5 <32 位十六进制>, psnr y <值> u <值> v <值> (recorded y <值> u <值> v <值>)
```

- 第一行是记录里没有解码结果时的写法：`.md5` 的 `md5` 是 32 个 `0`（`-h265e -save` 不解码）。此时不按记录比，改按 `.yuv` 源图样逐帧算三个 PSNR，与这一段图样、`.md5` 那一行 QP 的 `VpcPsnrFloor` 下限比；三个平面都不低于下限才算过。帧数必须相等。
- 第二行是记录里有 MD5 时的写法（早先解过码的目录），判据与 H.264 一支相同：逐帧 MD5 相同、三个 PSNR 相差不超过 0.01 dB。
- 记录里没有 MD5 时另写逐帧的跨适配器对照 `INFO  verify <段名> frame <帧号>: hw<n> md5 <32 位>, hw<m> md5 <32 位> (the same|different)`，只记录、不作判据。
- 适配器无法创建这一段的 HEVC 解码器（不支持 HEVC Main/NV12、无法创建这个尺寸的解码器、码流不是 8 位）时该段该适配器记 `SKIP`，说明带适配器名、阶段与返回值；解码中途失败记 `FAIL`，说明带适配器名、帧号、阶段与 `HRESULT` 或 `HPHE_ERR` 的字段与取值。

HEVC 的行只追加在 H.264 各段之后、`verify-hw-decoders` 之前，H.264 一支的行与判据不变。

## 8. `-dump` 与 `-dump -c`

每帧三行 `DUMP` 与一行 `TEST dump-<段名>-<帧号>`：

```
DUMP <段名> frame <帧号>: <宽>x<高> profile <profile> qp <QP> <IDR|P> pattern <A|B> stride <行距>; input <字节数>, stream <字节数>, recn <字节数>, thumb <字节数> byte(s)
DUMP <段名> frame <帧号>: sps <字节数> + pps <字节数> byte(s), level <level>, entropy <0|1>, transform_8x8 <0|1>, deblock present <0|1>, max refs <n>; slice qp <QP> deb p <偏移> a <偏移>, frame_num <n>, idr_pic_id <n>, poc_lsb <n>
DUMP <段名> frame <帧号>: entries <条数> addresses <条数>
```

带 `-regs` 时每帧在条数行之后逐条打印写表，次序与库交出的写表相同，序号 `<i>` 从 0 起：

```
DUMP <段名> frame <帧号>: entry <i> reg=0x<偏移> flags=0x<标志> value=0x<值>
```

`reg` 是三位以上的大写十六进制（单元 3 的偏移最大 `0x347C`，打印为四位），`flags` 四位、`value` 八位。H.264 每帧 1,341 行、HEVC 每帧 1,419 行，一次运行合计 164,508 行（H.264 99,234、HEVC 65,274）；同一帧里 `flags` 置 bit0 的行数等于条数行的 `addresses`。不带 `-regs` 时这些行不出现，其余各行与 `-dump -c` 的数组都不变。

HEVC 的六段跟在 H.264 的七段之后，同样是每帧三行 `DUMP` 与一行 `TEST dump-hevc_<尺寸>-<帧号>`，八块缓冲（七块与 H.264 相同，多两份同位运动矢量缓冲）、参数集三个（VPS、SPS、PPS）、另打印基础段的两个语法寄存器：

```
DUMP hevc_<尺寸> frame <帧号>: <宽>x<高> profile <profile> qp <QP> <IDR|P> pattern <A|B> stride <行距>; input <字节数>, stream <字节数>, recn <字节数>, thumb <字节数>, cmv <字节数> byte(s)
DUMP hevc_<尺寸> frame <帧号>: vps <字节数> + sps <字节数> + pps <字节数> byte(s), level <level>, poc <POC>, nal <NAL 类型>, slice type <片类型>, slice qp <QP>; coded <宽>x<高> conf win right <右> bottom <下>
DUMP hevc_<尺寸> frame <帧号>: entries <条数> addresses <条数>, 0x3B4 0x<读数>, 0x3B8 0x<读数>
```

HEVC 每帧那一项判四件事：写表条数是 1419（每个可写偏移一次）、地址条目数在 1～1419 之内、`0x3B4` = `0x001C0001`、`0x3B8` = `0x00222D40`；不符时先写一行 `INFO  dump: hevc_<尺寸> frame <帧号>: <字段> is <读数>, want <期望>`。六段共 46 帧，因此这一组两个格式合计 121 项：每帧一项（H.264 74 帧、HEVC 46 帧）加汇总一项。

末行之前一行汇总，H.264 的数字在前（措辞与只有 H.264 时相同），HEVC 的数字接在其后：

```
INFO  dump: <段数> segment(s), <帧数> frame(s), <写表条数> write-table entries and <地址条数> address entries in total; hevc <段数> segment(s), <帧数> frame(s), <写表条数> write-table entries and <地址条数> address entries
```

`-c` 时再写 `INFO  dump: wrote <文件>`。

`-dump -c` 的数组（每个 `static const` 一项）。HEVC 段不进 C 数组：这两份数据头是 H.264 写表的互证，由内核主机单测与寄存器库的 H.264 向量单测包含。

| 数组 | 内容 |
|---|---|
| `k_venc_dump_width`、`k_venc_dump_height`、`k_venc_dump_profile`、`k_venc_dump_qp`、`k_venc_dump_stride`、`k_venc_dump_stream_cap` | 首段两帧的配置与行距 |
| `k_venc_dump_resv_start`、`k_venc_dump_resv_size` | 交给库核对的预留区 |
| `k_venc_dump_frame_type`、`k_venc_dump_deblock` | 两帧的帧类型；去块号与两个偏移（都是 0） |
| `k_venc_dump_src`、`k_venc_dump_stream`、`k_venc_dump_recn`、`k_venc_dump_thumb` | 七块假地址（两张重建帧与两张缩略帧各一项） |
| `k_venc_dump_seq` | 两帧提交时的序列状态（`frame_num`、POC、`idr_pic_id`、重建帧号、`HaveIdr`） |
| `k_venc_dump_header_len`、`k_venc_dump_entries`、`k_venc_dump_addresses`、`k_venc_dump_level` | 参数集长度、写表条数、地址条数、level |
| `k_venc_dump_writable`、`k_venc_dump_writable_count`、`k_venc_dump_address_table` | 库的可写区段表（`{ 起点, 终点 }`）、区段覆盖的偏移数、地址表 |
| `k_venc_dump_spspps` | 两帧的参数集字节（128 字节一格，第一帧有内容） |
| `k_venc_dump_table` | 两帧的写表（16,400 字节各一份） |

文件开头的注释注明它由 `vencprobe -dump -c` 生成，消费者是寄存器库的向量单测与内核单测 `test/hosttest_core.c`。生成的文件入库两份：mesa 树的 `src/rockchip/venc/venc_h264_vectors_data.h` 与本仓库的 `mesa/tests/vencprobe/vencprobe_dump_data.h`。`mesa\tests\build-tests.ps1` 的 x64 档编完 `vencprobe` 之后运行一次 `vencprobe -dump -c out\x64\vencprobe_dump_data.h`（输出写进 `out\x64\vencprobe-dump-c.txt`），与两份逐字节比对（只把 CRLF 换成 LF），不同时构建失败，并写一行 `== vencprobe -dump -c：与入库的两份数据头逐字节相同`。

## 9. `-save` 的文件

`-save <目录>` 每段写三个文件，目录要先存在。码流文件的扩展名区分格式：H.264 段是 `.264`，HEVC 段是 `.265`（段名以 `hevc_` 开头，两种格式的段名不相撞）；`.yuv` 与 `.md5` 两种格式同名。与 `-jpege`、`-jpegemc` 一起用时每个通过的项写两个文件：`<名字>.jpg` 是拼好的码流（头 + 熵编码段 + 尾；`-jpegemc` 的大图是头加拼接后的各段），`<名字>.src` 是交给硬件的输入缓冲原样（按该输入格式的行距与平面偏移存放，长度见用例的布局）。

`<段>.264` 是整段码流：按帧拼接，IDR 帧的开头含 SPS 与 PPS，P 帧只有硬件写出的片。

`<段>.yuv` 是源图样：逐帧紧凑 NV12，亮度在前（宽 × 高），色度在后（宽 × 高/2，Cb、Cr 交织），行距等于宽。

`<段>.md5` 每帧一行，字段次序固定：

```
frame <帧号> <宽>x<高> <IDR|P> qp <QP> bytes <本帧字节数> avg_qp <平均 QP> psnr_y <值> psnr_u <值> psnr_v <值> md5 <32 位十六进制>
```

- `bytes` 是本帧码流的总长度（IDR 帧含参数集）。各行 `bytes` 累加等于 `.264`（HEVC 段是 `.265`）的长度，`-verify` 按它切出每帧与每一拍。
- `avg_qp` 与三个 PSNR 是 `-h264e` 在同一次运行里判过的读数；`md5` 是解码器裁剪后的 NV12 的 MD5。
- 没有板上解码结果的帧写成三个 PSNR `0.00`、`md5` 32 个 `0`，`avg_qp` 与 `bytes` 仍有实际读数：`-h265e` 不解码，每帧都这样写；`-h264e` 在系统没有 MF 的 H.264 解码器（或解码在这一帧之前停下）时这样写。这样的帧由电脑上的 `-verify` 按 PSNR 下限判。`-verify` 也接受旧写法（`md5 ` 之后为空），按同一种"没有板上解码结果"读回。
- 换尺寸的段（`edge`）在同一个文件里两种尺寸各占两行，`-verify` 按尺寸切两拍各解一次。

## 10. `-rc`

`-rc <配置>[,<配置>…]`（逗号分隔，也可以写 `all`）与 `-h264e` 或 `-h265e` 之一或两者同用：给出 `-rc` 时这两组不执行固定 QP 的段表，改为按每一种配置各编一段 270 帧（1920×1080、30 帧/秒、3 个 90 帧的码率窗口；GOP 60，第 0、60、120、180、240 帧是 IDR，其余 P；源图样 C）。配置名与它们的取值：

| 名字 | 模式 | 目标码率 | 峰值码率 | 缓冲 |
|---|---|---|---|---|
| `cbr1` | CBR | 1,000,000 bit/s | — | — |
| `cbr2` | CBR | 2,000,000 bit/s | — | — |
| `cbr4` | CBR | 4,000,000 bit/s | — | — |
| `vbr2p3` | 峰值受限 VBR | 2,000,000 bit/s | 3,000,000 bit/s | — |
| `ldvbr2` | 低延迟 VBR | — | 2,000,000 bit/s | 100 ms |

其余配置字段（帧率 30/1、GOP 60、1920×1080、起始 QP 自动、I 帧与 P 帧的宏块 QP 上下限都 10～51、I 帧比 P 帧低 2、低延迟以外的缓冲 0）取编码库序列用例的缺省配置。低延迟一档没有平均码率：它的 `target_bps` 交给库时填峰值 2,000,000（库要求不小于 1 kbit/s，并用它作 VBR 修正的基准），其余照 [design.md](design.md) 的配置表。

每帧一行（提交、护栏与库的判定通过之后写）：

```
INFO  rc <h264|h265> <配置> frame <帧号> type <I|P> qp <帧 QP> mbqp <下限>..<上限> target <目标位数> actual <实际位数> qpsum <QpSum> avgqp <x.xx> blocks <块数> lib_blocks <库给的块数>
```

- `qp`、`mbqp`、`target` 取码率控制给这一帧的决定（`VENC_RC_FRAME`）；`type` 是段表的帧类型。
- `actual` 是本帧码流的总长度乘 8（IDR 帧含参数集）；`qpsum` 是 `0x400C` 的 QP 和；`avgqp` 是 QP 和除以 `blocks`。
- `blocks` 是平均 QP 判据用的块数：H.264 是库给的宏块数 8160；HEVC 是探针按编码尺寸算的 8×8 块数 32400。`lib_blocks` 是库的码率结果（`venc_h264_rc_result` / `venc_h265_rc_result`）给的块数，只记录：H.264 两者相同，HEVC 两者不同说明库的块数口径与硬件的 QP 和不一致。
- 低延迟一档的 I 帧目标位数在这一行里，与[码率控制的测试](../../encode/rate-control/testing.md)里的 187,500 对照（只记录，不判）。

每份配置编完之后一行累计：

```
INFO  rc <h264|h265> <配置> total frames <帧数> bits <累计位数> kbps <x.x> target_kbps <x.x> err <±x.x>% qp <最小帧 QP>..<最大帧 QP> at_qpmin <帧数> at_qpmax <帧数>
```

- `kbps` = 累计位数 × 帧率 / 帧数 / 1000，一位小数、四舍五入（270 帧 30 帧/秒时是位数 / 9000）。
- `target_kbps` 是基准码率：CBR 与峰值受限 VBR 写目标码率，低延迟写峰值（这一档没有平均目标）。
- `err` = (累计位数 − 基准码率 × 帧数 / 帧率) × 1000 / 那个基准位数 的千分数，向零截断，按 `±x.x%` 打印；累计行的 `err` 只打印、不判（含冷启动的收敛过程）。
- `qp` 是全部帧的帧 QP 的最小值与最大值；`at_qpmin`、`at_qpmax` 是帧 QP 顶到本帧上下限的帧数（只记录，不判）。

累计行之后一行写最后一个码率窗口：

```
INFO  rc <h264|h265> <配置> window frames <首帧>..<末帧> bits <窗口位数> target <窗口目标位数> err <±x.x>%
```

- 窗口帧数是 `3 × FpsNum / FpsDen`（向下取整，30 帧/秒时 90），首帧是总帧数减窗口帧数（270 帧时是 `180..269`）；段比一个窗口短时取整段。
- `target` = 基准码率 × 窗口帧数 / 帧率（30 帧/秒、90 帧时是码率的 3 倍）；`err` 的算法同累计行。CBR 按这一行判，其余模式只打印。

每种配置一项 `TEST rc_<h264|h265>_<配置>`，判据按下列次序取第一条不符：

1. 码率配置被库拒绝：说明写原因码名与字段（`<字段> = <取值> (<原因码名>)`）。
2. 某帧的作业或库的判定失败：说明写帧号与第一处不符（与固定 QP 各组的说明同一口径）。
3. 某帧的平均 QP 越界：`QpMin × 块数 ≤ QpSum ≤ QpMax × 块数`，说明写帧号、`QpSum`、块数与上下限。
4. 按模式的码率判据：CBR 是最后一个窗口的 `|实际 − 目标| × 10 ≤ 目标`，说明写成 `the last rate window, frames <首帧>..<末帧>, holds <位数> bit(s) against a target of <位数> bit(s) (err <±x.x>%; the limit is +/-10%)`；峰值受限 VBR 是整段的 `实际 ≤ 峰值 × 帧数 / 帧率`（270 帧 30 帧/秒时 27,000,000 位）；低延迟先判每帧的目标位数不超过 `峰值 × 缓冲毫秒 / 1000`（200,000），再判实际位数超过它的帧之后一帧的帧 QP 更高（之后一帧是 IDR 时不判）。说明写帧号、读数与界。

没有编码节点时每份选中的配置一项 `TEST rc_<h264|h265>_<配置> SKIP <原因>`，原因取自 `kmt:` 的 `INFO` 行（与固定 QP 各组相同）。`-rc` 不带 `-h264e` 或 `-h265e`、`-rc` 与 `-save` 同给、`-rc` 的取值有不认识的项时按用法报错（退出码 64）；不认识的项连名字一起写在 `vencprobe: -rc <取值>: unknown configuration "<名字>"` 一行里。

## 11. `-fill`

`-fill <字节>` 只与 `-h265e` 一起用：两遍的每一段在第一帧之前把两份重建帧、两份缩略帧与两份同位运动矢量缓冲的数据区填成这个字节，启动行写 `INFO  group -h265e fill 0x<两位十六进制>`；不给时不填。取值是一到两位十六进制数字，不带 `0x`（`00`、`ff`、`A5` 都成立）。用法错（退出码 64）有两种，各写一行之后接用法文字：

```
vencprobe: -fill <原文>: not a byte in hexadecimal (00..ff, without 0x)
vencprobe: -fill needs -h265e without -rc (it fills the buffers of the fixed-QP HEVC segments)
```

前一行在取值不成立（例如 `1ff`、`zz`）或缺取值（原文写 `(missing)`）时写；后一行在没有 `-h265e`、或与 `-rc` 同给时写。

## 12. `-mcore`

一个进程两台设备（A、B，同一个适配器）、两个编码上下文各连续提交：一次运行先把先手的全部帧提交、再把后手的全部帧提交，最后才逐帧等结果。每段参照一项、每次运行每帧一项、每段 `match` 一项（两段各一项）、每次运行三项：

- `mcore-ref-<段名>`（`high_1280x720` 与 `high_1920x1080` 各一项）：这一段在 A 上单独编一遍，判定与 `-h264e` 的整段一项相同（每帧的提交、栅栏、结果环、护栏页与库的判定，另做逐帧语法核对）。
- `mcore-<运行号>-<A|B><帧号>`：这一次运行里这一路上下文的这一帧。判定是提交、栅栏、结果环、五块要写的分配的护栏页与库的判定；不核语法，也不逐帧读计数与日志行。
- `mcore-<运行号>-<A|B>-match`：这一段整段码流与 `mcore-ref-<段名>` 的参照逐字节相同。不同时的说明与 `-determinism` 同一写法（第一处不同的字节偏移与两边的字节）；长度不同时写两段的长度与相同的前缀长度。
- `mcore-<运行号>-errors`：八项错误计数的增量都为 0；另判本次运行的日志段里没有本进程的超时、页错误与编码核复位行，有那一行时说明写出这一行。
- `mcore-<运行号>-dispatch`：三条同时成立才算通过——`EncStart` 与 `Ve1Start` 的增量之和等于这次运行提交的作业数、两个增量都不小于 1、`EncMcPairStart` 的增量不小于 1。三条按上面的次序判，第一条不成立即停；说明写出不成立的那一条与两个核的增量（第一条另写提交的作业数）。
- `mcore-<运行号>-pair`：`EncMcPairStart` 的增量不小于 1；说明写这一项与两个核的增量。

每次运行两行 `INFO`：

```
INFO  mcore <运行号>: dispatch split enc0 +<增量> enc1 +<增量> (the per-engine split is decided at run time; before the change the expected split was +<a> +<b>)
INFO  mcore <运行号>: EncMcNodeInflightMax +<增量>, EncMcOrderHeld +<增量>, EncMcOrderHeldMax <取值>
```

第一行的两个增量是两个核各自分到的作业数，`<a>`、`<b>` 是计划给出的期望值；这一行只记录，不参与判定（两个核各自分到多少由驱动在运行时决定）。

提交结束时另写一行 `INFO`，给出准备与两段提交各用的帧数与时长（毫秒取一位小数，时刻取自 `QueryPerformanceCounter`）：

```
INFO  mcore <运行号>: prepared <a>+<b> frame(s) in <毫秒> ms; submitted the first context's <a> in <毫秒> ms, the second's <b> in <毫秒> ms
```

`<a>` 是先手的帧数、`<b>` 是后手的帧数（次序 AB 时先手是 A）；一帧准备或提交失败时这两个数是到失败那一帧为止的数。

组首一行 `INFO  mcore: VIDEO_STATE version <版本> (<字节数> bytes), EncNode <节点>, Ve1Node <节点>`；每段参照一行 `INFO  mcore: the reference of <段名> is <字节数> byte(s) in <帧数> frame(s)`；组末一行汇总两次运行两个核的启动数：

```
INFO  mcore: run 1 started +<n> job(s) on encoder core 0 and +<m> on core 1; run 2 +<n> and +<m>; the two runs +<n> and +<m>
```

一帧失败之后，这一路上下文余下的帧各写一行 `TEST mcore-<运行号>-<A|B><帧号> SKIP  the context stopped at frame <帧号>: <第一处不符>`；这一段的 `match` 记 `FAIL` 并写同一原因，三项仍然进行判定。分配或布局建不起来时这一路的帧同样记 `SKIP`，原因写那一条。

读 `VIDEO_STATE` 之后的前置判定：

- 版本不到 6 或长度不到 392 字节、或 `Ve1Node` 为 0：整组一行 `TEST mcore SKIP  <原因>`（分别写版本与长度，或写 `Ve1Node` 是 0、`VideoEnc1` 不是 1 或编码核 1 没有起来）；不编参照、不建第二台设备。
- `Ve1Node` 与 `EncNode` 不同：整组一行 `TEST mcore FAIL  <原因>`。
- 读不到 `VIDEO_STATE`（`0xE08`）：整组一行 `TEST mcore FAIL  Escape 0xE08 VIDEO_STATE could not be read: nt=<返回码> status <信封状态>`。

没有编码节点、或第二台设备建不起来时各项各写一行 `SKIP`，原因取自 `kmt:` 的 `INFO` 行（与 `-h264e` 相同）。

## 13. `-mcorefault`

一个进程两台设备、两个编码上下文，两次故障运行：A 的坏帧（四个码流地址指到一段 `0xE02` 核实没有映射的地址）第一次落编码核 0（`venc0`）、第二次落编码核 1（`venc1`），B 编 `high_1920x1080` 并在复位期间一直提交。坏帧的落核按分派规则安排：`venc0` 在两个核都空闲时先交坏帧；`venc1` 先只交 B 的第 0 帧（1920×1080），等编码核 0 的启动计数比交帧前多 1（紧循环读，不睡固定毫秒，上限 200 ms）再交坏帧，之后交 B 的第 1～9 帧。每一次运行判四项之前先按两个编码核的页错误计数判实际落核，落错时这一次运行的五项记 `SKIP` 并重做，最多 3 次。共 11 项：

- `mcorefault-ref`：B 的段在 A 上单独编一遍（单个上下文，全部在编码核 0 上），判据与 `-h264e` 的整段一项相同；整段码流留到两次运行比。
- `mcorefault-<venc0|venc1>-bad`：坏帧提交被受理、栅栏在时限内到点、结果不是"完成"、这一步的日志里有核 X 的带本进程号的页错误行与复位完成行。
- `mcorefault-<venc0|venc1>-other`：B 至少编了一帧、每帧都通过、每一遍与参照逐字节相同、B 的提交没有回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`。某一遍不同的说明与 `-determinism` 同一写法（第一处不同的偏移与两边的字节）。
- `mcorefault-<venc0|venc1>-isolation`：核 X 的 `Fault` 与 `Reset` 增量各为 1，另一个核的 `Fault`、`Reset`、`Fail`、`Timeout` 增量都为 0，整次运行的日志里另一个核没有页错误行与复位行。原因写核号与增量（例：`core 0 reset delta 2, want 1`）。
- `mcorefault-<venc0|venc1>-overlap`：至少一帧整个落在核 X 的复位期间；复位比 B 最短的一帧还短时记 `SKIP` 并写两个时长；复位开始行与完成行没凑齐时记 `FAIL` 并写缺哪一行。
- `mcorefault-<venc0|venc1>-recovery`：A 的设备重建之后两个上下文按 `-mcore` 的运行 1 再编一次，三项与每帧都通过。逐帧结果只写 `INFO`（`h264e <段名> frame <帧号>` 那一行）。

读的 `VIDEO_STATE` 字段（第 6 版）：`EncFault`、`EncReset`、`EncFail`、`EncTimeout` 与 `Ve1Fault`、`Ve1Reset`、`Ve1Fail`、`Ve1Timeout`（运行前后各一次，按 32 位无符号相减）；`EncMcOrderHeld`、`EncMcOrderHeldMax`、`EncMcPairStart`（只记录）。

找的日志行（按整段行首找；`video: venc ` 与 `video: venc1 ` 不互为前缀）：

| 事 | 编码核 0 | 编码核 1 |
|---|---|---|
| 页错误 | `video: venc page fault group ` | `video: venc1 page fault group ` |
| 复位开始 | `video: venc reset start (running ` | `video: venc1 reset start (running ` |
| 复位完成 | `video: venc reset done: ` | `video: venc1 reset done: ` |
| 引擎复位完成 | `video: venc engine reset (` … `) done: ` | `video: venc1 engine reset (` … `) done: ` |

复位行不带 pid（找时只按行首），页错误行带本进程的 pid。复位时长取这两行行首时刻之差（方括号里的秒与微秒）。

`bad` 与 `overlap` 只看这一步读到的日志：提交坏帧之前读到日志环的末尾并把这一步的窗口清空，之后读到判定时的末尾。`isolation` 的另一个核的行数按整次运行的日志段（汇总里这一步起点之后的部分）计；汇总丢过行、段的起点不再成立时这两个计数记 0，不据此判 `FAIL`。窗口与日志环同为 2 MiB，超过时只留末尾（页错误行与复位行在提交之后写出），另写一行 `INFO`（每步第一次丢弃时写一次）：

```
INFO  kmt: this step read more than 2097152 bytes of log; the first <字节数> byte(s) of this step were dropped to keep the end
```

日志环在这一步之内把读位置覆盖掉时，`bad` 与 `overlap` 记 `SKIP`、不记 `FAIL`，原因写 `the driver log wrapped during this step`（`bad` 的原因前面另有 `core <核号> bad frame: `）。整次运行的日志总量超过 2 MiB 不影响这两项。

每次运行两行 `INFO`：

```
INFO  mcorefault <venc0|venc1>: the second context encoded <帧数> frame(s) in <遍数> pass(es); <落在复位期间的帧数> of them lie inside the reset of core <核号>; the shortest frame <微秒> us, the reset <微秒> us
INFO  mcorefault <venc0|venc1>: EncMcOrderHeld +<增量>, EncMcOrderHeldMax <取值>, EncMcPairStart +<增量> (recorded only)
```

两个核的页错误计数里恰有一个增加时，那个核就是坏帧实际落在的核。落错时这一次运行先写两行 `INFO`：

```
INFO  mcorefault <venc0|venc1>: the bad frame ran on core <实际核号>, wanted core <预期核号>
INFO  mcorefault <venc0|venc1>: try <次数>: the bad frame ran on core <实际核号>, wanted core <预期核号>; this try's five items are skipped and the run is redone
```

这一次运行的五项各写一行 `TEST mcorefault-<venc0|venc1>-<bad|other|isolation|overlap|recovery> SKIP  the bad frame ran on core <实际核号>, wanted core <预期核号>`，等实际落核的复位完成行出现（上限 10 秒）之后重做。3 次都落错时这五项改记 `FAIL`，原因改写为 `the bad frame ran on core <实际核号>, wanted core <预期核号> after 3 tries`，另写一行同原文的 `INFO`。

落编码核 1 的一次另写一行 `INFO` 记引导帧在主引擎上启动用的时间；200 ms 内没启动时写下面一行 `INFO`，五项记 `SKIP`，原因 `the other context's first frame did not start within 200 ms`：

```
INFO  mcorefault <venc0|venc1>: the other context's first frame started on the main engine after <微秒> us, so the bad frame is submitted with the main engine's queue one deep
INFO  mcorefault <venc0|venc1>: the other context's first frame did not start within 200 ms (the main engine's start counter did not move)
```

组首一行 `INFO  mcorefault: VIDEO_STATE version <版本> (<字节数> bytes), EncNode <节点>, Ve1Node <节点>`；参照之后一行 `INFO  mcorefault: the reference of high_1920x1080 is <字节数> byte(s) in <帧数> frame(s)`；坏帧的完成之后一行 `INFO  mcorefault <venc0|venc1>: bad fence <栅栏号>: verdict <判定>, ReadOk <0|1>, 0x02C 0x<读数>, 0x4000 <字节数> byte(s), 0x402C 0x<读数>`；恢复运行一行 `INFO  mcorefault <venc0|venc1> recovery: dispatch split enc0 +<增量> enc1 +<增量> (the per-engine split is decided at run time; before the change the expected split was +<a> +<b>)` 与一行 `INFO  mcorefault <venc0|venc1> recovery: <帧数> frame(s) of the two contexts were submitted, <失败数> failed; encoder core 0 started +<n> job(s), core 1 +<m>`。

没有编码节点、第二台设备建不起来或参照编不出来时，`mcorefault-ref` 与两次运行的五项各一行 `SKIP`，原因取自 `kmt:` 的 `INFO` 行或参照的失败原因。读 `VIDEO_STATE` 之后的前置判定与 `-mcore` 相同（整组一行 `TEST mcorefault SKIP` 或 `FAIL`）。

## 14. `-jpege`

每个用例一行 `TEST`（名字是 `vencprobe_jpege.h` 用例表的名字 `jpege-<A|B>-<宽>x<高>-<输入>-q<Q>`，旋转用例加 `-rot90`、`-rot270`），另加 `jpege-repeat`、`jpege-bufful` 与 `jpege-log` 三项。每项之前（提交与判定之后）一行：

```
INFO  jpege <名字>: core <核下标> bytes <字节数> time <耗时> ms status 0x<0x1B4 原值> tail <末 8 字节，空格分隔的十六进制两位> psnr Y <值> Cb <值> Cr <值> (floor <下限> <下限> <下限>)
```

- `bytes` 是结果换算的熵编码段字节数（`0x4000` 已除以 8 的读数）；`time` 是等完成栅栏的毫秒数；`status` 是 `0x1B4` 的原值。
- 旋转用例另写一行 `INFO  jpege <名字>: the reference rotated the other way gives psnr Y <值> Cb <值> Cr <值>`；RGB 用例另写一行 `INFO  jpege <名字>: rgb: chroma is not judged; the luma reference with R and B swapped gives psnr Y <值>`。两行在成功与失败时都写。
- RGB 用例的两个色度下限在 `floor` 里是 `-1.0`（不判）；PSNR 的失败说明据此读三个平面的读数。
- 通过时若给出 `-save <目录>`，另写一行 `INFO  save: <目录>\<名字>.jpg, <目录>\<名字>.src (<字节数> byte(s) of stream, <字节数> byte(s) of input)`。

失败行按次序取第一处不符，写出是哪一步、期望与实际。三类失败行带"改哪个常量"的提示：

```
TEST jpege-<名字> FAIL  tail (part 0): hardware did not write EOI (last two bytes are <字节>); appending FF D9 makes the stream decode and pass the floors, so the hardware did not write EOI: set VENC_JPEG_HW_WRITES_EOI to 0
TEST jpege-<名字> FAIL  tail (part 0): <n> byte(s) after EOI inside BsBytes
TEST jpege-<名字> FAIL  rotation direction reversed: swap VENC_JPEG_ROT_FIELD_90 and VENC_JPEG_ROT_FIELD_270 (the other way passes the floors, readings above)
TEST jpege-<名字> FAIL  R and B swapped: check the 0x188 masks of BGRA/RGBA in venc_jpeg.c (the swapped reference passes the floor, readings above)
```

其余失败行：计划或写表被库拒绝（写原因码名、字段与取值）、提交被拒（写返回码）、栅栏不到（写节点名、栅栏值与上限）、结果环里没有这一笔（写用户序号与上限）、护栏页变了（写偏移与取值）、标记结构（写 `VpjMarkers` 的原因）、解码（写步骤名与 `HRESULT`）、PSNR（读数行在上文）。

`jpege-repeat` 通过时另写一行 `INFO  jpege-repeat: the two runs give <字节数> byte(s) each, byte for byte the same`；不同时失败行写两份的字节数与第一处不同的偏移和两边的字节。

`jpege-bufful` 写一行（作业因容量结束的读数）与判定：

```
INFO  jpege-bufful: verdict <判定> status 0x<0x1B4 原值> bs_bytes <字节数> (venc_jpeg_result: <原因码名>)
```

判定是结果不是完成、护栏页完好、本步的日志里没有本进程的 `timed out` 与页错误行、随后同一用例按 `PartCap` 重编通过；作业在容量之内完成时失败行写 `the job finished within the 65536-byte output capacity (...)`。

`jpege-log` 通过时写一行 `INFO  jpege-log: <字节数> byte(s) of log since the group started, no timed out, page fault or engine reset line of this process`；日志段里有那一行时失败行写出该行的原文；本组的日志被丢弃过时记 `SKIP` 并写归属不成立。

设备侧不可用（没有本驱动的适配器、没有 VEPU121 节点）时 101 项各写一行 `SKIP`，原因取自 `kmt:` 的 `INFO` 行；没有 VEPU121 节点的那一条列出全部节点的序号、引擎类型与名字再给结论。两块分配建不起来时 101 项各写一行 `FAIL` 并写分配的字节数。

## 15. `-jpegemc`

组首一行 `INFO  jpegemc: <核数> core(s) found; parts go to cores in name order (VEPU121-<k>)`。每张大图一行计划与布局、每段两行、每图一行总耗时与一行码流读数：

```
INFO  jpegemc <名字>: <宽>x<高> nv12 q90: mbw <宏块宽> mbh <宏块高> parts <段数> dri <Dri> header <头长> byte(s); input block <字节数>, output block <字节数>
INFO  jpegemc <名字>: part <k>: rows <宏块行数>, first row <起始行>, start <段起点>, cap <段容量>, 0x19C 0x<读数>
INFO  jpegemc <名字>: part <k> core <核下标>: status 0x<0x1B4 原值> (frame-done <0|1> slice-done <0|1>) bytes <字节数> time <毫秒> ms tail <末 8 字节，空格分隔的十六进制两位>
INFO  jpegemc <名字>: total <毫秒> ms for <段数> part(s) (from the first submit to the last part finished)
INFO  jpegemc <名字>: stream <字节数> byte(s), psnr Y <值> Cb <值> Cr <值> (floor <下限> <下限> <下限>)
```

- `frame-done` 与 `slice-done` 是 `0x1B4` 与库的两个完成位常量（`VENC_JPEG_DONE_LAST`、`VENC_JPEG_DONE_PART`）相与非 0 的布尔：末段应报帧完成位、非末段应报片完成位，库收窄常量之后这两个读数随之分开。
- `total` 从第一段交出到最后一段完成（四段并行时它应明显短于四倍单段耗时）；每段的 `time` 只计该核栅栏的等待。
- 大图的判定与 `-jpege` 的用例同一口径（结果环一项、护栏页、段尾、拼接后的标记、WIC 解码与 PSNR）；末段缺 EOI 的失败行与 `-jpege` 同一写法（`set VENC_JPEG_HW_WRITES_EOI to 0` 的提示）。
- `jpegemc-1080p-single`（同一张 1920×1080 在第一个核上不分段编一次）的读数行与 `-jpege` 的用例行同形，组名换成 `jpegemc`：`INFO  jpegemc jpegemc-1080p-single: core <核下标> bytes … status … tail … psnr … (floor …)`。
- 四核同编每核一行读数（`INFO  jpegemc jpegemc-quad-<k>: core <k> …`），通过时 `-save` 另写 `save:` 一行；`jpegemc-quad-same` 通过时写 `INFO  jpegemc-quad-same: <核数> stream(s) of <字节数> byte(s) each, byte for byte the same`。某核的码流与核 0 不同时，失败行写两份的字节数、第一处不同的偏移与两边的字节，并写"同一 IP，差异指向该核的地址翻译或清缓存开关"。

`jpegemc-state` 两行起：组前后各读一次 `0xE08`，通过时先写 `INFO  jpegemc-state: VIDEO_STATE version <版本> (<字节数> bytes), the four VEPU121 segments present`，再每核一行

```
INFO  jpegemc-state: core <核下标> "<节点名>" (segment <核号>): <作业数> job(s) submitted, done +<增量>, fail +<增量>, timeout +<增量>, fault +<增量>, reset +<增量>
```

判据是每核 `Done` 的增量等于本组交给该核并被受理的作业数、四项错误计数的增量都为 0（按 32 位无符号相减）；不符时失败行写核号、节点名与增量。读到的版本小于共享头里这一版、或长度不够时记 `SKIP` 并写版本与长度（四段不在那份出参里，不按补零的缓冲读出全零当真）。节点名与共享头的四个名字都对不上时按找到的次序取段，并写一行 `INFO` 说明。

找到的核少于 2 个时整组一行 `INFO` 写核数、各项目一行 `SKIP` 并写原因（`only <n> JPEG core(s) found; splitting a stream and the four-core run need at least 2`）。设备侧不可用时各项目 `SKIP`，原因取自 `kmt:` 的 `INFO` 行（没有 quad-<k> 项：核数为 0）。三张大图的块分配失败时该图记 `FAIL`（8176×8176 记 `SKIP`）并写两块的字节数，返回码在它前面那条 `kmt:` 的 `INFO` 行里。

## 16. `-jdump`

组首两行 `INFO`：一行说 1920×1080 的两种，一行说 1280×720 的小图，各自的尺寸、行距与假地址：

```
INFO  jdump: 1920x1080 nv12 q90 at fixed fake addresses (input 0x10000000, stride 2048, plane1 offset 2228224, part 0 out 0x20000270, further parts 0x30000000 + <k-1>*0x200000); the values are for comparison with the register library's unit-test tables
INFO  jdump: small 1280x720 nv12 q90 at fixed fake addresses (input 0x10000000, stride 1280, plane1 offset 921600, out 0x20000270); 1280x720 is the largest size mpp encodes undivided on rk3588
```

三项各两行计划加每段一行：

```
INFO  jdump <single|parts4|small>: plan: mbw <宏块宽> mbh <宏块高> parts <段数>, rows <各行数，斜杠分隔>
INFO  jdump <single|parts4|small>: plan: first row <各行起始行，斜杠分隔>, dri <Dri>, header <头长> byte(s), crc32 0x<CRC32>
INFO  jdump <single|parts4|small> part <k>: img ok, emit ok: entries <条目数>, addresses <地址条目数>; 0x0C0 0x<读数>, 0x0C4 0x<读数>, 0x0F0 0x<读数>, 0x134 0x<读数>, 0x19C 0x<读数>, 0x1AC 0x<读数>, 0x1B4 0x<读数>
```

- `addresses` 是写表里带地址标志（值为 GPU 虚拟地址）的条目数：亮度、色度与输出三个非 0 地址各一条，用不到的平面映像里是 0、按普通值发。
- 判据：计划、头、每段的 `venc_jpeg_img` 与 `venc_jpeg_emit` 都通过、每段条目数是 184（一次作业写全 184 个寄存器）；不符时 `FAIL` 行写是哪一步、原因码名与字段取值（条目数不符写段号与两个条目数）。
- 打印的值由读结果的人与寄存器库单测的写表期望逐项对照（[编码寄存器库的测试](../../encode/jpeg/testing.md)），探针不写死期望值。三种的头长与 CRC32 是 624 与 `0x449F6981`（1920×1080 不分段）、632 与 `0x433A5F1A`（1920×1080 四段，含 DRI 段）、624 与 `0xB2945DB6`（1280×720 不分段；头长与图的尺寸无关）。

带 `-regs` 时每段在 `img ok, emit ok` 一行之后先写条数行，再逐条打印写表（次序与库交出的写表相同，序号 `<i>` 从 0 起）：

```
DUMP jpege_<single|parts4|small>_<宽>x<高> frame <段号>: entries <条数> addresses <条数>
DUMP jpege_<single|parts4|small>_<宽>x<高> frame <段号>: entry <i> reg=0x<偏移> flags=0x<标志> value=0x<值>
```

段名是 `jpege_single_1920x1080`、`jpege_parts4_1920x1080`、`jpege_small_1280x720`，帧号是段号（四段时 0～3）：一段作业对应一帧。`entry` 的行形与第 8 节的相同（偏移三位十六进制，单元 6 最大是 `0x2DC`），每段 184 行、三项合计 1,104 行，`flags` 置 bit0 的行数等于该段条数行的 `addresses`（每段 3）。不带 `-regs` 时这些行不出现，其余各行与不带 `-regs` 的输出逐字节相同。

## 17. `-rdump` 的 ROI 段

`-rdump` 不访问 GPU，按四段打印开 ROI 时的写表与两块 ROI 配置块（`venc_roi_build` 按 16×16 块图生成的 base 与 QP 表）。四段的段名就是 `TEST` 名里的段名，一次运行四段八帧、八项：

| 段名 | 编码标准、格式号 | 模式 | 帧 0 与帧 1 的矩形 |
|---|---|---|---|
| `roi_h264_rel_1920x1080` | H.264、`0x100` | 相对（矩形外不调整） | P（128、64、256、128）与 Q（80、96、112、48） |
| `roi_h264_abs_1920x1080` | H.264、`0x100` | 绝对（矩形外取帧 QP 30） | 同上 |
| `roi_hevc_rel_1920x1080` | HEVC、`0x101` | 相对 | 同上 |
| `roi_hevc_abs_1920x1080` | HEVC、`0x101` | 绝对 | 同上 |

每段开头两行块图（写在第一帧之前，按地址升序，行形与解码探针的 `DUMPMAP` 相同）：

```
DUMPMAP <段名>: block roi_base gpu=0x19000000 size=<字节>
DUMPMAP <段名>: block roi_qp gpu=0x19020000 size=<字节>
```

`size` 是交给库的字节数，即 `venc_roi_size` 给出的大小：H.264 是 65,280 与 16,320（宏块行距 120 × 68 × 8 与 × 2），HEVC 是 32,640 与 130,560（CTU 30 × 17 × 64 与 × 256）；HEVC 的 QP 块只写前 97,920 字节（每 CTU 192 字节）。两个地址是固定的假地址，理由见 [design.md](design.md) 的 `-rdump` 一节。

每帧五行一组，先一行配置行（与第 8 节的配置行同形，末尾接 ROI 的说明），再条数行，再逐条写表，再两张配置块：

```
DUMP <段名> frame <帧号>: <宽>x<高> profile <profile> qp <QP> <IDR|P> pattern <A|B> stride <行距>; input <字节数>, stream <字节数>, recn <字节数>, thumb <字节数> byte(s); roi <rel|abs> rect <x>,<y>,<宽>,<高> value <取值> area qp <下限>..<上限>
DUMP <段名> frame <帧号>: entries <条数> addresses <条数>
DUMP <段名> frame <帧号>: entry <i> reg=0x<偏移> flags=0x<标志> value=0x<值>
DUMPMEM <段名> frame <帧号>: table roi_base reg=0x2C8 off=0x0 bytes=<字节数> crc=0x<CRC32>
DUMPMEM <段名> frame <帧号>: table roi_qp reg=0x2CC off=0x0 bytes=<字节数> crc=0x<CRC32>
```

- `stream` 与 `recn` 是缓冲的容量与重建帧的大小，不是地址；`stride` 是输入行距（1920）。
- `roi` 之后的四项是这一段这一帧的矩形（像素，与 16 对齐）、矩形内的取值与八个区的 QP 上下限（10 与 51）。`value` 是库的图里的调整量：相对段是 −6，绝对段是 22。
- 条数行的 `entries` 是写表条数（H.264 1,341、HEVC 1,419，每个可写偏移一条），`addresses` 是带地址标志的条数（H.264 15、HEVC 17：多了 `0x2C8` 与 `0x2CC` 两条）。`entry` 行的行形与第 8 节相同，次序与库交出的写表相同。
- HEVC 段的条数行与第 8 节相同，末尾另带 `0x3B4` 与 `0x3B8` 两个语法寄存器：`entries <条数> addresses <条数>, 0x3B4 0x<读数>, 0x3B8 0x<读数>`。
- `DUMPMEM` 的两行是一张表的表头，其后按每行 64 字节写十六进制（128 个大写字符，最后一行可短，起点从 `+0x0` 起连续），行形与 [vdecprobe/reference.md](../vdecprobe/reference.md) 第 28 节相同。`off` 是寄存器取值减去所在块的基址，每块只放一张表，恒为 `0x0`；`crc` 是这 `bytes` 个字节的 CRC32（多项式 `0xEDB88320`，初值 `0xFFFFFFFF`，末尾取反）。十六进制行写作 `DUMPMEM <段名> frame <帧号>: table <表名> +0x<起点> <十六进制>`。
- 每帧一行 `TEST rdump-<段名>-<帧号>`：`venc_roi_size`、`venc_roi_build` 与这一帧的写表都通过、写表里 `0x02C8` 与 `0x02CC` 带地址标志且取值是 `0x19000000` 与 `0x19020000`、`0x0300` 的 bit1 与 `0x0390` 的 bit0 置起、两块的大小等于 `venc_roi_size` 给出的大小时 `PASS`；不符时 `FAIL` 行写是哪一步（`venc_roi_size`、`venc_roi_build`、`venc_h264_build`、`venc_h264_frame_wtab` 等）、原因码名与字段取值。
- 一次运行 26,390 行：`INFO` 与 `RESULT` 各一行、八行块图、八行配置行、八行条数行、11,040 行写表、十六行表头、15,300 行十六进制与八行 `TEST`。这一组的输出与设备无关，可以逐字节比较。
- `-rdump` 与其他组同给时照各组的规则；`-regs`、`-c` 与它没有关系（`-rdump -regs` 不带 `-dump` 或 `-jdump` 时按用法错退出，见第 1 节）。不带 `-rdump` 时其余各组的输出逐字节不变。
