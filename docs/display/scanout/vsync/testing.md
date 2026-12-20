# 垂直同步中断的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

纯函数在 `driver/dispout_calc.c`，测试在 `test/hosttest_disp.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

判据：脚本输出 `SELFTEST-DISP: PASS`，`hosttest_disp: N ok, 0 FAIL`。

| 组 | 覆盖什么 |
|---|---|
| `DSP-SCAN-VSYNC irq` | 三种写编码：使能与清源写 `(bits << 16) \| bits`、屏蔽只写 `bits << 16`；各中断位的值；VP0～VP3 的 `INT_EN`/`CLR`/`STATUS`/`RAW` 偏移表；端口到 VP 的映射 |
| `DSP-SCAN-VSYNC vsync targets` | 目标位图到 `CRTC_VSYNC` 目标号：复制 `0x3` 出目标 0、1；开发板上仅目标 1 的 `0x2` 只出目标 1；`0x1` 只出 0；`0` 不虚构目标；未知位忽略；`Max` 截断但返回应报项数；`Out` 可为 NULL |
| `DSP-SCAN-VSYNC irq init` | 初始化后的镜像：初值 `0x40` 得 `0x60`，`0` 得 `0x20`，杂位清掉；输入开发板上重启设备（先点亮后初始化、没有重连）与冷开机（之后拔掉又插回）两种先后，另有先初始化后点亮、只用第一个口、点亮后待机再初始化，最后都核对镜像与 VP1 |
| `DSP-SCAN-VSYNC rearm` | 恢复接管时按镜像要开的口：开发板实测的四种镜像 `0x00`、`0x20`、`0x40`、`0x60` 分别得"都不开""只开 VP2""都不开""VP2 与 VP1"；`0x7D` 与 `0xFFFFFFFF` 核其余位不参与判定；四种镜像各接着运行一遍系统开、关垂直同步中断，核对镜像没有被重设改动、VP1 由 `ControlInterrupt` 按第二个口的位补开；与初始化的纯函数对比（系统关着时初始化置 `0x20`，重设不开） |
| `DSP-SCAN-VSYNC setup` | 写不写中断寄存器的判定，初始化与恢复重设共用：`GpuDisplay` × `Vop2Irq` 的四种组合（含开发板实测的缺省 `GpuDisplay 1, Vop2Irq 0` 与只设 `Vop2Irq` 的 `GpuDisplay 0, Vop2Irq 1`），另输入 2 与 `0xFFFFFFFF`；每种组合按 VOP2 已映射与没有映射各核一遍，得"写""不写并记原因""没有上下文"；只设 `Vop2Irq` 时初始化后镜像为 `0x20`，恢复重设判为写并重新打开 VP2 |
| `DSP-SCAN-VSYNC mirror` | 镜像改变时每个口的写法 `RkgDispCalcIrqPortAct`：开发板实测的四种镜像两两组合、两个口，得屏蔽、不写、先清再开；端口越界与杂位；按驱动的"锁内改镜像再写两个口"建模，随机 4000 步（开关垂直同步、第二个口点亮与待机、初始化、恢复重设）之后硬件都等于镜像推出的位图；旧写法的交错（第二个口点亮被 `ControlInterrupt(FALSE)` 插在中间）复现镜像 `0x40` 而 VP1 开着，锁内两种先后都得两个口屏蔽；反向（待机与开垂直同步）同样核对；`SYS0`/`SYS1` 的偏移与屏蔽、清源写值；总线错误位 bit1 的清源与使能写值 `0x00020002`，`RkgDispCalcSysIrqClaim` 只按总线错误位认领（单组、两组、别的位全置而总线错误位为 0、总线错误位与别的位同置） |
| `DSP-SCAN-FLIP flip per port` | 关着的目标的两种判定（显示器关停、口没有就绪）在扩展、复制、单路径与端口未就绪几种拓扑下的集合；组归[翻页的测试](../flip/testing.md#主机单测) |

- ISR、DPC、`RkgDispIrqPort1` 与 `ControlInterrupt` 在内核侧，进不了主机单测。
- `DSP-SCAN-VSYNC` 把 `RkgDispIrqPort1` 与 `ControlInterrupt` 对镜像的改动按原样写成小函数，与初始化的纯函数串起来运行。

## 中断同步里的 VP0 使能（kshim）

`test/kshim/test_kmd_disp.c` 用虚拟 VOP2 窗口与装置的 `FakeSynchronizeExecution` 跑 `ControlInterrupt` 与
`RkgDispIrqVp0OnDemand`，核对 VP0 `INT_EN` 的每一笔写入都在中断同步里（`KSHIM_DIRQL`），并按镜像收敛。

```
pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp
```

判据：`SELFTEST-KSHIM: PASS`，`test_kmd_disp: <n> ok, 0 FAIL`。

| 用例 | 输入 | 期望 |
|---|---|---|
| 停在屏蔽 | 镜像有目标 2、硬件 `INT_EN` 被置成屏蔽 `0x00200000`，PASSIVE 开 `CRTC_VSYNC` | 先写 `INT_CLR` `0x00200020`，再写 `INT_EN` `0x00200020`，写入在中断同步里 |
| 翻页收敛 | 同上，DISPATCH 调 `RkgDispIrqVp0OnDemand` | 最后一笔 `INT_EN` 为 `0x00200020`，写入在中断同步里 |
| 保持位 | 镜像 `0x84`（硬件翻转队列保持位与目标 2，`FS_FIELD` 关） | 一笔屏蔽都不写（`RkgDispCalcIrqRearmPorts(0x84)` = `0x5` 含目标 2） |
| 行标志 1 | 镜像 `0x404`（目标 2 的行标志 1 与目标 2，`FS_FIELD` 关） | 一笔屏蔽都不写（`RkgDispCalcIrqRearmPorts(0x404)` = `0x4`） |
| 目标 2 停了 | `DpAppliedValid` = 0，镜像的目标 2 位置起，`IsrPending` 有目标 2 的待报位 | 镜像的位清掉，`INT_EN` 最后一笔 `0x00200000`，待报位清掉 |
| 系统关 | PASSIVE 关 `CRTC_VSYNC`，镜像带目标 2 | `INT_EN` 最后一笔 `0x00200000`，写入在中断同步里 |

- 中断位的取值来自 `dispout_regs.h` 与 TRM；`SYS_STATUS0`、层序与归属是开发板实测值（`test/fixtures/ddi/disp_board.h`）。
- 目标 2 在开发板上的 VP0 `INT_EN` 读数没有记录，上板判据见[开发板测试](#开发板测试)。

## 开发板测试

工具：`gpudiag disp`（Escape 0xE03）与内核日志。

1. 设 `Vop2Irq` = 1，重启 GPU 设备。
2. 打开内核日志，找上下文与初始化两行。结果：有 `disp: context created: GpuDisplay 0, Vop2Irq 1` 与
   `disp.irq: … FS_FIELD enabled (INT_EN 0x00200020, …)`。
3. 隔约 15 秒读两次 0xE03。

   ```
   gpudiag disp
   ```

4. 读两次输出里的 `vsync` 与 `isr` 两个数。

判据：

- 10 秒内 `VsyncCount` 增约 590～610，即 60 Hz 上下。
- `IsrCount` 的增量不超过 `VsyncCount` 增量的两倍。
- 没有中断风暴：系统不卡、Linkr 桌面正常、时钟在走。
- 删掉开关重启后没有新的 `disp: context created`，日志里有 `CRTC_VSYNC disabled` 且之后不再出现。

> 注意：只设 `Vop2Irq` 时 `ScanPa` 为 0，DPC 不上报 `CRTC_VSYNC`。判据只看计数，不看系统的翻转动作。

## 两个口与复制

先按[复制模式](../../hdmi/clone-mode/README.md)接上第二个口，再重启 GPU 设备。

1. 扩展拓扑（源 0 → 目标 0、源 1 → 目标 1）：找 `VP1 FS_FIELD enabled`；每秒读两次 0xE03，`isr` 的增量应约为
   `vsync` 的两倍。
2. 复制或仅目标 1（Commit 只有一条源 0 → 目标 1）：找 `commit: … 1 path(s)` 与之后的目标上报行；
   `disp.irq: target 1 vsync from port 1 source 0 target mask 0x2` 表示目标 1 由源 0 供像素、自己口的节拍上报。
3. 两个口都接、复制生效时，目标 0 与目标 1 各报一张，日志为
   `target 0 vsync from port 0 source 0 target mask 0x3` 与
   `target 1 vsync from port 1 source 0 target mask 0x3`；同一张 `ScanPa` 每帧报两次。
4. 判据：连续运行 60 秒没有 `CollectDbgInfo reason 0x117`，没有 `ResetFromTimeout`；`fence submitted` 与
   `completed` 不因翻页停止响应而拉开。

## 初始化保留第二个口的请求

只用第二台（源 0 → 目标 1）时，第二个口在 `StartDevice` 里先于中断初始化点亮。初始化丢掉 `RKG_DISP_IRQ_PORT1`
时，VP1 再没人开，源 0 → 目标 1 的翻页等不到垂直同步，超时恢复连发后蓝屏 `0x116`。

1. 拓扑设成只用第二台，重启 GPU 设备。

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

2. 打开内核日志，找初始化那一行。结果：`VP2 INT_EN 0x00200020, VP1 INT_EN 0x00200020`、`IrqEnable 0x40 -> 0x60`，
   行尾是 `second port was lit before init, its FS_FIELD request is kept`。
3. 找之后的 `CRTC_VSYNC enabled` 行。结果：`IrqEnable 0x60`。
4. 找 `disp.irq: target 1 vsync from port 1 source 0 target mask 0x2`。结果：有这一行。
5. 判据：2 分钟内没有 `CollectDbgInfo reason 0x117`，没有 `ResetFromTimeout`。

## 镜像与硬件一致、系统中断屏蔽

1. 接上第二个口（扩展），重启 GPU 设备。打开内核日志，找初始化那一行，记下 `SYS0 INT_EN … STATUS …`、
   `SYS1 INT_EN … STATUS …` 四个读数（固件留下的系统中断状态）。
2. 反复开关垂直同步：锁屏再解锁、或切换一次全屏程序，共约 10 次；其间点亮第二个口一次（显示设置里断开再扩展）。
3. 每次 `CRTC_VSYNC disabled` 之后、下一次 `enabled` 之前读两次 0xE03。

   ```
   gpudiag disp
   ```

4. 判据：
   - 镜像关着（`IrqEnable` 没有 `0x20`）期间，`isr` 与 `vsync` 两个数都不增长。
   - 每行 `CRTC_VSYNC`、`VP1 FS_FIELD` 的两个 `INT_EN` 与 `IrqEnable` 的新值相符：新值有 `0x20` 时 VP2 为
     `0x00200020`，再有 `0x40` 时 VP1 也为 `0x00200020`，其余为 `0x00200000`。

## 系统中断的总线错误位

1. 重启 GPU 设备，找初始化那一行。
2. 判据：括号里是 `then BUS_ERRPR enabled 0x00020002, bus errors 0/0`；整次运行（含锁屏、休眠恢复）没有
   `vop2 bus error` 一行，恢复重设那一行的 `bus errors` 仍是 `0/0`。
3. 出现 `vop2 bus error` 一行时记下两组的次数与 `status`，以及它前后的翻页与换模式日志：总线错误是 VOP2 取或写缓冲时
   AXI 出错，要按当时的扫描地址查。
4. 停止设备之后系统没有报中断风暴，`disp.irq` 没有新的行。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-20 | 0.0.1020.1102 | 只设 `Vop2Irq`：14.94 秒内 `VsyncCount` 与 `IsrCount` 一起增 898，约 60.1 次/秒；无中断风暴；`ScanPa` 为 0，没有上报 |
| 2026-10-21 | 0.0.1021.1139 | 板上读数：设 `GpuDisplay` = 1：系统成对开关 `CRTC_VSYNC`，中断随开关走；约 0.4 秒后蓝屏，起因在扫描段换出路径，不在中断 |
| 2026-10-23 | 0.0.1023.940 | 只用第二台、重启 GPU 设备后初始化丢掉第二个口的请求，VP1 没有中断，超时恢复连发后蓝屏 `0x116`；见[初始化保留第二个口的请求](#初始化保留第二个口的请求)。修复未在开发板上验证 |

有扫描地址时 `CRTC_VSYNC` 的持续上报没有运行够时间，未验证。
