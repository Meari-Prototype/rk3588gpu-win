# 诊断工具的测试

本文件写 `gpudiag.ps1` 的电脑自测以及 `rk3588regpeek.sys` 与 `regpeek.ps1` 的主机单测与开发板测试。`regpeek` 的接口、窗口表与判定表的含义见[参考](reference.md)的“只读寄存器读取”一节。

## 电脑上的工具自测

在仓库根目录下直接运行诊断工具结构与 ABI 核对（不访问开发板）：

```
pwsh -NoProfile -File tools\gpudiag.ps1 selftest -Header driver\rk3588gpu_ioctl.h
pwsh -NoProfile -File tools\check-abi.ps1
```

判据：前者末行 `selftest: OK`；后者文本对照与 x64、ARM64 两份 MSVC 编译均通过，退出码 0。

`gpudiag.ps1` 与其它诊断脚本另有 mock 用例，在 `tools/test/cases/tools/` 下，由 `tools/test/test-tools.ps1` 按次序点源运行，不访问开发板：`01-gpudiag-stage0.ps1` 收 `selftest`、各命令在 mock 上的输出与下一节的 `powercycle`；`06-gpudiag-disp.ps1` 收显示相关的 Escape（0xE03 末尾的多平面与桌面窗口状态、0xE04、0xE05、0xE0D）与 `vop2`、`wire` 读数；`08-diag-scripts.ps1` 收 `gpudiag state` 的视频作业行（0xE08）、视频探测（0xE07），以及 `advcolor.ps1`、`hrxdiag.ps1`、`usbcdiag.ps1` 的解码函数。

### `gpudiag powercycle` 的离线核对

离线回归核对 `gpudiag powercycle` 的请求次序与发送字节：模式 2 在初次读到 F1 或轮询到 F1 后只发送一次温循环，缺省入参为 `64 00 00 00 00 00 00 00`；另核对模式 0 直接发送、等待超时和零等待、开关拒绝与锁忙、旧版和截短的 `VIDEO_STATE`、截短的循环出参、查询与发送失败，以及参数错误时零请求。循环发出后读一次组件 0，重读失败不改变循环结果。

## 单元测试

主机单测在 `test/hosttest_regpeek.c`，与驱动共用 `regpeek/regpeek_calc.h` 与 `regpeek/regpeek_ioctl.h`（都不含内核头），在电脑上以 MSVC x64 用户态编译运行。

