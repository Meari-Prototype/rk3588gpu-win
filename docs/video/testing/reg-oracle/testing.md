# 寄存器对照测试台的测试

本文件写寄存器对照测试台的自测命令、自测检查项、当前读数、已知差异与布局字段的命中、未解释差异的判读与差异的判读方法。程序结构见 [design.md](design.md)，参数、输出行形与退出码见 [reference.md](reference.md)。

## 自测命令

在仓库根目录运行（PowerShell）。`<MPP>` 是 MPP 的源码根，`<MS>` 是寄存器库所在的 mesa 源码树，`<dump>` 是 `vdecprobe -dump` 的输出文件，`<dump-mem>` 是 `vdecprobe -dump -mem` 的输出文件，`<dump-regs>` 是 `vencprobe -dump -regs` 的输出文件，`<jdump-regs>` 是 `vencprobe -jdump -regs` 的输出文件，`<rdump>` 是 `vencprobe -rdump` 的输出文件。

```
pwsh -NoProfile -File mesa\tests\regoracle\build-regoracle.ps1 -Mpp <MPP>
mesa\tests\out\regoracle-x64\regoracle.exe -selftest
mesa\tests\out\regoracle-x64\regoracle.exe -mpp-info
mesa\tests\out\regoracle-x64\regoracle.exe -mpp-dump
mesa\tests\out\regoracle-x64\regoracle.exe -mpp-dump -mem
mesa\tests\out\regoracle-x64\regoracle.exe -mpp-dump -enc
mesa\tests\out\regoracle-x64\regoracle.exe -mpp-dump -enc -mem
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vdecprobe -Src <MS>
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vencprobe -Src <MS>
mesa\tests\out\x64\vdecprobe.exe -dump > <dump>
mesa\tests\out\x64\vdecprobe.exe -dump -mem > <dump-mem>
mesa\tests\out\x64\vencprobe.exe -dump -regs > <dump-regs>
mesa\tests\out\x64\vencprobe.exe -jdump -regs > <jdump-regs>
mesa\tests\out\x64\vencprobe.exe -rdump > <rdump>
mesa\tests\out\regoracle-x64\regoracle.exe -ours <dump-mem>
mesa\tests\out\regoracle-x64\regoracle.exe -ours <dump-regs>
mesa\tests\out\regoracle-x64\regoracle.exe -ours <jdump-regs>
mesa\tests\out\regoracle-x64\regoracle.exe -ours <rdump> [-v]
pwsh -NoProfile -File mesa\tests\regoracle\run-conf-oracle.ps1 -Out <目录> [-Only <段名,…>]
```

通过时的末行：

| 命令 | 末行 |
|---|---|
| 构建 | `BUILD-REGORACLE PASS mpp=7916c3cc000f mpp_files=159 own_files=8 warnings=0 machine=X64` |
| `-selftest` | `regoracle selftest: PASS (244 checks)`，退出码 0 |
| `-mpp-info` | `RESULT mpp-info exit=0` |
| `-mpp-dump` | `RESULT segments=58 jobs=386 segerr=0 exit=0` |
| `-mpp-dump -mem` | `RESULT segments=58 jobs=386 segerr=0 exit=0` |
| `-mpp-dump -enc` | `RESULT segments=17 jobs=125 segerr=0 exit=0` |
| `-mpp-dump -enc -mem` | `RESULT segments=17 jobs=125 segerr=0 exit=0`，另写四段八帧的十六张 `roi_base`、`roi_qp` 表 |
| `vdecprobe -dump` | `RESULT pass=396 fail=0 exit=0` |
| `vdecprobe -dump -mem` | `RESULT pass=396 fail=0 exit=0` |
| `vencprobe -dump -regs` | `RESULT pass=121 fail=0 exit=0` |
| `vencprobe -jdump -regs` | `RESULT pass=3 fail=0 exit=0` |
| `vencprobe -rdump` | `RESULT pass=8 fail=0 exit=0` |
| `-ours`（解码） | `RESULT segments=58 frames=396 compared=50125 equal=38763 absent_zero=270 addr_ok=9912 known=714 layout=466 unknown=0 mpp_only=0 mem_tables=517 mem_equal=398 mem_known=119 mem_unknown=0 addroff_ok=4771 addroff_known=94 addroff_layout=1775 addroff_unknown=0 segerr=0 exit=0` |
| `-ours`（编码） | `RESULT segments=11 frames=112 compared=153468 equal=149527 absent_zero=0 addr_ok=3584 known=357 layout=0 unknown=0 mpp_only=0 mem_tables=0 mem_equal=0 mem_known=0 mem_unknown=0 addroff_ok=0 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=0 exit=0` |
| `-ours`（ROI 编码） | `RESULT segments=4 frames=8 compared=11040 equal=10766 absent_zero=0 addr_ok=256 known=18 layout=0 unknown=0 mpp_only=0 mem_tables=16 mem_equal=12 mem_known=4 mem_unknown=0 addroff_ok=16 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=0 exit=0` |
| `-ours`（JPEG 编码） | `RESULT segments=2 frames=5 compared=920 equal=849 absent_zero=0 addr_ok=45 known=21 layout=5 unknown=0 mpp_only=0 mem_tables=0 mem_equal=0 mem_known=0 mem_unknown=0 addroff_ok=0 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=0 exit=0` |
| 清单运行 | 清单 75 份；VP9 一组 21 份的运行末行 `CONF-ORACLE streams=21 clean=19 unknown=0 trunc=1 segerr=1 exit=2`，HEVC 一组 21 份的运行末行 `CONF-ORACLE streams=21 clean=19 unknown=0 trunc=2 segerr=0 exit=0`，H.264 一组 18 份的运行末行 `CONF-ORACLE streams=18 clean=17 unknown=0 trunc=1 segerr=0 exit=0`，AV1 一组取此前 69 份完整运行的读数；每份另有 `CONF-ORACLE-STREAM` 一行，参数、行形与退出码见 [reference.md](reference.md) 的"清单运行"一节，各格式的汇总见"当前读数"的"一致性码流"一节 |

`-ours` 的 `exit` 由未解释的差异决定，不是构建或环境问题：内置的 58 段、编码的十一段、ROI 的四段与 JPEG 编码的两段当前都没有未解释的寄存器差异、内存表字节与地址偏移，退出码都是 0。出现任一未解释的差异时退出码是 1（判读见"未解释的差异"一节）。

清单运行的末行按各份的结论汇总：有份记工具错误时 `exit` 为 2，否则有份出现未解释的差异时为 1，否则为 0；有 `TRUNC` 行的份不算 `clean`，不影响退出码。

`-mpp-dump` 与 `-ours` 运行 MPP，标准错误里有 MPP 自己的日志与替身的失败桩原因行；标准输出只有本程序的行，取日志时两者分开重定向。`-dump -mem` 与 `-mpp-dump -mem` 只多出块图与私有表的字节，寄存器部分与不带 `-mem` 的运行相同。

## 自测检查项

`-selftest` 共 244 项，每项的期望见 [reference.md](reference.md) 的"自测的输出"一节。按对象分组：

| 对象 | 检查项 |
|---|---|
| POSIX 替身与 OS 层（10） | `mutex-recursive-static`、`cond-signal`、`cond-timedwait-30ms`、`once-two-threads`、`semaphore-post-wait`、`clock-monotonic`、`open-proc-compatible`、`open-dev-missing`、`stub-ioctl-mmap`、`os-malloc-aligned` |
| 假分配器与环形缓冲（5） | `fake-allocator-fd-sequence`、`fake-allocator-alignment`、`fake-allocator-zeroed`、`ring-alias`、`ring-resize-preserve` |
| 假平台（6） | `hwid-rkvdec`、`hwid-av1dec`、`hwid-vdpu2`、`hwid-jpegd`、`hwid-other-zero`、`ioctl-mpp-service-v1` |
| 编码 HAL 的登记（3） | `mpp-enc-hal-lookup`、`mpp-enc-hal-lookup-hevc`、`mpp-enc-hal-lookup-jpeg` |
| 设备替身（13） | `dev-reg-write`、`dev-reg-offset`、`dev-status-fill`、`dev-status-fill-av1`、`dev-status-fill-vdpu2`、`dev-status-fill-jpeg`、`dev-client-mask`、`dev-table-capture`、`dev-table-format-switch`、`dev-table-past-end`、`dev-table-unknown-fd`、`dev-table-zero`、`dev-av1-cdf-copy` |
| 设备替身的编码客户端（16） | `dev-enc-init`、`dev-enc-write-segments`、`dev-enc-status-fill`、`dev-enc-qp-sum-1080`、`dev-enc-qp-sum-missing`、`dev-enc-qp-sum-hevc`、`dev-enc-qp-sum-hevc-1080`、`dev-enc-qp-sum-hevc-4k`、`dev-enc-qp-sum-avc-unchanged`、`dev-enc-dec-unchanged`、`dev-jpege-init`、`dev-jpege-single`、`dev-jpege-delimit-4`、`dev-jpege-delimit-poll`、`dev-jpege-delimit-offsets`、`dev-jpege-bslen-override` |
| 段表与取包（9） | `segment-names-unique`、`segment-format-fields`、`stream-av1-packets`、`stream-hevc-length`、`segment-mpeg2-fields`、`stream-mpeg4-whole`、`stream-vp8-packets`、`stream-jpeg-big`、`stream-jpeg-buffer` |
| 编码段表、图样与配置的更新位（10） | `enc-seg-table`、`enc-seg-table-hevc`、`enc-seg-table-jpeg`、`enc-fill-pattern`、`enc-fill-pattern-1918`、`enc-cfg-flag-offsets`、`enc-cfg-roundtrip`、`enc-cfg-hevc-roundtrip`、`enc-cfg-jpeg-roundtrip`、`enc-jobs-per-frame` |
| 读入磁盘码流（6） | `file-ivf-vp9`、`file-ivf-av1`、`file-webm-vp9`、`file-annexb`、`file-container-mismatch`、`file-missing` |
| 读入 `-dump`（2） | `dump-parse-frames`、`dump-entry-count-mismatch` |
| 读入编码的 `-dump` 与编码段的比较（19） | `dump-parse-enc`、`dump-parse-enc-count`、`dump-parse-enc-addr-count`、`dump-parse-enc-hevc`、`dump-parse-enc-hevc-tail`、`dump-parse-enc-hevc-count`、`dump-parse-enc-jpeg`、`dump-parse-enc-jpeg-count`、`cmp-enc-equal`、`cmp-enc-diff`、`cmp-enc-hevc-equal`、`cmp-enc-hevc-diff`、`cmp-enc-hevc-table`、`cmp-enc-skip-intra`、`cmp-enc-skip-hevc-intra`、`cmp-enc-job-count`、`cmp-enc-jpeg-equal`、`cmp-enc-jpeg-diff`、`cmp-enc-skip-jpeg-single` |
| 读入 `-dump` 的停点（3） | `dump-parse-stop`、`dump-parse-stop-twice`、`dump-parse-stop-beyond` |
| 读入 `-dump -mem`（1） | `dump-parse-mem` |
| 比较器（32） | `cmp-equal`、`cmp-known-mask-full`、`cmp-known-mask-partial`、`cmp-addr-both-nonzero`、`cmp-addr-mpp-zero`、`cmp-absent-zero`、`cmp-ours-absent-nonzero`、`cmp-offset-outside-table`、`cmp-frame-count-mismatch`、`cmp-exit-codes`、`cmp-known-mpp-bits`、`cmp-known-ours-bits`、`cmp-known-cond`、`cmp-known-two-items`、`cmp-known-addr-mpp-zero`、`cmp-known-addr-mpp-nonzero`、`cmp-known-prev-seg-feature`、`cmp-layout-cover`、`cmp-layout-len`、`cmp-layout-byte`、`cmp-layout-window`、`cmp-layout-other-bits`、`cmp-layout-cond`、`cmp-layout-with-known`、`cmp-align-sequential`、`cmp-align-pictures`、`cmp-align-pictures-mismatch`、`cmp-align-declared`、`cmp-align-declared-zero`、`cmp-addrflag`、`cmp-addrflag-equal`、`cmp-addrflag-mpeg` |
| HEVC 参考槽的配对（7） | `cmp-hevc-ref-slot-order`、`cmp-hevc-ref-set-differs`、`cmp-hevc-ref-same-order`、`cmp-hevc-ref-valid-count`、`cmp-hevc-ref-valid-absent`、`cmp-hevc-ref-valid-high-mapped`、`cmp-hevc-ref-addroff-mapped` |
| H.264 参考槽的配对（10） | `cmp-h264-ref-slot-order`、`cmp-h264-ref-set-differs`、`cmp-h264-ref-same-order`、`cmp-h264-ref-valid-absent`、`cmp-h264-rps-dpb-map`、`cmp-h264-rps-dpb-conflict`、`cmp-h264-rps-frame-num`、`cmp-h264-spspps-lt-map`、`cmp-h264-spspps-lt-ident`、`cmp-h264-ref-map-empty` |
| HEVC 片头帧间预测的参考集（10） | `cmp-rpspred-same`、`cmp-rpspred-negative`、`cmp-rpspred-differ`、`cmp-rpspred-count`、`cmp-rpspred-padding`、`cmp-rpspred-foll`、`cmp-rpspred-dump`、`cmp-rpspred-absent`、`cmp-rpspred-outside`、`dump-parse-rps-errors` |
| HEVC 片头用 SPS 下标时的 Foll 项（9） | `cmp-rpsfoll-same`、`cmp-rpsfoll-five`、`cmp-rpsfoll-used`、`cmp-rpsfoll-differ`、`cmp-rpsfoll-extra`、`cmp-rpsfoll-single`、`cmp-rpsfoll-dumprps`、`cmp-rpsfoll-outside`、`cmp-rpsfoll-padding` |
| 比较器的截断、帧标识与上限（12） | `cmp-trunc-ours`、`cmp-trunc-zero`、`cmp-trunc-mpp`、`cmp-trunc-both`、`cmp-trunc-mpp-not-shorter`、`cmp-trunc-short`、`cmp-step-ok`、`cmp-step-off`、`cmp-step-field`、`cmp-step-mbaff`、`cmp-step-builtin`、`cmp-many-jobs` |
| 私有表的逐字节比较（14） | `cmp-mem-equal`、`cmp-mem-diff`、`cmp-mem-diff-verbose`、`cmp-mem-known-partial`、`cmp-mem-known-full`、`cmp-mem-crc-mismatch`、`cmp-mem-bytes-mismatch`、`cmp-mem-short`、`cmp-mem-one-side`、`cmp-mem-nomap`、`cmp-mem-byte-mask-table-cond`、`cmp-mem-ours-zero`、`cmp-mem-reg-cond`、`cmp-mem-whole-byte` |
| 地址偏移的比较（10） | `cmp-addroff-equal`、`cmp-addroff-stream`、`cmp-addroff-flag`、`cmp-addroff-unknown`、`cmp-addroff-known`、`cmp-addroff-place`、`cmp-addroff-cover-fails`、`cmp-addroff-cover-holds`、`cmp-addroff-outside`、`cmp-addroff-nomap` |
| VP9 地址落点（12） | `cmp-vp9-place-rotate`、`cmp-vp9-place-no-rotate-zero`、`cmp-vp9-place-refresh-not-er`、`cmp-vp9-place-intra-only`、`cmp-vp9-place-intra-only-off`、`cmp-vp9-place-resized`、`cmp-vp9-place-resized-off`、`cmp-vp9-place-rotate-wrong`、`cmp-vp9-place-plain`、`cmp-vp9-place-segmap-shrunk`、`cmp-vp9-place-wrong-block`、`known-place-wellformed-rejects` |
| H.264 与 HEVC 的 colmv 落点与配对（7） | `cmp-colmv-h264-place`、`cmp-colmv-hevc-place`、`cmp-colmv-luma-start`、`cmp-colmv-other-surface`、`cmp-colmv-off-by-align`、`cmp-colmv-pair-missing`、`layout-off-pair-wellformed` |
| ROI 的四段与配置块（13） | `tables-spec-enc-roi`、`dev-enc-table-capture`、`dev-enc-table-absent`、`dev-enc-qpsum-bias`；`enc-seg-table-roi`、`enc-roi-regions`、`enc-roi-gen-h264`；`dump-parse-enc-mem`、`cmp-enc-mem-equal`、`cmp-enc-mem-diff`、`cmp-enc-addroff-block`、`cmp-enc-addr-outside-block`、`cmp-dec-addr-outside-block` |
| 三张表本身（3） | `known-table-wellformed`、`known-mem-narrow-wellformed`、`tables-spec-wellformed` |

