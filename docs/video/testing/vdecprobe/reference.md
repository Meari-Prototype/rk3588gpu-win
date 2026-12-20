# 解码探针的输出格式

本文件写 vdecprobe 输出各行的格式：`TEST`、`INFO`、`DUMP` 与 `RESULT` 的行形，`-vp9`、`-hevc` 与 `-av1` 组每帧的输出、比对失败时的诊断行与 `-save` 文件的字节排法，`-dump -c` 生成的四个数据文件，`-d3d11vp` 与 `-d3d11e2e` 组的新增项与路径核对（第 17 节），`-mpeg2`、`-mpeg1`、`-mpeg4`、`-d3d11legacy` 的 MPEG 一半与 `-d3d9mpeg2`（第 18、19 节），以及 `-vp8`、`-jpeg`（含 `-file` 的文件一侧）、`-jpegreject`、`-d3d11legacy` 的 VP8 一半与 `-dump` 的 VP8、JPEG 部分（第 20～23 节），JPEG 经 D3D11 的 `caps_jpeg` 与 `-d3d11jpeg`（第 24 节），系统 MJPEG 解码器与 WIC 的观察组 `-d3d11mfjpeg`（第 25 节），RGA3 与 IEP2 的六个最小作业组（第 26、27 节），`-dump -mem` 的块图与私有表（第 28 节），以及 `-enginetdr` 与 `-frame-gap`（第 29、30 节），`-via d3d11`（第 31 节）。`-d3d11legacy` 一个开关运行两半，先 MPEG 一半（第 19 节）、再 VP8 一半（第 22 节）。每个 `TEST` 名的含义与判读见 [testing.md](testing.md)，判据的道理见 [design.md](design.md)。

## 1. 公共行形

- `TEST <名字> PASS`、`TEST <名字> FAIL <说明>`：每项一行；失败说明只写在 `FAIL` 行上。
- `INFO  <文本>`（`INFO` 后两个空格）：读数与判读线索，不参与判据。诊断行是 `INFO` 行里带 `diag:` 的一段。持续负载使用第 2 节另列的 `INFO load:` 行形。
- `DUMP <段> frame <帧号>: <内容>`：只在 `-dump`，每帧的 DXVA 与写表内容。
- `DUMPMAP <段>: block <名> gpu=0x<基址> size=<字节>`：只在 `-dump -mem`，每段的一块一行，写在该段第一帧的 `DUMP` 行之前（见第 28 节）。
- `DUMPMEM <段> frame <帧号>: table <名> …`：只在 `-dump -mem`，每个提交帧的私有表，一行表头加若干行十六进制（见第 28 节）。
- `RESULT pass=<n> fail=<n> exit=<n>`：末行汇总；退出码 0 = 全部 PASS，1 = 有 FAIL，2 = `-load`、`-mcorelead` 或 `-frame-gap` 用法错误，64 = 其他用法错误。`-rga3`、`-rga3reject`、`-rga3fault`、`-iep2`、`-iep2reject` 与 `-iep2fault` 的末行多一个 `skip=<n>` 字段：`RESULT pass=<n> fail=<n> skip=<n> exit=<n>`，`skip` 是组级与项级跳过的合计（见第 26、27 节）。

D3D11 与 D3D9 各组运行之前，不给 `-expect-av1`、也不带 `-anyadapter` 时，先有一行 `adapter: luid=<LUID> mode=auto|manual …`（打开的本驱动适配器）与下面一行之一：

| 行 | 内容 |
|---|---|
| `av1: -expect-av1 is not given; node metadata: node <序> "<名字>" engine type <类型>, …; AV1 is expected on\|off (a node named VDPU981 with engine type 2 (VIDEO_DECODE) is present\|absent)` | 按节点序 1、2、3…… 查到的节点名与引擎类型，以及推出的 AV1 期望；节点 0 之后一个节点都没有时写 `no node after node 0` |
| `av1: -expect-av1 is not given and no adapter of this driver could be opened to read KMTQAITYPE_NODEMETADATA; …` | 打不开本驱动的适配器：AV1 按未给出判（D3D9 按 `VIDEO_STATE` 的节点个数，D3D11 不判有无） |
| `av1: -expect-av1 is not given and KMTQAITYPE_NODEMETADATA is not readable for node 0; …` | 节点元数据查不到：同上 |

## 2. `-vp9` 组

每帧一行 `TEST <段名>-<帧号>`，段名自带 `vp9-` 前缀。`-file` 给了一段磁盘上的 WebM 或 `VP90` 的 IVF 时，逐帧行与内置向量相同，末尾一行 `CONF` 见[一致性码流测试的接口](../conformance/reference.md)。每帧之后几行 `INFO`：

| 行 | 内容 |
|---|---|
| `<名>: entries=<n> addresses=<m>; ctx=<k> read <context\|the default table>; seg_rotate=<0\|1>; missing_refs=0x<X> ref_dim_invalid=0x<Y>` | 写表条数与地址条数；本帧用的帧上下文号、读上下文还是缺省表；段图是否轮换；缺失参考的位图与越出尺寸界（参考大于本帧 2 倍或本帧大于参考 16 倍）的参考位图（位 0～2 都为 LAST、GOLDEN、ALTREF；两类参考都由库填当前帧，两个位图互不包含） |
| `vp9: the library filled the missing reference(s) of mask 0x<XX> with the current frame (LAST, GOLDEN and ALTREF are bits 0, 1 and 2)` | 缺失参考位图非 0 时另写的原因行 |
| `vp9: reference(s) of mask 0x<XX> outside the 2x/16x scaling range use the missing-reference fallback (LAST, GOLDEN and ALTREF are bits 0, 1 and 2)` | 越界参考位图非 0 时另写的原因行 |
| `<名>: stream va=0x<llX> size=<n>; context block va=… size=…; segment map va=… size=…; row buffer va=… size=…; per-frame block va=… size=…; surface count <k>` | 各解码块的 GPU 地址与大小（每段开头的一行按同一次序写出，另带每块的驻留与页表核对说明） |
| `<名>: surface[<i>] luma va=0x… colmv va=0x…; stride <s> aligned height <h> bit depth <8\|10>; crc 0x<X>` | 当前输出面的地址、行距、对齐高度、位深与整表面计算的 CRC32 |
| `<名>: fence <v> in <ms> ms; state fail <a>-><b> timeout <c>-><d> last=0x<X>` | 监视栅栏值与等待毫秒数，`0xE08` 的 `Fail`、`Timeout` 前后读数与 `Last`；读不到时附 `(0xE08 not read)`；读过本帧的内核日志而其中没有本进程的完成行时附 `(no job done line)`（`-file` 与 `-md5` 路径成功的一帧不读日志，不带这一句，见 [design.md](design.md) 的"真实码流的五条判据"） |
| `<名>: log: job done (<判定>) in <us> us` | 驱动的作业完成行存在时写出判定名与微秒数；带 `, not executed` 时同样写出 |

`show_existing_frame` 的帧不提交，判据是它所指参考槽表面的 CRC32 与参照相同，`INFO` 行写槽号、表面号与两个 CRC。

### 每段第一帧的对齐高度读数

每段第一帧不论成败都写一行：

```
<段名>-0: diag: rows written below the 16-row aligned height: y <a>/<b>, uv <c>/<d>
```

提交前整块输出表面填 `0xCD`，解码之后数两类区域里非 `0xCD` 的行（有任何一个非 `0xCD` 字节的行算被写过；10 位按紧凑 10 位的字节判）：`y` 是亮度平面按 16 行对齐的高度之下、64 行对齐的高度（表面的对齐高度）之上的行，`b` 是这一段的行数 `align64(高) − align16(高)`；`uv` 是色度平面对应的行，`d` 是 `align64(高)/2 − align16(高/2)`。这一行回答"单元写没写 16 行对齐高度之下的填充行"：`b`、`d` 全为 0 的高是 16 的倍数的高；读数全 0 说明单元只写到 16 行对齐的高度，64 行对齐以后有据此放宽的依据。这一行只作记录，不参与判据。

### 比对失败时的诊断

显示帧的 CRC32 与参照不同、栅栏已到点时，另写几行 `INFO`（只用于判读，不参与判据）：

| 行 | 内容 | 用途 |
|---|---|---|
| `<名>: diag: stream <n> byte(s); output surface[<i>] crc y=0x… uv=0x…; rows still at the fill byte 0xCD: y <a>/<高>, uv <b>/<高/2>` | 码流长度；输出面两个平面各自的 CRC32（每个平面从初值单独算，10 位按拆成 P010 的字节算）；整行仍是填充值的行数 | 行数等于平面行数：单元没有写这一平面；部分行：只写了一部分区域 |
| `<名>: diag: ref slot <s> surface[<j>] crc y=0x… uv=0x…; the output equals this reference` | 每个持有表面的参考槽（最多 4 个）两个平面的 CRC32；与输出面相同时写明 | 输出等于参考面：单元没有解当前帧，或参考地址指向了输出面 |
| `<名>: diag: output y row 0: XX XX …`、`<名>: diag: output uv row 0: …` | 输出面两个平面第一行数据区的前 32 字节（十六进制；10 位为紧凑 10 位的字节） | 与参照解码的同一位置对照 |

### `-vp9 -load <秒>` 的持续负载行

开始负载前输出一行，段名、尺寸与秒数取自实际选择，进程号是十进制：

```
INFO load: vp9 segment <段名> <宽>x<高>, <秒> s, pid <进程号>
```

初始校验通过后，负载循环不输出逐帧行。循环结束输出一行统计，再输出一项 `TEST`：

```
INFO load: <n> frames in <ms> ms (<fps> fps), fence wait <ms> ms total, max <ms> ms, passes <k>
TEST load_vp9 PASS
TEST load_vp9 FAIL <第一处原因>
```

`n` 是成功提交并等到栅栏的帧数，`ms` 是负载循环的整数毫秒数，`fps` 保留三位小数，`k` 是完整段遍数。`fence wait` 的第一个 `ms` 是各帧栅栏等待耗时合计，第二个是单帧最大值。初始校验和最后一帧 CRC32 不计入这些读数。`FAIL` 写建解码器失败、初始校验失败、负载帧的头解析或建表失败、提交失败的帧号与 `nt`、栅栏失败的帧号与信号 `nt`，或最后一帧的实际与期望 CRC32。

`-load` 缺少值、值不是 1～600 的十进制整数、没有同时给出 `-vp9`，或同时给出其他测试组时，首行分别是以下三种之一，随后输出用法说明与 `RESULT pass=0 fail=0 exit=2`，进程退出码为 2：

```
vdecprobe: -load has no seconds value; usage: -load <seconds>, 1..600 (with -vp9 only)
vdecprobe: -load seconds "<值>" is not a decimal integer in 1..600; usage: -load <seconds>, 1..600 (with -vp9 only)
vdecprobe: -load requires -vp9 without any other test group; usage: -load <seconds>, 1..600 (with -vp9 only)
```

### `-d3d11dec` 的 VP9 三项

每项一行 `TEST <项名>`（`dec_vp9_array`、`dec_vp9_separate`、`dec_vp9_counters`）。`dec_vp9_array` 与 `dec_vp9_separate` 每解一个显示帧写一行 `INFO`；三项每解完一段写一行段汇总；profile 2 的一段不在这里逐帧解，各写一行说明：

| 行 | 内容 |
|---|---|
| `<段名>-<帧号>: array\|separate frame <帧号> (surface <s>, layer <l>) crc 0x<X> expected 0x<X>` | 本帧解进的表面号与纹理层号、读回的 CRC32 与向量头的期望（层号在 `dec_vp9_array` 里等于表面号，在 `dec_vp9_separate` 里恒为 0） |
| `<段名>-<帧号>: hidden frame submitted to surface <s> (layer <l>); output not compared` | 隐藏帧提交了但不比输出 |
| `<段名>-<帧号>: show_existing_frame: slot <k> holds surface <s>; crc 0x… (want 0x…); the frame is not submitted` | 重显帧不提交，按它所指表面的 CRC 判 |
| `dec_vp9: <段名>: <n> display frame(s) compared, <all match the vector\|output differs from the vector>` | 一段的显示帧数与比对结论；解码器或纹理无法创建、向量无法执行到末尾时，比对结论换成对应的原因 |
| `<项名>: <段名> (profile 2) is not decoded here: dec_vp9p2_build builds the profile 2 decoder and its P010 output view, dec_hevc_main10 checks the P010 output` | 10 位一段不在这里逐帧解 |
| `<项名>: <n> display frame(s) compared` | 一项的总显示帧数（两项各两段之和） |
| `<项名>: luid=<LUID> Done <a>-><b> (delta <d>, submitted frames <n>), Fail <a>-><b>, Timeout <a>-><b>, last=0x<X>` | 只在 `dec_vp9_counters`：`Done` 的增加量与提交的帧数，`Fail`、`Timeout` 的前后读数与 `Last` |

### `-d3d11dec` 的 AV1 四项

每项一行 `TEST <项名>`（`dec_av1_array`、`dec_av1_separate`、`dec_av1_10bit`、`dec_av1_counters`）：

| 行 | 内容 |
|---|---|
| `<段名>-<序号>: array\|separate\|show_existing_frame texture index <n> md5 <got> expected <want>` | 一个显示帧所在的纹理号、读回的 MD5（Y、U、V 三个平面的可见区）与向量头的期望 |
| `<段名>-<序号>: hidden frame submitted to texture index <n> (layer <l>); output not compared` | 隐藏帧提交了但不比输出 |
| `dec_av1: <段名>: <n> display frame(s) compared, <all match the vector\|output differs from the vector>` | 一段的显示帧数与比对结论；解码器或纹理无法创建、向量无法执行到末尾时换成对应的原因 |
| `<项名>: <段名> (<位深>-bit) is not decoded here: the 10-bit segments go to P010 in dec_av1_10bit` 或 `…: the 8-bit segments go to NV12 in the other AV1 items` | 这一段不归本项解 |
| `<项名>: <段名> skipped on this GPU: …` | 只在 `-anyadapter`：电脑显卡无法创建这一段的解码器 |
| `<项名>: <n> display frame(s) compared, <m> frame(s) submitted` | 一项的合计 |
| `<项名>: luid=<LUID> Av1Done <a>-><b> (delta <d>, submitted frames <n>), Av1Fail <a>-><b>, Av1Timeout <a>-><b>, Av1Last=0x<X>, md5 mismatch=<0\|1>` | 只在 `dec_av1_counters` |

`caps_av1` 写 `caps_av1: AV1 Main decode profile reported|not reported (-expect-av1 on|off|not given)`（按节点名推出时写推出的 `on` 或 `off`）、每项配置一行 `config[<i>] … ConfigBitstreamRaw=<r>`、`NV12|P010 CheckVideoDecoderFormat hr=… supported=<0|1|-1> (want …)` 与三个尺寸 `<宽>x<高> decoder created|not created (hr=…, want …)`。

`SKIP` 的说明写原因：没有报 VP9 profile 0 时写 `no VP9 profile 0 decoder is reported on this GPU`；带 `-anyadapter` 时对象无法创建写同一说明加 `hr`，`dec_vp9_counters` 写"没有开 KMT 设备"；比对不符在 `-anyadapter` 下记 `SKIP` 写"别的显卡的输出不是探针的结论"。`FAIL` 的说明与 H.264 七项同形（对象与 `hr`、哪一步被拒、两个 CRC）。

### `-d3d11dec` 的 HEVC 四项与 `dec_vp9p2_build`

每项一行 `TEST <项名>`（`dec_hevc_array`、`dec_hevc_separate`、`dec_hevc_main10`、`dec_hevc_counters`、`dec_vp9p2_build`）。五项之前一行汇总设备报告了哪些 profile：

| 行 | 内容 |
|---|---|
| `dec_hevc: HEVC Main reported=<0\|1>, HEVC Main10 reported=<0\|1>, VP9 profile 2 reported=<0\|1> (-expect-hevc <on\|off>)` | 枚举 profile 的结果与 `-expect-hevc` 的取值 |
| `<项名>: <段名>: HEVC Main\|HEVC Main10 <编码宽>x<编码高> (visible <宽>x<高>), CTB <n>, <k> frame(s), output NV12\|P010 in a 17-layer array (layer = surface index)\|one single-layer texture per frame` | 每段开头：解码器与纹理的编码尺寸、裁剪后的可见尺寸、CTB 大小、帧数、输出格式与层排法 |
| `<段名>-<帧号>: array\|separate frame <帧号> (surface <s>, layer <l>, POC <p>) crc 0x<X> expected 0x<X> (raw=<r>)` | 本帧的表面号、纹理层号与 POC，读回的 CRC32 与向量头的期望，所用配置的 `ConfigBitstreamRaw` |
| `<段名>-<帧号>: hidden frame submitted to surface <s> (layer <l>); output not compared` | 隐藏帧提交了但不比输出 |
| `<项名>: <段名>: <n> display frame(s) compared, <all match the vector\|output differs from the vector>` | 一段的比对结论；对象无法创建或某一步被拒、向量无法执行到末尾时换成对应的原因 |
| `<项名>: <n> display frame(s) compared, <m> frame(s) submitted` | 一项的总显示帧数与提交帧数 |
| `decode: HEVC SubmitDecoderBuffers hr=0x<X> with <n> buffer(s): pic=<字节>[ qm=yes] slice=<字节> (<k> slice(s)) bitstream=<字节>` | 只在 `SubmitDecoderBuffers` 失败时：各缓冲的字节数 |
| `dec_hevc_counters: luid=<LUID> Done <a>-><b> (delta <d>, submitted frames <n>), Fail <a>-><b>, Timeout <a>-><b>, last=0x<X>` | `Done` 的增加量与提交的帧数，`Fail`、`Timeout` 的前后读数与 `Last` |
| `dec_vp9p2_build: 1280x720: VP9 profile 2 decoder (cfg raw=<r>), 10-layer P010 texture and 10 output view(s) built; releasing them` | 三类对象都建成 |

`SKIP` 与 `FAIL` 的说明：没有报 HEVC profile 时写 `no HEVC Main decode profile is reported …`（或 `HEVC Main10`），对本驱动且 `-expect-hevc on` 时是 `FAIL`、说明里写查专利开关 `VideoDecodeHevc` 或改用 `-expect-hevc off`；对象无法创建或某一步被拒写对象、尺寸、格式与 `hr`（`-anyadapter` 下 `SKIP`）；解出不符时写 `the decoded output differs from the expected frame (readings above)`（`-anyadapter` 下 `SKIP`）。

### `-d3d11caps` 的 HEVC 与 VP9 profile 2 三项

| 行 | 内容 |
|---|---|
| `caps_format_hevc: HEVC Main\|HEVC Main10 NV12\|P010\|YUY2 CheckVideoDecoderFormat hr=0x<X> supported=<-1\|0\|1> (want <0\|1>)` | 六次查询各一行；调用失败时 `supported` 记 `-1`；`-expect-hevc off` 时行尾写 `want a failure hr` |
| `caps_format_vp9p2: VP9 profile 2 NV12\|P010\|YUY2 CheckVideoDecoderFormat …` | 三次查询，同上；`-expect-video off` 时行尾写 `want a failure hr: -expect-video off` |
| `caps_config_hevc: HEVC Main/NV12\|HEVC Main10/P010 1920x1080 GetVideoDecoderConfigCount hr=0x<X> count=<n> (want at least 1)` | 每个 profile 的配置数 |
| `caps_config_hevc: <profile> config[<i>] hr=0x<X> ConfigBitstreamRaw=<r> (want 1) encryption GUIDs all DXVA_NoEncrypt=<0\|1> (want 1)` | 每项配置一行 |

