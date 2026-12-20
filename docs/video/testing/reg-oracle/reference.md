# 寄存器对照测试台的构建与用法

本文件写构建脚本 `mesa/tests/regoracle/build-regoracle.ps1` 的参数、产物与末行，`regoracle.exe` 的用法、输出行形与退出码，以及 `build-info.txt` 的内容。设计见 [design.md](design.md)，MPP 的外部事实见 [platform.md](platform.md)。

## 构建脚本

在 `rk3588gpu-win` 仓库根目录运行：

```
pwsh -NoProfile -File mesa\tests\regoracle\build-regoracle.ps1 -Mpp ext-src\rockchip-mpp
```

| 参数 | 内容 |
|---|---|
| `-Mpp <目录>` | 必给。MPP 的源码根，要求含 `mpp/mpp.c` |
| `-OutDir <目录>` | 产物目录，缺省 `<仓库>/mesa/tests/out/regoracle-x64`；仓库由脚本位置推出 |
| `-MppCommit <提交>` | 只在换了要对照的 MPP 版本时给出，代替脚本里钉住的提交 |
| `-CompileOnly` | 只编清单里的 MPP 文件，不编本项目的文件、不链接 |
| `-Clean` | 删除产物目录后全量重建 |

脚本的行为：

- 用 `vcvarsall.bat x64` 取环境，`clang-cl.exe` 与 `lld-link.exe` 取 VS 自带 LLVM 目录。
- 核对 MPP 的 `git rev-parse HEAD` 与钉住的提交，不同即停止（给出 `-MppCommit` 时以它为准）；`git status --short` 不为空时只在 `build-info.txt` 记行数，不停止。
- 产物目录落在 MPP 树里时停止，不写 `ext-src` 下任何文件；不在 MPP 树里运行任何程序或脚本，只用上面两条只读的 git 查询。
- 按清单编译 MPP 的文件：`/c /utf-8 /clang:-std=gnu11 /FI mppwin_prelude.h -w /O1 /Zi /MT`，宏为 `_GNU_SOURCE`、`_CRT_SECURE_NO_WARNINGS`、`HAVE_H264D`、`HAVE_H265D`、`HAVE_VP9D`、`HAVE_AV1D`、`HAVE_MPEG2D`、`HAVE_MPEG4D`、`HAVE_VP8D`、`HAVE_JPEGD`、`HAVE_H264E`、`HAVE_H265E`、`HAVE_JPEGE`（解码器与编码器的宏取自 MPP 的 `mpp/codecs.cmake`；MPEG-1 与 MPEG-2 是同一个 `HAVE_MPEG2D`；`HAVE_H264E`、`HAVE_H265E` 与 `HAVE_JPEGE` 同时决定 `enc_impl.c` 的编码器表与 `mpi.c` 的支持表。`HAVE_VEPU2` 不在这里定义：它在 MPP 的 CMake 里是构建变量，C 里同名的宏是能力位 `(1 << VPU_CLIENT_VEPU2)`）。
- 清单（`mesa/tests/regoracle/mpp-sources.txt`）分五类：解码栈、H.264 编码栈、JPEG 编码栈、HEVC 编码栈、MPI 层。编码三组各占一段注释写来由；JPEG 一组是编码器 `mpp/codec/enc/jpeg/jpege_api_v2.c`、头与量化表 `hal_jpege_hdr.c`、量化表的换算 `hal_jpege_base.c`、VEPU2 的 JPEG HAL `hal_jpege_vepu2_v2.c` 与它调用的 `vepu_common.c`；HEVC 一组是 `mpp/codec/enc/h265/` 的八个文件、HEVC 的码流改写 `hal_h265e_stream_amend.c` 与 VEPU580 的 HEVC HAL `hal_h265e_vepu580.c`（见 [platform.md](platform.md) 的"编码 HAL"一节）。
- 编译本项目的文件：`/c /W4 /WX /O2 /Zi /MT /utf-8`；含 MPP 头的文件另加 `/clang:-std=gnu11`，MPP 的头目录按系统包含目录（`/imsvc`）给出，头里的告警不计入本程序的警告数。只有本项目文件的告警计入 0 警告。
- 链接 `regoracle.exe`：清单里全部 MPP 的目标文件与本项目的目标文件一起链；`lld-link /WX /DEBUG /SUBSYSTEM:CONSOLE /MACHINE:X64`，只链系统库；链接后自己用 `dumpbin` 核对机器类型是 `8664 machine (x64)`、依赖只有系统 DLL（不含 `VCRUNTIME140.dll`、`MSVCP140.dll`）。
- `mpp/version.h` 由脚本按 MPP 的 `build/cmake/version.in` 的宏名写在产物目录的 `gen/` 下，不写 MPP 树。
- 增量：目标文件比源文件、清单、脚本、参数摘要与本目录下的头都新时跳过；参数或清单变了就全量重编。MPP 的头不单独比较：MPP 的提交核对只能发现版本变化，工作区脏时按 `build-info.txt` 的行数记录。

产物：

| 文件 | 内容 |
|---|---|
| `regoracle.exe` | 程序本体 |
| `regoracle.pdb` | 调试符号 |
| `build-info.txt` | 本次构建的记录，见下 |
| `gen/version.h` | 脚本生成的 MPP 版本头 |
| `obj/` | MPP 与本项目文件的目标文件、参数摘要 |

`build-info.txt` 记：运行时刻、MPP 根与提交、MPP 工作区的改动行数、产物目录、clang-cl 与 MSVC/SDK 的版本、两组编译参数与包含目录、链接参数、清单与 `version.h` 的 SHA-256、每个 MPP 源文件与本项目源文件的 SHA-256、可执行文件的大小与 SHA-256、PE 的机器类型与依赖、编译与跳过的文件数、警告数与末行。

末行：

| 情况 | 末行 |
|---|---|
| `-CompileOnly` 成功 | `BUILD-REGORACLE PASS compile-only mpp=<所编 MPP 提交的前 12 位> mpp_files=158 warnings=0` |
| 编译并链接成功 | `BUILD-REGORACLE PASS mpp=<所编 MPP 提交的前 12 位> mpp_files=158 own_files=8 warnings=0 machine=X64` |
| 失败 | `BUILD-REGORACLE FAIL <对象>: <原因>`，退出码 1 |

`mpp_files` 是清单里编译并链接的 MPP 文件数，`own_files` 是本项目的源文件数，`warnings` 是本项目文件与 MPP 文件的告警之和（MPP 一侧用 `-w`，目前为 0）。

## `regoracle.exe` 的用法

```
regoracle.exe -selftest
regoracle.exe -mpp-info
regoracle.exe -mpp-dump [-seg <名>[,<名>…]] [-v] [-mem]
regoracle.exe -mpp-dump -enc [-enc-bslen <n>] [-enc-stat <n>] [-enc-qpsum-bias <n>] [-seg <名>[,<名>…]] [-v]
regoracle.exe -mpp-dump -file <码流> -codec <h264|hevc|vp9|av1> [-v] [-mem]
regoracle.exe -ours <文件> [-seg <名>[,<名>…]] [-v]
regoracle.exe -ours <文件> -file <码流> -codec <h264|hevc|vp9|av1> [-v]
regoracle.exe -h
```

| 参数 | 内容 |
|---|---|
| `-selftest` | 运行 POSIX 替身、OS 层、假平台、设备替身、段表、编码配置与比较器的自测，不调 MPP 的解码与编码 |
| `-mpp-info` | 写 MPP 识别到的芯片、硬件号、八种解码编码的 HAL 与支持情况，以及 H.264、HEVC 与 JPEG 编码的 HAL 与支持情况 |
| `-mpp-dump` | 用 MPP 的解析器与 HAL 解码内置的码流，逐作业打印写过的每个寄存器 |
| `-enc` | 只与 `-mpp-dump` 同给：改用 MPP 的编码器编内置的 H.264、HEVC、JPEG 与 ROI 段（固定 QP；JPEG 在 RK3588 上按尺寸一帧一个或四个作业；ROI 四段每帧带一份 QP 图），不读码流。与 `-file` 同给按用法错误处理 |
| `-enc-bslen <n>` | 只与 `-mpp-dump -enc` 同给：让设备替身把状态段的码流长度（`0x4000`）回填成 `n` 而不是 256；只用于核对这个回填值不进写表 |
| `-enc-stat <n>` | 只与 `-mpp-dump -enc` 同给：让设备替身把状态段的每个统计字回填成 `n` 而不是 0；用途同上 |
| `-enc-qpsum-bias <n>` | 只与 `-mpp-dump -enc` 同给：让设备替身把回填的 QP 和（`0x400C`）加上 `n`（缺省 0）。开了 ROI 之后硬件的 QP 和是各块调整后 QP 的和，替身仍按"块数 × 帧 QP"算；这个开关只用于核对它不进写表 |
| `-ours <文件>` | 读解码探针或编码探针的输出（解码的 `-dump`、`-scan -regs`，编码的 `-dump -regs`），对文件里出现、且在段表里的每一段运行 MPP（解码段解码，编码段按固定 QP 编码），逐帧逐寄存器比较；带 `-file` 时只比输入里与这份码流同名的那一段 |
| `-seg <名>[,<名>…]` | 段名列表，逗号分隔；`-mpp-dump` 缺省是段表里有取包实现的全部 58 段（带 `-enc` 时是编码的二十段），`-ours` 缺省是文件里出现的全部段。编码段的名字只与 `-enc` 同用，解码段的只在不带 `-enc` 时用 |
| `-file <码流>` | 与 `-codec` 成对，且与 `-seg`、`-enc` 互斥。`-mpp-dump`：解磁盘上的一份码流，段名取文件名去掉扩展名（见"段表"一节的"动态段"）；`-ours`：MPP 一侧也解这份码流，只比输入里与它同名的那一段，按截断点配对并核对帧标识（见"`-ours` 的输出"） |
| `-codec <格式>` | 与 `-file` 同给：`h264`、`hevc`、`vp9` 或 `av1` |
| `-v` | `-mpp-dump`：地址寄存器行尾再写缓冲的文件号、大小与缓冲内偏移，并打印行缓冲条目；`-ours`：连已知差异表与布局表解释掉的差异也写 `DIFF` 行 |
| `-mem` | 只与 `-mpp-dump` 同给：每个作业再写它送出的私有表（`MPPMEM` 行）。与别的命令同给按用法错误处理 |
| `-h`、`--help` | 写用法，退出码 0 |

不给参数、参数不认识、`-selftest` 或 `-mpp-info` 带多余参数、`-seg` 缺名字或段名不在两张表里、`-ours` 没给文件、`-enc`、`-mem`、`-enc-bslen`、`-enc-stat`、`-enc-qpsum-bias` 与 `-mpp-dump` 之外的命令同给、`-enc-bslen`、`-enc-stat` 或 `-enc-qpsum-bias` 没带 `-enc`、`-seg` 点名另一类的段时：标准输出写一行原因与用法，退出码 64。`-ours` 的文件读不到（不存在、空文件、读失败）也按用法错误处理，退出码 64。

`-file` 与 `-codec` 的用法错误各写一行原因，退出码 64：只给一个时写 `regoracle: -file and -codec go together`；`-codec` 不是四者之一时写 `regoracle: -codec must be h264, hevc, vp9 or av1, got "<值>"`；与 `-seg` 同给时写 `regoracle: -file cannot be combined with -seg`；`-file` 的路径或文件名不合用（太长、没有文件名）时写该函数的原因。码流读不进、容器与格式不符时不是用法错误：`-mpp-dump` 的该段写一行 `SEGERR`（原因见"`-mpp-dump` 的输出"），`-ours` 的该段写一行 `SEGERR`（原因同），退出码 2。

### 自测的输出

每项一行，全部通过时末行是汇总：

```
CHECK <名字>: PASS
CHECK <名字>: FAIL (<原因>)
regoracle selftest: PASS (<n> checks)
```

有失败时末行写 `regoracle selftest: FAIL (<n> checks)`，退出码 1，`n` 是检查项总数。