`-selftest` 不调 MPP 的解码：替身与比较器的正确性先单独证明。设备替身与比较器的检查用写在源码里的合成写表与合成捕获，不读内置码流。`known-table-wellformed` 核对随程序编进来的已知差异表、地址落点的已知差异表与两张布局表，`known-place-wellformed-rejects` 用四个写错的合成项核对地址落点表的检查能报出缺落点、缺条件组、条件组首条为空与偏移不是地址寄存器，VP9 地址落点的其余十一项用解码探针对五帧的读数（变分辨率容错码流 `vp90-2-21-resize_inter_320x180_5_1-2` 的第 1 帧、内置 `vp9-conf-lf-deltas` 的第 1 帧、`vp90-2-09-aq2` 的第 1 帧、`vp90-2-16-intra-only` 的第 1 帧与 `vp90-2-05-resize` 的第 3 帧）对落点规则与三组条件各做正反两例，H.264 与 HEVC 的 colmv 落点与配对的六项用解码探针对内置 `h264-main-b`、`hevc-main-1280x720`、`hevc-main10-320x240` 各第 2 帧的读数做正例与"指到亮度起点、指到另一表面的 colmv、偏移错 128 字节、缺配对寄存器"四个反例，`layout-off-pair-wellformed` 用三个写错的合成项核对偏移布局表的检查能报出 `SURFACE_COLMV` 用在单元 1 的格式 0～2 之外、配对寄存器不是地址寄存器与配对用在别的规则上，`known-mem-narrow-wellformed` 用四个写错的合成项核对同一套表检查能报出内存已知项收窄列的错误（未定义的标志位、表内字节越出规格长度、条件偏移不可写、不带标志却写了条件列），`tables-spec-wellformed` 核对表规格。

## 当前读数

同一份 `vdecprobe -dump` 与同一个 `<MS>` 上的完整运行，每段一行。下表是换内置 VP8 码流（`vp80-00-comprehensive-*` 换成自制的 `vp8-own-*`）之前的读数，VP8 与 MPEG 各段的数字随码流变，需在开发板上按新向量重测；各列的名称与判读不变：

| 段 | 帧数 | compared | equal | absent_zero | addr_ok | known | layout | unknown | mem_tables | mem_equal | mem_known | mem_unknown | addroff_ok | addroff_known | addroff_layout | addroff_unknown |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `pcm-176x144` | 2 | 328 | 218 | 0 | 100 | 4 | 6 | 0 | 4 | 2 | 2 | 0 | 66 | 0 | 34 | 0 |
| `pcm-1920x1080` | 2 | 328 | 224 | 0 | 100 | 4 | 0 | 0 | 4 | 2 | 2 | 0 | 66 | 0 | 34 | 0 |
| `h264-baseline` | 3 | 492 | 336 | 0 | 150 | 6 | 0 | 0 | 6 | 3 | 3 | 0 | 99 | 0 | 51 | 0 |
| `h264-main` | 3 | 492 | 336 | 0 | 150 | 6 | 0 | 0 | 6 | 3 | 3 | 0 | 99 | 0 | 51 | 0 |
| `h264-high` | 3 | 492 | 336 | 0 | 150 | 6 | 0 | 0 | 6 | 3 | 3 | 0 | 99 | 0 | 51 | 0 |
| `h264-main-b` | 4 | 656 | 448 | 0 | 200 | 8 | 0 | 0 | 8 | 4 | 4 | 0 | 132 | 0 | 68 | 0 |
| `vp9-conf-lf-deltas` | 32 | 5248 | 3523 | 160 | 1408 | 32 | 125 | 0 | 32 | 32 | 0 | 0 | 578 | 2 | 284 | 0 |
| `vp9-conf-size-66x66` | 11 | 1804 | 1213 | 55 | 484 | 11 | 41 | 0 | 11 | 11 | 0 | 0 | 200 | 2 | 95 | 0 |
| `vp9-conf-10bit-yuv420` | 11 | 1804 | 1213 | 55 | 484 | 11 | 41 | 0 | 11 | 11 | 0 | 0 | 200 | 2 | 95 | 0 |
| `hevc-main-320x240` | 8 | 1312 | 871 | 0 | 408 | 9 | 24 | 0 | 16 | 7 | 9 | 0 | 264 | 0 | 136 | 0 |
| `hevc-main-1280x720` | 8 | 1312 | 887 | 0 | 408 | 9 | 8 | 0 | 16 | 0 | 16 | 0 | 256 | 0 | 144 | 0 |
| `hevc-main10-320x240` | 6 | 984 | 653 | 0 | 306 | 7 | 18 | 0 | 12 | 5 | 7 | 0 | 198 | 0 | 102 | 0 |
| `av1-1-b8-01-size-66x66` | 2 | 436 | 277 | 0 | 117 | 38 | 4 | 0 | 6 | 6 | 0 | 0 | 26 | 0 | 29 | 0 |
| `av1-1-b8-01-size-196x196` | 2 | 436 | 277 | 0 | 117 | 38 | 4 | 0 | 6 | 6 | 0 | 0 | 26 | 0 | 29 | 0 |
| `av1-1-b8-04-cdfupdate` | 2 | 436 | 277 | 0 | 117 | 38 | 4 | 0 | 6 | 6 | 0 | 0 | 26 | 0 | 29 | 0 |
| `av1-1-b8-06-mfmv` | 4 | 872 | 569 | 0 | 255 | 40 | 8 | 0 | 12 | 12 | 0 | 0 | 66 | 0 | 65 | 0 |
| `av1-1-b8-23-film_grain-50` | 11 | 2398 | 1581 | 0 | 738 | 57 | 22 | 0 | 43 | 43 | 0 | 0 | 206 | 0 | 201 | 0 |
| `av1-1-b10-00-quantizer-40` | 2 | 436 | 273 | 0 | 117 | 40 | 6 | 0 | 6 | 6 | 0 | 0 | 24 | 0 | 31 | 0 |
| `av1-1-b10-23-film_grain-50` | 11 | 2398 | 1559 | 0 | 738 | 68 | 33 | 0 | 43 | 43 | 0 | 0 | 195 | 0 | 212 | 0 |
| `av1-1-b8-16-intra_only-intrabc-extreme-dv` | 2 | 436 | 292 | 0 | 138 | 2 | 4 | 0 | 6 | 6 | 0 | 0 | 42 | 0 | 34 | 0 |
| `mpeg2-matrixbench` | 10 | 1070 | 960 | 0 | 80 | 10 | 20 | 0 | 10 | 0 | 10 | 0 | 60 | 10 | 0 | 0 |
| `mpeg2-sony-ct3` | 10 | 428 | 382 | 0 | 32 | 6 | 8 | 0 | 4 | 0 | 4 | 0 | 24 | 4 | 0 | 0 |
| `mpeg2-field` | 8 | 856 | 770 | 0 | 64 | 8 | 14 | 0 | 8 | 0 | 8 | 0 | 48 | 8 | 0 | 0 |
| `mpeg2-matrixbench-both` | 10 | 1070 | 960 | 0 | 80 | 10 | 20 | 0 | 10 | 0 | 10 | 0 | 60 | 10 | 0 | 0 |
| `mpeg1-zelda` | 10 | 1070 | 958 | 0 | 80 | 14 | 18 | 0 | 10 | 0 | 10 | 0 | 60 | 10 | 0 | 0 |
| `mpeg1-japad` | 10 | 1070 | 958 | 0 | 80 | 14 | 18 | 0 | 10 | 0 | 10 | 0 | 60 | 10 | 0 | 0 |
| `mpeg1-zelda-both` | 10 | 1070 | 958 | 0 | 80 | 14 | 18 | 0 | 10 | 0 | 10 | 0 | 60 | 10 | 0 | 0 |
| `mpeg4-demo` | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `mpeg4-packed` | 12 | 1284 | 1174 | 0 | 96 | 12 | 2 | 0 | 12 | 12 | 0 | 0 | 95 | 1 | 0 | 0 |
| `vp8-own-001` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-002` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 9 | 1 | 0 | 78 | 2 | 0 | 0 |
| `vp8-own-003` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 9 | 1 | 0 | 78 | 2 | 0 | 0 |
| `vp8-own-004` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-005` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 9 | 1 | 0 | 78 | 2 | 0 | 0 |
| `vp8-own-006` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-007` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 89 | 1 | 0 | 0 |
| `vp8-own-008` | 2 | 220 | 188 | 0 | 30 | 2 | 0 | 0 | 2 | 2 | 0 | 0 | 15 | 1 | 0 | 0 |
| `vp8-own-009` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 9 | 1 | 0 | 78 | 2 | 0 | 0 |
| `vp8-own-010` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-011` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-012` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-013` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-014` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 9 | 1 | 0 | 78 | 2 | 0 | 0 |
| `vp8-own-015` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `vp8-own-016` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 8 | 2 | 0 | 87 | 3 | 0 | 0 |
| `vp8-own-017` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 89 | 1 | 0 | 0 |
| `vp8-own-018` | 10 | 1100 | 940 | 0 | 150 | 10 | 0 | 0 | 10 | 10 | 0 | 0 | 79 | 1 | 0 | 0 |
| `jpeg-testorig` | 1 | 17 | 11 | 0 | 5 | 1 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-ticket267` | 1 | 17 | 10 | 0 | 5 | 2 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-image-small` | 1 | 17 | 10 | 0 | 5 | 2 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-mjpeg-field` | 1 | 17 | 10 | 0 | 5 | 2 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-landscape5` | 1 | 17 | 9 | 0 | 5 | 3 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-20242` | 1 | 17 | 11 | 0 | 5 | 1 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-ycbcr444` | 1 | 17 | 9 | 0 | 5 | 3 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-ycbcr420-dri4` | 1 | 17 | 11 | 0 | 5 | 1 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-gray` | 1 | 17 | 11 | 0 | 5 | 1 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-crtab0` | 1 | 17 | 9 | 0 | 5 | 3 | 0 | 0 | 1 | 0 | 1 | 0 | 5 | 0 | 0 | 0 |
| `jpeg-big-4096` | 1 | 17 | 11 | 0 | 5 | 1 | 0 | 0 | 1 | 1 | 0 | 0 | 5 | 0 | 0 | 0 |

合计：

```
RESULT segments=58 frames=396 compared=50125 equal=38763 absent_zero=270 addr_ok=9912 known=714 layout=466 unknown=0 mpp_only=0 mem_tables=517 mem_equal=398 mem_known=119 mem_unknown=0 addroff_ok=4771 addroff_known=94 addroff_layout=1775 addroff_unknown=0 segerr=0 exit=0
```

- 每段的 `compared` 等于后六项之和，`RESULT` 的各项是各段之和。
- `absent_zero` 只出现在 VP9 的三段，每帧 5 个：我方写 0 的 POC 高位段（`0x320`～`0x330`），MPP 的 VP9 HAL 不写这一段。
- 已知差异表命中 714 个解码寄存器、357 个 H.264 与 HEVC 编码寄存器、21 个 JPEG 编码寄存器、88 次地址偏移，地址落点的已知差异表 2 项命中 6 次地址偏移，布局表 32 项命中 466 个解码寄存器与 5 个 JPEG 编码寄存器；未解释 0 个（解码各段）、0 个（编码：`base_176x144` 的 10 处 `cabac_init_idc` 已记入已知差异 `h264-enc-cavlc-cabac-init-idc`）与 0 个（JPEG 编码）；逐项命中见下面两节。
- 私有表两边都有 517 张：逐字节相同 398 张，不同的字节全在已知区间里 119 张，有未解释的不同字节 0 张；内存已知表 442 项。地址偏移比了 6,640 次：偏移相等 4,771 次，已知差异放通 94 次（地址偏移类 88 次、地址落点 6 次），偏移布局放通 1,775 次，未解释 0 次；偏移布局表 75 项（32 项 `PLACE`、2 项 `COVER`、2 项 `SEGMAP`、39 项 `SURFACE_COLMV`）。
- 旧格式与 JPEG 的 38 段里，已知差异是两处启动位（VDPU121 与 rkjpegd 的 `DEC_E`）、MPEG-2 的隔行标志位与场图的场序位、MPEG-1 不用的方向的 f_code、JPEG 的表选择与转 NV12 的补齐位与色度行距；布局命中在 MPEG-1/2 的码流长度（`0x0CC`）与起始位（`0x1E8`）和 MPEG-4 的码流窗口（同两个寄存器合起来核对），两边从各自的码流位置算这两个数。

### 编码