只对本驱动成立的取值（`caps_config`、`caps_limits`、`caps_crypto`、`caps_protect`、`caps_formats`、`caps_format_hevc`、`caps_format_vp9p2`、`caps_config_hevc`）在 `-anyadapter` 下不符时记 `SKIP`，说明是 `FAIL` 时的同一句后接 `; this expectation holds for this driver only, a foreign GPU may report otherwise (-anyadapter)`。

### `-d3d11caps` 的 `caps_protect`

五步共 8 行 `INFO`：步骤 1 一行、步骤 2 两行、步骤 3 一行、步骤 4 两行、步骤 5 两行。每步的读数之后写期望：

| 行 | 内容 |
|---|---|
| `caps_protect: CheckCryptoKeyExchange crypto=AES128_CTR profile=H.264 index=0 hr=0x<X> key-exchange={0x<X>-<X>-<X>-...} (want failure)` | 密钥交换类型的查询与它的出参 GUID（失败时驱动没有写出参，读数是调用前填的全 0） |
| `caps_protect: CreateAuthenticatedChannel <DRIVER_SOFTWARE\|DRIVER_HARDWARE>(<2\|3>) hr=0x<X> channel=<指针> (want failure)` | 驱动一侧的两种认证通道，各一行 |
| `caps_protect: CreateAuthenticatedChannel D3D11(1) hr=0x<X> channel=<指针> (recorded only: the runtime implements this type)` | 运行时的通道，只记录 |
| `caps_protect: GetVideoDecoderCaps H.264 1920x1080 30/1 bitrate=0 crypto=<AES128_CTR\|NULL> hr=0x<X> caps=0x<X> UNSUPPORTED=<0\|1> (want <1\|0>)` | 带加密类型与不带的两次解码能力查询；`UNSUPPORTED` 是 `D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED` 这一位 |
| `caps_protect: CreateTexture2D 64x64 BGRA <HW_PROTECTED\|no misc flag> hr=0x<X> texture=<指针> (want <failure\|success>)` | 带 `D3D11_RESOURCE_MISC_HW_PROTECTED` 与不带的两次建纹理 |

取不到 `ID3D11VideoDevice1` 时写 `caps_protect: ID3D11VideoDevice1 is not available hr=0x<X>; GetVideoDecoderCaps is not run`；没有报 H.264 profile 时写 `caps_protect: GetVideoDecoderCaps is not run: no H.264 decode profile is reported on this GPU`，这一步不参与判定。不符时 `SKIP` 或 `FAIL` 的说明写 `step <n>: <这一步与它的读数>`（第一个不符的步骤）。

## 3. `-dump` 的 VP9 部分

每帧打印 `DUMP <段> frame <帧号>:` 行，依次是：

| 行 | 内容 |
|---|---|
| 第 1 行 | 尺寸、`profile`、`key`/`inter`、`show`、`intra_only`、`error_resilient`、`ctx_idx`、`refresh_ctx`、`parallel`、`reset`、`tile_cols`、`tile_rows`、两个头的大小与 `feedback` |
| 第 2 行 | 当前表面号，LAST、GOLDEN、ALTREF 三个参考的表面号，三个符号偏置，缺失参考位图、段图轮换、读上下文还是缺省表 |
| 第 3 行 | `ref_map` 的八个表面号与八个参考的编码尺寸 |
| 第 4 行 | 量化、环路滤波与两组 delta 的使能、插值滤波、高精度运动矢量、`use_prev`、段的四个标志 |
| 第 5 行 | 片控制的偏移、长度、`bad_chopping`、码流块假地址与按 `align(长度,16)+0x80` 补零后的长度 |
| 其后 | 写表条数、地址条数与每一条的 `reg`、`flags`、`value` |

每帧一行 `TEST dump-<段>-<帧号>`，库拒绝或布局不成立时判 FAIL 并写字段名与取值。`show_existing_frame` 的帧不出写表，只写一行 `INFO`。

## 4. `-dump -c` 的数据文件

`-dump -c <文件>` 写两个文件：H.264 的数组写进 `-c` 给的文件（就是寄存器库的 `src/rockchip/vcodec/vcodec_h264_vectors_data.h`）；VP9 的数组写进同目录的 `vcodec_vp9_vectors_data.h`（就是寄存器库的 `src/rockchip/vcodec/vcodec_vp9_vectors_data.h`），两个文件都可以原样覆盖。VP9 数据文件的头是 `VCODEC_VP9_VECTORS_DATA_H`，包含 `<stdint.h>`、`<windows.h>`、`<dxva.h>`、`<rk3588gpu_wddm.h>` 与 `<vcodec_vp9.h>`；文件头用中文写生成命令（写固定形式，不抄调用给的路径）、向量来源与数组的意义。数组以段名加前缀命名（段名里的 `-` 换成 `_`），以字节写出，测试按 `sizeof` 重组成结构。每段：

| 数组或常量 | 内容 |
|---|---|
| `k_dump_<段>_stream_gpu`、`_ctx_gpu`、`_segmap_gpu`、`_rcb_gpu`、`_perframe_gpu` | 码流、上下文块、段图块、行缓冲块、每帧块的假地址（从 `0x20000000` 起，每块按 4 KiB 对齐） |
| `k_dump_<段>_stride`、`_height_aligned`、`_bit_depth`、`_width`、`_height` | 传给库的输出行距、对齐高度、位深与段的宽高 |
| `k_dump_<段>_luma_gpu[10]`、`_colmv_gpu[10]` | 十块表面的亮度地址与 colmv 地址 |
| `k_dump_<段>_stream_size`、`_ctx_size`、`_segmap_size`、`_rcb_size`、`_perframe_size`、`_surface_size`、`_colmv_size` | 各块的大小（字节），由库的布局函数按上面的尺寸计算 |
| `k_dump_<段>_stream_bytes[]` | 每帧的码流长度，段里的全部帧各占一位 |
| `k_dump_<段>_show_existing[]` | 每帧是否 `show_existing_frame`（是的不提交、不出写表） |
| `k_dump_<段>_stream_off[]` | 每个提交帧的码流在 `stream_data` 里的起点（帧数加一项，末项是总长） |
| `k_dump_<段>_stream_data[]` | 每个提交帧的码流字节，按提交顺序首尾相接排成一份（帧号在注释里）；压缩头是布尔码流，寄存器库的单测要原始字节才能重建库的输入 |
| `k_dump_<段>_pic[][sizeof (DXVA_PicParams_VP9)]` | 每个提交帧的图像参数 |
| `k_dump_<段>_slice[][sizeof (DXVA_Slice_VPx_Short)]` | 每个提交帧的片控制（一项） |
| `k_dump_<段>_delta[][8192]` | 每个提交帧的每帧块里库写出的差分表（偏移 0 起的 8192 字节） |
| `k_dump_<段>_table[][RKG_VID_SUB_PRIV_SIZE]` | 每个提交帧的整张写表 |
| `k_dump_<段>_out_ctx[]`、`_out_ctx_valid[]`、`_out_seg_rotate[]`、`_out_missing_mask[]` | 库的出参：上下文号、读上下文还是缺省表、段图是否轮换、缺失参考位图 |

数组每一行的注释写帧号（解码顺序）。生成不含时间：同一份探针与库连续两次生成的内容相同；寄存器库改了写表或差分表之后重新生成并覆盖。

## 5. `-save` 的文件

`-save <目录>` 在输出比对失败时把该帧当前表面按裁剪后的尺寸写成文件，名字是 `<目录>\<段名>-<帧号>.nv12`（10 位为 `.p010`），`INFO` 行写出路径。`-vp9` 与 `-hevc` 组都按段名与帧号命名；`-d3d11dec` 的 VP9 三项用 `<段名>-<帧号>.nv12`（段名是 `vp9-conf-*`），HEVC 各项用 `<段名>-f<帧号>.nv12` 或 `.p010`（从 D3D11 暂存纹理按裁剪尺寸写出，10 位即 P010 原样的 16 位小端样值），H.264 七项仍用项名。8 位写 NV12：亮度平面的每一行（每行宽字节）在前、色度平面的每一行（每行宽字节，行数为高的一半）在后。10 位写 P010 的排法：把 RK 紧凑 10 位按与 CRC 相同的拼法拆成 10 位样值、左移 6 位成 16 位样值（紧凑 10 位的一行是一条低位在前的位串，第 S 个样本占第 10 × S 到 10 × S + 9 位，位号 n 在第 n / 8 字节的第 n % 8 位，每 4 个样本 5 字节），按 16 位小端逐样本写出，亮度在前、色度在后；与参照解码器解出的 P010 同口径。没有被单元写过的区域是提交前填的 `0xCD`。目录在启动时建一次。

电脑上的参照帧用 `vdecvecgen -vp9 <头文件> -save-ref <目录>` 导出，文件名、扩展名与字节排法和本节相同；帧号按解码序号。该参数仍生成原来的向量头，只是另存参照，不访问 GPU。HEVC 的参照由 `vdecvecgen -hevc` 生成向量时逐帧与两块显卡的解码器核对，不另存参照文件。

## 6. `-hevc` 组

每帧一行 `TEST <段名>-<帧号>`，段名是 `hevc-main-320x240`、`hevc-main-1280x720` 与 `hevc-main10-320x240`。`-file` 给了一段磁盘上的 Annex B 码流时，逐帧行与内置向量相同，撞出的输出帧另写一行 `INFO <段名>-out<输出序号>`，段末一行 `CONF` 见[一致性码流测试的接口](../conformance/reference.md)（`-save` 的文件名同样按输出序号）。每帧之后几行 `INFO`：

| 行 | 内容 |
|---|---|
| `<名>: entries=<n> addresses=<m>; pps_id=<k>; st_ref_set=<i\|-1>; lt_ref_sets=<j>; ref_rps_idx=<r>; missing_refs=0x<X>; slices=<s>` | 写表条数与地址条数；库从片头取出的 `pps_id`、写了的短期集合下标（`-1` 表示没写）、长期参考项数、反推出的被预测集合下标与缺失参考位图；本帧的片段数 |
| `<名>: stream va=0x… size=<n>; private table va=0x… size=<n>; row buffer va=0x… size=<n>; surface pool <17>` | 码流块、私有表与行缓冲的 GPU 地址与大小；表面池的块数（16 个参考加当前帧） |
| `<名>: surface[<i>] luma va=0x… colmv va=0x…; stride <s> aligned height <h> bit depth <8\|10>; crc 0x<X>` | 当前输出面的亮度地址、colmv 地址、行距、对齐高度、位深与整表面计算的 CRC32 |
| `<名>: fence <v> in <ms> ms; state fail … timeout … last=0x<X>` | 监视栅栏值与等待毫秒数，`0xE08` 的 `Fail`、`Timeout` 前后读数与 `Last`；读不到时附 `(0xE08 not read)`，日志里没有完成行时附 `(no job done line)` |
| `<名>: log: job done (<判定>) in <us> us` | 驱动的作业完成行存在时写出判定名与微秒数；带 `, not executed` 时同样写出 |

每段第一帧不论成败另写一行 16 行对齐高度的读数，行形与第 2 节的同名行相同（`-dump` 不解码，写数为 0）。`-dump` 里三段的读数为 `hevc-main-320x240` 与 `hevc-main10-320x240` 的 `y 0/16, uv 0/0`、`hevc-main-1280x720` 的 `y 0/48, uv 0/16`。

显示帧的 CRC32 与参照不同、栅栏已到点时，另写几行 `INFO`（只用于判读，不参与判据）：

| 行 | 内容 |
|---|---|
| `<名>: diag: stream <n> byte(s) in <k> slice(s), slice[0] at <p>; output surface[<i>] crc y=… uv=…; rows still at the fill byte 0xCD: y <a>/<高>, uv <b>/<高/2>` | 码流长度、片数与第一片的位置；输出面两个平面各自的 CRC32（10 位按拆成 P010 的字节算）；整行仍是填充值的行数 |
| `<名>: diag: ref[<i>] surface[<j>] crc y=… uv=…; the output equals this reference` | `RefPicList` 里每个有效项（最多 4 个）两个平面的 CRC32；与输出相同时写明 |
| `<名>: diag: output surface[<i>] y row 0: XX XX …`、`… uv row 0: …` | 输出面两个平面第一行数据区的前 32 字节（十六进制；10 位为紧凑 10 位的字节） |

## 7. `-dump` 的 HEVC 部分与数据文件

每帧打印 `DUMP <段> frame <帧号>:` 行，依次是：

| 行 | 内容 |
|---|---|
| 第 1 行 | 可见尺寸、编码尺寸、CTB 边长、位深、`chroma_format_idc` 与 `separate_colour_plane_flag`、片数、`IdrPicFlag`/`IrapPicFlag`/`IntraPicFlag` |
| 第 2 行 | 当前表面号与 `AssociatedFlag`、`CurrPicOrderCntVal`、SPS 短期集合个数与长期参考个数、缩放表/AMP/SAO/PCM/tile/WPP 的开关、`init_qp_minus26`、解码缓冲数、最小编码块与 CTB 的对数差、`wNumBitsForShortTermRPSInSlice` 与 `ucNumDeltaPocsOfRefRpsIdx` |
| 其后 | 参考表里每个有效项的槽号、表面号、长期标志与 POC；`DXVA_Qmatrix_HEVC` 的 4×4、8×8、16×16、32×32 各行与两个 DC 数组（没有量化矩阵时不打印）；每片的偏移、长度与 `bad_chopping` |
| 再后 | 写表条数、地址条数、库的出参（`pps_id`、写了的短期集合、长期参考项数、被预测集合下标、缺失参考位图）与每一条的 `reg`、`flags`、`value` |
| 末行 | 私有表三段（`spspps` 7,168 字节、`rps` 3,200 字节、`scaling` 1,360 字节）的 CRC32 |

每帧一行 `TEST dump-<段>-<帧号>`，库拒绝或布局不成立时判 FAIL 并写字段名与取值。每段另有一行 `INFO dump: <段>: frame 0: diag: rows written below the 16-row aligned height`（写数为 0，行形同第 2 节）。

`-dump -c <文件>` 的 HEVC 数组写进同目录的 `vcodec_hevc_vectors_data.h`（就是寄存器库的 `src/rockchip/vcodec/vcodec_hevc_vectors_data.h`），可以原样覆盖。头是 `VCODEC_HEVC_VECTORS_DATA_H`，包含 `<stdint.h>`、`<windows.h>`、`<dxva.h>`、`<rk3588gpu_wddm.h>` 与 `<vcodec_hevc.h>`；文件头用中文写生成命令（写固定形式，不抄调用给的路径）、向量来源与数组的意义。数组以段名加前缀命名（段名里的 `-` 换成 `_`），以字节写出，测试按 `sizeof` 重组成结构。每段：

| 数组或常量 | 内容 |
|---|---|
| `k_dump_<段>_stream_gpu`、`_priv_gpu`、`_rcb_gpu` | 码流、私有表、行缓冲的假地址（从 `0x20000000` 起，每块按 4 KiB 对齐） |
| `k_dump_<段>_stride`、`_height_aligned`、`_bit_depth`、`_width`、`_height`、`_coded_width`、`_coded_height`、`_ctb_size`、`_surface_count` | 传给库的输出行距、对齐高度、位深、可见与编码尺寸、CTB 边长与表面池块数 |
| `k_dump_<段>_luma_gpu[17]`、`_colmv_gpu[17]` | 十七块表面的亮度地址与 colmv 地址 |
| `k_dump_<段>_stream_size`、`_priv_size`、`_rcb_size`、`_surface_size`、`_colmv_size` | 各块的大小（字节），由库的布局函数按上面的尺寸计算 |
| `k_dump_<段>_stream_bytes[]` | 每帧的码流长度 |
| `k_dump_<段>_stream_off[]` | 每帧的码流在 `stream_data` 里的起点（帧数加一项，末项是总长） |
| `k_dump_<段>_stream_data[]` | 每帧的原始码流字节，按提交顺序首尾相接（帧号在注释里）；库的单测要原始字节才能重建码流缓冲 |
| `k_dump_<段>_pic[][sizeof (DXVA_PicParams_HEVC)]` | 每帧的图像参数 |
| `k_dump_<段>_qm[][sizeof (DXVA_Qmatrix_HEVC)]`、`_qm_present[]` | 每帧的量化矩阵与这一帧有没有量化矩阵（没有时数组为 0，库的单测按标志传 NULL） |
| `k_dump_<段>_slice_count[]`、`_slices[][N][sizeof (DXVA_Slice_HEVC_Short)]` | 每帧的片段数与片控制（N 是这一段最多的一帧的片段数） |
| `k_dump_<段>_spspps[][7168]`、`_rps[][3200]`、`_scaling[][1360]` | 每帧库写进去的私有表三段；CABAC 表由 `vcodec_hevc_priv_init` 写一次，不随帧改变，不重复 |
| `k_dump_<段>_table[][RKG_VID_SUB_PRIV_SIZE]` | 每帧的整张写表 |
| `k_dump_<段>_out_pps_id[]`、`_out_st_written[]`、`_out_lt_written[]`、`_out_lt_index[][32]`、`_out_ref_rps_idx[]`、`_out_missing_refs[]`、`_out_slice_count[]` | 库的出参：`pps_id`、写了的短期集合下标、长期参考项数与下标、被预测集合下标、缺失参考位图、片段数 |

数组每一行的注释写帧号（解码顺序）。生成不含时间：同一份探针与库连续两次生成的内容相同；寄存器库改了写表或私有表之后重新生成并覆盖。

## 8. `-av1` 组

每帧一行 `TEST <段名>-<解码序号>`，段名是 `av1-1-b8-01-size-66x66`、`av1-1-b8-01-size-196x196`、`av1-1-b8-04-cdfupdate`、`av1-1-b8-06-mfmv`、`av1-1-b8-23-film_grain-50`、`av1-1-b10-00-quantizer-40`、`av1-1-b10-23-film_grain-50` 与 `av1-1-b8-16-intra_only-intrabc-extreme-dv`；解码序号按这一段里提交或 `show_existing_frame` 的次序，隐藏帧也占一个序号。每帧之后几行 `INFO`：

| 行 | 内容 |
|---|---|
| `<名>: entries=<n> addresses=<m>; primary_ref=<t> default_cdf=<0\|1> missing_refs=0x<X> tiles=<k> tile_size_bytes=<b> grain=<0\|1>` | 写表条数与地址条数；库的出参：primary ref 的纹理号（用默认 CDF 时为 255）、是否用默认 CDF、缺失参考位图、tile 数、推导出的 tile 大小字段字节数、是否施加胶片颗粒 |
| `<名>: stream va=0x… size=<n>; decoder block va=0x…; job block va=0x…; surface pool <10>` | 码流块、解码器级块与每作业块的 GPU 地址与码流块大小；表面池的块数 |
| `<名>: surface[<i>] luma va=0x… chroma va=0x… mv va=0x…; output va=0x…; stride <s> aligned height <h> bit depth <8\|10>; md5 <摘要>` | 当前表面的三个内部参考地址、后处理器输出地址、行距、对齐高度、位深与计算的 MD5；隐藏帧写 `(hidden)` |
| `<名>: fence <v> in <ms> ms; av1 fail <a>-><b> timeout <c>-><d> last=0x<X>` | 监视栅栏值与等待毫秒数，`0xE08` 的 `Av1Fail`、`Av1Timeout` 前后读数与 `Av1Last`；读不到时附 `(0xE08 not read)`，日志里没有完成行时附 `(no job done line)` |
| `<名>: log: job done (<判定>) in <us> us` | 驱动的作业完成行存在时写出判定名与微秒数；带 `, not executed` 时同样写出 |