| 项 | 输入 | 判据 |
|---|---|---|
| 接口布局 | `REGPEEK_READ_IN`、`REGPEEK_CHECK`、`REGPEEK_REPLY` 与各字段偏移；IOCTL 号按 `CTL_CODE` 的写法算一遍 | 16、20、436 字节；`Checks` 在 40、`Values` 在 180；IOCTL `0x00222400` 等于 `0x22 << 16` 与 `0x900 << 2` 的按位或 |
| 窗口表 | 七个窗口的基址、长度、种类与名字 | CRU `0xFD7C0000`/`0x1000`、PMU1 `0xFD8D8000`/`0x400`、HDMI0 `0xFDE80000`/`0x20000`、HDMI1 `0xFDEA0000`/`0x20000`、I2S5 `0xFDDF0000`/`0x1000`、I2S6 `0xFDDF4000`/`0x1000`、UDPHY0-PMA `0xFED88000`/`0x20E0`；两个 HDMI 窗口核对整张判定表，两个 I2S 窗口核对 I2S 的判定，UDPHY0-PMA 核对 PHY0 的四项，CRU 与 PMU1 直接读；七个窗口两两不重叠 |
| 窗口内 | 每个窗口的首字、中间与末字；PMU1、HDMI0、I2S5 与 I2S6 各一次 64 个字 | 都读到，窗口下标正确 |
| 窗口外 | `0xFD7D0000`、`0xFD7C1000`、`0xFD8D8400`、`0xFDE70000`、`0xFDEC0000`、`0xFDDF1000` 与 `0xFDDF5000`（两页 I2S 各越过末尾一个字节）、`0x0`、`0x100000000` | 都回 `outside-window` |
| 对齐 | `0xFD7C0002`、`0xFD7C0FFE` | 都回 `address-not-aligned` |
| 个数 | `0`、`65` | 都回 `count-out-of-range` |
| 跨窗口末尾 | CRU 末字起 2 个字、PMU1 末字起 2 个与 64 个字、HDMI0 末 4 字节起 64 个字、HDMI1 末字起 2 个字、两页 I2S 各末字起 2 个字 | 都回 `crosses-window` |
| UDPHY0-PMA 的边界 | `0xFED88000`、`+0x0104`、`+0x20D4`、`+0x20DC` 各 1 个字，`0xFED88000` 配 64；`+0x20DC` 配 2；`0xFED8A0E0`、`0xFED80000`、`0xFED87FFC`、`0xFED98000` 各 1 个字 | 前五条判进 UDPHY0-PMA；配 2 回 `crosses-window`；后四条（PMA 末尾之后、PHY0 基址、PMA 前一个字、PHY1 的 PMA）回 `outside-window` |
| 检查顺序 | `0xFD7D0002` 配个数 0、配个数 1 | 前者先报个数，后者报对齐 |
| 开发板实测的四条请求 | `0xFD7C0530` 配 7、`0xFD8D8290` 配 1、`0xFDE800B0` 配 1、`0xFD7D0000` 配 1（GPU 驱动正常、当前 ACPI 表时这四条在板上发出过） | 前三条分别判进 CRU、PMU1、HDMI0，第四条回 `outside-window`；这四条在板上曾全部被回 `outside-window`，原因与修正见[参考](reference.md)的“排障：窗口内的地址被回 outside-window” |
| 判定表数据 | 七项的地址、掩码、要求值、原因与寄存器名 | `PMU1_STATUS` `0xFD8D8290` bit18 要求 1；`PMU1_IDLE` `0xFD8D8120` bit16 要求 0；`CLKGATE_CON59` `0xFD7C08EC` bit2、bit4、bit9（掩码 `0x214`）、`CLKGATE_CON60` `0xFD7C08F0` bit11、`CLKGATE_CON61` `0xFD7C08F4` bit2、`SOFTRST_CON60` `0xFD7C0AF0` bit11、`SOFTRST_CON61` `0xFD7C0AF4` bit2 都要求 0 |
| 开发板旧表下的实测值 | `PMU1_STATUS` = `0xFFFF8001`，`PMU1_IDLE` = 0，`CLKGATE_CON59`～`61` 与 `SOFTRST_CON60`～`61` 都是 0 | 七项全部满足（`-1`） |
| 开发板 GPU 驱动正常时的实测值 | `PMU1_STATUS` = `0xFFFF8003`（`gpudiag rphys` 读出，bit18 为 1），其余六项按要求的取值 0 | 七项全部满足（`-1`） |
| 逐项单独不满足 | 在上一组输入里把某一项的判定位取反，七组各一次 | 第一个不满足的项就是那一项，原因名与表一致 |
| 同一个字的其他位 | `PMU1_STATUS` 全为 `0xFFFFFFFF`；三个门控字与两个复位字只把非判定位置 1 | 仍然全部满足 |
| 多项同时不满足 | 两个门控都关 | 只报第一个（`CLKGATE_CON59`） |
| VO1 行逐位 | `CLKGATE_CON59` 只置 bit2、只置 bit4、只置 bit9，各一次 | 都报第 3 项 |
| Armbian 下的实测值 | `CLKGATE_CON59` = `0x0000D048`（Linux 驱动在运行，只有 bit12 `pclk_vo1grf` 等不参与判定的位为 1） | 七项全部满足（`-1`） |
| 另两种实测形态 | `PMU1_STATUS` = `0xFFFB8001`（bit18 为 0）；`PMU1_IDLE` 的 bit16 为 1 | 分别报第 1 项与第 2 项 |
| 原因名 | 0～21 每个码 | 都有名字，且没有落回 `unknown-reason` |
| I2S 自己的两项：数据 | I2S5、I2S6 各两项的地址、掩码、要求值、原因与寄存器名；CRU、HDMI0 与越界下标 | I2S5 `CLKGATE_CON62` `0xFD7C08F8` bit12、`SOFTRST_CON62` `0xFD7C0AF8` bit12；I2S6 `CLKGATE_CON63` `0xFD7C08FC` bit3、`SOFTRST_CON63` `0xFD7C0AFC` bit3，都要求 0；其余窗口没有这两项 |
| I2S：开发板实测值 | 新表、GPU 驱动停用：`PMU1_STATUS` = `0xFFFF8001`，`PMU1_IDLE` 与 `CLKGATE_CON59` 为 0，`CLKGATE_CON62`、`CON63`、`SOFTRST_CON62`、`CON63` 都是 0 | 前三项与两项全部满足 |
| I2S：只核对前三项 | 判定表后四项（两个 HDMI 控制器的门与复位）全置 1 | I2S 窗口前三项仍满足；同一组值按整张表核对报第 4 项 |
| I2S：前三项逐项不满足 | `PMU1_STATUS` = `0xFFFB8001`；`PMU1_IDLE` 的 bit16 为 1；`CLKGATE_CON59` 只置 bit9 | 分别报第 1、2、3 项 |
| I2S：自己的两项逐位 | 四个判定位各单独置 1；各自只把判定位清 0、其余位全为 1 | 前者不满足，后者满足 |
| USB-DP PHY0 的四项：数据 | 四项的地址、掩码、要求值、原因与寄存器名；四个地址落在哪个窗口 | `CLKGATE_CON02` `0xFD7C0808` bit8、`CLKGATE_CON72` `0xFD7C0920` bit2 回 `udphy-clk-gated`；`SOFTRST_CON02` `0xFD7C0A08` bit11、`SOFTRST_CON72` `0xFD7C0B20` bit2 回 `udphy-apb-in-reset`；都要求 0，四个地址都在 CRU 窗口里 |
| USB-DP PHY0 的四项：求值 | 四项全 0；每项单独置判定位；每项只清判定位、其余位全为 1；两个门都关；门开而 PMA 的 APB 复位中 | 全 0 满足；单独置位报那一项；其余位不参与；两个门都关报 `CLKGATE_CON02`；最后一组报 `SOFTRST_CON72` |
| HDMI 不读的偏移：名单 | 七个偏移 | `0x040`、`0x0EC`、`0x0FC`、`0x148`、`0x804`、`0x82C`、`0x960`，从小到大 |
| HDMI 不读的偏移：覆盖 | `+0x000` 配 16、17、64 个字；`+0x040`、`+0x044`、`+0x03C`、`+0x0B0` 各 1 个字；`+0x0E0` 配 8；`+0x0F0` 配 4；`+0x100` 配 64；`+0x800` 配 2；`+0x820` 配 3、4；`+0x960`、`+0x964` 各 1 个字 | 16 个字不覆盖，17 与 64 个字报 `0x040`；`+0x040` 报 `0x040`；`+0x044`、`+0x03C`、`+0x0B0` 不覆盖；依次报 `0x0EC`、`0x0FC`、`0x148`、`0x804`；`+0x820` 配 3 不覆盖、配 4 报 `0x82C`；`+0x960` 报 `0x960`，`+0x964` 不覆盖 |
| HDMI 不读的偏移：允许读的只写偏移 | `+0xC20` 配 3、`+0xE60` 配 2、`+0x3020` 配 3、`+0x1FF00` 配 64 | 都不覆盖 |
| HDMI 时钟：何时核对 | `+0x0B0` 配 1、`+0x000` 配 1 与 45、`+0x0AC` 配 2 | 不核对（最后一个字不超过 `0xB0`） |
| HDMI 时钟：何时核对 | `+0x000` 配 46、`+0x0B0` 配 2、`+0x0B4` 配 1、`+0x1FFFC` 配 1 | 要核对 |
| HDMI 时钟：开发板实测的 `CMU_STATUS` | `0x255`、`0x240`；`0x25A`、`0x26A`、`0x24A` | 前两个判时钟全开；后三个判有时钟关 |
| HDMI 时钟：逐位 | 只置 bit1、bit3、bit5、bit7 各一次；四位为 0、其余位全为 1（`0xFFFFFF55`） | 前四次都判有时钟关；最后一次判全开 |