编码表二十段（H.264 九段、HEVC 八段、JPEG 三段），按三份输入比较：H.264 与 HEVC 的十一段（单元 3，格式 `0x100` 与 `0x101`，固定 QP）由 `regoracle.exe -ours <dump-regs>` 与同一份 `vencprobe -dump -regs` 比较；ROI 的四段（同两个格式，相对与绝对 QP 图）由 `regoracle.exe -ours <rdump>` 与同一份 `vencprobe -rdump` 比较，这一份另有块图与两张配置块；JPEG 的两段（单元 6，格式 `0x402`，质量 90）由 `regoracle.exe -ours <jdump-regs>` 与同一份 `vencprobe -jdump -regs` 比较。`-mpp-dump -enc` 覆盖其中十七段、125 个作业：三段不比，各写一行 `SKIP`。

H.264 与 HEVC 的十一段每段一行：

| 段 | 帧数 | compared | equal | absent_zero | addr_ok | known | layout | unknown | mem_* | addroff_* |
|---|---|---|---|---|---|---|---|---|---|---|
| `base_176x144` | 10 | 13,410 | 13,041 | 0 | 320 | 39 | 0 | 10 | 0 | 0 |
| `main_352x288` | 30 | 40,230 | 39,151 | 0 | 960 | 119 | 0 | 0 | 0 | 0 |
| `high_1280x720` | 10 | 13,410 | 13,061 | 0 | 320 | 29 | 0 | 0 | 0 | 0 |
| `high_1920x1080` | 10 | 13,410 | 13,061 | 0 | 320 | 29 | 0 | 0 | 0 | 0 |
| `qp_176x144` | 6 | 8,046 | 7,831 | 0 | 192 | 23 | 0 | 0 | 0 | 0 |
| `edge` | 4 | 5,364 | 5,222 | 0 | 128 | 14 | 0 | 0 | 0 | 0 |
| `hevc_176x144` | 10 | 14,190 | 13,848 | 0 | 320 | 22 | 0 | 0 | 0 | 0 |
| `hevc_1280x720` | 10 | 14,190 | 13,848 | 0 | 320 | 22 | 0 | 0 | 0 | 0 |
| `hevc_1920x1080` | 10 | 14,190 | 13,848 | 0 | 320 | 22 | 0 | 0 | 0 | 0 |
| `hevc_1918x1078` | 10 | 14,190 | 13,848 | 0 | 320 | 22 | 0 | 0 | 0 | 0 |
| `hevc_4096x2304` | 2 | 2,838 | 2,768 | 0 | 64 | 6 | 0 | 0 | 0 | 0 |

```
RESULT segments=11 frames=112 compared=153468 equal=149527 absent_zero=0 addr_ok=3584 known=357 layout=0 unknown=0 mpp_only=0 mem_tables=0 mem_equal=0 mem_known=0 mem_unknown=0 addroff_ok=0 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=0 exit=0
```

- 每帧的可写偏移 H.264 六段是 1,341 个、HEVC 五段是 1,419 个；地址表两种格式共用，每帧比 24 个基础段与 8 个 OSD 的地址寄存器共 32 次。H.264 六段 70 帧合计 93,870 次寄存器比较与 2,240 次地址比较，HEVC 五段 42 帧合计 59,598 次与 1,344 次，十一段共 153,468 次与 3,584 次；地址只比两边是否都写了非 0。
- 编码探针的 `-dump -regs` 没有 `DUMPMAP` 与 `DUMPMEM`，内存表与地址偏移（`mem_*`、`addroff_*`）各项都是 0，`RESULT` 之前写一行 `NOMEM`。
- 不比的编码段写 `SKIP` 行，不计入 `segments=` 与 `frames=`：`intra_352x288` 与 `hevc_intra_352x288` 两行（MPP 把每个帧内帧都编成 IDR 帧，这两段的两帧非 IDR 帧内帧——H.264 是 I、HEVC 是 CRA——没有对应的作业）。
- 没有未解释的差异：`base_176x144` 的 `0x3BC` 那 10 处（`cabac_init_idc`）按已知差异 `h264-enc-cavlc-cabac-init-idc` 记 `known`，见"已知差异的命中"一节。

JPEG 的两段每段一行：

| 段 | 帧数 | compared | equal | absent_zero | addr_ok | known | layout | unknown | mem_* | addroff_* |
|---|---|---|---|---|---|---|---|---|---|---|
| `jpege_parts4_1920x1080` | 4 | 736 | 680 | 0 | 36 | 16 | 4 | 0 | 0 | 0 |
| `jpege_small_1280x720` | 1 | 184 | 169 | 0 | 9 | 5 | 1 | 0 | 0 | 0 |

```
RESULT segments=2 frames=5 compared=920 equal=849 absent_zero=0 addr_ok=45 known=21 layout=5 unknown=0 mpp_only=0 mem_tables=0 mem_equal=0 mem_known=0 mem_unknown=0 addroff_ok=0 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=0 exit=0
```

- 每帧写 184 个寄存器（`0x000`～`0x2DC`），`jpege_parts4_1920x1080` 的四段是四个作业、各 184 个，`jpege_small_1280x720` 是不分段的一个作业；两段合计 920 次寄存器比较与 45 次地址比较。地址表是单元 6 的 10 个偏移，两边都写非 0 或都写 0 的记 `addr_ok`。
- 已知差异 21 次、布局 5 次、未解释 0 次，逐项见"已知差异的命中""布局字段的命中"与"JPEG 编码的两处差异"三节。
- 不比的 `jpege_single_1920x1080` 写一行 `SKIP`，不计入 `segments=` 与 `frames=`：MPP 在 RK3588 上把大于 1280×720 的图一律分成四段，不分段的那个作业没有对应的 MPP 作业。

### ROI 的编码段

四段（`roi_h264_rel_1920x1080`、`roi_h264_abs_1920x1080`、`roi_hevc_rel_1920x1080`、
`roi_hevc_abs_1920x1080`）由 `regoracle.exe -ours <rdump>` 与同一份 `vencprobe -rdump` 比较：每段两帧
（IDR、P），帧 QP 30，帧 0 的矩形与 64 对齐（P）、帧 1 只与 16 对齐（Q），相对段矩形内 −6、绝对段矩形内
22、绝对段矩形外 30。每段一行：

| 段 | 帧数 | compared | equal | absent_zero | addr_ok | known | layout | unknown | mem_tables | mem_equal | mem_known | mem_unknown | addroff_ok | addroff_known | addroff_layout | addroff_unknown |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `roi_h264_rel_1920x1080` | 2 | 2,682 | 2,613 | 0 | 64 | 5 | 0 | 0 | 4 | 4 | 0 | 0 | 4 | 0 | 0 | 0 |
| `roi_h264_abs_1920x1080` | 2 | 2,682 | 2,613 | 0 | 64 | 5 | 0 | 0 | 4 | 4 | 0 | 0 | 4 | 0 | 0 | 0 |
| `roi_hevc_rel_1920x1080` | 2 | 2,838 | 2,770 | 0 | 64 | 4 | 0 | 0 | 4 | 2 | 2 | 0 | 4 | 0 | 0 | 0 |
| `roi_hevc_abs_1920x1080` | 2 | 2,838 | 2,770 | 0 | 64 | 4 | 0 | 0 | 4 | 2 | 2 | 0 | 4 | 0 | 0 | 0 |

```
RESULT segments=4 frames=8 compared=11040 equal=10766 absent_zero=0 addr_ok=256 known=18 layout=0 unknown=0 mpp_only=0 mem_tables=16 mem_equal=12 mem_known=4 mem_unknown=0 addroff_ok=16 addroff_known=0 addroff_layout=0 addroff_unknown=0 segerr=0 exit=0
```

- 每帧比 1,341 个（H.264）或 1,419 个（HEVC）可写偏移，八帧共 11,040 次；地址表两种格式各 32 个偏移，
  八帧共 256 次，都是 `addr_ok`。八帧各写两张配置块（`roi_base`、`roi_qp`），共十六张。
- 已知差异 18 次全是前几批登记过的项，没有为 ROI 新登记寄存器项：H.264 两段各 5 次（`0x038`、`0x3B8`
  每帧各一次，`0x3B0` 在帧 1 一次），HEVC 两段各 4 次（`0x034`、`0x038` 与 `0x374` 在帧 0，`0x038` 在帧
  1）。八个区的 QP 上下限（`0x1030`～`0x103C`）与 `0x0300` 的 `roi_en`、`0x0390` 的 `roi_qp_en`、
  `0x02C8` 与 `0x02CC` 两边相同，因此没有 ROI 的寄存器差异。
- 没有未解释的差异：HEVC 两段的 `0x1720`、`0x1728` 第四字节两边都是 16（帧内代价权重行的第 8 个值），
  逐位相同。
- 内存表：十六张里十二张逐字节相同（H.264 的八张全相同，HEVC 的两段各帧 0 的八张也相同），四张的
  不同字节全在已知区间里，记 `mem_known`：HEVC 两段的帧 1 各两张，区间是 `h265-roi-partial-ctu-base`
  与 `h265-roi-partial-ctu-qp`，即矩形只盖住一部分的 CTU 31、32、61、62 里的分裂位与各层单元的 QP 项
  （见 design.md 的"已知差异"与 hevc-regs 的 `reference.md` 第 13.3 节）。
- 偏移：两块配置块的地址落在以它们命名的块里，两边的缓冲内偏移都是 0，八帧共 16 次 `addroff_ok`；
  同一帧里输入、码流与重建帧的地址是固定的假地址，不落在任何一块里，仍按"只比有没有写"计入
  `addr_ok`，不是工具错误（`design.md` 的"比较口径"一节"地址偏移"）。

### 已知差异的命中

"内置段"一列是上面那份 58 段运行的命中，"一致性码流"一列是"一致性码流"一节那次完整运行 69 份的命中之和（逐份带 `-v` 运行、按行尾的 `known=<标识>` 计数）；`h264-error-intra-mode`、`h264-scaling-list-addr`、`h264-spspps-scaling-addr`、`h264-ref-slot-order`、`timeout-tier-h264` 五项与 `hevc-ref-slot-order` 的"一致性码流"一列是清单里 H.264 一组 18 份带 `-v` 运行的命中之和（`hevc-ref-slot-order` 另加上 HEVC 一组 21 份的同一份运行；`MR1_BT_A` 现在是整段写表）。两项 VP9 地址落点的"一致性码流"一列是清单里 VP9 一组 21 份带 `-v` 运行的命中之和。`hevc-rps-sps-foll-omitted` 的"一致性码流"一列是清单里 H.264 与 HEVC 的 39 份的命中：只有 `RPS_D_ericsson_6` 的第 6、16、59 帧 3 张 `rps` 表，其余各行不含后加入清单的 `RPS_B_qualcomm_5`、`RPS_D_ericsson_6`、`RPS_E_qualcomm_5` 三份。`vp9-prev-seg-feature-cleared` 的"一致性码流"一列同样是同一份 VP9 一组 21 份运行的命中：只有 `vp90-2-21-resize_inter_320x180_5_1-2` 的第 11～29 帧，每帧 `0x110` 与 `0x114` 两处。

