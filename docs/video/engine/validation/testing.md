# 作业校验的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `VID-ENG-VALID` | 合法写表一份（单元 1 的整表 164 条）与空写表一份（按原因码 4 拒绝）；`vdecprobe -dump -c` 的真实写表八份（H.264 Baseline 关键帧与 P 帧、VP9 lf-deltas 段关键帧与第一个帧间帧，格式号 2；HEVC hevc-main-320x240 段关键帧与第一个 P 帧，格式号 0；AV1 av1-1-b8-01-size-66x66 段关键帧与第一个帧间帧，单元 2、格式号 17）；每条拒绝规则一例（12 个原因码）；格式号 0（HEVC）、1（H.264）与 2（VP9）通过、3、4、`0xFFFF` 按码 3 拒绝；单元 2 只收格式号 17，可写表 218 条与地址表 65 条；三个边界（预留区的两端、`0xFFE00000`）；判定顺序（同时有两条错误时返回哪一条，含 `vdecprobe -reject` 的十三张拒绝表）；单元 1、2、3、4、5、6 的整表齐备（去掉首个与末个必需偏移按原因码 3 拒绝，`Field` 为 `entry.full_table`；单元 1 的 `0x318`、`0x31C` 可缺，`0x2D0` 按 `0x030` 的 bit8）；单元 1～8 的空写表各拒一例 | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-ENG-VALID venc` | 单元 3（VEPU580）的作业校验：可写区段 29 段、1341 个偏移各一条的写表通过，空写表通过；内核自管的八个偏移、状态段与调试段、不对齐、重复、标志位、不在地址表的地址、地址的两个取值条件各拒绝；条目数 1341 与 2048 的边界、格式号只收 `0x100`；`vencprobe -dump -c` 的 base_176x144 段前两帧的写表各 1341 条、13 条地址，通过；同一份数据里的库可写区段表与地址表与内核的逐项相同 | 同上 |
| `VID-ENG-VALID reject line limit key (cause, field)` | 拒绝行的限次键（原因，字段）：`RkgVidValidRejField` 的取值（码 3 的整表字段名与 `header.format`、码 9 的 `header.flags` 与 `entry.flags`、码 7 的种类名、只有一种字段的原因为 NULL）；开发板实测输入（`vdecprobe -iep2reject`，进程号 `0x214C`，预留区 `[0x200000, 0x10200000)`）依次过校验与认领：缺 `0x17C`（`entry.cfg_regs`，取值 `0xffffffff`）、`0x004` = `0x00210303`（`entry.config0_reset`）、头的格式号 `0x601`（`header.format`）三种码 3 各写一行，`entry.config0_reset` 第二次只计数（内容相同、地址不同的字段名同样只计数），`0x060` = `0x8200000`（码 11，条目 5）按原样写一行、换一个地址只计数；单元 6 的五种、单元 7 的两种整表字段与标志位两源各写一行，另一个进程写自己的第一行；同一槽的拒绝启动位照旧；单元 1 的 16 种与单元 6 的 15 种字段同时出现时各写一行、表不满；字段表 24 项满时第 25 种回"表已满"一次、之后只计数；槽被挤走后字段表清空 | 同上 |
| `VID-ENG-VALID wtab` | 三个单元共用的那一份核对（`driver/video_wtab.h`）：单元描述与拒绝行的说法；头的单元号与节点的单元不同时按码 2 拒绝（节点 1 上的单元 2 写表含 `0x62C` 也是码 2）；单元 1 的可写表 7 段 166 个偏移，六份真实写表写到的寄存器号全部在表里，表外的偏移与内核自管寄存器的种类名；单元 1 按格式的地址表（H.264 与 HEVC 53 条、VP9 46 条）；地址表里没标地址的非 0 值同样判两条范围（三个单元各一例，单元 2 取 AV1 关键帧写表的真实值 `0x10C` = `0x20016000`） | 同上 |

用例的输入与期望列在 [reference.md](reference.md) 第 4 节。补充说明：

