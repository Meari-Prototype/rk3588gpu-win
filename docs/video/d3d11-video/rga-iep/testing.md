# RGA 与 IEP 视频处理的测试

上级：[RGA 与 IEP 视频处理](README.md)。

本文件写 RGA3 写表库的主机单测、向量数据的来源，以及 RGA3 与 IEP2 的内核一侧写表描述与厂商实现的离线对照。库是纯函数：不分配内存、不写日志、不访问设备，也不绘制任何内容，因此没有可见画面的测试。

## 单元测试

五个单测在 x64 上编入，suite 是 `rkrga3`，只在开着 `with_tests` 时登记。构建与运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录>
```

| 目标（构建目录的 `src\rockchip\rga3\`） | 覆盖内容 | 末行 |
|---|---|---|
| `rga3_format_test` | 格式表五项的两侧四个寄存器字段与每像素字节数、平面数、alpha；DXGI 的十一个取值；表面核对的格式、行距、亮度地址与色度地址；原因码的短词 | `rga3_format: all passed` |
| `rga3_table_test` | 48 条写表的头、偏移升序、值原样、地址标志只在不带地址值时清；本地整表核对通过；`0x1BC` 写 1 时回 `table` 与 `entry.reserved_1bc` | `rga3_table: all passed` |
| `rga3_win_test` | 朝向的 16 种组合；19 对源长与目标长的系数、两个模式位与倍数界；J1～J7 的窗口 0 与 J6 的窗口 1 的 12 个寄存器；一层请求的六个拒绝 | `rga3_win: all passed` |
| `rga3_ovlp_test` | 12 组色彩转换的 Y2R、R2Y 与模式；八份请求的叠加段 8 个寄存器；输出 alpha 与各层 alpha 的拒绝 | `rga3_ovlp: all passed` |
| `rga3_build_test` | J1～J7 经 `rga3_build` 的 48 条逐条与向量数据相同；26 个核对用例的原因短词与字段名；同一请求两次写表逐字节相同；层数 0 与 3；拒绝时出参的表全 0；第 1 层的目标矩形越出输出矩形 | `rga3_build: all passed` |

- 失败时逐条打印 `FAIL 文件:行: 说明`，末行是 `rga3_<名>: <n> failed`，返回 1。
- 期望值都取自参考脚本的输出，不由被测代码重新计算。参考脚本不在仓库里，它的输出被生成为向量数据头（见下一节）。
- 第 1 层的目标矩形越界一项不在参考脚本的 26 个用例里，期望值由[设计](design.md)的"窗口"一节推出，用例的注释写明来源。
- 单测不连设备。写表在开发板上的提交与启动由前端分流一包的探针覆盖。

IEP2 去隔行执行层（`VideoCoreDeint.cpp`）的主机单测在 x64 构建目录的 `d3d10umd_video_core_test` 里（`VideoCore_test.cpp`），平台调用换成记账的假表，不连设备：

- 建会话时 ROI 缓冲的清零映射必须带映射框，框为 `[0, 32640)` 一行一层。假的 `buffer_map` 收到空框时计数并回 NULL（panfrost 收到空框会直接读框的字段，开发板上是访问违例），用例核对空框次数为 0、框的四个值，以及这一次作业已经提交（`runs == 1`、`bob == 0`）。

内核一侧（[设计](design.md)"内核一侧：页错误中断与复位行"一节）的主机单测在 `test/hosttest_core.c`，运行 `pwsh -NoProfile -File test\run-core.ps1`，末行 `SELFTEST-CORE: PASS`：

| 节 | 用例 | 输入与期望 |
|---|---|---|
| `VID-PLAT-PWR iep2 chain` 第 3 条 | 上电链的写序 | 25 笔寄存器写加一笔标记，最后一笔是 `0x81C` ← `0x00000003`，在置"在运行"与 `INT_EN` ← `0x33` 之后；链尾 `INT_MASK` 读回 3 |
| 同上第 3b 条 | 屏蔽写入读回不符 | 那一笔写成 2：阶段 11，回退依次写 `INT_MASK` ← 0、`INT_EN` ← 0，再关闭分页；"在运行"为 0，两段引用回 0 |
| `VID-ENG-JOB iep2` 第 7 条 | 复位原因名 | IEP2 的错误位一档是 `unit error`；解码单元仍是 `decoder error`、编码核仍是 `encoder error`；其余原因与越界值三者同名 |
| `VID-ENG-NODE rga3` 末条 | RGA3 两核的复位原因名 | 错误位一档是 `unit error`（`RkgVidProcRstWhyName`）；其余原因与越界值与解码单元同名 |
| 同上第 8 条 | 复位行的原始故障位（`RkgVidRstRawFault`） | 开发板实测：超时复位之前 `raw 0x00000001/0xffffffff` → `0x1`；同一作业开始时 `raw 0x00000000/0xffffffff` → 0；`Pf` = 1 时 → 0；两组都未读到、只有非故障位、没有读数 → 0；`0x2`/`0x1` → `0x3` |

上电链体在 `driver/video_iep2_hw.c`，主机单测不链接那个文件：第 3、3b 条是按链的次序调同一组纯函数与步骤表的模拟，真实次序由单文件编译与下面的开发板判据核对。

开发板判据：缺省状态下（`Parameters\VideoEnable`、`VideoIep` 缺省均为 1，按需上电）第一次使用 IEP2 时上电链有一行 `iep2-irq-mask-on iep2 0x81c <= 0x00000003`；`vdecprobe.exe -iep2fault` 之后 `IepFault`、`IepReset` 各加 1，内核日志有 `video: iep2 engine reset (` 一行，且这一行不是 `no page fault to report`；之后 `i1o1t` 通过，没有蓝屏。

## 向量数据

主机单测的数据在 `src/rockchip/rga3/rga3_vectors_data.h`，由 `rga3_vectors_import.py` 生成，不手工修改：

- 七张完整写表的每条偏移、标志与值，来自参考脚本第 6 节的 J1～J7。
- 26 个核对用例的原因短词与字段名，来自第 7 节。

重新生成：

```
python -I src/rockchip/rga3/rga3_vectors_import.py --input <参考脚本的输出文件> --output src/rockchip/rga3/rga3_vectors_data.h
```

- 脚本用 `python -I` 运行，只读输入文件、只写输出文件，不写临时文件。加 `--check` 只比较生成的内容与现有文件，相同返回 0。
- 生成的头文件里写明生成命令与输入文件的 SHA-256，重新生成后可以逐字节比较。
- 请求本身（七份请求与 26 个变体）写在 `rga3_build_test.c` 里，按参考脚本的顺序排列；单测逐项核对说明串，顺序错了会报出来。

## 与厂商实现的离线对照

对照台 `rga3_oracle.exe`（MSVC x64 用户态）在电脑上运行时从 `ext-src` 抽取厂商内核的 RGA3、IEP2 与 IOMMU 驱动、MPP 用户态的 IEP2 与 librga 的代码，原样编译，用厂商路径为每个任务生成寄存器值与写序，做两类比较：

- 内核一侧：驱动的写表描述（`driver/video_wtab.h` 的可写表、地址表与 `RkgVidValidSubmit`，`driver/video_rga3_calc.h`、`driver/video_iep2_calc.h` 的作业描述与常量）、作业写序和影子页表项（`driver/video_calc.h`）与厂商实现逐项比较。
- 写表取值：厂商路径生成的值与文档的公式或取值比较。RGA3 的 19 个单窗口任务对照[外部事实：RGA3](../../../external/rk3588-video/rga3.md)的字段公式；IEP2 的三个 I5O2 任务对照[参考](reference.md)第 13.2 节列出的取值，720×480 顶场先一例 19 个，底场先一例 1 个，1920×1080 一例 5 个。1280×720 的拷贝任务与两个 64×64 的 IEP2 模式另与 `vdecprobe` 的探针表逐个比较全部写值（RGA3 48 个，IEP2 60 个）。

RGA3 与 IEP2 的写表库（mesa 树的 `src/rockchip/rga3/rga3_build.c`、`src/rockchip/iep2/iep2_wtab.c`）不在对照台的范围内：对照台不编译也不运行它们，写表库的输出没有与厂商实现逐项比较，只经上述文档的公式与取值和厂商实现间接相关。RGA3 写表库自身的核对见上文"单元测试"一节。

参照代码不入库，抽取结果与来源文件的大小、SHA-256 写在 `test\out\rga3_oracle\gen\manifest.txt`。对照台不连设备，不绘制任何内容。

```
pwsh -NoProfile -File test\run-rga3-oracle.ps1 [-NoAsan] [-ExtSrc <目录>] [-KnownDiff [-Findings <文件>]]
```

- 缺省开 AddressSanitizer；`-NoAsan` 不开，产物放在 `test\out\rga3_oracle\build-noasan\`。`-ExtSrc` 缺省为仓库所在目录旁的 `ext-src`；抽取时缺文件或缺条目，逐条写出缺什么，退出码 1。
- 每项输出一行 `ok   <用例>: …` 或 `FAIL <用例>: …`，全部输出写在 `test\out\rga3_oracle\rga3_oracle.txt`。编译 0 警告且没有 `FAIL` 时，末行是 `SELFTEST-RGA3-ORACLE: PASS (<n> ok, 0 warnings)`。
- 已知与参照不一致而驱动未改的用例，是对照台用例表中 `Known` 一格非空的用例：
  - 缺省不比对这类用例，各输出一行 `SKIP <用例>: known driver difference <简述>`，计入 `SKIP`。
  - 加 `-KnownDiff` 时正常比对。逐项结果写进 `-Findings` 指定的文件，缺省为 `test\out\rga3_oracle\known-diff.txt`，不计入 `RESULT`。屏幕上每个用例输出一行 `KNOWN <用例>: …`，`RESULT` 之前另有一行 `known-diff: <k> case(s) compared …`。
  - 不加 `-KnownDiff` 而单独使用 `-Findings` 时，脚本以退出码 1 结束。
  - 现在没有这类用例。加不加 `-KnownDiff`，`ok` 条数与 `RESULT` 都相同；加时另有一行 `known-diff: 0 case(s) compared …`。

| 用例 | 覆盖内容 |
|---|---|
| `rga3.const` | 系统段偏移、中断位、作业常量、命令段范围、地址表，与厂商的宏一一对应；两核中断打开表写 `INT_EN` 的偏移与值；两核切换页目录的写序 |
| `rga3.<任务>`（20 个） | 拷贝、格式转换（含 YUV）、缩放、旋转与镜像等任务。每个任务由厂商路径生成 48 个命令值与从模式写序，核对：随 IOVA 变化的寄存器与驱动的地址表一致；`RkgVidValidSubmit` 接受这张表；`RkgVidJobStep` 的写序与厂商从模式逐笔相同；影子页表按厂商的两级下标走一遍，每个地址落到期望的物理页，表项等于厂商的编码；19 个单窗口任务的格式、朝向、缩放系数、色彩转换与行距的取值等于[外部事实：RGA3](../../../external/rk3588-video/rga3.md)，写到目的子矩形的两窗口任务仅比较叠加偏移。1280×720 的拷贝任务另与 `vdecprobe` 的拷贝表逐个比较 48 个值 |
| `iep2.const` | 寄存器偏移、`CONFIG0` 的复位与保护位、软复位位、中断位、作业结束与错误掩码；I1O1T 与 BYPASS 两种模式的 MPP 用户态取值与探针取值；中断打开表写 `INT_EN`；切换页目录的写序 |
| `iep2.<任务>`（5 个） | I5O2 的 720×480 顶场先与底场先、1920×1080，I1O1T 与 BYPASS 的 64×64。核对项与 `rga3.<任务>` 相同，三个 I5O2 任务的写表取值对照[参考](reference.md)第 13.2 节；厂商写的偏移除内核自管的三笔外都在驱动的可写表里，个数为 60；两个 64×64 的模式另与 `vdecprobe` 的 IEP2 表逐个比较 60 个值 |
| `mmu` | IOMMU 的寄存器偏移、命令码、中断位、`DTE_ADDR` 的读回掩码、强制复位的写值与表项位；一组物理地址的编码与反解等于厂商的 `rk_mk_pte_v2`、`rk_mk_dte_v2`；一组 IOVA 的两级下标等于厂商的 `rk_iova_dte_index`、`rk_iova_pte_index`；开发板实测的 `DTE_ADDR` 写值与读回 |

以下四处是本项目驱动与厂商实现的有意差异。对照台按差异本身核对，不跳过：

| 差异 | 厂商实现 | 本项目驱动 | 对照台的核对 |
|---|---|---|---|
| RGA3 的 `INT_EN` | 从模式每个作业先写一次 `INT_EN` ← `0x3F3FCEEF`（帧完成、命令行完成与错误位） `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/rga3/rga3_reg_info.c:2162-2167]` | 作业里不写；上电链与单元复位入口的中断打开表写同一个值 | `rga3.const` 核对两核中断打开表的偏移与值等于厂商值；`rga3.<任务>` 核对厂商这一笔等于上电值，其余写序逐笔相同 |
| IEP2 的 ROI 地址（`0x08C`） | 内核分配 ROI 缓冲，写它的地址 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:476]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:932-934]` | 由调用方给出，见[设计](design.md)"IEP2 写表"一节 | 把同一个地址交给厂商一侧，再比较寄存器镜像 |
| IEP2 的 `WORK_MODE`、`INT_EN`、`TIMEOUT_CFG` | `iep2_run` 在各配置函数之间穿插写这三笔 `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:394]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:465-466]` `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:626-630]` | 作业描述的三笔固定写先写，再写用户条目；取值见[参考](reference.md)第 13.3 节 | 比较启动时刻全部寄存器的镜像（每个偏移取最后一次写的值），二者相同；另核对两边都在屏障之后写 `FRM_START` ← 1 收尾 |
| 刷 TLB 的时刻 | `iep2_run` 每个作业在屏障之前刷 TLB `[参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:633]` | 作业开始切换页目录时写 `DTE_ADDR`，之后清整个 TLB | `rga3.const` 与 `iep2.const` 核对 RGA3 两核与 IEP2 的切换写序：`DTE_ADDR` 的值等于厂商 `rk_mk_dte_v2` 对目录物理地址的编码，清 TLB 的命令在它之后 |

