# 停机交回的测试

本文件写停机交回的主机单测、开发板判据与验证记录。

## 主机单测

`pwsh -NoProfile -File test\run-disp.ps1`

`test\disp\test_power.c` 的 `TestPostKeep` 覆盖纯函数 `RkgDispCalcPostKeep`（`driver/dispout_calc.c`）。两个口都亮、目标分别为 0 与 1 的两组都期望 `RKG_DISP_POST_KEEP_NOT_SUPPORTED`，且 `Port1ToFw` 与 `Port1Off` 都为 0。只有第一个口亮、目标为 0 时，另测模式不同与非活动拓扑，期望仍然保留第一个口并选各自的原因。其余用例覆盖只有一个口亮时的保留规则、入参目标没有接显示器、两个口都不能用、目标 2 与 `D3DDDI_ID_UNINITIALIZED`。目标 2（DP）的用例按“点亮、没点亮”各一组：一律 `RKG_DISP_POST_KEEP_PORT0`、改选第一个口，规则名写出 DP 输出点亮没有；目标 2 与第二个口都接着（第二个口在活动拓扑）、第一个口没接、两个 HDMI 口都亮三种情形各一组；目标 0 与 1 的结论不因目标 2 点亮而改变；目标号 3 与 `0xFFFFFFFE` 回 `RKG_DISP_POST_KEEP_NOT_SUPPORTED`。开发板复制拓扑与两份固件帧缓冲几何也按原值输入。

