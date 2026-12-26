---
id: TST-HOST-DISP
title: 显示单元测试
paths:
  - test/run-disp.ps1
  - test/hosttest_disp.c
  - test/disp/hosttest_disp.h
  - test/disp/test_vop.c
  - test/disp/test_path.c
  - test/disp/test_port0.c
  - test/disp/test_hdmi.c
  - test/disp/test_link.c
  - test/disp/test_irq.c
  - test/disp/test_flip.c
  - test/disp/test_cursor.c
  - test/disp/test_color.c
  - test/disp/test_power.c
  - test/edid_test.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_pool.c
  - test/disp/mpo_check.c
  - test/disp/mpo_win.c
  - test/disp/mpo_flip.c
  - test/disp/mpo_cluster.c
  - test/hosttest_ctm.c
  - test/hosttest_ddcci.c
  - test/hosttest_s3d.c
  - test/hosttest_hwfq.c
  - test/hosttest_vrr.c
  - driver/dispout_pll.c
  - driver/dispout_edid.c
  - driver/dispout_regs.h
  - driver/dispout_hdptx.h
  - driver/dispout_hpd.h
  - driver/dispout_hdmiqp.h
  - driver/dispout_edid.h
  - driver/dispout_ddcci.h
---
# 显示单元测试

本模块在电脑上用 MSVC 编译显示输出的纯函数，再逐条核对结果。测试不加载驱动，不访问开发板。

## 职责