| 标识 | 格式 | 偏移 | 内置段 | 一致性码流 | 出处 |
|---|---|---|---|---|---|
| `timeout-tier-h264`、`timeout-tier-hevc`、`timeout-tier-vp9` | H.264、HEVC、VP9 | `0x080` | 17、22、54 | 1,139、1,586、605 | `common/reference.md` 第 1.1 节；`vp9/design.md` |
| `vp9-prev-seg-feature-cleared` | VP9 | `0x110`～`0x128`（段 1～7 的上一帧 feature），同一帧 `0x10C` 两边都为 0 | 0 | 38 | `vp9/reference.md` 第 100 行 |
| `h264-error-intra-mode` | H.264 | `0x054` bit1 | 0 | 49 | `h264/reference.md` 第 264 行 |
| `h264-scaling-list-addr` | H.264 | `0x2D0`（地址） | 17 | 794 | `h264/reference.md` 第 267 行 |
| `h264-idr-stale-refs` | H.264 | `0x10C`～`0x198`（reg067～102：参考 POC 与参考信息位）、`0x320`～`0x32C`（POC 高位），IDR | 0 | 7 | `h264/reference.md` 第 277 行 |
| `hevc-poc-high-empty-slot` | HEVC | `0x324` | 3 | 64 | `hevc/reference.md` 第 538 行 |
| `hevc-ref-slot-order` | HEVC | 参考槽的 POC、有效位、POC 高位、地址与 colmv 地址（按 POC 配对后相同） | 0 | 306 | `hevc/reference.md` 第 544 行 |
| `h264-ref-slot-order` | H.264 | 参考槽的场 POC、参考信息位、POC 高位、地址与 colmv 地址，`rps` 表的 DPB 下标与 `spspps` 表的长期参考位图（按配对后相同） | 0 | 760（寄存器 658、私有表 102） | `h264/reference.md` 第 234 行 |
| `av1-ref-scale-enable` | AV1 | `0x014` bit0 | 29 | 35 | `av1/reference.md` 第 717 行 |
| `av1-intra-force-integer-mv` | AV1 | `0x014` bit3，帧内帧 | 9 | 52 | `av1/reference.md` 第 331 行 |
| `av1-film-grain-apply` | AV1 | `0x01C` bit7 | 20 | 20 | `av1/reference.md` 第 1043 行 |
| `av1-intra-mf-types` | AV1 | `0x024` bit5～13，帧内帧 | 7 | 50 | `av1/reference.md` 第 803 行 |
| `av1-invalid-ref-size`、`av1-invalid-ref-scale` | AV1 | `0x084`～`0x0B8` 的十四个 | 49、49 | 350、350 | `av1/reference.md` 第 9.4 节 |
| `av1-intra-ref-addr` | AV1 | 七个参考的亮度、色度与 mv 地址低半（地址），帧内帧 | 147 | 1,050 | `av1/reference.md` 第 733、737 行 |
| `av1-pp-format-p010` | AV1 | `0x508` bit18～22 | 13 | 15 | `av1/reference.md` 第 101 行 |
| `vdpu121-start-bit`、`vdpu121-pic-interlace` | MPEG-1/2、MPEG-4、VP8 | `0x0E4` bit0（四种格式）、bit17（MPEG-2） | 246、2 | 0、0 | `legacy/design.md` 第 85、72 行 |
| `mpeg2-field-tff` | MPEG-2 | `0x1E0` bit5，场图 | 2 | 0 | `legacy/design.md` 第 81 行 |
| `mpeg1-fcode-fwd-unused`、`mpeg1-fcode-bwd-unused` | MPEG-1 | `0x220` bit11～18（I 图）、bit3～10（非 B 图） | 3、12 | 0、0 | `legacy/design.md` 第 79 行 |
| `rkjpegd-start-bit` | JPEG | `0x004` bit0 | 11 | 0 | `jpeg/reference.md` 第 230 行 |
| `jpeg-yuv-out-format` | JPEG | `0x008` bit29～27 | 4 | 0 | `jpeg/reference.md` 第 250 行 |
| `jpeg-nv12-fill-down`、`jpeg-nv12-uv-stride` | JPEG | `0x008` bit24（4:2:2）、`0x014` bit31～16（4:4:4） | 2、1 | 0、0 | `jpeg/design.md` 第 43 行 |
| `jpeg-qtables-sel`、`jpeg-htables-sel` | JPEG | `0x010` bit9～8、bit13～12 | 1、1 | 0、0 | `jpeg/design.md` 第 69、70 行 |
| `jpeg-qtbl-len`、`jpeg-htbl-mincode-len`、`jpeg-htbl-value-len` | JPEG | `0x01C` bit4～0、bit12～8、bit21～16 | 1、1、1 | 0、0、0 | `jpeg/design.md` 第 69、70 行 |
| `h264-spspps-scaling-addr` | H.264 | `spspps` 表每格第 40～42 字节（格 48 字节，PPS 段的位 64～87） | 17 | 1,088 | `h264/reference.md` 第 76 行 |
| `h264-idr-stale-frame-num` | H.264 | `rps` 表第 2～3 字节（第 1 个参考槽的 frame_num 折算值），我方整项为 0 且 IDR | 0 | 1 | `h264/reference.md` 第 277 行 |
| `hevc-tiles-off-lf-across-tiles` | HEVC | `spspps` 表每格第 24 字节 bit1（PPS 位 193），同一格第 23 字节 bit6 两边都为 0（tile 关闭） | 22 | 1,362 | `hevc/reference.md` 第 225 行 |
| `hevc-rps-sps-lt-candidates`、`hevc-rps-sps-st-sets` | HEVC | `rps` 表第 0～127 字节的 32 个长期项、第 128～3199 字节的 64 个短期集合，每项我方整项为 0 | 0、10 | 500、1,562 | `hevc/reference.md` 第 479 行 |
| `hevc-rps-inter-pred-set` | HEVC | `rps` 表里片头帧间预测引用的集合 `st[RefRpsIdx]`（第 128 + 48 × `RefRpsIdx` 字节起的 48 字节），两边按 7.4.8 推出的本帧候选集合相同 | 0 | 141 | `hevc/reference.md` 第 7.3 节 |
| `hevc-rps-sps-foll-omitted` | HEVC | `rps` 表里我方唯一一组非 0 的 `st[k]`（第 128 + 48 × k 字节起的 48 字节），没有 `DUMPRPS` 的帧；两边用于本帧的项逐项相同，我方只少不用于本帧的项 | 0 | 3 | `hevc/reference.md` 第 474 行 |
| `vp8-key-frame-ref-probs` | VP8 | `prob` 表第 1～3 字节，关键帧（reg057 bit14 为 0） | 7 | 0 | `legacy/reference.md` 第 418 行 |
| `mpeg2-qtable-chroma`、`mpeg1-qtable-chroma` | MPEG-2、MPEG-1 | `qtable` 表第 128～255 字节（色度两张） | 32、30 | 0、0 | `legacy/design.md` 第 58 行 |
| `jpeg-huffman-third-mincode`、`jpeg-huffman-third-values` | JPEG | `table` 表第 576～671、1088～1279 字节（第三个分量的两组霍夫曼表） | 1、1 | 0、0 | `jpeg/reference.md` 第 210 行 |
| `mpeg2-stream-base`、`mpeg1-stream-base` | MPEG-2、MPEG-1 | `0x100`（地址偏移） | 32、30 | 0、0 | `legacy/design.md` 第 85 行 |
| `mpeg4-stream-base` | MPEG-4 | `0x100`（地址偏移） | 1 | 0 | `legacy/design.md` 第 128 行 |
| `vp8-key-frame-ref` | VP8 | `0x20C`（地址偏移） | 25 | 0 | `legacy/design.md` 第 203 行 |
| `vp9-segmap-last-zero` | VP9 | `0x2A0`（地址落点：我方在 `ctx` 块偏移 40960；帧内帧、容错帧或宽高变化一组成立） | 3 | 257 | `vp9/design.md` 第 70、90 行 |
| `vp9-prev-colmv-self` | VP9 | `0x2A8`（地址落点：我方与 `0x20C` 同址；帧内帧或容错帧一组成立） | 3 | 252 | `vp9/design.md` 第 70、91 行 |

出处一列写 `docs/video/decode-regs/` 下的文档，与 `regoracle_known.h` 各项的 `Source` 相同。两项 VP9 地址落点登记在 `regoracle_known.h` 的地址落点表（`RoKnownPlace`）：文档写的是帧内帧与容错帧（`vp9-segmap-last-zero` 另含宽高变化的帧）。条件分三组，任一组成立即成立：帧内帧一组是 reg103（`0x19C`）bit23 `intra_only` 为 1；容错帧一组是 reg075（`0x12C`）bit15 `segment_id_update` 为 1，且 reg103 bit21 `refresh_en`、bit22 `prob_save_en` 都为 0；宽高变化一组是 reg075 bit19 `size_match` 为 0，只用于 `vp9-segmap-last-zero`。三组各自对应本库写表的同一位（`vcodec_vp9.c` 的 `write_param`，取值来自 `vcodec_vp9_state.c`），MPP 写同样的位。帧内帧一组与宽高变化一组与本库的判定一一对应，没有偏宽。容错位由硬件自己从码流解析，写表里没有；容错帧上本库强制 `frame_parallel_decoding_mode` 为 1、`refresh_frame_context` 为 0，因此 bit21、bit22 为 0 只是容错帧的必要条件。由此两项各自比文档宽的帧是：`vp9-segmap-last-zero` 多放了不容错、不是帧内帧、宽高不变、段使能并 `update_map`、`frame_parallel_decoding_mode` 为 1 且 `refresh_frame_context` 为 0 的帧；`vp9-prev-colmv-self` 多放了不容错、不是帧内帧、`frame_parallel_decoding_mode` 为 1、`refresh_frame_context` 为 0，且段使能并 `update_map` 或宽高变化的帧。宽高变化而不容错的帧按 VP9 的设计取上一帧的 colmv，因此 `vp9-prev-colmv-self` 不取宽高变化一组。两项命中的差额（257 与 252）是宽高变化而不容错的帧。`hevc-ref-slot-order` 不是表项：比较器把我方的 HEVC 参考槽按 POC 换到 MPP 的槽上再比，逐槽不同而换槽后相同的寄存器记这一标识（[design.md](design.md) 的"HEVC 参考槽的配对"一节），一致性码流里 `RAP_A_docomo_6` 命中 66 处、`LTRPSPS_A_Qualcomm_1` 命中 240 处。`hevc-rps-inter-pred-set` 同样不是表项：比较器按 H.265 第 7.4.8 节由两边的 `st[RefRpsIdx]` 推出本帧候选集合再比，相同时这 48 字节记被盖住（design.md 的"HEVC 片头帧间预测的参考集"一节）；出处一列写依据的文档小节。

按寄存器计数时，同一寄存器上同时命中的两项只记一次 `known`。内置段里这样的寄存器有 10 个：`av1-ref-scale-enable` 与 `av1-intra-force-integer-mv` 在帧内块复制的两帧上 2 个，`vdpu121-start-bit` 与 `vdpu121-pic-interlace` 在 `mpeg2-sony-ct3` 上 2 个，`mpeg1-fcode-fwd-unused` 与 `mpeg1-fcode-bwd-unused` 在 MPEG-1 的 I 图上 3 个，`jpeg-yuv-out-format` 与 `jpeg-nv12-fill-down` 在两张 4:2:2 图上 2 个，`jpeg-htbl-mincode-len` 与 `jpeg-htbl-value-len` 1 个。逐项命中之和 724 减去这 10 个，得 `known` 的 714 个。

内存一类按表计：内置段的命中列 17、22、10、7、32、30、1、1 相加为 120 张表次，JPEG 的两段区间落在同一张 `table` 上、一张表只记一次，故 `mem_known` 是 119 张。一致性码流里 `LTRPSPS_A_Qualcomm_1` 的 500 张 `rps` 表都同时命中长期项与短期集合两项，其中 108 张另命中 `hevc-rps-inter-pred-set`；另七份的 33 张 `rps` 表同时命中短期集合与 `hevc-rps-inter-pred-set` 两项；这些表同样只记一次。地址偏移一类另计：内置段的已知差异 94 次（地址偏移类 88 次、地址落点 6 次）。

编码段的九项按编码的 `-ours` 计数，出处一列写 `docs/video/encode/` 下 h264-regs 或 hevc-regs 的文档，与 `regoracle_known.h` 各项的 `Source` 相同：

| 标识 | 偏移 | 命中 | 两边的取值（`base_176x144` 第 0 帧） | 出处 |
|---|---|---|---|---|
| `h264-enc-watchdog-tier` | `0x038` | 70 | MPP `0x001FFFFF`、我方 `0x0001C520`（116,000 = 50 毫秒 × 2320） | `h264-regs/design.md` 第 119 行 |
| `h264-enc-nal-ref-idc` | `0x3B0` bit0～1 | 63 | MPP 2、我方 3（P 帧；IDR 帧两边都是 3，不比） | `h264-regs/reference.md` 第 241 行 |
| `h264-enc-direct-8x8` | `0x3B4` bit4 | 50 | MPP 0、我方 1（只有 Baseline 与 Main 的段：`base_176x144`、`main_352x288`、`qp_176x144`、`edge`） | `h264-regs/reference.md` 第 159 行 |
| `h264-enc-pps-chroma-qp` | `0x3B8` bit13～22 | 70 | 两个偏移 MPP 都是 `-6`（字段合起来 `0x006B4000`）、我方 0 | `h264-regs/reference.md` 第 166 行 |
| `h264-enc-cavlc-cabac-init-idc` | `0x3BC` bit12～13 | 10 | MPP 3、我方 0（只有 CAVLC 的帧，即同一帧 `0x3B8` 的 `entropy_coding_mode_flag` 两边都为 0：`base_176x144` 一段 10 帧；CABAC 的段两边相同） | `h264-regs/reference.md` 第 250 行 |
| `h265-enc-watchdog-tier` | `0x038` | 42 | MPP `0x001FFFFF`、我方 `0x0001C520`（116,000 = 50 毫秒 × 2320）；`hevc_4096x2304` 是 `0x00071480`（200 毫秒 × 2320） | `hevc-regs/design.md` 第 139 行 |
| `h265-enc-read-decision` | `0x034` bit7 | 5 | MPP 0、我方 1（只有 IDR 帧：P 帧两边都写 1，不比） | `hevc-regs/reference.md` 第 492 行 |
| `h265-enc-pmv-range-intra` | `0x374` bit0～15 | 5 | MPP `0x00000505`（5 × 5）、我方 0（只有 IDR 帧：P 帧两边都写 `0x00000505`，不比） | `hevc-regs/reference.md` 第 509 行 |
| `h265-enc-roi-qpmap-mode` | `0x103C` bit30～31 | 42 | MPP 1、我方 0（固定 QP 不开 ROI） | `hevc-regs/reference.md` 第 523 行 |

编码段没有布局项：两边送的是同一份 NV12 图样与同一个行距，编码写表里取调用方布局的字段（`0x310`、`0x314` 的尺寸，`0x334`、`0x338` 的行距）两边因此相同，`layout=` 是 0；HEVC 五段的编码尺寸（宽、高各按 8 对齐）、填充与行距同样取自同一份图样与探针的段配置，两边也相同。

JPEG 编码的六项按 JPEG 的 `-ours` 计数，出处一列写 `docs/video/encode/jpeg/design.md`，与 `regoracle_known.h` 各项的 `Source` 相同：

| 标识 | 偏移 | 命中 | 两边的取值（`jpege_parts4_1920x1080` 第 0 帧） | 出处 |
|---|---|---|---|---|
| `jpeg-enc-header-remainder-high` | `0x0CC` | 5 | MPP `0x0311003F`、我方 0 | `jpeg/design.md` 第 193 行 |
| `jpeg-enc-header-remainder-low` | `0x0D0` | 1 | MPP `0x003F0000`、我方 0（只有 `jpege_small_1280x720`：四段的第 1～3 帧两边都是 0，第 0 帧 MPP 也写 0） | `jpeg/design.md` 第 193 行 |
| `jpeg-enc-stream-start-bit` | `0x0F0` bit21～16 | 2 | MPP `0x00280000`（起始位 40）、我方 0；`jpege_small_1280x720` 是 MPP `0x00380000`（56）、我方 0 | `jpeg/design.md` 第 193 行 |
| `jpeg-enc-start-bit` | `0x19C` bit0 | 5 | MPP 1、我方 0 | `jpeg/design.md` 第 115 行 |
| `jpeg-enc-part-done-int` | `0x1B4` bit16 | 3 | MPP 0、我方 1（只有四段的第 0～2 段：末段两边都是 `0x00001400`，不比） | `jpeg/design.md` 第 198 行 |
| `jpeg-enc-unused-plane-addr` | `0x0C8` 的整寄存器 | 5 | MPP `0x00000040`、我方 0（NV12 只有两个平面，我方按设计选择的第 8 条写 0；MPP 三个平面都写同一块输入缓冲的文件号） | `jpeg/design.md` 第 200 行 |

这六项在 `0x0C8`、`0x0CC`、`0x0D0`、`0x0F0`、`0x19C`、`0x1B4` 六个寄存器上，没有同一寄存器上同时命中两项的情形，逐项命中之和 21 就是 `known` 的 21 个。`0x0F0` 的右侧与底部填充两边的取法相同（例如 `jpege_small_1280x720` 两边都是 0），掩码因此只取 bit21～16。

### 布局字段的命中