## 开发板验证

判据文件是同目录的 `board-checks.psd1`，切片 `hw-route`。切片不写开关、不重启 GPU 设备，从缺省状态验证——`Parameters\VideoRga` 与 `Parameters\VideoIep` 按驱动缺省按需上电（基础 INF 写入 1，缺项同样按缺省开；写成 0 才关），适配器键分流开关 `VideoVpHw` 缺省不设（开）；硬件调度（`HwSch`，INF 缺省 1）不影响 RGA3、IEP2 的节点与上电。前提由切片的 `Preflight` 核对 GPU 设备状态与上述三项开关（任一项不是没写或 1 时判 `INVALID`）。依次运行：

1. `d3d12probe -vproc`（D3D12 一侧，读数与期望值见 [D3D12 视频处理的测试](../../d3d12-video/video-processor/testing.md)"开发板硬件对照（离屏）"一节）：末行 `RESULT pass=<N> fail=0 exit=0`；`vproc_deint_custom` 与 `vproc_deint_custom_order` 两项（IEP2 自定义去隔行）判 `PASS`；用户态驱动日志里队列拆除的合计行 `d3d12: video-hw totals queue=… rga3-segs=<a> iep2-runs=<b> iep2-reuse=<c> fallback=<d>` 中 `a`、`b` 不为 0，`d` 为 0；没有 `d3d12: video-hw rga3 run rejected` 行；内核日志没有错误行。
2. `vdecprobe -d3d11vp`（D3D11 一侧的同一组处理）：末行 `fail=0`，内核日志没有错误行。

