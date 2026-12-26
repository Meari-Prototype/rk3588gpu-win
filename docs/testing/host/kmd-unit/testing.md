# 判定与覆盖

- 文档号：`TST-HOST-KMD`。

本文件写各测试程序与单文件编译的判定行、各组覆盖的模块，以及新增用例的写法。命令见 [README](README.md)。

## 判定行

| 程序 | 判定 | 依据 |
|---|---|---|
| `run.ps1` | 末行 `SELFTEST: PASS`，退出码 0；子支非 0 或比对有差异时输出 `SELFTEST: FAIL`，退出码 1 | `test/run.ps1` |
| `hosttest.exe` | 末行 `RESULT: PASS`；退出码 = 失败条数 | `test/hosttest.c` 的 `main` |
| `hosttest1.exe` | `hosttest1: <N> checks, <M> failed` 之后是 `RESULT: PASS`；退出码 = 失败条数 | `test/hosttest1.c` 的 `main` |
| `run-core.ps1` | 末行 `SELFTEST-CORE: PASS`，退出码 0；程序退出码非 0、有 `FAIL` 行或没有 `RESULT: PASS` 时末行 `SELFTEST-CORE: FAIL`，退出码 1 | `test/run-core.ps1` |
| `hosttest_core.exe` | `=== summary` 下每节 `<N> passed, 0 failed`，末行 `RESULT: PASS`；退出码 = 失败条数 | `test/hosttest_core.c` 的 `main` |
| `run-kshim.ps1` | 末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`，退出码 0；有跳过的已知缺陷用例时括号内最后加 `, <j> known-defect case(s) skipped`（缺省运行现在为 1）；失败时末行 `SELFTEST-KSHIM: FAIL (<n> ok, <m> FAIL, <w> warnings)`，退出码 1 | `test/run-kshim.ps1` |
| `test_kshim_self.exe` | 不带参数时 `test_kshim_self: <n> ok, <m> FAIL` 之后是 `RESULT: PASS`；死亡用例按 `--list-death` 的表另行判定，见 [README](README.md#本机内核垫片测试) | `test/kshim/test_kshim_self.c` 的 `main` |
| `test_kmd_*.exe` | `<程序>: <n> ok, <m> FAIL` 之后是 `RESULT: PASS`，退出码 0；有失败时退出码 1，kshim 违例退出码 70，ASan 报错退出码 1 | `test/kshim/kmd_stub.c` 的 `KmdFinish` |
| `run-rga3-oracle.ps1` | 末行 `SELFTEST-RGA3-ORACLE: PASS (<n> ok, 0 warnings)`，退出码 0；参照抽取失败、编译有 warning 或 error、程序退出码非 0、有 `FAIL` 行或没有以 `RESULT: PASS` 开头的行时，末行 `SELFTEST-RGA3-ORACLE: FAIL (<原因>)`，退出码 1 | `test/run-rga3-oracle.ps1` |
| `rga3_oracle.exe` | 末行 `RESULT: PASS (<n> ok, 0 FAIL, <s> SKIP)`；有 `FAIL` 时退出码 1，参数错误时退出码 2 | `test/rga3_oracle/rga3_oracle.c` 的 `main` |
| `extract_ref.py` | 成功时一行 `extract: ok (<k> files from <m> sources, <r> rewritten) -> <目录>`，退出码 0；缺目录、文件或条目时逐条 `MISSING …`，退出码 2 | `test/rga3_oracle/extract_ref.py` 的 `main` |
| `compile-kernel-one.ps1` | 每个文件一行 `ok <文件> (0 warnings)`，末行 `RESULT: OK (<N> file(s), /kernel ARM64 /W4 /WX)`，退出码 0 | `test/compile-kernel-one.ps1` |

- 编译也算判定：选项含 `/W4 /WX`，出现 warning 或 error 行就失败。各脚本的编译段都这样判。
- `run-core.ps1`、`run-kshim.ps1`、`run-rga3-oracle.ps1` 缺省开 AddressSanitizer：越界、释放后使用等内存错误由 ASan 写出报告，程序以非 0 退出，判失败。报告与程序输出写在同一个文件里（`hosttest_core.txt`、`test\out\kshim\<程序>.txt`、`rga3_oracle.txt`）。
- `hosttest` 的比对分两层：两份解析输出逐行比，再对每个 IFACE 段逐个字段比，`compare.txt` 末行是 `TOTAL differences: 0`。
- `hosttest.exe` 的用法错、读文件失败、写输出失败分别返回 100、101、102。
- `run.ps1` 把子支的小计拼成 `stage 1 ...` 三行，再判退出码。给 `-Only` 时只写、只判选中的组。

## 产物

| 路径 | 写它的程序 |
|---|---|
| `test\out\hosttest.txt` | `run.ps1` 保存的 `hosttest.exe` 全部输出 |
| `test\out\hosttest-pt.txt`、`hosttest-fwparse.txt` | `hosttest.exe` |
| `test\out\fwparse-py.txt` | `tools\fwparse.py` |
| `test\out\compare.txt` | `run.ps1` |
| `test\out\hosttest1.txt` | `run.ps1` 保存的 `hosttest1.exe` 输出 |
| `test\out\core\hosttest_core.txt` | `run-core.ps1` |
| `test\out\core\build\cl.log`（`-NoAsan` 时 `build-noasan\cl.log`） | `run-core.ps1`：cl 命令行、是否开 ASan、退出码与编译输出 |
| `test\out\kshim\` 下的 `build\`、`<程序>.txt`、`death\` | `run-kshim.ps1`；`-NoAsan` 时在 `test\out\kshim\noasan\` 下 |
| `test\out\rga3_oracle\gen\` | `extract_ref.py`：抽取的参照头文件与 `manifest.txt` |
| `test\out\rga3_oracle\build\`（`-NoAsan` 时 `build-noasan\`）、`rga3_oracle.txt` | `run-rga3-oracle.ps1` |

## 覆盖

### hosttest

编译 `test\hosttest.c`、`driver\csffw.c`、`driver\mcupt.c`。头文件里的 `C_ASSERT` 在编译时核对控制块偏移、IOCTL 值等契约。

| 段 | 覆盖什么 | 测试结论 |
|---|---|---|
| `== CsfFwParse` | 用本板镜像逐 entry、逐段打印；坏魔数、截断、不支持的 flags、共享段缺 SHARED、段重叠五条拒绝 | [固件读取与解析](../../../kmd/firmware/loading/testing.md) |
| `== CsfFwParse edge cases` | 文件头与 entry 的长度、对齐与类型；段字段；`CACHE_MODE` 四个取值；空段；build info 的忽略与拒绝 | [固件读取与解析](../../../kmd/firmware/loading/testing.md) |
| `== page tables on a simulated pool` | 两个物理基址上建 AS0 四级页表，逐页反查 PA 与属性模板；未映射地址不翻译；重复映射返回 `MCUPT_E_BUSY` | [固件地址空间](../../../kmd/firmware/address-space/testing.md) |
| `== shared section` | 共享段控制区的 version、输入输出 VA、组数、组步长与 stream 参数 | [MCU 启动与全局接口](../../../kmd/firmware/mcu-boot/testing.md) |
| `== interface constants` | 超时换算、全局请求位、属性模板、`CsfNcCopy` 与 `CsfNcZero` 的尾部读写 | [MCU 启动与全局接口](../../../kmd/firmware/mcu-boot/testing.md) |
| `== McuPt edge cases` | 根表与映射的入口检查、四级索引位、顶端地址 | [固件地址空间](../../../kmd/firmware/address-space/testing.md) |
| `== McuPtSetPte / McuPtClearPte` | 内核窗口逐页映射与解除、`BUSY` 不改、清空不回收表页 | 函数说明见[固件地址空间](../../../kmd/firmware/address-space/README.md) |

### hosttest1

编译 `test\hosttest1.c`、`driver\ureq.c`，并包含 `test\compat\drm.h` 与 `test\compat\panthor_drm.h`。

| 组 | 覆盖什么 | 测试结论 |
|---|---|---|
| H1.1～H1.3、H1.5 | 27 个 panthor 结构的尺寸与字段偏移、drm 核心结构、常量、状态码到 errno 的映射 | [渲染类 Escape](../../../kmd/uapi/render-escapes/testing.md) |
| H2.1～H2.5 | 校验后的缓冲视图（UreqInit）、嵌套范围与定长数组、obj_array 的步长与尾部清零、输入输出对象、字符串 | [渲染类 Escape](../../../kmd/uapi/render-escapes/testing.md)；诊断类段码见[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/testing.md) |
| `VID-ENG-SFMT` | 视频提交的四个私有数据结构的长度与字段偏移、八个 magic、条目下标与地址换算、编码节点的一份 | [视频提交的格式](../../../video/engine/submit-format/testing.md) |
| `VID-PLAT-DIAG state layout` | `0xE08` `VIDEO_STATE` 的出参布局（版本 10、1400 字节，逐字段偏移） | [视频诊断](../../../video/platform/diagnostics/testing.md) |
| `VID-PLAT-DIAG probe layout` | `0xE07` `VIDEO_PROBE` 的出参布局与快照平铺顺序 | 同上 |
| `VID-PLAT-DIAG result layout` | `0xE0A` `VIDEO_ENC_RESULT` 的出参布局与码表属性 | 同上 |

### hosttest_core

源文件：

- `test\hosttest_core.c`：检查骨架（`Check`、`Section`、分节小计与汇总）、`DSP-SCAN-PORT0 disponce` 一节与 `main`。`main` 按固定顺序调用各节入口，输出的节序由它决定。
- `test\core\hosttest_core.h`：各源文件共用的驱动头包含、常量、类型、辅助函数与各节入口的原型。
- `test\core\test_*.c`：各节的用例，按子系统分文件，每份单独编成目标文件；`run-core.ps1` 按文件名取 `test\core\` 下全部 `test_*.c`。
- `driver\` 下 13 个纯逻辑 `.c`：`vamap.c`、`jobseq.c`、`mcupt.c`、`dispout_calc.c`、`dispout_s3d_calc.c`、`engreset_calc.c`、`pwrsave_calc.c`、`hwq_calc.c`、`feature_calc.c`、`vopmmu_calc.c`、`histbuf_calc.c`、`bstor_calc.c`、`cpuev_calc.c`。其余被测的判定写在驱动的头文件里，经 `hosttest_core.h` 包含。

| 源文件 | 子系统 | 节 |
|---|---|---|
| `test\core\test_mem.c` | 页表属性与锁定区、固件启动现场的页表核对、中断测试位、vamap、表面描述、分配计数与优先级、预留区链接、DMA 页错误上报、AS 命令等待与停用、共享后备存储、CPU 可见分配、系统段、标准分配、vop_mmu 的窗口、光圈规划、步骤表与生命周期 | `KMD-MEM-PT`、`KMD-FW-BOOT`、`KMD-HW-IRQ`、`KMD-LC-START`、`KMD-MEM-VM`、`KMD-MEM-ALLOC`、`KMD-DIAG-DESC`、`KMD-LC-UPG` 的各节；`KMD-MEM-PT`、`KMD-MEM-BSTOR`、`KMD-MEM-SYS` 与 `KMD-MEM-SCAN` 开头的 vop_mmu 各节；`vopmmu stop and unmap`、`std alloc` |
| `test\core\test_present.c` | Present 分类、Blt 与 ColorFill、呈现 GPU 拷贝、提交分类、分配的段与光圈段、翻页按分配记录的核对与翻页诊断 | `DSP-PRES-BLT`、`KMD-UAPI-SPRIV`、`KMD-MEM-ALLOC`、`KMD-MEM-SCAN`、`DSP-PRES-IFLIP` 的各节 |
| `test\core\test_pwr.c` | GPU 时钟、断电前挂起与引擎挂起恢复、D3 选路与 D0 温重启、段保留标志、电源循环、冷路径、运行时频率、负载统计、DVFS 与温控、GPU 与显示控制器的运行时电源 | `KMD-PWR-CLK`、`KMD-HIB-GSUSP`、`KMD-HIB-WARM`、`KMD-HIB-SEGF`、`KMD-HIB-CYCLE`、`KMD-PWR-DVFS`、`KMD-PWR-THERM` 的各节；`DSP-TOP-PWR`、`KMD-PWR-RTPM` |
| `test\core\test_sched.c` | jobseq、单引擎复位、作业超时、硬件调度开关、硬件队列、复位窗口里的系统队列与作业归属、槽调度、fence 上报次序 | `KMD-SCH-RING`、`KMD-RCV-ENG`、`KMD-RCV-DET`、`KMD-HWS-VER`、`KMD-HWS-HWQ`、`KMD-HWS-SUB`、`KMD-HWS-PRIO`、`KMD-HWS-SUSP`、`KMD-HWS-LOG`、`KMD-SCH-SLOT`、`KMD-SCH-PRMT`、`KMD-RCV-PF` 的各节；`mid-suspend-wait` |
| `test\core\test_ddi.c` | 日志环、`CollectDiagnosticInfo`、Escape 信封 ABI、接口版本与级别、新 DDI 槽、查询类型、呈现时长查询、3.2 特性表、固件路径与重装、QueryInterface 名表、半虚拟化与虚拟机进程、硬件性能计数器、DEV_QUERY 布局、时基与历史缓冲、诊断报告 | `KMD-DIAG-KLOG`、`KMD-DIAG-ETW`、`KMD-DIAG-DESC`、`KMD-HWS-VER`、`H34 fwreload`、`INS-PKG-FW`、`KMD-LC-UPG`、`KMD-LC-CAPS`、`VRT-KPV-CAPS`、`DSP-PROT-OPM`、`VRT-KPV-PROC`、`DSP-SCAN-PDUR`、`H71` 的各节；`KMD-UAPI-*`、`VRT-KPV-*`、`KMD-DIAG-*`、`DIAG-HWC` |
| `test\core\test_vid_*.c`（9 份） | 视频的资源窗口与电源、上下电链、复位与中断、IOMMU、节点、作业、校验、诊断、两核调度与运行时电源 | `VID-*`、`INS-ACPI-MVID` |

- 节名以被测模块的文档号开头（例如 `KMD-PWR-RTPM idle`、`VID-ENG-JOB jpgd`），按文档号即可到该模块的 `testing.md` 查测试结论；同一模块的几组按描述区分。下表按加入的先后分三张，逐节给出被测模块。
- 节名不带编号的三节（`vopmmu stop and unmap`、`std alloc`、`mid-suspend-wait`）分别属于[光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/testing.md)、标准分配查询与[抢占](../../../kmd/scheduling/preemption/testing.md)。

核心各节（一）：

| 组 | 编进去的源文件 | 覆盖什么 | 测试结论 |
|---|---|---|---|
| KMD-MEM-PT pte attr + lock region | `mcupt.c` | 页描述符属性模板、AS 锁定区 | [GPU 页表与分页操作](../../../kmd/memory/page-tables/testing.md) |
| KMD-MEM-VM vamap | `vamap.c` | 区间树、区间分配器 | [进程地址空间](../../../kmd/memory/process-vm/testing.md) |
| KMD-SCH-RING jobseq | `jobseq.c` | CSIF 解码、三组参数下的指令序列、环空间与回绕、tiler 堆 | [命令环与门铃寄存器](../../../kmd/scheduling/rings/testing.md)；堆见[内核缓冲与 tiler 堆](../../../kmd/memory/kernel-buffers/testing.md) |
| KMD-MEM-ALLOC surfdesc | `surfdesc.h`（仅头文件） | 共享表面的校验与 DXGI 格式到 `D3DDDIFORMAT` 的映射 | [分配与共享](../../../kmd/memory/allocations/testing.md) |
| KMD-PWR-CLK gpuclk | `gpuclk.h`、`regs.h`（仅头文件） | 选频表与规则、PLL 解码、CPLL 核对、源与分频的写入顺序 | [运行频率](../../../kmd/power/clock-rate/testing.md) |
| DSP-SCAN-PORT0 disponce | `dispout_calc.c` | 启动标记按词匹配、与注册表开关的优先级、来源字符串 | 开关行为见[第一个口接管](../../../display/scanout/port0-takeover/README.md) |
| DSP-PRES-BLT present | `dispout_calc.c` | Present 标志位分类：Blt、ColorFill、四种 Flip、其它 | 分类用法见[计数](../../../display/present/blt-present/reference.md#计数) |
| DSP-PRES-BLT blt | `dispout_calc.c` | 矩形核对、行拷贝、颜色填充、块内判断 | [blit 与颜色填充类 Present](../../../display/present/blt-present/testing.md) |
| KMD-DIAG-KLOG logring | `logring.h`（仅头文件） | 落盘阈值、最老内容、环模拟、`overwritten` 记号行、轮转 | [内核日志](../../../kmd/diagnostics/kernel-log/testing.md) |
| KMD-RCV-ENG enggreset | `engreset_calc.c` | 单引擎复位的判定、`LastAbortedFenceId`、受害组、fence 回绕 | [单引擎复位](../../../kmd/recovery/engine-reset/testing.md) |
| KMD-DIAG-ETW diaginfo | `diaginfo.h`（仅头文件） | 分桶与说明字符串、类型与长度边界、字符集 | [ETW 事件与诊断报告](../../../kmd/diagnostics/etw/testing.md) |
| KMD-RCV-DET jobtimeout | `jobtimeout.h`（仅头文件） | 续期判定、挂起恢复后的截止时间 | [故障检测](../../../kmd/recovery/fault-detection/testing.md) |
| KMD-DIAG-DESC escabi | `rk3588gpu_wddm.h`（仅头文件） | Escape 信封的 ABI 受理规则与出参下限：abi 4 判旧版受理、abi 5 判当前版、更老与更新的判未知；0xE01 的返回长度按版本 1048 / 1064 字节；旧工具 1080 字节的包在 abi 4 下够大、在 abi 5 下不够；其它码的最小出参不随版本变 | [诊断类 Escape](../../../kmd/diagnostics/diag-escapes/reference.md#接口版本与新旧调用方的兼容规则) |
| KMD-DIAG-DESC allocacct | `rk3588gpu_wddm.h`（仅头文件） | 分配计数记到哪个进程：建与毁按建分配时的归属进程，开与关按本次调用的进程；归属进程先退出时销毁不计。用开发板实测值回放建毁平衡 | [诊断类 Escape › 0xE01](../../../kmd/diagnostics/diag-escapes/reference.md#0xE01%20DIAG_COUNTERS) |
| DSP-PRES-BLT pblt | `dispout_calc.c` | 呈现 GPU 拷贝的五个纯函数：登记载荷的每条拒绝与接受、红蓝交换模板的选择、参数块与工作组数、三条指令的编码、原因串 | [blit 与颜色填充类 Present](../../../display/present/blt-present/testing.md) |
| KMD-MEM-PT resvlink | `resvlink.h`（仅头文件） | 页表预留区链接位在 Level 2、3 更新时的判定：预留区下标、销毁再重建时按开发板实测回放两种判定、记录重放不重复计数、单项边界；共 28 条 | [GPU 页表与分页操作](../../../kmd/memory/page-tables/testing.md) |
| KMD-UAPI-SPRIV submitclass | `dispout_calc.c` | 提交包的分类：Present 空包、用户态普通提交、内核写的呈现记录，以及魔数、标志、版本、头读不全等拒绝分支 | [上下文与提交私有数据](../../../kmd/uapi/submit-private-data/testing.md) |

核心各节（二）：

| 组 | 编进去的源文件 | 测试结论 |
|---|---|---|
| KMD-MEM-ALLOC allocseg | `dispout_calc.c` | [分配与共享](../../../kmd/memory/allocations/testing.md) |
| DSP-PRES-IFLIP flipalloc、DSP-PRES-IFLIP fliptrace | `dispout_calc.c` | [独立翻页](../../../display/present/independent-flip/testing.md) |
| KMD-HIB-GSUSP pwrsave、KMD-HIB-GSUSP psengine | `pwrsave_calc.c` | [任务组挂起](../../../kmd/hibernate/group-suspend/testing.md) |
| KMD-HIB-WARM pswarm、KMD-HIB-WARM pwresume、KMD-HIB-WARM psentry | `pwrsave_calc.c` | [温重启](../../../kmd/hibernate/warm-power/testing.md) |
| KMD-HIB-SEGF pwseg | `pwrsave_calc.c` | [段标志](../../../kmd/hibernate/segment-flags/testing.md) |
| KMD-HIB-CYCLE pscycle、KMD-HIB-CYCLE coldlost | `pwrsave_calc.c` | [电源循环测试](../../../kmd/hibernate/power-cycle-test/testing.md) |
| KMD-MEM-ALLOC allocprio | `rk3588gpu_wddm.h`（仅头文件） | [分配与共享](../../../kmd/memory/allocations/testing.md) |
| KMD-HWS-VER ddiver | `hwq_calc.c` | [版本与特性](../../../kmd/hw-scheduling/version-feature/testing.md) |
| KMD-HWS-VER hwsch | `hwq_calc.c` | [版本与特性](../../../kmd/hw-scheduling/version-feature/testing.md) |
| KMD-LC-UPG ddilevel、KMD-LC-UPG new DDI slots、KMD-LC-UPG alloc cpuvis 3.0 | `ddilevel.h`（仅头文件） | [接口升级](../../../kmd/lifecycle/ddi-upgrade/testing.md) |
| KMD-LC-UPG feature interface、KMD-LC-UPG feature probe | `feature_calc.c` | [接口升级](../../../kmd/lifecycle/ddi-upgrade/testing.md) |
| KMD-LC-CAPS new query types | `ddilevel.h`（仅头文件） | [适配器能力](../../../kmd/lifecycle/adapter-caps/testing.md)；[接口升级](../../../kmd/lifecycle/ddi-upgrade/testing.md) |
| INS-PKG-FW fwpath | `fwpath.h`（仅头文件） | [固件文件](../../../install/package/firmware-file/testing.md) |
| VRT-KPV-CAPS gpu-pv | `vmpolicy.h`（仅头文件） | [半虚拟化能力](../../../virtualization/kmd-pv/caps/testing.md) |
| KMD-HWS-HWQ hwqueues、KMD-HWS-HWQ hwq DDI contract、KMD-HWS-HWQ hwq context queues | `hwq_calc.c` | [硬件队列](../../../kmd/hw-scheduling/hw-queues/README.md) |
| KMD-HWS-SUB hwq submit、KMD-HWS-SUB hwq report、KMD-HWS-SUB hwq kernel fence | `hwq_calc.c` | [硬件队列提交](../../../kmd/hw-scheduling/hwq-submit/README.md) |
| KMD-HWS-PRIO hwq bands | `hwq_calc.c` | [优先级带](../../../kmd/hw-scheduling/priority-bands/README.md) |
| KMD-HWS-SUSP hwq suspend、KMD-HWS-SUSP hwq engine reset | `hwq_calc.c` | [挂起与复位](../../../kmd/hw-scheduling/suspend-reset/README.md) |
| KMD-HWS-LOG hwq scheduling log | `hwq_calc.c` | [调度日志](../../../kmd/hw-scheduling/sched-log/README.md) |
| DSP-PROT-OPM qiname | `qiname.h`（仅头文件） | [OPM](../../../display/protected/opm/README.md) |
| VRT-KPV-PROC vm-process | `vmpolicy.h`（仅头文件） | [虚拟机进程](../../../virtualization/kmd-pv/vm-process/testing.md) |

带字母后缀的组与后加的组：

| 组 | 所在源文件 | 测试结论 |
|---|---|---|
| KMD-FW-BOOT pt verify + fault decode | `test_mem.c` | [MCU 启动与全局接口](../../../kmd/firmware/mcu-boot/testing.md)；[固件地址空间](../../../kmd/firmware/address-space/testing.md) |
| KMD-HW-IRQ irqtest trigger bits、KMD-HW-IRQ irqtest mask add and drop、KMD-HW-IRQ mcu read range | `test_mem.c` | [中断与 DPC](../../../kmd/hw-access/interrupts/testing.md) |
| KMD-LC-START start leftover check | `test_mem.c` | [启动、停止与撤销](../../../kmd/lifecycle/start-stop/testing.md) |
| KMD-MEM-PT resvlink groups、KMD-MEM-PT resvlink unlink order、KMD-MEM-PT resvlink swap gate、KMD-MEM-PT dma page fault report | `test_mem.c` | [GPU 页表与分页操作](../../../kmd/memory/page-tables/testing.md)；`KMD-MEM-PT resvlink groups`、`KMD-MEM-PT resvlink swap gate` 另见[槽位调度与优先级](../../../kmd/scheduling/slot-scheduling/testing.md) |
| KMD-MEM-SCAN apertureseg、KMD-MEM-SCAN aperturepte | `test_present.c` | [光圈段与 vop_mmu 映射](../../../kmd/memory/scanout-segment/testing.md)；`KMD-MEM-SCAN apertureseg` 另见[系统内存段](../../../kmd/memory/system-segment/testing.md) |
| H34 fwreload | `test_ddi.c` | 未确认：模块文档里没有找到这一组 |
| KMD-PWR-CLK gpuclk runtime、KMD-PWR-CLK gpu-clock envelope | `test_pwr.c` | [运行频率](../../../kmd/power/clock-rate/testing.md) |
| KMD-PWR-DVFS gpuload、KMD-PWR-DVFS gpu-dvfs | `test_pwr.c` | [调频与调压](../../../kmd/power/dvfs/testing.md) |
| KMD-PWR-THERM thermal | `test_pwr.c` | [温控降频](../../../kmd/power/thermal/testing.md) |
| KMD-HWS-SUSP hws suspend report、KMD-HWS-SUSP hwq fw prio reorder、KMD-HWS-SUSP reset-window system queue runs、KMD-HWS-SUSP reset-window job ownership | `test_sched.c` | [上下文挂起恢复与引擎复位](../../../kmd/hw-scheduling/suspend-reset/testing.md)；`KMD-HWS-SUSP hwq fw prio reorder` 另见[优先级带与调度属性](../../../kmd/hw-scheduling/priority-bands/testing.md) |
| KMD-SCH-PRMT suspend + reorder timeout | `test_sched.c` | [抢占](../../../kmd/scheduling/preemption/testing.md) |
| KMD-RCV-PF fence report order | `test_sched.c` | [页错误处理](../../../kmd/recovery/page-faults/testing.md) |
| KMD-LC-CAPS caps contextless present、KMD-LC-CAPS caps cross adapter resource | `test_ddi.c` | [适配器能力报告](../../../kmd/lifecycle/adapter-caps/testing.md) |
| DSP-SCAN-PDUR pdur-query | `test_ddi.c` | [呈现时长与 48 Hz 刷新](../../../display/scanout/present-duration/testing.md) |
| KMD-SCH-SLOT slot scheduler | `test_sched.c` | [槽位调度与优先级](../../../kmd/scheduling/slot-scheduling/testing.md) |
| KMD-MEM-VM mmu wait、KMD-MEM-VM vm hw gate、KMD-MEM-VM mmu as disable | `test_mem.c` | [进程地址空间](../../../kmd/memory/process-vm/testing.md) |
| H71 dev query reply layout | `test_ddi.c` | 未确认：模块文档里没有找到这一组 |

- `DSP-PRES-BLT`、`KMD-UAPI-SPRIV`、`KMD-MEM-ALLOC`、`KMD-MEM-SCAN` 与 `DSP-PRES-IFLIP` 开头的几节测的是显示纯函数，入口在 `run-core.ps1`，因此组名与用例在本模块。`DSP-SCAN-PORT0 disponce`、`DSP-PRES-BLT present` 与 `McuPtSetPte / McuPtClearPte` 在对应模块的 `testing.md` 里没有单独的小节，表中链接指向描述被测行为的页面。
- 组名以文档号开头；同一模块的几组按描述区分。`H34 fwreload` 与 `H71 dev query reply layout` 尚未定文档号。
- `KMD-MEM-PT resvlink` 的输入取自开发板实测：销毁全部设备再重建时，复用的 level-2 表页没接回会约 2.2 秒后超时复位；接回时 128/128，没有超时复位。取值与复现条件记录在 [GPU 页表与分页操作的测试](../../../kmd/memory/page-tables/testing.md)。
- 表中写"仅头文件"的组只编驱动的头文件，`run-core.ps1` 的源文件列表里没有它们对应的 `.c`。

### 本机内核垫片测试

程序、用例与各自覆盖的生产代码见 [README › 本机内核垫片测试](README.md#本机内核垫片测试)。各测试源文件开头写明接入的生产代码，每个用例前的注释写明它防的缺陷与输入的开发板实测值；测试结论写在被测模块的 `testing.md`。

### RGA3 与 IEP2 寄存器对照台

用例组与每组核对的内容见 [README › RGA3 与 IEP2 寄存器对照台](README.md#RGA3%20与%20IEP2%20寄存器对照台)。被测的驱动代码与所属模块：

| 被测的驱动代码 | 所属模块 |
|---|---|
| `video_wtab.h` 的可写表、地址表与 `RkgVidValidSubmit` | [作业校验](../../../video/engine/validation/testing.md) |
| `video_rga3_calc.h`、`video_iep2_calc.h` 的作业描述与常量，`RkgVidJobStep` 的写序 | [作业执行与完成](../../../video/engine/jobs/testing.md)；[RGA 与 IEP 视频处理](../../../video/d3d11-video/rga-iep/testing.md) |
| `video_shad_calc.h` 的影子页表（`RkgVidShadSlot` 等）与第 2 版表项编码 | [影子页表](../../../video/iommu/shadow-tables/testing.md)；[瑞芯微 IOMMU 第 2 版](../../../video/iommu/rk-iommu/testing.md) |

## 新增用例

`hosttest_core`：

1. 在 `test\core\` 下对应子系统的 `test_*.c` 里写一个 `void Test<名>(void)`，第一行调用 `Section("<节名>")`。节名以被测模块的文档号开头（例如 `KMD-PWR-RTPM idle`），按文档号即可找到测试结论。新的子系统可以新建一份 `test_<子系统>.c`，`run-core.ps1` 按文件名自动取到，不用改脚本。
2. 每条用例调用一次 `Check(条件, "说明")`；失败同时进本节小计与总数。
3. 在 `test\core\hosttest_core.h` 里声明 `Test<名>()` 的原型，在 `test\hosttest_core.c` 的 `main()` 里、`Section(NULL)` 之前调用它。`main` 的调用顺序就是输出顺序。
4. 两份以上源文件共用的常量、类型与辅助函数放进 `hosttest_core.h`；只在一份源文件里用到的保持 `static`。
5. 新增要编的驱动 `.c` 时，把它加进 `run-core.ps1` 的 `$srcs`。
6. 汇总表最多 256 行，由 `hosttest_core.c` 的 `HT_SUMMARY_ROWS` 定义，现有 205 节。当节数超过 256 时，多出的每一节各输出一条 `FAIL summary table full …: raise HT_SUMMARY_ROWS`，`RESULT` 为 `FAIL`，`run-core.ps1` 输出 `SELFTEST-CORE: FAIL`。出现这条 `FAIL` 时，加大 `HT_SUMMARY_ROWS`。汇总行由节名与约 25 个字符的计数组成，行宽 128 字节（`HT_SUMMARY_WIDTH`），超出行宽的部分被截断。

本机内核垫片测试：

- 在已有的 `test\kshim\test_kmd_*.c` 里加用例：用 `KmdCaseBegin("<用例名>")` 起头，查出生产代码已知缺陷、缺陷尚未修复的用例在 `g_KmdKnownDefects` 为假时调用 `KmdSkipKnown` 跳过。
- 接入新的生产源文件或新程序：按 [README](README.md#本机内核垫片测试) 末尾的步骤在 `run-kshim.ps1` 的 `$programs` 中加一项。
- kshim 自身的新规则：在 `test_kshim_self.c` 加正向用例；能构造出违例的，另在它的死亡用例表里加一项（名字、退出码、期望文字），表只在该文件维护。

RGA3 与 IEP2 寄存器对照台：

- RGA3 任务加在 `rga3_oracle.c` 的 `k_rga3Cases`，IEP2 任务加在 `k_iep2Cases`；厂商一侧的期望值由 `ref_*.c` 经抽取的厂商代码算出，不在主程序里手写。
- 要用新的参照条目时，在 `extract_ref.py` 的抽取清单里按名字加上；参照文件里找不到时抽取器报 `MISSING`，不沿用旧值。
- 已知与参照不一致、驱动暂不修改的用例，在用例表（`RGA3_CASE`、`IEP2_CASE`）的 `Known` 一格写一句简述；`Known` 为 `NULL` 的用例正常比对。`main` 经 `KnownBegin`、`KnownEnd` 运行每个用例：
  - 不加 `-KnownDiff` 时，已知差异的用例不比对，输出一行 `SKIP <用例>: known driver difference <简述>`，计入 `SKIP`。
  - 加 `-KnownDiff` 时正常比对，逐项结果写进 `-Findings` 的文件，不计入 `RESULT`。屏幕输出与参数见 [README › RGA3 与 IEP2 寄存器对照台](README.md#RGA3%20与%20IEP2%20寄存器对照台)。

`hosttest` 与 `hosttest1`：

- `hosttest.c` 在 `main()` 里加一段以 `== <名>` 开头的检查，用 `Check()` 记结果；返回值 `gFail` 就是退出码。
- `hosttest1.c` 按 H1.x、H2.x 写函数，每小节末尾输出一行 `H<节>: <N> checks`。
- 新增 `.c` 时同步改 `run.ps1` 的编译参数：`hosttest` 看 `$clArgs`，`hosttest1` 看 `$cl1Args`。

## 真实输入

- 单测除了自己设想的值，还要按原样输入开发板上实际收到的值；未上过板的，按 SDK 头文件把每个枚举的“未定”“未指定”取值都输入一遍。
- 现有用例把板上原文写进注释并标依据。例如单引擎复位的在册组与扣住的包、诊断注入点 1～10 的实际返回码、group 4106 的写环时刻与恢复时刻。