| 标识 | 格式 | 偏移 | 内置段 | 一致性码流 | 两边的取值（例） |
|---|---|---|---|---|---|
| `surface-y-stride`、`surface-uv-stride` | H.264、HEVC | `0x048`、`0x04C` | 各 16 | 各 2,752 | 176 宽 H.264：MPP `0x0B`（176 字节）、我方 `0x0C`（192 字节）；320 宽 HEVC：MPP `0x14`、我方 `0x30` |
| `surface-y-size` | H.264、HEVC、VP9 | `0x050` | 78 | 3,236 | 352×240 VP9：MPP `0x2D00`（768 × 240）、我方 `0x3000`（768 × 256） |
| `vp9-ref-stride` | VP9 | `0x13C`～`0x150` | 0 | 440 | `vp90-2-18-resize` 第 4 帧：MPP `0x10`（256 字节）、我方 `0x30`（768 字节） |
| `vp9-ref-y-size` | VP9 | `0x154`～`0x15C` | 153 | 1,706 | 同 `surface-y-size` |
| `av1-stream-len`、`av1-stream-buffer-len` | AV1 | `0x018`、`0x408` | 各 36 | 各 85 | 第一帧 66×66：MPP 两项都是 `0x180`；我方 `0x154` 与 `0x160` |
| `av1-stream-start-bit` | AV1 | `0x014` bit25～31 | 35 | 73 | MPP 是首 tile 在整个时间单元里的偏移（例如 72 位），我方的 tile 放在 16 字节对齐处，写 0 |
| `av1-pp-y-stride`、`av1-pp-c-stride` | AV1 | `0x524` | 各 13 | 各 15 | 640 宽 10 位：MPP 紧凑 10 位 `0x320`（800 字节）、我方 P010 `0x500`（1280 字节） |
| `hevc-stream-len` | HEVC | `0x040` | 0 | 134 | `TILES_A_Cisco_2` 第 13 帧：MPP `0x00001010`、我方 `0x00001000`（MPP 把下一起始码的 `zero_byte` 计入前一片） |
| `mpeg2-stream-len`、`mpeg1-stream-len` | MPEG-2、MPEG-1 | `0x0CC` bit23～0 | 31、27 | 0、0 | `mpeg2-matrixbench` 第 0 幅：MPP `0x0200428F`、我方 `0x0200428E` |
| `mpeg2-stream-start-bit`、`mpeg1-stream-start-bit` | MPEG-2、MPEG-1 | `0x1E8` bit31～26 | 31、27 | 0、0 | 同一幅：MPP 起始位 8、我方 0（两边都是字节边界） |
| `mpeg4-stream-window` | MPEG-4 | `0x0CC` bit23～0 与 `0x1E8` bit31～26（两项合起来核对） | 2 | 0 | `mpeg4-packed` 第 0 帧：我方长度 `0x2C51`（11,345）、起始位 61，两边"长度 × 8 − 起始位"都是 90,699；MPP 一侧换自制码流前的读数（长度 `0x243E`、起始位 13）不再适用，要重取 `-mpp-dump` 才能填回 |
| `jpeg-stream-len` | JPEG | `0x020` bit31～4 | 1 | 0 | `jpeg-20242`：MPP `0x0000865F`（长度 2,149）、我方 `0x0000864F`（长度 2,148）；这张图 EOI 之后另有 6 字节，MPP 按整包长度算、我方按 EOI 结尾算 |
| `jpeg-enc-buf-limit`（`COVER`） | JPEG 编码 | `0x0D4` | —（编码段，命中 4） | — | `jpege_parts4_1920x1080` 第 1 帧：MPP `0x000FD200`、我方 `0x00200000`；`jpege_small_1280x720`：MPP `0x00151591`、我方 `0x003FFD90` | `encode/jpeg/design.md` 第 107 行 |
| `jpeg-enc-buf-limit-first-part`（`LEN`，条件：同一帧 `0x1AC` 的低 16 位两边都是 `0xFFD0`） | JPEG 编码 | `0x0D4` | —（编码段，命中 1） | — | `jpege_parts4_1920x1080` 第 0 帧（第 0 段）：MPP `0x002FCD8B`（整块输出缓冲减去头长）、我方 `0x001FFD90`（一段的容量） | `encode/jpeg/design.md` 第 120 行 |

`jpeg-stream-len` 的出处是 `jpeg/design.md` 第 35 行，`hevc-stream-len` 的出处是 `hevc/reference.md` 第 84 行，`mpeg4-stream-window` 的出处是 `legacy/design.md` 第 128 行，`vp9-ref-stride` 的出处是 `vp9/reference.md` 第 105 行；其余各项的出处见 `regoracle_layout.h`。`av1-stream-start-bit` 的 35 个寄存器同时有已知差异的位（bit0 或 bit3），按寄存器记进 `known`；`av1-pp-y-stride` 与 `av1-pp-c-stride` 同在 `0x524`，13 个寄存器各记一次。`layout` 的 466 个是解码段里只有布局字段不同的寄存器；JPEG 编码的 5 个是 `jpege_parts4_1920x1080` 第 0～3 帧与 `jpege_small_1280x720` 的 `0x0D4`：第 0 段按带条件的 `LEN` 规则、其余按 `COVER` 规则。

`jpeg-stream-len` 对 11 张内置 JPEG 图都生效（都落在 `0x020` 的 `STREAM_LEN` 上；一致性码流没有 JPEG 一档，那一列记 0），但只有 `jpeg-20242` 命中：它是唯一在 EOI 之后还有 6 字节的图（向量头写明），其余 10 张两边按 EOI 取整后同值，`jpeg-gray` 与 YUY2 输出也照此比、不命中。规则只放通"我方不大于 MPP"这一个方向，因此某一帧我方长度偏小（真错）也会被记成 `layout`：判读这类差异要按"按段声明的作业数与流长的原文"一节核对两边的长度，不能只看 `layout` 计数。
偏移布局表（`regoracle_layout.h` 的偏移布局表）登记的是"同一个地址寄存器在两边的缓冲里的偏移按构造就不同"的寄存器。规则多是 `PLACE`（偏移由各自的分配决定，不比数值）；H.264 行缓冲的两类是 `COVER`（两边的偏移都非 0 且我方不小于 MPP）；H.264、HEVC、VP9 的 colmv 与 VP9 的段图是落点规则 `SURFACE_COLMV` 与 `SEGMAP`（只核我方地址落在哪一块、块内哪一处，两边偏移相等时也核）；H.264 与 HEVC 的 colmv 另要求与同一表面的亮度地址（`Pair`）落在同一块。VP9 三行的"一致性码流"一列是清单里 VP9 一组 21 份带 `-v` 运行的命中之和，H.264 两行是 H.264 一组 18 份带 `-v` 运行的命中之和：

| 标识 | 格式 | 偏移 | 内置段 | 一致性码流 | 两边的偏移（例） | 出处 |
|---|---|---|---|---|---|---|
| `h264-colmv-place`、`h264-ref-colmv-place`（`SURFACE_COLMV`，配 `0x208`、`0x290`～`0x2CC`） | H.264 | `0x20C`、`0x2D4`～`0x310` | 17、272 | 1,139、18,224 | 176×144：MPP `0x0`（colmv 另有一块）、我方 `0xA200`（`surface[<i>]` 块里 reg020 × 16 × 3 / 2 处） | `vdecprobe/design.md` 第 443 行；`h264/reference.md` 第 8.4 节（256、257、270 行） |
| `h264-rcb-col-height`（`COVER`） | H.264 | `0x228`、`0x238`（reg138、142：`INTER_COL` 与 `FILT_COL` 的起点） | 0 | 704 | `CVFI1_Sony_D` 第 0 帧：`0x228` MPP `0xA600`、我方 `0xA700`；`0x238` MPP `0xA900`、我方 `0xAD00`（列类按帧高算，MPP 按 map unit 的高算，场与 MBAFF 时只有一半） | `common/reference.md` 第 3.3 节（197 行） |
| `hevc-colmv-place`、`hevc-ref-colmv-place`（`SURFACE_COLMV`，配 `0x208`、`0x290`～`0x2CC`） | HEVC | `0x20C`、`0x2D4`～`0x310` | 22、352 | 1,586、25,376 | 320×240：MPP `0x0`、我方 `0x48000` | `vdecprobe/design.md` 第 453 行；`hevc/reference.md` 第 1.2、8.1、9.5 节（55、536、544、667、668 行） |
| `hevc-rcb-class-place` | HEVC | `0x214`～`0x238`（reg133～142 的十类） | 8 | 9,958 | 1280×720：MPP `0x11E80`、我方 `0x11F00`（`0x238`）；一致性码流里 `0x214`～`0x234` 的八类各 1,092 次、`0x238` 1,222 次，`0x22C` 未出现 | `hevc/reference.md` 第 1.4 节（78、80 行） |
| `vp9-colmv-place`、`vp9-ref-colmv-place`（`SURFACE_COLMV`） | VP9 | `0x20C`、`0x2A8`、`0x2D4`～`0x2DC` | 54、213 | 695、2,528 | 352×240：MPP `0x0`、我方 `0x48000`（`surface[<i>]` 块里 reg020 × 16 × 3 / 2 处） | `vp9/reference.md` 第 1.1、2.3 节（38、139、150、155 行）；`vdecprobe/design.md` 第 451 行 |
| `vp9-prob-table-place`、`vp9-prob-writeback-place` | VP9 | `0x288`、`0x2B0` | 48、54 | 439、695 | MPP `0x0`、我方 `0x2000`（上下文块加 8192） | `vp9/reference.md` 第 1、2.3 节（7、133、140 行） |
| `vp9-segmap-place`（`SEGMAP`） | VP9 | `0x2A0`、`0x2A4` | 105 | 1,133 | MPP `0x48000`、我方 `0x0` 与 `0x1000`（`segmap` 块里 4 KiB 对齐、不超过一半处） | `vp9/reference.md` 第 1.4、2.3 节（54、149 行）；`vdecprobe/reference.md` 第 721 行 |
| `av1-mv-place`、`av1-ref-mv-place` | AV1 | `0x214`、`0x21C`～`0x24C` | 36、203 | 85、245 | 66×66：MPP `0x25C0`、我方 `0x2580`（色度之后按 64 字节对齐） | `av1/reference.md` 第 1.1 节（47、54、63 行） |
| `av1-global-model-place`、`av1-cdef-place`、`av1-sr-place`、`av1-lr-place`、`av1-film-grain-place`、`av1-tile-info-place`、`av1-db-control-place`、`av1-mc-sync-place` | AV1 | `0x14C`、`0x154`、`0x164`、`0x16C`、`0x17C`、`0x29C`、`0x2DC`（寄存器 183 的去块控制缓冲）、`0x2BC` 与 `0x2C4` | 各 36、36、36、36、20、36、34、72 | 各 85、85、85、85、20、85、83、170 | 66×66 的 CDEF：MPP `0xB80`、我方 `0x2000`（解码器级块内的偏移） | `av1/reference.md` 第 1.3 节（113 行）、第 3 节（178 行） |
| `av1-cdf-out-place` | AV1 | `0x2AC` | 36 | 85 | MPP `0x0`、我方 `0x3000`（每作业块内） | `av1/reference.md` 第 1.4 节（139、144 行） |
| `av1-stream-place` | AV1 | `0x2A4` | 36 | 85 | MPP `0x10`、我方 `0x0`（首 tile 按 16 字节对齐） | `av1/reference.md` 第 1.5 节（152、1101 行） |
| `av1-pp-chroma-place` | AV1 | `0x520` | 13 | 15 | 640 宽 10 位：MPP `0x46500`、我方 `0x70800`（亮度加色度偏移） | `av1/reference.md` 第 1.2 节（106 行） |

### 按段声明的作业数与流长的原文

`regoracle.exe -mpp-dump` 的原文（MPP 版本 `7916c3cc000f`，与 `build-regoracle.ps1` 的 `$PinnedCommit` 相同；命令 `regoracle.exe -mpp-dump -seg mpeg2-field`）：

```text
MPP mpeg2-field frame 0: reg=0x0CC value=0x020008C0
MPP mpeg2-field frame 1: reg=0x0CC value=0x020000D3
MPP mpeg2-field frame 2: reg=0x0CC value=0x020000D2
MPP mpeg2-field frame 3: reg=0x0CC value=0x020000D2
MPP mpeg2-field: jobs=4 client=1
RESULT segments=1 jobs=4 segerr=0 exit=0
```

- 四个作业的 `0x0CC` 低 24 位是 2240、211、210、210（`0x08C0`、`0x0D3`、`0x0D2`、`0x0D2`），就是 `regoracle_streams.c` 里 `mpeg2-field` 声明的四个流长；MPP 在 `hal_m2vd_vdpu2.c` 的 `hal_m2vd_vdpu2_gen_regs` 里写这一格（`p_regs->sw51.stream_len = dx->bitstream_length`，第 279 行）。
- 作业数 4 与 8 幅图像之差来自解析器推场序：`m2vd_parser.c` 的 `m2vd_decode_pic_ext_header` 在非帧图上按 `top_first_cnt`、`bottom_first_cnt` 推（第 800、804 行），`m2vd_alloc_frame` 拿不到帧槽时报 `frame alloc failed, need reset`（第 1327 行）。4 个作业与探针第 0～3 幅按 `0x0E4` 逐作业对上（读数见"布局字段的命中"一节）。
- JPEG 寄存器 8 的两边原文：`-mpp-dump -seg jpeg-20242` 写 `MPP jpeg-20242 frame 0: reg=0x020 value=0x0000865F`（长度 `0x865` 即 2,149），探针一侧是 `DUMP jpeg-20242 frame 0: entry 7 reg=0x020 flags=0x0000 value=0x0000864F`（长度 `0x864` 即 2,148）。MPP 的算式在 `hal_jpegd_rkv.c` 的 `jpegd_gen_regs` 里（`stream_len = (MPP_ALIGN(pkt_len - hw_strm_offset, 16) - 1) >> 4`，第 343 行），用的是整包长度；本库按 T.81 到 EOI 为止（[jpeg/design.md](../../decode-regs/jpeg/design.md) 第 35 行）。

### 一致性码流

`mesa/tests/regoracle/conf-oracle-list.txt` 的 75 份码流（H.264 18、HEVC 21、VP9 21、AV1 15）由 `run-conf-oracle.ps1` 逐份运行：解码探针写 `-scan -regs -mem` 的表，对照台带 `-file` 与 `-codec` 读同一个码流文件比较。码流在 `ext-src` 下的 `jvt-conformance-full`、`jctvc-conformance`、`libvpx-vp9-full`、`libvpx-vp9-resize`、`aom-av1-full` 五个目录里，只读。

| 格式 | 份数 | 干净 | 有未解释的差异 | 截断 | 工具错误 | 配对帧数 | compared | unknown | mem_unknown | addroff_unknown |
|---|---|---|---|---|---|---|---|---|---|---|
| H.264 | 18 | 17 | 0 | 1 | 0 | 1,139 | 186,796 | 0 | 0 | 0 |
| HEVC | 21 | 19 | 0 | 2 | 0 | 2,254 | 369,656 | 0 | 0 | 0 |
| VP9 | 21 | 19 | 0 | 1 | 1 | 695 | 113,980 | 0 | 0 | 0 |
| AV1 | 15 | 14 | 0 | 1 | 0 | 93 | 20,274 | 0 | 0 | 0 |
| 合计 | 75 | 69 | 0 | 5 | 1 | 4,181 | 690,706 | 0 | 0 | 0 |

