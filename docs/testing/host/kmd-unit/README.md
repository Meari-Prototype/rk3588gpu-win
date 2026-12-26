---
id: TST-HOST-KMD
title: GPU 内核驱动单元测试
paths:
  - test/run.ps1
  - tools/fwparse.py
  - test/hosttest.c
  - test/hosttest1.c
  - test/hosttest_core.c
  - test/core/hosttest_core.h
  - test/run-core.ps1
  - test/kshim/kshim.h
  - test/kshim/kshim_wdk.h
  - test/kshim/test_kshim_self.c
  - test/kshim/test_kshim_link.c
  - test/kshim/kmd_stub.c
  - test/kshim/kmd_test.h
  - test/fixtures/ddi/disp_board.h
  - test/run-kshim.ps1
  - test/rga3_oracle/rga3_oracle.c
  - test/rga3_oracle/ref_rga3.c
  - test/rga3_oracle/ref_iep2.c
  - test/rga3_oracle/ref_iommu.c
  - test/rga3_oracle/ref_api.h
  - test/rga3_oracle/linux_shim.h
  - test/rga3_oracle/extract_ref.py
  - test/run-rga3-oracle.ps1
  - test/compile-kernel-one.ps1
  - test/compat/drm.h
---
# GPU 内核驱动单元测试

构建前在电脑上编译并运行驱动的纯逻辑测试：固件解析、页表、接口契约、请求信封与各模块的判定函数。另有本机内核垫片（kshim），把生产 `driver\*.c` 原样编进 x64 用户态程序，运行状态机测试；RGA3 与 IEP2 寄存器对照台，把驱动的写表描述与厂商代码的同一件事逐项比较。全程不访问开发板。

## 职责