`show_existing_frame` 的帧不提交，写一行 `<名>: show_existing_frame surface[<i>]; output md5 <摘要>`，`TEST` 按所指表面的输出 MD5 与参照比。隐藏帧提交但不比输出，`TEST` 只判其余四条。

`FAIL` 行写哪条不符与读数：库的拒绝写字段名、取值与原因码短名；提交失败写 nt 与写表条数、地址条数；栅栏失败写栅栏值、等待毫秒数与信号 nt；状态失败写 `Av1Fail`、`Av1Timeout` 的前后读数与 `Av1Last`（要求 bit12 置位、bit13～18 清零）；输出失败写计算的 MD5 与参照；护栏失败写块名、序号、字节与 GPU 地址。

每段第一帧不论成败另写一行可见高度之下的读数：

```
<段名>-0: diag: rows written below the visible height: y <a>/<b>, uv <c>/<d>
```

AV1 的后处理器输出按 8 行对齐（`VCODEC_AV1_PP_HEIGHT_ALIGN`），`b` 是 `align8(高) − 高`、`d` 是 `align8(高)/2 − ceil(高/2)`，`a`、`c` 是这两段里被写过的行数（有任何一个非 `0xCD` 字节的行算被写过）。这一行只作记录，不参与判据。

显示帧的 MD5 与参照不同、栅栏已到点时，另写几行 `INFO`（只用于判读，不参与判据）：

| 行 | 内容 | 用途 |
|---|---|---|
| `<名>: diag: stream <n> byte(s) in <k> tile(s), tile[0] at <p>; output surface[<i>] md5 y=<摘要> u=<摘要> v=<摘要>; rows still at the fill byte 0xCD: y <a>/<高对齐>, uv <b>/<高对齐/2>` | 码流长度、tile 数与首 tile 的偏移；输出面三个分量各自的 MD5（每个分量从初值单独算）；整行仍是填充值的行数 | 行数等于平面行数：单元没有写这一平面；部分行：只写了一部分区域 |
| `<名>: diag: ref[<r>] slot <s> surface[<j>] md5 y=… u=… v=…` | 本帧每个有效参考所指表面的输出 MD5（最多 7 个）；与输出相同时写明 `; the output equals this reference` | 输出等于参考面：单元没有解当前帧，或参考地址指向了输出面 |
| `<名>: diag: output surface[<i>] y row 0: XX XX …`、`… uv row 0: …` | 输出面两个平面第一行数据区的前 32 字节（十六进制；10 位为 P010 的字节） | 与参照解码的同一位置对照 |

`-save` 给了目录时，比对失败的帧（含 `show_existing_frame` 所指表面）写成 `<目录>\<TEST 名>.nv12`（10 位 `.p010`），行形见第 5 节；AV1 的 10 位输出本身就是 P010（16 位样值、10 位在高端），原样写出，不做 VP9 与 HEVC 的紧凑 10 位拆包。`show_existing_frame` 帧的 MD5 不同时另写一行 `<名>: diag: show_existing surface[<i>] md5 y=… u=… v=…; rows still at the fill byte 0xCD: y <a>/<高对齐>, uv <b>/<高对齐/2>`。

`-av1fault` 两项各一行 `TEST`：`av1_fault_badaddr` 与 `av1_fault_hwtimeout`。两项的 `INFO` 都写提交返回码、栅栏值与毫秒数、`Av1Fail`/`Av1Timeout` 的前后读数与 `Av1Last`、判定名（完成行或失败行，两者都没有时按 `Av1Fail`/`Av1Timeout` 的增量取 `fail` 或 `timeout`，都没变时取 `skipped`）与复位完成行；`av1_fault_badaddr` 另写替换后的输出地址与页错误行原文（没有时写明，`Av1Last` 有 bit13 时另写 `swreg1 has bit13 (bus error): the unmapped address came back as an AHB exception`）。重建之后写节点 2 的新上下文与第一帧的一行读数：五条判据的结论、写表条数与地址条数、栅栏值与毫秒数、AV1 状态读数、输出 MD5 与参照。第一帧失败时 `TEST` 行写哪一条不符与读数。

`-file <ivf> [-md5 <md5>] [-md5all <摘要>] [-save <目录>]` 的段名取 IVF 文件名去掉扩展名，逐帧行与内置向量相同，末尾一行 `CONF` 见[一致性码流测试的接口](../conformance/reference.md)；读不到文件、IVF 或 MD5 文本解析失败时写一行 `TEST <段名>-init FAIL` 与原因。没有给 `-md5` 逐帧清单时，每个输出帧（含 `show_existing_frame`）另写一行 `<名>: diag: output frame <输出序号> <宽>x<高> planes md5 y=<摘要> u=<摘要> v=<摘要>`：三个平面按 I420 口径各自从初值算（10 位为 16 位小端），整段摘要不符时与参照解码器逐帧逐平面的摘要对照，定位先错的帧与平面；只作判读，不参与判据。

`-file` 另给 `-grid` 时（有没有 `-md5` 清单都写），每个输出帧再写三行分块摘要 `<名>: diag: output frame <输出序号> grid <y|u|v> block <边长> <列数>x<行数> <格子>`，用来在电脑上找出不符的块在哪里：亮度块边长从 4 起翻倍，直到列数 × 行数不超过 2048；色度块边长取亮度的一半，两种平面的格子一一对应。每格是块内样值的字节（与 I420 口径的 MD5 相同：8 位一字节，10 位为 16 位小端两字节；块内逐行、行内逐列）的 32 位 FNV-1a（初值 `2166136261`、乘数 `16777619`），高低两半异或后取 16 位，写成 4 个小写十六进制字符；一行格子连写，行与行之间用 `/` 隔开（`vdecprobe_conf.h` 的 `VdcGridLine`）。电脑上按同一算法算参照帧，逐格比对。分配不到缓冲时写一行 `grid skipped`，不影响判据。

`-file` 另给 `-rect <输出序号>:<y|u|v>:<x>,<y>,<宽>,<高>` 时（可给多次，至多 8 块；宽 1～128、高 1～256，坐标与宽高按该平面的样值计，色度是亮度的一半），序号对上的输出帧把这块矩形逐行写出：`<名>: diag: output frame <输出序号> rect <y|u|v> <x>,<y> <宽>x<高> row <行> <样值…>`，每个样值三位小写十六进制（8 位与 10 位同一写法，10 位是 10 位原值），用空格隔开；宽高是裁到平面之内的实际值，左上角在平面外时写一行 `rect … outside the <宽>x<高> plane`（`vdecprobe_conf.h` 的 `VdcRectParse`、`VdcRectLine`）。用途是在电脑上与参照帧逐样值相减，看差异落在块边（环路滤波一类）还是整块（预测、重建一类）。值的格式不对或超出上限时写一行原因，再照别的用法错误写 `Usage` 与 `RESULT pass=0 fail=0 exit=64`，退出码 64。

`-file` 另给 `-av1exp gm-mpp|qm-lossless|lf-plane0[,…]` 时只作对照实验：每个提交的帧先按 `vdecprobe_av1.h` 的 `VpaAv1Experiment` 改写一份 DXVA 副本再交给寄存器库（解析器的状态不受影响），改了的帧写一行 `<段名>-<解码序号>: exp: <改了什么>`。`gm-mpp` 照 MPP 的解析器，把 shear 无效（规范 7.11.3.6 的 warpValid 为 0）或参考与本帧尺寸不同的参考的全局运动改成恒等（尺寸按规范的 is_scaled 比，即参考的 UpscaledWidth 对本帧缩小后的帧宽；MPP 比两帧缩小后的宽高，只在超分的帧上不同），写 `gm ref <i> type <t>[ shear-invalid][ scaled] -> identity`；`qm-lossless` 在整帧无损（base_qindex 与各分段的 ALT_Q 结果都为 0、五个 delta 都为 0）时把三个量化矩阵级别写成 255，写 `qm <y>/<u>/<v> -> 255 (coded lossless)`。`lf-plane0` 在亮度两级不全为 0、而某个色度平面的基准级（`filter_level_u` 或 `filter_level_v`）为 0 时，把各段该平面的滤波级差值（ALT_LF_U 或 ALT_LF_V 的 feature_data）写 0、`feature_mask` 不动（段号的解析不变），写 `lf <u|v> base 0: segment <s> delta <d> -> 0`：规范 7.14.1 此时整个平面不做环路滤波，这一项看硬件是否仍按“基准级 + 段差值”滤这个平面。帧内帧与关键帧不改全局运动。改写后的 `CONF` 与逐帧摘要只用来比较改写前后哪一类帧变得与参照相同，不当判据。值不认识或缺值时写一行原因，再照别的用法错误写 `Usage` 与 `RESULT pass=0 fail=0 exit=64`，退出码 64。

`-av1exp` 另有一项 `errres1`，不改 DXVA，改写表，内置的 `-av1` 八段与 `-file` 都可用：帧间帧（`frame_type` 1）`primary_ref_frame` 为 7、`use_ref_frame_mvs` 为 1 时，寄存器库按规范 5.9.2 把错误恢复位（寄存器 5 的 bit2，偏移 `0x014`）写 0，探针在提交之前把写表里的这一位改成 1，写一行 `INFO  <段名>-<解码序号>: exp: error_resilient 0 -> 1 (reg 0x014 <原值> -> <新值>; frame_type 1, primary_ref_frame 7, use_ref_frame_mvs 1)`（`vdecprobe_av1dec.h` 的 `VPDA1_EXP_ERRRES1`）。改写之后这一帧与引用它的帧的 `TEST` 行按原来的参照 MD5 判，判 `FAIL` 说明硬件读这一位、输出随之不同，判 `PASS` 说明这一帧的输出不受它影响；两种都只作对照，切片 `VID-REG-AV1:errres` 只记录（[AV1 解码寄存器的测试](../../decode-regs/av1/testing.md)"开发板"一节）。

## 9. `-dump` 的 AV1 部分与数据文件

`DUMP` 行里的字段取自标准 DXVA 的两个结构（[SDK: um\dxva.h:1566-1793] 与 [SDK: um\dxva.h:1796-1804]）。每帧打印 `DUMP <段> frame <帧号>:` 行，依次是：

| 行 | 内容 |
|---|---|
| 第 1 行 | 编码尺寸与这一段的最大尺寸、位深、profile、`frame_type`、`show_frame`、`primary_ref_frame`、`order_hint`/`order_hint_bits`、`reference_frame_update`、tile 列数与行数、`context_update_id` |
| 第 2 行 | `coding` 整字的十六进制与 `cdef`、`restoration`、`film_grain`、`intrabc`、`skip_mode`、`use_ref_frame_mvs`、`disable_cdf_update`、`disable_frame_end_update_cdf`、`tx_mode`、`reference_mode`、`high_precision_mv` |
| 第 3 行 | `base_qindex`、五个量化差值、三个 `qm`、环路滤波的四个级别与锐度、CDEF 的 `damping` 与 `bits`、三个分量的环路恢复类型 |
| 其后 | 每个有效参考的序号、槽号与纹理号；每个 tile 的偏移、长度、行、列与 `anchor_frame` |
| 再后 | 写表条数、地址条数、库的出参（primary ref 纹理号、是否用默认 CDF、缺失参考位图、tile 数、tile 大小字段字节数、是否施加颗粒）与每一条的 `reg`、`flags`、`value` |

每帧一行 `TEST dump-<段>-<帧号>`，库拒绝或布局不成立时判 FAIL 并写字段名与取值；`show_existing_frame` 的帧不提交，只写一行 `DUMP …: show_existing_frame surface[<i>]; not submitted`。每段另有一行 `INFO dump: <段>: frame 0: diag: rows written below the visible height`（写数为 0，行形同第 8 节）。

`-dump -c <文件>` 的 AV1 数组写进同目录的 `vcodec_av1_vectors_data.h`（就是寄存器库的 `src/rockchip/vcodec/vcodec_av1_vectors_data.h`），可以原样覆盖。头是 `VCODEC_AV1_VECTORS_DATA_H`，包含 `<stdint.h>`、`<windows.h>`、`<dxva.h>`、`<rk3588gpu_wddm.h>` 与 `<vcodec_av1.h>`；文件头用中文写生成命令（写固定形式，不抄调用给的路径）、向量来源与数组的意义。数组以段名加前缀命名（段名里的 `-` 换成 `_`），以字节写出，测试按 `sizeof` 重组成结构。每段：

| 数组或常量 | 内容 |
|---|---|
| `k_dump_<段>_stream_gpu`、`_dec_gpu`、`_job_gpu` | 码流、解码器级块与每作业块的假地址（从 `0x20000000` 起，每块按 4 KiB 对齐） |
| `k_dump_<段>_cdf_in_gpu`、`_cdf_out_gpu` | 两张 CDF 表的假地址：每作业块内的偏移 0 与 12288（0x3000），不按 4 KiB 单独对齐 |
| `k_dump_<段>_stride`、`_height_aligned`、`_bit_depth`、`_width`、`_height`、`_tile_cols`、`_surface_count` | 传给库的输出行距、对齐高度、位深、段的最大宽高、tile 列数与表面池块数 |
| `k_dump_<段>_luma_gpu[10]`、`_chroma_gpu[10]`、`_mv_gpu[10]`、`_output_gpu[10]` | 十块内部参考表面的三个地址与十块后处理器输出的地址 |
| `k_dump_<段>_stream_size`、`_dec_size`、`_job_size`、`_ref_size`、`_pp_size`、`_ref_chroma_offset`、`_ref_mv_offset`、`_pp_chroma_offset` | 各块的大小与块内偏移（字节），由库的布局函数按上面的尺寸计算 |
| `k_dump_<段>_item_count`、`_submit[]`、`_surface[]` | 段里的项数（含 `show_existing_frame`）；每一项是否提交与所指表面号 |
| `k_dump_<段>_stream_bytes[]` | 每个提交帧的 tile 数据长度 |
| `k_dump_<段>_stream_off[]` | 每个提交帧的 tile 数据在 `stream_data` 里的起点（帧数加一项，末项是总长） |
| `k_dump_<段>_stream_data[]` | 每个提交帧的 tile 数据字节，按提交顺序首尾相接（帧号在注释里）；库的单测要原始字节才能重建码流缓冲 |
| `k_dump_<段>_pic[][sizeof (DXVA_PicParams_AV1)]` | 每个提交帧的图像参数 |
| `k_dump_<段>_tile_count[]`、`_tiles[][N][sizeof (DXVA_Tile_AV1)]` | 每个提交帧的 tile 数与 tile 表（N 是这一段最多的一帧的 tile 数） |
| `k_dump_<段>_cdf_in[][VCODEC_AV1_CDF_TABLE_SIZE]` | 每个提交帧的 CDF 输入表（12,288 字节）。这里不解码，CDF 输出表按输入表原样填，相当于硬件没有更新 CDF |
| `k_dump_<段>_table[][RKG_VID_SUB_PRIV_SIZE]` | 每个提交帧的整张写表 |
| `k_dump_<段>_out_primary_ref[]`、`_out_default_cdf[]`、`_out_missing_refs[]`、`_out_tile_count[]`、`_out_tile_size_bytes[]`、`_out_apply_grain[]` | 库的出参：primary ref 纹理号、是否用默认 CDF、缺失参考位图、tile 数、tile 大小字段字节数、是否施加颗粒 |

数组每一行的注释写帧号（解码顺序）。生成不含时间：同一份探针与库连续两次生成的内容相同；寄存器库改了写表或 CDF 之后重新生成并覆盖。

## 10. `-d3d9caps` 与 `-d3d9dec` 组

`-d3d9caps` 六项、`-d3d9dec` 十七项，每项一行 `TEST`。两组开头各有 `d9_adapter` 与 `d9_device` 两行，其余 `INFO` 行如下：