VP9 一行是 VP9 一组 21 份的运行（`run-conf-oracle.ps1 -Only <21 个段名>`），HEVC 一行是 HEVC 一组 21 份的运行（同样以 `-Only` 给出清单里 HEVC 一组的全部段名）；H.264 一行是 H.264 一组 18 份的运行（同样以 `-Only` 给出清单里 H.264 一组的全部段名）；AV1 一行取清单 75 份的一次完整运行，末行 `CONF-ORACLE streams=75 clean=69 unknown=0 trunc=5 segerr=1 exit=2`，其中 H.264、HEVC、VP9 三组各份的读数与按组运行逐项相同。H.264 一组的末行：

```
CONF-ORACLE streams=18 clean=17 unknown=0 trunc=1 segerr=0 exit=0
```

HEVC 一组的末行：

```
CONF-ORACLE streams=21 clean=19 unknown=0 trunc=2 segerr=0 exit=0
```

VP9 一组的末行：

```
CONF-ORACLE streams=21 clean=19 unknown=0 trunc=1 segerr=1 exit=2
```

VP9 一组里三份缩放参考的代表码流各覆盖一种情形，三份都干净：`vp90-2-21-resize_inter_320x180_5_3-4`（3/4 缩放，非整数比例）、`vp90-2-21-resize_inter_1280x720_7_1-2`（720p、另一编码配置）、`vp90-2-21-resize_inter_1920x1080_5_3-4`（1080p、3/4）。变分辨率一组 24 份另由一份单列的清单运行（同一份码流列表以外的 24 份 `vp90-2-21-resize_inter_*`），末行 `CONF-ORACLE streams=24 clean=24 unknown=0 trunc=0 segerr=0 exit=0`，24 份都干净；此前不干净的 4 份（320×180 与 320×240 的 `_1-2` 四份）只有 VP9 上一帧段 feature 的 38 处，现由 `vp9-prev-seg-feature-cleared` 解释（见"一致性码流的未解释差异"一节）。

- 干净指该份 `exit=0` 且没有 `TRUNC` 行：H.264 除截断的 `Hi422FR1_SONY_A` 之外的 17 份；HEVC 除截断的 `RAP_B_Bossen_2` 与 `PICSIZE_A_Bossen_1` 之外的 19 份；VP9 除 `vp90-2-16-intra-only` 与 `vp92-2-20-12bit-yuv420` 之外的 19 份；AV1 除截断的 `av1-1-b8-24-monochrome` 之外的 14 份；`av1-1-b8-22-svc-L1T2`（单空域层、两个时域层）按操作点 0 解码 8 帧、整段比较，1,744 处没有未解释的差异。
- `unknown` 按份计：一份有任一未解释的寄存器、内存表或偏移差异即计入。清单里目前没有这样的份：H.264 的 `MR1_BT_A` 的 658 处寄存器与 102 张私有表已由 `h264-ref-slot-order` 解释（见"一致性码流的未解释差异"一节），VP9 一组此前的 `vp90-2-21-resize_inter_320x180_5_1-2` 已由 `vp9-prev-seg-feature-cleared` 解释。
- 已知差异与布局字段的命中见上面三张表的"一致性码流"一列（VP9 地址落点与 VP9 的偏移布局取 21 份的运行，`hevc-rps-sps-foll-omitted` 取 H.264 与 HEVC 的 39 份，H.264 各项取 H.264 一组 18 份的运行，其余取 69 份的完整运行）。
- 截断 5 份，都在码流的中途或第 0 帧停下，之后的帧不比：

| 段 | 格式 | 截断点 | 原因 |
|---|---|---|---|
| `Hi422FR1_SONY_A` | H.264 | 0 | `unsupported frame 0: decode picture refused chroma_format_idc=2` |
| `RAP_B_Bossen_2` | HEVC | 25 | `sub-segment 1 starts (the block map changes)`：第二个子段的块图与第一个不同，比较器只收一份块图 |
| `PICSIZE_A_Bossen_1` | HEVC | 0 | `unsupported layout refused height=8440 (SIZE_MAX)` |
| `vp92-2-20-12bit-yuv420` | VP9 | 0 | `unsupported library refused BitDepthMinus8Luma=4 (BIT_DEPTH)` |
| `av1-1-b8-24-monochrome` | AV1 | 0 | `unsupported sequence header failed at mono_chrome=1` |

- 工具错误 1 份：`vp90-2-16-intra-only`。MPP 对它 0 个作业，标准错误反复写 `read_uncompressed_header have not got keyframe` 与 `read uncompressed header failed`；我方 7 帧写表、10 幅图像。原因在 MPP 一侧解码：MPP 的 VP9 解析器要求先见到关键帧，`got_keyframes` 为 0 的帧一律返回 `MPP_ERR_STREAM` [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:466-472]；这份码流的 7 个块没有一个是关键帧（按 VP9 规范第 6.2 节的帧头字段读出：第 0 块 `frame_type` 为 1、`intra_only` 为 1 且不显示，其后 3 个帧间帧与 3 个 `show_existing_frame`），MPP 因此每帧都拒绝。解码探针与对照台读同一个文件、两边都成功，取包、读码流与比较都没有出错；该份按工具错误计入 `segerr`，`frames` 与 `compared` 都是 0。

## 未解释的差异

内置的 58 段没有未解释的差异：寄存器侧 `unknown`、私有表 `mem_unknown` 与地址偏移 `addroff_unknown` 都是 0。

### 编码段的未解释差异

编码的十一段没有未解释的差异。`base_176x144` 的 `0x3BC` 的 bit12～13 `cabac_init_idc` 两边不同（MPP 3、我方 0，1 段 10 帧共 10 处），按已知差异 `h264-enc-cavlc-cabac-init-idc` 记 `known`：

- 这两位是片头的 `cabac_init_idc`（`vepu580_regs.h` 的 `VENC_580_SLICE_CABAC_INIT_IDC_SHIFT`）。`base_176x144` 是 Baseline 的 CAVLC 段，片头只在 `entropy_coding_mode_flag` 为 1 且片类型不是 I 时才带这个字段，这一段的码流里没有它。MPP 在熵编码关闭时把这一项置 -1，两位字段读出来是 3 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_slice.c:68]；本库写 0，取值与原因写在[H.264 编码寄存器库的参考](../../encode/h264-regs/reference.md)基础段表之后的一段。
- 这一项只在两边同一帧 `0x3B8` 的 `entropy_coding_mode_flag` 都为 0、MPP 为 3、我方为 0 时放通；CABAC 的帧两边写的都是真实的上下文初值，出现不同仍记未解释。
- HEVC 编码的 `0x1720`、`0x1728` 第四字节是帧内代价权重行的第 8 个值：厂商的调优补丁把权重表的一行 8 个字节整段拷进寄存器（`lvl32_preintra_cst_wgt[scene_motion_flag]` 到 `lvl32_intra_CST_WGT0`、`lvl16_preintra_cst_wgt[scene_motion_flag]` 到 `lvl16_intra_CST_WGT0`），前 7 个值落在 `0x171C`＋`0x1720`（以及 `0x1724`＋`0x1728`）的前三个字节，第 8 个值 16 落在第四字节（厂商结构称这个字节为 `reserved2`）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_tune.c:54-66][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_tune.c:398-401][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580_reg.h:343-366]。本库写同一行 8 个值（20、19、18、17、19、21、22、16），两边逐位相同，没有差异。
- 编码的 357 处差异全部由编码的九项已知差异解释（见"已知差异的命中"一节）。

### JPEG 编码的两处差异

JPEG 编码的两段当前没有未解释的差异：首轮对照里的 6 处分两组，都按登记的两项解释掉了（见"已知差异的命中"与"布局字段的命中"两节）。

| 组 | 格式 | 寄存器与字段 | 首次出现 | 两边的取值 | 处理 |
|---|---|---|---|---|---|
| 1 | JPEG 编码（`0x402`） | `0x0C8` 的整寄存器：第三个输入平面的地址 | `jpege_parts4_1920x1080` 第 0 帧 | MPP `0x00000040`、我方 0（MPP 三个平面都写同一块输入缓冲的文件号，我方按 MPP 定的格式用不到的平面写 0） | 反方向的地址项 `jpeg-enc-unused-plane-addr`，5 处（2 段 5 帧）全记 `known` |
| 2 | JPEG 编码（`0x402`） | `0x0D4` 的整寄存器：从输出地址起可写的字节数 | `jpege_parts4_1920x1080` 第 0 帧 | MPP `0x002FCD8B`、我方 `0x001FFD90`（两边的输出缓冲由各自的调用方分配） | 带条件的布局项 `jpeg-enc-buf-limit-first-part`，记 `layout` |

- 第 1 组是第三个输入平面。NV12 只有两个平面，本库按 [JPEG 编码的设计](../../encode/jpeg/design.md) 的"设计选择"第 8 条写 0（照主线的做法按平面数只写用到的地址），MPP 的三个平面都写同一个输入缓冲的文件号（`hal_jpege_vepu2_gen_regs`：`regs[VEPU2_REG_INPUT_U] = regs[VEPU2_REG_INPUT_V] = regs[VEPU2_REG_INPUT_Y]` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:437-439]）。文档写明了这一处与 MPP 不同，按反方向的地址项登记在 `0x0C8` 这一处：只有这一个寄存器、这一种单元与格式放通这个方向，别的地址寄存器出现"MPP 非 0、我方 0"仍记未解释。
- 第 2 组是输出缓冲的余量。`0x0D4` 登记为两项布局字段：第 1～3 段 MPP 用各段自己的缓冲（每段约 2 字节/像素，`0x000FD200`），我方不小于它，按 `COVER` 核对（`jpeg-enc-buf-limit`）；第 0 段的 MPP 那一份是整块输出缓冲减去头长（`multi_core_start` 的 `regs[53] = mpp_buffer_get_size(task->output) - part_bytepos`），比本库给一段的容量大，按带条件的 `LEN` 规则核对（`jpeg-enc-buf-limit-first-part`，条件是同一帧 `0x1AC` 的低 16 位两边都是 `0xFFD0`，即本帧的第 0 段）。不是第 0 段、或两边不满足"我方不大于 MPP"时仍记未解释，`-selftest` 的 `cmp-layout-cond` 与 `cmp-known-addr-mpp-nonzero` 核对这两条。

### 一致性码流的未解释差异

清单的运行里（H.264、HEVC、VP9 三组各以 `-Only` 运行一次，AV1 一组取 69 份的完整运行），寄存器侧、私有表与地址偏移都没有未解释的差异。

H.264 的 `MR1_BT_A` 整段 62 帧里有 51 帧的参考槽次序与 MPP 不同：寄存器 658 处（第 11～61 帧，都在 `0x10C`～`0x140`，即十六个参考的 `FieldOrderCntList` 的前十四个；处数随帧上有效参考的条数变化：第 11～14 帧依次 4、6、8、8，第 15～18 帧各 10，第 19～21 帧各 12，第 22～31 帧各 14，第 32 帧 12，第 33～51 帧各 14，第 52 帧 12，第 53～61 帧各 14）与私有表 102 张（每帧 `spspps` 与 `rps` 各一张）。两边每一帧的参考集合相同（第 61 帧 MPP `0x2F, 0x2F, 0x37, 0x37, 0x39, 0x39, 0x3B, 0x3B, 0x3C, 0x3C, 0x28, 0x28, 0x32, 0x32`，我方 `0x28, 0x28, 0x2F, 0x2F, 0x32, 0x32, 0x37, 0x37, 0x39, 0x39, 0x3B, 0x3B, 0x3C, 0x3C`），只是排到的槽不同；`rps` 表里三张初始参考表的项数与次序也相同，只是两边给同一张图编的 DPB 下标不同；`spspps` 表每格第 43 字节的长期参考位图是按参考槽编号的位域，同一组参考换到了 MPP 的槽号。比较器按 [design.md](design.md) 的"H.264 参考槽的配对"一节把参考槽与 DPB 下标换算后再比，这些差异全部记 `known`（`h264-ref-slot-order`），`unknown`、`mem_unknown` 与 `addroff_unknown` 都是 0，这份码流现在干净。

VP9 的 1 份 38 处（下表）查明为两边取值的写法不同，不是本库写表的缺陷，登记为已知差异 `vp9-prev-seg-feature-cleared`：

| 组 | 格式 | 寄存器或表与区间 | 首次出现 | 两边的取值 | 处数与份数 |
|---|---|---|---|---|---|
| 1 | VP9 | `0x110`、`0x114`（reg068、069：上一帧段 1、2 的 feature），同一帧 `0x10C` 两边都为 0 | `vp90-2-21-resize_inter_320x180_5_1-2` 第 11 帧 | MPP `0x000006E6`、我方 `0x00000000` | 38 处（1 份，第 11～29 帧每帧两个寄存器） |