- `test\run.ps1` 是总入口：依次编译并运行 `hosttest`、`hosttest1`、`run-core.ps1`、`run-disp.ps1` 四支，任一支失败就以退出码 1 结束。
- `hosttest` 用驱动同一份 `csffw.c` 解析固件镜像，并在模拟物理内存上建 AS0 页表、逐页反查。
- `hosttest1` 把 uapi 结构与 Mesa 26.0.8 的 `panthor_drm.h` 逐字段对照，再测请求信封与嵌套数据的解析。
- `hosttest_core` 由主文件 `test\hosttest_core.c` 与 `test\core\test_*.c` 组成，同 `driver\` 下 13 个纯逻辑 `.c` 一起链接，缺省开 AddressSanitizer。各节的判定与覆盖见[判定与覆盖](testing.md)。
- `run-kshim.ps1` 编译并运行本机内核垫片的自测与五组生产驱动状态机测试，见本文"本机内核垫片测试"一节。它不在总入口里。
- `run-rga3-oracle.ps1` 编译并运行 RGA3 与 IEP2 的离线寄存器对照台，见本文"RGA3 与 IEP2 寄存器对照台"一节。它也不在总入口里。
- `compile-kernel-one.ps1` 用驱动工程的内核态选项单独编 `.c`，只编不链接，核对同一源文件能过 `/kernel` 编译。头文件的搜索次序是先 WDK 与 SDK（`km\crt`、`km`、`shared`、KMDF 1.15）、后 `driver\`：`driver\video.h` 与 WDK 的 `km\video.h` 同名，`driver\` 排在前时 `dispmprt.h` 的 `<video.h>` 会取到驱动自己的头，WDK 的显示小端口声明随之缺失。驱动内的头用引号包含，编译器先找源文件所在目录，次序调整后 `driver\` 下的头仍按原样找到。
- 生成驱动包脚本先运行总入口，不通过就停止；`-SkipTest` 可跳过。

## 边界

- 显示纯函数的主机测试（`hosttest_disp.c`、`test\disp\`、`edid_test.c`、`hosttest_mpo.c` 等，`run-disp.ps1`）归[显示单元测试](../display-unit/README.md)。总入口调用它们，本模块只写总入口的判定。
- mesa 源码的测试归[mesa 单元测试](../mesa-unit/README.md)。开发板上的测试归[开发板测试](../../board/README.md)。
- 按改动选测（`tools\ci\host-ci.py`、`test\run-changed.ps1`）归[电脑上的测试](../README.md#按改动选测)。
- `hosttest`、`hosttest1`、`hosttest_core` 不启动 GPU、不访问真实 VidMm：表页由测试里的模拟分配器发放。本机内核垫片测试同样不访问硬件：寄存器由虚拟 MMIO 窗口代替，固件与视频单元不运行。寄存器对照台只比较写表与编码，不运行硬件。
- 对照台的参照代码（Linux 厂商内核、MPP、librga，含 GPL-2.0 源码）不入库：运行时从本机的 ext-src 按名字抽取，产物只写进 `test\out\`。
- 驱动源码原样编进测试程序，测试只测、不改驱动行为；预期不符时改测试或报告，不在测试里放宽判据。

## 代码位置

| 文件 | 内容 |
|---|---|
| `test\run.ps1` | 总入口：四支测试、与 `fwparse.py` 的比对、汇总与退出码 |
| `test\hosttest.c` | 固件解析、AS0 页表、契约常量与边界用例 |
| `test\hosttest1.c` | H1 uapi 布局、H2 请求信封 |
| `test\hosttest_core.c` | `hosttest_core` 的主文件：检查骨架（`Check`、`Section`、分节小计）、H10 一节与 `main`；`main` 的调用顺序就是输出顺序 |
| `test\core\hosttest_core.h` | `test\core\` 各源文件共用的驱动头包含、常量、类型、辅助函数与各节入口的原型 |
| `test\core\test_*.c` | `hosttest_core` 各节的用例，按子系统分文件，见[判定与覆盖](testing.md#hosttest_core) |
| `test\run-core.ps1` | 编译并运行 `hosttest_core` |
| `test\kshim\` | 本机内核垫片与它的测试：`kshim_*.c`、`kshim.h`、`kshim_wdk.h`、`inc\ntddk.h`、`test_kshim_self.c`、`test_kshim_link.c`、`kmd_stub.c`、`kmd_test.h`、`test_kmd_*.c` |
| `test\fixtures\ddi\` | 显示状态机测试用的开发板实测参数（`disp_board.h`），出处写在文件里 |
| `test\run-kshim.ps1` | 编译并运行内核垫片的自测、死亡用例、链接探针与 `test_kmd_*` |
| `test\rga3_oracle\` | 寄存器对照台：`rga3_oracle.c`（主程序）、`ref_rga3.c`、`ref_iep2.c`、`ref_iommu.c`（原样编译抽取的参照代码）、`ref_api.h`、`linux_shim.h`、`extract_ref.py`（参照抽取器） |
| `test\run-rga3-oracle.ps1` | 抽取参照、编译并运行 `rga3_oracle` |
| `test\compile-kernel-one.ps1` | 单文件内核态编译 |
| `test\compat\drm.h` | 最小 `drm.h` 替身，供 `hosttest1` 在 MSVC 下编过 |

## 依赖

- Visual Studio 2022 BuildTools：脚本经 `tools\env-dedup.ps1` 的 `Import-VcVars64` 整块导入 `vcvars64.bat` 的环境，路径写死在该函数的缺省参数里；同一会话第二次起取缓存，见[电脑上的测试 › 共同规则](../README.md#共同规则)。编译经 `test\hostcl.ps1`，只重编有改动的源文件。
- MSVC 的 AddressSanitizer 组件：`run-core.ps1`、`run-kshim.ps1`、`run-rga3-oracle.ps1` 缺省开 ASan，程序运行时要装载 `clang_rt.asan_dynamic-x86_64.dll`，`test\hostcl.ps1` 在 `cl.exe` 所在目录或 `%VCToolsInstallDir%bin\Hostx64\x64` 下找到它并加进 `PATH`，找不到时报错停止。
- Python：`run.ps1` 用 `tools\fwparse.py` 生成对照输出，缺省命令是 `python`，可用 `-Python` 换。`run-rga3-oracle.ps1` 用 `PATH` 上的 `python` 以 `-I` 运行 `extract_ref.py`，找不到时报错停止。
- ext-src：`run-rga3-oracle.ps1` 的参照源码根目录，缺省是仓库所在目录旁的 `ext-src`（`-ExtSrc` 可换），要有 `rockchip-kernel-6.1-mpp\drivers\` 下的 rga3、mpp、iommu 源文件，`rockchip-mpp\mpp\vproc\` 下的 iep2 源文件与 `librga-src\core\NormalRgaApi.cpp`。对照台另包含入库的探针头 `mesa\tests\vdecprobe\vdecprobe_rga3.h`、`vdecprobe_iep2.h`。
- `test\compat\panthor_drm.h`：`hosttest1` 编译要它；是 Mesa 26.0.8 `include/drm-uapi/panthor_drm.h` 的原样副本（MIT，Collabora），随仓库提交。
- WDK 与 SDK 包：`compile-kernel-one.ps1` 与 `run-kshim.ps1` 从 `..\if_re\packages` 取 `10.0.26100.6584` 与 `10.0.26100.1`。`run-kshim.ps1` 取 x64 或 ARM64 的 WDK 包里哪个在用哪个（两者的 `km\`、`shared\` 头逐字节相同），都不在时报错停止。
- 环境变量重名合并：导入 vcvars 前调用 `tools\env-dedup.ps1`，原因见[电脑上的测试](../README.md)。
- 调用方：`tools\build.ps1` 在生成驱动包前运行总入口；`tools\ci\host-ci.py` 按改动选中 `run-core.ps1`、`run-kshim.ps1` 与 `run-rga3-oracle.ps1`；测试结论写在被测模块的 `testing.md` 里。

## 怎么运行

1. 运行全集：

   ```
   pwsh -NoProfile -File test\run.ps1
   ```

   结果：末行 `SELFTEST: PASS`，退出码 0；另有 `fwparse.py vs hosttest: 0 line differences, 0 field differences over 8 sections x 17 fields`。

2. 只运行纯逻辑库：

   ```
   pwsh -NoProfile -File test\run-core.ps1
   ```

   结果：末行 `SELFTEST-CORE: PASS`，退出码 0；上一行以 `hosttest_core: <N> ok, 0 FAIL, exit 0` 开头。缺省开 ASan，编译前打一行 `asan: on (default; -NoAsan turns it off)`；加 `-NoAsan` 时这一行是 `asan: off (-NoAsan)`，产物放在 `test\out\core\build-noasan\`，与缺省的 `build\` 互不覆盖。

3. 只核一个或几个 `.c` 能过内核态编译：

   ```
   pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\vamap.c driver\mcupt.c
   ```

   结果：每个文件一行 `ok <文件> (0 warnings)`，末行 `RESULT: OK (2 file(s), /kernel ARM64 /W4 /WX)`，退出码 0。

4. 运行本机内核垫片测试：

   ```
   pwsh -NoProfile -File test\run-kshim.ps1
   ```

   结果：末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings, 1 known-defect case(s) skipped)`，退出码 0；括号里最后一段是缺省跳过的已知缺陷用例数。参数与判定见本文"本机内核垫片测试"一节。

5. 运行 RGA3 与 IEP2 寄存器对照台：

   ```
   pwsh -NoProfile -File test\run-rga3-oracle.ps1
   ```

   结果：末行 `SELFTEST-RGA3-ORACLE: PASS (<n> ok, 0 warnings)`，退出码 0。参数与判定见本文"RGA3 与 IEP2 寄存器对照台"一节。