| 行 | 内容 |
|---|---|
| `d9_adapter: <n> adapter(s) enumerated` | D3D9 运行时枚举到的适配器数 |
| `d9_adapter: [<i>] "<说明>" vendor=0x<厂商号> device=0x<设备号> luid=0x<高>:0x<低> type=0x<类型位>: <理由>` | 每个适配器一行：`D3DKMT_ADAPTERTYPE` 的位与公共选法给的理由（`adpick_reason_text` 的短语，例如 `render supported and RK3588`、`not RK3588`、`indirect display device`）；类型查不到时 `type=…` 换成 `type query failed nt=0x<X>` |
| `d9_adapter: [<i>] GetAdapterIdentifier failed hr=0x<X>; not considered`、`… GetAdapterLUID failed …` | 该适配器的说明或 LUID 取不到，不参加选法 |
| `d9_adapter: using [<i>] "<说明>" vendor=0x<厂商号>` | 用的适配器；LUID 与公共选法选中的那个不同时行尾写 ` (not the adapter the common rule picks for this driver: mismatches and unbuilt objects are SKIP)` |
| `d9_device: windowed device on adapter <i>, back buffer 1x1, IDirectXVideoDecoderService obtained; the window is never shown` | 设备与解码服务建成 |
| `state: VIDEO_STATE size=<n> version=<v> nodes=<n> VideoEnable=<0\|1> Running=<0\|1>` | `0xE08` 的读数 |
| `state: KMT adapter and device opened on luid=0x<高>:0x<低> for Escape 0xE08 (hAdapter=0x<X> hDevice=0x<X>)` | 为读 `0xE08` 另开的 KMT 适配器与设备 |
| `d9_caps_guids: GetDecoderDeviceGuids = <n>`、`d9_caps_guids: guid[<i>] <profile>\|other {0x<X>-<X>-<X>-...}` | 枚举到的每个 GUID 与它对应的 profile 名 |
| `d9_caps_guids: -expect-h264 <on\|off>, -expect-hevc <on\|off>, -expect-av1 <on\|off\|not given>; want 0x<位图>, optional 0x<位图>` | 推出的期望表；位 0～5 依次是 H.264、HEVC Main、HEVC Main10、VP9 profile 0、VP9 profile 2、AV1。不给 `-expect-av1` 而按节点名推出时写推出的 `on` 或 `off`，`not given` 只在节点元数据查不到时出现 |
| `d9_caps_guids: GetDecoderDeviceGuids hr=0x<X> count=<n>; no decode profile is expected, so a failure and an empty list are both accepted` | 预期一个 profile 都不报时运行时的回答（失败或 0 个）；`d9_caps_guids` 随后判通过 |
| `d9_caps_formats: <profile>\|other format[<i>] NV12\|P010\|other (0x<值>)` | 每个 GUID 的解码目标格式 |
| `d9_caps_config: <profile> config[<i>] ConfigBitstreamRaw=<r> no-encrypt=<0\|1> MinRenderTargetBuffCount=<n> (want raw=<r>)` | 每个 profile 的每项配置 |
| `d9_caps_protect: QueryInterface(IDirect3DDevice9Video) hr=0x<X>; the interface is not available` | 取不到内容保护的接口；这一项判 `FAIL`，随后的各步不执行 |
| `d9_caps_protect: GetContentProtectionCaps crypto=AES128_CTR profile=H.264 hr=0x<X> Caps=0x<X> KeyExchangeType={0x<X>-<X>-<X>-...} BufferAlignmentStart=<n> BlockAlignmentSize=<n> ProtectedMemorySize=<n> (want all zero and GUID_NULL)` | 能力查询；调用前把结构填 `0xFF`，驱动没有清结构时读得出来 |
| `d9_caps_protect: CreateAuthenticatedChannel <DRIVER_SOFTWARE\|DRIVER_HARDWARE>(<2\|3>) hr=0x<X> channel=<指针> handle=<指针> (want failure)` | 驱动一侧的两种认证通道，各一行 |
| `d9_caps_protect: CreateAuthenticatedChannel D3D9(1) hr=0x<X> channel=<指针> handle=<指针> (recorded only: the runtime implements this type)` | 运行时的通道，只记录 |
| `d9_caps_protect: CreateCryptoSession crypto=AES128_CTR profile=H.264 hr=0x<X> session=<指针> handle=<指针> (want failure)` | 加密会话 |
| `d9_dec_h264-<段名>: frame <帧号> (surface <s>, display <d>) crc 0x<X> expected 0x<X>` | H.264 每帧的表面号、显示序号与两个 CRC32 |
| `d9_dec_hevc-<段名>: frame <帧号> (surface <s>) crc 0x<X> expected 0x<X>` | HEVC 每帧的读数；隐藏帧写 `… is not displayed; output not compared` |
| `<段名>-<帧号>: surface <s> crc 0x<X> expected 0x<X>` | VP9 每帧的读数；隐藏帧写 `hidden frame submitted to surface <s>; output not compared`，重显帧写 `show_existing_frame: slot <k> holds surface <s>; crc 0x… (want 0x…); the frame is not submitted` |
| `<段名>-<序号>: texture index <n> md5 <got> expected <want>` | AV1 每个显示帧的纹理号与两个 MD5；重显帧写 `show_existing_frame texture index …`，隐藏帧写 `hidden frame submitted to texture index <n>; output not compared` |
| `<项名>: config[<i>] ConfigBitstreamRaw=<r> MinRenderTargetBuffCount=<n>` | 建解码器时该 profile 的每项配置 |
| `decode: GetBuffer(<类型>) hr=0x<X> buffer=<n> byte(s), <m> byte(s) to store` | 某一类解码缓冲取不到或装不下这一块 |
| `d9_readback: LockRect on <对象> hr=0x<X> on a foreign GPU; reading it through GetRenderTargetData` | 只在别家显卡上：直接 Lock 失败、改经 `GetRenderTargetData` 读回（`-d3d9dec`、`-d3d9mf` 与两组视频处理读解出的第一帧共用）。本驱动的适配器上 Lock 失败即该项 `FAIL`，说明写 `LockRect(D3DLOCK_READONLY) on <对象> (<宽>x<高>, format 0x<X>) failed hr=0x<X>` |
| `d9_dec: Escape 0xE08 …; the formats are decoded anyway and judged by the vectors` | `-d3d9dec` 读不到视频状态时；解码仍然进行 |

`SKIP` 的说明写原因：没有本驱动的适配器、`-adapter` 的序号在枚举之外、`-expect-*` 为 `off`、驱动没有报出某个 profile（写 `the <profile> decoder is not reported on this GPU: no decoder can be built`）、预期一个 profile 都不报而 `GetDecoderDeviceGuids` 失败或回 0 个（`d9_caps_formats`、`d9_caps_config` 与 `-d3d9dec` 各段，写 `no decoder GUID is reported (GetDecoderDeviceGuids hr=0x<X> count=<n>; no decode profile is expected)`）、`VIDEO_STATE` 读不到（别家显卡）、对象无法创建或某一步被拒（别家显卡）、解出但与向量不符（别家显卡）。`FAIL` 的说明写对象与 `hr`、哪一步被拒、`-expect-av1 on` 而 AV1 Main 没有报出（写开关与 `VIDEO_STATE` 的读数）、读到的 `VIDEO_STATE` 报节点 1 可用而 VP9 profile 0 没有报出（写 `the VP9 Profile 0 decoder is not reported although VIDEO_STATE reports the VDPU381 node available (VP9 has no switch): VIDEO_STATE nodes=… VideoEnable=… Running=…`），或写 `the decoded output differs from the expected frame; first: <第一处不符>`（`<第一处不符>` 是帧号、表面号或纹理号与两个 CRC32 或 MD5，例如 `frame 2 (surface 1, display 2) crc 0x… expected 0x…`）。`d9_caps_guids` 的 `FAIL` 写第一个缺失或多出的 profile 名与 `want`、`optional`、`reported` 三个位图；`d9_caps_formats` 与 `d9_caps_config` 的 `FAIL` 写第一个不符的 profile 与读数（`first: …`）。

## 11. `-d3d9mf` 组

四项，每项一行 `TEST`。组开头有 `d9_adapter` 与 `d9_device` 两行（与 `-d3d9caps` 同一套），其余 `INFO` 行如下：

| 行 | 内容 |
|---|---|
| `d9_mf_main: frame <n> (display) got=0x<X> want=0x<X> surface=<宽>x<高> chroma-row=<r> d3d9-surface=<0\|1> own-device=<0\|1>` | 一帧输出的 CRC32 与期望值、输出表面的描述宽高与色度起始行、样本是否带 `IDirect3DSurface9`、表面的设备是否就是交进管理器的本设备 |
| `d9_mf_high: frame <n> (display) …` | 同上，High 段 |
| `d9_mf_counters: luid=0x<高>:0x<低> Done <n>-><n> (delta <n>, output frames <n> of <n>), Fail <n>-><n>, Timeout <n>-><n>, Submit <n>-><n>, last=0x<X>` | 解 Main 前后两次 `0xE08` 的读数 |
| `mf: an output surface could not be read back: <原因>` | 输出表面的 `GetDesc`、尺寸检查或读回不成；该帧的读数行写 `<项名>: frame <n> (display) not read back d3d9-surface=<0\|1> own-device=<0\|1>`，该段判"无法创建"（本驱动 `FAIL`、别家显卡 `SKIP`），说明写 `frame <n> (display): the output surface could not be read back: <原因>` |
| `d9_mf_build: CoInitializeEx failed hr=0x<X>`、`d9_mf_build: MFStartup failed hr=0x<X>` | MF 无法启动，四项各记 `SKIP` |
| `d9_readback: LockRect on the decode target hr=0x<X> on a foreign GPU; reading it through GetRenderTargetData` | 只在别家显卡上：直接 Lock 输出表面失败、改经 `GetRenderTargetData` 读回（与 `-d3d9dec` 同一行） |

`SKIP` 的说明写原因：`-expect-h264 off`（写 `this driver does not report the H.264 profile, so the system decoder does not decode on this device`）、系统里没有 MF 的 H.264 解码器（写 `CoCreateInstance(CLSID_CMSH264DecoderMFT) failed: the system has no Media Foundation H.264 decoder (hr=…)`）、`d9_mf_build` 没有成功（其余三项写 `d9_mf_build did not succeed`）、别家显卡上无法创建的对象或与向量不符的输出（写读数）、`0xE08` 读不到（别家显卡，写 `no KMT adapter and device were opened on the selected adapter (it is not this driver's adapter)`；本驱动的适配器上开 KMT 适配器或建 KMT 设备失败时写 `Escape 0xE08 VIDEO_STATE cannot be sent: <失败的一步> failed on the selected adapter (luid=…), nt=…`）。`FAIL` 的说明写哪一步与 `hr`、表面的设备不是本设备、输出帧数少于向量的帧数，或写 `the decoded output differs from the expected frame; first: frame <n> (display) crc 0x<X> expected 0x<X>`。`d9_mf_counters` 的 `FAIL` 写 `Done`、`Fail`、`Timeout` 的前后值。

## 12. `-d3d9vp` 与 `-dxvahd` 组

`-d3d9vp` 九项（另有 `d9_vp_alpha_planar`、`d9_vp_alpha_product` 两例只写 `INFO`）、`-dxvahd` 十二项，每项一行 `TEST`。最后两项 `d9vp_deint_adaptive`、`hd_deint_adaptive` 是自适应去隔行，只有 IEP2 可用时才判，否则 `SKIP`。两组开头各有 `d9_adapter` 与 `d9_device` 两行（与 `-d3d9caps` 同一套），其余 `INFO` 行如下：

| 行 | 内容 |
|---|---|
| `d9_vp_frame: the first frame of the H.264 baseline segment was decoded and read back (<宽>x<高> NV12)` | 输入内容之一（解出的第一帧）已读到；`-dxvahd` 组写 `d9_hd_frame:` |
| `d9_vp_frame: <原因>; the item that uses the decoded frame is judged as unbuilt` | 第一帧取不到的原因（向量解析、表面、解码器、提交、读回）；`*_nv12_601` 按"无法创建"判（本驱动 `FAIL`、别家显卡 `SKIP`）；`-dxvahd` 组写 `d9_hd_frame:` |
| `d9_vp: -expect-h264 off: the first frame of the H.264 segment is not decoded, the item that uses it prints SKIP` | 开关关着；`-dxvahd` 组写 `d9_hd:` |
| `d9_vp: LockRect on the input surface hr=0x<X> on a foreign GPU; uploading it through a system-memory surface` | 只在别家显卡上：输入表面锁不上，改经 `UpdateSurface` 上传（两组共用，前缀 `d9_vp`）。本驱动的适配器上锁不上即该项 `FAIL`，说明写 `LockRect on the input surface (<宽>x<高>, format 0x<X>) failed hr=0x<X>` |
| `<项名>: ProcAmp defaults passed to VideoProcessBlt: Brightness=<v> Contrast=<v> Hue=<v> Saturation=<v>` | `-d3d9vp` 每项一行：经 `GetProcAmpRange` 取到、交给 `VideoProcessBlt` 的四项缺省值（十进制）；取不到时该项的说明写 `GetProcAmpRange(<项>) failed` 与 `hr` |
| `<项名>: the input surface was filled through a system-memory surface and UpdateSurface` | 该项走了上传路径 |
| `<项名>: DXVA-HD device caps DeviceCaps=0x<X> FeatureCaps=0x<X> FilterCaps=0x<X> MaxInputStreams=<n> MaxStreamStates=<n> VideoProcessorCount=<n>; processor[0] ProcessorCaps=0x<X> PastFrames=<n> FutureFrames=<n>` | DXVA-HD 的设备与第一个处理器的能力（`-dxvahd` 组每项一行） |
| `<项名>: <宽>x<高> output, <NV12\|YUY2>, <BT.601\|BT.709>, maximum per-channel deviation <n> of <n> allowed` | 通过时的读数：输出尺寸、输入格式、矩阵、实测的最大逐通道偏差与容差 |
| `<项名>: pixel (<x>,<y>) got (<R>,<G>,<B>) want (<R>,<G>,<B>) tolerance <n>` | 超差的取样点，前五处（坐标是输出里的坐标） |
| `d9_readback: LockRect on the decoded frame hr=0x<X> on a foreign GPU; reading it through GetRenderTargetData` | 只在别家显卡上：解出的第一帧锁不上，改经 `GetRenderTargetData` 读回 |
| `d9_vp: the RGA3 submit count is read from Escape 0xE08 (now <n>); -expect-vphw <on&#124;off>` | 本驱动的适配器上读到了 0xE08，这一组核路径 |
| `d9_vp: the adapter is not this driver's: the paths are not checked` | 别家显卡上不核路径，只比像素 |
| `route not checked (VIDEO_STATE version <v> has no RGA3 section)` | 0xE08 的版本不带 RGA3 段 |
| `route: <项名> expected <RGA3&#124;GPU>: 0xE08 RGA3 submit <n> -> <n>` | 四项路径用例：每项前后两次读数与期望路径 |
| `d9vp_deint_adaptive: GetVideoProcessorDeviceGuids for interlaced 128x64 NV12 gives <n> device(s), adaptive=<i> bob=<i>` | 设备 GUID 列表的项数与找出的自适应、bob 设备的下标（-1 表示没找到，随后 `SKIP`） |
| `d9vp_deint_adaptive: adaptive device caps NumForwardRefSamples=<n> NumBackwardRefSamples=<n> DeinterlaceTechnology=0x<X>` | 自适应设备的能力答复；不是过去 1、将来 1 与 0xC0 时 `SKIP` |
| `d9vp_deint_adaptive: expected IEP2 jobs: 5 (one per frame; the second field output of a frame reuses the first)` | 这一项预期的 IEP2 作业数（与 `gpudiag state` 的计数对照）；`-dxvahd` 组写 `hd_deint_adaptive:` |
| `hd_deint_adaptive: processor[<i>] ProcessorCaps=0x<X> PastFrames=<n> FutureFrames=<n>` | DXVA-HD 每个处理器的能力（每项一行）；随后一行 `VideoProcessorCount=<n>, adaptive=<i> bob=<i>` |
| `<项名>: <n> judged point(s), <n> outside half of bob; adaptive output 0 row 1 x 8: (<R>,<G>,<B>), bob the same point: (<R>,<G>,<B>)` | 两项的判定读数：判过的点数、超出 bob 一半的点数，与原图差 64 的那一点的两个读数 |

`SKIP` 的说明写原因：`-expect-h264 off`（`*_nv12_601` 写 `-expect-h264 off: the first frame of the H.264 segment is not decoded`）、自适应去隔行的两项在设备 GUID 列表或处理器表里找不到第三个设备或处理器（写 `adaptive deinterlacing not reported (…)`）、别家显卡上无法创建的对象或某一步被拒（写对象与 `hr`）、别家显卡上第一帧取不到（写 `the first frame of the H.264 baseline segment is not available: <原因>`）、别家显卡上超差（写第一处不符的坐标与读数）。`FAIL` 的说明写对象与 `hr`、哪一步被拒、输出读不回来的那一步与 `hr`、`-expect-h264` 为 on 而第一帧取不到（写上面同一句），或写 `the pixel at (<x>,<y>) reads (<R>,<G>,<B>), the CPU reference gives (<R>,<G>,<B>), tolerance <n> per channel`。

## 13. `-mcore` 组

六次运行，逐帧一行 `TEST`，每次运行另有 `errors`、`dispatch`、`pair` 三行。逐帧名是 `mcore-<运行号>-<A|B><帧号>`（运行号 1～6，帧号从 0 起），按次运行的名是 `mcore-<运行号>-errors`、`-dispatch`、`-pair`。前置判定为 `SKIP` 或 `FAIL` 时整组只有一行 `TEST mcore …`。

`-mcorelead <作业数>` 只与 `-mcore`、`-mcorefault` 一起用：先手的整段提交到不少于这个作业数（十进制整数 1～512，缺省 64），段长小于它时按一遍。取值不是 1～512 的整数、或没给取值时写出原文与范围，退出码 2（与 `-load` 的用法错相同）；没有 `-mcore` 或 `-mcorefault` 时也退出码 2。

| 行 | 内容 |
|---|---|
| `mcore: the second device is open: luid=0x<高>:0x<低> hAdapter=0x<X> hDevice=0x<X> hContext=0x<X>; the log and the VIDEO_STATE readings are read through A only` | 第二台设备已打开（`INFO`） |
| `mcore-<运行号>: order <AB\|BA>; A <段名> <n> frame(s), B <段名> <n> frame(s); expected starts vdec0 <n>, vdec1 <n>; first context <A\|B> submitted <n> pass(es)` | 这次运行的次序、两段与帧数、计划给出的期望启动数（引擎 0 = 先手的帧数 × 遍数，引擎 1 = 后手的帧数；只作记录，`dispatch` 不按它判）与先手的遍数（`INFO`） |
| `mcore-<运行号>: dispatch split vdec0 +<n> vdec1 +<n> (the per-engine split is decided at run time; before the change the expected split was +<n> +<n>)` | 这次运行两个引擎实际分到的启动数与计划给出的期望分派（`INFO`，只作记录） |
| `mcore-<运行号>: the first context submitted <n> job(s) in <毫秒> ms; the second context's first submission came <微秒> us after the first context's last; DecMcNodeInflightMax <n>` | 先手整段提交的总时长、后手第一次提交距先手最后一次提交的时长与两核调度的在途峰值（`INFO`） |
| `mcore-<运行号>: the first context submitted <n> job(s) in <毫秒> ms; the second context submitted no job (see the TEST lines above); DecMcNodeInflightMax <n>` | 后手一帧也没有提交（准备或提交失败，见 `FAIL` 行）时的同一行（`INFO`） |
| `mcore-<运行号>-<A\|B><帧号>: submit nt=<码>; entries=<n> (<n> address(es)); fence <值> in <毫秒> ms; crc 0x<X>, expected 0x<X>` | H.264 一帧的提交码、写表条数与地址条数、栅栏值与耗时、读回的 CRC32 与期望（`INFO`；先手是最后一遍的读数） |
| `mcore-<运行号>-<A\|B><帧号>: submit nt=<码>; fence <值> in <毫秒> ms; crc 0x<X>` | HEVC 一帧；隐藏帧在 `crc` 之后写 ` (hidden frame, the output is not compared)`（`INFO`） |
| `mcore-<运行号>: start <n>-><n>, vd1_start <n>-><n>, dec_mc_pair_start <n>-><n>; dec_mc_node_inflight_max <n>, dec_mc_order_held <n> (max <n>); the last three are for reading only` | 这次运行前后两次 `VIDEO_STATE` 的三项计数与两核调度段的读数，后三项只作判读（`INFO`） |
| `mcore: over the six runs vdec0 started <n> job(s), vdec1 started <n>; DecMcPairStart +<n> (the per-run items carry the expected values)` | 组末汇总：六次运行观察到的两个引擎启动数与 `DecMcPairStart` 的合计（`INFO`） |
| `mcore-<运行号>: the vector table has <n> and <n> frame(s); the run table says <n> and <n>` | 向量头的帧数与运行表不同（只在向量头改过之后出现，`INFO`） |
| `mcore-<运行号>-A: D3DKMTDestroyContext returned …` 一类 | 设备重建时 `VpDeviceRebuild` 的行，前缀是 `mcore-<运行号>-A` 或 `-B`（`INFO`） |

逐帧的 `FAIL` 写第一处不符：库拒绝的字段名与取值、提交返回的 nt 与条数、栅栏值与毫秒数、读回的 CRC32 与期望的 CRC32、护栏页的块名与字节。`FAIL` 也可能是"这一帧没有提交"——段里靠后的帧写 `this frame was not submitted: an earlier frame on this device failed (see the TEST and INFO lines above)`，准备阶段放弃的上下文写 `this frame was not submitted: the frames of this context could not be prepared (see the INFO lines above)`。