两个探针都离屏处理，屏幕上不绘制任何内容。

## 验证记录

| 日期 | 驱动包 | 项目 | 结论 |
|---|---|---|---|
| 2026-12-05 | 30.0.1205.615 | 切片 `hw-route` | 通过：`d3d12probe -vproc` 与 `vdecprobe -d3d11vp` 都是 `fail=0`，判据 17 项全过。`vp_deint_adaptive_order` 两帧输出的亮块中心是 `x=63`、`x=71`（期望 64±2、72±2），同一开关下连跑三次读数相同 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-D11V-RGA:hw-route`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/rga3/`、`!mesa:src/rockchip/rga3/*_test.c`、`!mesa:src/rockchip/rga3/*_data.h`、`!mesa:src/rockchip/rga3/*.py`、`mesa:src/rockchip/iep2/`、`!mesa:src/rockchip/iep2/*_test.c`、`mesa:src/rockchip/vcore/vcore_rga3_route.c`、`mesa:src/rockchip/vcore/vcore_rga3_route.h`、`mesa:src/rockchip/vcore/VideoRga3Route.h`、`mesa:src/gallium/frontends/d3d10umd/video/VideoCoreVpHw.*`、`mesa:src/gallium/frontends/d3d10umd/video/VideoCoreDeint.*`、`gpu-win:driver/video_rga3_calc.h`、`gpu-win:driver/video_rga3_hw.c`、`gpu-win:driver/video_iep2_calc.h`、`gpu-win:driver/video_iep2_hw.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkrga3,rkiep2` | `^meson test 退出码 0（` |
| `unit-route` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkvcore,d3d10umd-video` | `^meson test 退出码 0（` |
| `oracle` | L2 | `pwsh -NoProfile -File test\run-rga3-oracle.ps1` | `^SELFTEST-RGA3-ORACLE: PASS \([0-9]+ ok, 0 warnings\)$` |
| `unit-kmd` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `hw-route` | 切片 | `VID-D11V-RGA:hw-route` | — |

- `code` 的 mesa 一侧取 [design.md](design.md) 各节写明的本模块文件：RGA3 写表库 `src/rockchip/rga3/` 与 IEP2 写表库和会话 `src/rockchip/iep2/`（不含单测、向量数据头与生成脚本）、分流判定 `vcore_rga3_route.*` 与它的 C++ 换算头 `VideoRga3Route.h`、D3D11 与 D3D9 共用的两个执行层 `VideoCoreVpHw.*`（RGA3）与 `VideoCoreDeint.*`（IEP2）。公共层的 `vcore_c.h`、`VideoProcessorState.h`（去隔行的判定 `ResolveDeinterlaceHw` 在这里）、D3D9 两个入口所在的 `D3D9VideoProcess.cpp` 与 D3D12 一侧的 `d3d12_vp_iep2.c`、`d3d12_vp_hw.c` 归别的模块，不写进来。
- `code` 的内核一侧写 RGA3 两核与 IEP2 各自的纯逻辑头与执行体（`video_rga3_calc.h`、`video_rga3_hw.c`、`video_iep2_calc.h`、`video_iep2_hw.c`）：判据文件的 `Paths` 同样列了两个纯逻辑头。这四个文件里的上下电链与复位入口在[电源域与时钟](../../platform/power-clock/design.md)与[复位](../../platform/reset/design.md)两个模块的设计里写，那两个模块改动它们时本模块的读数同样变旧。写表核对 `driver/video_wtab.h` 归[作业校验](../../engine/validation/README.md)（`VID-ENG-VALID`），作业写序与影子页表项所在的 `driver/video_calc.h` 是各视频模块共用的纯计算头，都不写进来。
- `unit` 运行"单元测试"一节的五个 `rkrga3` 单测与 `rkiep2` 两个单测（`rkiep2_wtab`、`rkiep2_session`）；`unit-route` 运行 `rkvcore` 套件（含分流判定的 `rkvcore_rga3_route` 与 `d3d10umd_video_rga3_route`）与 `d3d10umd-video` 套件（含 IEP2 执行层的 `d3d10umd_video_core`）。两个套件还有公共层与别的视频模块的单测，那些失败时 `unit-route` 同样不通过。两项都要 mesa 的 x64 构建，未在本机实跑；末行取 `mesa/build.ps1` 的 `meson test 退出码 <rc>（明细：…）`。
- `oracle` 是"与厂商实现的离线对照"一节的对照台，从仓库旁的 `ext-src` 抽取厂商代码编译后逐项比较，缺省开 AddressSanitizer。本机实跑一次约 34 秒，末行 `SELFTEST-RGA3-ORACLE: PASS (1036 ok, 0 warnings)`。
- `unit-kmd` 运行整份核心主机自测，"单元测试"一节内核一侧的 `VID-PLAT-PWR iep2 chain`、`VID-ENG-JOB iep2`、`VID-ENG-NODE rga3` 几条是其中几节；别的节失败时这一项同样不通过。本机实跑一次约 42 秒，末行 `SELFTEST-CORE: PASS`。
- `hw-route` 判"开发板验证"一节的两步（`d3d12probe -vproc` 与 `vdecprobe -d3d11vp`）：不写开关、不重启，按缺省状态验证（`VideoRga` 与 `VideoIep` 按驱动缺省按需上电，适配器键 `VideoVpHw` 缺省不设）；前提由切片的 `Preflight` 读这三项判；两个探针都离屏处理，没有可见画面、不需要有人在场。