`PMU1_IDLE`（+`0x120`）没有开发板读数，全部满足的那一组按要求的取值 0 输入；判为不满足的另一组把 bit16 置 1。

运行：

```
pwsh -NoProfile -File test\run-regpeek.ps1
```

判据：`compile: ok (0 warnings)`、`hosttest_regpeek: <n> ok, 0 FAIL`、末行 `SELFTEST-REGPEEK: PASS`，退出码 0。逐条输出在 `test\out\regpeek\hosttest_regpeek.txt`，每节小计不得有 FAIL。

驱动本身的构建与工具包：

```
pwsh -NoProfile -File tools\build-regpeek.ps1
```

判据：`build: ok (0 errors, 0 warnings)`（`/W4 /WX`），`.sys` 与 `.cat` 都由 `CN=ROCK5T local driver test` 签名，末行 `output: <包目录>`。

每次生成驱动包，包内 INF 的 `DriverVer` 都按生成时刻重写（前一天的日期与版本号 `0.<时>.<分>.<秒>`），连续两次生成驱动包的 `DriverVer` 不同；版本号同时写进生成的头 `regpeek\regpeekversion.h`，`.rc` 的版本资源与包内 INF 取同一份值，仓库里的 INF 不改。

电脑上没有设备，`regpeek.ps1` 只能验到打不开设备这一行：