按次运行的三行：`-errors` 写非零增量的字段名与增量（`Fail`、`Timeout`、`Vd1Fail`、`Vd1Timeout`、`Vd1Fault`、`Vd1Reset`，例如 `Vd1Fault +1, Vd1Reset +1`），本次运行的日志段里出现 `timed out`、`page fault`、`engine reset (` 之一时改写 `log: <日志行原文>`；`-dispatch` 按三条判（`VpmDispatchVerdict`，次序固定，第一条不成立即停），`FAIL` 写出不成立的那一条与两个引擎各自的增量——三条的说明依次是 `the start deltas add up to <和> (vdec0 +<n>, vdec1 +<n>), but this run submitted <n> job(s)`、`one of the two engines started no job this run (vdec0 +<n>, vdec1 +<n>)`、`DecMcPairStart +0; the two engines never ran a job at the same time (vdec0 +<n>, vdec1 +<n>)`；`-pair` 写 `DecMcPairStart` 的增量。两次读数读不到时三行的说明都写 `the VIDEO_STATE readings around the run are not readable (nt=… status=…)`。

整组 `SKIP` 的说明写 `VIDEO_STATE version <版本> (<字节数> bytes); version 6 (392 bytes) is needed`，或 `Vd1Node is 0: Parameters\VideoDec1 is not 1, or vdec1 did not come up`。整组 `FAIL` 的说明写 `Vd1Node <n> differs from VdecNode <n>: the two engines are not on the same node`，或读不到 `VIDEO_STATE` 的那一步与 nt、信封状态。

## 14. `-mcorefault` 组

两次故障运行，每次之后一次恢复运行。每次故障运行写 `bad`、`other`、`isolation`、`recovery` 四行，名是 `mcorefault-<vdec0|vdec1>-bad`、`-other`、`-isolation`、`-recovery`；另有逐帧行 `mcorefault-<vdec0|vdec1>-<A|B><帧号>`（坏帧不单独写 `TEST` 行，由 `bad` 一项说明）与恢复运行的 `mcorefault-<vdec0|vdec1>-recovery-<A|B><帧号>`。坏帧实际落在另一个核上时这一次运行作废：四项各写一行 `SKIP`、原因与逐帧行都不写，等落错的那个引擎复位完成之后重做，最多 3 次。前置判定为 `SKIP` 或 `FAIL` 时整组只有一行 `TEST mcorefault …`。

| 行 | 内容 |
|---|---|
| `mcorefault: the second device is open: luid=0x<高>:0x<低> hAdapter=0x<X> hDevice=0x<X> hContext=0x<X>; the log and the VIDEO_STATE readings are read through A only` | 第二台设备已打开（`INFO`，前提判定通过之后） |
| `mcorefault-<引擎>: order <AB\|BA>; A <段名> <n> frame(s) with the bad frame <帧号>, B <段名> <n> frame(s); expected starts vdec0 <n>, vdec1 <n>` | 这次故障运行的次序、两段与坏帧帧号，按实际提交算的期望启动数（先手一侧；坏帧在先手时先手只提交到坏帧为止，否则先手整段重复 `-mcorelead` 的遍数）（`INFO`） |
| `<逐帧名>: submit nt=<码>; entries=<n> (<n> address(es)); fence <值> in <毫秒> ms; crc 0x<X>, expected 0x<X>` | 一帧的提交码、写表条数与地址条数、栅栏值与耗时、读回的 CRC32 与期望（`INFO`） |
| `<逐帧名>: the result is held until the fault of the other context is reported: the fence was waited <毫秒> ms (at most <帧上限> + <复位上限> ms); <reached\|not reached>` | 与坏帧同一轮的另一帧：暂存之后的总等待时间（`INFO`） |
| `mcorefault-<引擎>: the bad frame: submit nt=<码>; fence <值> <reached\|not reached> after <毫秒> ms; <页错误行原文\|no "vdec: page fault group ... pid ..." line appeared within 3000 ms>` | 坏帧的提交码、栅栏与页错误行（`INFO`） |
| `mcorefault-<引擎>: the other context's first frame started on the main engine after <微秒> us` | 坏帧在 vdec1 的次序里，引导帧在主引擎上启动用的时间：从提交到读到 `Start` 的增量，紧循环读（两次读之间只让出 `SwitchToThread`，不让出固定时长），按 `QueryPerformanceCounter` 计（`INFO`） |
| `mcorefault-<引擎>: the other context submitted <n> job(s) before the bad frame; a 320x240 frame takes 83 us or more and starts after 114 us, so the main engine's queue is still busy\|already empty when the bad frame is submitted` | 引导帧启动之后先手又交了多少个作业、按开发板实测的一帧时长与启动时长得出的主引擎队列状态（`VpmLeadQueuesMain`，`INFO`）。判据是已提交的引导作业里还有没有未完成的：作业完成后才出队，正在执行的作业仍计入队列深度。`already empty` 时先手再补交一遍整段，这一行写补交之后的作业数 |
| `mcorefault-<引擎>: the other context's first frame did not start within 200 ms; the rest is still submitted and the landing is judged from the page fault counts` | 坏帧在 vdec1 的次序里，先手的第一帧没有在 200 毫秒内启动（上限按 `QueryPerformanceCounter` 计）：余下各帧照旧交完，落核仍按页错误计数判（`INFO`） |
| `mcorefault-<引擎>: the bad frame's engine cannot be judged: the VIDEO_STATE reading before the run is not readable, so Vd1Fault's absolute count is not a delta` | 运行前的 `VIDEO_STATE` 读不到，坏帧的落核判不了：这一次运行不记 `SKIP`、不重试，按四项各自的判据判（`INFO`） |
| `mcorefault-<引擎>: the bad frame ran on vdec<0\|1>, wanted vdec<0\|1>` | 坏帧实际落在哪个核（按 `Vd1Fault` 的增量判出；`INFO`） |
| `mcorefault-<引擎>: try <n> of 3: the bad frame ran on vdec<0\|1>, wanted vdec<0\|1>; this try is skipped and the run is redone` | 落错的这一次运行作废，四项各写一行 `SKIP`、原因写 `the bad frame ran on vdec<0\|1>, wanted vdec<0\|1>`，复位完成之后重做（`INFO`） |
| `mcorefault-<引擎>: log: <复位开始行原文>`、`mcorefault-<引擎>: log: <复位完成行原文>` | 等到的复位开始与完成行（`INFO`） |
| `mcorefault-<引擎>: no done line of the vdec<0\|1> engine reset within 10000 ms after the bad frame (the awaited line begins with "<行首>"): that engine may still be resetting` | 10 秒内没有该引擎的复位完成行（`INFO`；行首按引擎取，vdec0 是 `vdec: engine reset (`，vdec1 是 `vdec: engine 3 (node 1): engine reset (`） |
| `mcorefault-<引擎>: A stops after the bad frame: frame(s) <n> to <n> of A are not submitted (the bad item carries the reason)` | 坏帧之后 A 的余下帧没有提交（`INFO`） |
| `mcorefault-<引擎>: start <n>-><n>, vd1_start <n>-><n>, dec_mc_pair_start <n>-><n>; dec_mc_node_inflight_max <n>, dec_mc_order_held <n> (max <n>); the last three are for reading only` | 恢复运行前后两次 `VIDEO_STATE` 的计数与两核调度段的读数（`INFO`） |
| `mcorefault-<引擎>: the fault verdict <passes\|fails>: <整体判定的说法>; vd1_fault +<n>, vd1_reset +<n>, reset lines vdec0 <0\|1> vdec1 <0\|1>; the run after the reset <passed\|failed>` | `VpmFaultVerdict` 的整体结论（`INFO`） |
| `mcorefault-<引擎>-A: D3DKMTDestroyContext returned …` 一类 | 重建 A 的设备时 `VpDeviceRebuild` 的行（`INFO`） |

四项的 `FAIL` 写原因：

- `-bad`：`the bad frame was not submitted (submit nt=<码>; an INFO line above carries the reason)`、`the fence of the bad frame did not arrive within 5000 ms`、`no "vdec: page fault group ... pid ..." line appeared within 3000 ms after the bad frame`。
- `-other`：`the device of the other context was put into the error state (a submission returned STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE)`，或 `<n> frame(s) of the other context failed (see their TEST lines above)`。
- `-isolation`：`Vd1Fault +<n> Vd1Reset +<n>, expected +<0\|1> +<0\|1>; reset lines vdec0 <0\|1> vdec1 <0\|1> (expected only on vdec<0\|1>)`。
- `-recovery`：`the run after the reset did not pass its three items (errors, dispatch, pair; see the TEST lines above)`。

3 次都落错时四项的说明都写 `the bad frame ran on vdec<0|1>, wanted vdec<0|1> after 3 tries`（`VpmLandingFromState` 判出实际落核与预期不符、重试用完）。落错判不了时（坏帧的页错误行没有出现、运行前后的读数读不到）不重试，按上面四项各自的 `FAIL` 说明判；运行前的读数读不到时另写一行 `INFO` 说明 `Vd1Fault` 的绝对计数不能当增量用，这一次运行不会被判成落错。

三项的输入都取不到时（段、计划、解码缓冲或没有映射的地址）前三项的说明写 `the fault run could not be prepared (see the INFO lines above)`，恢复运行照做、照判。整组 `SKIP`、整组 `FAIL` 的说明与 `-mcore` 相同（`VIDEO_STATE` 版本与长度、`Vd1Node` 为 0、`Vd1Node` 与 `VdecNode` 不同）。

## 15. `-fault` 组：`fault_badaddr_again` 往前查

本次运行的日志里一行"第一次"页错误中断行都没有时（`INFO fault_badaddr_again: first-time interrupt lines in the whole run` 一行的两个计数都是 0），探针往前查本次运行开始之前的日志，另写一行：

| 行 | 内容 |
|---|---|
| `INFO  fault_badaddr_again: the first-time line was written before this run, after the last device start: <那一行的原文>` | 找到了：这一项通过。原文是 `E video: group <组号> page fault <read\|write> at iova …; first time, later ones are only counted` 行；匹配串只认 vdec0 的行首（`video: group`），vdec1 的 `video: vdec1 group` 行不算——这一组只解 vdec0 的段 |
| `INFO  fault_badaddr_again: the log before this run: <n> byte(s) read, <m> byte(s) were overwritten before this probe read them` | 只在日志环已经覆盖掉更早的内容时出现：`m` 非 0 时最后一次设备启动行可能就在被覆盖的那一段里 |

`TEST fault_badaddr_again` 的三种结论：

| 结论行 | 条件 |
|---|---|
| `TEST fault_badaddr_again PASS` | 本次运行里有这一行，或往前查在最后一次设备启动之后找到了它；或者两次坏帧都在提交入口被拒收（整轮没有页错误中断行，探针另写一行 `INFO fault_badaddr_again: both frames were refused at the submit check (reason 12) …`） |
| `TEST fault_badaddr_again FAIL  no first-time page fault interrupt line in this run or since the last device start (<设备启动行>)` | 往前查到了设备启动行（`I start device: rk3588gpu …`），它之后没有这一行。括号里是最后一个设备启动行的原文 |
| `TEST fault_badaddr_again SKIP  no first-time page fault interrupt line in this run, and the log before this run does not reach back to the last device start; run after a GPU device restart to check it` | 往前查的日志里没有设备启动行：日志环不够早，或读不到。查不到时不能断定驱动没有写 |

`SKIP` 的另两种写法把最后一个分句换成取不到输入的原因：`…, and the group and the access cannot be taken from the page fault line of this run (<故障行原文\|no page fault line was logged>)`（本次运行里没有驱动写的那一行 `E vdec: page fault group …`）、`…, and the log before this run could not be read (see the INFO line above); run after a GPU device restart to check it`（0x801 GET_LOG 失败，失败的一步与返回码在上面的 `INFO` 里）。

## 16. `-d3d11mf` 与 `-d3d9mf` 组的 MPEG-2 项

`mf_mpeg2` 与 `d9_mf_mpeg2` 各一行 `TEST`。系统的 MPEG-2 解码器经设备管理器在本设备上解内置的 MPEG-2 基本流（712×232、10 幅帧图，自制码流），同一解码器的软件实例（`CODECAPI_AVDecVideoAcceleration_MPEG2` = 0）解同一段作参照，两路逐帧比 PSNR（亮度、色度分算，下限 40 dB），前后各读一次 `0xE08` 判 `LegDone` 增加不少于 10、`LegFail` 不变。这一项与 `-expect-h264` 无关。每帧与判定各有一行 `INFO`：

| 行 | 内容 |
|---|---|
| `<项名>: <hw\|sw> frame <n> (display) <IMFDXGIBuffer\|IDirect3DSurface9\|system memory>=<0\|1> own-device=<0\|1> <几何>` | 每帧的读数：样本是否带本设备一侧的对象（软件实例恒为 0）、对象的设备是否就是交进管理器的本设备。几何按读法：D3D11 写 `subresource=<n> tex=<宽>x<高>`（子资源号与纹理描述宽高），D3D9 写 `surface=<宽>x<高> chroma-row=<r>`（表面描述宽高与色度起始行），软件写 `flat stride=<n> len=<n>`（压平视图的行距与长度）。别家显卡（`-anyadapter`）不写帧行 |
| `<项名>: mft="<友好名>" d3d11aware=<0\|1\|-1> hw-frames=<n> <接口> own-device=<0\|1> sw-frames=<n> psnr-min=<f> dB, LegDone <n>-><n> (delta <n>), LegFail <n>-><n>` | 判定前的一行汇总：`MFTEnumEx` 取到的第一个 MFT 的友好名、激活对象上的 `MF_SA_D3D11_AWARE`（没有这个属性写 -1）、硬件与参照各取到的帧数、硬件输出带的接口、设备比对、最低的 PSNR 与 `LegDone`、`LegFail` 的前后值 |

判定一行 `TEST`：全部成立时 PASS；`FAIL` 的说明写第一个不符的读数——帧数不够（`the decoder produced <n> of <n> output frame(s)`）、样本不带本设备一侧的对象（`frame <n> (display) did not carry <接口> (the decoder did not decode on this device)`）、对象不属于交进管理器的设备、读不回来（`frame <n> (display): the output could not be read back: <原因>`）、PSNR 不达（`frame <n> (display) luma|chroma PSNR is <f> dB, below the 40 dB bound`）、两路帧尺寸不同、或计数不符（`the 0xE08 counters do not match after the MPEG-2 decoding: LegDone must rise by 10, LegFail must stay; …`）。`SKIP` 的说明写原因：`no MPEG-2 decoder MFT: MFTEnumEx hr=… count=…`（系统里没有）、激活失败（`ActivateObject of the MPEG-2 decoder MFT failed … (hr=…)`；没有 MPEG-2 解码许可的 Windows 上实测 `0xc004f011`）、解码器拒收设备管理器（`MFT_MESSAGE_SET_D3D_MANAGER was rejected …`）、软件参照建不成或解不出（`the software reference …`）、`0xE08` 读不到（与 `mf_counters` 同一行文）、别家显卡上的失败（行尾写 `inconclusive on a foreign GPU`）。

## 17. `-d3d11vp` 与 `-d3d11e2e` 组的新增项与路径核对

`-d3d11vp` 三十五项（`vp_rotate`、`vp_mirror` 各把一个项的几个配置合成一行 `TEST`；最后两项 `vp_deint_adaptive`、`vp_deint_adaptive_order` 是自适应去隔行），`-d3d11e2e` 七项；每项一行 `TEST`。十三项 RGA3 用例在期望路径表 `k_vprRoute` 里登记（`-d3d9vp` 与 `-dxvahd` 各两项也在这张表里），画之前与之后各读一次 Escape 0xE08 的 RGA3 提交计数：

| 行 | 内容 |
|---|---|
| `vp: -anyadapter: the paths are not checked (the device is not this driver's adapter)` | 带 `-anyadapter`：别家显卡上不核路径，只比像素 |
| `vp: the RGA3 submit count is read from Escape 0xE08 (now <n>); -expect-vphw <on&#124;off>` | 本驱动的适配器上读到了 0xE08：这一组核路径，括号是开始时的计数 |
| `route not checked (VIDEO_STATE version <v> has no RGA3 section)` | 0xE08 的版本不带 RGA3 段：不核路径、只比像素（内核的 RGA3 段并入之前就是这样） |
| `route not checked (Escape 0xE08 VIDEO_STATE is not readable: …)` | 0xE08 读不到：不核路径，说明写 NT 码与信封状态 |
| `route: <项名> expected <RGA3&#124;GPU>: 0xE08 RGA3 submit <n> -> <n>` | 每项前后两次的 RGA3 提交计数与期望路径 |
| `route: <项名>: <原因>; this case and the ones after are not checked` | 中途读不到计数：此后各项不核路径 |

| 项名 | 输入 → 输出 | 期望路径 |
|---|---|---|
| `vp_rga_nv12_bgra_709_down` | NV12 256×256（BT.709 有限）→ B8G8R8A8 128×128 | RGA3 |
| `vp_rga_nv12_bgra_601_up` | NV12 128×128（BT.601 有限）→ B8G8R8A8 256×256 | RGA3 |
| `vp_rga_nv12_bgra_601full` | NV12 256×256（BT.601 全幅）→ B8G8R8A8 256×256 | RGA3 |
| `vp_rga_nv12_nv12_scale` | NV12 256×256 → NV12 128×128，两侧 BT.709 有限 | RGA3 |
| `vp_rga_bgra_nv12_709` | B8G8R8A8 256×256 → NV12 256×256（BT.709 有限） | RGA3 |
| `vp_rga_rgba_out` | NV12 256×256 → R8G8B8A8 256×256 | RGA3 |
| `vp_rga_rot90_hflip` | NV12 256×128 → B8G8R8A8 128×256，旋转 90、水平镜像 | RGA3 |
| `vp_rga_yuy2_rot180` | YUY2 256×256 → B8G8R8A8 256×256，旋转 180 | RGA3 |
| `vp_rga_yuy2_rot90_gpu` | YUY2 256×128 → B8G8R8A8 128×256，旋转 90 | GPU（`lib-rotation`） |
| `vp_rga_target_offset` | NV12 256×256 → NV12 288×272，目标矩形 (16,8)-(272,264) | RGA3 |
| `vp_rga_letterbox_gpu` | NV12 256×256 → B8G8R8A8 256×256，目标矩形 (0,32)-(256,224) | GPU（`background`） |
| `vp_rga_two_layer` | NV12 256×256 整幅 + B8G8R8A8 64×64 放大到 (36,36)-(164,164)，平面 alpha 0.5、像素 alpha 128 | RGA3 |
| `vp_rga_min_96` | NV12 96×96 → B8G8R8A8 192×192 | RGA3 |

自适应去隔行的两项不登记路径（它们判定的是 IEP2 作业，不看 RGA3 提交计数），都按速率转换第 0 项的 `ADAPTIVE` 位决定执行与否：

