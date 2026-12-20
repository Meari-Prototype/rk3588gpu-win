# 显示诊断接口的测试

本文件写电脑上的单测、开发板上怎样触发接口查询与两个读法、判据与验证记录。接口的交出与两个读法只读驱动状态，没有可以单独驱动的硬件，开发板上的判据全部取自日志与计数行。

## 电脑上的检查

接口的版本与大小判定、每个输出字段的算法都在纯头与纯函数里，主机自测编同一份。

| 项 | 命令 | 用例 | 判据 |
|---|---|---|---|
| 接口判定 | `pwsh -NoProfile -File test\run-core.ps1` | `test/core/test_ddi.c` 的 `TestDispDiagIface`，节名 `KMD-DIAG-DDIAG interface` | 该节 `28 passed, 0 failed`，末行 `SELFTEST-CORE: PASS`，编译 0 警告 |
| 接口名表一行 | 同上 | `test/core/test_ddi.c` 的 `TestQiname`，节名 `DSP-PROT-OPM qiname` | `display diagnostics` 一行名字与类别不变、原因为空；其余 16 条有名接口的原因不为空；该节 `343 passed, 0 failed` |
| 映射与伽马 | `pwsh -NoProfile -File test\run-disp.ps1` | `test/hosttest_disp.c` 的 `KMD-DIAG-DDIAG` 组 | 末行 `SELFTEST-DISP: PASS`，编译 0 警告 |

- 接口判定的输入：版本 0、1、2 乘大小 0、47、48、64 乘有没有显示上下文，共 24 格；接口缓冲为空另按大小 48 输入两遍（有、没有显示上下文各一遍）；版本与大小两个常量各核一次。
- 开发板实测的一组按原值输入：版本 1、大小 48、有显示上下文，期望 `RKG_DISP_DIAG_IFACE_OK`。这一组来自板上 `dxgkrnl.sys` 的查询路径，见 [platform.md](platform.md)。
- 映射与伽马的输入见 `driver/dispout_diag_calc.c` 与 `test/hosttest_disp.c` 的头注：开发板实测的 0xE04 读数（端口、字符率、链路上限、`INT_RAW`）按原值输入，其余枚举的 `UNINITIALIZED` 与 `UNKNOWN` 取值各输入一遍。
- 0xE04 第 2 版块的一段诊断用同一组读数按两读法的组合规则算十项：目标 0、1 的十项由上面的读数得出，目标 2 另按"不发 AUX"一路的两个电源态（流已开 = D0、未开 = D3）各输入一遍，并对比现读失败（有效位为 0）时子状态多出的 `ERROR_HARDWARE`。

## 开发板测试

1. 装包含本模块的驱动包，重启，确认适配器正常。读接口查询的日志行：

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\gpudiag.ps1 log -All
   ```

   正常：每次添加设备一行 `ddi: QueryInterface display diagnostics version 1 (48 bytes) handed out: context <指针>, targets 3`，紧接一行 `ddi: QueryInterface {962639f3-…} (display diagnostics) version 1 size 48 uid 0xffffffff -> 0x00000000`（名表这一行末尾没有原因）。没有 `has no display context` 与 `this driver answers version 1` 的 `W` 行。
   异常：出现 `has no display context` 说明适配器没有显示上下文（只渲染档或 MCDM 档），先核对开关 `GpuDisplay` 与显示上下文是否建起来。

2. 触发侵入读法。用 `kmtprobe` 发一条 DRT 测试 Escape：`Type` = 8（`D3DKMT_ESCAPE_DRT_TEST`），私有数据头 +0 为 `0x58747244`（'DrtX'），命令号 38（`D3DKMT_DRT_TEST_COMMAND_DISPLAY_DIAGNOSTICS_TEST`）子操作 1，`NumOfTargets` = 1、元素大小 0x108，返回码写回头 +0x2C。字段布局与各道判定见 [platform.md](platform.md) 与板上 `dxgkrnl.sys` 的反汇编结论。测试签名没有打开时这条 Escape 在系统里被挡下，驱动收不到调用。

   正常：日志出现一行 `display diag: intrusive call 1, 1 target(s), 1 mapped, <微秒> us: t<目标号> m<显示器就绪> s<子状态>`；`m1` 表示 `READY`，`s0x0` 表示没有错误。
   异常：没有这一行而头 +0x2C 回 `0xc00000bb`，说明接口没有交出或系统判定不支持；先回到第 1 步核对交出那一行。

3. 触发非侵入读法。先试 `Win+Ctrl+Shift+B` 重启显示驱动，或长按电源键（系统在黑屏诊断路径上先调非侵入读法）。触发不了时按运行期读：装包后正常运行 30 分钟，再读计数行。

   正常：第 1 次调用一行 `display diag: nonintrusive call 1, <目标数> target(s), <项数> mapped, <微秒> us: …`，逐项写作 `t<目标号> c<连接态> s<子状态>`。`c2` 是 `CONNECTED`，`c1` 是 `NOT_CONNECTED`。

4. 停设备或重载驱动，读停止设备时的计数行：

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\gpudiag.ps1 log -All
   ```

   正常：`diag: stop device: display diagnostics counts: query=<n> refs=<n> nonintrusive=<n> intrusive=<n> qi_no_display=0 qi_version=0 qi_buffer=0 args=0 size=0 power=0 no_display=0 item_null=0 item_fail=0`。`query` 等于添加设备的次数；`nonintrusive`、`intrusive` 等于第 2、3 步触发成功的次数加系统自己的调用；`refs` 是 `InterfaceReference` 减 `InterfaceDereference` 之后的净值。

