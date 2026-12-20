# 曲面细分与几何的探针的测试

本文件写 `-pipe` 与 `-tess` 的自测命令、判据与验证记录。

## 编译

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x86
```

结果：三次退出码 0，`fl11probe.exe` 0 警告，末行 `BUILD-TESTS PASS arch=<架构> programs=<n> warnings=0 machine=<X64/ARM64/X86>`。产物在 `mesa\tests\out\<架构>\fl11probe.exe`。

单编这一个程序时加 `-Only fl11probe`；在工作树（槽位）里编要加 `-Src <主仓库>\mesa\src\mesa-26.0.8`，Vulkan 头文件只在主仓库那份里，工作树没有 `mesa\src`。

## 电脑上的比对

```
mesa\tests\out\x64\fl11probe.exe -warp -pipe
mesa\tests\out\x86\fl11probe.exe -warp -pipe
mesa\tests\out\x64\fl11probe.exe -warp
mesa\tests\out\x64\fl11probe.exe -warp -cs -uav -sm5
mesa\tests\out\x64\fl11probe.exe -warp -cs -uav -sm5 -pipe
mesa\tests\out\x64\fl11probe.exe -warp -tess
```

判据：`TEST …` 行没有 FAIL；末行 `RESULT … fail=0`。`-tess` 一项另判 `skip=0`（十二项都不走 SKIP 规则才有结果可读回）。`gs_stream` 在探测判定设备的多流流输出不稳定时记 SKIP 并写细节（见 [README](README.md) 的"实测基线"）；其余项不 SKIP。

本项目的设备（电脑上的整链，进程设 `RK_UMD_FL11='1'` 与 `RK_UMD_ALLOW='fl11probe.exe'`）：

```
mesa\tests\out\x64\fl11probe.exe -swdll <x64 用户态驱动 DLL> -pipe
mesa\tests\out\x64\fl11probe.exe -swdll <x64 用户态驱动 DLL> -tess
```

判据随对应功能合入的进度走：功能已合入的项判 PASS；功能未合入的项 FAIL 或按探测规则 SKIP（细节写明哪一步与返回码），对应功能的验收以驱动侧单测与上板为准。`-tess` 在软件屏上没有能执行细分的被测设备——软件屏（softpipe）没有外壳与域阶段——整组按 SKIP 规则记 SKIP，判据是十二项都记 SKIP、原因行写 `CreateHullShader` 的返回码、进程不崩溃、无模态弹窗。

## 开发板

给探针进程设 `RK_UMD_FL11=1`（放行按缺省策略，未列在 `rk_umd_deny.txt` 的进程都放行），运行 `fl11probe -pipe` 与 `fl11probe -tess`，判 `RESULT` 行 `fail=0 skip=0` 且 `fl=11_0`；同时 `-cs`、`-uav`、`-sm5` 的结果不变。`-tess` 的 `skip=0` 意味着三条分阶段探测都没命中：两个设备都建成了外壳与域着色器，也都建成了由 `ds_5_0` 字节码建的流输出对象。

## 验证记录

开发板上的 `-tess` 结果（曲面细分驱动路径的判据）：

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-08 | 30.0.1108.543 | 设 `RK_UMD_FL11=1` 运行 `-tess`：`pass=13 fail=1`；不设开关运行 `-cs -uav -sm5 -pipe -tess`：`pass=46 fail=1`；没有断言；只剩 `tess_primid` 光栅化像素 `(21,0) got 0x40 want 0xbf`（流输出记录与参照一致） |
| 2026-11-08 | 30.0.1108.649 | ARM64、x64 设 `RK_UMD_FL11=1` 运行 `-tess` 都是 `RESULT pass=14 fail=0`，不设开关运行 `-cs -uav -sm5 -pipe -tess` 都是 `pass=47 fail=0`，断言 0。通过 |

电脑上的结果：

| 日期 | 环境 | 结论 |
|---|---|---|
| 2026-11-03 | 电脑，`build-tests.ps1` 三架构 | x64、arm64、x86 三次退出码 0，0 警告 |
| 2026-11-03 | 电脑，`-warp -pipe`（x64，连续运行 5 遍） | 当时八项为 `pass=10 fail=0 skip=0 exit=0 fl=11_0`，5 遍结果一致；加入 `inst_base` 后表列九项，按项数与框架自检计为 `pass=11 fail=0 skip=0`（未重跑） |
| 2026-11-03 | 电脑，`-warp`（缺省三项 smoke）、`-warp -cs -uav -sm5`、`-warp -cs -uav -sm5 -pipe` | `pass=5 fail=0`、`pass=27 fail=0`、`pass=35 fail=0`，既有组不受影响 |
| 2026-11-03 | 电脑，`-swdll` 整链（x64 用户态驱动，`RK_UMD_FL11=1`） | `pass=6 fail=3 skip=1`：`ind_draw_idx`、`ind_so`、`gs_inst`、`min_lod` PASS；`gs_stream` SKIP（驱动对多流流输出对象的建设回 `E_OUTOFMEMORY`，探测按规则记 SKIP）；`ind_draw` 第二遍（计算着色器写参数）与 `ind_gs`（绑几何着色器的间接绘制）被测侧不落地；`so_stat_stream` 被测侧建顶点着色器回 `E_OUTOFMEMORY`。三项随对应功能合入后重新运行 |
| 2026-11-03 | 电脑，最终轮：`-swdll` 整链（x64 用户态驱动 DLL `20261103-152141-x4umd`，相关分组已全部合入，`RK_UMD_FL11=1`）；探针入口加了无人值守弹窗抑制 | `-pipe`：`RESULT pass=7 fail=3 skip=0 exit=1`。`gs_stream` 已转 PASS；`min_lod` 走"资源值不生效"分支 PASS（软屏链上 `SetResourceMinLOD` 的调用没到 UMD：详细日志零条入口行）；三项 FAIL 的证据见 [README](README.md) 实测基线表（`ind_draw` 第二遍参数不落地、`ind_gs` 透传三角形 GS 不落地、`so_stat_stream` 流 0 缓冲混入流 1 的记录）。同轮核对 `-cs` `pass=11 fail=0`、`-uav` `pass=12 fail=0`、`-sm5` `pass=6 fail=1 skip=1`（`sm5_eval` SKIP、`sm5_gather` FAIL 与 2026-11-02 行同），`-warp -pipe` 仍 `pass=10 fail=0`。弹窗抑制：`_set_error_mode(_OUT_TO_STDERR)` + `_CrtSetReportMode(_CRT_ASSERT, DEBUG\|FILE→STDERR)` + `SetErrorMode(FAILCRITICALERRORS\|NOGPFAULTERRORBOX)`，UCRT 经 api-ms-win-crt 动态链接、报告状态进程级共享，UMD DLL 里的断言同样只进 stderr；加弹窗抑制后的一轮 5 次 `-swdll` 运行全程无模态弹窗，软屏解释器也没有断言（无子测试触发，`sm5_call` PASS）——按"软屏解释器限制"记 SKIP 的处理没有用到 |
| 2026-11-04 | 电脑，`-warp -tess`（x64，同一份程序连续 3 遍） | `RESULT pass=5 fail=0 skip=0 exit=0 fl=11_0`，三项全 PASS，38 组两边的记录数逐组相同；同轮核对 `-warp -pipe` 与 `-warp -cs -uav -sm5`，与本表 2026-11-03 的 `pass=10 fail=0` 与 `pass=27 fail=0` 两行逐字节相同。输出原文见下一节 |
| 2026-11-04 | 电脑，`build-tests.ps1 -Only fl11probe` 三架构（x64、arm64、x86，`-Src` 指主仓库的 `mesa\src\mesa-26.0.8`） | 三次退出码 0，末行都是 `warnings=0`，machine 分别是 X64、ARM64、X86 |
| 2026-11-04 | 电脑，`-swdll -tess`（x64 用户态驱动 DLL `20261104-113054-x4umd`，`RK_UMD_FL11=1` 与 `RK_UMD_ALLOW=fl11probe.exe`） | `RESULT pass=2 fail=0 skip=3 exit=0 fl=11_0 adapter="swdll:rk3588gpu_umd_x64.dll"`：三项整组 SKIP，原因行都是 `dut CreateHullShader hr=0x8007000e`（`E_OUTOFMEMORY`，软件屏没有外壳与域阶段）。进程正常结束、无模态弹窗。输出原文见下一节 |
| 2026-11-04 | 电脑，判据改动后重新运行（`tess_domain_so` 改为任一组两边都不出记录即判 FAIL 并写明组名）：`build-tests.ps1 -Only fl11probe` 三架构（`-Src` 指主仓库的 `mesa\src\mesa-26.0.8`）与 `-warp -tess`、`-warp -pipe`、`-warp -cs -uav -sm5`、`-swdll -tess` | 三架构退出码 0、末行 `warnings=0`；`-warp -tess` 还是 `RESULT pass=5 fail=0 skip=0 exit=0 fl=11_0`，38 组都出记录（合计 205051 条，没有一组两边同空）；`-warp -pipe` 与 `-warp -cs -uav -sm5` 与改动前逐字节相同；`-swdll -tess` 还是三项 SKIP、`pass=2 fail=0 skip=3`、进程正常结束 |
| 2026-11-04 | 电脑，加入第二组四项后：`build-tests.ps1 -Only fl11probe -Src 主仓库\mesa\src\mesa-26.0.8` 三架构（x64、arm64、x86）与 `-warp -tess`（同一份程序连续 3 遍）、`-warp -pipe`、`-warp -cs -uav -sm5`、`-swdll -tess`（DLL `20261104-113054-x4umd`，`RK_UMD_FL11=1` 与 `RK_UMD_ALLOW=fl11probe.exe`） | 三架构退出码 0、末行 `warnings=0`（machine X64/ARM64/X86）；`-warp -tess` 七项全 PASS，`RESULT pass=9 fail=0 skip=0 exit=0 fl=11_0`，3 遍一致；`tess_cp` 六份外壳各 72 条（432 条）、`tess_primid` 6 个补丁 432 条且 `hs==ds yes`、`tess_raster` 因子 4 与 8 每字节差 ≤ 1 且整幅覆盖、`tess_winding` 八区域各自满色或全黑；`-warp -pipe`（`pass=10`）与 `-warp -cs -uav -sm5`（`pass=27`）与本表 2026-11-04 两行逐字节相同；`-swdll -tess` 七项整组 SKIP、`pass=2 fail=0 skip=7`、原因行 `dut CreateHullShader hr=0x8007000e`、进程正常结束无模态弹窗 |
| 2026-11-04 | 电脑，第二组四项按验收清单小修后（`tess_primid` 改回真实例化并把逐实例数据加到域输出、`tess_winding` 补"至少一个区域满色"下限并修顶点缓冲字节数、`tess_raster` 因子 8 两边各比一遍、`hs==ds` 不一致判 FAIL、`ps_pid` 改三档可区分色）：`build-tests.ps1 -Only fl11probe -Src 主仓库\mesa\src\mesa-26.0.8` 三架构与 `-warp -tess`（连续 3 遍）、`-warp -pipe`、`-warp -cs -uav -sm5`、`-swdll -tess` | 三架构退出码 0、末行 `warnings=0`（machine X64/ARM64/X86）；`-warp -tess` 七项全 PASS，`RESULT pass=9 fail=0 skip=0 exit=0 fl=11_0`，3 遍一致；`tess_primid` 3 补丁 × 2 实例实测两边各 432 条、`hs==ds yes`、补丁号逐实例从 0 起算（`NOTE` 行 `inst 16: pid 0..2, inst 32: pid 0..2`）；`tess_winding` 八区域各自满色或全黑、至少一区满色；`-warp -pipe` 与 `-warp -cs -uav -sm5` 与上一行逐字节相同；`-swdll -tess` 七项整组 SKIP、`pass=2 fail=0 skip=7`、进程正常结束无模态弹窗 |
| 2026-11-04 | 电脑，加入第三组五项后：`build-tests.ps1 -Only fl11probe -Src 主仓库\mesa\src\mesa-26.0.8` 三架构（x64、arm64、x86）与 `-warp -tess`（同一份程序连续 3 遍）、`-warp -pipe`、`-warp -cs -uav -sm5`、`-swdll -tess`（DLL `20261104-113054-x4umd`，`RK_UMD_FL11=1` 与 `RK_UMD_ALLOW=fl11probe.exe`） | 三架构退出码 0、末行 `warnings=0`（machine X64/ARM64/X86）；`-warp -tess` 十二项全 PASS，`RESULT pass=14 fail=0 skip=0 exit=0 fl=11_0`，3 遍一致；`tess_idx` 两个索引宽度各 96 条且控制点 z 的和恰 18.0、`tess_inst` 两个绘制各 576 条（起始实例 1 取槽 1..3，`NOTE` 读数 `val 20: pid 0..1, val 30: pid 0..1, val 40: pid 0..1`）、`tess_indirect` 四个绘制各 576 条（间接 == 直接、两边一致）、`tess_gs` 透传 96 / 放大 ×2 与 `[instance(2)]` 各 192 / 两个流各 32 条（标记都在声明范围内）、`tess_so` 截断缓冲实测截在 99 条（参照设备按三角形粒度截断，两边一致）、统计 w/n = 33/64 只打印、`DrawAuto` 再画 99 条与截断缓冲逐位一致；`-warp -pipe` 与 `-warp -cs -uav -sm5` 与本表 2026-11-04 两行逐字节相同；`-swdll -tess` 十二项整组 SKIP、`pass=2 fail=0 skip=12`、原因行 `dut CreateHullShader hr=0x8007000e`、进程正常结束无模态弹窗。调试记录：`tess_gs` 的流输出声明首版写 `GSV0..GSV3` 回 `E_INVALIDARG`——fxc 把尾随数字拆成语义序号，声明要写 "GSV"+序号；两个流的声明首版把流 1 指到输出槽 0 同样回 `E_INVALIDARG`，每个流一个输出槽（均见 [README](README.md) 实测基线与 [design.md](design.md)） |
| 2026-11-05 | 电脑，收尾复核（x64 程序；`-swdll` 用 x64 用户态驱动 DLL `20261105-133242-x4umd`，`RK_UMD_FL11=1` 与 `RK_UMD_ALLOW=fl11probe.exe`） | `-warp -tess` 十二项全 PASS，`RESULT pass=14 fail=0 skip=0 exit=0 fl=11_0`；`-swdll -tess` 十二项整组 SKIP，`RESULT pass=2 fail=0 skip=12 exit=0 fl=11_0 adapter="swdll:rk3588gpu_umd_x64.dll"`，原因行 `dut CreateHullShader hr=0x8007000e`，进程正常结束、无模态弹窗。两份输出的判据行与本表 2026-11-04 的两行逐行相同，只有 `-swdll:` 那一行的 DLL 路径不同；探针本身未改，不需要重编 |

## `-tess` 的输出原文

`mesa\tests\out\x64\fl11probe.exe -warp -tess`（本机上只有 WARP 能执行细分；三遍一致，这里是一遍的判据行全文，程序版本行、`fl requested`、`-warp:` 与五行 `adapter[n]` 列表照打、内容同 `-warp -pipe`，本节不重复）。`tess_primid` 在 `TEST` 行之前另有一行 `NOTE tess_primid ref px (<x>,<y>): SV_PrimitiveID color 0x.., domain patch id color 0x.. (ref does not deliver the patch id to the pixel shader; R is not compared with ref)`，写参照的 R 与 G 不同的第一个像素；下面的原文不含这一行：

```
TEST compare_selfcheck  PASS bytes / bytes_tol / f32_tol / set
TEST device_created     PASS dut=11_0 ref=11_0
NOTE tess_domain_so tri/integer/fac-all-1: dut 3 records (ok), ref 3 records (ok)
NOTE tess_domain_so tri/integer/fac-distinct: dut 135 records (ok), ref 135 records (ok)
NOTE tess_domain_so tri/integer/fac-all-64: dut 18432 records (ok), ref 18432 records (ok)
NOTE tess_domain_so tri/pow2/fac-all-1: dut 3 records (ok), ref 3 records (ok)
NOTE tess_domain_so tri/pow2/fac-distinct: dut 135 records (ok), ref 135 records (ok)
NOTE tess_domain_so tri/pow2/fac-all-64: dut 18432 records (ok), ref 18432 records (ok)
NOTE tess_domain_so tri/fractional_odd/fac-all-1: dut 3 records (ok), ref 3 records (ok)
NOTE tess_domain_so tri/fractional_odd/fac-distinct: dut 189 records (ok), ref 189 records (ok)
NOTE tess_domain_so tri/fractional_odd/fac-all-64: dut 17859 records (ok), ref 17859 records (ok)
NOTE tess_domain_so tri/fractional_even/fac-all-1: dut 18 records (ok), ref 18 records (ok)
NOTE tess_domain_so tri/fractional_even/fac-distinct: dut 138 records (ok), ref 138 records (ok)
NOTE tess_domain_so tri/fractional_even/fac-all-64: dut 18432 records (ok), ref 18432 records (ok)
NOTE tess_domain_so quad/integer/fac-all-1: dut 6 records (ok), ref 6 records (ok)
NOTE tess_domain_so quad/integer/fac-distinct: dut 216 records (ok), ref 216 records (ok)
NOTE tess_domain_so quad/integer/fac-all-64: dut 24576 records (ok), ref 24576 records (ok)
NOTE tess_domain_so quad/pow2/fac-all-1: dut 6 records (ok), ref 6 records (ok)
NOTE tess_domain_so quad/pow2/fac-distinct: dut 216 records (ok), ref 216 records (ok)
NOTE tess_domain_so quad/pow2/fac-all-64: dut 24576 records (ok), ref 24576 records (ok)
NOTE tess_domain_so quad/fractional_odd/fac-all-1: dut 6 records (ok), ref 6 records (ok)
NOTE tess_domain_so quad/fractional_odd/fac-distinct: dut 258 records (ok), ref 258 records (ok)
NOTE tess_domain_so quad/fractional_odd/fac-all-64: dut 23814 records (ok), ref 23814 records (ok)
NOTE tess_domain_so quad/fractional_even/fac-all-1: dut 24 records (ok), ref 24 records (ok)
NOTE tess_domain_so quad/fractional_even/fac-distinct: dut 252 records (ok), ref 252 records (ok)
NOTE tess_domain_so quad/fractional_even/fac-all-64: dut 24576 records (ok), ref 24576 records (ok)
NOTE tess_domain_so isoline/integer/fac-all-1: dut 2 records (ok), ref 2 records (ok)
NOTE tess_domain_so isoline/integer/fac-distinct: dut 12 records (ok), ref 12 records (ok)
NOTE tess_domain_so isoline/integer/fac-all-64: dut 8192 records (ok), ref 8192 records (ok)
NOTE tess_domain_so isoline/pow2/fac-all-1: dut 2 records (ok), ref 2 records (ok)
NOTE tess_domain_so isoline/pow2/fac-distinct: dut 12 records (ok), ref 12 records (ok)
NOTE tess_domain_so isoline/pow2/fac-all-64: dut 8192 records (ok), ref 8192 records (ok)
NOTE tess_domain_so isoline/fractional_odd/fac-all-1: dut 2 records (ok), ref 2 records (ok)
NOTE tess_domain_so isoline/fractional_odd/fac-distinct: dut 12 records (ok), ref 12 records (ok)
NOTE tess_domain_so isoline/fractional_odd/fac-all-64: dut 8064 records (ok), ref 8064 records (ok)
NOTE tess_domain_so isoline/fractional_even/fac-all-1: dut 4 records (ok), ref 4 records (ok)
NOTE tess_domain_so isoline/fractional_even/fac-distinct: dut 16 records (ok), ref 16 records (ok)
NOTE tess_domain_so isoline/fractional_even/fac-all-64: dut 8192 records (ok), ref 8192 records (ok)
NOTE tess_domain_so tri/point/fac-all-4: dut 19 records (ok), ref 19 records (ok)
NOTE tess_domain_so quad/point/fac-all-4: dut 25 records (ok), ref 25 records (ok)
TEST tess_domain_so     PASS 38 groups, 205051 records total: dut == ref bitwise after sorting, sentinel tail kept, domain coordinates sane
NOTE tess_cull tri/integer/factor 0,-1,NaN,4: dut 72 records (ok), ref 72 records (ok)
TEST tess_cull          PASS patches with an outer factor of 0, -1 and NaN produced no records; patch 3 72 records, dut == ref bitwise
TEST tess_stats         PASS HSInvocations dut=ref=2; DSInvocations dut=144 ref=144, CInvocations dut=48 ref=48, IAPrimitives dut=2 ref=2 (printed, not judged)
NOTE tess_cp ncp=1: dut 72 records (ok), ref 72 records (ok)
NOTE tess_cp ncp=3: dut 72 records (ok), ref 72 records (ok)
NOTE tess_cp ncp=4: dut 72 records (ok), ref 72 records (ok)
NOTE tess_cp ncp=16: dut 72 records (ok), ref 72 records (ok)
NOTE tess_cp ncp=32: dut 72 records (ok), ref 72 records (ok)
NOTE tess_cp ncp=3 passthrough: dut 72 records (ok), ref 72 records (ok)
TEST tess_cp            PASS 6 hulls (cp 1/3/4/16/32 control-point rewrite + patch-constant fork, and passthrough), 432 records total: dut == ref bitwise after sorting, non-empty
TEST tess_raster        PASS quad/integer, factor 4 and 8 identical within tol 1, full coverage, dut == ref at both factors
TEST tess_winding       PASS tri domain cw/ccw x cull back/front x FrontCounterClockwise: each region solid or culled, at least one region drawn, dut == ref bitwise
NOTE tess_primid 3 patches x 2 instances: dut 432 records (ok), ref 432 records (ok), hs==ds yes, inst 16: pid 0..2, inst 32: pid 0..2
TEST tess_primid        PASS 3 patches x 2 instances (DrawInstanced, per-instance data 16/32 via control points): SO 432 records dut == ref bitwise, hs==ds yes; raster G/B/A dut == ref, R not judged (-warp), 3 patch colors
NOTE tess_idx start=4 base=-2 16-bit index: dut 96 records (ok), ref 96 records (ok)
NOTE tess_idx start=4 base=-2 32-bit index: dut 96 records (ok), ref 96 records (ok)
TEST tess_idx           PASS DrawIndexed start index 4, base vertex -2 (elements 2..5, control-point z sum 18), 16-bit and 32-bit index buffers: dut == ref bitwise after sorting, sum exact
NOTE tess_inst ninst=3 startinst=1: di dut 576 records (ok), ref 576 records (ok); dii dut 576 records (ok), ref 576 records (ok)
NOTE tess_inst per-instance TW and pid range (start instance 1 reads slots 1..3): val 20: pid 0..1, val 30: pid 0..1, val 40: pid 0..1
TEST tess_inst          PASS DrawInstanced and DrawIndexedInstanced, 3 instances, start instance 1 (per-instance values 20/30/40 via control points): dut == ref bitwise after sorting, di == dii, start-instance slots exact
NOTE tess_indirect ninst=3 startinst=1: di dir/ind dut 576/576 records, ref 576/576; dii dir/ind dut 576/576 records, ref 576/576
TEST tess_indirect      PASS DrawInstancedIndirect {8,3,0,1} and DrawIndexedInstancedIndirect {8,3,0,0,1} with args written by CS via UAV: indirect == direct bitwise on both sides, dut == ref on all four draws
    tess_so stats: w/n = 33/64 (printed, not judged)
    tess_so stats: w/n = 33/64 (printed, not judged)