`test/run-disp.ps1` 编译并运行 8 个测试程序，全部通过才输出 `SELFTEST-DISP: PASS`，判定见[测试 › 看哪一行算通过](testing.md#看哪一行算通过)：

| 程序 | 测试源文件 | 链接的驱动源文件 | 测什么 |
|---|---|---|---|
| `hosttest_disp` | `test/hosttest_disp.c`、`test/disp/test_*.c` | `dispout_calc.c`、`dispout_ctm_calc.c`、`dispout_pll.c`、`dispout_edid.c`、`dispout_s3d_calc.c`、`dispout_diag_calc.c` | 显示输出的纯函数，按子系统分节 |
| `edid_test` | `test/edid_test.c` | `dispout_edid.c`、`dispout_s3d_calc.c` | EDID 校验、解析与确定性模糊循环 |
| `hosttest_mpo` | `test/hosttest_mpo.c`、`test/disp/mpo_*.c` | `dispout_mpo_calc.c`、`dispout_calc.c` | 多平面叠加：图层池规划、能力与配置核对、窗口、翻页与完成上报、YUV 平面、滤波与合成后缩放 |
| `hosttest_ctm` | `test/hosttest_ctm.c` | `dispout_ctm_calc.c`、`dispout_calc.c` | 色彩变换矩阵 |
| `hosttest_ddcci` | `test/hosttest_ddcci.c` | 无（纯函数在 `dispout_ddcci.h`） | DDC/CI 传输 |
| `hosttest_s3d` | `test/hosttest_s3d.c` | `dispout_s3d_calc.c`、`dispout_calc.c` | 立体 3D |
| `hosttest_hwfq` | `test/hosttest_hwfq.c` | `dispout_hwfq_calc.c` | 硬件翻转队列 |
| `hosttest_vrr` | `test/hosttest_vrr.c` | `dispout_vrr_calc.c` | 可变刷新率、呈现时长与周期帧通知 |

- 缺省开 AddressSanitizer：8 个程序的编译与链接都加 `/fsanitize=address`，连同被测的驱动源文件。`-NoAsan` 全部不开，产物另放 `build-noasan\`，与缺省的 `build\` 互不覆盖。
- 作为 `test/run.ps1` 的 `disp` 一组参与整套主机自测；`test/run.ps1` 不带 `-NoAsan` 调用本脚本。生成驱动包脚本在自测不过时停下。

## 边界

- 只测纯函数。中断服务、寄存器读写、DDI 编排要内核环境和硬件，不在本测试范围内；它们的判据写在各被测模块的 `testing.md` 与开发板验证记录里。显示翻页等状态机在本机内核垫片上的测试归 [GPU 内核驱动单元测试](../kmd-unit/README.md#本机内核垫片测试)。
- 不启动驱动、不读注册表、不复制文件到开发板。
- 每节输入什么、期望什么结果，主要写在各被测模块的文档里；模块文档没写的，看测试源码各节开头的注释。本目录只写测试程序本身怎样用、怎样加。
- 被测的纯函数文件不许包含 `rk3588gpu.h` 与 `ntddk.h`。能在 x64 用户态编过，就满足这条约束。

## 代码位置

| 文件 | 内容 |
|---|---|
| `test/run-disp.ps1` | 编译、运行、判定与产物 |
| `test/hosttest_disp.c` | `hosttest_disp` 的主文件：检查骨架（`Check`、`Section`、分节小计）、几个跨节共用的辅助与 `main`；`main` 的调用顺序就是输出顺序 |
| `test/disp/hosttest_disp.h` | `test/disp/` 各源文件共用的 SDK 与驱动头包含、常量、类型、辅助函数与各节入口的原型 |
| `test/disp/test_*.c` | `hosttest_disp` 各节的用例，按子系统分 10 份：`test_vop.c`、`test_path.c`、`test_port0.c`、`test_hdmi.c`、`test_link.c`、`test_irq.c`、`test_flip.c`、`test_cursor.c`、`test_color.c`、`test_power.c` |
| `test/edid_test.c` | EDID 校验、解析、VIC 查表与模糊循环 |
| `test/hosttest_mpo.c` | `hosttest_mpo` 的骨架：检查骨架（`Check`、`Section`、分节小计）、影子寄存器夹具与 `main`；`main` 的调用顺序就是输出顺序 |
| `test/disp/hosttest_mpo.h` | `hosttest_mpo` 各源文件共用的包含、板上读数宏、影子寄存器的外部声明、跨文件辅助与各节入口的原型（头名照 `hosttest_disp.h` 的先例） |
| `test/disp/mpo_*.c` | `hosttest_mpo` 各节的用例，按主题分 5 份：`mpo_pool.c`（图层池、层序、槽划分、能力与缺省值、池寄存器）、`mpo_check.c`（配置核对、源端口、合成后缩放、图层分配与层窗口）、`mpo_win.c`（窗口、使能、路径映射、YUV 格式与窗口、滤波与翻页质量）、`mpo_flip.c`（翻页、关闭、垂直同步、DDI 计数、提交与等待、拒绝、桌面层与复位）、`mpo_cluster.c`（簇窗口与 AFBC、桌面层、CLUSTER0 与 DP HDR 桌面）；文件名不用 `test_` 前缀，免得被 `hosttest_disp` 的 `test\disp\test_*.c` 收进去 |
| `test/hosttest_ctm.c`、`test/hosttest_ddcci.c`、`test/hosttest_s3d.c`、`test/hosttest_hwfq.c`、`test/hosttest_vrr.c` | 其余 5 个程序，各自带一套 `Section`/`Check` 与 `main` |
| `driver/dispout_*calc.c`、`driver/dispout_pll.c`、`driver/dispout_edid.c` | 被测的纯函数实现，见上表 |
| `driver/dispout_regs.h`、`driver/dispout_hdptx.h`、`driver/dispout_hpd.h`、`driver/dispout_hdmiqp.h`、`driver/dispout_edid.h`、`driver/dispout_ddcci.h` 等 | 被测的常量、结构与纯头函数 |
| `idd/test/` | 虚拟显示器的单测，见[测试 › 虚拟显示器的单测](testing.md#虚拟显示器的单测) |

## 依赖

- 电脑上装 Visual Studio 2022 BuildTools。`test/run-disp.ps1` 经 `tools\env-dedup.ps1` 的 `Import-VcVars64` 用固定的 `vcvars64.bat` 路径，找不到就报错退出；编译经 `test\hostcl.ps1`，每个源文件单独编成目标文件，只重编有改动的源文件，见[电脑上的测试 › 共同规则](../README.md#共同规则)。
- MSVC 的 AddressSanitizer 组件：缺省开 ASan 时，程序运行要装载 `clang_rt.asan_dynamic-x86_64.dll`，由 `test\hostcl.ps1` 找到并加进 `PATH`，找不到时报错停止。
- pwsh 7。脚本自己导入 vcvars，不要求先打开开发者命令提示符。
- 虚拟显示器的测试脚本 `idd\test\run.ps1` 用固定路径的 `vcvarsall.bat`。
- 驱动源码与头文件在同一仓库。测试不读别的输入。

被谁依赖：`test/run.ps1` 调用 `test/run-disp.ps1`，生成驱动包脚本又调 `test/run.ps1`；`tools/ci/host-ci.py` 按改动选中 `test/run-disp.ps1`，选测规则见[电脑上的测试 › 按改动选测](../README.md#按改动选测)。

## 本目录的文件

- `README.md`：本文件。
- `testing.md`：怎样运行、看哪一行算通过、分组方式、覆盖哪些模块、怎样加一节。

## 术语

| 术语 | 指代 |
|---|---|
| 节 | 输出里以 `=== <节名>` 开头的一段，一组相关检查 |
| 节名 | 编号加英文题材，例如 `DSP-SCAN-SLINE scanline`、`DSP-MPO-POOL pool`、`DSP-HDR-CTM ctm check`；或以被测模块的文档号开头，例如 `DSP-TOP-ILACE timing`、`DSP-SCAN-HWFQ-CAP`。编号不唯一，同一编号可能出现在两节，按名字区分 |
| 主机单测 | 在电脑上编译并运行的单元测试 |