| 项名 | 输入与做法 | 判据 |
|---|---|---|
| `vp_deint_adaptive` | NV12 128×64 的 4 行周期图样（第 4k、4k+1 行亮度 64，第 4k+2、4k+3 行 192，色度 128），三张内容相同的纹理作上一、当前、下一帧；第 0 项（自适应）连续 5 帧、每帧输出帧号 0、1，取第 5 帧的两次输出；再在第 1 项（bob）上处理同一帧作对照；输出 NV12，两侧都是 BT.601 有限范围 | 只判各输出要补出的行：输出帧号 0 看 4k+1、4k+3 行，1 看 4k、4k+2 行，每行 8 个点（x = 8 + 16j）。自适应读数与原值之差的两倍不大于 bob 读数与原值之差（本驱动的 bob 在这些行读 128，与 64 或 192 差 64，门限因此是 32）。打印 IEP2 预期的作业数（5） |
| `vp_deint_adaptive_order` | NV12 128×64 灰底（亮度 64、色度 128）上一个 16×16 亮块（亮度 192），第 k 帧顶场块在 x = 8 + 16k（第 24～38 的偶数行）、底场块在 x = 16 + 16k（第 25～39 的奇数行），连续 5 帧；每帧以上一帧作过去、下一帧作将来（首尾帧取自己），输出帧号 0、1 各画一次；输出 NV12、两侧 BT.601 有限范围 | 第 3 帧输出帧号 0 的亮块质心在 x = 8 + 16×3 + 8 = 64 ± 2，输出帧号 1 在 16 + 16×3 + 8 = 72 ± 2。打印 IEP2 预期的作业数（5），以及两个输出的质心与亮点数 |

两项都只在速率转换第 0 项报 `ADAPTIVE` 且 `PastFrames`、`FutureFrames` 都不小于 1 时执行；不报时记 `SKIP`，原因行写 `rate conversion item 0 does not report adaptive deinterlacing with one previous and one future frame (…): adaptive deinterlacing not reported`。`vp_deint_adaptive` 另要第 1 项（bob）作对照，`RateConversionCapsCount` 小于 2 时同样记 `SKIP`，原因行写 `rate conversion item 1 (bob) is not reported (RateConversionCapsCount=…): adaptive deinterlacing not judged`。绘制只在离屏纹理（NV12 输出与暂存）里，屏上不画；图样每帧只移动一个 16×16 的块，不闪烁。

路径不符时该项判 `FAIL`，说明写 `the expected path is RGA3, but the RGA3 submit count of Escape 0xE08 did not rise (before <n>, after <n>)` 或 `the expected path is the GPU, but the RGA3 submit count of Escape 0xE08 rose (before <n>, after <n>)`。`-expect-vphw off` 把每一项的期望路径都换成 GPU，配合适配器键 `VideoVpHw` = 0 使用。

## 18. `-mpeg2`、`-mpeg1`、`-mpeg4` 组

每幅要解的图像（MPEG-4 每个编码的 VOP）一行 `TEST <运行>-<序号>`，序号是这一段里解码次序的图像号（场图各算一幅，跳过的 B 与不编码的 VOP 也占号）。组开始与每段开头的 `INFO`：

| 行 | 内容 |
|---|---|
| `legacy: VDPU121 node <n> context 0x<X> created (unit 4); node 1 context 0x<X> is kept for the end of the group` | 找到的 VDPU121 节点序与新建的上下文 |
| `<运行>: layout <宽>x<高>: pitch <p>, chroma offset <c>, native buffer <n> bytes x 4; stream va=0x… size=…; aux va=0x…; direct-mode va=0x… size=…` | 寄存器库给的原生布局（宽高按宏块取整）与各块的地址；不是 MPEG-4 时直接模式缓冲的地址与大小为 0 |
| `<运行>: native[<i>] va=0x…` | 四块原生缓冲的地址（表面号 0～3） |

每幅图像之前与之后的 `INFO`：

| 行 | 内容 |
|---|---|
| `<运行>-<序号>: <I\|P\|B> picture, structure <1\|2\|3>[ (second field)], surface <s>, forward 0x<X>, backward 0x<X>, <n> slice(s), <n> byte(s)` | MPEG-1/2 宿主一侧的要点：`picture_structure`、当前与两个参考的表面号（`0xFFFF` = 不用）、片数与码流字节数 |
| `<运行>-<序号>: <I\|P\|B>-VOP, surface <s>, forward 0x<X>, backward 0x<X>, TRB <n> TRD <n>, macroblock data at bit <n>, <n> byte(s)` | MPEG-4 宿主一侧的要点 |
| `<运行>-<序号>: entries=<n> addresses=<m>; surface <s>; fence <v> in <ms> ms; LegFail <a>-><b> LegTimeout <c>-><d> LegDone <e>-><f> LegLast=0x<X>` | 写表条数与地址条数、栅栏、`0xE08` 的 VDPU121 一段前后读数；读不到时附 `(0xE08 not read)`，日志里没有完成行时附 `(no job done line)` |
| `<运行>-<序号>: log: job done (<判定>) in <us> us` | 驱动的作业完成行 |
| `<运行>-<序号>: crc 0x<X> expected 0x<X> (bit-exact\|differs); <n> of <m> block(s) beyond the tolerance (2 per sample); worst block <y\|cb\|cr> (<列>,<行>): sum <s> expected <e> over <k> sample(s)` | 完成一帧时的比对：可见区的 CRC32、超差块数与差最大的一块（按块内样本平均） |
| `<运行>-<序号>: <B> picture skipped: no forward reference in an open GOP …`、`… B-VOP skipped: …`、`… not-coded VOP (vop_coded 0): no job; its content is output frame <n> …` | 不起作业的图像，没有 `TEST` 行 |
| `<运行>: <n> of <m> output frame(s) are bit-exact with the reference decoder (CRC32)` | 一次运行结束时逐位相同的帧数 |

没有 VDPU121 节点时：`TEST <运行> SKIP  -mpeg<n>: no VDPU121 node: the node metadata after node 0 lists node <序> "<名字>" type <类型>, … (set Parameters\VideoLegacy=1 and restart the GPU device; the VDPU121 unit must come up)`。`FAIL` 的说明见 [testing.md](testing.md) 的"`-mpeg2`（38 项）、`-mpeg1`（32 项）、`-mpeg4`（16 项）"。

`-dump` 的 MPEG 部分每幅一行 `DUMP <运行> frame <序号>: …`：MPEG-1/2 写 `<类型> structure= second= skip= surface= forward= backward= mb=<宽>x<高> fcodes=0x<X> pce=0x<X> mvprec= slices= bytes=`，MPEG-4 写 `<类型> coded= skip= surface= forward= backward= quant= fcode=<前>/<后> rounding= trb= trd= mbbit= bytes=`；随后 `DUMP <运行> frame <序号>: entries=<n> addresses=<m>` 与每一条 `entry <i> reg=0x<X> flags=0x<X> value=0x<X>`。假地址：码流 `0x20000000`、辅助块 `0x20100000`、原生缓冲从 `0x20200000` 起每块 4 MiB、直接模式缓冲 `0x21200000`。`-dump -mem` 另写块图与量化表，见第 28 节。

`-mpeg1 -file`、`-mpeg2 -file` 与 `-mpeg4 -file` 换一套输入：段从磁盘上的一段旧格式基本流建（`vdecprobe_conffile.h` 的 `VcfBuildMpeg`，MPEG-1/2 走 `VclM2Build`、MPEG-4 走 `VclM4Build`，走读与分帧见[一致性码流测试的设计](../conformance/design.md)的「MPEG-1/2 的分帧与输出次序」与「MPEG-4 Part 2 的分帧与输出次序」），每个图像（MPEG-4 是每个 VOP）的 `INFO` 与 `TEST <段名>-<序号>` 行形同上面的表（`<运行>` 换成 `<段名>-<序号>`，序号是图像或 VOP 在段里的次序），段末另写一行本段的合计 `INFO  <段名>: legacy: …` 与一行 `CONF`；第一张超差帧另写一行 `INFO  <段名>-<序号>: legacy: bad blocks of output frame <k> (<超差块数>): <平面><块列>,<块行>:<样本和之差> …`（平面是 `y`、`cb`、`cr`，块是 16×16 亮度块与 8×8 色度块，差是输出减参照、带正负号，至多列 400 块，其余以 ` ...` 收尾），只作判读。段开始时与内置向量的组一样在 VDPU121 节点上另建视频上下文（同一行 `legacy: VDPU121 node <n> context 0x<h> created (unit 4); …`），段末换回节点 1 的上下文；没有这个节点或上下文建不出时写一条 `TEST <段名> FAIL`（说明与组的 `SKIP` 行相同）与一行 `fail` 的 `CONF`，不提交作业。参照由 `-yuvref <文件>` 给整段 I420 YUV，判据是块和的容差（与内置向量各组同一口径），第一张超差的输出帧与同序号的参照帧可用 `-save` 各存一份（`<段名>-<序号>-f<输出序号>.nv12` 与 `<段名>-<序号>-ref-f<输出序号>.nv12`，`<序号>` 是完成这一帧的图像或 VOP 在段里的次序）。行形与用法见[一致性码流测试的接口](../conformance/reference.md)的「`-mpeg1 -file`、`-mpeg2 -file` 与 `-mpeg4 -file` 的用法」。三组与 `-scan -file` 同给时只扫描、不解码（`-scan -regs` 不为旧格式写表）；给了 `-file` 时内置向量的 `-mpeg1`、`-mpeg2`、`-mpeg4` 组不再运行。MPEG-4 的 `INFO` 另有两行：一个 `not-coded VOP (vop_coded 0)`（不起作业、不出帧）或一行 `B-VOP skipped`，段末的一行合计里报这一段有几个不编码的 VOP 与几个跳过的 B-VOP。

## 19. `-d3d11legacy` 组的 MPEG 一半与 DXVA2 的四组（`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4`、`-d3d9vp8`）

| 行 | 内容 |
|---|---|
| `legacy_profiles: <n> profile(s) reported; MPEG2_VLD=<0\|1> MPEG1_VLD=<0\|1> MPEG2and1_VLD=<0\|1> MPEG4PT2_VLD_SIMPLE=<0\|1> MPEG4PT2_VLD_ADVSIMPLE_NOGMC=<0\|1>; VIDEO_STATE <names a VDPU121 node\|has no VDPU121 node\|not read>` | 枚举到的解码 profile 数与五个 MPEG profile 各报没报 |
| `d9_mpeg2: GetDecoderDeviceGuids hr=0x<X> count=<n>, DXVA2_ModeMPEG2_VLD <reported\|not reported>; VIDEO_STATE …` | D3D9 一侧的同一读数 |
| `<d11_\|d9_><运行>: picture <序号> (surface <s>, output frame <k>[, not-coded VOP]): crc 0x<X> expected 0x<X> (…); <n> of <m> block(s) beyond the tolerance …` | 每个完成的帧的比对，行形同第 18 节 |
| `<d11_\|d9_><运行>: LegDone <a>-><b> (delta <n>, <j> job(s) submitted), LegFail <c>-><d>, LegTimeout <e>-><f>` | 一次运行前后的 `0xE08` 读数；读不到时写 `the 0xE08 VDPU121 counters were not read …; the counter criterion is not judged` |

超差时 `FAIL`（别家显卡上 `SKIP`）的说明写第一处超差：`the output is outside the tolerance of the reference: picture <序号> (surface <s>, output frame <k>): …`；计数不符写 `the 0xE08 VDPU121 counters do not match: LegDone must rise by <n>, LegFail and LegTimeout must stay; …`。

## 20. `-vp8` 组

组开头一行 `TEST vp8-tables`：探针的两张 RFC 6386 更新概率表与寄存器库的 `vcodec_vp8_coeff_update_probs`、`vcodec_vp8_mv_update_probs` 逐字节相同。随后 `INFO VDPU121: node <n> metadata: "<名字>" engine type <类型>` 与 `INFO VDPU121: node <n> context 0x<X> created (unit 4); …; reservation [0x…,+0x…), allocations map in [0x…, 0x…)`。节点找不到或上下文建不成时只有一行 `TEST vp8-context FAIL <原因>`（原因写 `0xE08` 的读数与开关名、节点名不符，或 `D3DKMTCreateContextVirtual` 的返回值）。

每段开头一行：

```
INFO  <段名>: <宽>x<高>: stream va=0x<X> size=<n>; probability block va=0x<X>; segment map va=0x<X> size=<n>; 4 native buffer(s) of <n> bytes (pitch <p>, chroma offset <c>) from va=0x<X>
```

`-h264conf` 的每段行形：`INFO  h264conf: <段名>: <这一段的官方参数>`、单色与 10 位的子段另有一行
`INFO  h264: <段名>: sub-segment <i>: <8|10>-bit <monochrome 4:0:0|4:2:0>, stride <n> aligned height <n>; <输出形状>`
（写行距与"单元只写亮度"或"输出是紧凑 10 位"），解码之后 `INFO  h264conf: <段名>: <n> frame(s) decoded`，最后
`TEST h264conf-<段名> PASS`、`TEST h264conf-<段名> SKIP  <库里的原因>` 或 `TEST h264conf-<段名> FAIL <原因>` 三种
之一。段目录里没有这一段时是 `TEST h264conf-<段名> SKIP  the stream is not in the directory given by -h264conf:
<子目录那条路径> (nor as <目录>/<平铺的文件名>)`。

每帧一行 `TEST <段名>-<帧号>`（段名 `vp8-own-001`～`018`），之前几行 `INFO`：

| 行 | 内容 |
|---|---|
| `<名>: key\|inter v<版本> show=<0\|1> fps=<n> parts=<n> q=<n> lf=<类型>/<级别> seg=<使能>/<更新图>/<更新数据> refresh g<n> a<n> l<n> e<n> copy g<n> a<n>; surface <s> (last <l> golden <g> altref <a>); header bits=<n> value=0x<XX> range=0x<XX>; entries=<n>` | Host 解析出的帧头、本帧表面号与三个参考号（关键帧为 127）、帧头结束时布尔解码器的三项、写表条数 |
| `<名>: fence <v> in <ms> ms; VDPU121 done <a>-><b> fail … timeout … fault … last=0x<X>` | 监视栅栏与 `0xE08` 的 VDPU121 段前后读数；读不到时附 `(0xE08 not read)`，没有完成行时附 `(no job done line)` |
| `<名>: log: job done (<判定>) in <us> us` | 驱动的作业完成行 |
| `<名>: surface <s> md5 <摘要> expected <摘要>` | 显示帧按 I420 算的 MD5 与 libvpx 的期望 |
| `<名>: hidden frame submitted to surface <s>; output not compared` | 隐藏帧 |

`FAIL` 的说明写第一处不符：Host 解析失败的原因与位置；`vcodec_vp8_build refused <字段> = <值> (<原因>, reg 0x<X>, sub-code <n>)`；提交返回值、栅栏未到点、计数（`done a->b (want +1)` 与 `last` 的完成位、错误位）；护栏页变化的块与字节；`the host frame header walk ends at bits=… but the library's at bits=…` 或 `the library reads <字段> = <值> from the frame but the host DXVA has <值>`；MD5 不符时的两个摘要。一帧失败之后本段其余各帧写 `FAIL not submitted: frame <k> of this segment failed, the references are not valid`。

## 21. `-jpeg` 与 `-jpegreject` 组

`-jpeg` 组开头的节点行与 `-vp8` 同形（单元 5，节点名 `RKJPEGD`），失败时只有一行 `TEST jpeg-context FAIL <原因>`。每张图一行 `TEST jpeg-<名>`（`testorig`、`ticket267`、`image-small`、`mjpeg-field`、`landscape5`、`20242`、`ycbcr444`、`ycbcr420-dri4`、`gray`、`crtab0` 与 `big-4096`），之前几行 `INFO`：

| 行 | 内容 |
|---|---|
| `<名>: <宽>x<高> <采样>, <n> scan(s), restart <n>, stream\|default huffman tables; stream va=0x<X> <n> bytes (entropy at <n>[, EOI appended]); table va=0x<X>; output NV12 va=0x<X> pitch <p> chroma offset <c>; entries=<n>` | Host 走读的读数、熵编码段起点（库补了 EOI 时写明）、输出布局与写表条数 |
| `<名>: fence … ; RKJPEGD done <a>-><b> …`、`<名>: log: job done (…) in <us> us` | 同 `-vp8` |
| `<名>: psnr y <f> dB, chroma <f> dB (WIC chroma <w>x<h> averaged to 4:2:0) / <f> dB (top-left sample) against WIC planar Y/Cb/Cr` | 亮度 PSNR；色度按两种降采样各一个读数（4:2:0 的图两个相同） |
| `<名>: psnr y <f> dB against WIC (8bppGray); chroma bytes not 0x80: <n>` | 灰度图 |

`FAIL` 的说明写第一处不符：走读失败的原因与偏移；WIC 哪一步失败与 `hr`；`vcodec_jpeg_build refused <字段> = <值> (<原因>)`（写表核对失败另写 `reg` 与写表原因码）；提交、栅栏、计数、护栏同 `-vp8`；`psnr y <f> dB, chroma <f> dB (want both >= 40)` 或灰度图的色度字节数。PSNR 两者完全相同时写 99.99。

`-jpegreject` 每张一行 `TEST jpegreject-<名>`（`arith`、`12bit`、`progressive`、`truncated`），之前一行：

```
INFO  jpegreject-<名>: <宽>x<高> SOF<n> <位>-bit <采样>, <n> scan(s); library <原因>, field <字段> = <值> (want <原因>)
```

库接受（`OK`）或原因码短名与期望不同时判 `FAIL` 并写两者。

`-jpeg -file` 换一套输入：一份以 `FF D8` 起头的文件，一个文件一段一帧（建段、能力核对与判据见[一致性码流测试的设计](../conformance/design.md)的「JPEG 文件」）。开头的节点行与 `TEST jpeg-context` 同内置各组；这一帧的行是 `TEST <段名>`（不再是 `jpeg-<名>`），之前几行 `INFO`：

| 行 | 内容 |
|---|---|
| `<段名>: <宽>x<高> <采样>, <n> scan(s), restart <n>, stream\|default huffman tables; stream va=0x<X> <n> bytes (entropy at <n>[, EOI appended]); table va=0x<X>; output NV12 va=0x<X> pitch <p> chroma offset <c>; entries=<n>` | 同内置各组的要点行（`VpjDecodeDirect` 写） |
| `<段名>: psnr y <f> dB, chroma <f> dB (WIC chroma <w>x<h> averaged to 4:2:0) / <f> dB (top-left sample) against WIC planar Y/Cb/Cr` | 与 WIC 参照的 PSNR（判据 40 dB）；灰度图见同一张表上一行 |
| `<段名>: jpeg: <宽>x<高> <采样>, <n> component(s), <n> scan(s), restart <n>; one frame of the file, compared with WIC` | 段末的读数行；这一帧失败时末句是 `failed`，原因在 `TEST` 行与 `CONF` 行里 |

能力之外（没有帧头、分量数、位深、尺寸、扫描数、采样、SOF 标记；没有帧头指只含表的简略格式，原因 `no frame header (tables-only abbreviated format)`）与容器不符在建段时就报出：`TEST <段名>-init SKIP <原因>` 或 `FAIL <原因>`，随后一行 `CONF`，不出现 `TEST adapter`。段末的 `CONF` 行 `frames=1/1`、`md5=<输出的一帧摘要>/-`，行形见[一致性码流测试的接口](../conformance/reference.md)的「`CONF` 行」与「`-jpeg -file` 的用法」。

## 22. `-d3d11legacy` 组的 VP8 一半