NOTE tess_so trunc buffer cap 100 records (192 drawn): dut 99 records (ok), ref 99 records (ok); DrawAuto capture: dut 99 records (ok), ref 99 records (ok)
TEST tess_so            PASS truncation buffer holds 99 of 192 records (cap 100), dut == ref bitwise; DrawAuto redrew 99 point records, capture == truncation buffer bitwise
NOTE tess_gs passthrough: dut 96 records (ok), ref 96 records (ok)
NOTE tess_gs amplify x2: dut 192 records (ok), ref 192 records (ok)
NOTE tess_gs instance(2): dut 192 records (ok), ref 192 records (ok)
NOTE tess_gs two streams: s0 dut 32 records (ok), ref 32 records (ok); s1 dut 32 records (ok), ref 32 records (ok)
TEST tess_gs            PASS 4 geometry shaders (passthrough, amplify x2, [instance(2)], two streams) after tessellation: dut == ref bitwise after sorting, non-empty, gs markers as declared
RESULT pass=14 fail=0 skip=0 exit=0 fl=11_0 ref=WARP adapter="Microsoft Basic Render Driver"
```

`mesa\tests\out\x64\fl11probe.exe -swdll <x64 用户态驱动 DLL> -tess`（进程设 `RK_UMD_FL11=1` 与 `RK_UMD_ALLOW=fl11probe.exe`；DLL 是最近一次 x64 驱动构建 `20261105-133242-x4umd` 那一份，只读使用；程序版本行与五行 `adapter[n]` 列表照打（`fl requested` 与 `-swdll:` 两行照录），同上面一份）：

```
    fl requested: 11_0
    -swdll: <仓库根目录>\mesa\out\20261105-133242-x4umd\x64\rk3588gpu_umd_x64.dll (RK_D3D10_SW=1 set for this process)