| 检查项 | 期望 |
|---|---|
| `mutex-recursive-static` | 静态初始化的可重入互斥量，同一线程加锁两次、解锁两次都成功 |
| `cond-signal` | 另一线程发信号，等待方在 1 秒内返回 0 |
| `cond-timedwait-30ms` | 等 30 ms、没人唤醒时返回 `ETIMEDOUT`，实际耗时 20～500 ms |
| `once-two-threads` | 两个线程同时调用 `pthread_once`，回调只执行一次 |
| `semaphore-post-wait` | 初值 0 的信号量由另一线程 `sem_post`，`sem_wait` 返回 0 |
| `clock-monotonic` | `CLOCK_MONOTONIC` 在 `usleep(10000)` 之后前进不少于 5 ms |
| `open-proc-compatible` | `open("/proc/device-tree/compatible")` 后 `read` 得到 16 字节 `rockchip,rk3588` 加一个 0 字节 |
| `open-dev-missing` | `open("/dev/mpp_service", O_RDWR)` 返回 −1，`errno` 为 `ENOENT` |
| `stub-ioctl-mmap` | `ioctl` 与 `mmap` 各连调两次：都返回失败、`errno` 为 `ENOSYS`，两个桩各写一行原因（调用计 2 次、原因计 1 次） |
| `os-malloc-aligned` | `os_malloc` 取 4096 对齐、100 字节的块返回 0，指针按 4096 对齐，`os_free` 不崩溃 |
| `fake-allocator-fd-sequence` | 假分配器连分三块再释放第二块、再分配一块：`fd` 依次为 64、65、66，第四块取回 65 |
| `fake-allocator-alignment` | 四块都按 4096 对齐 |
| `fake-allocator-zeroed` | 四块的内容都是 0 |
| `ring-alias` | 环形缓冲的两个视口指向同一段内存：写第一个视口后从第二个视口读到同样的字节 |
| `ring-resize-preserve` | resize 之后旧内容还在，新的缓冲区仍是两个视口 |
| `hwid-rkvdec` | `mpp_get_client_hw_id(VPU_CLIENT_RKVDEC)` 返回 `0x53813F05` |
| `hwid-av1dec` | `mpp_get_client_hw_id(VPU_CLIENT_AV1DEC)` 返回 `0x98180001` |
| `hwid-other-zero` | `mpp_get_client_hw_id(VPU_CLIENT_VDPU1)` 返回 0，标准错误一行原因 |
| `hwid-vdpu2` | `mpp_get_client_hw_id(VPU_CLIENT_VDPU2)` 连调两次都返回 0；标准错误恰多一行带客户端号的原因（2 次调用、1 行原因） |
| `hwid-jpegd` | `mpp_get_client_hw_id(VPU_CLIENT_JPEG_DEC)` 连调两次都返回 0；标准错误恰多一行带客户端号的原因（2 次调用、1 行原因） |
| `ioctl-mpp-service-v1` | `mpp_get_ioctl_version()` 返回 `IOCTL_MPP_SERVICE_V1` |
| `mpp-enc-hal-lookup` | 按 `-mpp-info` 同一查法（试序见 `-mpp-info` 的输出一节）查 `MPP_VIDEO_CodingAVC` 的编码 HAL：非空，名字是 `hal_h264e_vepu580`，`client` 是 16，`soc_type` 表含 `ROCKCHIP_SOC_RK3588`；查不到时原因写编码 7、试过的客户端号 16、芯片 22 三个数 |
| `mpp-enc-hal-lookup-hevc` | 同形查 `MPP_VIDEO_CodingHEVC`：非空，名字是 `hal_h265e_v580`，`client` 是 16，`soc_type` 表含 `ROCKCHIP_SOC_RK3588`；查不到时原因写编码号、试过的客户端号与芯片号三个数 |
| `mpp-enc-hal-lookup-jpeg` | 同形查 `MPP_VIDEO_CodingMJPEG`：非空，名字是 `hal_jpege_vepu2`，`client` 是 18，`soc_type` 表含 `ROCKCHIP_SOC_RK3588`；查不到时原因写编码号、试过的客户端号（16 与 18）与芯片号三个数 |
| `dev-reg-write` | 写 `0x020` 起三个字、再用一个字覆盖 `0x024`，送出作业：作业里恰好 `0x020`、`0x024`、`0x028` 三个字，`0x024` 是后写的值 |
| `dev-reg-offset` | `mpp_dev_set_reg_offset(dev, 139, 0x2C000)` 后送出作业：偏移表里寄存器 139 对应 `0x2C000`（字节偏移 `0x22C`） |
| `dev-status-fill` | RKVDEC 设备读回 `0x380` 起四个字：第一个字是 `0x00000107`，其余取自镜像 |
| `dev-status-fill-av1` | AV1 设备读回 `0x004` 起四个字：第一个字是 `0x00001100`，其余取自镜像 |
| `dev-status-fill-vdpu2` | VDPU121 设备写单元 4 的寄存器范围 `0x0C8`～`0x278` 的 109 个字、整份读回：`0x0DC` 是 `0x00000011`，其余读回等于写入值 |
| `dev-status-fill-jpeg` | rkjpegd 设备整份写、整份读回 42 个字：`0x004` 是 `0x00000340`，其余读回等于写入值 |
| `dev-client-mask` | 能力掩码外的客户端调用 `mpp_dev_init` 返回 `MPP_ERR_VALUE`，标准错误一行原因 |
| `dev-enc-init` | `VPU_CLIENT_RKVENC` 接进客户端表；`VPU_CLIENT_VEPU2`（18）返回 `MPP_NOK`、`VPU_CLIENT_VDPU1_PP`（2）返回 `MPP_ERR_VALUE`，两条原因里各带客户端号 |
| `dev-enc-write-segments` | RKVENC 作业写 `0x300`、`0x310`、`0x3050`、`0x347C`：捕获里四个偏移与取值都在，没有越界原因 |
| `dev-enc-status-fill` | RKVENC 读回 `0x02C` 与 `0x4000` 起 `0x40` 字节：`0x02C` 为 `0x00000001`、`0x4000` 为 `0x00000100`、`0x400C` 为 `0x00000B9A`（99 个宏块 × QP 30），其余为 0 |
| `dev-enc-qp-sum-1080` | `0x300` 为 `0x00001A00`、`0x310` 为 `0x008700EF`：`0x400C` 为 `0x00033CC0`（8,160 个宏块 × QP 26） |
| `dev-enc-qp-sum-missing` | 不写 `0x310`：`0x400C` 为 0，原因里带 `0x310` |
| `dev-enc-qp-sum-hevc` | HEVC 作业（`0x300` 的 bit0 为 1），`0x300` 为 `0x00201A15`、`0x310` 为 `0x00110015`：`0x400C` 为 `0x00002838`（396 个 8×8 块 × QP 26），`0x02C` 为 `0x00000001`、`0x4000` 为 `0x00000100` |
| `dev-enc-qp-sum-hevc-1080` | `0x300` 为 `0x00481E15`、`0x310` 为 `0x008600EF`：`0x400C` 为 `0x000ED4E0`（32,400 个 8×8 块 × QP 30） |
| `dev-enc-qp-sum-hevc-4k` | `0x300` 为 `0x00601E15`、`0x310` 为 `0x011F01FF`：`0x400C` 为 `0x00438000`（147,456 个 8×8 块 × QP 30） |
| `dev-enc-qp-sum-avc-unchanged` | `0x300` 为 `0x00001E14`、`0x310` 为 `0x00110015`（`base_176x144` 第 0 帧的真实取值）：`0x400C` 为 `0x00000B9A`（99 个宏块 × QP 30） |
| `dev-enc-dec-unchanged` | RKVDEC 的 `0x380` 与 AV1 的 `0x004` 读回仍是 `0x00000107` 与 `0x00001100` |
| `dev-jpege-init` | `VPU_CLIENT_VEPU2_JPEG`（19）接进客户端表；`VPU_CLIENT_VEPU2`（18）返回 `MPP_NOK`，原因里带客户端号 |
| `dev-jpege-single` | JPEG 编码作业写 `0x19C`、`0x1AC`、`0x1B4` 与 `0x0D4`（`single` 第 0 段的真实取值）：捕获里四个偏移与取值都在；整份读回 736 字节之后 `0x0D4` 为 `0x00000800`、`0x1B4` 为 `0x00001403`，`0x19C` 仍是写入值 |
| `dev-jpege-delimit-4` | 四份寄存器依次写，前三份之后各 `DELIMIT`，一次 `CMD_SEND`：四条捕获，第 k 条的 `0x1AC` 是第 k 份的值 |
| `dev-jpege-delimit-poll` | 接上一项，`CMD_POLL` 四次：四段读回缓冲的 `0x1AC` 各是自己那一份的写入值，`0x0D4` 都是 `0x00000800`，`0x1B4` 依次 `0x00011405`、`0x00011405`、`0x00011405`、`0x00001403`；第五次返回 `MPP_NOK`，原因带 `4 job(s) were sent` |
| `dev-jpege-delimit-offsets` | 两份寄存器各给寄存器 48 一个偏移（`0x1000` 与 `0x2000`，设想值），中间 `DELIMIT`：两条捕获各带自己的一条偏移，互不带对方的 |
| `dev-jpege-bslen-override` | `ro_dev_enc_fill_override(4096, 0)` 之后重做 `dev-jpege-single` 的写：读回 `0x0D4` 为 `0x00008000`；做完恢复缺省 256 |
| `segment-names-unique` | 段表里的 58 个段名互不相同 |
| `segment-format-fields` | 58 段的编码、单元号与格式号与段名前缀的约定相同，提交帧数合计 396 |
| `stream-av1-packets` | 八段 AV1 的包数等于向量头的时间单元数 |
| `stream-hevc-length` | 三段 HEVC 拼出的码流长度等于 `Params` 与各帧 `Data` 的长度之和 |
| `segment-mpeg2-fields` | 七次 MPEG-1/2 运行的段名与次序、单元 4、格式号与提交帧数；只有 `mpeg2-sony-ct3` 声明作业数 4 与四个 sw51 流长，其余六次不声明 |
| `stream-mpeg4-whole` | 两段 MPEG-4 各交出一包，长度等于向量头的 `EsBytes`；`mpeg4-demo` 声明 0 个作业，`mpeg4-packed` 不声明 |
| `stream-vp8-packets` | 18 段 VP8 每段交出的包数等于向量头的帧数（`008` 为 2、其余各 10，合计 172），每包长度等于 `Off[i+1] − Off[i]` |
| `stream-jpeg-big` | 11 段 JPEG 接在 VP8 之后、次序与 `-dump` 相同；`jpeg-big-4096` 拼出的长度等于 `VDVJ_BIG_BYTES`、CRC32 等于 `VDVJ_BIG_CRC32` |
| `stream-jpeg-buffer` | 一张图的包挂着 MPP 缓冲，`mpp_packet_get_buffer` 非空、长度等于图像字节数，缓冲内容与图像逐字节相同 |
| `file-ivf-vp9` | `libvpx-vp9-full/vp90-2-05-resize.ivf` 按 `-codec vp9` 建段：段名 `vp90-2-05-resize`、单元 1、格式 2、不分帧；交出 10 包，前两包 3,964 字节（CRC32 `0x0B4D7CCD`）、373 字节（`0x67DF104C`），第 11 次返回 0 |
| `file-ivf-av1` | `aom-av1-full/av1-1-b8-23-film_grain-50.ivf` 按 `-codec av1` 建段：单元 2、格式 17；10 包，前两包 15,294 字节（`0x0D038C4B`）、8,257 字节（`0x76E1A136`） |
| `file-webm-vp9` | `libvpx-vp9-full/vp90-2-10-show-existing-frame.webm` 按 `-codec vp9` 建段：13 包（每块一包），前两包 49,199 字节（`0x302FD2BE`）、22,628 字节（`0x23364D91`） |
| `file-annexb` | `jctvc-conformance/extracted/WPP_A_ericsson_MAIN_2/WPP_A_ericsson_MAIN_2.bit` 按 `-codec hevc` 建段：单元 1、格式 0、分帧模式；一包 67,554 字节、CRC32 `0xD69E69C3`，第二次返回 0 |
| `file-container-mismatch` | `vp90-2-05-resize.ivf` 按 `-codec av1` 打开失败，原因写文件名、`ivf`、fourcc `VP90` 与 `av1` |
| `file-missing` | `ext-src` 下不存在的文件按 `-codec h264` 打开失败，原因写文件名与 `errno` 的文字 |
| `dump-parse-frames` | 合成的三行写表条目、一行 `entries=` 与一帧 `not submitted` 读回：一帧三个条目，不提交的项不计帧 |
| `dump-entry-count-mismatch` | 条目数与 `entries=` 不符的合成帧：整段记工具错误，原因写两个数，一个寄存器都不比较 |
| `cmp-equal` | 非地址寄存器两边相同：`compared` 与 `equal` 各加 1 |
| `cmp-known-mask-full` | 非地址寄存器不同、已知差异表的掩码覆盖全部不同的位：`known` 加 1，`unknown` 不变 |
| `cmp-known-mask-partial` | 掩码只覆盖一部分：`unknown` 加 1，`DIFF` 行的 `xor` 是去掉掩码之前的异或值 |
| `cmp-addr-both-nonzero` | 地址寄存器两边都写非 0（取值不同）：`addr_ok` 加 1 |
| `cmp-addr-mpp-zero` | 地址寄存器 MPP 写 0、我方非 0：`unknown` 加 1，`class=addr` |
| `cmp-absent-zero` | 非地址寄存器我方缺、MPP 写 0：`absent_zero` 加 1，不写 `DIFF` 行 |
| `cmp-ours-absent-nonzero` | 我方缺、MPP 非 0：`unknown` 加 1，`DIFF` 行写 `ours=absent` |
| `cmp-offset-outside-table` | 可写表以外的偏移（`0x028`）只在 MPP 一方：不比、不计 |
| `cmp-frame-count-mismatch` | 两边帧数不同（2 对 3）：工具错误，原因写 `mpp jobs 3, dump frames 2, dump pictures 2`，退出码 2 |
| `cmp-align-sequential` | 三幅图像、第 1 幅只有要点行没有写表，MPP 2 个作业：按出现次序对齐，`mpp_only` 为 0，不写 `MPPONLY` |
| `cmp-align-pictures` | 同上，MPP 3 个作业（等于图像数）：按图像号对齐，第 1 幅的作业写一行 `MPPONLY <段> picture 1: no write table in the dump`，`mpp_only` 为 1，`compared` 只含两帧 |
| `cmp-align-pictures-mismatch` | 同上，MPP 4 个作业：工具错误，原因写 `mpp jobs 4, dump frames 2, dump pictures 3` |
| `cmp-align-declared` | 声明 4 个作业的段（10 幅写表帧、4 个作业）：只比较前 4 帧，`frames` 为 10，`mpp_only` 为 0 |
| `cmp-align-declared-zero` | 声明 0 个作业的段（4 幅写表帧）：写一行 `SKIP <段>: mpp jobs 0 (declared 0)`，`compared` 为 0，`frames` 为 4 |
| `cmp-addrflag` | VP8 `0x220` 两边地址都非 0、bit0 MPP 1 我方 0：一条 `addr_ok` 加一条 `unknown`（`class=addrflag`） |
| `cmp-addrflag-equal` | VP8 `0x254` 的标志位两边相同、地址不同：`addr_ok` 与 `equal` 各加 1；MPP 取值里的文件号低位不算标志位 |
| `cmp-addrflag-mpeg` | MPEG 格式的 `0x220` 不是地址、不带标志：按非地址寄存器比较，不出 `addrflag` |
| `cmp-exit-codes` | 全部相符的合成段退出码 0；有一处未解释差异时退出码 1 |
| `cmp-known-mpp-bits` | 带 `MppBits` 0xC 的项：MPP 写 0xC、我方 0x3 时 `known` 加 1；MPP 写 0x8 时 `unknown` 加 1 |
| `cmp-known-ours-bits` | 带 `OursBits` 0x3 的项：我方写 0x3 时 `known` 加 1；我方写 0x1 时 `unknown` 加 1 |
| `cmp-known-cond` | 条件是同一帧 `0x034` 的 bit0：两边都为 1 时放通；只有我方为 1、或我方缺 `0x034` 时不放通 |
| `cmp-known-two-items` | 同一偏移两项各管两位：合起来放通四位的差异，标识写 `test-low+test-high`；只给其中一项时 `unknown` 加 1 |
| `cmp-known-addr-mpp-zero` | 地址项：MPP 写 0、我方非 0 时 `known` 加 1；MPP 非 0、我方为 0 时 `unknown` 加 1；地址项不放通非地址寄存器 |
| `cmp-known-addr-mpp-nonzero` | 反方向的地址项：`jpege_parts4_1920x1080` 第 0 段的真实读数 `0x0C8` MPP `0x00000040`、我方 0 时 `known` 加 1（标识 `jpeg-enc-unused-plane-addr`）；同一个寄存器反过来（MPP 0、我方 `0x40`）与 H.264 的 `0x2D0` 出现反方向时 `unknown` 加 1 |
| `cmp-known-prev-seg-feature` | VP9 上一帧段 feature 的条件项：`vp90-2-21-resize_inter_320x180_5_1-2` 第 11 帧的实测读数，`0x110`、`0x114` 的 MPP `0x000006E6`、我方 0 且同一帧 `0x10C` 两边都为 0 时两处 `known` 加 1（标识 `vp9-prev-seg-feature-cleared`）；`0x118` 在这份码流里两边全程为 0（该偏移没有数据），用例取构造值 MPP `0x000006E6`、我方 0，使这一项在条件成立时放通、条件不成立时记 `unknown`，首例因此取得三处 `known`；`0x10C` 两边写 `0x00000402`（段 0 有一项 feature）时三处 `unknown` 加 1；我方 `0x110` 写非 0 值时这一处 `unknown` 加 1 |
| `cmp-layout-cover` | 布局字段 COVER：我方 0xC、MPP 0xB 时 `layout` 加 1；我方更小或 MPP 为 0 时 `unknown` 加 1 |
| `cmp-layout-len` | 布局字段 LEN：我方 0x154、MPP 0x180 时 `layout` 加 1；MPP 0x100 时 `unknown` 加 1 |
| `cmp-layout-byte` | 布局字段 BYTE：起始位 72 对 0 时 `layout` 加 1；68 对 0 时 `unknown` 加 1 |
| `cmp-layout-other-bits` | 布局字段之外另有一位不同：`unknown` 加 1 |
| `cmp-layout-cond` | 带条件的布局项：`jpege_parts4_1920x1080` 第 0 段的真实读数 `0x0D4` MPP `0x002FCD8B`、我方 `0x001FFD90`、两边 `0x1AC` 为 `0x0100FFD0` 时 `layout` 加 1（标识 `jpeg-enc-buf-limit-first-part`）；`0x1AC` 为 `0x0100FFD1`（第 1 段）时 `unknown` 加 1；第 1 段而我方更大时按 `jpeg-enc-buf-limit` 记 `layout`；缺 `0x1AC` 时 `unknown` 加 1 |
| `cmp-layout-with-known` | 同一寄存器里布局字段与一个已知差异位都不同：记一次 `known`，两组标识都写出 |
| `cmp-layout-window` | 码流窗口：MPP `0x0CC` = `0x0800243E`、`0x1E8` = `0x36007530`，我方 `0x08002444`、`0xF6007530`（这一组是手工构造的示例值，两边都是 74,211 位；自制码流下 `mpeg4-packed` 第 0 帧的真实窗口是长度 11,345、起始位 61，两边 90,699 位）时两个字段 `layout`；我方长度多 1 字节、起始位改为 60、我方缺 `0x1E8` 时两处 `unknown`；`0x0CC` 字段之外的位不同时只有 `0x0CC` 记 `unknown`；只登记一项时表核对不通过 |
| `cmp-mem-byte-mask-table-cond` | 字节掩码与表内字节条件：HEVC `spspps` 每格第 24 字节掩码 `0x02`、条件同一格第 23 字节 `& 0x40 == 0`；MPP `03`、我方 `01`、第 23 字节两边 `00`（`AMP_A_Samsung_7` 第 0 帧）时 `mem_known`；第 23 字节两边 `40` 时 `mem_unknown`；第 0 格我方 `00` 时 `mem_unknown`，`MEMDIFF` 只报这一字节 |
| `cmp-mem-ours-zero` | 我方为 0（按项）：随程序编进来的表里 HEVC `rps` 是 32 个 4 字节的长期项与 64 个 48 字节的短期集合；`LTRPSPS_A_Qualcomm_1` 第 1 帧两边的表（MPP 写 SPS 的整份清单、我方只写 st[8]）时 `mem_known`；我方 st[8] 第一字节改为 `02`（MPP `01`）时 `mem_unknown`，`MEMDIFF first=0x200 bytes=1`；`RAP_A_docomo_6` 第 81 帧两边的表（我方 st[0] 为 `22F8FFECFF050010`、MPP 为 `04F8FFEDFFD3FF87FF0F`，有 3 个不同字节我方为 0）时 `mem_unknown`，`MEMDIFF first=0x80 bytes=7`，我方为 0 的字节不被放通 |
| `cmp-mem-reg-cond` | 寄存器条件：VP8 `prob` 第 1～3 字节，条件 `0x0E4 & 0x00004000 == 0`；MPP `14 FF 80`、我方 `00 00 00`，两边 `0x0E4` = `0x00000030`（`vp8-own-002` 第 2 帧）时 `mem_known`；两边 `0x00004030` 时 `mem_unknown`、`MEMDIFF first=0x1 bytes=3`；我方缺 `0x0E4` 时 `mem_unknown` |
| `cmp-mem-whole-byte` | 不带收窄的已有项：编进程序的 `h264-spspps-scaling-addr` 放通 H.264 `spspps` 第 0 格第 40～42 字节的整字节（`h264-baseline` 第 0 帧我方 `70 00 20`、MPP 0）；第 43 字节不同时 `mem_unknown` |
| `cmp-hevc-ref-slot-order` | HEVC 参考槽只次序不同：MPP `0x10C` = `0x48`、`0x110` = `0x40`，我方 `0x40`、`0x48`，两边 `0x18C` = `0x3`，地址按同一次序交换（`RAP_A_docomo_6` 第 2 帧）时两个 POC 寄存器记 `known=hevc-ref-slot-order`，没有 `unknown`，`-v` 写 `REFMAP … ours->mpp=0->1,1->0` |
| `cmp-hevc-ref-set-differs` | 同一输入我方 `0x110` 改为 `0x4A`：POC 多重集不同，逐槽比较，两处 `unknown`，没有 `REFMAP` |
| `cmp-hevc-ref-same-order` | 我方照 MPP 的次序：六处 `equal`、四处 `addr_ok`，没有 `known` 与 `REFMAP` |
| `cmp-hevc-ref-valid-count` | 我方 `0x18C` = `0x1`（有效槽一个对两个）：逐槽比较，两个 POC 与 `0x18C` 三处 `unknown` |
| `cmp-hevc-ref-valid-absent` | 两边都没有 `0x18C`：不配对，两个 POC 寄存器 `unknown` |
| `cmp-hevc-ref-valid-high-mapped` | 有效位与 POC 高位换槽（设想值）：MPP 用槽 0、2（`0x18C` = `0x5`，槽 2 的 POC 高位 3），我方用槽 0、1（`0x3`，槽 0 的 POC 高位 3）时映射 `0->2,1->0`，三个 POC、`0x18C` 与 `0x320` 五处 `known`；我方槽 0 的 POC 高位改为 0 时 `0x320` 记 `unknown` |
| `cmp-hevc-ref-addroff-mapped` | 参考地址的缓冲内偏移（设想值）：MPP 槽 0 偏移 `0x100`、我方槽 1 偏移 `0x100`，映射后两处 `addroff_known`，`-v` 的 `ADDROFF` 行尾 `known=hevc-ref-slot-order`；次序相同的同一偏移两处 `addroff_unknown` |
| `cmp-h264-ref-slot-order` | H.264 参考槽只次序不同：`MR1_BT_A` 第 61 帧的真实读数（MPP `0x10C`～`0x140` 是 `0x2F,0x2F,0x37,0x37,0x39,0x39,0x3B,0x3B,0x3C,0x3C,0x28,0x28,0x32,0x32`，我方 `0x28,0x28,0x2F,0x2F,0x32,0x32,0x37,0x37,0x39,0x39,0x3B,0x3B,0x3C,0x3C`，两边 `0x18C` = `0x0E0E0E0E`、`0x190` = `0x000E0E0E`）时十四处 POC 记 `known=h264-ref-slot-order`，四处参考信息位 `equal`，没有 `unknown`，`-v` 写 `REFMAP … ours->mpp=0->5,1->0,2->6,3->1,4->2,5->3,6->4` |
| `cmp-h264-ref-set-differs` | 同一输入我方 `0x138` 改为 `0x3D`：POC 多重集不同，逐槽比较，十四处 `unknown`，没有 `REFMAP` |
| `cmp-h264-ref-same-order` | 我方照 MPP 的次序：十八处 `equal`，没有 `known` 与 `REFMAP` |
| `cmp-h264-ref-valid-absent` | 两边都没有参考信息位（只有两对 POC）：不配对，四处 `unknown` |
| `cmp-h264-rps-dpb-map` | `MR1_BT_A` 第 61 帧的 `rps` 表真实字节：两边三张初始参考表都是七项，DPB 下标 MPP 为 `4,3,2,1,0,6,5`、我方为 `6,5,4,3,1,2,0`，换算后整张表相同，记 `mem_known`，`-v` 写 `REFDPB … ours->mpp=0->5,1->0,2->6,3->1,4->2,5->3,6->4`，`MEMDIFF` 的 `first=0x0 bytes=25 known=h264-ref-slot-order` |
| `cmp-h264-rps-dpb-conflict` | 同一输入我方 P 表第 0 项的下标由 6 改为 5（设想值，与第 1 项的 5 冲突）：不换算，`mem_unknown`，没有 `REFDPB` |
| `cmp-h264-rps-frame-num` | 同一输入我方 DPB 下标 0 的 frame_num 折算值由 1 改为 2（设想值）：对上的两格不同，不换算，`mem_unknown` |
| `cmp-h264-spspps-lt-map` | `MR1_BT_A` 第 61 帧 `spspps` 表第 0 格的真实字节：第 43 字节的长期参考位图 MPP `0x60`、我方 `0x05`，按参考槽的映射换算后相同；第 40、42 字节由 `h264-spspps-scaling-addr` 放通，整格记 `mem_known`，`MEMDIFF` 行尾 `known=h264-spspps-scaling-addr+h264-ref-slot-order`，`-v` 写 `REFLT … table spspps ours->mpp=…` |
| `cmp-h264-spspps-lt-ident` | 同一输入不给参考槽映射：不换算，`mem_unknown`，没有 `REFLT` |
| `cmp-h264-ref-map-empty` | 空写表与空作业：不给映射（单元 1 的格式 0 与 1 各核一次） |
| `cmp-rpspred-same` | HEVC 片头帧间预测的参考集（`RAP_A_docomo_6` 第 88 幅的真实字节）：`DUMPRPS … ref_rps_idx=0 delta_rps=4 num_delta=4 used=11000 use_delta=11000 s0=-4:1,-6:1 s1=-`，MPP `st[0]` `04F8FFEDFFD3FF87FF0F0000`、我方 `22F8FFECFF050010`（其余字节两边为 0）时 `mem_known`，`RPSPRED … result=same mpp=-4:1,-6:1/- ours=-4:1,-6:1/- dump=-4:1,-6:1/-`，`MEMDIFF first=0x80 bytes=7 … known=hevc-rps-inter-pred-set` |
| `cmp-rpspred-negative` | 第 91 幅（`delta_rps` 为负）：`ref_rps_idx=3 delta_rps=-2 used=11100 use_delta=11100 s0=-1:1,-3:1 s1=1:1`，MPP `st[3]` `31FFFF03000E003C00080000`、我方 `31FFFF02000C0020` 时 `mem_known`，`result=same` |
| `cmp-rpspred-differ` | 第 88 幅我方改为 `22F8FFE8FF050010`（设想值：用到的槽 1 由 −10 改成 −12）：推出 S0 第二项 −8，`mem_unknown`，`result=differ` |
| `cmp-rpspred-count` | 第 88 幅我方改为 `12F8FFECFF050000`（设想值：2 负 1 正共 3 项，`num_delta` 为 4）：`mem_unknown`，`result=count`，`ours=?` |
| `cmp-rpspred-padding` | 第 88 幅我方 `st[0]` 第 11 字节写 `01`（设想值，位于第 4 组之后）：`mem_unknown`，`result=padding` |
| `cmp-rpspred-foll` | 第 90 幅（`ref_rps_idx=2 delta_rps=1 used=10101`，MPP `22FEFFF9FF0B003400080000`、我方 `31FEFF0200080018`），`use_delta` 取设想值 `11101`：MPP 推出 `-1:1,-3:0/1:1,3:1`、我方 `-1:1/1:1,2:0,3:1`，只差 Foll 项，`mem_unknown`，`result=differ` |
| `cmp-rpspred-dump` | 第 88 幅的 `DUMPRPS` 把 `s0` 改成 `-4:1,-8:1`（设想值）：`mem_unknown`，`result=dump` |
| `cmp-rpspred-absent` | 第 88 幅没有 `DUMPRPS`：规则不适用，`mem_unknown`，没有 `RPSPRED` 行 |
| `cmp-rpspred-outside` | 第 88 幅另在 `st[1]`（第 0xB0 字节）放一个我方 `12`、MPP `00` 的字节（设想值）：`st[0]` 照旧放通，`mem_unknown`，`MEMDIFF first=0xB0 bytes=1` |
| `dump-parse-rps-errors` | `DUMPRPS` 指向没有 `DUMP` 行的帧 5、`used` 串只有 4 位而 `num_delta` 为 4、同一帧两行：三种都是读入错误，原因分别写段名与帧号、两串标志的长度与应有长度、段名与帧号 |
| `cmp-rpsfoll-same` | HEVC 片头用 SPS 下标时的 Foll 项（`RPS_D_ericsson_6` 第 6 幅的真实字节，片头 `short_term_ref_pic_set_idx` 为 1，没有 `DUMPRPS`）：MPP `st[1]` `02F6FFC4FF03`、我方 `01E2FF01`（其后与其余字节两边为 0）时 `mem_known`，`RPSFOLL … st=1 result=same mpp=-10:0,-30:1/- ours=-30:1/-`，`MEMDIFF first=0xB0 bytes=5 … known=hevc-rps-sps-foll-omitted` |
| `cmp-rpsfoll-five` | 第 16 幅（`short_term_ref_pic_set_idx` 为 2）：MPP `st[2]` `05F6FFD9FF89FFD3FD67FA0F`、我方 `01F6FF01` 时 `mem_known`，`RPSFOLL … st=2 result=same mpp=-10:1,-20:0,-30:0,-70:0,-90:0/- ours=-10:1/-` |
| `cmp-rpsfoll-used` | 第 6 幅的 MPP 改为 `02F6FFC5FF03`（设想值：`-10:1,-30:1`，我方少了一项用于本帧的项）：`mem_unknown`，`result=used` |
| `cmp-rpsfoll-differ` | 第 6 幅的我方改为 `01E1FF01`（设想值：`-31:1`）：`mem_unknown`，`result=differ` |
| `cmp-rpsfoll-extra` | 第 6 幅的我方改为 `02E2FFB1FF01`（设想值：`-30:1,-40:0`，我方多出一项）：`mem_unknown`，`result=differ` |
| `cmp-rpsfoll-single` | 第 6 幅另在两边的 `st[0]` 写同一组 `01F6FF01`（设想值）：我方有两组非 0，`mem_unknown`，`RPSFOLL … st=0 result=single mpp=? ours=?`，`MEMDIFF first=0xB0 bytes=5` |
| `cmp-rpsfoll-dumprps` | 第 6 幅的帧带 `DUMPRPS`（`cmp-rpspred-same` 的行，`ref_rps_idx=0` 指向两边都为 0 的 `st[0]`）：本规则不适用，`mem_unknown`，没有 `RPSFOLL` 行，`MEMDIFF first=0xB0 bytes=5` |
| `cmp-rpsfoll-outside` | 第 6 幅另在第 0 个长期项（第 2 字节）放一个我方 `12`、MPP `00` 的字节（设想值）：`st[1]` 照旧放通（`result=same`），`mem_unknown`，`MEMDIFF first=0x2 bytes=1` |
| `cmp-rpsfoll-padding` | 第 6 幅我方 `st[1]` 第 33 字节写 `01`（设想值：第 264 位，在第 263 位之后）：`mem_unknown`，`result=padding`，`ours=?` |
| `known-mem-narrow-wellformed` | 内存已知项的收窄列：未定义的标志位、表内字节越出规格长度、条件偏移不可写、不带标志却写了条件列，表核对都不通过，原因写那一项 |
| `known-table-wellformed` | 编进程序的已知差异表与布局表：每项落在单元可写表里、地址类别与标志相符、掩码与取值自洽、出处与标识不空、同一寄存器上的掩码不重叠；码流窗口在每个单元格式里成对；内存已知项的收窄列自洽；地址落点表的每项落在地址寄存器上、写了落点与条件；不通过时原因写第一处问题 |
| `cmp-vp9-place-rotate` | 落点正例（`vp90-2-21-resize_inter_320x180_5_1-2` 第 1 帧的真实写表：reg075 `0x000E8000`、reg103 `0x4F100000`（容错帧一组成立）、`0x2A0` 在 `ctx` 偏移 `0xA000`、`0x2A8` 与 `0x20C` 同为 `surface[1]` 的 `0x36000`）：`0x2A0`、`0x2A8` 两处 `addroff_known`，行尾 `known=vp9-segmap-last-zero` 与 `known=vp9-prev-colmv-self`；`0x20C`、`0x2A4` 两处 `addroff_layout` |
| `cmp-vp9-place-no-rotate-zero` | 同一帧 reg075 改为 `0x000E0000`（设想值，bit15 为 0）：`0x2A0` 记 `addroff_unknown`，`ADDROFF … ours_off=0xA000 ours_block=ctx`；`0x2A8` 不记 `known`，按 colmv 落点记 `addroff_layout` |
| `cmp-vp9-place-refresh-not-er` | 段图更新的非容错帧（`vp90-2-09-aq2` 第 1 帧的真实写表：reg075 `0x000F8000`、reg103 `0x7F700000`，bit21、bit22 为 1）把 `0x2A0` 改指 `ctx` 偏移 `0xA000`、`0x2A8` 改与 `0x20C` 同址（设想值）：`0x2A0` 记 `addroff_unknown`，`0x2A8` 记 `addroff_layout`；容错帧的 reg103 只把 bit21 或只把 bit22 置 1（`0x4F300000`、`0x4F500000`，设想值）：`0x2A0` 同样记 `addroff_unknown` |
| `cmp-vp9-place-intra-only` | 帧内帧一组正例（`vp90-2-16-intra-only` 第 1 帧的真实写表：reg075 `0x000C8000`、reg103 `0x4EF00000`，不容错，容错帧一组不成立；`0x2A0` 在 `ctx` 偏移 `0xA000`、`0x2A8` 与 `0x20C` 同为 `surface[1]` 的 `0x5A000`）：两处 `addroff_known` |
| `cmp-vp9-place-intra-only-off` | 同一帧 reg103 改为 `0x4E700000`（设想值，bit23 为 0）：`0x2A0` 记 `addroff_unknown`，`0x2A8` 按 colmv 落点记 `addroff_layout` |
| `cmp-vp9-place-resized` | 宽高变化一组正例（`vp90-2-05-resize` 第 3 帧的真实写表：reg075 `0x00028000`，bit19 为 0；reg103 `0x2F700000`，不容错；`0x2A0` 在 `ctx` 偏移 `0xA000`、`0x2A8` 指 `surface[2]` 的 `0x5A000`）：`0x2A0` 记 `addroff_known`，`0x2A8` 记 `addroff_layout` |
| `cmp-vp9-place-resized-off` | 同一帧 reg075 改为 `0x000A8000`（设想值，bit19 为 1）：`0x2A0` 记 `addroff_unknown`；同一帧 `0x2A8` 改与 `0x20C` 同址（设想值）：宽高变化一组不用于 reg170，`0x2A8` 记 `addroff_layout` |
| `cmp-vp9-place-rotate-wrong` | 同一帧 `0x2A0` 改指 `ctx` 偏移 `0xB000`、`0x2A8` 改指 `surface[2]` 的 colmv（设想值）：`0x2A0` 记 `addroff_unknown`；`0x2A8` 与 `0x20C` 不同址，记 `addroff_layout` |
| `cmp-vp9-place-plain` | 不轮换帧（内置 `vp9-conf-lf-deltas` 第 1 帧的真实写表：reg075 `0x000E0000`、段图块内 `0x1000` 与 `0x0`、两块表面的 `0x48000`，MPP 偏移都为 0）：`0x2A4` 两边偏移都为 0、落点成立，记 `addroff_ok`；其余三处 `addroff_layout` |
| `cmp-vp9-place-segmap-shrunk` | 段图块 16384 字节（`vp90-2-21-resize_inter_1280x720_5_1-2` 按段首 1280×720 分配）、`0x2A4` 在块内 `0x1000`（第 10 帧起 640×360 的真实落点）：落点成立；块内 `0x3000`（设想值，超过一半）：`addroff_unknown` |
| `cmp-vp9-place-wrong-block` | 同一不轮换帧把 `0x2A8` 改指 `surface[0]` 的亮度起点、`0x2A4` 改指 `ctx` 起点、`0x2A0` 改指段图块内 `0x800`（设想值）：三处 `addroff_unknown`，前两处两边偏移都为 0，只比偏移时会记 `addroff_ok` |
| `cmp-colmv-h264-place` | H.264 落点正例（内置 `h264-main-b` 第 2 帧的真实写表：reg020 `0x12C0`、`0x208` 在 `surface[2]`、`0x20C` 在 `surface[2]` 的 `0x1C200`、`0x290`、`0x294` 在 `surface[0]`、`surface[1]`，`0x2D4`、`0x2D8` 在同两块的 `0x1C200`；MPP 偏移都为 0）：三处 colmv `addroff_layout`，`-v` 行尾 `layout=h264-colmv-place` 与 `layout=h264-ref-colmv-place`，三处亮度 `addroff_ok`；MPP 的 `0x20C` 偏移取 `0x1C200`（设想值，与我方相等）时这一处核落点后记 `addroff_ok` |
| `cmp-colmv-hevc-place` | HEVC 落点正例（内置 `hevc-main-1280x720` 第 2 帧与 10 位的 `hevc-main10-320x240` 第 2 帧的真实写表，colmv 起点 `0x168000` 与 `0x48000`）：三处 colmv `addroff_layout`，行尾 `layout=hevc-colmv-place` 与 `layout=hevc-ref-colmv-place` |
| `cmp-colmv-luma-start` | H.264 `0x20C` 改为 `surface[2]` 的基址（设想值，块内偏移 0 与 MPP 的 0 相等）：`addroff_unknown`，`ADDROFF … ours_off=0x0 ours_block=surface[2] pair=0x208 pair_block=surface[2]` |
| `cmp-colmv-other-surface` | HEVC `0x2D4` 改为 `surface[1]` 的 colmv 起点（设想值，块内偏移与正例相同），`0x290` 仍在 `surface[0]`：配对不成立，`addroff_unknown`，行尾 `pair=0x290 pair_block=surface[0]` |
| `cmp-colmv-off-by-align` | H.264 `0x2D8` 加 128（设想值）：`addroff_unknown`，`ours_off=0x1C280` |
| `cmp-colmv-pair-missing` | H.264 本帧我方不写 `0x208`（设想值）：`0x20C` 的配对不成立，`addroff_unknown`，行尾 `pair_block=-` |
| `layout-off-pair-wellformed` | 偏移布局表的三个坏项：`SURFACE_COLMV` 用于单元 2、`Pair` 是非地址寄存器 `0x050`、`Pair` 用在 `PLACE` 规则上，都被拒绝且原因写项的标识；H.264 `0x20C` 配 `0x208` 的项通过 |
| `known-place-wellformed-rejects` | 地址落点表的四个坏项：既不写块名也不写 `SameAs`、没有非空的条件组、条件组首条为空而次条不空、偏移是非地址寄存器 `0x12C`，表核对都不通过，原因写项的标识或偏移 |
| `dump-parse-stop` | 合成文本里一行 `DUMPSTOP t31-h264 at 2: parser frame 2: x`：读回截断点 2，原因 `parser frame 2: x` |
| `dump-parse-stop-twice` | 同一段两行 `DUMPSTOP`：读入错误，原因含段名 |
| `dump-parse-stop-beyond` | `at 4` 而这一段只有 3 帧写表：读入错误，原因含 4 与 3 |
| `cmp-trunc-ours` | 我方 2 帧加 `DUMPSTOP at 2: parser frame 2: x`、MPP 3 个作业：一行 `TRUNC t31-h264 at 2: parser frame 2: x`，`frames` 为 2，没有 `SEGERR` |
| `cmp-trunc-zero` | 我方 0 帧加 `DUMPSTOP at 0: unsupported …`、MPP 0 个作业：一行 `TRUNC t31-h264 at 0: unsupported …`，`SEG` 各计数为 0，退出码 0 |
| `cmp-trunc-mpp` | 我方 3 帧、MPP 截断点 1（原因 `decode of packet 0 returned -1`）：一行 `TRUNC t31-h264 at 1: mpp decode of packet 0 returned -1`，`frames` 为 1 |
| `cmp-trunc-both` | 我方 `at 2`、MPP 截断点 1：只有 MPP 那一行 `TRUNC … at 1: mpp …`，没有我方那一行 |
| `cmp-trunc-mpp-not-shorter` | 我方 3 帧、没有 `DUMPSTOP`，MPP 截断点 4、4 个作业：不写 `TRUNC`，按 3 帧配对，`frames` 为 3 |
| `cmp-trunc-short` | 我方 `at 3`、MPP 2 个作业而未截断：`SEGERR t31-h264: mpp jobs 2 are fewer than the cut point 3`，退出码 2 |
| `cmp-step-ok` | 三对作业的帧标识相同：没有 `SEGERR`，比较正常 |
| `cmp-step-off` | MPP 第 1 个作业的 `0x104` 与 `0x108` 都换成第 2 帧的值：`SEGERR t31-h264: job 1 is out of step: reg=0x104\|0x108 mpp=0x00000004 ours=0x00000002`，退出码 2 |
| `cmp-step-field` | 我方 `(0,0)`、`(1,1)`、`(2,2)`，MPP `(0,0)`、`(0,1)`、`(2,0)`（`CVFI1_Sony_D` 前三帧的真实读数）：或值逐对相等，没有 `SEGERR`、没有 `STEPNA` |
| `cmp-step-mbaff` | 我方 `(0x0,0x1)`、`(0x2,0x3)`，MPP `(0,0)`、`(2,0)`（`Sharp_MP_Field_1_B` 第 0、2 帧的真实读数）：一行 `STEPNA t31-h264: the POC registers differ within a picture (field pair); frame identity is not checked`，没有 `SEGERR`，比较仍进行（`frames` 为 2、`compared` 为 4） |
| `cmp-step-builtin` | 同一份数据按内置段 `h264-main` 比：不做帧标识核对，按寄存器差异计，没有 `SEGERR` |
| `cmp-many-jobs` | 我方与 MPP 各 300 帧（帧数与寄存器取值是设想值）：300 对都比，`frames` 为 300，没有上限错误 |
| `enc-seg-table` | 编码二十段里的前七段（H.264）名字与次序取编码探针的段表，逐帧的尺寸、行距、QP、level 与帧类型与 `seg_table.out.txt` 相同；`intra_352x288` 带不比的原因 |
| `enc-seg-table-hevc` | 编码二十段里的第八至十三段（HEVC）的名字与次序取编码探针的 HEVC 段表，单元 3、格式 `0x101`；逐帧的尺寸、行距（1,918×1,078 的一段是 1,920 × 1,088）、QP、level（60、93、120、120、180、60）与帧类型与 `base/vdump.txt` 的配置行相同；`hevc_intra_352x288` 带不比的原因，其余五段没有 |
| `enc-seg-table-jpeg` | 编码二十段里的第十四至十六段（JPEG）的段名、单元 6、格式 `0x402` 取自编码探针 `-jdump` 的三段；尺寸、行距（1,920 × 1,080 是 2,048 × 1,088）、每帧作业数（1、4、1）与质量 90 与段表相同；`jpege_single_1920x1080` 带不比的原因，另两段没有 |
| `enc-fill-pattern` | 按段写的 NV12 帧：`base_176x144` 帧 0（图样 A）的亮度 CRC32 `0x9B099015`、色度 `0xA459A474`，`main_352x288` 帧 1（图样 B）的 `0x74C79B6D`、`0x01D18974` |
| `enc-fill-pattern-1918` | `hevc_1918x1078` 帧 0（图样 A、行距 1,920、对齐高 1,088）的亮度 CRC32 `0xE9818405`、色度 `0x03661F54`；可见宽高不是 16 的倍数，行距多出的字节也进 CRC32 |
| `enc-cfg-flag-offsets` | 编码配置的更新位重算后：每个标量条目的位落在 flags 区内，四个组首条目（`rc:mode`、`prep:width`、`h264:stream_type`、`hw:qp_row`）的 32 位字两两不同 |
| `enc-cfg-roundtrip` | `rc:qp_init` 设 30、`h264:profile` 设 100，`kmpp_obj_update` 到另一份之后读回相同；`rc:qp_init` 的位落在 rc 组的字里且已置起 |
| `enc-cfg-hevc-roundtrip` | `h265:profile` 设 1、`h265:level` 设 60（`hevc_176x144` 的取值），`kmpp_obj_update` 到另一份之后读回相同，`h265` 组的 change 字非 0 |
| `enc-cfg-jpeg-roundtrip` | `jpeg:q_factor` 设 90（三段的质量），`kmpp_obj_update` 到另一份之后读回 90，`jpeg` 组的 change 字非 0 |
| `enc-seg-table-roi` | 编码二十段里的第十七至二十段（ROI）的段名、格式、模式、帧 QP、八个区的 QP 范围与两帧的矩形取自编码探针 `-rdump` 的八行 DUMP 行：`0x100`、`0x100`、`0x101`、`0x101`，相对、绝对、相对、绝对，两个上下限 10 与 51，帧 0 是矩形 128、64、256×128、帧 1 是矩形 80、96、112×48，相对段取值 −6、绝对段 22 |
| `enc-roi-regions` | 由段配置生成区域的函数：`roi_h264_rel_1920x1080` 帧 0 一个区域（128、64、256×128，`qp_mode` 0，取值 −6）；`roi_h264_abs_1920x1080` 帧 1 两个区域，先 0、0、1,920×1,080（`qp_mode` 1，取值 30 = 帧 QP），再 80、96、112×48（`qp_mode` 1，取值 22）；`force_intra` 都是 0 |
| `enc-roi-gen-h264` | 直接调用 MPP 的 `mpp_enc_roi_init`（1,920、1,080、H.264、2）、加绝对段帧 1 的两个区域、`mpp_enc_roi_setup_meta` 到一份帧元数据：取回的 `MppEncROICfg2` 里基础块缓冲不小于 65,280 字节、QP 块不小于 16,320 字节、`roi_qp_en` 置起；QP 块里块 (5, 6)（下标 725）的 `qp_adj` 是 22、块 (0, 0) 是 30，两个的 `qp_adj_mode` 都是 1（后加的区域盖住先加的） |
| `enc-jobs-per-frame` | 段表里 `jpege_parts4_1920x1080` 登记每帧 4 个作业、合成的作业计数只加 1（设想值）：核对函数报错，原因含实际与登记的两个数（`1 job` 与 `4 expected`）；加 4 时通过 |
| `dump-parse-enc` | `base_176x144` 第 0 帧的三行 `DUMP` 与 1,341 行 `entry`（条目取 `vencprobe_dump_data.h` 的 `k_venc_dump_table[0]`）：读出一段一帧、1,341 条、13 条地址，没有块图 |
| `dump-parse-enc-count` | 同上删去最后一行的 `entry`：整段记工具错误，原因写 `1340` 与 `1341`，一个寄存器都不比较 |
| `dump-parse-enc-addr-count` | 同上把第一条地址条目的 `flags=0x0001` 改成 `0x0000`：整段记工具错误，原因写 `12` 与 `13` |
| `dump-parse-enc-hevc` | `hevc_176x144` 第 0 帧的三行 `DUMP`（条数行尾带 `, 0x3B4 0x001C0001, 0x3B8 0x00222D40`）与 1,419 行 `entry`（条目取源码里的 `k_hevc_frame0`，即编码探针 `-dump -regs` 的这一帧）：读出一段一帧、1,419 条、15 条地址，段不写 `SKIP` |
| `dump-parse-enc-hevc-tail` | 同一段的条数行只留第一组读数（缺 `, 0x3B8 0x…`）：读入错误，原因含 `unexpected tail` 与那一行 |
| `dump-parse-enc-hevc-count` | 同上删去最后一行的 `entry`：整段记工具错误，原因写 `1418` 与 `1419`，一个寄存器都不比较 |
| `dump-parse-enc-jpeg` | `jpege_small_1280x720` 第 0 帧的条数行与 184 行 `entry`（条目取源码里的 `k_jpeg_frame0`，即编码探针 `-jdump -regs` 的这一帧），条数行之前是两行 `INFO`（计划一行、`img ok, emit ok` 读数一行）与一行 `TEST`，之后是一行 `TEST`：读出一段一帧、184 条、3 条地址，没有块图，这些前后的行不算解析错误 |
| `dump-parse-enc-jpeg-count` | 同上删去最后一行的 `entry`：整段记工具错误，原因写 `183` 与 `184`，一个寄存器都不比较 |
| `cmp-enc-equal` | MPP 一侧取我方同一份 `base_176x144` 第 0 帧的写表：`compared` 为 1,341，`unknown` 为 0，不写 `DIFF` |
| `cmp-enc-diff` | MPP 一侧 `0x300` 取 0x1F00（设想值）而写表是 0x1E14：一行 `DIFF base_176x144 frame 0 reg=0x300`，`unknown` 为 1，退出码 1 |
| `cmp-enc-hevc-equal` | MPP 一侧取我方同一份 `hevc_176x144` 第 0 帧的写表：`compared` 为 1,419（1,387 条相等、32 条地址记 `addr_ok`），`unknown` 为 0，不写 `DIFF` |
| `cmp-enc-hevc-diff` | MPP 一侧 `0x300` 取 0x00201B15（设想值：帧 QP 27）而写表是 0x00201A15：一行 `DIFF hevc_176x144 frame 0 reg=0x300`，`unknown` 为 1，退出码 1 |
| `cmp-enc-hevc-table` | 同一个偏移 `0x1B00` 按单元 3 的格式号查可写表：格式 `0x101` 可写、格式 `0x100` 不可写（`0x1B00`～`0x1B84` 是 HEVC 的帧内预分析分类表） |
| `cmp-enc-jpeg-equal` | MPP 一侧取我方同一份 `jpege_small_1280x720` 第 0 帧的写表（客户端号 19）：`compared` 为 184（174 条相等、10 条地址记 `addr_ok`，其中 3 条是本帧真的地址、7 条两边都写 0），`unknown` 为 0，不写 `DIFF` |
| `cmp-enc-jpeg-diff` | MPP 一侧 `0x19C` 取 0x02C05060（设想值：行数字段 bit28～20 为 44）而写表是 0x02D05060（45 行）：一行 `DIFF jpege_small_1280x720 frame 0 reg=0x19C`，`unknown` 为 1，退出码 1 |
| `cmp-enc-skip-intra` | 输入含 `intra_352x288` 一帧：一行 `SKIP intra_352x288: mpp makes every intra frame an IDR frame (mpp_enc_refs.c), so the two non-IDR I frames have no MPP counterpart`；同一调用对 `base_176x144` 不跳过 |
| `cmp-enc-skip-hevc-intra` | 输入含 `hevc_intra_352x288` 一帧：一行 `SKIP hevc_intra_352x288: mpp makes every intra frame an IDR frame (mpp_enc_refs.c), so the two CRA frames have no MPP counterpart` |
| `cmp-enc-skip-jpeg-single` | 输入含 `jpege_single_1920x1080` 一帧：一行 `SKIP jpege_single_1920x1080: mpp splits every picture larger than 1280x720 into four parts on rk3588 (hal_jpege_vepu2_get_task), so the undivided job has no MPP counterpart`；同一调用对 `jpege_parts4_1920x1080` 不跳过 |
| `cmp-enc-job-count` | 一帧写表、0 个 MPP 作业：`SEGERR`，原因写 `mpp jobs 0` 与 `dump frames 1` |