- 第 1 组是 VP9 上一帧的段 feature（reg068～074，段 1～7）。取值的来源写在 [VP9 的接口](../../decode-regs/vp9/reference.md) 第 2.2 节：这七个寄存器随调用方的 DXVA，本库写调用方状态里的上一帧值。
- 我方一侧：调用方在关键帧、帧内帧与容错帧把段 feature 全清 0（[参考: ext-src/libvpx-vp9/vp9/common/vp9_entropymode.c:424-430] 的 `vp9_setup_past_independence`，调用处见 [参考: ext-src/libvpx-vp9/vp9/decoder/vp9_decodeframe.c:2821-2822]；[参考: ext-src/ffmpeg-libavcodec/libavcodec/vp9.c:675-683]），段关闭的帧不带新值、解析器也不改写，因此复位帧之后的那一帧起，上一帧的段 feature 是 0。
- MPP 一侧：它的 HAL 把本帧的 `stVP9Segments.feature_mask`、`feature_data` 存进 `ls_info`，下一帧写进 reg067～074 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:805-822]；它的解析器在段关闭的帧只清段 0 的四个使能，段 1～7 保留更早一帧的值 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:808-813]。
- 这份码流第 0 帧是关键帧、第 1～9 帧开段（段 1、2 的 feature 在 `0x000006C6`～`0x0000070E` 之间），第 10 帧起本帧段功能关闭：MPP 从第 11 帧起把第 9 帧的值（`0x000006E6`）当作上一帧的值写，本库写第 10 帧的 0。第 0～10 帧两边在这两个寄存器上相同，差异因此从第 11 帧起每帧两处。
- 登记的条件：写表里没有表示本帧段功能开关的寄存器位，无条件放通会盖住段功能打开的帧上硬件读的值；登记因此收窄到能核对的"我方这一帧没有上一帧的段 feature"：同一帧 reg067（段 0 的四个使能与 `abs_delta`）两边都为 0，且我方 reg068～074 写 0。段 0 的 reg067 不登记：复位时两边都清 0，这一处不会出现差异。`-selftest` 的 `cmp-known-prev-seg-feature` 用这份码流第 11 帧的实测读数核对这项：`0x110`、`0x114` 的 MPP `0x000006E6`、我方 0。`0x118` 在这份码流里两边全程为 0，用例取构造值 MPP `0x000006E6`、我方 0，用于核对条件成立时放通、条件不成立时记未解释。`-selftest` 另核对两个反例：同一帧 reg067 有一项 feature 时、我方写了非 0 的段 feature 时都不放通。
- 这一处与该码流在开发板上第 8 帧起输出不同不是同一原因：第 0～10 帧两边在这两个寄存器上相同，查证见 [VP9 的测试](../../decode-regs/vp9/testing.md) 的"容错帧变分辨率码流的离线核对"一节。
- HEVC `rps` 表里片头做帧间预测时被引用的短期集合 `st[RefRpsIdx]`（第 128 + 48 × `RefRpsIdx` 字节起的 48 字节）：本库按 [HEVC 的接口](../../decode-regs/hevc/reference.md) 第 7.3 节反推这一项，MPP 写 SPS 的原集合，两组字节不同。比较器按 [design.md](design.md) 的"HEVC 片头帧间预测的参考集"一节，用解码探针的 `DUMPRPS` 行两边各按 H.265 第 7.4.8 节推出本帧候选集合再比，相同记 `mem_known`（`hevc-rps-inter-pred-set`），不计未解释。清单的完整运行里命中 141 张：`WPP_A_ericsson_MAIN_2` 7 张（第 41～47 帧）、`WPP_D_ericsson_MAIN10_2` 7 张（第 41～47 帧）、`DSLICE_A_HHI_5` 1 张（第 49 帧）、`DBLK_A_MAIN10_VIXS_4` 7 张（第 1～7 帧）、`RPS_A_docomo_5` 3 张（第 41～43 帧）、`RAP_A_docomo_6` 5 张（MPP 的第 81～85 个作业，即码流第 88～92 幅；MPP 跳过 CRA 之后的 7 幅 RASL）、`SAO_A_MediaTek_4` 3 张（第 57～59 帧）、`LTRPSPS_A_Qualcomm_1` 108 张；`-v` 的 `RPSPRED` 行全部是 `result=same`，这八份的 `mem_unknown` 都是 0。
- HEVC `rps` 表里片头用 SPS 下标时的那一组 `st[idx]`：本库写从 DXVA 还原的集合，不用于本帧的 Foll 项只在它的图仍在 DPB 时出现，MPP 写 SPS 的原集合，两组可以只差 Foll 项。比较器按 [design.md](design.md) 的"HEVC 片头用 SPS 下标时的 Foll 项"一节，两边用于本帧的项逐项相同、我方只少 Foll 项时记 `mem_known`（`hevc-rps-sps-foll-omitted`），不计未解释。清单里命中 3 张，都在 `RPS_D_ericsson_6`：第 6、59 帧的 `st[1]`（MPP `-10:0,-30:1`、我方 `-30:1`）与第 16 帧的 `st[2]`（MPP `-10:1,-20:0,-30:0,-70:0,-90:0`、我方 `-10:1`），三帧的片头 `short_term_ref_pic_set_sps_flag` 为 1，`-v` 的 `RPSFOLL` 行都是 `result=same`；这份码流的 `mem_unknown` 是 0。

出现未解释的差异时按"判读差异"一节逐条查明：寄存器库的缺陷改库、加单测；缺文档的补文档再登记进已知差异表或布局表；两边输入不同的查明输入的来源，改正输入的一方。

参考槽按 POC 配对后比较（[design.md](design.md) 的"HEVC 参考槽的配对"与"H.264 参考槽的配对"两节）：两边有效参考的 POC 多重集相同、只是槽的次序不同时，换槽后相同的寄存器记 `known`（HEVC 的标识是 `hevc-ref-slot-order`，H.264 是 `h264-ref-slot-order`）；集合不同时照旧逐槽比较。四个内置 H.264 段与三段内置 HEVC 向量的槽次序与 MPP 相同，不命中；一致性码流里 HEVC 的 `RAP_A_docomo_6` 命中 66 处、`LTRPSPS_A_Qualcomm_1` 命中 240 处，H.264 的 `MR1_BT_A` 命中 760 处（寄存器 658、`rps` 表 51 张、`spspps` 表 51 张）。

## 读数记录

| 日期 | 寄存器库 | 读数 |
|---|---|---|
| 2026-11-18 | 首轮 | `known=222 unknown=737`（已知差异表 20 项，没有布局表） |
| 2026-11-20 | 改正 VP9 概率表参考帧号（reg099）的跨帧保存、AV1 寄存器 50 与 56 写 0 | `known=461 layout=348 unknown=73`（已知差异表 46 项、布局表 23 项） |
| 2026-11-25 | 不变；探针的 HEVC 向量按本帧参考集移出 DPB、`RefPicList` 只收用于本帧的三组并按定位置 DPB 的项序排，重新生成向量头（码流与参照 CRC 不变） | `known=461 layout=348 unknown=0`（已知差异表 46 项、布局表 23 项） |
| 2026-11-28 | 不变；比较的段从 20 段加到 58 段（接入 MPEG-1/2、MPEG-4、VP8 与 JPEG 的 38 段），已知差异表新增 9 项、布局表新增 4 项 | `known=724 layout=464 unknown=19`（已知差异表 55 项、布局表 27 项） |
| 2026-11-28 | 不变；私有表按字节比（517 张）、地址寄存器比缓冲内偏移（6,640 次），已知差异表新增 4 项地址偏移类与 260 项内存区间，偏移布局表新增 64 项 | `known=724 layout=464 unknown=19 mem_known=80 mem_unknown=47 addroff_known=88 addroff_layout=1781 addroff_unknown=0`（已知差异表 59 项、布局表 27 项、偏移布局表 64 项、内存已知表 260 项） |
| 2026-11-29 | AV1 恒等全局运动写单位矩阵、参考帧数按不同帧缓冲计；探针改正三处输入（H.264 场图的当前 POC、PPS 缺省参考数与 `-scan` 的表面号和 `FieldCoded`，AV1 `-scan` 维护表面表与 CDF 输出表，VP9 段树与段预测概率跨帧保留）；对照台的内存已知表加四种收窄、布局表加码流窗口规则、HEVC 参考槽按 POC 配对；三张表按文档新登记，删去 `av1-ref-count-usable-slots` | 内置段 `known=714 layout=466 unknown=0 mem_known=119 mem_unknown=0 addroff_known=88 addroff_layout=1781 addroff_unknown=0`；清单 `CONF-ORACLE streams=69 clean=52 unknown=8 trunc=8 segerr=1 exit=2`（已知差异表 104 项、布局表 30 项、偏移布局表 75 项、内存已知表 422 项） |
| 2026-11-29 | 不变；探针的 HEVC DPB 按 H.265 第 8.3.2 节标长期参考，对片头帧间预测的帧写 `DUMPRPS`；对照台按第 7.4.8 节比被引用集合推出的本帧候选集合（`hevc-rps-inter-pred-set`），自测 140 项 | 内置段逐字节不变；清单 `CONF-ORACLE streams=69 clean=60 unknown=1 trunc=7 segerr=1 exit=2`（`LTRPSPS_A_Qualcomm_1` 不再截断，500 帧全干净；HEVC 七份的 33 张与 `LTRPSPS_A_Qualcomm_1` 的 108 张 `rps` 表记 `mem_known`） |
| 2026-11-29 | 帧内帧、容错帧与宽高变化的帧上 reg168 指上下文块的全 0 段图区，帧内帧与容错帧上 reg170 指本帧 colmv；对照台的 VP9 colmv 与段图改用落点规则（`SURFACE_COLMV`、`SEGMAP`），新增地址落点的已知差异表 2 项（条件为帧内帧、容错帧的必要条件与宽高变化三组）；清单加三份缩放参考码流，自测 152 项 | 内置段 `known=714 layout=466 unknown=0 mem_known=119 mem_unknown=0 addroff_known=94 addroff_layout=1775 addroff_unknown=0`；VP9 一组 `CONF-ORACLE streams=21 clean=18 unknown=1 trunc=1 segerr=1 exit=2`；变分辨率一组 `CONF-ORACLE streams=24 clean=20 unknown=4 trunc=0 segerr=0 exit=1`（已知差异表 104 项、地址落点表 2 项、布局表 30 项、偏移布局表 75 项、内存已知表 422 项） |
| 2026-11-29 | 不变；对照台的 H.264 与 HEVC 当前帧 colmv（reg131）与十六个参考 colmv（reg181～196）由 `PLACE` 改为落点规则 `SURFACE_COLMV`，并按偏移布局表新加的 `Pair` 列核对与同一表面的亮度地址（reg130、reg164～179）同块，自测 159 项 | 内置段逐字节不变（`known=714 layout=466 unknown=0 mem_unknown=0 addroff_ok=4771 addroff_known=94 addroff_layout=1775 addroff_unknown=0`）；清单 H.264、HEVC 36 份 `CONF-ORACLE streams=36 clean=32 unknown=0 trunc=4 segerr=0 exit=0`，每份的 `CONF-ORACLE-STREAM` 行与改动前逐行相同；`RPS_B_qualcomm_5`、`RPS_D_ericsson_6`、`RPS_E_qualcomm_5` 三份 `CONF-ORACLE streams=3 clean=2 unknown=1 trunc=0 segerr=0 exit=1`（未解释的 3 处是 `RPS_D_ericsson_6` 的参考集表，与 colmv 无关）（偏移布局表 75 项，其中 39 项 `SURFACE_COLMV`） |
| 2026-11-29 | 不变；对照台对 HEVC 片头用 SPS 下标的帧比 `st[idx]` 里用于本帧的项，我方只少不用于本帧的 Foll 项时放通（`hevc-rps-sps-foll-omitted`），自测 168 项；清单改正 `LTRPSPS_A_Qualcomm_1` 的备注，加入 `RPS_B_qualcomm_5`、`RPS_D_ericsson_6`、`RPS_E_qualcomm_5` 三份 | 内置段逐字节不变；清单 H.264、HEVC 36 份 `CONF-ORACLE streams=36 clean=32 unknown=0 trunc=4 segerr=0 exit=0`，每份的 `CONF-ORACLE-STREAM` 行与改动前逐行相同；三份新码流 `CONF-ORACLE streams=3 clean=3 unknown=0 trunc=0 segerr=0 exit=0`；HEVC 一组 21 份 `CONF-ORACLE streams=21 clean=19 unknown=0 trunc=2 segerr=0 exit=0`（`RPS_D_ericsson_6` 的 3 张 `rps` 表记 `mem_known`） |
| 2026-11-29 | 对照台读入编码探针的 `-dump -regs`、驱动 MPP 的编码栈编 H.264 的六段（固定 QP、一帧一个作业），已知差异表加编码的四项（看门狗、`nal_ref_idc`、`direct_8x8_inference_flag`、两个色度 QP 偏移），自测 187 项 | 内置 58 段的读数逐字节不变；编码六段 `known=253 unknown=10`（未解释的 10 处是 `base_176x144` 的 `0x3BC` 的 `cabac_init_idc`，文档没写这一取值）；`-enc-stat 256` 与缺省回填的 70 个作业写表逐行相同 |
| 2026-12-04 | 对照台给 H.264 加参考槽按 POC 的配对：参考槽的场 POC、参考信息位、POC 高位、地址与 colmv 地址换槽后比，`rps` 表按项的位置对 DPB 下标、`spspps` 表的长期参考位图按参考槽的映射换算，标识 `h264-ref-slot-order`，`-v` 另写 `REFDPB` 与 `REFLT` 两行；自测 242 项 | 内置 58 段的读数逐字节不变；H.264 一组 18 份 `CONF-ORACLE streams=18 clean=17 unknown=0 trunc=1 segerr=0 exit=0`（`MR1_BT_A` 不再有未解释的差异：寄存器 658 处与私有表 102 张记 `known`），HEVC 一组 21 份逐行不变 |
| 2026-12-04 | 对照台的比较器加 VEPU580 的 ROI：编码段带 `DUMPMAP` 与 `DUMPMEM` 的输入比两块配置块的字节（H.264 的八张全相同、HEVC 帧 1 的四张记 `mem_known`），地址寄存器不落在块图里时只比有没有写；内存已知表加 HEVC ROI 的二十个区间（`h265-roi-partial-ctu-base`、`h265-roi-partial-ctu-qp`），寄存器项不变；自测 229 项 | `-ours <rdump>`：`compared=11040 mem_tables=16 mem_equal=12 mem_known=4 mem_unknown=0 addroff_ok=16 unknown=8 exit=1`（未解释的 8 处是 HEVC 的 `0x1720`、`0x1728`，与编码十一段的第 2 组相同）；编码十一段、JPEG 两段与解码 58 段的读数逐字节不变（内存已知表 442 项） |
| 2026-12-04 | 编码寄存器库把帧内代价的权重行写全八个值：`0x1720`、`0x1728` 的第四字节写这一行的第 8 个值 16，与 MPP 相同 | `-ours` 编码十一段 `unknown=10`（都是 H.264 `base_176x144` 的 `0x3BC`）、ROI 四段 `unknown=0`；H.264 与 JPEG 各段、`known`、`addr_ok` 与内存表的读数逐字节不变 |
| 2026-12-05 | H.264 编码寄存器库的参考写明 `0x3BC` 的 `cabac_init_idc` 写 0 及原因（CAVLC 片头没有这个字段）；已知差异表加 `h264-enc-cavlc-cabac-init-idc`，只在两边 `0x3B8` 的 `entropy_coding_mode_flag` 为 0、MPP 3、我方 0 时放通 | `-ours` 编码十一段 `known=357 unknown=0 exit=0`（`known` 多出的 10 处都是 `base_176x144` 的 `0x3BC`）；ROI 四段读数不变；`-selftest` `PASS (242 checks)` |