- `run.ps1` 的 `-Only` 取 `fw`、`uapi`、`core`、`disp` 中的一组或几组（逗号分隔，例如 `-Only core,disp`），只运行并判定选中的组。
- `run.ps1` 的 `-Firmware` 换镜像路径，缺省 `firmware/mali_csffw.bin`；两边从仓库根目录用同一相对路径运行，两路输出的 `file=` 行才一致。
- `compile-kernel-one.ps1` 的 `-OutDir` 换产物目录，缺省 `%TEMP%\rk3588gpu-kernel-one`，产物不进仓库。每个文件的日志 `<OutDir>\<名字>.log` 第 1 行是 cl 命令行，第 2 行是 `exit <码>`，其后是编译器输出。

## 本机内核垫片测试

本机内核垫片（kshim）在主机 x64 用户态提供内核原语的实现，让 `driver\*.c` 只加包含路径与编译选项、源文件不改，就能编译、链接、运行，并在运行中检查内核规则。全部用 MSVC `/W4 /WX` 编译，缺省开 ASan。

| 文件 | 提供什么 |
|---|---|
| `kshim_mem.c` | 池与页分配托管到 ASan 堆，释放即毒化；页被锁住时记锁引用（按 MDL 记账，同一页可被几个 MDL 各锁一次），`MmFreePagesFromMdl` 只记待释放、最后一个 `MmUnlockPages` 才真正回收；页块记下分配时的缓存类型，第二份映射请求的类型与之不同时计数（`kshim_mem_cache_mismatch`）；`KeInvalidateRangeAllCaches` 记下调用次数、VA、长度与换算到的物理地址（`kshim_mem_dc_clean_calls`、`kshim_mem_dc_clean_last`），对已毒化的 VA 做维护按违例报；`IoAllocateMdl` 置 `MDL_ALLOCATED_FIXED_SIZE`，`IoFreeMdl` 时这个标志没了（之间被 `MmInitializeMdl` 重置）按违例报；MDL 带 `MDL_PAGES_LOCKED` 却没有锁引用、又不是 `MmAllocatePagesForMdlEx` 给的 MDL、也不是非分页池时，建映射按 Driver Verifier `0xC4`/`0x85` 报违例；用例结束断言 0 泄漏；可注入第 N 次分配失败（`kshim_fail_alloc_at`） |
| `kshim_sync.c` | 每线程的 IRQL 与持锁栈；锁序有向图查 AB-BA 环路；非递归锁重入、IRQL 上限、`DISPATCH_LEVEL` 下访问分页池；用例结束时不得持锁；生产代码的持锁断言（`RkgLockAssertHeld`、`RkgHwGateAssert*`）经 `kshim_lock_assert_held` 查当前线程的持锁栈，没持或要求独占却只共享持有时按违例报 |
| `kshim_mmio.c` | 虚拟 MMIO 窗口（数组或读写回调），记录全部寄存器读写，提供次序断言 |
| `kshim_sched.c` | 虚拟单调时钟、定时器与 DPC、确定性工作项队列，由测试按步推进；延时钩子 `kshim_delay_hook`：驱动每调一次 `KeDelayExecutionThread` 调一次，多线程用例用它让轮询的一方停在第 N 次轮询上，先后不靠真实调度，用例结束时清空 |
| `kshim_os.c` | 线程与让出处理器；只有这一个文件包含 `windows.h` |
| `kshim_wdk.h`、`inc\ntddk.h` | 内核头的入口：`inc\ntddk.h` 与 WDK 原件同名，排在包含路径最前，转到 `kshim_wdk.h`；后者取 WDK 原件 `km\ntddk.h`，类型、状态码、宏与原型全部来自原件，只把 `wdm.h` 里直接读写硬件或 GS 段的内联函数（`READ_REGISTER_*`、`WRITE_REGISTER_*`、`KeGetCurrentThread`、`PsGetCurrentThread`）改接到 kshim；另声明 `kshim_lock_assert_held`：driver 头的持锁断言在主机编译下调它（driver 头看得到 `kshim_wdk.h`，看不到 `kshim.h`）。编译选项的用途写在 `kshim_wdk.h` 开头 |

- kshim 发现违例时写一行 `KSHIM-<类别>: <规则>: <对象、字段与取值>`（类别为 `VERIFIER`、`LEAK`、`MMIO`、`SCHED`；`kmd_stub.c` 中不应在被测路径上调用的桩被调用时为 `STUB`），以退出码 70 退出；ASan 报错的退出码是 1。
- 限制：分页池毒化只在单线程时生效。测试用 `kshim_thread_start` 开了工作线程时，取锁与等待改为真实等待（上限 10 秒），不推进虚拟时钟，分页池毒化暂停。

`run-kshim.ps1` 依次做四件事：