```
pwsh -NoProfile -File tools\regpeek.ps1 0xFD7C0530 7
```

判据：`ERROR: cannot open \\.\RK3588REGPEEK (win32 2; the rk3588regpeek device is not present: …)`，退出码 3。

## 开发板测试

前提：工具包已拷到板上，`install-regpeek.ps1` 装完，设备 `Root\RK3588REGPEEK` 状态为 `OK`。

1. GPU 驱动正常时读 CRU 与 PMU1，与 `gpudiag rphys` 比对：

   ```
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFD7C0530 7
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 rphys 0xFD7C0530 7
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFD8D8290 1
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 rphys 0xFD8D8290 1
   ```

   判据：同一地址的七行与一行逐字相同；`regpeek.ps1` 每行是 `0x<地址> 0x<值>`，退出码 0。

2. 同一状态下读第一个 HDMI 控制器的一个寄存器：

   ```
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFDE800B0 1
   ```

   判据：判定七项全部满足，输出一行读数；值与 GPU 驱动日志里第一个口的 `cmu_status` 同类（`0x255` 一类）。若判定不满足，判据是输出一行 `REFUSED <原因> (…)` 且开发板不复位；七个寄存器值与当时的时钟、复位状态一致。

3. 窗口外的地址：

   ```
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFD7D0000 1
   ```

   判据：一行 `REFUSED outside-window (address=0xFD7D0000 count=1)`，退出码 1，开发板不复位。

4. 同一状态下读 HDMI 控制器里不读的偏移与 `0xB0` 以上的偏移：

   ```
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFDE80040 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFDE80820 4
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFDE80864 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFDEA0864 1
   ```

   判据：前两条各一行 `REFUSED hdmi-offset-never-read (address=0xFDE80040 count=1)`、`REFUSED hdmi-offset-never-read (address=0xFDE80820 count=4)`，退出码 1；第三条（第一个口在出图）输出一行读数，退出码 0；第四条在第二个口没有点亮时一行 `REFUSED hdmi-clocks-off (PMU1_STATUS=… SOFTRST_CON61=…)`，退出码 1，第二个口点亮时输出一行读数。四条之后开发板不复位、不停止响应。原因名见[参考](reference.md)的拒绝原因表。