六项 `file-` 与四份真实码流读自 `ext-src\`（`regoracle_streams.c` 的 `k_ro_conf_root`，换机器时改这一处）；文件缺失时该项记失败并写出路径，不跳过。

失败桩、`/dev` 的打开失败、没有实测产品号的客户端各向标准错误写一行原因；这些行不属于标准输出，取日志时应分开重定向。MPP 的初始化在 `main` 之前运行，`/dev/kmpp_ioctl` 的打开失败因此也出现在 `-selftest` 的原因行里。

### `-mpp-info` 的输出

每种事实一行，末行是汇总：

```
soc: name="rockchip,rk3588" type=22 vcodec_type=0x000D321A
hwid: rkvdec=0x53813F05 av1dec=0x98180001
hal: avc -> h264d_vdpu34x client 9
hal: hevc -> h265d_vdpu34x client 9
hal: vp9 -> vp9d_vdpu34x client 9
hal: av1 -> av1d_vdpu client 4
hal: mpeg2 -> m2vd_vdpu2 client 1
hal: mpeg4 -> mpg4d_vdpu2 client 1
hal: vp8 -> vp8d_vdpu2 client 1
hal: jpeg -> jpegd_rkv client 13
hal: avc enc -> hal_h264e_vepu580 client 16
hal: hevc enc -> hal_h265e_v580 client 16
hal: jpeg enc -> hal_jpege_vepu2 client 18
support: avc=1 hevc=1 vp9=1 av1=1 mpeg2=1 mpeg4=1 vp8=1 jpeg=1 avc_enc=1 hevc_enc=1 jpeg_enc=1
RESULT mpp-info exit=0
```

- `soc` 行的姓名、类型与掩码取自 MPP 的芯片表：替身的 `open` 让 `read_soc_name` 读到 `rockchip,rk3588`，掩码是表中 RK3588 一行的能力位。
- `hwid` 行是假平台回答的产品号，两个都是开发板实测。其余客户端返回 0 并向标准错误写一行带客户端号的原因，同一客户端只写第一次。
- 八行解码 `hal` 的名字与客户端取自 `mpp_dec_hal_api_get` 返回的接口；没有登记时写 `none` 并向标准错误写一行原因。`jpeg` 一行是 MJPEG 的选取结果：`mpp_hal_init` 先试客户端 13，RK3588 的能力掩码含这一位，取到 `jpegd_rkv`（见 [platform.md](platform.md) 的"旧格式与 JPEG 的解析器与 HAL"一节）。
- `hal: avc enc` 一行按 `mpp_enc_hal_init` 试客户端的次序取 H.264 的编码 HAL：先试 `VPU_CLIENT_RKVENC`（16），掩码里有这一位，取到 `hal_h264e_vepu580`；查不到时写 `hal: avc enc -> none` 并向标准错误写一行原因（编码号与试过的客户端号）。试序与掩码的用法见 [platform.md](platform.md) 的"编码 HAL"一节。
- `hal: hevc enc` 一行同形，同样从 `VPU_CLIENT_RKVENC` 取到 `hal_h265e_v580`，查不到时写 `hal: hevc enc -> none` 并向标准错误写一行原因。这两行的 `<api->name>` 是 MPP 接口表里的 `.name`，与源文件名不同。
- `hal: jpeg enc` 一行取 JPEG 的编码 HAL。它的试序比前两行多一档：`mpp_enc_hal_init` 对 `MPP_VIDEO_CodingMJPEG` 在 `VPU_CLIENT_RKVENC` 之后试 `VPU_CLIENT_JPEG_ENC`（20），再试 `VPU_CLIENT_VEPU2`（18）。RK3588 的掩码的 bit 20 不置起，因此实际试的是 16（没有登记）与 18（登记了 `hal_jpege_vepu2`），写出的客户端 18 是接口表里的值，与 HAL 打开设备时用的 `VPU_CLIENT_VEPU2_JPEG`（19）不是同一个数。查不到时写 `hal: jpeg enc -> none` 并向标准错误写一行原因。
- `support` 行的 1 表示 `mpp_check_support_format(<上下文>, <编码>)` 返回 `MPP_OK`，0 表示 MPP 没有列出这种编码；前八项是 `MPP_CTX_DEC`，末三项 `avc_enc`、`hevc_enc` 与 `jpeg_enc` 是 `MPP_CTX_ENC` 的 H.264、HEVC 与 MJPEG。`mpeg2` 一项含 MPEG-1 与 MPEG-2：MPP 用一个编码表示两者。
- `RESULT` 行的 `exit` 与进程退出码相同：芯片类型是 `ROCKCHIP_SOC_RK3588`、八种解码编码的 HAL 都有、八种解码编码都支持、三种编码的 HAL 都有且 `avc_enc=1 hevc_enc=1 jpeg_enc=1` 时为 0，否则为 1。

### `-mpp-dump` 的输出

标准输出只有本程序的行；MPP 的日志去标准错误，取日志时两条流分开重定向。每个作业一个帧号，帧号从 0 起按作业的交出次序编号。

一次 `CMD_SEND` 可以带几份寄存器（MPP 在 `MPP_DEV_DELIMIT` 处切分，见 [design.md](design.md) 的"设备替身与捕获"一节），每一份各算一个作业，帧号接着编：JPEG 的四段分核里一帧四个作业，`jpege_parts4_1920x1080` 的帧号是 0～3；不分段的一帧一个作业。`jobs=` 是作业数合计，不是帧数。

```
MPP <段> frame <k>: reg=0x<偏移> value=0x<值>
MPP <段> frame <k>: rcb reg=<寄存器号> size=<字节>
MPPMEM <段> frame <k>: table <名> reg=0x<偏移> fd=<文件号> off=0x<偏移> bytes=<n> crc=0x<CRC32>
MPPMEM <段> frame <k>: table <名> +0x<起点> <十六进制>
MPPMEM <段> frame <k>: table <名> missing: <原因>
MPP <段>: jobs=<作业数> client=<客户端号>
MPPSTOP <段> at <j>: <原因>
SKIP <段>: <原因>
SEGERR <段>: <原因>
SEGERR <段>: mpp jobs <实际作业数>, declared <声明作业数>
SEGERR <段>: job <k>: sw51 stream length 0x<值>, declared 0x<值>
SEGERR <段>: job <k>: no sw51 (0x0CC) in the write table
SEGERR <段>: job <k> table <名>: <原因>
RESULT segments=<段数> jobs=<作业数合计> segerr=<工具错误数> exit=<0|2>
```

- `reg` 行按偏移升序写本作业写过的每个字：偏移三位以上十六进制、值八位；写 0 的字也写。偏移是字节偏移。
- `rcb` 行只在 `-v` 时写，每个行缓冲条目一行。
- 地址寄存器的行尾在 `-v` 时再加三项：`fd=<文件号> size=<字节>` 与 `off=0x<偏移>`；这个寄存器没有记下缓冲内偏移时写 `off=none`。`size` 是作业送出时按假分配器的文件号表查到的大小。
- 读回区间不打印：`MPP_DEV_REG_RD` 登记的区间（解码的状态段、编码的 `0x02C` 与状态段）由设备替身在 `CMD_POLL` 时回填，`-v` 与 `-mem` 都不写这些读数。编码作业的回填值只影响 MPP 自己的码率控制与调优，进写表的结果体现在后面的作业里。
- 编码一路（`-enc`）的行形与解码相同：H.264 与 HEVC 的段 `client` 是 16（`VPU_CLIENT_RKVENC`），JPEG 的段是 19（`VPU_CLIENT_VEPU2_JPEG`）；帧号是段内帧号，H.264 与 HEVC 一帧一个作业，JPEG 在 RK3588 上按尺寸一帧一个或四个作业（`jpege_parts4_1920x1080` 的帧号是 0～3）。
- `MPPMEM` 行只在 `-mem` 时写，写在该作业的 `reg` 行之后、下一作业之前。一张表先写一行表头，再按每行 64 字节写十六进制（128 个大写字符，最后一行可短），起点从 `+0x0` 起连续。表头的 `reg` 是指向这张表的地址寄存器的字节偏移，`fd` 与 `off` 与同一作业该寄存器的 `-v` 项相同，`bytes` 是规格长度，`crc` 是这 `bytes` 个字节的 CRC32（多项式 0xEDB88320，与解码探针的摘要行同一条）。编码一路的 `-enc` 只有 ROI 四段的八个作业有表：每个作业两张（`0x2C8` 的 `roi_base` 与 `0x2CC` 的 `roi_qp`，长度见"表规格"一节的单元 3 四项），共十六张；不开 ROI 的编码段把这两个寄存器写成 0，因此既不写表也不写 `missing`。
- 缺表的表写一行 `MPPMEM … missing: <原因>`，另写一行 `SEGERR <段>: job <k> table <名>: <原因>`，该段记工具错误、`segerr` 加一。原因写文件号、偏移、长度与缓冲大小。
- `jobs` 行的 `client` 是设备替身记下的客户端号。
- `SKIP` 行只出现在 `-enc` 的三段：`intra_352x288`、`hevc_intra_352x288` 与 `jpege_single_1920x1080`。MPP 把帧内帧恒定为 IDR，探针前两段的两帧非 IDR 帧内帧（H.264 的 I 帧与 HEVC 的 CRA）没有对应的作业；`jpege_single_1920x1080` 是 1,920 × 1,080 的整图不分段，而 MPP 在 RK3588 上把大于 1,280 × 720 的图一律分四段，没有对应的作业（原因句见 [design.md](design.md) 的"MPI 编码驱动"与"编码段的表"）。这三段不计入 `segments=` 与 `jobs=`，不是工具错误。
- `MPPSTOP` 行只出现在 `-file` 的动态段：MPP 的 `mpi->decode` 返回非 0 时，该段不再送
  剩余的包，`j` 是截断之前已经捕获的作业数，原因写调用与返回值（例如
  `decode of packet 3 returned -1`）。截断不是工具错误：`segerr` 不加一，之前捕获的
  作业仍然打印。
- 第一种 `SEGERR` 行写该段的工具错误：哪一步失败以及调用与返回值。该段记工具错误，`segerr` 加一；失败前已经捕获的作业仍计入 `jobs`。动态段的码流读不进（原因写文件与 `errno` 的文字）、容器与格式不符（原因写文件、容器、fourcc 或编码）也写这一行。编码一路的失败同样写这一行：配置项与取值、`mpp_init` 与 `encode_put_frame` 的返回值、某帧起了几个作业、MPP 编出的帧类型与探针的段落不符、开了 ROI 的帧 `0x0300` 的 `roi_en`（bit1）未置起或 `0x02C8` 为 0（原因行写段名、帧号与这两个寄存器的取值，见 [design.md](design.md) 的"每帧的 QP 图（ROI）"）。
- 后四种 `SEGERR` 行只出现在按段声明了期望作业数的段（见"段表"一节），写在 `jobs` 行之后：作业数不等于声明值、声明了流长的段里某个作业的 sw51（`0x0CC`）低 24 位不等于声明值、或该作业没有写 `0x0CC`。三种都记工具错误，`segerr` 加一。作业数不符时不再核对流长。
- 不带 `-seg` 时依次运行段表里的全部 58 段；带 `-enc` 时依次运行编码的二十段（`intra_352x288`、`hevc_intra_352x288` 与 `jpege_single_1920x1080` 写 `SKIP`，末行的 `segments=` 是 17、`jobs=` 是 125）。`exit` 在有工具错误时为 2，否则为 0。


### 表规格

`regoracle_tables.h` 里的表登记每帧由 CPU 写、硬件按地址寄存器读的私有表。设备替身在作业送出时按它取表，比较器按它逐字节比。每项八列：

| 列 | 内容 |
|---|---|
| `Unit` | 单元号：1 = VDPU381，2 = VDPU981，3 = VEPU580（编码），4 = VDPU121，5 = rkjpegd |
| `Format` | 格式号。解码：HEVC = 0、H.264 = 1、VP9 = 2、AV1 = 17、MPEG-4 = `0x201`、MPEG-2 = `0x205`、MPEG-1 = `0x206`、VP8 = `0x20A`、JPEG = `0x300`；编码：H.264 = `0x100`、HEVC = `0x101`（单元 3）、JPEG = `0x402`（单元 6，没有表规格项） |
| `RegOffset` | 指向这张表的地址寄存器的字节偏移（寄存器号 × 4），必须落在该单元该格式的地址表里 |
| `Name` | 表名，与解码探针 `-dump -mem` 的 `DUMPMEM` 表名逐字相同 |
| `Length` | 规格长度：两边长度的较小者 |
| `Source` | 两处出处：我方常量与 MPP 的源码位置 |
| `OurLength` | 我方一侧的长度（我方常量） |
| `MppLength` | MPP 一侧的长度（MPP 的常量或写法） |

填写规则：

- 只收每帧由 CPU 写、硬件按寄存器读的表。解码之后由硬件写回的内容、两边都只在初始化时写一次的静态表、只有一边写了地址的表不收。
- 每一项都要有两处出处：`Source` 写我方常量与 MPP 的源码位置，两处都能查到那个长度。
- 长度取两边的较小者；两边不同时，`OurLength` 与 `MppLength` 分别记两边的长度，便于判读差异。
- 规格按单元与格式取，不按客户端取：同一个客户端承载多种格式，同一个寄存器在不同格式里指向长度不同的表。MPEG-2 与 MPEG-1 是两个格式号，各占一项。
- 同一单元同一格式里表名唯一；寄存器必须落在该单元该格式的地址表里。
- 表名与解码探针的 `DUMPMEM` 表名逐字相同，两边的比较器按表名配对。
- 段表里的每个单元格式至少要有一项：没有项的段没有表可比。规格本身由 `-selftest` 的 `tables-spec-wellformed` 核对（寄存器是该单元该格式的地址寄存器、表名在同一单元格式内唯一、长度大于 0、段表里每个格式至少一项）。

各项的取值与两边长度不同的两项见 [design.md](design.md) 的"表规格"一节。

### `-ours` 的输出

标准输出只有本程序的行；MPP 的日志去标准错误。读入解码探针的文本时只认三种 `DUMP` 行：写表条目、`entries= … addresses= …`、`not submitted`；其余 `DUMP` 行（DXVA 字段、量化表、片表）与 `TEST`、`INFO`、`RESULT` 行跳过。编码探针的文本另认一种条数行 `entries <n> addresses <m>`（没有等号）：编码段的每帧由这一行给条数（JPEG 的 `-jdump -regs` 同一行形，一段一帧、条数行之后 184 行 `entry`），同帧的另外两行 `DUMP`（段的配置与参数集）照旧跳过；这一行的 `entries` 与逐条行数、`addresses` 与 `flags` bit0 置起的条数都要相等，任一不等时该段记工具错误。条数行尾带 `, 0x3B4 …` 与 `, 0x3B8 …` 两组读数的段是 HEVC 编码段：行形按原样核对后略过，两个读数不参与比较（这两个寄存器本身按写表里的条目比），尾不对时按读入错误处理（原因 `dump entries line with an unexpected tail` 写那一行）。另认两种内存表的行：`DUMPMAP <段>: block <名> gpu=0x<基址> size=<字节>` 与 `DUMPMEM <段> frame <k>: table <名> …`（表头一行与十六进制行）。带 `-file` 时另认一行 `DUMPSTOP <段> at <r>: <原因>`：`r` 是我方已经写表的帧数（`entries=` 行的条数），原因取自 `-scan` 的 `CONF-SCAN` 一行。同一段两行 `DUMPSTOP`、`r` 不是十进制、或 `r` 大于这一段的写表帧数时按读入错误处理（原因写段名与两个数）。另认一行 `DUMPRPS <段> frame <k>: st_rps_idx=… ref_rps_idx=… delta_rps=… num_delta=… used=… use_delta=… s0=… s1=…`（解码探针 `-scan -regs -mem` 对 HEVC 片头帧间预测的帧写，行形与取值见[解码探针的参考](../vdecprobe/reference.md)的"HEVC 片头帧间预测的参考集行 `DUMPRPS`"一节），补进同一段、同一帧号的帧，供 design.md 的"HEVC 片头帧间预测的参考集"一节的规则使用。这一帧没有 `DUMP` 行、行形不符、字段越界（`ref_rps_idx` 不小于 64 或不小于 `st_rps_idx`、`num_delta` 大于 15、两串标志的长度不等于 `num_delta + 1`、两组集合合计多于 16 项、`delta_rps` 为 0 或绝对值大于 32,768）、行长超过 511 个字符或同一帧两行时按读入错误处理，原因写那一行（`dump rps line … : <行>`），或写段名与帧号（`dump rps line for <段> frame <k>, which has no DUMP lines before it`、`dump rps line twice for <段> frame <k>`）。

```
DIFF <段> frame <k> reg=0x<偏移> class=<value|addr|addrflag> mpp=<0x值|absent> ours=<0x值|absent> xor=0x<值>
DIFF <段> frame <k> reg=0x<偏移> class=<value|addr|addrflag> mpp=<0x值|absent> ours=<0x值|absent> xor=0x<值> known=<标识>[ layout=<标识>]
DIFF <段> frame <k> reg=0x<偏移> class=value mpp=<0x值|absent> ours=<0x值|absent> xor=0x<值> layout=<标识>
MEMDIFF <段> frame <k> table <名> first=0x<偏移> bytes=<n> mpp=<十六进制> ours=<十六进制>
MEMDIFF <段> frame <k> table <名> first=0x<偏移> bytes=<n> mpp=<十六进制> ours=<十六进制> known=<标识>
MEMRANGE <段> frame <k> table <名> +0x<起点> len=<n>
MEMSKIP <段> frame <k> table <名>: <mpp|ours> only
ADDROFF <段> frame <k> reg=0x<偏移> mpp_off=0x<值> ours_off=0x<值> ours_block=<块名>
ADDROFF <段> frame <k> reg=0x<偏移> mpp_off=0x<值> ours_off=0x<值> ours_block=<块名> pair=0x<偏移> pair_block=<块名|->
ADDROFF <段> frame <k> reg=0x<偏移> mpp_off=0x<值> ours_off=0x<值> ours_block=<块名> known=<标识>
ADDROFF <段> frame <k> reg=0x<偏移> mpp_off=0x<值> ours_off=0x<值> ours_block=<块名> layout=<标识>
MPPONLY <段> picture <k>: no write table in the dump
TRUNC <段> at <L>: <原因>
TRUNC <段> at <L>: mpp <原因>
STEPNA <段>: the POC registers differ within a picture (field pair); frame identity is not checked
REFMAP <段> frame <k> ours->mpp=<我方槽>-><MPP 槽>[,<我方槽>-><MPP 槽>…]
REFDPB <段> frame <k> ours->mpp=<我方 DPB 下标>-><MPP DPB 下标>[,…]
REFLT <段> frame <k> table <名> ours->mpp=<我方槽>-><MPP 槽>[,…]
RPSPRED <段> frame <k>: ref_rps_idx=<R> result=<same|count|padding|differ|dump> mpp=<集合> ours=<集合> dump=<集合>
RPSFOLL <段> frame <k>: st=<k> result=<same|single|padding|differ|used> mpp=<集合> ours=<集合>
NOMEM: the dump has no DUMPMAP/DUMPMEM lines; tables and offsets are not compared
SEG <段> frames=<n> compared=<m> equal=<a> absent_zero=<e> addr_ok=<d> known=<b> layout=<l> unknown=<c> mpp_only=<p> mem_tables=<t> mem_equal=<q> mem_known=<k> mem_unknown=<u> addroff_ok=<r> addroff_known=<s> addroff_layout=<v> addroff_unknown=<w>
SEGERR <段>: <原因>
SEGERR <段>: mpp jobs <J>, dump frames <F>, dump pictures <P>
SEGERR <段>: mpp jobs <J>, declared <D>
SEGERR <段>: mpp jobs <J> are fewer than the cut point <L>
SEGERR <段>: job <k> is out of step: reg=0x104|0x108 mpp=0x<值> ours=0x<值>
SEGERR <段>: the input has no DUMP lines for this segment
SEGERR <段>: frame <k> table <名>: crc 0x<表头> in the header, 0x<计算> over the hex lines
SEGERR <段>: frame <k> table <名>: <m> bytes in the hex lines, header says <n>
SEGERR <段>: frame <k> table <名>: dump has <n> bytes, spec needs <m>
SEGERR <段>: frame <k> table <名>: the MPP side has <n> bytes, spec needs <m>
SEGERR <段>: frame <k> table <名>: the table is not in the table specification
SEGERR <段>: frame <k> table <名>: the MPP side is missing: <原因>
SEGERR <段>: the block map comes after the first table of the segment
SEGERR <段>: blocks <名> and <名> overlap
SEGERR <段>: frame <k> reg=0x<偏移>: address 0x<值> is outside every DUMPMAP block
SKIP <段>: not in the oracle segment table
SKIP <段>: mpp jobs 0 (declared 0)
SKIP <段>: <编码段登记的不比理由>
RESULT segments=<s> frames=<f> compared=<m> equal=<a> absent_zero=<e> addr_ok=<d> known=<b> layout=<l> unknown=<c> mpp_only=<p> mem_tables=<t> mem_equal=<q> mem_known=<k> mem_unknown=<u> addroff_ok=<r> addroff_known=<s> addroff_layout=<v> addroff_unknown=<w> segerr=<n> exit=<码>
```

- 帧号按提交帧重排：输入里有写表条目的帧依次编号 0、1、2……，`not submitted` 的项不占号；MPP 一侧的作业按 `CMD_SEND` 的次序编号，两者一一对上。对齐的三种计数、`MPPONLY`、声明 0 的段、截断与帧标识见 design.md 的"比较口径"一节。
- `TRUNC` 只出现在带 `-file` 的段：两边各自可能停下（我方写 `DUMPSTOP`，MPP 的 `decode` 报错时在 `-mpp-dump` 的 `MPPSTOP` 里），配对只到较小的那一处，`<L>` 是截断点（已配对的帧数）。我方先停时原因取 `DUMPSTOP` 的原因原文；MPP 先停时行尾是 `mpp <原因>`，取自 `MPPSTOP`。两边都停时只写较小者那一行，相等时写我方那一行。`TRUNC` 写在该段的 `SEG` 之前，不改变退出码。
- `DIFF` 行的 `class=value` 是其余寄存器、`class=addr` 是地址寄存器、`class=addrflag` 是地址字内的标志位；`mpp=` 与 `ours=` 在一边缺项时写 `absent`；`xor` 是两边取值（缺的一边按 0）的异或，不先去掉掩码。`class=addrflag` 的行里的两个取值是标志位的取值（与掩码相与之后）。`DIFF` 行只写未解释的差异；已知差异表与布局表解释掉的差异只在 `-v` 时写，行尾加 `known=<标识>`、`layout=<标识>`，或两者依次都写（同一寄存器里既有已知差异的位、又有布局字段时）。同一寄存器有几项放通时，标识以 `+` 连接。
- `MPPONLY` 写 MPP 对我方没有写表的图像起的作业：`k` 是 `-dump` 里的帧号。这些作业不比较、不计 `compared`，只计入 `mpp_only`。
- `MEMDIFF` 写私有表的一处差异，每张表至多一行。`first` 是首个没有被已知区间盖住的不同字节（表内偏移），`bytes` 是这样的字节数；`mpp=` 与 `ours=` 是两边从 `first` 起的 16 个字节（到表尾为止，不足 16 个就写到底），大写十六进制、每字节两位。不同的字节全在已知区间里时记 `mem_known`，这行只在 `-v` 写，`first` 是首个不同的字节、`bytes` 是全部不同的字节数，行尾加 `known=<标识>`；有字节不在已知区间里时记 `mem_unknown`，这行总是写，只报区间外的字节。
- `MEMRANGE` 写一段连续不同的字节（全部不同的字节，含已知区间盖住的），只在 `-v` 写，用于按段判读。`+0x` 是起点，`len` 是这段的字节数。
- `MEMSKIP` 写只有一边有的表：`ours only` 是我方有、MPP 一侧没有，`mpp only` 反过来。这些表不比、不计数，只在 `-v` 写。
- `ADDROFF` 写一个地址寄存器在两边缓冲里的偏移：`reg=` 是字节偏移，`mpp_off=` 是 MPP 记下的缓冲内偏移，`ours_off=` 是我方地址减去所在块的基址，`ours_block=` 是我方地址所在的块（块名取 `DUMPMAP` 行里的名字）。未解释的偏移差异这行总是写；已知差异表里的地址偏移项与偏移布局表解释掉的偏移差异只在 `-v` 写，行尾加 `known=<标识>` 或 `layout=<标识>`（同一寄存器有几项放通时标识以 `+` 连接）。帧号与 `DIFF` 行相同（按提交帧重排的序号）。未解释的一行里，这个寄存器登记了带 `Pair` 的落点规则时，行尾另写 `pair=` 配对寄存器的偏移与 `pair_block=` 它的我方地址所在的块（本帧没写、为 0 或不在块图里时写 `-`），用于判读"指到另一个表面"一类的落点。
- `REFMAP` 只出现在单元 1 的 HEVC（格式 0）与 H.264（格式 1）段、只在 `-v` 写：这一帧两边有效参考的 POC 多重集相同而槽的次序不同，参考槽寄存器按 POC 配对后的槽比较（design.md 的"HEVC 参考槽的配对"与"H.264 参考槽的配对"两节）。行里按我方槽号升序列出每个有效槽对到的 MPP 槽，写在这一帧的 `DIFF` 行之前。按配对后的槽相同、逐槽不同的寄存器记 `known`，`-v` 的 `DIFF` 行尾写 `known=hevc-ref-slot-order` 或 `known=h264-ref-slot-order`，`mpp=` 仍是 MPP 这一偏移的原值；地址偏移按配对后的槽相等、逐槽不等的记 `addroff_known`，`-v` 的 `ADDROFF` 行尾写同一标识，`mpp_off=` 是 MPP 这一偏移的原值。HEVC 的槽是十五个有效位加一个始终对自己的格子；H.264 是十六个槽，有效位由 reg099～102 的每槽 8 位给出。
- `REFDPB` 只出现在单元 1、格式 1 的 `rps` 表、只在 `-v` 写，并且只在这张表里换算了 DPB 下标的字节有差异时写，写在 `MEMDIFF` 之前（design.md 的"H.264 参考槽的配对"一节）。行里按我方 DPB 下标升序列出对上的 MPP 下标；换算后相同、原字节不同的记 `mem_known`，`MEMDIFF` 行尾加 `known=h264-ref-slot-order`，`mpp=` 与 `ours=` 仍是两边的原字节。
- `REFLT` 只出现在单元 1、格式 1 的 `spspps` 表、只在 `-v` 写，并且只在这张表里换算了长期参考位图的字节有差异时写，写在 `MEMDIFF` 之前。行里按我方槽号升序列出对到的 MPP 槽，与同一帧的 `REFMAP` 行相同；换算后相同、原字节不同的记 `mem_known`，`MEMDIFF` 行尾的标识含 `h264-ref-slot-order`（同一格还写了缩放表地址时与该标识以 `+` 连接）。
- `RPSPRED` 只出现在 HEVC（单元 1、格式 0）的 `rps` 表、带 `DUMPRPS` 的帧，只在 `-v` 写，并且只在被引用集合 `st[R]`（第 128 + 48 × R 字节起的 48 字节）里有内存已知表盖不住的不同字节时写，写在这张表的 `MEMDIFF` 之前（design.md 的"HEVC 片头帧间预测的参考集"一节）。`result=same` 时四个条件都成立，这 48 字节里的不同记被盖住，`MEMDIFF` 行尾的 `known=` 含 `hevc-rps-inter-pred-set`；否则写第一个不成立的条件：`count`（一边的负数项数加正数项数不等于 `num_delta`）、`padding`（一边第 `num_delta` 组之后的位不全为 0）、`differ`（两边推出的集合不同）、`dump`（推出的集合与 `DUMPRPS` 的 `s0`、`s1` 不同），这些字节照旧记未解释。`mpp=`、`ours=` 是两边各自按 7.4.8 推出的本帧候选集合，`dump=` 是 `DUMPRPS` 的集合；集合写成 `<s0>/<s1>`，每半与 `DUMPRPS` 的 `s0=`、`s1=` 同形（`<DeltaPoc>:<UsedByCurrPic>`，逗号分隔，空集写 `-`），一边的表解不开时写 `?`。例：`RPSPRED RAP_A_docomo_6 frame 81: ref_rps_idx=0 result=same mpp=-4:1,-6:1/- ours=-4:1,-6:1/- dump=-4:1,-6:1/-`。
- `RPSFOLL` 只出现在 HEVC（单元 1、格式 0）的 `rps` 表、没有 `DUMPRPS` 的帧，只在 `-v` 写，并且只在我方非 0 的短期集合 `st[k]` 里有内存已知表盖不住的不同字节时写，写在这张表的 `MEMDIFF` 之前（design.md 的"HEVC 片头用 SPS 下标时的 Foll 项"一节）。`st=` 是我方第一组非 0 的短期集合的下标。`result=same` 时四个条件都成立，这 48 字节里的不同记被盖住，`MEMDIFF` 行尾的 `known=` 含 `hevc-rps-sps-foll-omitted`；否则写第一个不成立的条件：`single`（我方 `st[0..63]` 不是恰有一组非 0）、`padding`（一边的项数之和大于 15，或项之后的位不全为 0）、`differ`（我方的 S0、S1 不是 MPP 的保序子序列）、`used`（MPP 没有配上的项里有用于本帧的项），这些字节照旧记未解释。`mpp=`、`ours=` 是两边按第 7.1 节解开的这一组，写法与 `RPSPRED` 的集合相同；一边解不开或 `result=single` 时写 `?`。例：`RPSFOLL RPS_D_ericsson_6 frame 6: st=1 result=same mpp=-10:0,-30:1/- ours=-30:1/-`。
- `NOMEM` 写输入里没有任何 `DUMPMAP` 行这件事，一行，在末行 `RESULT` 之前。没有表可比，四项内存计数与四项偏移计数都是 0。
- 编码段的输入带 `DUMPMAP`（`vencprobe -rdump` 的四段）时内存表与地址偏移仍然比：两块配置块的块名与表名相同（`roi_base`、`roi_qp`），地址寄存器落在块里时比缓冲内的偏移。落在任何一块之外的地址寄存器（输入、码流、重建帧的固定假地址）只比两边是否都写非 0，计入 `addr_ok`，不写 `ADDROFF`、不记工具错误；解码段的同一情形仍记 `SEGERR`（design.md 的"地址偏移"一节）。
- `SEG` 每段一行，在该段比较完成后写。`frames` 是本段输入里有写表的帧数（声明了期望作业数的段也记这个数，不等于作业数）；带 `-file` 的段有截断时是截断点（配对的帧数）。`compared` 是参与比较的寄存器次数，等于 `equal`、`absent_zero`、`addr_ok`、`known`、`layout`、`unknown` 六项之和；六类的口径见 design.md 的"比较口径"一节。`mpp_only` 是本段 `MPPONLY` 的行数，不在 `compared` 里。`mem_tables` 是两边都有表、因而被逐字节比过的张数，等于 `mem_equal`、`mem_known` 与 `mem_unknown` 三项之和；`mem_equal` 是逐字节相同的张数，`mem_known` 是不同的字节全在已知区间里的张数，`mem_unknown` 是有字节不在已知区间里的张数。`addroff_ok`、`addroff_known`、`addroff_layout` 与 `addroff_unknown` 是地址偏移的四类，等于本段两边都写了非 0 地址的地址寄存器次数。
- `SEGERR` 写该段的工具错误：MPP 的某一步失败、某帧的条目数与条数行不符、编码段的地址条数与 `flags` bit0 置起的条数不符、作业数与 `-dump` 的三种计数都对不上（原因写三个数）、或作业数与段表声明的值不符（原因写两个数）、或内存表的输入不对（原因见下）、或我方的一个地址不落在本段的任何一块里（原因写地址与寄存器）、或按实际帧数分配配对表失败（原因写帧数与字节数）。带 `-file` 的段另有三种：MPP 没有报错而作业数少于我方截断点（`mpp jobs <J> are fewer than the cut point <L>`，原因写两个数）、两边配对的作业帧标识不等（`job <k> is out of step: reg=0x104|0x108 mpp=0x<值> ours=0x<值>`，两个值都是 `0x104` 与 `0x108` 的或值）、输入里没有这一段的 `DUMP` 行（`the input has no DUMP lines for this segment`）。都不比，不进 `RESULT` 的 `segments` 与计数的和。
- `STEPNA` 只出现在带 `-file` 的段：这一段的每一对我方都有两个不同的场 POC（场对），两个 POC 寄存器不能当帧标识，整段跳过帧标识核对。`STEPNA` 写在该段的 `SEG` 之前，不改变退出码，也不改变 `frames` 与 `compared`。
- 内存表的 `SEGERR` 有六种原因：表头的 `crc=` 与十六进制行的 CRC32 不符（原因写两个 CRC）、十六进制行的字节数与表头的 `bytes=` 不符（原因写两个数）、我方的字节数小于表规格的长度（原因写两个数）、MPP 一侧的字节数小于表规格的长度（原因写两个数）、表名不在表规格里、MPP 一侧记"缺"（原因写 MPP 侧的原因）。另两种与表无关：块图写在这一段的第一张表之后、两块重叠（原因写两块的名字）。这六种里的 `frame <k>` 是 `-dump` 里的帧号（标签），便于在输入文件里定位；地址偏移那条的 `frame <k>` 是按提交帧重排的序号（与 `DIFF` 行相同）；`MEMDIFF`、`MEMRANGE` 与 `MEMSKIP` 里的帧号是按提交帧重排的序号，与 `DIFF` 行相同。
- `SKIP` 写四种不进比较的段：文件里有、段表里没有的段名（不计错误、不进计数）；按段声明 0 个作业的段（整段不进比较，`compared` 为 0，其帧数仍计入 `RESULT` 的 `frames`，该段在 `RESULT` 的 `segments` 里）；带 `-file` 时输入里与这份码流不同名的段（`not the -file segment`，不计错误、不进计数）；编码表登记了不比理由的编码段（`intra_352x288`、`hevc_intra_352x288` 与 `jpege_single_1920x1080`，原因取编码表的那一句）。最后一种不进比较、不计错误，也不写该段的 `SEG` 行；HEVC 的其余五段与 JPEG 的其余两段照 H.264 的口径比较，不写 `SKIP`。
- 编码段（单元 3、格式 `0x100` 与 `0x101`；JPEG 是单元 6、格式 `0x402`）的帧号与解码段相同：输入里有写表条目的帧依次编号 0、1、2……，MPP 一侧的作业按 `CMD_SEND` 的次序编号。编码段一个作业一帧（JPEG 的 `jpege_parts4_1920x1080` 是四段分核：探针为每一段写一帧写表、MPP 一张图起四个作业，作业数仍等于写表帧数），对齐只有 J = F 一种（作业数不等于写表帧数时写 `mpp jobs <J>, dump frames <F>, dump pictures <P>`），不套用图像号对齐；运行走 `-mpp-dump -enc` 的同一个驱动（固定 QP）。可写表按段的格式号取：H.264 1,341 个偏移、HEVC 1,419 个、JPEG 184 个（`0x000`～`0x2DC` 全部可写）；地址表 H.264 与 HEVC 共用 32 个偏移，JPEG 是 10 个。编码探针的 `-dump -regs` 与 JPEG 的 `-jdump -regs` 都没有 `DUMPMAP` 与 `DUMPMEM`，因此总是写一行 `NOMEM`，四项内存计数与四项偏移计数都是 0；地址寄存器照解码的口径只比两边是否都写非 0，不比缓冲内的偏移。
- 文件的内容解析不出来（行形认得而内容不对、`not submitted` 的帧带写表条目、没有任何 `DUMP` 段）时：写一行 `regoracle: <原因>`，随后写计数全为 0、`segerr=1`、`exit=2` 的 `RESULT` 行，退出码 2。
- `RESULT` 的 `frames` 与六个计数是各段之和，`mpp_only` 是各段之和；四个 `mem_` 项与四个 `addroff_` 项是各段之和；`segerr` 是有工具错误的段数；`segments` 是处理完成的段数（含声明 0 的段）。`exit` 与进程退出码相同：有工具错误 2，没有工具错误而有未解释的差异 1，都没有 0。`layout`、`mpp_only` 与 `mem_known` 不影响退出码，`mem_unknown`、`addroff_unknown` 与 `unknown` 一样使退出码为 1。

### 已知差异表

`regoracle_known.h` 里的表登记寄存器库文档写明的、与 MPP 的有意不同之处。每项十三列：

| 列 | 内容 |
|---|---|
| `Unit` | 单元号：1 = VDPU381，2 = VDPU981，3 = VEPU580（编码），4 = VDPU121，5 = rkjpegd |
| `Format` | 格式号（HEVC = 0、H.264 = 1、VP9 = 2、AV1 = 17、MPEG-4 = `0x201`、MPEG-2 = `0x205`、MPEG-1 = `0x206`、VP8 = `0x20A`、JPEG = `0x300`；编码：H.264 = `0x100`、HEVC = `0x101`、JPEG = `0x402`）；`RO_KNOWN_ANY_FORMAT` 表示任意格式 |
| `Offset` | 字节偏移（寄存器号 × 4），必须落在该单元的可写表里 |
| `Mask` | 忽略位掩码：只放通文档写明的那几位，其余位仍参与比较；地址项写 `0xFFFFFFFF` |
| `Flags` | 附加条件，下表各标志的按位或；0 表示只看掩码 |
| `MppBits` | 带 `RO_KNOWN_F_MPP_BITS` 时，MPP 一侧 `(值 & Mask)` 必须等于它 |
| `OursBits` | 带 `RO_KNOWN_F_OURS_BITS` 时，我方 `(值 & Mask)` 必须等于它 |
| `CondOffset`、`CondMask`、`CondValue` | 带 `RO_KNOWN_F_COND` 时，同一帧里 `CondOffset` 的值两边都满足 `(值 & CondMask) == CondValue`；任一方缺这个偏移时条件不成立 |
| `Id` | 输出行 `known=<标识>` 用的短标识（英文，不含空格） |
| `Reason` | 一句话的英文理由，供阅读与取证；输出行只写 `Id` |
| `Source` | 文档路径与行号，指向写明这一处与 MPP 不同或这一取值选择的那一句 |

| 标志 | 值 | 含义 |
|---|---|---|
| `RO_KNOWN_F_MPP_BITS` | `0x1` | 锁住 MPP 一侧的取值 |
| `RO_KNOWN_F_OURS_BITS` | `0x2` | 锁住我方的取值 |
| `RO_KNOWN_F_COND` | `0x4` | 用同一帧另一个寄存器做条件 |
| `RO_KNOWN_F_ADDR_MPP_ZERO` | `0x8` | 地址项：只用于地址寄存器，放通"MPP 写 0（或没写）、我方写非 0"一个方向 |
| `RO_KNOWN_F_ADDR_FLAG` | `0x10` | 标志位项：只用于地址字内的标志位，掩码必须落在那几个标志位里 |
| `RO_KNOWN_F_ADDR_OFF` | `0x20` | 地址偏移项：只用于地址寄存器在缓冲里的偏移，与上面两个地址类别互斥；可以带 `RO_KNOWN_F_COND`；`Mask` 列不参与比较，写 `0xFFFFFFFF` |
| `RO_KNOWN_F_ADDR_MPP_NONZERO` | `0x40` | 反方向的地址项：只用于地址寄存器，放通"MPP 写了地址、我方写 0"一个方向；与 `RO_KNOWN_F_ADDR_MPP_ZERO` 互斥，只用在文档写明"我方用不到这一平面或这一块、MPP 仍写"的那一个寄存器上 |

填写规则：

- 每一项都要有出处；`Source` 指向的那一句必须确实写明了这一差异或这一选择。文档没写的不同不登记：那要么是缺陷，要么是缺文档，先查清是哪一种再修代码或补文档。
- 掩码只覆盖文档说明的位，不覆盖同一寄存器的其余字段，也不为了让结果变绿而放宽。文档写明了 MPP 一侧或我方的取值、或写明差异只在某类帧上出现时，用 `MppBits`、`OursBits` 与条件收窄。
- 同一单元、格式与偏移可以有几项；非地址项的掩码不重叠，也不与布局表在同一寄存器上的字段重叠。
- 一项适用于一处差异的条件：单元、格式与偏移相同；类别相符（地址寄存器只认带 `RO_KNOWN_F_ADDR_MPP_ZERO` 或 `RO_KNOWN_F_ADDR_MPP_NONZERO` 的项，前者要求 MPP 为 0、我方非 0，后者要求 MPP 非 0、我方为 0；地址字内的标志位只认 `RO_KNOWN_F_ADDR_FLAG` 的项；地址寄存器在缓冲里的偏移只认 `RO_KNOWN_F_ADDR_OFF` 的项；非地址寄存器只认都不带的项；三类互斥，两个地址方向也互斥）；非地址项的掩码与不同的位有交集；附加条件全部成立。
- 表为空时文件里的 `RO_KNOWN_TABLE_EMPTY` 为 1，数组不定义（C 不允许空初始化列表），比较器不放通任何差异。填表时把该宏改为 0，并在数组里逐项填写；`RO_KNOWN_COUNT` 与 `RO_KNOWN_PTR` 随之按数组长度定义。
- 比较器只在两边取值不同之后查表。

### 内存表的已知差异

`regoracle_known.h` 里另有一张内存表 `RoKnownMem`，登记私有表里文档写明的、与 MPP 有意不同的字节区间。每项十六列，前八列定区间与出处，后八列收窄放通的位与情形：

| 列 | 内容 |
|---|---|
| `Unit` | 单元号：1 = VDPU381，2 = VDPU981，3 = VEPU580（编码），4 = VDPU121，5 = rkjpegd |
| `Format` | 格式号（HEVC = 0、H.264 = 1、VP9 = 2、AV1 = 17、MPEG-4 = `0x201`、MPEG-2 = `0x205`、MPEG-1 = `0x206`、VP8 = `0x20A`、JPEG = `0x300`；编码：H.264 = `0x100`、HEVC = `0x101`（单元 3）） |
| `Table` | 表名，与 `regoracle_tables.h` 的表名逐字相同 |
| `Start` | 区间的起点（表内字节偏移） |
| `Length` | 区间的长度（字节）；区间必须落在该表的规格长度之内 |
| `Id` | 输出行 `known=<标识>` 用的短标识（英文，不含空格） |
| `Reason` | 一句话的英文理由，供阅读与取证；输出行只写 `Id` |
| `Source` | 文档路径与行号，指向写明这一处与 MPP 不同或这一取值选择的那一句 |
| `Flags` | 收窄条件，下表三个标志的按位或；0 表示不加条件 |
| `ByteMask` | 区间内每个字节只放通这些位（低 8 位）；0 表示整字节（`0xFF`） |
| `CondOffset` | 寄存器条件（`RO_KNOWN_MEM_F_COND`）：同一帧里这个寄存器偏移的值，两边都要满足；偏移必须在该单元该格式的可写表里 |
| `CondMask`、`CondValue` | `(值 & CondMask) == CondValue`；任一边缺这个偏移时条件不成立。不带这一标志时这三列都写 0 |
| `TCondByte` | 表内字节条件（`RO_KNOWN_MEM_F_TCOND`）：同一张表里第 `TCondByte` 字节，两边都要满足；字节必须在该表的规格长度之内 |
| `TCondMask`、`TCondValue` | `(字节 & TCondMask) == TCondValue`，掩码是一字节内的非 0 值。不带这一标志时这三列都写 0 |

| 标志 | 值 | 放通的条件 |
|---|---|---|
| `RO_KNOWN_MEM_F_OURS_ZERO` | `0x1` | 我方在这一项的整个区间里全为 0（按项判断：区间里我方有任一非 0 字节时整项不放通） |
| `RO_KNOWN_MEM_F_COND` | `0x2` | 同一帧两边的 `CondOffset` 都满足条件 |
| `RO_KNOWN_MEM_F_TCOND` | `0x4` | 同一张表两边的第 `TCondByte` 字节都满足条件 |

填写规则：

- 只收寄存器库文档写明的项；文档没写的不同不登记，理由与寄存器一类相同。
- 区间只放通落在区间里的字节，并且只放通条件成立时字节掩码里的位：一个不同字节的不同位全被放通才算盖住；一张表的不同字节全部盖住时记 `mem_known`，有一个字节没盖住（在区间外、条件不成立或有掩码外的位不同）就整表记 `mem_unknown`，`MEMDIFF` 只报没盖住的字节。
- 文档只说明同一字节里的几位、只说明我方不写的那部分、或只说明某类帧上的差异时，用字节掩码、`RO_KNOWN_MEM_F_OURS_ZERO` 与两种条件把一项收窄到文档说的那种情形，不按整段区间放通。
- 带 `RO_KNOWN_MEM_F_OURS_ZERO` 的区间按表里的一项划（例如 HEVC `rps` 的每个长期项、每个短期集合各一个区间），不把几项并成一段：条件按整个区间判断，并成一段时我方写了一项就会让整段都不放通。
- 每一项的十六列都要写全（编译器对缺列告警）；不加收窄的项在 `Source` 之后写宏 `RO_KNOWN_MEM_WHOLE`（八个 0）。
- 同一张表的几个区间之间不重叠，区间必须落在该表的规格长度之内；标志只用上表的三位，字节掩码不超过一字节，条件列与标志相符（`-selftest` 的 `known-table-wellformed` 核对）。
- 表为空时文件里的 `RO_KNOWN_MEM_TABLE_EMPTY` 为 1，数组不定义，比较器不放通任何内存差异。填表时把该宏改为 0，并在数组里逐项填写；`RO_KNOWN_MEM_COUNT` 与 `RO_KNOWN_MEM_PTR` 随之按数组长度定义。

### 布局表

`regoracle_layout.h` 里的表登记取调用方布局的字段：寄存器库只把调用方的表面或码流缓冲的布局写进这些字段，两边的分配不同，数值不比，按规则核对。每项十一列：

| 列 | 内容 |
|---|---|
| `Unit`、`Format`、`Offset` | 同已知差异表；偏移必须是可写的非地址寄存器 |
| `Mask` | 字段掩码，连续的一段位；字段值 = `(值 & Mask)` 右移到最低位 |
| `Rule` | 核对规则，见下表 |
| `Id` | 输出行 `layout=<标识>` 用的短标识 |
| `Reason` | 一句话的英文理由 |
| `Source` | 文档路径与行号，指向写明"这一字段取调用方的布局"的那一句 |
| `CondOffset`、`CondMask`、`CondValue` | 带条件的项：同一帧里 `CondOffset` 的值两边都满足 `(值 & CondMask) == CondValue`；任一方缺这个偏移时条件不成立。`CondMask` 为 0 表示不带条件，另两列写 0 |

| 规则 | 值 | 成立的条件 | 用于 |
|---|---|---|---|
| `RO_LAYOUT_COVER` | 1 | 两边的字段都非 0，且我方不小于 MPP | 行距、平面大小 |
| `RO_LAYOUT_LEN` | 2 | 两边的字段都非 0，且我方不大于 MPP | 码流与缓冲长度 |
| `RO_LAYOUT_BYTE` | 3 | 两边的字段都是 8 的倍数 | 码流起始位 |
| `RO_LAYOUT_WINDOW` | 5 | 同一帧两边的长度都非 0、起始位都小于 64，且"长度 × 8 − 起始位"相等 | 长度与起始位分在两个寄存器的码流窗口 |

`RO_LAYOUT_WINDOW` 在同一单元同一格式里恰好登记两项：掩码含 bit0 的一项是长度（单位字节），另一项是起始位（单位位），两项的 `Id` 可以相同。比到其中一项时，比较器在同一帧里取两边的这两个寄存器按上式核对；任一边缺其中一个寄存器时不成立。`-selftest` 的 `known-table-wellformed` 核对每个单元格式的这一对是否齐全。

规则只放通这一字段；规则不成立、条件不成立、或同一寄存器还有字段之外的位不同时，记 `unknown`。

条件让同一字段按情形适用不同的规则：两边的取值之间的关系随情形变化时（例如一边在某一段上取整块缓冲的余量、其余段取本段的缓冲），给同一寄存器登记两项、各带一种规则与一种条件。同一寄存器上掩码重叠的项必须靠条件区分：至少一项带条件，且两处的条件不同（`-selftest` 的 `known-table-wellformed` 核对），否则表核对不通过。

#### 偏移布局表

`regoracle_layout.h` 里另有一张偏移布局表 `RoLayoutOffset`，登记地址寄存器在缓冲里的偏移由各自的分配决定、两边按构造就不同的寄存器。每项八列：

| 列 | 内容 |
|---|---|
| `Unit`、`Format`、`Offset` | 同已知差异表；偏移必须是该单元该格式可写的地址寄存器 |
| `Rule` | 核对规则，见下表 |
| `Id` | 输出行 `layout=<标识>` 用的短标识 |
| `Reason` | 一句话的英文理由 |
| `Source` | 文档路径与行号，指向写明"这一偏移取调用方的布局"的那一句 |
| `Pair` | 同一表面亮度地址寄存器的字节偏移，只用于 `RO_LAYOUT_SURFACE_COLMV`；0 = 不配对。H.264、HEVC 的 `0x20C` 配 `0x208`，`0x2D4 + 4i` 配 `0x290 + 4i`；VP9 各项为 0 |

| 规则 | 值 | 成立的条件 | 用于 |
|---|---|---|---|
| `RO_LAYOUT_COVER` | 1 | 两边的偏移都非 0，且我方不小于 MPP | 色度与平面一类的偏移 |
| `RO_LAYOUT_PLACE` | 4 | 偏移由各自的分配决定，不比数值，规则总是成立 | mv、行缓冲段、解码器级块里的段一类的位置 |
| `RO_LAYOUT_SEGMAP` | 6 | 我方地址在 `segmap` 块里，块内偏移按 4 KiB 对齐且不超过块大小的一半；不比 MPP 的偏移 | VP9 的两块段图（reg168、169） |
| `RO_LAYOUT_SURFACE_COLMV` | 7 | 我方地址在某个 `surface[<i>]` 块里，块内偏移等于本帧 reg020（`0x050` 的低 28 位）× 16 × 3 / 2 按 128 字节向上取整且小于块大小；`Pair` 非 0 时，本帧我方 `Pair` 寄存器的地址（去掉标志位）落在同一块里（本帧没写、为 0 或不在块图里时不成立）；不比 MPP 的偏移。只用于单元 1 的格式 0、1、2 | HEVC、H.264 与 VP9 当前帧与参考的 colmv |

后两条是落点规则：登记了落点规则的寄存器，两边的偏移相等时同样核落点，落点不成立记 `addroff_unknown`。

`RO_LAYOUT_SEGMAP` 不核第二块段图的起点是否等于 VP9 布局函数按本帧宽高计算的 `ALIGN(ceil(W/64) × ceil(H/64) × 32, 4096)`：写表里没有本帧的宽高。硬件自己解析非压缩头；reg018～020 是探针表面池按段首尺寸定的行距与平面大小；reg106～111 是三个参考的宽高，缺失参考写 0；reg032 的超时只按像素数分档。

表为空时文件里的 `RO_LAYOUT_OFF_TABLE_EMPTY` 为 1，数组不定义（C 不允许空初始化列表），比较器不放通任何偏移差异。填表时把该宏改为 0，并在数组里逐项填写；`RO_LAYOUT_OFF_COUNT` 与 `RO_LAYOUT_OFF_PTR` 随之按数组长度定义。偏移布局表的项由 `-selftest` 的 `known-table-wellformed` 核对：偏移是地址寄存器、规则是上表四条之一，`SURFACE_COLMV` 只用于单元 1 的格式 0、1、2，`Pair` 非 0 时规则必须是 `SURFACE_COLMV`、`Pair` 必须是同一单元同一格式可写的地址寄存器。

#### 地址落点的已知差异表

`regoracle_known.h` 里的地址落点表 `RoKnownPlace` 登记文档写明"我方的地址寄存器在某类帧上有意指向另一块缓冲、或与另一个寄存器同址"的差异。比较器比地址偏移时先查已知差异表的地址偏移项，再查本表；一项的落点与条件全部成立时记 `addroff_known`，`-v` 的 `ADDROFF` 行尾写 `known=<标识>`。每项十列：

| 列 | 内容 |
|---|---|
| `Unit`、`Format`、`Offset` | 同已知差异表；偏移必须是该单元该格式可写的地址寄存器，格式不收 `RO_KNOWN_ANY_FORMAT` |
| `Block`、`BlockOffset` | 我方地址必须落在名为 `Block` 的块里（与 `DUMPMAP` 的块名逐字相同）、块内偏移等于 `BlockOffset`；`Block` 为 `NULL` 时不核 |
| `SameAs` | 非 0 时，我方地址（去掉地址字内的标志位）必须等于同一帧我方这个地址寄存器的地址；`Block` 与 `SameAs` 至少写一种 |
| `Any` | 寄存器条件：至多 3 组，任一组成立即成立；每组至多 2 条，非空的各条都成立时该组成立。一条是 `Offset`、`Mask`、`Value`：同一帧里 `Offset` 的值两边都满足 `(值 & Mask) == Value`，任一方缺这个偏移时不成立；`Mask` 为 0 的条是空位，首条为空位的组是空组。至少写一个非空组 |
| `Id`、`Reason`、`Source` | 同已知差异表；`Source` 指向写明这一处与 MPP 不同、以及它出现在哪类帧上的那一句 |

当前 2 项：

| 标识 | 偏移 | 落点 | 条件 | 出处 |
|---|---|---|---|---|
| `vp9-segmap-last-zero` | `0x2A0`（reg168） | `ctx` 块偏移 40960（全 0 段图区） | reg103（`0x19C`）bit23 为 1；或 reg075（`0x12C`）bit15 为 1 且 reg103 bit21、bit22 为 0；或 reg075 bit19 为 0 | `docs/video/decode-regs/vp9/design.md:70,90` |
| `vp9-prev-colmv-self` | `0x2A8`（reg170） | 与 `0x20C`（reg131，当前帧 colmv）同址 | reg103（`0x19C`）bit23 为 1；或 reg075（`0x12C`）bit15 为 1 且 reg103 bit21、bit22 为 0 | `docs/video/decode-regs/vp9/design.md:70,91` |

文档写这两处出现在帧内帧与容错帧（前一项另含宽高变化的帧）上。条件分三组，任一组成立即成立：帧内帧一组是 reg103（`0x19C`）bit23 `intra_only` 为 1；容错帧一组是 reg075（`0x12C`）bit15 `segment_id_update` 为 1，且 reg103 bit21 `refresh_en`、bit22 `prob_save_en` 都为 0；宽高变化一组是 reg075 bit19 `size_match` 为 0，只用于 `vp9-segmap-last-zero`。三组各自对应本库写表的同一位（`vcodec_vp9.c` 的 `write_param`，取值来自 `vcodec_vp9_state.c`），MPP 写同样的位。帧内帧一组与宽高变化一组与本库的判定一一对应，没有偏宽。容错位由硬件自己从码流解析，写表里没有；容错帧上本库强制 `frame_parallel_decoding_mode` 为 1、`refresh_frame_context` 为 0，因此 bit21、bit22 为 0 只是容错帧的必要条件。由此两项各自比文档宽的帧是：`vp9-segmap-last-zero` 多放了不容错、不是帧内帧、宽高不变、段使能并 `update_map`、`frame_parallel_decoding_mode` 为 1 且 `refresh_frame_context` 为 0 的帧；`vp9-prev-colmv-self` 多放了不容错、不是帧内帧、`frame_parallel_decoding_mode` 为 1、`refresh_frame_context` 为 0，且段使能并 `update_map` 或宽高变化的帧。宽高变化而不容错的帧按 VP9 的设计取上一帧的 colmv，因此 `vp9-prev-colmv-self` 不取宽高变化一组。表的项由 `known-table-wellformed` 核对，坏项的拒绝由 `known-place-wellformed-rejects` 核对。

### 段表

段名与解码探针 `-dump` 的段名逐字相同，次序也相同。单元号与格式号取自驱动共享头：单元 1 是 VDPU381（H.264、HEVC、VP9），单元 2 是 VDPU981（AV1），单元 4 是 VDPU121（MPEG-1/2、MPEG-4 Part 2 与 VP8），单元 5 是 rkjpegd（JPEG）；格式号 HEVC = 0、H.264 = 1、VP9 = 2、AV1 = 17、MPEG-2 = `0x205`、MPEG-1 = `0x206`、MPEG-4 = `0x201`、VP8 = `0x20A`、JPEG = `0x300`。

「声明作业数」一列是 `regoracle_streams.c` 里按段声明的 MPP 期望作业数；写 `—` 的段不声明，`-mpp-dump` 不核对它的作业数。

| 段 | 编码 | 单元、格式号 | 分包 | 提交帧数 | 声明作业数 |
|---|---|---|---|---|---|
| `pcm-176x144` | H.264 | 1、1 | 整段一包，分帧模式 | 2 | — |
| `pcm-1920x1080` | H.264 | 1、1 | 整段一包，分帧模式 | 2 | — |
| `h264-baseline` | H.264 | 1、1 | 整段一包，分帧模式 | 3 | — |
| `h264-main` | H.264 | 1、1 | 整段一包，分帧模式 | 3 | — |
| `h264-high` | H.264 | 1、1 | 整段一包，分帧模式 | 3 | — |
| `h264-main-b` | H.264 | 1、1 | 整段一包，分帧模式 | 4 | — |
| `vp9-conf-lf-deltas` | VP9 | 1、2 | 每帧一包，不分帧 | 32 | — |
| `vp9-conf-size-66x66` | VP9 | 1、2 | 每帧一包，不分帧 | 11 | — |
| `vp9-conf-10bit-yuv420` | VP9 | 1、2 | 每帧一包，不分帧 | 11 | — |
| `hevc-main-320x240` | HEVC | 1、0 | 整段一包，分帧模式 | 8 | — |
| `hevc-main-1280x720` | HEVC | 1、0 | 整段一包，分帧模式 | 8 | — |
| `hevc-main10-320x240` | HEVC | 1、0 | 整段一包，分帧模式 | 6 | — |
| `av1-1-b8-01-size-66x66` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 2 | — |
| `av1-1-b8-01-size-196x196` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 2 | — |
| `av1-1-b8-04-cdfupdate` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 2 | — |
| `av1-1-b8-06-mfmv` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 4 | — |
| `av1-1-b8-23-film_grain-50` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 11 | — |
| `av1-1-b10-00-quantizer-40` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 2 | — |
| `av1-1-b10-23-film_grain-50` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 11 | — |
| `av1-1-b8-16-intra_only-intrabc-extreme-dv` | AV1 | 2、17 | 每个时间单元一包，不分帧 | 2 | — |
| `mpeg2-matrixbench` | MPEG-2 | 4、`0x205` | 整段一包，分帧模式 | 10 | — |
| `mpeg2-sony-ct3` | MPEG-2 | 4、`0x205` | 整段一包，分帧模式 | 10 | 4 |
| `mpeg2-field` | MPEG-2 | 4、`0x205` | 整段一包，分帧模式 | 8 | — |
| `mpeg2-matrixbench-both` | MPEG-2 | 4、`0x205` | 整段一包，分帧模式 | 10 | — |
| `mpeg1-zelda` | MPEG-1 | 4、`0x206` | 整段一包，分帧模式 | 10 | — |
| `mpeg1-japad` | MPEG-1 | 4、`0x206` | 整段一包，分帧模式 | 10 | — |
| `mpeg1-zelda-both` | MPEG-1 | 4、`0x206` | 整段一包，分帧模式 | 10 | — |
| `mpeg4-demo` | MPEG-4 | 4、`0x201` | 整段一包，分帧模式 | 4 | 0 |
| `mpeg4-packed` | MPEG-4 | 4、`0x201` | 整段一包，分帧模式 | 12 | — |
| `vp8-own-001` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-002` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-003` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-004` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-005` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-006` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-007` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-008` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 2 | — |
| `vp8-own-009` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-010` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-011` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-012` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-013` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-014` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-015` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-016` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-017` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `vp8-own-018` | VP8 | 4、`0x20A` | 每帧一包，不分帧 | 10 | — |
| `jpeg-testorig` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-ticket267` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-image-small` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-mjpeg-field` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-landscape5` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-20242` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-ycbcr444` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-ycbcr420-dri4` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-gray` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-crtab0` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧 | 1 | — |
| `jpeg-big-4096` | JPEG | 5、`0x300` | 每张一包，包挂 MPP 缓冲，不分帧；由 `VpjSpliceBig` 拼出 | 1 | — |

合计 58 段、396 个提交帧（129 加 68 加 16 加 172 加 11），按声明的期望作业数合计 386 个作业（129 加 62 加 0 加 12 加 172 加 11）。两段 `film_grain-50` 各有 14 个 AV1 帧，其中 3 个是 `show_existing_frame`、不出作业；`mpeg1-japad` 的 12 幅图像里开头两幅 B 没有前向参考、不起作业；`mpeg2-sony-ct3` 的 10 幅图像里 MPP 只起 4 个作业；`mpeg4-packed` 的 15 个 VOP 里三个是 N-VOP、不起作业；`mpeg4-demo` 一个作业也不起（见下一段）。

`mpeg2-sony-ct3` 的声明作业数是 4。MPP 的 m2v 解析器不读码流里的 `top_field_first`，按第一对场推场序；这段码流中途换场序，MPP 在第一幅底场上判错后丢掉 6 幅（原因与行号见 [design.md](design.md) 的"已知限制"一节）。`-mpp-dump` 要求这一段恰好起 4 个作业，并逐个作业核对 sw51（`0x0CC`）的流长：16445、15602、18895、16500。解码探针同一批四幅图像的 `bytes=` 是 16440、15596、18888、16493，差别在两边把片头算到哪一位，只用于说明对应关系。

`mpeg4-demo` 的声明作业数是 0。这段码流的 VOL 把时间增量定为 3 位而 VOP 头里实占 15 位，MPP 的 mpg4d 解析器不按码流重推位数，把第 0 个 I-VOP 读成 N-VOP，I 图从未出现，全段一个作业都不起（原因与行号见 [design.md](design.md) 的"已知限制"一节）。`-mpp-dump` 要求这一段恰好 0 个作业，多一个即工具错误；0 个作业没有逐作业的流长可核对，声明里不带流长。解码探针的 4 帧写表不进 `-ours` 的比较。

### 编码段

编码二十段不在 `k_ro_segments` 里：表规格的自测要求段表里每个单元格式都有一项内存表规格（见"表规格"一节的填写规则），而单元 3 与单元 6 的编码段没有取包实现。二十段放在 `regoracle_streams.c` 的 `k_ro_enc_segments`，各配一个 `RoSegment`（`ro_enc_segment_at`），段名、字段与次序如下。段名与编码探针的段名逐字相同：H.264 七段在前，HEVC 六段居中（与 `-dump` 的次序相同），JPEG 三段接在后面（与 `-jdump` 的三段相同），ROI 四段在最后（与 `-rdump` 的四段相同）。

| 段 | 单元、格式号 | 帧数 | 尺寸（逐帧） | profile | level（逐帧） | QP（逐帧） | 帧类型 | 图样 | 熵编码 | 8×8 变换 |
|---|---|---|---|---|---|---|---|---|---|---|
| `base_176x144` | 3、`0x100` | 10 | 176×144 | 66 | 11 | 30 | IDR、P×9 | A | 0（CAVLC） | 0 |
| `main_352x288` | 3、`0x100` | 30 | 352×288 | 77 | 13 | 30 | IDR、P×29 | B | 1（CABAC） | 0 |
| `high_1280x720` | 3、`0x100` | 10 | 1280×720 | 100 | 31 | 26 | IDR、P×9 | B | 1 | 1 |
| `high_1920x1080` | 3、`0x100` | 10 | 1920×1080（行距高 1,088） | 100 | 40 | 26 | IDR、P×9 | A | 1 | 1 |
| `qp_176x144` | 3、`0x100` | 6 | 176×144 | 77 | 11 | 10、10、40、40、51、51 | IDR、P×5 | A | 1 | 0 |
| `edge` | 3、`0x100` | 4 | 64×64、4096×2304 | 77 | 10、10、52、52 | 30 | IDR、P、IDR、P | A | 1 | 0 |
| `intra_352x288` | 3、`0x100` | 4 | 352×288 | 77 | 13 | 30 | IDR、I、I、P | A | 1 | 0 |
| `hevc_176x144` | 3、`0x101` | 10 | 176×144 | 1（Main） | 60 | 26 | IDR、P×9 | A | — | — |
| `hevc_1280x720` | 3、`0x101` | 10 | 1280×720 | 1 | 93 | 30 | IDR、P×9 | B | — | — |
| `hevc_1920x1080` | 3、`0x101` | 10 | 1920×1080（行距高 1,088） | 1 | 120 | 30 | IDR、P×9 | A | — | — |
| `hevc_1918x1078` | 3、`0x101` | 10 | 1918×1078（行距 1,920 × 1,088） | 1 | 120 | 30 | IDR、P×9 | A | — | — |
| `hevc_4096x2304` | 3、`0x101` | 2 | 4096×2304 | 1 | 180 | 30 | IDR、P | A | — | — |
| `hevc_intra_352x288` | 3、`0x101` | 4 | 352×288 | 1 | 60 | 30 | IDR、CRA、CRA、P | A | — | — |

- H.264 七段的去块都开着、两个偏移都是 0；参考帧数都是 1。这两组的几项对 HEVC 段不适用，表里写 `—`：HEVC 段只设 `h265:profile` 与 `h265:level`，其余 `h265:*` 保持 MPP 的缺省。
- 逐帧的尺寸、QP 与帧类型取自编码探针的两张计划表（`vencprobe_core.h` 的 `VpcSegmentPlan` 与 `VpcH265SegmentPlan`），本程序不再写一份。level 按格式取：H.264 按表 A-1 取能容纳这一帧的最小一档（`VpcLevelIdc`，探针判 level 用同一函数）；HEVC 的 `general_level_idc` 按 H.265 表 A.8 与 A.9 取能容纳编码尺寸、每秒 30 帧的最小一档（编码探针把编码库交出的参数集读回来，库的规则就是这张表），规则实现在 `regoracle_streams.c` 的 `ro_enc_hevc_level_idc`。`h265:level` 的编号就是 `general_level_idc`，MPP 原样写进参数集。
- 行距水平取宽、垂直取高，两者都向上取到 16 的倍数（`high_1920x1080` 的高与 `hevc_1918x1078` 的宽高因此是 1,088 与 1,920 × 1,088），与探针的输入字节数 行距 × 对齐高 × 1.5 相同。
- 熵编码与 8×8 变换按 profile 取（Main 与 High 开 CABAC，只有 High 开 8×8 变换），与探针的 `VpcSyntaxExpect` 同一规则；这两列只对 H.264 段有意义。
- `intra_352x288` 不比：MPP 把帧内帧恒定为 IDR（`mpp_enc_refs.c` 的 `frm->is_idr = (seq_idx == 0)`），探针这一段的两帧非 IDR 帧内帧没有对应的作业。`-mpp-dump -enc` 对它写一行 `SKIP`，不计入 `segments=` 与 `jobs=`。
- `hevc_intra_352x288` 不比：同一原因，探针这一段的两帧非 IDR 帧内帧是 CRA（IDR、CRA、CRA、P），MPP 没有产生 CRA 的配置。`-mpp-dump -enc` 与 `-ours` 对它各写一行 `SKIP`，原因句是 `mpp makes every intra frame an IDR frame (mpp_enc_refs.c), so the two CRA frames have no MPP counterpart`。
JPEG 三段的配置写在 `regoracle_streams.c` 的 `k_ro_enc_jpeg_plan`，不取编码探针的两张计划表（编码探针的 `-jdump` 按段自己算计划行）：

| 段 | 单元、格式号 | 帧数 | 每帧作业数 | 尺寸 | 行距、对齐高 | 质量 | 图样 |
|---|---|---|---|---|---|---|---|
| `jpege_single_1920x1080` | 6、`0x402` | 1 | 1 | 1920×1080 | 2,048、1,088 | 90 | A |
| `jpege_parts4_1920x1080` | 6、`0x402` | 1 | 4 | 1920×1080 | 2,048、1,088 | 90 | A |
| `jpege_small_1280x720` | 6、`0x402` | 1 | 1 | 1280×720 | 1,280、720 | 90 | A |

- 行距与对齐高按编码探针的输入给：探针的色度平面偏移是 2,228,224（= 2,048 × 1,088）与 921,600（= 1,280 × 720），MPP 的色度平面偏移也按 `hor_stride × ver_stride` 算，两者对上才是同一张图。
- 每帧作业数是段表登记的 `JobsPerFrame`：MPP 在 RK3588 上把大于 1,280 × 720 的图分给四个核，`jpege_parts4_1920x1080` 一帧四个作业、帧号 0～3。驱动按登记值核对一帧起了几个作业，不等于时写 `SEGERR`（原因写段名、帧号与两个数）。
- 质量 90 只进 `jpeg:q_factor`（1～99 的一档）：MPP 对 MJPEG 按 `100 - q_factor` 取质量目标、生成寄存器时再按 `100 - 质量目标` 换回，量化表由 `q_factor` 按 `s = Q < 50 ? 5000 / Q : 200 - 2 × Q` 换算，与本库的换算同一条规则。`jpeg:qf_min`、`jpeg:qf_max` 取 1 与 99。
- `jpege_single_1920x1080` 不比：1,920 × 1,080 在 RK3588 上必分四段，整图不分段的写法没有 MPP 的对应。`-mpp-dump -enc` 与 `-ours` 对它各写一行 `SKIP`，原因句是 `mpp splits every picture larger than 1280x720 into four parts on rk3588 (hal_jpege_vepu2_get_task), so the undivided job has no MPP counterpart`。
ROI 四段的配置写在 `regoracle_streams.c` 的 `k_ro_enc_roi_plan`，取自编码探针 `-rdump` 的四段（段名与它的 `DUMP` 行逐字相同）：

| 段 | 单元、格式号 | 帧数 | 尺寸 | 行距、对齐高 | profile、level | 帧 QP | 模式 | 帧 0 的矩形 | 帧 1 的矩形 | 取值 | 八个区的 QP 范围 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| `roi_h264_rel_1920x1080` | 3、`0x100` | 2 | 1920×1080 | 1,920、1,088 | 100、40 | 30 | 相对 | 128、64、256×128 | 80、96、112×48 | −6 | 10～51 |
| `roi_h264_abs_1920x1080` | 3、`0x100` | 2 | 1920×1080 | 1,920、1,088 | 100、40 | 30 | 绝对 | 128、64、256×128 | 80、96、112×48 | 22 | 10～51 |
| `roi_hevc_rel_1920x1080` | 3、`0x101` | 2 | 1920×1080 | 1,920、1,088 | 1（Main）、120 | 30 | 相对 | 128、64、256×128 | 80、96、112×48 | −6 | 10～51 |
| `roi_hevc_abs_1920x1080` | 3、`0x101` | 2 | 1920×1080 | 1,920、1,088 | 1、120 | 30 | 绝对 | 128、64、256×128 | 80、96、112×48 | 22 | 10～51 |

- 两帧都是 IDR、P，图样 A；尺寸、行距、profile、level 与图样照 `high_1920x1080` 与 `hevc_1920x1080` 的前两帧，帧 QP 是 30（那两段是 26 与 30）。帧 0 的矩形 P 与 64 对齐、帧 1 的矩形 Q 只与 16×16 块对齐：HEVC 两侧对"整个 CTU 都调整"与"CTU 里只有一部分调整"的写法不同（[HEVC 编码寄存器库](../../encode/hevc-regs/reference.md)第 13.3 节），两种各占一帧。
- 相对段每帧一个区域（`qp_mode` 0，取值 −6）；绝对段每帧两个区域，先盖满全图的（`qp_mode` 1，取值取帧 QP 30）、再上表的矩形（`qp_mode` 1，取值 22）。为什么要有盖满全图的那一个见 [design.md](design.md) 的"每帧的 QP 图（ROI）"。
- 八个区的 QP 上下限写进 `rc:qp_min`、`rc:qp_max`、`rc:qp_min_i`、`rc:qp_max_i`，`-mpp-dump -enc -v` 里 `0x1030`、`0x1034`、`0x1038`、`0x103C` 四个字解出八对 10 与 51（`qpmap_mode` 1），`0x0300` 的 `pic_qp` 是 30、`roi_en`（bit1）置起，`0x0390` 的 `roi_qp_en`（bit0）置起，`0x02C8` 与 `0x02CC` 非 0。
- 两段的八个作业各写两张 `MPPMEM` 表（`-mem` 时）：H.264 的两段是 65,280 与 16,320 字节，HEVC 的两段是 32,640 与 130,560 字节，与"表规格"一节的四项相同；没有 `missing` 行。
- 不带 `-seg` 时 `-mpp-dump -enc` 依次运行这二十段，其中十七段参与比较、三段写 `SKIP`：`RESULT segments=17 jobs=125 segerr=0 exit=0`（H.264 70 个作业、HEVC 42 个、JPEG 5 个、ROI 8 个）。
- 编码段的名字只与 `-enc` 同用：`-mpp-dump -seg <编码段>` 不带 `-enc`、或带 `-enc` 却点名解码段时按用法错误处理。


### 动态段

`-mpp-dump -file <码流> -codec <格式>` 用的段不在上表里，也不进 `k_ro_segments`：`-seg` 找不到它的名字，段表的自测也不数它。它按一次运行建一份：

| 项 | 取法 |
|---|---|
| 段名 | 文件名去掉目录与扩展名，与解码探针 `-file` 的段名相同 |
| 编码、单元、格式 | `h264`：单元 1、格式 1；`hevc`：单元 1、格式 0；`vp9`：单元 1、格式 2；`av1`：单元 2、格式 17 |
| 分包 | Annex B：整份一包、分帧模式；IVF 与 WebM：每帧或每块一包、不分帧 |
| 提交帧数 | 0（不声明，比较器按输入里的写表帧数取） |

容器按内容认，不看扩展名：

| 开头 | 容器 | 可用的格式 | 分包 |
|---|---|---|---|
| `44 4B 49 46`（`DKIF`） | IVF | `vp9`（fourcc `VP90`）、`av1`（`AV01`） | 文件头之后每 12 字节帧头一帧 |
| `1A 45 DF A3` | WebM | `vp9` | 每块一包（一块可以是超帧，MPP 的 VP9 解析器自己拆） |
| 前 64 字节内有 `00 00 01` 起始码 | Annex B | `h264`、`hevc` | 整份一包 |
| 其余 | 不认 | — | 该段写一行 `SEGERR` |

IVF 的帧数按帧头走到文件末尾为止，不信文件头里的帧数（下载件的文件头都写 1）。WebM 用与解码探针相同的拆包器（`vdecprobe_webm.h` 的 `VdwWebmParse`），块表按文件里的实际数目分配。四种组合之外（容器与格式不符、读不进、拆包失败）记该段的工具错误，原因写文件、容器与格式。

## 清单运行

`run-conf-oracle.ps1` 对清单里的码流逐份运行解码探针与对照台，每份写一行汇总。在仓库根目录运行：

```
pwsh -NoProfile -File mesa\tests\regoracle\run-conf-oracle.ps1 -Out <目录> [-Only <段名,…>]
```

| 参数 | 内容 |
|---|---|
| `-List <文件>` | 清单，缺省是脚本同目录的 `conf-oracle-list.txt` |
| `-Root <目录>` | 码流的根，缺省 `ext-src`；清单里的路径相对它写 |
| `-Vdecprobe <文件>` | 解码探针，缺省 `<仓库>/mesa/tests/out/x64/vdecprobe.exe` |
| `-Regoracle <文件>` | 对照台，缺省 `<仓库>/mesa/tests/out/regoracle-x64/regoracle.exe` |
| `-Out <目录>` | 必给。每份的输出文件写在这里；目录不存在时创建，不能落在 `-Root` 里 |
| `-Only <段名,…>` | 只运行列出的几份，逗号分隔；名字不在清单里按用法错误处理 |

清单每行三格，以 `|` 分隔：格式、相对 `-Root` 的码流路径、选这份码流的理由。格式是 `h264`、`hevc`、`vp9` 或 `av1`；路径不含空格；`#` 开头的行与空行跳过。段名取文件名去掉扩展名。