| 行 | 内容 |
|---|---|
| `dec_vp8: VP8_VLD reported=<0\|1>; node metadata has a VDPU121 node: VP8 is expected\|has no VDPU121 node: VP8 is not expected\|not readable (…)` | 枚举结果与按节点名推出的期望 |
| `dec_vp8_<段号>: <段名>: VP8_VLD <宽>x<高> (texture <宽>x<高>, 4 layers, layer = surface index), cfg raw=<r>, <n> frame(s)` | 每段开头：解码器与纹理（宽高按 2 取整） |
| `<段名>-<帧号>: layer <l> md5 <摘要> expected <摘要>` | 显示帧 |
| `<段名>-<帧号>: hidden frame submitted to layer <l>; output not compared` | 隐藏帧 |
| `dec_vp8_<段号>: <段名>: <n> display frame(s) compared, all match the libvpx md5` | 一段的结论 |
| `dec_vp8_counters: LegDone <a>-><b> (delta <d>, submitted frames <n>), LegFail <a>-><b>, LegTimeout <a>-><b>, LegLast=0x<X>` | `0xE08` 的 VDPU121 段 |

各项一行 `TEST`：`dec_vp8_profile`、`dec_vp8_001`～`dec_vp8_018`、`dec_vp8_counters`。没有 VP8_VLD 时各段在"节点元数据里有 VDPU121 节点"且不带 `-anyadapter` 时判 `FAIL`，否则记 `SKIP  no VP8_VLD decoder is reported on this GPU`。`FAIL` 的说明写段名、帧号与哪一步（建解码器、纹理或视图、`DecoderBeginFrame`、哪一类缓冲、`SubmitDecoderBuffers`、`DecoderEndFrame`、读回）及 `hr`，或 MD5 不符的两个摘要。

## 23. `-dump` 的 VP8 与 JPEG 部分

不访问 GPU。VP8 每帧一行摘要、一行 `entries=`/`addresses=` 与逐条 `entry`，再一行 `TEST dump-<段名>-<帧号>`；JPEG 每张同样，逐条行的帧号恒为 0，另有一行 `TEST dump-jpeg-<名>`（含 `big-4096`）。码流、辅助块与输出取 `0x20000000` 起的假地址。`-dump -mem` 另写块图、概率表与表缓冲，见第 28 节。

```
DUMP <段名> frame <帧号>: <宽>x<高> key|inter v<版本> show=<0|1> fps=<n> parts=<n> q=<n> surface=<s> refs l<l> g<g> a<a>; header bits=<n> value=0x<XX> range=0x<XX> ctrl_bit=<n>; entries=<n> addresses=<n> table crc=0x<X> prob crc=0x<X>
DUMP <段名> frame <帧号>: entries=<n> addresses=<n>
DUMP <段名> frame <帧号>: entry <i> reg=0x<偏移> flags=0x<标志> value=0x<值>
DUMP jpeg-<名>: <宽>x<高> <采样>, <n> component(s), <n> scan(s), sos at <n>, entropy at <n>, restart <n>, qm stream|default, huffman stream|default; entries=<n>[ (EOI appended)] table crc=0x<X> write-table crc=0x<X>
DUMP jpeg-<名> frame 0: entries=<n> addresses=<n>
DUMP jpeg-<名> frame 0: entry <i> reg=0x<偏移> flags=0x<标志> value=0x<值>
```

`ctrl_bit` 是库计算的控制分区续读位（`P × 8 + s + 8`）；`table crc` 是整张写表（`RKG_VID_SUB_PRIV`，条数之后清 0）的 CRC32，`prob crc` 是 1,208 字节概率表的 CRC32，JPEG 的 `table crc` 是 1,280 字节表缓冲的 CRC32。`entries=`/`addresses=` 那一行与逐条 `entry` 只在库接受之后写：VP8 另要求 Host 与库的帧头走读一致，JPEG 只要库接受。`entries=`、`addresses=` 与同一帧摘要行里的两数相同，`addresses=` 数的是带地址标志（`flags` 的 bit0）的条数；`reg`、`flags`、`value` 的位宽与排列同第 18 节的 MPEG 部分。库拒绝、Host 与库的帧头走读不同或库报不符字段时判 `FAIL` 并写原因；VP8 一段里某帧失败后不再处理这一段的后续帧。`-c` 不为 VP8 与 JPEG 写数据文件。

## 24. `-d3d11caps` 的 `caps_jpeg` 与 `-d3d11jpeg` 组

`caps_jpeg` 的 `INFO` 行：

| 行 | 内容 |
|---|---|
| `caps_jpeg: node metadata has a RKJPEGD node: the six MJPEG/JPEG profiles are expected\|has no RKJPEGD node: no MJPEG/JPEG profile is expected\|not readable[ (-expect-video jpeg-only)]` | 按节点元数据推出的期望 |
| `caps_jpeg: <n> of 6 MJPEG/JPEG profile(s) reported among <m>; expectation reported\|not reported\|not derived` | 报出个数与枚举总数 |
| `caps_jpeg: <名> profile[<i>] configs=<n> ConfigBitstreamRaw=<r> (want 1); NV12 hr=0x<X> supported=<0\|1> (want 1); YUY2 hr=0x<X> supported=<0\|1> (want <0\|1>)` | 每个 profile 的序号、配置与两种输出格式 |
| `caps_jpeg: <名> <宽>x<高> decoder created\|not created (hr=0x<X>, want created\|refused)` | 四个尺寸（16×16、4096×4096、14×16、4098×16） |

`caps_profiles` 的逐个 profile 行里，六个 JPEG profile 写各自的名字（`MJPEG_VLD_420` 等），旧格式六个写 `legacy (judged by -d3d11legacy)`，两者都不算"别的 profile"。`d9_caps_guids` 遇到 JPEG GUID 时写 `guid[<i>] <名> {…} must not be reported through DXVA2` 并判 `FAIL`。

`-d3d11jpeg` 每项一行 `TEST`（`d3d11jpeg-<名>`、`d3d11jpeg-big-4096`、`d3d11jpeg-testorig-jpeg420`、`d3d11jpeg-ticket267-yuy2`、`d3d11jpeg_counters`），之前几行 `INFO`：

| 行 | 内容 |
|---|---|
| `<项名>: GetDecoderBuffer(<类型>) hr=0x<X> size=<n> (want at least <n>\|none, not <n>)` | 只在第一项：五类缓冲的大小（片控制应取不到） |
| `<项名>: <profile> <宽>x<高> (texture <宽>x<高> NV12\|YUY2, cfg raw=<r>), <n> buffer(s), decoded and read back in <ms> ms` | D3D11 一侧：所用 profile、纹理（宽按 2 取整，NV12 的高也按 2 取整）、交的缓冲数与毫秒数 |
| 直接提交一侧的读数行 | 与 `-jpeg` 组同形（第 21 节），名字是项名 |
| `<项名>: gray image: <n> D3D11 chroma byte(s) not 0x80` | 只在单分量图 |
| `<项名>: D3D11 output equals\|differs from the direct submission (<宽>x<高>, NV12\|YUY2; direct job <us> us)` | 比对结论 |
| `d3d11jpeg_counters: JpgDone <a>-><b> (delta <d>; D3D11 frames <n>, direct jobs <n>), JpgFail …, JpgTimeout …, JpgFault …, JpgLast=0x<X>` | `0xE08` 的 rkjpegd 段 |

`FAIL` 的说明写第一处不符：建解码器、纹理、视图、`DecoderBeginFrame`、某类缓冲、`SubmitDecoderBuffers`（写缓冲数、有没有量化表与霍夫曼表、码流字节数）、`DecoderEndFrame`、读回与 `hr`；`direct submission: <原因>`；`the D3D11 output differs from the direct submission at luma|chroma|YUY2 row <r> byte <b>: 0x<XX> vs 0x<XX>`；灰度图的色度字节数；计数。`SKIP` 的说明：`no RKJPEGD node`（节点元数据里没有该节点）、`no MJPEG/JPEG decoder is reported on this GPU`（读不到元数据且没报）。

## 25. `-d3d11mfjpeg` 组

观察系统的 MJPEG 解码器（Media Foundation 的解码 MFT）与 WIC 的 JPEG 解码器是否经本驱动的 MJPEG/JPEG profile 用 rkjpegd。三项各一行 `TEST`：`mf_mjpeg_enum`、`mf_mjpeg_d3d11`、`wic_jpeg`。组开头照 D3D11 各组有 `adapter` 与 `caps_device` 两行，随后：

| 行 | 内容 |
|---|---|
| `d3d11mfjpeg: this device reports <n> of the 6 MJPEG/JPEG decoder profiles (…)` | 本设备报出的 MJPEG/JPEG profile 个数 |
| `mf_mjpeg_enum: MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL, MJPG -> any) found <n> decoder MFT(s)` | 按输入类型 `MFVideoFormat_MJPG` 枚举到的解码 MFT 个数（不限输出类型） |
| `mf_mjpeg_enum: [<i>] "<友好名>" hardware=<0\|1> flags=[(not set) ]0x<X> clsid={…}` | 每个 MFT 一行：`MFT_FRIENDLY_NAME_Attribute`；`hardware` 是有没有 `MFT_ENUM_HARDWARE_URL_Attribute`；`flags` 是 `MF_TRANSFORM_FLAGS_Attribute`（`MFT_ENUM_FLAG_*`：1 同步、2 异步、4 硬件、8 要解锁），没有这个属性时写 `(not set)`；`clsid` 是 `MFT_TRANSFORM_CLSID_Attribute` |
| `mf_mjpeg_d3d11: mft="<友好名>" refused the D3D11 device manager (hr=0x<X>): …` | 选用的 MFT 拒收设备管理器时多出的一行；随后照样不带管理器解完这一帧 |
| `mf_mjpeg_d3d11: mft="<友好名>" d3d11aware=<0\|1\|-1> manager=accepted\|refused (…) input=MJPG <宽>x<高> (<图名>) output=NV12\|YUY2 frame=read\|unreadable\|none dxgi-buffer=<0\|1> own-device=<0\|1> <几何或原因>; <计数>` | 判定前的一行汇总。`d3d11aware` 是 MFT 属性 `MF_SA_D3D11_AWARE`（没有写 -1）；`dxgi-buffer` 是输出样本是否带 `IMFDXGIBuffer`，`own-device` 是那个纹理是否属于交进管理器的本设备；几何写 `texture <宽>x<高> array <n> subresource <n> pitch <n>` 或 `system memory <宽>x<高> stride <n> length <n>`，取不到输出时写哪一步与 `hr`；计数写 `JpgSubmit`、`JpgDone`（含 `delta`）、`JpgFail`、`JpgTimeout`、`JpgReject`、`JpgFault` 的前后值，`-anyadapter` 时写 `job counters not read (-anyadapter)` |
| `mf_mjpeg_d3d11: system MJPEG decoder did not use rkjpegd (JpgDone delta 0)` | `JpgDone` 没动 |
| `mf_mjpeg_d3d11: system MJPEG decoder used rkjpegd (JpgDone delta <n>); comparing its output with WIC` | `JpgDone` 增加，随后一行 PSNR 读数（与第 21 节的 `psnr` 行同形） |
| `wic_jpeg: CLSID_WICJpegDecoder <宽>x<高> (<n> bytes) pixel format <格式>, CopyPixels of the whole frame in <ms> ms; <计数>` | WIC 解 4096×4096 拼图的读数；某一步失败时写 `CLSID_WICJpegDecoder on the <n>-byte 4096x4096 image: <哪一步与 hr>; <计数>` |
| `wic_jpeg: the WIC JPEG decoder used\|did not use rkjpegd (JpgDone delta <n>)` | 只在读到计数时 |
| `d3d11mfjpeg: mft="<友好名>" hardware=<0\|1\|-> (<n> MJPEG decoder MFT(s) enumerated, <n> hardware) mf JpgDone delta=<n\|原因>, wic JpgDone delta=<n\|原因>` | 组末汇总：第二项选用的 MFT、它是否硬件 MFT、枚举总数与其中的硬件 MFT 数、两项各自的 `JpgDone` 增量（没读到时写 `not run`、`not read` 或 `not read (-anyadapter)`；拒收管理器时照样写读到的增量） |

判定：

- `mf_mjpeg_enum`：`MFTEnumEx` 成功即 PASS（一个也没有也是观察结果）；`MFTEnumEx` 失败记 `SKIP` 并写 `hr`。
- `mf_mjpeg_d3d11`：选枚举里第一个同步 MFT（`flags` 不含 2、4、8，且不带硬件 URL）。`JpgFail`、`JpgTimeout`、`JpgFault` 任一增加判 `FAIL`，说明写 `a rkjpegd job submitted for the system MJPEG decoder failed: <计数>`；`JpgDone` 增量为 0 判 PASS；增量大于 0 时输出与 WIC 比 PSNR，亮度与色度都不低于 40 dB 判 PASS，否则 `FAIL` 写两个读数；增量大于 0 却没有输出或读不回，`FAIL` 写 `rkjpegd completed <n> job(s) for the system MJPEG decoder but …`。系统一侧的失败记 `SKIP` 并写哪一步与 `hr`：没有同步 MFT、激活失败、输入类型被拒、没有可用的 NV12 或 YUY2 输出类型、没有输出而计数没动。`-anyadapter` 时不读计数，输出读得回就与 WIC 比 PSNR，不符记 `SKIP`（行尾 `inconclusive on a foreign GPU`）。
- `wic_jpeg`：错误计数增加判 `FAIL`；WIC 某一步失败记 `SKIP`；其余 PASS。
- 本驱动的适配器上 `0xE08` 读不到或结构短于第 5 版时，该项判 `FAIL`，说明同 `mf_counters`。

## 26. `-rga3`、`-rga3reject` 与 `-rga3fault` 组

三个组的结论都是一行 `ITEM <名>: PASS|FAIL <说明>`，行形与其它的 `TEST` 行不同（组体都在 `vdecprobe_rga3.h`）：

- `ITEM rga3 copy 128x64: PASS`；失败时 `ITEM rga3 copy 128x64: FAIL <分类与读数>`，分类是 `UNCHANGED`（失败行写整块仍是 `0xCD`）、`RB_SWAPPED`（每个像素 R、B 互换）、`ALPHA_ZERO`（只有 A 不同且读到 0）或 `OTHER`（第一个不同的偏移与期望、读到的各四个字节）。
- 分类为 `OTHER` 时 `FAIL` 行之前多一行 `INFO  rga3 copy: the pixel read at destination offset <偏移> equals source pixel (<x>,<y>) at source offset <偏移>`，或 `… equals no source pixel`。读到的像素在源图里找得到时，单元是从错位的起点读，或收到了上一个作业的读应答；找不到时再查格式与交换位。图样在 128×64 以内每个像素都不同，位置唯一。这一行不改判定。
- `ITEM rga3 dual 1280x720: PASS`；失败时 `ITEM rga3 dual 1280x720: FAIL <原因>`，原因写第一个不符的上下文号与分类（或偏移）、没到点的栅栏、变化的护栏页，或两核增量为 0 的那几项（`Rg1Submit +0 and Rg1Start +0 …`、`Rg1Start +0 with Rg1Submit +N …`、`RgMcPairStart +0 …`）；`RgMcNodeInflightMax` 小于 2 时另写一行 `INFO` 说明重叠不可达、`RgMcPairStart` 不判。
- `-rga3reject` 五项：`ITEM rga3reject drop-1bc: PASS`、`rga3reject rsvd-1bc`、`rga3reject fmt-0x501`、`rga3reject unit-6`、`rga3reject iova-resv`（顺序同五种坏表）。失败时行尾写第一处不符：坏表的提交返回码、没到点的栅栏、目的块写了（分类与首差偏移）、两核 `Reject` 的合计增量不是 1（行尾写出 `Rg0`、`Rg1` 前后四个读数），或随后的好表比对不过（分类与首差偏移、变化的护栏页）。
- `-rga3fault` 单核两项、两核四项：`ITEM rga3fault round1: PASS`（肇事一轮的栅栏与按核隔离）、`rga3fault copy-after-1`（重建后的拷贝）；两核时另有 `rga3fault round2`（占住核的好作业、肇事一轮的隔离与"两核各一次"）与 `rga3fault copy-after-2`。失败时行尾写第一处不符：肇事表的提交返回码、栅栏没到点、分不出肇事核或另一核计数变了（行尾写出两核的 fault、reset、fail 前后读数）、肇事作业又落在同一核、占住作业的栅栏没到点，或重建失败的原因。
- 跳过行：`SKIP rga3: no adapter of this driver was found (install the driver package)`（没有本驱动的适配器，整组跳过；`-rga3reject` 与 `-rga3fault` 的同形行把组名换成 `rga3reject`、`rga3fault`）、`SKIP rga3: no node named RGA3 (nodes: …)`（名字表里没有 `RGA3`，括号里列出按节点序查到的其它节点与引擎类型，整组跳过；另两组同形）、`SKIP rga3 dual: one engine`（`Rg1Node` 读到 0：核 1 不在节点的引擎集合里，只有这一项跳过）、`SKIP rga3reject iova-resv: the process has no kernel reservation (ResvSize = 0); the rule cannot be observed`（本进程没有内核预留区，只有这一项跳过）、`SKIP rga3 fault round2: one engine`（同 `Rg1Node` 为 0，`-rga3fault` 的第二轮跳过）。名字对而引擎类型不是 4 时写 `ITEM rga3 node: FAIL node <序> is named RGA3 but its engine type is <类型>, want 4 (VIDEO_PROCESSING)`（另两组的 `ITEM` 名是 `rga3reject node`、`rga3fault node`）；其余准备失败（设备、上下文、命令缓冲、分配、预留区读不到）也写 `ITEM` 行并写出返回码或原因。
- `INFO` 行：找到节点后的名字与引擎类型、`0xE08` 第 9 版的读数（`Rg0Start`、`Rg1Submit`、`Rg1Start`、`Rg1InflightMax`、`RgMcNodeInflightMax`、`Rg1Node`、`RgMcPairStart`；读不到第 9 版时写版本号并说明两核计数不判）、每个上下文的源与目的地址、copy 读回的分类、dual 的两个栅栏等待毫秒数与前后两次的 `Rg*` 读数、16 个目的的比对；`-rga3reject` 另有预留区区间、`IOVA_RESV` 一项用的地址与开始时的两核 `Reject` 读数；`-rga3fault` 另有肇事地址与它的 `0xE02` 读数、复位与拷贝之后的两核 `Node`、`Start` 读数、第二轮占住作业的栅栏等待毫秒数。
- 末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n>`（第 1 节的说明）；三组各自单独运行，不进缺省组，三个开关彼此也互斥。

## 27. `-iep2`、`-iep2reject` 与 `-iep2fault` 组

三个组的结论行与第 26 节同形（`ITEM <名>: PASS|FAIL <说明>`，组体都在 `vdecprobe_iep2.h`）：

- `ITEM iep2 i1o1t 64x64: PASS`；失败时 `ITEM iep2 i1o1t 64x64: FAIL <原因>`，原因写提交返回码、没到点的栅栏、结果项的读数（`ReadOk` 为 0、判定不是 1、`INT_STS` 的 bit0 为 0、用户序号对不上，行尾写读数）、顶场的分类与第一个不同的偏移（`OTHER` 写期望与读到的那个字节）、整块仍是 `0xCC`（`UNCHANGED`），或变化的护栏页。
- `ITEM iep2 bypass 64x64: PASS`；失败时行尾同上（BYPASS 下顶场必须与输入逐字节相同）。
- `ITEM iep2 result 3 jobs: PASS`；失败时行尾写第几次提交的返回码、第三个作业的栅栏没到点，或某一项结果项不符（读数同 i1o1t）。
- `-iep2reject` 四项：`ITEM iep2reject drop-17c: PASS`、`iep2reject reset-bit21`、`iep2reject fmt-0x601`、`iep2reject iova-resv`（顺序同四张坏表）。失败时行尾写第一处不符：坏表的提交返回码、没到点的栅栏、顶场写了（字节偏移与读到的值）、`IepReject` 的增量不是 1（行尾写前后两个读数），或随后的好表比对不过。
- `-iep2fault` 两项：`ITEM iep2fault round: PASS`（肇事一轮的栅栏、`IepFault` 与 `IepReset` 的增量）、`iep2fault i1o1t-after`（重建设备后的 I1O1T 作业）。失败时行尾写肇事表的提交返回码、栅栏没到点、`IepFault` 或 `IepReset` 的增量不是 1（行尾写前后读数），或重建后的作业不符。
- `edge` 项不判通过与否，只写三行 `INFO`：`INFO  iep2 edge: frame 6144 bytes in a 8192-byte data area (the page rounding, no extra margin), fence reached|not reached after <ms> ms, submit nt=<码>, Verdict <n>, ReadOk <n>, INT_STS 0x<X>, IepFault rose by 1 (a page fault was reported)|stayed (no page fault)|cannot be read`（帧长 6144 按页取整成 8192 的数据区，6144～8191 也是已映射的 `0x80`）、`INFO  iep2 edge: VIDEO_STATE version <v>: IepStart <a>-><b>, IepDone <a>-><b>, IepFault <a>-><b>, IepReset <a>-><b>` 与一行说明：探针的每块分配在数据区之后都有一页已映射的护栏页，越界读要越过数据区才落到它上面，因此"源缓冲末尾紧贴未映射页"这一情形在探针里构造不出来。
- 跳过行：`SKIP iep2: no adapter of this driver was found (install the driver package)`（没有本驱动的适配器，整组跳过；另两组把组名换成 `iep2reject`、`iep2fault`）、`SKIP iep2: no node named IEP2 (nodes: …)`（名字表里没有 `IEP2`，括号里列出按节点序查到的其它节点与引擎类型）、`SKIP iep2reject iova-resv: the process has no kernel reservation (ResvSize = 0); the rule cannot be observed`（本进程没有内核预留区，只有这一项跳过）。名字对而引擎类型不是 4 时写 `ITEM iep2 node: FAIL node <序> is named IEP2 but its engine type is <类型>, want 4 (VIDEO_PROCESSING)`（另两组的 `ITEM` 名是 `iep2reject node`、`iep2fault node`）；其余准备失败（设备、上下文、命令缓冲、六块分配、预留区读不到、`0xE02` 找不到未映射地址）也写 `ITEM` 行并写出返回码或原因。
- `INFO` 行：找到节点后的名字与引擎类型、`0xE08` 第 10 版 IEP2 段的五项读数（`IepStart`、`IepDone`、`IepReject`、`IepFault`、`IepNode`；读不到第 10 版时写版本号并说明只判结果项与顶场）、每个上下文的六块地址与模式、每个作业完成后的 `Verdict`、`INT_STS` 与顶场的分类；`-iep2reject` 另有预留区区间、`IOVA_RESV` 一项用的地址与开始时的 `IepReject` 读数；`-iep2fault` 另有肇事地址与它的 `0xE02` 读数。
- 末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n>`（第 1 节的说明）；三组不进缺省组、与其它组互斥，三个开关之间可以同时给出（每个组各开一份适配器，电脑上三组各记一行 `SKIP`，`skip` 是三个组的总数）。