5. 同一状态下读 USB-DP PHY0 的 PMA（usbc 驱动不在驱动包里时，PHY0 保持固件交给系统时的状态）：

   ```
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFD7C0808 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFD7C0920 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFD7C0A08 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFD7C0B20 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFED88350 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFED88104 1
   ```

   判据：前四条是读前核对的四项（见[参考](reference.md)）。`CLKGATE_CON02` bit8、`CLKGATE_CON72` bit2、`SOFTRST_CON02` bit11、`SOFTRST_CON72` bit2 都为 0 时（各字的其它位不看，开发板实测 `SOFTRST_CON02` 读到 `0x700`），后两条各输出一行读数，退出码 0：`0xFED88350`（`CMN_ANA_LCPLL_DONE`）的 bit7、bit6 为 1，`0xFED88104` 是 `0x00000044`，与 `usbc/phy_usbdp.c` 初始化序列的第一项相同。四项有一项不满足时，后两条回 `REFUSED udphy-clk-gated` 或 `REFUSED udphy-apb-in-reset`，退出码 1。开发板不复位、不停止响应。两张表的整表读回见[RK3588 USB 与 DP 组合 PHY › 本板读数](../../../external/rk3588-usbdp-phy/README.md#本板读数)。

6. 新表、停用 GPU 设备时读只读项：

   ```
   pnputil /disable-device "ACPI\RKCP3005\0"
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFDDF0000 1
   pwsh -NoProfile -File C:\rock5t\regpeek\regpeek.ps1 0xFDDF4000 1
   ```

   判据：设备 `Root\RK3588REGPEEK` 仍是 `OK`，CRU 的读数与停用前相同；PMU1 的 `+0x290` 只有停用 GPU 设备时关掉的电源域的位变 0（开发板实测 bit1、5、7、9、11，即 GPU、VENC0、RKVDEC0、VDPU、AV1），`PD_VO1` 的 bit18 仍为 1；两页 I2S 在判定满足时（`PD_VO1` 上电、VO1 行与本控制器的 HCLK 门开、HCLK 复位已解）各输出一行读数，判定不满足时各一行 `REFUSED <原因> (PMU1_STATUS=… PMU1_IDLE=… CLKGATE_CON59=…)`（本控制器两项不满足时原因是 `i2s-hclk-gated` 或 `i2s-hclk-in-reset`），都不回 `REFUSED outside-window`，开发板不复位；HDMI 控制器不满足判定时回 `REFUSED <原因>` 并写出七项读数，开发板不复位。停用 GPU 设备会切断 GPU 侧的电源与时钟，HDMI 控制器的判定通常不满足，这一条核对的是拒绝与原因行，不是读数。

7. 卸载：

   ```
   pwsh -NoProfile -File C:\rock5t\regpeek\uninstall-regpeek.ps1 -PackageDir C:\rock5t\regpeek
   ```

   判据：末两行为 `device gone` 与 `driver store clean`；再运行 `regpeek.ps1 0xFD7C0530 1` 回 `win32 2`（设备不在），退出码 3。

## 判据汇总

本模块的工具改动由电脑上的自测判：`regpeek` 的纯函数主机单测，以及 `gpudiag.ps1` 的结构自测与 ABI 核对。开发板测试的七步要装卸根设备驱动，按上一节手工运行，不进判据汇总；翻转拒绝时 `gpudiag disp` 的完整输出由切片 `flip-reject-disp` 判。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/gpudiag.ps1` `gpu-win:tools/regpeek.ps1` `gpu-win:tools/build-regpeek.ps1` `gpu-win:tools/install-regpeek.ps1` `gpu-win:tools/uninstall-regpeek.ps1` `gpu-win:tools/fetch-logs.ps1` `gpu-win:regpeek/` | `—` |
| `regpeek` | L2 | `pwsh -NoProfile -File test/run-regpeek.ps1` | `^SELFTEST-REGPEEK: PASS$` |
| `selftest` | L2 | `pwsh -NoProfile -File tools/gpudiag.ps1 selftest -Header driver/rk3588gpu_ioctl.h` | `^selftest: OK$` |
| `flip-reject-disp` | 切片 | `TST-HLP-DIAG:flip-reject-disp` | `—` |

- `flip-reject-disp` 先读一次 `gpudiag disp`，再用 `gpudiag flipreject 1` 让驱动拒绝下一笔翻转一次（Escape 0xE0F，不重启 GPU 设备），在会话 1 里按原样重画任务栏几次让桌面交出翻转，然后每 2 秒读一次 `gpudiag disp`，直到 `scan` 行的 `reject` 计数变化或到 70 秒。判注入设上、`reject` 恰好多 1、拒绝之后的完整输出与拒绝之前行数相同（只数 `--- driver log` 之前的诊断段，其后的驱动日志尾巴长短随日志量变化，不计）、有 `disp: OK`、没有 `ERROR:` 行、退出码 0，内核日志有设定注入的一行、没有超时恢复；切片结束时 `gpudiag flipreject 0` 关掉没用掉的注入。期望的行数取同一次运行在拒绝之前的读数，不绑定显示器。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-05 | 0.0.1105.158 | 没有出现翻转拒绝时，`gpudiag disp` 与上一包行数相同（488 行）。出现翻转拒绝时的完整输出在开发板上还没有验证。寄存器工具 0.2.0.49：先装旧包再直接装新包，绑定到新包；7 个 CRU 读数与 `gpudiag rphys` 相同，窗口外拒绝，卸载后设备与驱动库都干净 |
| 2026-11-06 | 30.0.1106.2006 | 寄存器读取工具新包：CRU、PMU1 读数与 `gpudiag rphys` 逐字相同；`0xFDE800B0` 读到 `0x00000255`；两页 I2S 读到，`0xFD7D0000` 与 `0xFDDF1000` 回 `REFUSED outside-window`；开发板不复位。 |
| 2026-12-10 | 30.0.1209.2345 | 寄存器读取工具 0.1.37.0（含外部审查的修复）七步：CRU 七个字与 PMU1 一个字和 `gpudiag rphys` 逐字相同。第一个口空着、已下电：`0xFDE800B0` 读到 `0x0000026A`（三路视频时钟关），`0xFDE80864` 回 `REFUSED hdmi-clocks-off`，`0xFDE80040`、`0xFDE80820` 回 `REFUSED hdmi-offset-never-read`，`0xFD7D0000` 回 `REFUSED outside-window`，都退出码 1；第二个口在出图，`0xFDEA0864` 读到 `0x00000200`。USB-DP PHY0（usbc 驱动在驱动包里、DP 在出图）四项核对满足，`0xFED88350` = `0x000000EE`、`0xFED88104` = `0x00000044`。停用 GPU 设备后 CRU 不变，PMU1 `+0x290` 由 `0xFFFF8AA3` 变为 `0xFFFF8001`（GPU 与编解码五个域下电，`PD_VO1` 仍上电），两页 I2S 都读到 `0x7200000F`，两个 HDMI 控制器的 `0xB0` 都读到 `0x0000026A`；重新启用后两台显示器回来，内核日志 E 行 0。卸载回 `device gone` 与 `driver store clean`，再读回 `win32 2`、退出码 3。开发板全程没有复位、没有停止响应。第一个口在出图时 `0xB0` 以上的读数这一次没有取 |
| 2026-12-12 | 30.26.1212.2241 | 翻转拒绝时 `gpudiag disp` 的完整输出由切片 `TST-HLP-DIAG:flip-reject-disp` 判过，全项通过：注入前 `FLIPREJ before lines=28 reject=0 exit=0`；设定 `flipreject: set 1, applied 1; armed, the next flip is injected`；会话 1 重画任务栏 6 次（`NUDGE tray=0x1011E redraws=6`）之后 `FLIPREJ after lines=28 reject=1 exit=0 waited_ms=6171`。拒绝之后的诊断段与拒绝之前的行数相同（28 行，只数 `--- driver log` 之前），有 `disp: OK`，没有 `ERROR:` 行（读 704 行），`scan … flip 875 / reject 1`；内核日志有 `I disp: FlipRejectOnce 0 -> 1 (set by escape 0xE0F, the next flip uses it, no GPU device restart needed)`，没有 `tdr: ResetFromTimeout`；切片结束时 `flipreject 0` 关掉没用掉的注入。同一项在 30.26.1212.2101 上另跑过一次（`waited_ms=24978`，其余各项相同）。出处 `20261212-2249-board-run/summary.txt` 第 68～79 行与 `20261212-2113-board-run/summary.txt` 第 253～264 行（日志不入库） |