首轮的 737 条按查明的结论分四类：寄存器库改正 77 条（VP9 reg099 5 条、AV1 寄存器 50 与 56 各 36 条），文档写明的有意差异登记进已知差异表 239 条，取调用方布局的字段改按布局规则核对 348 条，输入不同（HEVC 参考槽）73 条当时计未解释，随探针 HEVC 向量的改正降为 0。

## 判读差异

`DIFF` 行的 `reg=0x<偏移>` 是单元内的字节偏移，寄存器号 = 偏移 / 4。判读分四步：

1. 按段名确定单元与格式号：`pcm-`、`h264-` 是单元 1 的格式 1，`hevc-` 是单元 1 的格式 0，`vp9-` 是单元 1 的格式 2，`av1-` 是单元 2 的格式 17，`mpeg2-`、`mpeg1-`、`mpeg4-`、`vp8-` 是单元 4 的格式 `0x205`、`0x206`、`0x201`、`0x20A`，`jpeg-` 是单元 5 的格式 `0x300`；编码的 H.264 六段（`base_`、`main_`、`high_`、`qp_`、`edge`）与 `intra_352x288` 是单元 3 的格式 `0x100`；编码的 HEVC 五段（`hevc_176x144`、`hevc_1280x720`、`hevc_1920x1080`、`hevc_1918x1078`、`hevc_4096x2304`）与 `hevc_intra_352x288` 是单元 3 的格式 `0x101`；JPEG 编码的三段（`jpege_single_1920x1080`、`jpege_parts4_1920x1080`、`jpege_small_1280x720`）是单元 6 的格式 `0x402`。 ROI 的四段按编码标准取格式号：`roi_h264_rel_1920x1080` 与 `roi_h264_abs_1920x1080` 是单元 3 的格式 `0x100`，`roi_hevc_rel_1920x1080` 与 `roi_hevc_abs_1920x1080` 是单元 3 的格式 `0x101`。
2. 单元 1 在寄存器库的 `src/rockchip/vcodec/vdpu381_regs.h` 里按偏移找寄存器常量（`VDPU381_REG_*`，常见的有 `VDPU381_REG_TIMEOUT`、`VDPU381_REG_Y_HOR_STRIDE`、`VDPU381_REG_Y_STRIDE`、`VDPU381_REG_REF_POC_HIGH`），再按字段的 `*_SHIFT`、`*_WIDTH` 判差异的位属于哪个字段；单元 2 用 `vdpu981_regs.h` 的 `VDPU981_REG_*` 与同名的 `*_SHIFT`、`*_WIDTH`；单元 3 用 `src/rockchip/venc/vepu580_regs.h` 的 `VENC_580_*_SHIFT`、`_MASK`（例如 `VENC_580_REG_NAL`、`VENC_580_PPS_INIT_QP_SHIFT`、`VENC_580_SLICE_CABAC_INIT_IDC_MASK`）；单元 4 用 `vdpu121_regs.h` 的 `VDPU121_R<寄存器号>_*`（寄存器 51 的 `R51_STREAM_LEN`、57 的 `R57_DEC_E` 与 `R57_PIC_INTERLACE_E`、120 的 `R120_M2_TOPFIELDFIRST_E`、122 的 `R122_M2_STRM_START_BIT` 与 `R122_M4_STREAM_START_BIT`、136 的 `R136_M2_FCODE_FWD_HOR` 一类）；单元 5 用 `rkjpegd_regs.h` 的 `RKJPEGD_R<寄存器号>_*`（`R1_DEC_E`、`R2_YUV_OUT_FORMAT`、`R2_FILL_DOWN_E`、`R4_QTABLES_SEL`、`R4_HTABLES_SEL`、`R5_UV_HOR_VIRSTRIDE`、`R7_QTBL_LEN` 一类）。
3. 拿该字段到格式文档里找依据：H.264、HEVC、VP9、AV1 的 `reference.md` 逐段写每个寄存器写什么、为什么，`design.md` 的"设计选择"表写与 MPP 不同的取值；公共层的"五段与字段"一节写五段的划分与公共寄存器。H.264 编码的六段看 [H.264 编码的接口](../../encode/h264-regs/reference.md) 的"控制段与基础段"与"调优段"两表、[H.264 编码的设计](../../encode/h264-regs/design.md)，码率与调优相关的寄存器另看 [码率控制的设计](../../encode/rate-control/design.md) 与 [接口](../../encode/rate-control/reference.md)；HEVC 编码的五段看 [HEVC 编码的接口](../../encode/hevc-regs/reference.md) 第 6、9、10 节（语法寄存器、调优段、每帧的控制段与基础段）与 [HEVC 编码的设计](../../encode/hevc-regs/design.md) 的"每帧的控制段与基础段"一节，码率段的两种格式差异与其他两种格式共用的寄存器另看码率控制的两份与"帧间预测相关的寄存器与缓冲对照"一表。旧格式与 JPEG 的依据在 [旧格式的接口](../../decode-regs/legacy/reference.md)、[旧格式的设计](../../decode-regs/legacy/design.md) 与 [JPEG 的接口](../../decode-regs/jpeg/reference.md)、[JPEG 的设计](../../decode-regs/jpeg/design.md)。JPEG 编码的依据在 [JPEG 编码的接口](../../encode/jpeg/reference.md) 的"位域头"与"寄存器映像、尾与结果"两节与 [JPEG 编码的设计](../../encode/jpeg/design.md) 的"寄存器映像""设计选择"两表：前者写每个寄存器取什么、后者写与参考不同的取值。
   - 文档写明这一处与 MPP 不同、或写明这一取值的选择：把该句的文档路径与行号写进已知差异表，掩码只覆盖那几位；文档写明了 MPP 的取值或差异只在某类帧上出现时，用 `MppBits`、`OursBits` 与条件收窄。
   - 文档写明这一字段取调用方的布局（行距、平面大小、码流长度与起始位）：写进布局表，按规则核对。
   - 文档没写：查 MPP 的源码与两边的输入。是寄存器库的缺陷就改库、加单测；是缺文档就补文档再登记；是两边的输入不同就查明输入的来源，留作未解释并写明改正的位置。
4. 地址寄存器（`driver/video_wtab.h` 的地址表）只比两边是否都写非 0，不比数值：MPP 写缓冲号、我方写假地址。判读地址类差异时看"一方写了地址、另一方写 0"落在哪个参考槽、哪类帧，不看异或值。

私有表的字节差异（`MEMDIFF` 行）另判两步：

5. `MEMDIFF <段> frame <k> table <名> first=0x<字节> bytes=<n> mpp=<十六进制> ours=<十六进制>` 的 `first` 是这张表里首个不同的字节，`bytes` 是未被已知区间盖住的不同字节数。`mpp=` 与 `ours=` 是两边从 `first` 起的 16 个字节。`-v` 时另写的 `MEMRANGE` 行给出每一段连续不同的字节（`+0x<起点> len=<n>`），一段一行。
   - 按表名找寄存器库文档里这张表的位表或布局，把 `first` 换算成"格内偏移"再对到字段：H.264 的 `spspps` 是 256 格、每格 48 字节，位表见 [H.264 的接口](../../decode-regs/h264/reference.md) 第 2、3 节；HEVC 的 `spspps` 是 64 格、每格 112 字节（布局见第 1.3 节），位表见 [HEVC 的接口](../../decode-regs/hevc/reference.md) 第 4 节；VP9 的 `delta` 见 [VP9 的接口](../../decode-regs/vp9/reference.md) 第 2 节；AV1 的每参考帧的 CDF 见 [AV1 的设计](../../decode-regs/av1/design.md) 的"每参考帧的 CDF"一节，全局运动见同目录 [reference.md](../../decode-regs/av1/reference.md) 第 11 节；MPEG-1/2 与 MPEG-4 的 `qtable` 见 [旧格式的接口](../../decode-regs/legacy/reference.md) 第 5、9 节；VP8 的 `prob` 见同目录第 9 节；JPEG 的 `table` 见 [JPEG 的接口](../../decode-regs/jpeg/reference.md) 第 2 节。
   - 文档写明这一处与 MPP 不同、或写明这一取值的选择：把该句的文档路径与行号写进已知差异表的内存一类（`RoKnownMem`），区间只覆盖文档说明的那几个字节；文档没写就留作未解释。

地址寄存器的缓冲内偏移（`ADDROFF` 行）再判两步：

6. `ADDROFF <段> frame <k> reg=0x<偏移> mpp_off=0x<X> ours_off=0x<X> ours_block=<块名>` 的 `mpp_off` 是 MPP 记下的缓冲内偏移（没记下按 0），`ours_off` 是我方地址减去所在块的基址，块图见该段的 `DUMPMAP` 行。
   - 先看这个寄存器在格式文档里写的是什么：地址由调用方给的（colmv、参考表面、概率表、段图、码流、解码器级块里的各段），两边的缓冲划分不同，偏移按构造就不同，按偏移布局表的 `PLACE` 规则核对（两边的偏移仍有大小关系的按 `COVER` 核对；VP9 的 colmv 与段图按落点规则 `SURFACE_COLMV`、`SEGMAP` 核对，落点不成立时 `ours_block` 与 `ours_off` 指出我方实际指到哪里）；文档写明我方在某类帧上有意改指别处的（VP9 的全 0 段图区与本帧 colmv），按地址落点的已知差异表核对；文档写明两边的偏移取值本身不同的（MPEG 的码流基址、VP8 关键帧的参考地址），按已知差异表的地址偏移类核对。
   - 其余情形按"判读差异"的前四步查寄存器库的文档与两边的输入，查不出就留作未解释。

编码段的差异另有一类来源：设备替身回填的统计量。MPP 的编码 HAL 在每帧结束后按状态段的 `madi`、`madp` 与 `madi_b16num0`～`3`、`md_sad_b16num0`～`3` 等计数更新调优状态（`vepu580_h264e_tune_stat_update`），下一帧的调优补丁（`vepu580_h264e_tune_reg_patch`）据此改写色度 KLUT 的权重与偏移、ATR 与自适应变换的权重与阈值、RDO 与运动搜索的阈值（`klut_wgt`、`klut_ofst`、`lvl16_atr_wgt`、`atf_rdo_intra_wgt`、`atf_rdo_skip_cime_thd0`～`atf_rdo_skip_cime_thd3`、`atf_rdo_skip_atf_wgt` 的 13 个字段、`cime_sqi_multi`、`rime_sqi_multi`、`lvl16_intra_ul_cst_thld`、`quant_f_bias_P`、`iprd_csts`、`rdo_cfg`、`rdo_sqi_cfg`、`ATR_THD1`、`cime_pmv_set_zero`、`cime_sad_th0`、`cime_sad_pu16_th`、`move_lambda` 各字段）。照这个过程，本程序的 `-enc-stat <n>` 把回填的每个统计字都设成同一个 n，`madi` 与 `madp` 分别是该字除以 `num_b16`、`num_ctu`，两者都等于 1，达不到 `mb_avg_madp_thd` 的最低一档 192，调优状态因此停在静止一级；`-enc-stat 256` 与缺省 `-enc-stat 0` 的 70 个作业写表逐行相同（101,088 行，0 行不同）。要在电脑上判这些寄存器，设备替身要按字分别给统计量（`madp` 与分块计数取不同的值），在那之前 `-enc-stat` 试不出差别，这类寄存器不登记为已知差异。HEVC 的调优补丁（`vepu580_h265e_tune_reg_patch`）同样按这些计数改写权重与阈值，`-enc-stat 256` 与缺省 `-enc-stat 0` 的两次 `-mpp-dump -enc -v` 输出逐字节相同（十一段 170,142 行，含 HEVC 的 69,053 行），同样试不出差别。

JPEG 编码没有这一类：MPP 的 JPEG HAL 从状态段只读回两项——`0x1B4` 取 `val & 0x70` 的三个错误位记进 `hw_status`、`0x0D4` 除以 8 记进码流长度 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:761-779][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:877-880]；`hal_jpege_vepu2_ret_task` 把它们原样交给 `task->hal_ret` [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpege/hal_jpege_vepu2_v2.c:1033-1045]。两项都不参与下一帧的寄存器，设备替身回填的码流长度因此改不了任何写表。

例：`DIFF h264-main frame 0 reg=0x080 class=value mpp=0x0003FFFF ours=0x00EFFFFF`。`0x080` 是 `VDPU381_REG_TIMEOUT`（reg032）的字节偏移，整寄存器就是硬件超时阈值；`docs/video/decode-regs/common/reference.md` 第 1.1 节写明本库按像素数分四档、MPP 三种格式都写固定的 `0x3FFFF`，因此这一处登记为已知差异，掩码是整寄存器，`MppBits` 锁住 MPP 的 `0x3FFFF`。

已知差异的项、掩码与出处见 [design.md](design.md) 的"已知差异"一节；完整清单在 `mesa/tests/regoracle/regoracle_known.h`，两张布局表在 `mesa/tests/regoracle/regoracle_layout.h`。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/regoracle/` | — |
| `selftest` | L2 | `pwsh -NoProfile -File mesa/tests/regoracle/build-regoracle.ps1 -Mpp {root}/../ext-src/rockchip-mpp && mesa\tests\out\regoracle-x64\regoracle.exe -selftest` | `^regoracle selftest: PASS \([1-9][0-9]* checks\)$` |

- `code` 写 [README.md](README.md)"代码位置"表的整个 `mesa/tests/regoracle/` 目录：构建脚本、MPP 的编译清单、POSIX 替身、假平台与设备替身、段表、比较器、已知差异表与布局表、入口与 `-selftest`，以及清单运行的脚本与清单。MPP 的源码在仓库旁的 `ext-src/rockchip-mpp`，不进仓库，不写进来；它的版本由构建脚本钉住的提交核对。被对照的寄存器库与两个探针（`vdecprobe`、`vencprobe`）归各自的模块。
- `selftest` 按"自测命令"一节先编（`-Mpp` 取仓库旁的 MPP 源码根，钉住的提交不符时构建停止），再运行 `-selftest`：替身、比较器与三张表的 244 项检查，不调 MPP 的解码、不读内置码流。本机实跑一次（MPP 159 个文件与本程序 8 个文件冷编）约 69 秒，构建一行 `BUILD-REGORACLE PASS mpp=7916c3cc000f mpp_files=159 own_files=8 warnings=0 machine=X64`，末行 `regoracle selftest: PASS (244 checks)`。
- `-mpp-dump` 与 `-ours` 的逐寄存器比较要先编两个探针并各自运行一遍 `-dump`，命令链太长，不写成 `L2`；"当前读数"一节的读数按需手工重跑。
- 本模块是电脑上的对照工具，不连开发板，没有判据文件（`board-checks.psd1`），本表因此没有 `切片` 行。
