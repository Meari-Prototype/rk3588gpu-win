# 画面回读的测试

本文件写主机单测、开发板判据与验证记录。模块的做法见 [design.md](design.md)。

## 主机单测

| 项 | 内容 |
|---|---|
| 组名 | `DSP-SCAN-WB-PLAN` |
| 源文件 | `test/disp/test_wb.c`（随 `hosttest_disp.exe` 与 `hosttest_wb.exe` 各运行一次）；实现是 `driver/dispout_calc.c` |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 通过时的末行 | `SELFTEST-DISP: PASS` |
| 本组的小计行 | `hosttest_wb: 103 ok, 0 FAIL, exit 0`（`DSP-SCAN-WB plan` 28 项、`DSP-SCAN-WB arm writes` 16 项、`DSP-SCAN-WB latch and gating` 15 项、`DSP-SCAN-WB commit and order (vendor)` 15 项、`DSP-SCAN-WB run sequence` 20 项、`DSP-SCAN-WB judge and budget` 9 项） |

单测把驱动同一份纯函数编进 x64 用户态程序，逐条打印 `ok` 或 `FAIL`。覆盖范围：

| 输入 | 期望 | 来源 |
|---|---|---|
| VP2，3840×2160，厂商读法 | 输出 1920×1080、行距 7680、字节数 8,294,400；x 缩放 1、丢行 1；因子 8194；`WB_XSPD_FACTOR` 0x200201E0；`WB_CTRL0` 0x70680181 | 开发板实测 Pixio 的时序；因子与写值由厂商公式计算 |
| VP2，3840×2160，TRM 读法 | 同上，只有 `WB_CTRL0` 为 0x70680101 | [design.md 的设计选择](design.md#设计选择) |
| VP1，1920×1080，厂商读法 | 输出 1920×1080；不缩放、不丢行；因子 0；`WB_XSPD_FACTOR` 0x000001E0；`WB_CTRL0` 0x70680001 | 开发板实测 Linkr 的时序 |
| VP1，1920×1080，TRM 读法 | `WB_CTRL0` 0x70680081，其余同上 | 同上 |
| VP1，1920×1080，校准 | 输出 960×1080、字节数 4,147,200；因子 8196；bit7 为 1 | [design.md](design.md#校准结论) |
| VP2，3840×2160，校准 | 拒绝，原因 `CALIB_WIDE` | 同上 |
| 2560×1440 | 1920×720，丢行；因子 5462 | 厂商的宽度对齐与丢行规则 |
| 1280×720 | 1280×720，不缩放、不丢行；因子 0 | 同上 |
| 1366×768 | 宽度取 16 的倍数得 1360；因子 4114 | 同上 |
| 4096×2160 | 1920×1080；因子 8740 | 同上 |
| 4096×2200 | 拒绝，原因 `SIZE`（丢行后仍大于 1080） | 厂商的 `max_output` |
| 源宽 8、源高 0 | 拒绝，原因 `SIZE` | 宽或高为 0 不能取帧 |
| 视频端口 4 | 拒绝，原因 `BAD_PORT` | 端口号只有 0～1（`RKG_DISP_PORT_COUNT` = 2，`RkgDispCalcWbArg` 对 ≥2 返回 `BAD_PORT`） |
| 极性未校准 | 拒绝，原因 `POLARITY`，1:1 时同样拒绝 | [design.md](design.md#缩放因子与写值) |
| 出参为空 | 拒绝，原因 `BAD_ARG` | 纯函数的入参核对 |
| `LUT_PORT_SEL` 0x80003000，VP2 | 0x80003200，bit31 与 `[13:12]` 不变 | `LUT_PORT_SEL` 的位表 |
| `LUT_PORT_SEL` 0xFFFFFFFF，VP0 | 0xFFFFFCFF | 同上 |
| 尾部：全哨兵、全写、写一半、0 个字 | 厂商读法、TRM 读法、两种都不是、两种都不是 | [design.md](design.md#校准结论) |
| 尾段（校准）：期望 4,147,200、终点 8,294,400（源宽 × 输出高 × 4） | 区间从 4,147,200 起、长 4,147,200（1,036,800 字）；全哨兵 → 厂商读法，全写 → TRM 读法 | 校准请求的半宽帧与整帧 |
| 1080p 一帧之后：期望 8,294,400、终点 8,388,608 | 区间从 8,294,400 起、长 94,208（23,552 字），即 CbCr 停放处 | 取帧缓冲 8 MiB |
| 尾段（常规取帧）：终点是停放处的起点 8,294,400 | 1080p 帧没有尾段；1360×768 核 4,116,480 字节 | [design.md](design.md#校准结论) |
| 装填写表：VP2 1920×1080 校准，`LUT_PORT_SEL` 0x80003000、`VAR_FREQ_CTRL` 0x1 | 7 笔整字写；`WB_CBR_MST` = 0x00FE9000（已映射、在最大一帧之后、不在保护区 `[0, 4 MiB)`）；两个地址在 `WB_CTRL0` 之前，提交值 0x4004C004（bit14 加 VP2 提交位）最后；打开时 `WB_CTRL0` 0x70680081、`VAR_FREQ_CTRL` 0x9 | 开发板实测 `last iova 0x00000000 (write access)` |
| 预装填（`Enable` = 0） | 同样的寄存器与次序、同样的两个地址；`WB_CTRL0` 0x70680080（bit0 清）、`VAR_FREQ_CTRL` 保持 0x1 | 同上 |
| 装填写表：计划为空、写表为空、容量少一笔、提交写法不认识 | 0 笔 | 入参核对 |
| 提交值：VP0～VP3 × `PORT` / `PORT_SYS` | VP2 0x4004C004 / 0x4044C044，其余口同一规则；含厂商的 0x00048004 与 0x4000C000；`PORT_SYS` 带端口位，不是厂商保留面的 0x4040C040；两个口的端口表 `CfgDone` 加 0x4000C000 即 `PORT`；VP4 与不认识的写法回 0 | [platform.md](platform.md#提交与生效)，开发板 30.0.1207.1129/1243 只写 0x4000C000 时地址不生效 |
| 写序（Pixio 3840×2160）：预装填 `PORT`、打开 `PORT_SYS` | `LUT_PORT_SEL`、`WB_YRGB_MST`、`WB_CBR_MST`、`WB_XSPD_FACTOR`、`WB_CTRL0`、`VAR_FREQ_CTRL`、`CFG_DONE`（厂商 `vop2_wb_commit` 之后 `vop2_cfg_done`） | 同上 |
| 关闭写表 | `WB_CTRL0` 清 bit0、`VAR_FREQ_CTRL` bit3 换回原值（其余位取当前值）、只写 0x4000C000（厂商 `vop2_wb_disable`）；入参为空或容量不够时 0 笔 | 同上 |
| 核对：两个地址、因子与 `WB_CTRL0` 的 `[9:1]` | 开发板 1243 的读数（0/0/0x68600000）不通过；只装上一个地址、bit7 或因子没装上都不通过；AXI id 仍是上电值 0xC/0xD 而 `[9:1]` 相同时通过 | 同上 |
| 尾段：期望越过终点、不是 4 的倍数、出参为空 | 拒绝 | 入参核对 |
| 取帧序列（`RkgDispCalcWbRun`，假寄存器：四个写回寄存器分影子与生效，帧开始按装载行为取走提交位）：开发板 1243 的行为（只装 bit0） | `NOT_LATCHED`、停在 `WRITE`；没有带 bit0 的 `WB_CTRL0`、没有 `wb_dma_finish_and_en`，写回一帧都没写；门控、`LUT_PORT_SEL`、`VAR_FREQ_CTRL` bit3 复原 | [design.md](design.md#流程) 第 5 步 |
| 取帧序列：只认 sys 位的硬件，缺省开关与 `RKG_DISP_WB_RUN_TRY_SYS` | 缺省只试一次、不写 sys 位，`NOT_LATCHED`；开关打开时第二次 0x4044C044 装上 | [platform.md](platform.md#提交与生效) |
| 取帧序列：正常一次、打开不生效、打开晚一帧 | 正常时三张表各在第一个帧开始生效、写一帧、关闭在打开之后；打开不生效按 `NOT_LATCHED`（`WAIT_ON`）写关闭表并复原；晚一帧时在第二个帧开始看到使能，之后才关闭，至少写一帧 | 第 6、7 步 |
| 取帧序列：预装填超时、打开后超时、关闭时主预算用完（失败收尾等到或等不到）、关闭不生效 | 超时都写关闭表；写回读到已关才把 `LUT_PORT_SEL` 写回原值，仍开着时留在 VP2、不改走；门控与 `VAR_FREQ_CTRL` bit3 照样复原；关闭不生效按 `NOT_LATCHED`（`WAIT_OFF`） | 第 7、9 步 |
| 取帧序列：钩子、计划或结果为空，空计划 | `BAD_ARG`，一笔寄存器都不写 | 入参核对 |
| 判定（`RkgDispCalcWbJudge`）：帧区全是哨兵（校准与取帧） | `NO_WRITE`，极性不记；帧区被写时尾段全哨兵记厂商读法、全写记 TRM；尾段写一部分 `CALIB_BAD`、新置起位 `FIFO_FULL`，都不记极性；取帧尾段被写 `TAIL_DIRTY` | 第 10 步 |
| 预算（`RkgDispCalcWbBudget`） | 缺省 6 次等待、开关打开 8 次；60 Hz 与 15.625 ms 时 387.5 ms；144 Hz、240 Hz 至少 2 倍的 6 个睡眠粒度 | [design.md](design.md#帧开始) |
| 每个拒绝码 | 固定英文名与 `unknown` | [design.md 的原因码表](design.md#拒绝原因码) |
| `vop_mmu` 自管区间：`0x00800000` + 8 MiB、`0x00FFF000` + 4 KiB、整段 + 4 KiB | `SELF_WB`、`SELF_WB`、`SELF_NONE` | [显存管理的自管区间表](../../../kmd/memory/scanout-segment/design.md#规划) |

`vop_mmu` 的区间用例在 `test/core/test_mem.c` 的 `TestVopMmuSelf` 一节，随 `test/run.ps1 -Only uapi,core` 运行。

## 执行层的单测

| 项 | 内容 |
|---|---|
| 用例名 | `diag: 0xE10 disp wb` |
| 源文件 | `test/kshim/test_kmd_diag.c`；纯函数在 `driver/dispout_calc.c`，处理函数在 `driver/dispout_wb.c` |
| 命令 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_diag` |
| 通过时的末行 | `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)` |

覆盖：`Op` 0 与 5 回 `BAD_OP`、端口 2 与 3 回 `BAD_PORT`；前提按 D0 → 显示上下文 → 端口在出帧 → 有图层 → `vop_mmu` 就绪 → 极性已定的次序各失败一次；读出区间（缓冲末尾 8 字节可读、越界、非 4 对齐、0 字节、超过信封余量）；新增原因码各有一条固定英文名；0xE10 是管理级码，缺 `hDevice` 与缺管理员位分别拒绝，`DiagPhysAccess` 不在分发层判；入参短于 16 字节与出参容量小于 96 字节按处理函数的防御拒绝；没有显示上下文时 `DiagPhysAccess` 0 先拒绝、`Op` 非法先拒绝、取帧回 `NO_CONTEXT`、释放是无操作的成功；借一个只初始化 `Lock` 的假上下文核读出的 `READ_NONE`、`READ_RANGE`、`READ_SIZE`。写寄存器、等帧开始与尾段核对不进主机单测，归开发板判据。

## `capprobe -method wb` 的判读

写回取到的帧由 `capprobe` 的 `wb` 方式判读（`mesa/tests/capprobe/cap_wb.h` 与 `cap_wb.c`）。判读规则与每个数值的出处：

| 项 | 门槛 | 出处 |
|---|---|---|
| 场景画面 | 底色与方块色的容差、`app` 的 90% 底色占比、方块像素与外接框边长全部沿用 `cap_judge_frame` | `mesa/tests/capprobe/cap_judge.h` 的文件头；`docs/testing/board/graphics-probes/README.md` 的 capprobe 一节 |
| 逐行 | 方块外接框内每一行的方块色像素不少于该行宽度的 90% | 与 `app` 的底色占比同一比例（`cap_judge.h` 的 `CAP_APP_BG_FRAC`），用来查色度错行 |
| 居中 | 方块中心的横、纵坐标与判读区域中心的横、纵坐标各不超过 2 像素 | 1/2 双线性取样与隔行丢行的位置余量 `[推断]`；本方式唯一新增的数值门槛 |
| 连拍 | 存在相邻两帧横坐标不同、所有横坐标变化沿同一方向、最后两帧的横、纵坐标都相同，最后两帧的横、纵坐标各居中 | 同"居中"；画面见 `-mpoyuv` 的时间线（移动 3 s、静止 15 s） |
| HDR10 五级 | 底色 76.5、四块 129.6、147.6、166.5、177.5（8 位），每通道容差 4 | 10 位 PQ 码 307、520、592、668、712 由 `d3d11probe.c` 的 `hdr10_pq_code` 对 10/100/200/400/600 cd/m² 取整；8 位值按 10 位码 × 255 / 1023 算；容差 4 见 `cap_judge.h` |
| HDR10 底色 | 底色像素占（判读区域减去四个外接框）的 90% 以上 | `cap_judge.h` 的 `CAP_APP_BG_FRAC` |
| HDR10 方块 | 边长在 200 × 输出/桌面比例的 5/6～7/6，像素数在外接框面积的 0.5～1.5 倍；四块从左到右亮度递增 | 方块 200×200 与 40 的间隔取 `d3d11probe -hdr10` 的画面；5/6～7/6 与 0.5～1.5 是把 `cap_judge.h` 对 48 像素方块的门槛（40～56 边长、1152～3456 像素）按同一比例放大 |
| 原因码 | 开关、未点亮、未就绪判 `SKIP`；超时、FIFO 满、尾段被写、两种极性都不是判 `FAIL` | `cap_wb.h` 的 `CAP_WB_WHY_*`；原因名与驱动 `RkgDispCalcWbWhyName` 相同 |

区域换算先减显示器原点，再按"写回输出尺寸 / 显示器桌面尺寸"两个比例换到写回坐标，起边向上取整、终边向下取整。显示器到端口由 `QueryDisplayConfig` 的活动路径给出：目标号即端口号（`driver/dispout_calc.h` 的 `RKG_DISP_SRC_COUNT` 与 `RKG_DISP_TGT_COUNT`）。

## 开发板判据

画面回读由三个显示切片使用，判据各写在自己的 `board-checks.psd1` 里，调用方式都是
`capture-check.ps1 -Scene <场景> -Method wb -NonPrimary`：

| 切片 | 场景与显示 | 判什么 | 判据与出处 |
|---|---|---|---|
| `DSP-CLR-DEEP:wb-hdr1080` | `hdr10`，Pixio 1920×1080 打开 HDR | 写回取帧的画面；该口 10 位线路、AVI 与 DRM 信息帧、`r2y=0`、`pkt_en` 两种信息帧在发 | [输出位深与抖动](../../../display/color/deep-color/testing.md)的“HDR 的画面回读”一节 |
| `DSP-HDR-HDR10:wb-hdr4k` | `hdr10`，Pixio 3840×2160 打开 HDR | 同上，线路按 4K60 的 8 位判；`gpudiag vop2` 的读数只记录 | [HDR10 信令](../../../display/hdr/hdr10-signaling/testing.md)的“4K HDR 的画面回读”一节 |
| `DSP-MPO-YUV:wb-nv12` | `mpoyuv`，Pixio 上的 NV12 探针 | 连拍 12 帧判“先动后停”与方块居中；内核日志的 `flip3` 行判 y2r 与 csc | [YUV 平面](../../../display/mpo/yuv-planes/testing.md)的第 5 步 |

三个切片按能力（`advcolor.ps1` 的 `color2` 行 `hdrSupported=1`）与主屏认 Pixio，不假定接法；判读规则与门槛见上一节。

取帧本身不画东西；切片的前提与画面按 [显示安全规则](../../../testing/display-safety.md) 核对，都不闪烁。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号>:<切片名>` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_wb.c`、`gpu-win:driver/dispout_wb.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `kshim` | L2 | `pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_diag` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `wb-hdr1080` | 切片 | `DSP-CLR-DEEP:wb-hdr1080` | — |
| `wb-hdr4k` | 切片 | `DSP-HDR-HDR10:wb-hdr4k` | — |
| `wb-nv12` | 切片 | `DSP-MPO-YUV:wb-nv12` | — |

- `源码` 只写执行层与 Escape 0xE10 的 `driver/dispout_wb.c`，和文件头写明归本模块的 `driver/dispout_wb.h`（计划与尾段结构、极性码、校准结论码与拒绝原因码）。纯函数的实现在各显示模块共用的 `driver/dispout_calc.c`，寄存器位在共用头 `driver/dispout_regs.h`，取帧缓冲的固定 IOVA 在 `driver/vopmmu.h`，0xE10 的分发与码表在 `driver/escape.c` 与 `driver/rk3588gpu_wddm.h`，画面判读在 `mesa/tests/capprobe/cap_wb.c`：都归别的模块，写进来之后它们一改就让本模块的读数变旧。纯函数由 `unit` 判，0xE10 的前提与读出由 `kshim` 判。
- `unit` 运行 `hosttest_disp`、`hosttest_wb` 等几支，本模块的是 `hosttest_wb` 的 `DSP-SCAN-WB plan` 与 `DSP-SCAN-WB arm writes` 两组；别的组失败时这一项同样不通过。
- `kshim` 运行 `test_kmd_diag`，本模块的是 `diag: 0xE10 disp wb` 一组（见上文“执行层的单测”）；同一份用例另有注册表开关与 0x811 的组，它们失败时这一项同样不通过。
- 三个切片都运行 `capture-check.ps1 -Scene <场景> -Method wb -NonPrimary`，画面由 `capprobe` 经 0xE10 取帧判，结论行是 `CAPCHECK … verdict=PASS`；取帧行的原因码、尾段哨兵与欠载由 `capprobe` 判，内核日志要干净。三片合起来覆盖写回的三种几何：1920×1080 不缩放（`wb-hdr1080`），3840×2160 横向缩一半、隔行丢行（`wb-hdr4k`，x 缩放位的极性由校准请求判出），以及叠加 NV12 平面时每秒一帧连拍 12 帧（`wb-nv12`）。切片按能力与主屏认 Pixio，不插拔、不看屏，都不带 `Attended`。
- 本模块没有自己的切片：取帧本身不画东西，要有场景程序在屏上，借这三片的场景比另起一片少一次换模式与开关 HDR。三片的其余判据（线路位深、AVI 与 DRM 信息帧、`flip3` 行的窗口、`y2r` 与 `csc`）归[输出位深与抖动](../../color/deep-color/README.md)、[HDR10 信令](../../hdr/hdr10-signaling/README.md)与[YUV 平面](../../mpo/yuv-planes/README.md)，它们转红时本表同样转红。

## 验证记录

暂无上板记录。