NOTE: -t 60000 ms too tight for -swdll; watchdog raised to 120000 ms
TEST compare_selfcheck  PASS bytes / bytes_tol / f32_tol / set
TEST device_created     PASS dut=11_0 ref=11_0
TEST tess_domain_so     SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_cull          SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_stats         SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_cp            SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_raster        SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_winding       SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_primid        SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_idx           SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_inst          SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_indirect      SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_gs            SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
TEST tess_so            SKIP dut CreateHullShader hr=0x8007000e (hull shaders unavailable on this device)
RESULT pass=2 fail=0 skip=12 exit=0 fl=11_0 ref=WARP adapter="swdll:rk3588gpu_umd_x64.dll"
```

`-tess` 在 WARP 上的三条必需接法（缺一条就一条记录都不出，负载按它写）：绑顶点着色器、把 `ds_5_0` 建的流输出对象绑在几何着色器槽、解绑渲染目标与像素着色器；依据见 [design.md](design.md) 的 `-tess` 一段。

第二组四项的本机 WARP 实测接法（负载照它写，依据见 [design.md](design.md) 的"第二组四项的设计"与 README 实测基线）：`tess_cp` 的外壳按"fxc 能编出的形态"写——控制点阶段改写 + 补丁常量 fork（编出的字节码没有 join 阶段，源码里的分叉/合并函数不被引用、不进字节码）；`tess_primid` 走真实例化（3 补丁 × 2 实例、`DrawInstanced(9, 2, 0, 0)`、逐实例数据绑在槽 1 步进 1、经控制点进域输出），本机 WARP 实测两边出记录且一致，补丁号在实例间的口径（逐实例从 0 起算）见 README 实测基线；`tess_primid` 无几何着色器的光栅绘制要控制点铺成非零面积（三点共线时不落像素）。画进离屏目标的内容：`tess_raster` 是一张域坐标的线性渐变（R=`u`、G=`v`、B 恒 0.5）、`tess_winding` 是八个 8×8 满色/全黑方块、`tess_primid` 是三个按图元号分三档红色的方块——都是整幅静态图，目标不呈现、无随时间变化的内容，不触防闪烁规则（`docs/testing/display-safety.md`）。

第三组五项的本机 WARP 实测接法（负载照它写，依据见 [design.md](design.md) 的"第三组五项的设计"与 README 实测基线）：`tess_idx` 的域输出捕控制点 z 的和（取数下标错了和就变，判据锁 18.0）；`tess_inst` 与 `tess_indirect` 的逐实例值经控制点进域输出的 `TW`，起始实例 1 的取数偏移与补丁号口径从 `NOTE` 读数判（本机 WARP 取槽 1..3、补丁号逐实例从 0 起算）；`tess_indirect` 的参数缓冲由计算着色器经 R32_UINT 有类型 UAV 写（`DRAWINDIRECT_ARGS` 不与结构化、原始视图的杂项组合）；`tess_gs` 的流输出声明按字节码签名写 "GSV"+语义序号（源码里的 `GSV0..GSV3` 被 fxc 拆开，声明写 `GSV0` 回 `E_INVALIDARG`）、两个流各占一个输出槽（流 1 写槽 0 回 `E_INVALIDARG`）、多流输出拓扑必须是点表（fxc 的 X4592）、不绑渲染目标；`tess_so` 的截断缓冲带顶点缓冲绑定（流输出目标与顶点输入不能同时绑，写完解绑再 `DrawAuto`），DrawAuto 经顶点着色器字节码建的只做流输出的对象落进第二个缓冲（`POSITION` 四个分量整条捕获），点不画进渲染目标；参照设备按输出拓扑的三角形粒度截断（实测 99 条，统计 w/n = 33/64 按图元计），判据按两边一致判。本组全部负载仍是离屏读回，无可见画面。

## 待办

- `fl11probe.c` 里细分组的 12 处数据行写 `NOTE <项名> …`，规范口径是 `NOTE: <项名> …`；这 12 处前缀待替换。改动只是前缀，判定不读这些行，依据见[探针公共框架与 WARP 比对](../probe-framework/README.md)的"判据与输出"一节。
- 探针源码里 `tess_idx` 的两处算例注释（`HLSL_TESS_DS_IDX` 定义之前、`t_tess_idx` 的函数头）按 [design.md](design.md) 的"第三组五项的设计"一节书写：正确取值是和 18.0，起始索引没生效取到元素 0..3 是 10.0，基础顶点按无符号计（-2 当 `0xFFFFFFFE`）取到越界或别的块。元素 6..9 的 z 和是 34.0，不是 30.0，不能作为错法的取值写出。这两处只涉注释，代码与程序输出不变。