- 合法写表那一行是单元 1 的整表：可写表去掉 reg198、199 的 164 个偏移各一条（值 0），再用 `VidValidSet` 把 `0x020` 与 `0x200` 改成用例要的取值，用来核对合法路径本身；第 8 步之后少于整表的写表按原因码 3 拒绝，需要"通过"的用例一律以整表为底；真实写表另列：`vdecprobe -dump -c` 由库按最终源码出表，地址在 `0x20000000` 附近，`VID-ENG-VALID` 组按同一预留区 `[0x200000, 0x10200000)` 判通过。H.264 Baseline 的关键帧与 P 帧各 164 条、51 条地址；VP9 lf-deltas 段的关键帧与第一个帧间帧各 164 条、44 条地址，头的格式号填 2，两帧覆盖 VP9 写表在内核侧的通过路径（关键帧读缺省概率表、帧间帧的跨帧取值落在表里）；HEVC `hevc-main-320x240` 段的关键帧与第一个 P 帧各 163 条、50 条地址，头的格式号填 0，两帧覆盖 HEVC 的参数段（参考 POC 与有效位）与地址段（参考表面与参考 colmv 的填法）；AV1 `av1-1-b8-01-size-66x66` 段的关键帧与第一个帧间帧各 218 条、17 条与 38 条地址，头的单元号填 2、格式号填 17，关键帧是帧内帧（七个参考填当前帧、不标地址），帧间帧的七个参考指向同一个已提交的表面并标地址，两帧覆盖单元 2 的写表与地址表在内核侧的通过路径。开发板实测的命令缓冲 GPU 地址 `0x10000` 另作一条格式号 2 的合法地址。条目数与寄存器号仍取自厂商驱动记录的寄存器分组 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:24-29]。AV1 的两份写表在 `test/hosttest_core.c` 的 `k_vidValidAv1Key` 与 `k_vidValidAv1Inter` [参考: test/hosttest_core.c:17874][参考: test/hosttest_core.c:18096]。
- 单元 3 的真实写表来自 `vencprobe -dump -c`：base_176x144 段（Baseline、176×144、QP 30、行距 176）的 IDR 与第一个 P 帧，头单元号 3、格式号 `0x100`、16,400 字节的私有数据，两帧各 1341 条（可写区段的每个偏移一条）、13 条带地址，地址在 `0x20000000` 附近，按同一预留区 `[0x200000, 0x10200000)` 判通过。同一份数据里的库可写区段表（29 段、1341 个偏移）与地址表（32 个）也进了用例：与内核的 `RkgVidValidVepu580Writable` 和两个地址区间展开的 32 个寄存器逐项比较，条数按字面值核。`test/hosttest_core.c` 直接包含生成的数据头 `mesa/tests/vencprobe/vencprobe_dump_data.h`：两帧的写表连 16 字节的头整块拷进 `RKG_VID_SUB_PRIV_VEPU580` 再过校验，两张表取 `k_venc_dump_writable` 与 `k_venc_dump_address_table`。库侧用字节相同的另一份数据头（mesa 树的 `venc_h264_vectors_data.h`）在自己的单测里重建写表，两边互证；两份由 `mesa\tests\build-tests.ps1` 的 x64 档重新生成并逐字节比对。
- 判定顺序的用例：条目同时有 `Reg` = `0x022`（不对齐）与 `0x028`（内核自管），期望返回码 5（先按对齐判定），因为校验按设计的第 3 步在前。整表齐备在最后一步：`vdecprobe -reject` 的十三张表（魔数、版本、单元号、格式号、条目数超上限、不对齐、范围外、内核自管、重复、条目标志位、头标志位、地址超上限、地址落预留区）都只有一两条，期望的原因码与整表齐备之前相同，不会被改判为原因码 3。
- 整表齐备的用例：单元 1、2 的整表去掉首个（`0x020`、`0x008`）与末个（`0x454`、`0x628`）必需偏移各拒一例，单元 3 的 H.264 与 HEVC（`0x030`、`0x347C`）、单元 4（`0x0C8`、`0x278`）、单元 5（`0x004`、`0x044`）、单元 6（`0x000`、`0x2DC`）同理；单元 1 的 `0x318`、`0x31C` 加进整表与从整表去掉都通过；`0x2D0` 的三例按开发板实测的写表：HEVC 把 `0x030` 从 `0x083` 改成 `0x183`（设想值）后拒 `0x2D0`、补一条 `0x2D0` 之后 164 条通过，H.264 去掉 `0x2D0` 后拒 `0x2D0`、把 `0x030` 改成 `0x082` 之后 163 条通过；单元 4 另按开发板实测的片起点 17 的三项改进（`0x0CC` = `0x0200428F`、`0x100` = `0x10000010`、`0x1E8` = `0x20000001`，预留区传 0、0）通过，去掉 `0x1E8` 后拒 `0x1E8`。
- 格式号的用例：0（HEVC）、1（H.264）与 2（VP9）都通过；3、4、`0xFFFF` 按码 3 拒绝，出参的取值是该号。
- 预留区的用例用两个区间：`[0x200000, 0x10200000)`（起点在 2 MiB、长度 256 MiB）与起点不在 2 MiB 的 `[0x40000000, 0x50000000)`，后者用于核对"起点取自进程对象而不是常量"。
- 地址 `0xFFE00000` 与其下的 `0xFFDFF000` 两个取值来自[作业校验的设计](design.md)的上限依据，上限之外 2 MiB 是 SRAM 行缓冲的保留区。
- 没有 4 GiB 以上的用例：地址字段是 32 位的 `Value`，这一条由字段宽度自动满足。