1. 编译 `test_kshim_self.exe`（kshim 与它的单测），运行正向用例：逐条 `  ok   <说明>` 或 `  FAIL <说明>: <条件>`，末行 `RESULT: PASS`。
2. 死亡用例：按 `test_kshim_self.exe --list-death` 列出的表（名字、退出码、期望文字），每个用例在子进程里运行两次。去掉缺陷的一次（`clean`）须以 0 退出并写出 `DEATH <名字> clean: survived`；带上缺陷的一次（`defect`）须以表中的退出码退出、输出含表中的文字。两次都对才记一条 `ok`，证明既能抓住缺陷，又不是无条件失败。表里 18 个用例：释放后使用、泄漏、`DISPATCH_LEVEL` 下调用只能在 `PASSIVE_LEVEL` 调用的函数、`DISPATCH_LEVEL` 下访问分页池、AB-BA 锁序、MMIO 次序、非递归锁重入、用例结束仍持锁、非属主释放 `ERESOURCE`、释放已解除映射的 MDL 后访问、借 `MDL_PAGES_LOCKED` 映射没锁住的页（`mdl-map-unlocked`）、最后一个解锁之后经 VidMm 的原地址访问（`pages-after-unlock`）、对已撤的 VA 做缓存维护（`dc-clean-unmapped`）、`IoAllocateMdl` 之后再 `MmInitializeMdl` 再 `IoFreeMdl`（`mdl-reinit`）、释放仍在计时的定时器、永久等待、调 `*Locked` 前没取锁（`lock-not-held`）、要求独占的入口遇到只共享持有的 `ERESOURCE`（`lock-held-shared`）。
3. 链接探针：`test_kshim_link.c` 调用 kshim 未实现的 `ZwFlushKey`，链接须失败，脚本把它转写成一行 `KSHIM-LINK: kernel API ZwFlushKey referenced in main is not implemented by kshim …`。只在不给 `-Only` 时运行。
4. 生产驱动的状态机测试 `test_kmd_*.exe`：测试源文件、`test\kshim\kmd_stub.c` 与 `driver\` 下全部 `.c` 一起链接（表中 `Omit` 列出的源文件除外，由测试里的桩代替，或由测试源文件直接包含以调用其中的 `static` 函数）。驱动源文件之间的引用几乎连成一片，因此整份链接，不逐个函数给桩。判定同第 1 步。

| 程序 | 接入的生产代码 | 用例 |
|---|---|---|
| `test_kmd_mem` | `alloc.c`、`paging.c`、`bstor.c`、`vopmmu.c`，`mmu.c` 的诊断查询；`gem.c` 由测试里的表页缓存代替 | `resv-link-other-l2`：预留区的 level-2 接回只认覆盖预留区的那张表，别的 512 GiB 的 level-2 表第 0 项写成无效时不接；`vopmmu-teardown-readers`：vop_mmu 拆表时每还一页，不拿锁的两个读者（翻页的首末页核对与渲染页表项的换算，核对在 DIRQL 运行）都看到"没有表"；`bstor-view-vs-destroy`：共享后备存储的视图取用中，销毁与换地址的 DDI 等取用方放手才返回，取用方每次都读到原内容；`std-alloc-priv-size`：标准分配的第二趟若先写回两个出参大小、再整块写 88 字节私有数据，不看调用方给的缓冲长度，缓冲小 1 字节就整块越界写；用例要求这时返回 `STATUS_INVALID_PARAMETER`，缓冲、行距与两个出参大小都不动，同一原因只写一行；`vopmmu-teardown-waits-reader`：拆表不等在途的读者就还页时，已取得表页的读者读到已解除的表页；用例让一条读者在读、另一条线程拆表，等读者计数归零（1 ms 轮询、上限 1000 ms）才还页，等的那段里新读者进不来；`mcu-read-waits-mcuwin`：MCU 的整段读取不取 `Eng->McuWinLock` 时，读到一半 AS0 页表被改，返回的字节来自改动前后的两次映射；用例要求查询停在等锁上、放锁之后才返回，锁序图为 `Dev->CtlLock` → `Eng->McuWinLock`；`bstor-write-locks-pages`：共享后备存储的写入在核对读之后按记下的视图地址写，核对与写之间系统解除视图时写进已解除的系统地址（内核里即缺页）；用例要求经锁住页的 MDL 与它的系统映射写，视图已解除时一个字节也不写；`pg-queued-*`：系统队列暂存的分页记录在生成时锁住目标页表页，晚于撤表或 `DestroyProcess` 执行时作废、一项不写，表还在时经锁住那一页的 MDL 的映射照写，写与各条作废路径都结束锁；`pg-queued-drop-records` 走丢弃路径按令牌结束锁（再丢一次是空操作），`pg-queued-update-duplicate` 走令牌查不到的作废（不重复解锁），每个用例结束时核对 `PgPtLocked == PgPtUnlocked`、在途 0；`pg-queued-update-multipass`、`pg-queued-copy-multipass`：私有数据写不下、返回 `INSUFFICIENT_DMA_BUFFER` 时已写进缓冲的记录保留锁，只结束没写进的那一条，两份缓冲依次执行后全部写对、没有 `already finished`（开发板现场 level 2 的 512 项拆成 284 + 228），每条记录经新映射写前、写后各清理一次；`pg-queued-update-process-teardown`：进程拆除、页表释放之后再执行，作废且锁结束后页才释放；`pg-queued-drain-at-remove`：副本丢失后卸载设备，按分页缓冲的批次结束（'W' 行点名停止时还开着的那一份）；`pg-queued-end-abandoned-buffer`：系统建了一份分页缓冲、之后没提交，换下一份缓冲之后它的锁在卸载时按 "系统建了、没提交" 结束（'I' 行），不再走最后一次核对；`pg-queued-end-modes`：执行完、生成时写不下、丢弃、缓冲没被提交四种结束方式各数一遍锁；`pg-coh-count`：诊断开关 `CohFlushOnMap` 打开时，叶级记录只为页表页建一个 MDL，选中的目标页不归本驱动时一个 MDL、一次映射、一次 `KeFlushIoBuffers` 都没有；`pg-coh-own-flush`：叶项指向驱动自留区的页时恰好一次 `KeFlushIoBuffers`，仍只建页表页那一个 MDL、不另做按 VA 的缓存维护；`pg-fence-refuse`：进度栅栏只有 GPU 地址时不建映射（返回 NULL、无 MDL、无页 PA），原因串点名页的归属与 Verifier 的 `0xC4/0x85`，对齐不合格单独报，`RkgPagingFenceUnmap(NULL, NULL)` 是空操作 |
| `test_kmd_video` | `video_rtpm.c`、`vid_mcore.c` 的分派、`vdec.c` 的校验与队列、`qai.c` 的节点表与组件表，`video_rtpm.c` 的运行时电源工作项与 `vid_reset.c` 的引擎复位工作项（两者的 `IoObject` 是本驱动的驱动对象） | `vdec-f1-dispatch-both-cores`：`VideoRtpm` = 2、两核解码时，节点处于 F1 期间建的 4 个上下文在两个解码核上各分到一半，写表在两个核上都按单元 1 通过校验，提交取设想值；`vdec-f1-dispatch-board-frame`：同一场景，提交取开发板实测的一帧 H.264（164 条写表）；`mmu zap after the unit went down`（三例，各建一台设备）：清 TLB 的判定与写都在引擎的 `VidJobLock` 内，下电链的停单元那一段取同一把锁、排在关闭分页与下电表之前——ZAP 线程取锁、判定为 ZAP、写一行 TLB 之后一直持锁；停单元线程先进入调用再取锁，主线程在放行之前读到它没返回、`VidJobBusy` 仍为 1（它堵在锁上）；放行之后它返回、`VidJobBusy` 归 0，锁内再判定不是 ZAP 且一笔寄存器都不写，轨迹里 TLB 那一行只写过一次。全程只看锁与两个标志，不看时长；`vid-workitems-driver-object`：视频的运行时电源与引擎复位这两个工作项绑在 ACPI 的物理设备对象上时，系统的引用保不住本驱动映像，例程返回之前驱动可能被卸载；用例核对两个例程收到的是 DriverEntry 登记的驱动对象，没有登记时不分配工作项、各写一行 `W`，拆除之后 0 泄漏 |
| `test_kmd_disp` | `dispout_flip.c`、`dispout_irq.c`、`dispout_mpo.c`、`dispout_core.c`、`dispout_blt.c` 的呈现执行（系统内存一侧的映射）；VOP2 寄存器由虚拟 MMIO 窗口代替，参数取 `test\fixtures\ddi\disp_board.h` | `disp-flip-refuse-recover`：翻页被拒的一笔不写寄存器，下一次帧开始照常报出，之后的翻页恢复；`disp-stop-cleanup`：停止设备收掉叠加窗口记录、关中断、解映射并释放上下文，之后到达的翻页返回 `STATUS_NOT_IMPLEMENTED`；`disp-overlay-on-off`：叠加层开、关各一笔，关掉的层也随这一笔的编号在下一次帧开始报出，停止设备时关掉仍开着的叠加层；`disp-blt-sysmap-verdict`：系统内存一侧的逐页判据与复核判据的边界值（页首未对齐、超出 40 位可寻址上限、不在物理内存表里、页换走）；`disp-blt-exec-sysmap-refuse`：经 `RkgDispBltExecute` 造 4 级页表与一份 ColorFill 记录，叶表项指向不归 Windows 管的物理地址与叶表项无效两种现场下拷贝被拒、日志里的原因串、一行映射都没建与第一次进来时的 `borrowed MDL_PAGES_LOCKED` 残余风险行；`disp-blt-read-va`：直接调 `RkgDispBltReadVa` 核源侧按物理地址读 —— 读回固定页内容、跨页按页切开、两块内存之间的空页判 `the physical copy came back short`、512 GiB／2^40／无效项各回一条原因，并以 kshim 的 MDL 计数断言这条路径一个 MDL 都没建（目的侧的映射仍借 `MDL_PAGES_LOCKED`，真的建出映射会被按 Verifier `0xC4/0x85` 报违例，故不在主机上跑） |
| `test_kmd_dispback` | `dispout_vidpn.c` 的 `RkgDispCommitPort0Back`（测试源文件直接包含 `dispout_vidpn.c`，程序表对本程序 `Omit` 这个源文件）、`RkgDispCommitPort0DeskReclaim`，`dispout_vop2.c` 的 `RkgDispPort0DeskToClusterClosed`；VOP2 寄存器由虚拟 MMIO 窗口代替，层序、归属与电源状态取 `test\fixtures\ddi\disp_board.h` | `disp-back-fw-record-stretched`、`-unpinned`、`-notspecified`：提交失败、按快照写回之后，提交前的模式就是固件时序（开发板实测 3840×2160 594 000 kHz，VP2 时序 `0x11300058` 等四个寄存器），回到它时只记回生效模式，桌面记录从 ESMART2（MST 偏移 `0x1c14`）搬回 CLUSTER2（`0x1410`），换到 CLUSTER2 的次数由 1 加到 2，窗口描述 1920×1080 行距 7680 记为待写，两个口的结果合成为提交失败 `0xc01e0306`；缩放取值按拉伸与两个“未定”值各一遍；`disp-back-no-applied`：提交前没有生效模式时同样搬回。漏调搬回时 12 项失败 |
| `test_kmd_reg` | `log.c` 的 `GpuRegOpenParameters`、`GpuRegOpenPersistentState`、`GpuRegQueryULongSwitch`、`GpuRegWriteStateULong`、`GpuRegWriteStateBinary`、`GpuLogSaveToRegistry`；两个注册表键由 `kmd_stub.c` 的内存表代替（`KmdReg*`） | `registry: no keys`：两个键都打不开时读回"没有这个值"、写回在打开一步失败；`registry: read order`：参数键与持久状态键都有、只有一边、都没有时先读到持久状态的值（`HwSch` 取 1 与 3 两档）；`registry: write back`：写回只落持久状态键，参数键里的值不动，写回之后读开关读到写回的值；`registry: SavedLog`：`GpuLogSaveToRegistry` 写进持久状态键，参数键里不出现它；`registry: StartLeftoverHardReset defaults to 1`：键打不开、没有这个值都读成 1（缺省），写 0 读成 0，非 0 归一为 1，开着时写一行启动日志（`device.c` 的 `GpuReadStartLeftoverSwitch`）；`registry: TdrSoftResetFail defaults to 0`：键打不开、没有这个值都读成 0，写 1 与 7 归一为 1、写 0 为 0，开着时写一行启动日志（`device.c` 的 `GpuReadTdrSoftResetFailSwitch`）；`registry: StartFailAt leftover ignored on the next boot`：上一次开机留下的值在下一次开机的第一次 `StartDevice` 按 0 处理（写一行 `left over from the previous boot`），参数键里的值不删，持久状态键 `StartFailAtBoot` 记下这次开机；同一次开机内再写同一个值并重启 GPU 设备照常注入（`StartFailAt` 读到 6、写 `armed` 行），换开机标记（下一次开机）后残留又被忽略 |
| `test_kmd_diag` | `core_state.c` 的 `GpuDiagPhysAccessRefresh`、`device.c` 的 `GpuThermalSwitchesRefresh`、`dispout_core.c` 的 `RkgDispFaultTestSwitchRefresh`、`RkgDispFlipRejectOnceSet`、`RkgDispFlipRejectOnceRefresh` 与 `RkgDispReadTestCommitFail`、`dispout_flip.c` 的 `RkgDispFlipInjectHit`；注册表由 `kmd_stub.c` 的内存表代替，显示上下文与适配器由 `KmdDevAdd` 与零值 `RKG_DISP` 摆出 | `diag: diag phys access per escape`：0x811、0x812 每笔判定之前重读，没有这个值、1、0 三种状态与值没变时不写日志都有；`diag: vopmmu fault test per attempt`：VopMmuFaultTest 每次尝试注入之前重读，1、2 生效、3 与其它值不注入、显示 DDI 没挂时不读；`diag: flip reject once set by escape then the next flip`：经 0xE0F 的写入口设值后下一笔入口或每帧翻页按新值注入一次、再下一笔不注入，同一个值再设一次再注入一次，注册表重读不盖掉设的值、注册表改动作为后备生效，删去值回到 0；`diag: disp test commit fail per commit`：DispTestCommitFail 每次提交与第一个口上电都读（开发板实测的 0x10、0x20）；`diag: thermal switches per second`：GpuThermalTripC 与 GpuDvfs 每 1 s 重读，表外夹到 50～85、删去回到缺省、参数键打不开时保持当前值，另按开发板实测的 75.7 C / 72.0 C 与门限 75 C 核降档与升档 |
| `test_kmd_sched`（骨架 `test\kshim\test_kmd_sched.c`、共用头 `test_kmd_sched.h` 与 7 份专题文件 `test_kmd_sched_csg.c`、`oom`、`reset`、`slot`、`state`、`tdr`、`term`） | `ddi_tdr.c` 的 `ResetFromTimeout`、`RestartFromTimeout`、`RkgTdrAbandon`（经 `ddi.c` 分发），`reset.c`，`submit.c` 的退役表与汇总行的变化签名，`group.c` 的复位前后处理，`vm.c` 的页错误处理，`engine.c` 的温恢复，`cpuev.c` 的工作项（启动设备时分配并绑定、停止设备时收回）；引擎直接置为就绪、硬件不在 | `tdr-after-ping-timeout`：看门狗判死之后到达的超时原因不覆盖判死，`ResetFromTimeout` 不向无响应的固件发 `TERMINATE`，返回前唤醒调度线程；`tdr-mid-submit-hwgate`：提交路径持 `HwGate` 共享时，`ResetFromTimeout` 在另一条线程上等到它放手才独占，`RestartFromTimeout` 补报扣下的栅栏、清空退役表；`tdr-then-remove`：`ResetFromTimeout` 之后系统改调 `StopDevice` 与 `RemoveDevice`，退役表项在 `RkgTdrAbandon` 里一并释放、不泄漏；`tdr-manual-reset-pending`：整卡复位期间排着的手动复位请求若在 `CtlLock` 上等，清理期的提交被诊断 Escape 一类持有方拖住，这次请求也拖到复位之后；用例要求它不取锁就返回、放弃这一次、清 `ResetPending` 并写一行原因，复位结束之后再来的请求照常排队并唤醒调度线程；`as0-fault-masks-mmu-irq`：AS0 页错误之后不关掉 MMU 中断屏蔽的第 0 位时，固件继续访问出错的地址会反复进中断；用例要求先清 `INT_CLEAR` 再关这一位、再排整机复位，屏蔽期间再来的故障只记日志、不再写屏蔽行，温恢复把这一位重新打开；`wstat-sig-unsigned`：汇总行的变化签名按有符号 64 位累加时，计数与栅栏号大了之后走进有符号溢出的未定义行为；用例按无符号 64 位、每个计数按 32 位零扩展、模 2^64 的乘加核对签名，输入取开发板实测的栅栏号 87655 与边界设想值；`cpuev-workitem-driver-object`：CPU 事件的工作项绑在 ACPI 的物理设备对象上时，系统的引用保不住本驱动映像，例程返回之前驱动可能被卸载；用例核对例程收到的是 DriverEntry 登记的驱动对象、停止设备时收回工作项，没有登记时不分配工作项、事件只计数，停止时写出计数行；`hard-reset-power-cycle`、`hard-reset-bus-not-idle`：GPU、PMU1、CRU 三块寄存器模型摆出开发板实测的挂死（MCU 停不下、软复位不完成、电源域开着），`ResetFromTimeout` 只脉冲一次复位线，核停下之后先请求 GPU 总线空闲，得到应答才断电再上电、软复位、先写一致性协议再 L2 上电，然后才重载固件；应答不来时撤回请求、不断电、不写 `MCU_CONTROL = AUTO`、进 `BROKEN`；断电期间不访问 GPU 寄存器；`start-leftover-switch-off`：开关 `StartLeftoverHardReset` 为 0（缺省）时残留状态软复位超时即进 `BROKEN`，不脉冲、不发总线空闲请求、不断电；`start-leftover-hard-reset`、`-fails`：开关为 1 时软复位超时后补一次 CRU 硬复位，清掉时核对通过并电源域循环一次，清不掉时只脉冲一次、不断电、进 `BROKEN`；`tdr-softreset-fail-injected`、`-off`：`TdrSoftResetFail` 为 1 时（软复位本身会成功）HardRetry 把结论判为超时，脉冲一次复位线、以总线空闲为闸门断电再上电、重载固件；为 0 时同一个现场不脉冲、不断电；`tdr-softreset-fail-not-tdr`：开关为 1 但 `Tdr.Active` 为 0（硬件调度的引擎自复位现场）时直接调 `RkgResetSteps(HardRetry)`，不注入、不脉冲、不断电；`vopmmu-gpu-power-snapshot`（GPU 断电那一刻显示 IOMMU 读数的诊断）：同一套 PMU/CRU 模型加一块只用数组的 vop_mmu 窗口，按开发板读数摆组 0 `0x32b`（写缺页、IOVA 0、bus id `0x0c`）与组 1 `0x19`；接管探测之前断电、上电都不碰 vop_mmu 窗口；探测之后 `GpuPowerSeqOff` 在总线空闲请求与断电写之前读两组、一笔不写，日志与断电记录逐项是板上读数；GPU 还断着时的交回记录带上断电读数，版本 2 打包 64 字节解包逐项相同，版本 1 的 40 字节照样读回（断电读数为 0）；固件启动失败的三行 `fw: vop_mmu power order` 把 IOVA 0 的写缺页、断电那一刻与此刻分开写；上电之后的交回不带断电读数 |

- 查出生产代码已知缺陷、缺陷尚未修复的用例缺省不运行，打一行 `SKIP <用例>: known driver defect <简述>`。当前没有这样的用例（`test_kmd_sched` 的 `tdr-then-remove` 修好之后缺省运行）。
- 每个测试源文件开头写明它接入哪些生产代码、主机上怎样摆出所需的状态；每个用例前的注释写明它防的是哪种缺陷与输入的开发板实测值。

参数：

| 参数 | 作用 |
|---|---|
| 不带参数 | 缺省开 ASan，编译并运行全部程序与链接探针；`tools\ci\host-ci.py` 即如此调用 |
| `-NoAsan` | 不开 ASan，产物另放 `test\out\kshim\noasan\`；靠 ASan 报错判定的死亡用例（表中退出码为 1 的 4 个）不运行，计入 skipped。只在排查 ASan 本身时用 |
| `-IncludeKnownDefects` | `test_kmd_*` 也运行查出已知缺陷的用例（运行时加参数 `--known-defects`）。当前没有此类用例（`tdr-then-remove` 缺省运行并通过），参数保留给以后查出的已知缺陷 |
| `-Only <程序名,…>` | 只编译、运行列出的程序，例如 `-Only test_kmd_mem`；此时不运行链接探针 |

判定：

- 末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`，退出码 0；`-NoAsan` 时括号内另加 `, no ASan, <k> death case(s) skipped`。`tools\ci\host-ci.py` 与 `test\run-changed.ps1` 按退出码判定，末行只转述。
- 任一程序编译有 warning 或 error、正向用例有 `FAIL` 或没有 `RESULT: PASS`、程序超时（120 秒）、死亡用例两次中有一次不符、链接探针不符时，末行 `SELFTEST-KSHIM: FAIL (<n> ok, <m> FAIL, <w> warnings)`，退出码 1。
- 编译失败时，链接缺的内核函数按 `KSHIM-LINK:` 行逐个写出：在 `test\kshim\` 中实现，或在 `kmd_stub.c`、测试源文件中给出桩函数。

接入新的生产源文件：在 `run-kshim.ps1` 的 `$programs` 中加一项，`Srcs` 写测试源文件；`Driver = $true` 时另链接 `driver\` 下全部 `.c`，`Omit` 写其中改由测试给桩的源文件；测试要调某个源文件里的 `static` 函数时，测试源文件直接 `#include` 这个 `.c`，并把它写进 `Omit`，免得重复定义。生产代码确需区分主机编译的地方用 `#ifdef GPUWIN_HOST_KSHIM`。