5. 0xE04 的第 2 版块（与同一个快照、同一组映射函数的另一条通道）：

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\gpudiag.ps1 link
   ```

   正常：第一行 `link: OK  size 392 version 2, …`，其后是两个口各一行（与只有第 1 版时逐字节相同，只有随时间变化的 `reg_age_ms`、`err_age_ms` 不同）与三个目标各一行 `target <t>: connectivity … substatus 0x…`。接着显示器的口为 `connectivity connected`、`modeset yes`、`scanout active`、`error none`、`substatus 0x0`；DP 没接时目标 2 为 `connectivity not_connected`、`substatus 0x4`。
   异常：第一行是 `size 272 version 1` 并带 `note: driver returned version 1 …`，说明装的是旧驱动；`ERROR: link: block size …` 说明块头与驱动不符，先核驱动包版本。

   另发一次只给 272 字节出参的调用（`kmtprobe` 或直接调 `D3DKMTEscape` 的那段代码把出参长度改成 272），核对驱动回 `size 272 version 1`、写出字节数 272，内容与上一包的基线逐行相同。

## 判据

| 项 | 期望 |
|---|---|
| 接口查询 | 每次添加设备一行 `version 1 (48 bytes) handed out: … targets 3`；查询日志行回 `0x00000000`、`version 1 size 48`、括号里的名字是 `display diagnostics`、末尾没有原因 |
| 接口被系统接受 | 后续的读法能被调到（第 2 步有一行 `display diag: intrusive call`）。系统核不过三项时会调 `InterfaceDereference` 丢弃接口，两个读法都不会被调 |
| 侵入读法的输出 | 目标号与系统给的一致；接了显示器的目标是 `m1`（`READY`）、扫描状态在 `t<目标号>` 之外的字段由工具按 264 字节打印；没接的目标子状态是 `0x4`（`MONITOR_NOT_CONNECTED`） |
| 非侵入读法的输出 | 接了显示器的目标 `c2`、子状态 `0x0`；越界的目标号子状态 `0x40`（`VIDPNTARGETID_NOT_FOUND`），其余字段不变 |
| 拒绝不出现在正常路径 | 没有 `rejected:` 的 `W` 行，九个原因的计数都是 0 |
| 计数 | `query` 等于添加设备的次数；`nonintrusive`、`intrusive` 与触发次数对得上 |
| 不起作用 | 读法与 `gpudiag link` 的结论一致（同一份快照与映射）；不开诊断时显示与性能没有差别 |
| 0xE04 第 2 版块 | 块头 `size 392 version 2`；两个口的两行与只给 272 字节时的回答逐字节相同；三个目标的诊断行与两个读法同源（接显示器的口 `connected`/`yes`/`active`/`none`/`0x0`，DP 没接时 `not_connected`/`0x4`）；只给 272 字节出参时回 `size 272 version 1` |

- 两个读法都不写显示寄存器、不清中断位：板上运行前后 `gpudiag link` 的 `int_raw` 只增不减、画面不闪。
- 第 2 步与第 3 步的触发都不需要插拔线缆，也不绘制任何画面。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | 接口查询满足：开机日志文件 `rk3588gpu-kernel.log.1` 有 `I ddi: QueryInterface display diagnostics version 1 (48 bytes) handed out: context …, targets 3` 与 `{962639f3-…} (display diagnostics) version 1 size 48 … -> 0x00000000`，此前包上的 `-> 0xc00000bb` 行不再出现。内存日志环在开机后被覆盖，这两行只在日志文件里 |
| 2026-11-26 | 30.0.1126.737 | 两个读法的调用计数未取：判据要求装包后运行 30 分钟再读计数行，本次上板没有读取 |
| 2026-11-26 | 30.0.1126.737 | 0xE04 第 2 版块满足：`gpudiag link` 返回 `size 392 version 2`；两个口的行与装包前的基线逐行相同（`reg_age_ms`、`err_age_ms` 除外）；新增三行，目标 1 为 `connectivity connected topology directly … modeset yes monitor ready scanout active error none … substatus 0x0`，目标 0、2 为 `connectivity not_connected … substatus 0x4` |
| 2026-11-26 | 30.0.1126.737 | 只给 272 字节出参的调用未做：`gpudiag` 与 `kmtprobe` 都没有指定出参长度的参数 |
| 2026-11-26 | 30.0.1126.430 | 0xE04 基线（第 1 版）：`link: OK size 272 version 1, gpu_display 1, port_mask 0x07`，口 1 `pixel_khz 148500` |