## 开发板测试

前提是节点 1 已存在、`VideoEnable` = 1。`vdecprobe -reject` 逐条提交不合法的写表，每条写表对应一条拒绝规则。

1. 每条用例的输出为 `TEST <名字> PASS`：提交被拒绝，进程没有崩溃，进程之后仍能正常提交。
2. 内核日志逐条写出拒绝原因：进程号、上下文指针、提交栅栏号、条目下标、寄存器号与取值。
3. 同一原因的同一字段第二次出现时只加计数，不重复写行：把同一条用例执行两次，日志里只有一行。同一原因码下的不同字段各有一行：`vdecprobe -iep2reject` 的日志里有四行拒绝，依次是 `entry.cfg_regs`（`reg 0x17c`，`value 0xffffffff`）、`entry.config0_reset`（`reg 0x4`，`value 0x210303`）、`format 1537 != 0x600 (IEP2); field header.format, value 0x601` 与 `iova 0x8200000 in reservation`。
4. 0 字节命令缓冲的提交（`vdecprobe -empty`）在 dxgkrnl 一侧受理、不下发，日志没有 `vdec: submit` 行；命令缓冲非 0、写表为 0 条的提交按原因码 4 拒绝，日志有 `count 0: the write table is empty but the command buffer is not` 一行。

没有可见画面：`vdecprobe` 不开窗口。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-07 | 30.0.1107.353 | 没有测到：解码探针的提交到不了驱动，日志没有 `vdec: submit`，`video_jobs` 的 `submit` 为 0。节点 1 的上下文能建成 |
| 2026-11-25 | 30.0.1125.1200 | 视频开关打开后 `vdecprobe -iep2reject` 满足：四项 `PASS`（`pass=4 fail=0`）；内核日志有 `entry.cfg_regs`、`entry.config0_reset` 两个字段名的拒绝行，另有一行 `format 1537 != 0x600` |
| 2026-12-03 | 30.0.1203.1332 | 整表齐备一步与 0 条写表的拒绝（第 4 条）：解码一侧满足（适配器类键 `VideoDecodeH264` = 1）：`d3d12probe -vaux` `pass=12 fail=0`，`vdecprobe -reject` `pass=20 fail=0`，十三张拒绝表按原定的原因码 0～11 拒绝，内核日志没有 `entry.full_table` 与 `count 0: the write table is empty`。编码一侧（`Parameters` 键 `VideoEnable`、`VideoEnc` = 1）：`vencprobe -reject -h264e` `pass=44 fail=0`，单元 3 的拒绝组 21 项按原定原因拒绝，编码组 23 项通过；`d3d12probe -venc` 期间 `video_jobs_enc` `submit 504, ok 504, reject 0`；两者内核日志都没有 `entry.full_table`。单元 6（JPEG 编码）没开 `VideoJpege`，没有读数 |
| 2026-12-05 | 30.0.1205.146 | AV1 地址表补的 pp2、pp3 四个输出基址：VDPU981 解码（`vdecprobe` 的 AV1 直接提交 `RESULT pass=48 fail=0 exit=0`、D3D11 解码与 Edge 播放四段片源各 310 个作业）没有一行拒绝，每段 `video_jobs_av1` 的 `reject +0`、`fault +0` |

上一节第 1～3 条的完整读数尚未上板，待执行对应步骤。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/video_wtab.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |

- `code` 只写 [README.md](README.md)"代码位置"表的第一行 `driver/video_wtab.h`：各单元的可写表、地址表、单元描述与唯一一份核对 `RkgVidValidSubmit` 都在这里，用户态的写表库包含同一个头。校验的调用点在 `driver/vdec.c`（归[作业执行与完成](../jobs/README.md)，`VID-ENG-JOB`），预留区的取得在 `driver/render.h`，计数器在 `driver/video.h`，这三个文件由多个模块共用，不写进来。
- `unit` 运行整份核心主机自测，"单元测试"一表的四组（`VID-ENG-VALID`、`VID-ENG-VALID venc`、`VID-ENG-VALID reject line limit key (cause, field)`、`VID-ENG-VALID wtab`）是其中几节；别的节失败时这一项同样不通过。本机实跑一次约 42 秒，末行 `SELFTEST-CORE: PASS`。
- 本模块没有判据文件（`board-checks.psd1`）："开发板测试"一节的四条（`vdecprobe -reject`、`-iep2reject`、`-empty` 与 0 条写表）都还没有本模块的切片，本表因此没有 `切片` 行。