## RGA3 与 IEP2 寄存器对照台

对照台把本仓库驱动给 RGA3、IEP2 的写表描述、作业写序与影子页表项编码，与 Linux 厂商内核、MPP 用户态、librga 的同一件事逐项比较。参照代码不抄进仓库，运行时从 ext-src 取出原样编译，结果经 `ref_api.h` 交给主程序。

`run-rga3-oracle.ps1` 依次做三件事：

1. 抽取参照：`python -I test\rga3_oracle\extract_ref.py --ext-src <ext-src> --out test\out\rga3_oracle\gen` 从厂商内核的 rga3、mpp、iommu，MPP 用户态的 iep2 与 librga 按名字取出宏、枚举、结构、数组与函数，每个条目前写 `#line` 指回参照文件的原始行号，写成几份 C 头文件，另写 `manifest.txt` 记每个来源文件的大小与 sha256。内容不变时不重写，未改动的源文件不重编。缺目录、缺文件或缺条目时逐条打印 `MISSING DIR …`、`MISSING FILE …` 或 `MISSING <种类> <名字> in <文件>`，脚本以 `SELFTEST-RGA3-ORACLE: FAIL (reference extraction from <目录> failed (exit <码>))` 结束，退出码 1。
2. 编译：`rga3_oracle.c`、`ref_rga3.c`、`ref_iep2.c`、`ref_iommu.c` 经 `test\hostcl.ps1` 以 `/W4 /WX` 编译链接，缺省开 ASan；有 warning 或 error 时末行 `SELFTEST-RGA3-ORACLE: FAIL (compile failed …)`，退出码 1。
3. 运行 `rga3_oracle.exe`：逐项一行 `ok   <用例>: …` 或 `FAIL <用例>: …`，末行 `RESULT: PASS (<n> ok, <f> FAIL, <s> SKIP)`。