脚本对每份码流运行两条命令，前台串行：

```
vdecprobe -scan -regs -mem -<格式> -file <码流>
regoracle -ours <探针的输出> -file <码流> -codec <格式>
```

| 文件 | 内容 |
|---|---|
| `<Out>\<段>.scan.txt` | 探针的标准输出：写表、`DUMPSTOP` 与 `CONF-SCAN` |
| `<Out>\<段>.ours.txt` | 对照台的标准输出：`SEG`、`TRUNC`、`DIFF` 与 `RESULT` |
| `<Out>\<段>.ours.err.txt` | 对照台的标准错误：MPP 的日志 |

探针的标准错误通常为空；非空时留在 `<Out>\<段>.scan.err.txt`。

同一份码流的两条命令合计限时 600 秒，超时结束进程并把该份记为工具错误。清单行形不对、码流不存在、两个程序报错或超时都不中止整轮：先写一行原因 `CONF-ORACLE: <段>: <原因>`，再写该份的汇总行。行形不对的行以 `line<行号>` 作段名，格式写 `-`。

每份一行：

```
CONF-ORACLE-STREAM <段> codec=<格式> frames=<n> compared=<n> unknown=<n> mem_unknown=<n> addroff_unknown=<n> trunc=<at|-> segerr=<0|1> exit=<码>
```