保留第二个口且桌面是 AFBC 时，交回按固件帧缓冲的宽、高与行距把 CLUSTER1 整张写成线性桌面表（`RkgDispSwitchDesk`，`driver/dispout_post.c`）。这一步与交回路径本身（读回确认、失败返回）都不在主机单测里，也不上板，见[开发板判据](#双口交回与启动收尾的开发板判据)。

同一命令的启动收尾一组只覆盖第二个口启动收尾的门判与清位纯函数。开发板故障输入为 `dsp_if_en 0x00060028`、HPD 1、其它缺项 0，门判期望选中收尾；清位纯函数的期望结果为 `0x00060008`，只清 hdmi1 使能位，其它位不变。正常开机的 `0x00020008` 经清位纯函数保持不变；HPD 低与其它缺项非 0 都不选中收尾。这些用例不执行内核 MMIO 的读、写、读回，也不验证收尾与复检的实际编排。

同一命令的 `TestPostClean`（`DSP-BOOT-HAND post cleanup`）运行纯函数 `RkgDispCalcPostClean`（`driver/dispout_calc.c`），输入保留口、该口当前桌面窗口与几何：

| 组 | 输入 | 期望 |
|---|---|---|
| 开发板回执，保留第一个口 | 1920 × 1080、行距 7680、保留口 0、桌面 ESMART2 | 每行 7680 字节、1080 行、整块 8 294 400 字节、窗口 ESMART2（8） |
| 开发板回退，保留第二个口 | 同一组几何、保留口 1、桌面 ESMART0 | 范围相同、窗口 ESMART0（2） |
| `DeskCluster` bit1 = 1，保留第二个口 | 保留口 1、桌面 CLUSTER1 | 窗口 CLUSTER1（1），使能位在 `WIN_CTRL0`（`0x1200`） |
| 各窗口的使能位偏移 | ESMART0、ESMART2、CLUSTER2 | `0x1810`、`0x1C10`（`REGION0_CTRL`）、`0x1400`（`WIN_CTRL0`） |
| 桌面窗口不在窗口表里 | 窗口 4、`0xFFFFFFFF` | `BAD_ARG`，使能位偏移留在 0 |
| 行距大于宽 × 4 | 1280 × 720、行距 5120 | 整块按行距计算（3 686 400 字节），每行写宽 × 4 |
| 宽 0、高 0 | 1920 × 0、0 × 1080 | `BAD_GEOM`，范围字段留在 0 |
| 行距短于一行 | 1920 × 1080、行距 7676 与 0 | `BAD_PITCH` |
| 恰好 256 MiB | 4096 × 16384、行距 16384 | 受理，整块等于上限 |
| 多一行 | 4096 × 16385 | `TOO_BIG`，范围字段留在 0 |
| 保留口号越界 | 保留口 2 | `BAD_ARG` |
| 出参为空 | `NULL` | `BAD_ARG` |

几何按开发板实测的两份原文输入：`acquire: status 0x00000000 w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e76e0000 target 4294967295 acpi 0` 与 `acquire fallback: status 0x00000000 width 0 -> fb 0x00000000e76e0000 1920x1080 pitch 7680 A8R8G8B8 (VP2 readback timing)`。

同一命令的 `TestPort1StandbySettle` 运行第二个口待机回执的处置，共 10 条，判定直接调驱动里的纯函数 `RkgDispCalcPort1HoldAction`（`test/disp/test_power.c`、`driver/dispout_calc.c`）：

| 组 | 输入 | 期望 |
|---|---|---|
| 开发板原文的两个取值 | `int_raw` 0x000002af、`dsp_ctrl` 0x8000000f | bit6（`dsp_hold_valid`）是 0，bit31（standby）是 1 |
| 关之前已在待机 | 关之前的待机位取开发板 `dsp_ctrl` 的 bit31，关之后 `int_raw` 取 0x000002af | `ALREADY`：不读回执、不再关一次，块与池正常释放 |
| 关之前已在待机，回执位也置上 | 待机位 1、回执 1 | 仍 `ALREADY`：待机位先判，残留的回执位不改变结论 |
| 关之前已在待机，再关一次报告了回执 | 待机位 1、再关一次的回执 1 | 仍 `ALREADY`：这一类永不计成再关一次成功 |
| 待机确认 | `int_raw` 0x000002ef（bit6 置上），关之前不在待机 | `NONE`：不动硬件、不计数 |
| 没有确认，再关一次确认 | `int_raw` 0x000002af，关之前不在待机，再关一次的回执置上 | `RETRIED`：块与池正常释放 |
| 没有确认，再关一次仍没有确认 | `int_raw` 0x000002af，关之前不在待机，两次都一样 | `LEAK`：块与池不释放（`Dev->Leaked`） |
| 其余位混在一起 | `int_raw` 全 1 与全 0 | 只看 bit6；全 0 时由再关一次决定 |

`RKG_DISP_CALC_P1HOLD_*` 的值在纯头 `driver/dispout_calc.h`，驱动、纯函数文件与主机单测共用。判定只有一份，在 `dispout_calc.c` 末尾；改判定时这一组会失败。

`pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp` 的四个用例（`test/kshim/test_kmd_disp.c`）覆盖 `PD_ESMART` 关着时的判定与停机路径，后面的三例是回归：

| 例 | 输入 | 期望 |
|---|---|---|
| `disp-esmart-down-decide` | `PwrPdOff` 为 1，`SYS_STATUS0` 为 `0x00009002`（开发板实测 `0x00001002` 加 bit15） | 窗口 3、8、9 回真；ESMART0（2）与 CLUSTER2（6）回假；跳过计 3 次，原因行只写一次 |
| `disp-esmart-down-but-on` | `PwrPdOff` 为 1，`SYS_STATUS0` 为 `0x00001002` | 窗口 8 回假，跳过 0 次 |
| `disp-esmart-down-no-timeout` | `PwrPdOff` 为 0，`SYS_STATUS0` 为 `0x00009002` | 窗口 8 回假，一个寄存器都不读 |
| `disp-esmart-down-stop` | 停设备之前 `PwrPdOff` 为 1、`SYS_STATUS0` 为 `0x00009002`：停设备再开一次域时 `PD_ESMART` 的轮询超时（虚拟 MMIO 不会因为写 `SYS_PD_CTRL` 清 bit15），与开发板上开域超时同一个前提 | 停机全程 `0xFDD91A00`～`0xFDD91FFF` 之间没有写也没有读（ESMART1～3 的块）；开域超时行与"第一个口没有交回"的 `E` 行各一条；上下文正常释放 |

第五例是回归：现有 `disp-stop-cleanup` 在 `SYS_STATUS0` 为 `0x00001002` 时停机的结论与改动前相同。kshim 的轨迹对读也记一笔（`KSHIM_MMIO_EVENT.Write` 为 0），第四例据此同时核读与写，不需要另挂读回调。

同一命令的 `post-handback-shell` 核停机交回的 DDI 外壳（`driver/device.c` 的 `RkgDispStopDeviceAndReleasePostDisplayOwnership`）：① 外壳收到 `DisplayInfo` 为 NULL 时原样回本体的 `STATUS_INVALID_PARAMETER`，停机交回的 DDI 计数加 1、`StopDevice` 计数不变；② 状态照 `test_kmd_dispext.c` 的 `dispext-post-stop-clear` 摆（固件帧缓冲、`FwScanPa`、`AcquireInfo`、ESMART2 的 MST），可见性那一笔照常生效：直接调本体成功、`DisplayInfo` 是固件地址、`StopDevice` 计数不变（本体不停设备）；再经外壳成功、`StopDevice` 计数加 1、显示上下文随停设备释放、有 `stop+release: target 0 -> keep port 0` 行、没有 `the device stop failed`。外壳的成功支路在开发板上要等下一次换包才跑到，这一例是换包之前唯一的证据。

同一命令的 `TestPort0WbLinkOrder`（`DSP-HDMI-H20 port 0 write-back link order`）核对第一个口交还时的链路次序（`RkgDispCalcPort0WbSteps`，见[第一个口交还时的链路次序](design.md#第一个口交还时的链路次序)）。开发板实测输入：Pixio 接第一个口、复制模式 4K60 下重启 GPU 设备，写回快照的 148 500 kHz，写回之前 `scramb_config0 last wrote 0x1, state on`。期望第一步关链路，之后才恢复视频端口与 PHY，最后设链路且零写入；状态"关"与"未知"而显示器不声明 SCDC 时与改前相同；第二个口的关停表与改前逐项相同。逐条用例见 [HDMI 2.0 高码率 › 测试](../../hdmi/hdmi20-tmds/testing.md)。

第一个口交还的开发板判据：Pixio 接第一个口、复制模式 4K60，运行一次 `pnputil /restart-device ACPI\RKCP3005\0`。日志 `port 0 restore (stop)` 各行之前有 `write-back steps 3: [link off] [restore vp2 and phy0] [link set] (…)` 与 `link off first: scrambler state on …` 与 `disp.hdmi: port 0 link off: … scdc tmds_config <读数> -> 0x00, scramb_config0 wrote 0, state off`；没有 `E disp.hdmi: port 0 link: cmu_status has clock off bits` 行；重启后第一个口仍点亮 4K60。这一条未上板验证。

## 双口交回与启动收尾的开发板判据

1. 打开第二台显示器，确认两个口都亮。原地升级一次，再运行一次设备重启：

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   每次之后，Linkr 都回到桌面，`gpudiag link` 的两个口都为 `lit on`。日志出现新的 `keep port none (both ports are lit; …)` 拒绝行或普通停设备行。拒绝行写两个口的 `connected`、`active`、模式与 `clone`。不得出现 `missing hdmi1_free` 之后的 `connect deferred`。
2. 若启动预检发现 hdmi1 遗留，日志依次出现 `port 1 start preflight: hdmi1 is still enabled`、`port 1 off: layer closed, vp restored …, phy1 reset, tx_on restored` 与 `port 1 start preflight recheck`。收尾后 hdmi1 使能位仍置上时，收尾与复检之间还应出现 `hdmi1 enable clear succeeded`，并写出 `dsp_if_en` 的写前值、写入值与读回值；开发板原值 `0x00060028` 对应写入值 `0x00060008`。复检成功后有点亮行；复检仍然失败时有一行 `W`，写出全部预检取值。
3. 用 `HdmiTestMask` 为 2 模拟只接第一个口，再原地升级。交回应保留第一个口：`target 0 -> keep port 0 (target 0 keeps the firmware framebuffer)`。Linkr 回到桌面，`kernel.handback` 不再为 `none`。启动行的固件路径与来源应与随后 `fw: reading …` 的实际读取路径一致。
4. 两个口都亮时运行回归。回归里交换链的帧率项不低于 55 帧、D3D 探针项通过；其余差异只允许回归脚本自己的判据问题。

这些判据未上板验证。

## 单口原地升级后的交回判据（已上板）

只接第一个口时原地升级一次：

1. 停设备那一步经过交回：`disp.post: stop+release: target 0 -> keep port 0 (target 0 keeps the firmware framebuffer): firmware fb 0x… 1920x1080 pitch 7680 fmt 22 acpi 0, port 0 on the firmware buffer, port 1 not lit`，前面按顺序有确认光标关着（两个光标窗口各一行）、清黑、点亮保留口几行（[design.md](design.md) 的“顺序”第 6、11 步）。
2. 新映像启动后先看拓扑：只剩本驱动一台适配器、第一个口在 (0,0) 才算这一趟结束。出现 `ROOT\BASICDISPLAY` 时按[热更新流程与检查](../../../install/hot-update/procedure/README.md)的判据重启一次 GPU 设备；这一次重启与交回的返回值无关，交回照旧返回成功并填真实几何。
3. 两个口都亮（都在活动拓扑里，`Active` 非 0）时上面的拒绝规则不变：交回仍返回 `STATUS_NOT_SUPPORTED`（`keep port none (both ports are lit; …)`），由 `DxgkDdiStopDevice` 收尾，升级后两个口都有桌面。交回被拒之后仍可能出现第 2 条那个基本显示适配器残留，两种都实测过：一次两个口都亮（复制拓扑）的原地升级拓扑里列出 `ROOT\BASICDISPLAY\0000`、适配器 `00000000:0000BAA1`，新映像的 `acquire` 行是 `w 0`、`target 4294967295`，重启 GPU 设备一次后只剩本驱动一台；另一次两个口都亮的回归没有见到它。判据与这一次重启都写在[热更新流程与检查](../../../install/hot-update/procedure/README.md)，与交回的返回值无关。

## 通用开发板判据

1. 进新路径，确认桌面正常。
2. 让系统停一次 GPU 设备，同时在电脑上用 Linkr 每秒截图：

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

3. 结果：
   - 不蓝屏，约几秒内回到桌面。
   - 日志有 `disp.post: stop+release: target <n> -> keep port <0|1> (<规则名>)` 行（交还接口被调）或 `disp: port 0 released` 行（普通停止的写回），按实际记下是哪一种。
   - 两个口都在活动拓扑里（都点亮，例如复制拓扑下两个口都有源）时，不得接受交回。若系统传目标 1，日志应是 `target 1 -> keep port none (both ports are lit; …)`，随后由普通停设备收尾；若系统没有调交回接口，则直接出现普通停设备行。
   - 两路都接着时，第二个口先出现 `disp.mode: port 1 off: layer closed, vp restored (wait hold 1), phy1 reset, tx_on restored`，随后是 `disp: context destroyed`；重启后第二个口重新点亮（`disp.mode: port 1 start: lit at 1080p60…` 或热插拔线程的接上日志）。
   - 复制模式下停止不蓝屏；重启后回到扩展桌面，`DSP_IF_EN` 的 hdmi1 字段不含 `[19:18] = 2`。
   - 重新启动后有 `disp: port 0 taken over` 行。
4. 只有一个口亮、交回返回成功时，交回前的清理在交回行之前按下面的顺序出现三行，全部是 `I`：
   - `disp.post: stop+release: firmware framebuffer 0x00000000e76e0000 cleared to black (1920x1080 pitch 7680, 8294400 bytes through a write-combined mapping, unmapped)`：清黑范围与交回行报告出去的宽、高、行距一致。
   - `disp.post: stop+release: the hardware cursor layer (esmart3) is off (region0_ctrl 0x…)` 或 `… was still on, now closed: region0_ctrl 0x… -> 0x…, commit confirmed (polls …), readback win_en 0`；后者说明 `RkgDispStop` 的光标一步没有生效，这里补上了。紧接着是第二个口光标窗口的同一行，窗口名是 `esmart1`。
   - `disp.post: stop+release: port 0 window 8 is already visible (region0_ctrl 0x…)` 或 `… visible: region0_ctrl 0x… -> 0x…, commit confirmed …, readback win_en 1`。
   - 交回行尾有 `the buffer is cleared to black, the cursor layer is off and the kept port is visible`。三行里缺哪一行，就是那一步没有确认，交回会返回 `STATUS_UNSUCCESSFUL`，系统改调 `StopDevice`。
   - 画面：截图里交回那一刻两个口都是黑底（不是旧桌面、不是画面错乱）；Linkr 每秒截图看到的是黑屏，不是本驱动的旧画面。
   - 这一步未上板验证。

5. 第二个口的待机回执，在两路都接着、第二个口点亮着时停一次设备，按下面的顺序判读：
   - 出现 `disp.vop2: port 1 was already in standby before the close: …` 时，关之前 VP1 就在待机：这一次停止不读回执、不再关一次，也不置 `Dev->Leaked`，块与池正常释放。复制模式下必定是这一种；开发板实测那次停止读到的 `dsp_ctrl 0x8000000f` 属于这一种。
   - 出现 `disp.vop2: port 1 standby confirmed: … dsp_ctrl now …` 时，后面不该有再关一次的行。
   - 出现 `disp.vop2: port 1 standby not confirmed: …` 时，紧接 `disp.vop2: port 1 standby was not confirmed by the close: …`，随后又一次 `disp.vop2: port 1 standby committed: …`（再关那一次）。
   - 再关那一次确认了：`disp.vop2: port 1 standby confirmed on the second close: …`，随后 `disp: context destroyed`，非分页池回落。这一次再关发生在接口位与 `CLKSEL_CON112` 已写回、PHY1 已复位之后，还能不能等到回执未验证。
   - 两次都没有确认：`E disp.vop2: port 1 standby still NOT confirmed after the second close: …`。这一次停止之后非分页池不回落，按“要重启”判定，下一次升级前重启。
   - 停设备进入销毁路径时必有 `stop device: disp leaks: scanout block <n>, display context <n>, vop_mmu paging <n>, port 1 standby unconfirmed <n> (<n> confirmed on the second close), reset <n> (refused <n>)`；当 `Dev->Disp` 为空时，销毁直接返回，没有这一行。反复重启设备时四个泄漏计数只增不减。
   - 这一步未上板验证。

> 注意：`pnputil /disable-device ACPI\RKCP3005\0` 在这块板上返回 `Cannot disable critical system device`，无法停用 GPU 设备。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-BOOT-HAND[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列交回的主体 `driver/dispout_post.c`。停止顺序所在的 `driver/dispout_core.c`、关输出所在的 `driver/dispout_mode.c` 与纯函数所在的 `driver/dispout_calc.c` 同时属于别的显示模块，写进 `源码` 行会让别的模块的改动把本模块的读数判旧；判据文件的 `Paths` 另列了前两个文件，改动时要重跑本模块的切片。

两个切片都靠重启一次 GPU 设备走停止设备与启动，判这一次重启的内核日志：

- `both-restart`：两个口都亮时重启（上面“双口交回与启动收尾的开发板判据”第 1、2 条，“通用开发板判据”第 3、5 条）。判停止一侧走普通停止的写回或“两个口都亮”的拒绝、第二个口先关输出、待机回执按三种处置之一且第一次没确认时有再关一次确认的行、停止汇总的扫描块与上下文计数为 0；启动一侧第一个口接管、第二个口没有推迟连接、启动预检发现 hdmi1 遗留时先收尾再复检（没遗留时这几条判 `SKIP`）；重启之后 `gpudiag link` 两个口都点亮。重启之前任一口不亮时判 `INVALID`。
- `single-mask`：开关 `HdmiTestMask` 写 2，只亮第一个口时重启（“双口交回与启动收尾的开发板判据”第 3 条以重启 GPU 设备代替原地升级，“通用开发板判据”第 4 条）。系统这一次调不调交回入口由系统定；没调时清理几条判 `SKIP`，调了时判交回保留第一个口、交回行之前依次有清黑、两个口的光标窗口、保留口可见三类行，清黑范围与交回行的宽、高、行距相同。

原地升级（换驱动包）时的交回由[热更新流程与检查](../../../install/hot-update/procedure/README.md)的 `INS-HU-PROC:upgrade-once` 判（`hot-update-check.ps1` 的 `kernel.handback` 等项）。“双口交回与启动收尾的开发板判据”第 4 条的回归两项（交换链帧率、D3D 探针）是整套回归的读数，不另写切片。第二个口“再关一次”那一支只在第一次关没有回执时走到，没有开关能造出来，`both-restart` 走到时判、走不到时 `SKIP`。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_post.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `both` | 切片 | `DSP-BOOT-HAND:both-restart` | — |
| `single` | 切片 | `DSP-BOOT-HAND:single-mask` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.137 | 重启 GPU 设备时经过普通停止：`port 0 released: wrote back the firmware scan address 0x00000000e76e0000 (was 0x00000000df409000), settled 40 ms`。画面黑约 2 秒后重新接管、回到桌面。交还接口 `DxgkDdiStopDeviceAndReleasePostDisplayOwnership` 没有被调用，未验证 |
| 2026-11-02 | 0.0.1102.308 → .407 | 只接第一个口时原地升级：交回经过 `stop+release: target 0 -> keep port 0 (target 0 keeps the firmware framebuffer)`，清黑、关光标、点亮保留口三行齐；新映像的 `acquire` 回执宽度为 0，拓扑里留下 `ROOT\BASICDISPLAY\0000` 在 (0,0)、本驱动第一个口在 (1920,0)；`pnputil /restart-device "ACPI\RKCP3005\0"` 一次后只剩本驱动一台适配器在 (0,0)。同一次开机里两个口都亮的回归中交回仍被拒（`keep port none (both ports are lit; …)`），那一次没有见到基本显示适配器留下 |
| 2026-11-02 | 0.0.1102.806 → .916 | 两个口都亮（复制拓扑，`PX27U Wave` 与 `Linkr 1080P60` 都 `active=True`）时原地升级：交回按设计被拒 `target 1 -> keep port none (both ports are lit; …)`，装包日志走“不额外重启设备”那一支；装完包拓扑里仍列出 `ROOT\BASICDISPLAY\0000`（适配器 `00000000:0000BAA1`，1 条路径 `targetAvailable=False` 未列出，没有桌面位置），新映像的 `acquire` 行 `w 0`、`target 4294967295`，另有驱动自己打的 `acquire fallback` 行；重启 GPU 设备一次后拓扑只剩本驱动一台适配器（`00000000:0099DDEB`），两个口都回到桌面。即“交回被拒”与“留下基本显示适配器”可以同时发生，现行判据对这一情形同样会触发一次重启 |
| 2026-10-29 | 0.0.1029.5、.14、.17 | 只亮第一个口时 .5 → .14 原地升级：`stop+release: target 0 -> keep port 0 (target 0 keeps the firmware framebuffer) … port 1 not lit`，黑约 4.0 秒（旧驱动拒绝时约 8.8 秒）；启动行 `firmware path \SystemRoot\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_…\mali_csffw.bin (driver library directory (service ImagePath))`。两个口都亮时 .14 → .17 原地升级与重启设备各一次，系统都没有调交回入口，经过普通停止，黑约 5.9 秒与 1.7 秒，之后两个口都 `lit on`；第二个口启动检查都是 `hdmi1_free 0x00020008 ok … ready`。两个口都亮时回归里交回被调 3 次，都是 `target 1 -> keep port none (both ports are lit; accepting the hand back would leave the other port without cleanup); port 0 connected 1 active 0 …, port 1 connected 1 active 1 …, clone 0; … returning NOT_SUPPORTED`，之后第二个口正常点亮，回归里交换链的帧率项 60.15 帧、D3D 探针项通过。启动收尾那条路径（`hdmi1_free` 被占、HPD 高）这次没有经过 |