| 用例组 | 核对什么 |
|---|---|
| `rga3.const` | 系统段偏移、中断位、作业常量、命令段范围、地址表与厂商宏一一对应 |
| `rga3.<任务>`（20 个） | 拷贝、格式转换（含 NV12、YUYV、BT.709）、缩放、旋转与镜像、写入目标矩形。每个任务由厂商路径生成 48 个命令值与从模式写序，再核对：随 IOVA 变化的寄存器都在驱动的地址表里，地址表里非 0 的寄存器都随 IOVA 变化；驱动的 `RkgVidValidSubmit` 收这张表；`RkgVidJobStep` 的笔序与厂商从模式的写序逐笔相同；影子页表按厂商的两级下标与反解走一遍，每个地址落到期望的物理页，表项等于厂商编码；字段取值等于 [RGA3 二维加速](../../../external/rk3588-video/rga3.md)写下的格式、朝向、缩放系数、色彩转换与行距。拷贝任务另与探针 `vdecprobe_rga3.h` 的拷贝表逐个比较 48 个值 |
| `iep2.const`、`iep2.<任务>`（5 个） | 同样的四项核对，字段取值对照 [RGA 与 IEP 视频处理的参考](../../../video/d3d11-video/rga-iep/reference.md)的写表；64×64 的两个模式另与探针 `vdecprobe_iep2.h` 的写表逐个比较 60 个值 |
| `mmu` | 寄存器偏移、命令码、`DTE_ADDR` 的读回掩码、强制复位的写值、一组物理地址的编码与反解、一组 IOVA 的两级下标，含开发板实测的读写值 |

