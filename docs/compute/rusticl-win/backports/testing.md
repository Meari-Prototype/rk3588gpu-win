# 上游修复回移的测试

本文件写怎样验证一条回移：把这条回移影响的 OpenCL CTS 组运行两遍，起点一遍、分支一遍，再逐条对照结果。验证记录表见本文的"验证记录"一节。

- 文档号：`CMP-RCL-BPORT`。
- 本目录的文件：`README.md`（职责与回移的方法）、`design.md`（回移清单与判定）、`testing.md`（本文件）。

## 验证一条回移

前提两样：板上有一份 CTS 的 ARM64 产物目录，以及起点与分支两份 ARM64 `RusticlOpenCL.dll`。产物怎么编出来见[参考](../../opencl-testing/cts/reference.md)，板上要拷哪些文件见[测试](../../opencl-testing/cts/testing.md#拷什么)的"拷什么"一节。

1. 在[回移清单](design.md)里找到这条回移的行，取"影响"列写的 CTS 组名。组名与 mesa 快速清单的第一列一致，例如 `Basic`、`Images (clCopyImage 2D)`。

   快速清单是 mesa CI 的一份 118 行 CSV [参考: mesa 26.3.0-rc2/.gitlab-ci/opencl_conformance_tests_mesa.csv:1-118]。构建脚本把它拷进产物目录。格式见[参考](../../opencl-testing/cts/reference.md#快速清单)的"快速清单"一节。

2. 换用起点 DLL 运行这几组。`-Filter` 用组名拼成一条正则，只选这些组：

   ```
   pwsh -NoProfile -File C:\cts\run-opencl-cts.ps1 -CtsDir C:\cts\20261029-041929 `
     -Icd C:\cts\bin\start\RusticlOpenCL.dll -ExpectDriver <起点的提交> `
     -Filter 'Basic|Images \(clCopyImage 2D\)' -OutDir C:\cts\run-start
   ```

   结果：`C:\cts\run-start\results.csv`，末行是 `RESULT groups=... platform="..." driver="..."`。

3. 换成分支 DLL，重复上一步。只换 `-Icd`、`-ExpectDriver` 与 `-OutDir` 三项，其余参数不变。

4. 两遍各在电脑上比对一次：

   ```
   pwsh -NoProfile -File tools\cts\compare-baseline.ps1 -Results <一遍的 results.csv> `
     -Suite opencl -Profile <产物目录>\opencl_conformance_tests_mesa.csv `
     -MesaCi <工作区>\tools-dl\mesa-26.3.0-rc2\src\mesa-26.3.0-rc2\src\panfrost\ci
   ```

   结果：三段报告，末行是 `COMPARE-BASELINE: OK` 或 `COMPARE-BASELINE: FAIL (<n> unique failures)`。

5. 把两遍的 `results.csv` 逐条对照。对照看三处：起点通过的子测试、清单"影响"列点名的子测试、分支上新出现的失败。

6. 在验证记录表加一行。写明两遍的组级结果、点名的子测试的结果与独有的失败条数。

> 注意：两遍的 `-ExpectDriver` 各给各自 DLL 的提交号。运行脚本按 driver version 里的提交号选平台，给错就选不出平台，一遍测试都不会开始运行。

### 结果怎么记

| 情形 | 结论一列写 |
|---|---|
| 点名的子测试从 `Fail` 变成 `Pass`，其余无变化 | 通过 |
| 点名的子测试仍是 `Fail`，原因与清单写的一致 | 未变成预期，原因按原样写 |
| 起点通过的子测试在分支上失败、崩溃或超时 | 回退，不算通过 |
| 点名的子测试不支持 | 未验证，`NotSupported` 与驱动能力有关 |

## 判据

| 序 | 判据 |
|---|---|
| 1 | 起点 `Pass` 的子测试，分支上没有变成 `Fail`、`Crash` 或 `Timeout` |
| 2 | 清单"影响"列点名的子测试，分支上的结果与预期一致，或写明没变成预期的原因 |
| 3 | 两遍的 `RESULT` 行里 `crash` 与 `timeout` 都是 0 |
| 4 | 分支一遍的比对末行是 `COMPARE-BASELINE: OK`，或者独有的失败与起点一遍完全相同 |

## 两处退步的现象与判据

回移分支在开发板上退步过两处，判据写在下面。开发板上只单独运行点名的组，不运行整轮。

### 二维、三维图像拷贝触发资源大小断言

现象：`Images (clCopyImage 2D)` 在第一个子测试 `2D` 上、`Images (clCopyImage 3D)` 在 `3Dto2D` 上断言失败，进程退出，记 `Crash`。`.err` 末行原文是 `Assertion failed: prsrc->plane.layout.data_size_B <= panfrost_bo_size(bo)`，文件 `pan_resource.c`，行 2699。

原因：`panfrost: also check for PAN_BIND_STORAGE_IMAGE` 让格式表里没有 `PAN_BIND_STORAGE_IMAGE` 的格式不再视为可建图像，rusticl 因此不给这些格式的图像带 `PIPE_BIND_SHADER_IMAGE`；panfrost 于是不再一律选线性布局，1 字节/像素的格式（`A8_UNORM` 一类）落到 16x16 交错布局。CL 写图像是整幅写，同一个图像写满 8 次后 `panfrost_should_linear_convert` 把布局改成线性，而线性布局在小宽度、1 或 2 字节/像素时比交错布局大，旧 BO 放不下。26.0.8 在这一步是断言，26.2.3 改成按线性布局重建 BO。

判据：

| 序 | 判据 |
|---|---|
| 1 | 单独运行 `Images (clCopyImage 1D)`、`Images (clCopyImage 2D)`、`Images (clCopyImage 3D)`，三组都没有断言与 `Crash` |
| 2 | `Images (clCopyImage 3D)` 整组通过（起点一遍是 `PASSED 225 of 225 sub-tests`） |
| 3 | `Images (clCopyImage 1D)` 保持全部通过 |
| 4 | `Images (clCopyImage 2D)` 通过的子测试不少于起点通过的三个（`2D`、`2Darray`、`2Dto3D`） |

### 多线程构建后卸载编译器时进程退出

现象：`Compiler@unload_build_threaded` 打印 `unload_build_threaded...` 之后进程直接退出，没有总结行与断言，记 `Crash`。同一组里之前的 `unload_*` 子测试都通过。

原因：`rusticl: fix leak in util_queue` 让作业闭包在 worker 线程上释放。闭包持有程序对象，程序对象持有上下文；队列原先放在上下文里，最后一个上下文引用在 worker 线程上释放时，上下文连同工作队列在队列自己的 worker 线程上被销毁，其他 worker 还等在队列的条件变量上，进程以访问违例退出。上游最终版把工作队列放在平台上（`rusticl: move the worker queue into the Platform`），队列随进程存活，两处一起回移后该子测试通过。单独回移前者不安全。

电脑上能复现：用 x64 的 `test_compiler.exe` 与 x64 档的 DLL，`RUSTICL_ENABLE=llvmpipe`、`CL_PLATFORM_INDEX=0`，崩溃时进程退出码非 0，最后一行是 `unload_build_threaded...`。

判据：

| 序 | 判据 |
|---|---|
| 1 | 单独运行 `Compiler` 整组，没有 `Crash`，末行是 `PASSED 73 of 73 tests.` |
| 2 | `.err` 里没有访问违例一类的新行，进程退出码为 0 |

## 电脑上为什么判不了回移

电脑上只有 llvmpipe 一档，能运行的组很少，也测不到 panfrost 的代码路径。

回移里 gallium panfrost 与 Mali 编译器一块的改动，电脑上不会进入。

例外是 `Compiler@unload_build_threaded`：它崩在 rusticl 的作业队列与上下文生命周期上，与驱动无关，电脑上能复现，修完后也能在电脑上确认。图像拷贝那条要 panfrost，只能在开发板上确认。

因此电脑上运行一次只证明三个脚本能用，回移的判据是开发板上两遍的对照。

## 验证记录

每条回移一行，回移条目与组级取值写在结论一列。

只验证回移清单里判"已回移"的条目。判"不回移"的条目没有记录行。

| 日期 | 回移条目 | CTS 组与子测试 | 起点结果 | 分支结果 | 结论 |
|---|---|---|---|---|---|
| 2026-11-05 | `panfrost: also check for PAN_BIND_STORAGE_IMAGE`，连同本项目对 1、2 字节每像素图像布局的补正 | `Images (clCopyImage 2D)` 的 `2Dto3D`，驱动包 0.0.1105.158，两份 DLL 各单独运行一次，上限 5000 秒 | 通过，4517 秒 | 通过，4758 秒 | 分支多约 5%，判为相近，不算退步。整轮运行时这一项超时，原因在驱动包一侧：起点 DLL 在这个包上单独运行就要 4517 秒 |

## 术语

- 起点：回移合入之前的 DLL，driver version 形如 `26.0.8 (git-<提交号>)`。
- 分支：回移之后的 DLL，driver version 里的提交号是分支上的提交。
- 前后对照：同一组子测试在起点与分支两遍里的结果并排看。
- 点名：清单"影响"列写出的子测试。