`frames`、`compared`、`unknown`、`mem_unknown` 与 `addroff_unknown` 取自该份 `-ours` 输出的 `SEG` 行；`trunc` 是 `TRUNC` 行的截断点，没有这一行时写 `-`；`segerr` 在该份有工具错误时为 1；`exit` 是该份的结论：没有工具错误时取对照台的退出码（0 或 1），有工具错误时为 2。

全部运行完毕写末行：

```
CONF-ORACLE streams=<份数> clean=<份数> unknown=<份数> trunc=<份数> segerr=<份数> exit=<码>
```

`clean` 是没有 `TRUNC` 行且 `exit=0` 的份数；`unknown` 是有任一未解释差异（`unknown`、`mem_unknown` 或 `addroff_unknown` 不为 0）的份数；`trunc` 是有 `TRUNC` 行的份数；`segerr` 是有工具错误的份数。退出码：有工具错误为 2；否则有未解释的差异为 1；否则为 0。参数错误（缺 `-Out`、路径不存在、`-Out` 落在 `-Root` 里、`-Only` 的名字不在清单里）写一行原因，退出码 64，不运行任何一份。

清单共 75 份：H.264 18 份、HEVC 21 份、VP9 21 份、AV1 15 份；容器为 Annex B 39 份、IVF 18 份、WebM 18 份。清单的运行命令与末行见 [testing.md](testing.md) 的"自测命令"一节。

## 退出码

同一个码在不同命令上的含义不同，判读时按命令分开看：

| 码 | `-selftest` | `-mpp-info` | `-mpp-dump` | `-ours` | 含义 |
|---|---|---|---|---|---|
| 0 | 全部检查通过 | 芯片与 HAL 符合期望 | 没有工具错误 | 没有工具错误、也没有未解释的差异 | 成功 |
| 1 | 有检查失败 | 芯片不是 RK3588、某个编码的 HAL 没有登记、某种编码不在支持表里 | — | 有未解释的差异、没有工具错误 | 命令的判据未满足 |
| 2 | — | — | 至少一段有工具错误（解码或取包失败一类，或作业数与声明值、sw51 流长不符） | 至少一段有工具错误，或输入内容解析不出来 | 工具错误 |
| 64 | 用法错误 | 用法错误 | 用法错误 | 用法错误，或输入文件读不到 | 无参数、不认识的参数、命令带多余参数、`-seg` 的名字无效、`-ours` 没给文件 |