参数：

| 参数 | 作用 |
|---|---|
| 不带参数 | 缺省开 ASan，参照取自仓库所在目录旁的 `ext-src`；`tools\ci\host-ci.py` 即如此调用 |
| `-NoAsan` | 不开 ASan，产物另放 `test\out\rga3_oracle\build-noasan\` |
| `-ExtSrc <目录>` | 换参照源码的根目录 |
| `-KnownDiff` | 比对已知与参照不一致、驱动尚未修改的用例，即用例表 `Known` 一格非空的用例；运行时加 `--known-diff --findings <文件>`。这类用例的逐项结果写进 `-Findings` 的文件，不计入 `RESULT` 与末行的条数。屏幕上每个用例输出一行 `KNOWN <用例>: compared with --known-diff, <n> ok, <f> FAIL (not counted in RESULT), details in <文件>`，`RESULT` 之前另有一行 `known-diff: <k> case(s) compared, details in <文件>`。不加时不比对这类用例，各输出一行 `SKIP <用例>: known driver difference <简述>`，计入 `SKIP`。现在没有这类用例 |
| `-Findings <文件>` | 加 `-KnownDiff` 时逐项结果写进该文件，缺省为 `test\out\rga3_oracle\known-diff.txt`。不加 `-KnownDiff` 而单独使用时，末行 `SELFTEST-RGA3-ORACLE: FAIL (-Findings takes effect only together with -KnownDiff)`，退出码 1 |

判定：

- 末行 `SELFTEST-RGA3-ORACLE: PASS (<n> ok, 0 warnings)`，退出码 0。上一行是 `rga3_oracle: <n> ok, 0 FAIL, exit 0 (full log …)`。
- 程序退出码非 0、有 `FAIL` 行或没有以 `RESULT: PASS` 开头的行时，末行 `SELFTEST-RGA3-ORACLE: FAIL (<n> ok, <m> FAIL)`，退出码 1。

## 产物

| 路径 | 内容 |
|---|---|
| `test\out\build\hosttest.exe`、`cl.log` | 编译产物与编译输出 |
| `test\out\fwparse-py.txt` | `tools\fwparse.py` 的解析输出 |
| `test\out\hosttest-fwparse.txt` | `hosttest` 按同一格式打印的解析输出 |
| `test\out\compare.txt` | 逐行与逐字段比对，末行 `TOTAL differences` |
| `test\out\hosttest.txt`、`hosttest-pt.txt` | `hosttest` 的全部输出与页表描述符 |
| `test\out\build\hosttest1.exe`、`cl1.log`、`test\out\hosttest1.txt` | 第二支的编译产物、日志与输出 |
| `test\out\core\build\hosttest_core.exe`、`cl.log` | 纯逻辑库的编译产物与编译输出；`-NoAsan` 时在 `build-noasan\` |
| `test\out\core\hosttest_core.txt` | 纯逻辑库的全部输出，ASan 的报告也在这里 |
| `test\out\kshim\build\<程序>.exe`、`<程序>.cl.log` | 内核垫片各程序的编译产物与编译输出；`-NoAsan` 时整个目录换成 `test\out\kshim\noasan\` |
| `test\out\kshim\<程序>.txt` | 各程序正向用例的全部输出 |
| `test\out\kshim\death\<用例>-clean.txt`、`<用例>-defect.txt` | 死亡用例两次运行的退出码与输出 |
| `test\out\rga3_oracle\gen\` | 抽取的参照头文件与 `manifest.txt` |
| `test\out\rga3_oracle\build\rga3_oracle.exe`、`cl.log` | 对照台的编译产物与编译输出；`-NoAsan` 时在 `build-noasan\` |
| `test\out\rga3_oracle\rga3_oracle.txt` | 对照台的全部输出（逐项 `ok`/`FAIL`/`SKIP` 与 `RESULT` 行） |
| `test\out\rga3_oracle\known-diff.txt` | 加 `-KnownDiff`、未指定 `-Findings` 时，已知差异用例的逐项结果：每个用例以 `[<用例>] known driver difference <简述>` 开头，其后是逐项 `ok`/`FAIL` 行 |

- `test\out\` 不入库。
- 每支的判定行、分组覆盖与新增用例的写法见[判定与覆盖](testing.md)。

## 本目录的文件

- `README.md`：本文件。
- `testing.md`：判定行、分组覆盖的模块，以及新增用例的写法。

## 术语

| 术语 | 指代 |
|---|---|
| 主机测试 | 在开发电脑上编译并运行的测试，不访问开发板 |
| 纯逻辑库 | 不含内核头、能编进 x64 用户态程序的驱动源码 |
| 组 | `hosttest_core` 输出里的一节，用 `Section()` 起头，例如 `KMD-MEM-VM vamap` |
| 本机内核垫片（kshim） | `test\kshim\` 下在主机用户态实现内核原语、并检查内核规则的代码 |
| 寄存器对照台 | `test\rga3_oracle\` 下把驱动的写表描述与厂商参照代码的结果逐项比较的测试程序 |
| 死亡用例 | 故意带上一处缺陷运行、要求 kshim 或 ASan 以指定退出码报出的用例；同一用例去掉缺陷再运行一次，要求正常退出 |