## 28. `-dump -mem` 与 `-scan -regs -mem` 的块图与表

`-dump -mem` 在 `-dump` 的行之外多写两类行：块图 `DUMPMAP` 与私有表 `DUMPMEM`。`-mem` 只与 `-dump`（可另加 `-c`）或 `-scan -regs` 同给；用法错误先写一行原因，再照别的用法错误写 `Usage` 与 `RESULT pass=0 fail=0 exit=64`，退出码 64：

| 用法 | 第一行 | 退出码 |
|---|---|---|
| `-mem`（没有 `-dump`，也没有 `-scan -regs`） | `vdecprobe: -mem is only valid together with -dump or -scan -regs` | 64 |
| `-dump -mem -vp9-regs <文件>` | `vdecprobe: -mem is not valid with -vp9-regs (the write tables are replaced from the text)` | 64 |

不带 `-mem` 时 `-dump` 的输出逐字节不变；带 `-c` 时生成的四个数据文件与不带 `-mem` 时逐字节相同（数据文件头里的生成命令写固定形式，不抄调用给的路径）。

`-scan -regs -mem` 的块图与表写在同一段被接受的帧上，块名、行形与次序和 `-dump -mem` 相同；停写与 `DUMPSTOP` 见一致性码流运行器文档的[「`-scan -regs` 的写表输出」](../conformance/reference.md)一节。

块图每块一行，写在该段第一帧的 `DUMP` 行之前；各块按地址升序，互不重叠：

```
DUMPMAP <段>: block <名> gpu=0x<基址> size=<字节>
```

`size` 是交给库的字节数，不含按 4 KiB 取整的尾部；表面块从亮度起到它自己的 colmv（或 mv 区）末尾。块名：H.264 是 `stream`、`priv`、`rcb` 与 `surface[<i>]`；HEVC 是 `stream`、`priv`、`rcb` 与 `surface[<i>]`；VP9 是 `stream`、`ctx`、`segmap`、`rcb`、`perframe` 与 `surface[<i>]`；AV1 是 `stream`、`dec`、`job`、`ref[<i>]` 与 `output[<i>]`（`ref` 是内部参考表面，亮度、色度与 mv 在同一块里）；MPEG-1/2 与 MPEG-4 是 `stream`、`aux`、`native[0]`～`native[3]` 与 `directmv`（只有 MPEG-4 有）；VP8 是 `stream`、`aux`、`segmap` 与 `surface[<i>]`；JPEG 是 `stream`、`table` 与 `output`。

MPEG 的三组块：`stream` 是这一段最长的一幅图像的码流字节数（与 `-mpeg2`、`-mpeg1`、`-mpeg4` 组那条路径的码流块同口径），`aux` 是量化表的长度（MPEG-1/2 256 字节、MPEG-4 128 字节），`native[<i>]` 是假地址的步长（每块 4 MiB），`directmv` 由寄存器库的原生布局给出。VP8 的 `stream` 是这一段最长的一帧的字节数，`aux` 是概率表的 1,208 字节，`segmap` 与 `surface[<i>]` 由寄存器库的原生布局给出。JPEG 的 `stream` 是码流缓冲的容量（码流加 64 字节余量，按 16 字节向上取整），`table` 是 1,280 字节的表缓冲，`output` 是这张图的 NV12 输出大小。

私有表每帧一组，写在该帧最后一条 `entry` 行之后（`-dump` 时在 `TEST` 行之前）：先一行表头，再按每行 64 字节写十六进制（128 个大写字符，最后一行可短，起点从 `+0x0` 起连续）：

```
DUMPMEM <段> frame <帧号>: table <名> reg=0x<偏移> off=0x<块内偏移> bytes=<字节数> crc=0x<CRC32>
DUMPMEM <段> frame <帧号>: table <名> +0x<起点> <十六进制>
```

`reg` 是指向这张表的地址寄存器的字节偏移（三位以上十六进制，同 `entry` 行）；`off` 是该寄存器的取值减去所在块的基址；`bytes` 是我方长度；`crc` 是这 `bytes` 个字节的 CRC32（多项式 0xEDB88320，与摘要行同一算法）。表只在该帧的地址寄存器取值非 0 时写：地址为 0 时硬件不读这张表。

| 格式 | 表名 | 寄存器 | 长度 | 所在块 |
|---|---|---|---|---|
| H.264 | `spspps` | `0x284` | 12,416 | `priv` |
| H.264 | `rps` | `0x28C` | 384 | `priv` |
| H.264 | `scaling` | `0x2D0` | 352 | `priv` |
| HEVC | `spspps` | `0x284` | 7,168 | `priv` |
| HEVC | `rps` | `0x28C` | 3,200 | `priv` |
| HEVC | `scaling` | `0x2D0` | 1,360 | `priv` |
| VP9 | `delta` | `0x280` | 8,192 | `perframe` |
| AV1 | `cdf` | `0x2B4` | 12,288 | `job` |
| AV1 | `film-grain` | `0x17C` | 13,056 | `dec` |
| AV1 | `global-model` | `0x14C` | 224 | `dec` |
| AV1 | `tile-info` | `0x29C` | 2,048 | `dec` |
| MPEG-1/2 | `qtable` | `0x0F4` | 256 | `aux` |
| MPEG-4 | `qtable` | `0x0F4` | 128 | `aux` |
| VP8 | `prob` | `0x0F4` | 1,208 | `aux` |
| JPEG | `table` | `0x024` | 1,280 | `table` |

H.264 与 HEVC 的三张表在 `priv` 块里的偏移是定值（H.264 是 0x1000、0x5000、0x6000，HEVC 是 0x7000、0x9000、0xA000）；VP9 的差分表在 `perframe` 块的偏移 0；AV1 的四张表在 `job` 与 `dec` 块里，块内偏移由库的布局按这一段的最大尺寸给出（`dec` 块里依次是五类行缓冲、全局运动、tile 信息、颗粒、MC 同步与全 0 的段图区）。

MPEG-1/2 与 MPEG-4 的量化表、VP8 的概率表都在 `aux` 块的偏移 0。JPEG 只写一张 1,280 字节的 `table`：量化表、霍夫曼 min code 表与霍夫曼值表三段在同一个表缓冲里（块内偏移依次是 0、384、704），只比整块的内容，`0x028` 与 `0x02C` 的块内偏移仍然比。

VP8 的分段图由硬件在解码时写，CPU 只在关键帧把它清 0，没有可比的内容，因此不写它的表；它的地址与地址字内的标志位仍然比：`0x220` 与 `0x224` 的 bit0、`0x254` 的 bit0～1 跟着地址写进同一个字，块归属按去掉这几位的地址判断（`0x254` 的 `0x20200003` 去掉掩码 `0x3` 后是 `0x20200000`，落在 `segmap` 块内，偏移 0）。

JPEG 的块图写在该张图的摘要行之前，`DUMPMEM` 的帧号恒为 0（`DUMPMEM jpeg-<名> frame 0: …`），摘要行本身不带帧号。

### HEVC 片头帧间预测的参考集行 `DUMPRPS`

`-scan -regs -mem` 的 HEVC 一支另写一种行：一帧被库接受（写了表）、且第一个片段的片头显式给出短期参考集并做帧间预测（`short_term_ref_pic_set_sps_flag` 为 0、`inter_ref_pic_set_prediction_flag` 为 1）时，在这一帧第一条 `DUMPMEM` 行之前写一行：

```
DUMPRPS <段> frame <k>: st_rps_idx=<n> ref_rps_idx=<RefRpsIdx> delta_rps=<deltaRps> num_delta=<d> used=<d+1 个 0/1> use_delta=<d+1 个 0/1> s0=<项> s1=<项>
```

| 字段 | 取值 |
|---|---|
| `<k>` | 与同一帧的 `DUMP`、`DUMPMEM` 行的帧号相同 |
| `st_rps_idx` | SPS 的 `num_short_term_ref_pic_sets`（片头的集合是第 n 个） |
| `ref_rps_idx` | H.265 式 (7-59)：`RefRpsIdx = st_rps_idx − (delta_idx_minus1 + 1)` |
| `delta_rps` | 式 (7-60)：`(1 − 2 × delta_rps_sign) × (abs_delta_rps_minus1 + 1)`，十进制带符号 |
| `num_delta` | 被引用集合的项数 `NumDeltaPocs[RefRpsIdx]` |
| `used`、`use_delta` | 片头的 `used_by_curr_pic_flag[j]` 与 `use_delta_flag[j]`，按 j = 0..`num_delta` 的次序连写成一串数字（例如 `11000`）；`use_delta_flag` 不出现时写推断值 1 |
| `s0`、`s1` | 探针按 SPS 的原集合与上面的语法、按式 (7-61)(7-62) 推出的本帧候选集合；每项写 `<DeltaPoc>:<UsedByCurrPic>`，逗号分隔，空集写 `-` |

例（一致性码流 `RAP_A_docomo_6` 第 88 幅）：

```
DUMPRPS RAP_A_docomo_6 frame 88: st_rps_idx=11 ref_rps_idx=0 delta_rps=4 num_delta=4 used=11000 use_delta=11000 s0=-4:1,-6:1 s1=-
```

全部取值来自探针自己的片头解析（`vdecprobe_hevc.h` 的 `HpheSliceParse` 把两组标志存进 `HPHE_SLICE.UsedByCurrPicFlag` 与 `UseDeltaFlag`），不取寄存器库的解析结果。寄存器对照测试台用这一行按 7.4.8 核对库写的 `rps` 表里被引用的集合，见对照台文档 [design.md](../reg-oracle/design.md) 的"HEVC 片头帧间预测的参考集"一节。其余帧、`-dump`、`-file` 与不带 `-mem` 的 `-scan` 不写这一行，`-dump -mem` 的输出不变。

## 29. `-enginetdr` 组

一项一行 `TEST enginetdr`。流程与判据的道理见 [design.md](design.md) 的"`-enginetdr`：系统的引擎复位路径"。之前的 `INFO` 行依次是：

| 行 | 内容 |
|---|---|
| `INFO  enginetdr: <n> of 32 1920x1080 I_PCM frame(s) submitted without waiting, last monitored fence value <v>[; the next returned <码>]` | 不等完成提交的帧数与最后一帧的监视栅栏值；中途有提交失败时带上它的返回码 |
| `INFO  enginetdr: D3DKMTEscape(D3DKMT_ESCAPE_TDRDBGCTRL, D3DKMT_TDRDBGCTRLTYPE_ENGINETDR, NodeOrdinal 1) returned <码>` | 转义的返回码（`0x00000000` 为受理） |
| `INFO  enginetdr: log (after <ms> ms): <结论行原文>` | 驱动的结论行，原文是 `W tdr: ResetEngine node 1 (video <单元型号>, <单元名>): last aborted fence <n>, <n> job(s) aborted so far, <n> video engine reset(s)` |
| `INFO  enginetdr: log: <行原文>` | 两引擎节点的 `W vdec: ResetEngine node 1: engine <a> and engine <b> are reset in turn (system request)`，与第一行复位完成行 `I vdec: engine reset (system request) done: <n> job(s) aborted (last fence <n>), …`；出现才写 |
| `INFO  enginetdr: last aborted fence <n>, the last of <k> job done line(s) of this process before the reset is fence <m> (…)` | 比较的两个数。没有完成行时改写 `no job done line of this process before the reset: last aborted fence <n> is not compared` |
| `INFO  enginetdr: monitored fence <v> reached\|not reached after <ms> ms (recorded only: …)` | 复位之后最后一帧的监视栅栏，只记录 |
| `INFO  enginetdr: …` | 重建设备的三行（`D3DKMTDestroyContext`、`D3DKMTDestroyDevice`、`D3DKMTCreateDevice` 与 `D3DKMTCreateContextVirtual` 的返回码）与重建之后那一帧的读数行 `the frame after the fault: passed\|failed; …`，行形与 `-fault` 组相同 |

`TEST enginetdr` 的结论：

| 结论行 | 条件 |
|---|---|
| `TEST enginetdr PASS` | 转义被受理，结论行出现并读得出中止栅栏号，中止栅栏号不小于复位之前的最后完成值（有完成行时），重建之后那一帧通过 |
| `TEST enginetdr SKIP  the system refused the simulated engine timeout: D3DKMTEscape(D3DKMT_ESCAPE_TDRDBGCTRL, D3DKMT_TDRDBGCTRLTYPE_ENGINETDR, NodeOrdinal 1) returned <码>` | 转义被拒；排着的帧仍然执行完 |
| `TEST enginetdr FAIL  no "tdr: ResetEngine node 1 (video ...)" line appeared within 10000 ms of the accepted escape; …(<n> frame(s) were queued, <k> job done line(s) of this process followed)` | 转义受理了，系统没有复位节点 1。`k` 与 `n` 相同时转义到达时作业已经做完 |
| `TEST enginetdr FAIL  the driver returned last aborted fence <n>, below fence <m> that the node completed before the reset (…)` | 中止栅栏号小于复位之前的最后完成值 |
| `TEST enginetdr FAIL  the ResetEngine line has no readable "last aborted fence <n>": <行原文>` | 结论行的格式不对 |
| 以上任一原因之后接 `; the device and context could not be rebuilt after the engine reset`、`; the decode buffers could not be created on the new device` 或 `; the 1920x1080 I_PCM frame after the rebuild did not pass` | 重建或之后那一帧失败；只有这一处失败时说明以 `; ` 开头 |

`-enginetdr` 与别的测试组、`-load`、`-file` 同时给出时首行是 `vdecprobe: -enginetdr runs alone (one simulated engine timeout per run, followed by a device rebuild)`，退出码 64。

## 30. `-frame-gap <毫秒>`

给了非 0 的间隔时，`-pcm` 与 `-h264` 各在组开头多一行，逐帧的 `TEST` 与 `INFO` 行不变：

```
INFO  pcm: each frame after the first is submitted <n> ms after the previous one completed (-frame-gap)
INFO  h264: each frame after the first is submitted <n> ms after the previous one completed (-frame-gap)
```

用法错误时首行是以下三种之一，随后输出用法说明与 `RESULT pass=0 fail=0 exit=2`，进程退出码为 2：

```
vdecprobe: -frame-gap has no milliseconds value; usage: -frame-gap <ms>, 0..10000 (with -pcm or -h264)
vdecprobe: -frame-gap milliseconds "<值>" is not a decimal integer in 0..10000; usage: -frame-gap <ms>, 0..10000 (with -pcm or -h264)
vdecprobe: -frame-gap requires -pcm or -h264 without -file; usage: -frame-gap <ms>, 0..10000
```

## 31. `-via d3d11`

```
vdecprobe <-h264|-hevc|-vp9|-av1> -file <码流> -via d3d11 [-obu annexb|section5] [-md5 <逐帧清单>] [-md5all <整段摘要>] [-save <目录>] [-anyadapter [-Luid <高>:<低>]]
```

用法行里 `-via d3d11` 单列一行（`[-via d3d11]`），说明行为 `-via d3d11  with -file and exactly one of -h264, -hevc, -vp9 or -av1: decode the stream through the D3D11 video decoder …`。与之同给的开关、互斥表、用法错误的原因串（退出码 64）、`INFO` 行、后端的原因与 `CONF` 行见[一致性码流测试的接口](../conformance/reference.md)的「`-via d3d11` 的用法」与「`CONF` 行」。不带 `-via` 时 `-file` 仍走直通方式，本文件各节的行形不变。
