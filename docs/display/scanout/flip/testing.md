# 翻页的测试

本文件写主机单测、开发板测试与验证记录。

## 主机单测

纯函数在 `driver/dispout_calc.c`，测试在 `test/hosttest_disp.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

判据：脚本输出 `SELFTEST-DISP: PASS` 与 `hosttest_disp: N ok, 0 FAIL`，编译 0 警告。

| 组 | 覆盖什么 |
|---|---|
| `DSP-SCAN-FLIP flip` | 整面长度按行距计算；几何为 0、行距装不下一行、整面到 4 GiB 时返回 0；页对齐、地址为 0、正好 4 GiB、整面跨 4 GiB；块内、块尾、块不存在、低于块基址；块正好装下与差 1 字节 |
| `DSP-SCAN-FLIP directflip` | 提交模式能否直接扫描：两档 32 位 RGB、带填充的行距、四种不兼容格式、行距不足与几何为 0 |
| `DSP-MPO-FLIP mpo` | 多平面叠加这一次翻页的平面参数：开、关、平面数 0、多于一个平面、图层号非 0、源非 0，以及源先于平面数判断 |
| `DSP-SCAN-FLIP flip targets` | 翻页写哪几个口：开发板上重启设备（点亮 → 提交 0->1、`ptrans 0` → 翻页 → 两次超时恢复后重提交）与冷开机（提交 → 关输出 → 重新点亮 → 提交 `ptrans 1` → 翻页），上下文取清零与新建两种，都要第一次翻页就写到第二个口；另有两种复制、两种扩展与旧判断复现开发板上的 `target mask 0` |
| `DSP-SCAN-FLIP flip per port` | 就绪选口、逐口确认与关着的目标：就绪位图是位图的子集，位图 0～3 与就绪位图 0～3 全组合逐个核对；两个口都读回了新地址才确认、只换一个口不算、确认前来第二张翻页按新地址重新确认、没有口确认时不生效（地址取开发板实测的源 0 `0xdec20000`、源 1 `0xdf409000` 与固件帧缓冲 `0xe76e0000`）；扩展、复制、单路径与端口未就绪几种拓扑下，关着的目标集合逐格核对 |
| `DSP-HDMI-P0SW port0 scan pick` | 端口 0 的缓冲长度判定：四组窗口与缓冲、边界、开发板固件窗口配 1080p 提交；换模式失败后送来 720p 缓冲时端口 0 一直扫描固件帧缓冲、翻页仍然完成。组归[第一个口的模式切换](../../hdmi/port0-mode-switch/testing.md#主机单测) |
| `DSP-SCAN-FLIP port0 flip plan` | 第一个口桌面窗口在一笔翻页里的写法：配得上待写描述写整张表、配不上不写并给原因、窗口不知道只写地址。组归[第一个口的模式切换](../../hdmi/port0-mode-switch/testing.md#主机单测) |
| `DSP-HDMI-VP window pitch` | 整张表按缓冲的行距写：宽 × 4 的窗口描述遇到分配行距 3072、5632 的缓冲时写整张表（VIR 取缓冲行距）；同行距按原样写、窗口不知道只写地址、行距不到一行或缓冲按自己的行距差 1 字节时不写、宽高与描述不同时不写。组归[第一个口的模式切换](../../hdmi/port0-mode-switch/testing.md#主机单测) |
| `DSP-SCAN-FLIP flip refuse` | 判断表每一支的选支与记账。直接以纯函数 `RkgDispCalcFlipBranch` 为被测对象：全部通过、第 4 条、第 5 条两支、第 6～13 条、慢路径超时、慢路径预核失败、普通翻页共 16 组，逐组核支号、返回码、`Wrote`、由谁报、记成已扫的地址与编号，并把结论经 `RkgDispCalcFlipRefuseApply` 落到源记录的副本上（待确认清 0、已扫三号、`ScanRefused`）。写点笔数接到被拒分支：按结论里的 `Wrote` 执行一遍写入计划（`NONE` 0 笔、`ADDR`/`PRIOR` 各 2 笔，走假 Mmio），笔数与期望不符即失败；另核改一项判据（口就绪、光圈段、光圈地址核对、写点、慢路径、强制开关）支号必须跟着变、第 10 支（光圈地址核对失败）与第 11 支（越过光圈尾）输入不同、四种 `Wrote` 说法与三种由谁报。退役前板上输入为 1920×1080、行距 7680、块基址 `0xDEC20000`、下一块 `0xDF409000`、`present id 1`、`seg 0 addr 0`。`FlipRejectOnce` 的命中判定：`RkgDispCalcFlipInject` 按开关值、路径、`Shadow`、`Issued` 与已命中逐项核；`RkgDispCalcFlipInjectSlow` 按开发板实测的开机慢路径序列核，第二个口 CLUSTER1 的旧地址取复位值 0 与实测的 0xD6A10000（线性与 AFBC 两种布局），0 不注入，四笔序列 0、0xD6A10000 × 3 只在第二笔命中一次，开关 0、1、2、4 都不命中。同一组的后一段（`TestFlipRebind`）核写点拒绝的原因（`RkgDispCalcDeskWriteWhy`）：开发板的四笔（端口 1 CLUSTER1 线性 `0xd6a10000`、端口 0 CLUSTER2 AFBC `0xdf409000`、端口 1 CLUSTER1 AFBC `0xd6a10000`、端口 0 ESMART2 线性固件帧缓冲 `0xe76e0000`）都满足，端口 2、地址 0、4 GiB、`0xd6a10800`、布局 2、未定的布局值 `0xFFFFFFFF`、Esmart0 上的 AFBC 各写出字段与取值，并在 3 端口 × 6 窗口 × 3 布局 × 4 地址共 216 格里与写点自己的判据逐格一致 |
| `DSP-MPO-AFBC flip afbc` | AFBC 布局的整面长度、写清单与切换计划。按开发板实测的第 3 版单平面翻页（1920×1080、格式 21、旋转 1、退役前段 2 地址 `0xdf409000`、源 1 → 端口 0、桌面 CLUSTER2）按线性与 AFBC 各走一遍：线性整面 8 294 400、AFBC 总长 8 486 400，线性两笔（MST `0x1410`、`CFG_DONE` `0x00048004`）、AFBC 三笔（加 `HDR_PTR` `0x1458`）；1366×768 的 AFBC 行距 5504 与提交模式 5632 不同；64×64 与 16384×16384 的边界；容量不足、Esmart 桌面、布局值 2、非页对齐四种拒绝 |
| `DSP-SCAN-FLIP port1 window description` | 第二个口的窗口描述带提交号之后的选写法（`RkgDispCalcDeskFlipPlan`）：开发板开机的两次提交（3840×2160 行距 15360 提交 #1、1920×1080 行距 7680 缩放到 3840×2160 提交 #2），提交 #2 之后送来的 3840×2160 旧主表面不写（size）、1920×1080 新主表面写整张表；更早提交的翻页不写（seq）；几何不变的提交 #3 与更晚的提交仍然写；提交号跨 0x7FFFFFFF 回绕按先后判；第一个口第 55 包的 1280×720 行距 5120（提交 #4）与 1920×1080 行距 7680（提交 #5）同一个判定。每例另核不给原因出参时结论相同；两个窗口的打包值逐位核对 |
| `DSP-SCAN-FLIP port1 flip plan` | 第二个口与第一个口同一个选写法（`RkgDispCalcDeskFlipPlan`），这一组的描述提交号取 0（不限）：开发板实测的 720×480 行距 3072、源 1920×1080 缩放到 3840×2160 写整张表；提交号 1 与负数都写；行距恰好一行写、不到一行或长度差 1 字节不写；3840×2160 的缓冲配 1920×1080 的窗口记录不写；AFBC 在 ESMART0 不写、在 CLUSTER1 写、没有长度不写；没绑桌面时线性只写地址、AFBC 不写；布局值 2 与未定值 0xFFFFFFFF 不写。每例另核不给原因出参时结论相同；写法常量三种 |
| `desk enable after tdr` | 整卡复位之后桌面窗口使能位的处置（`RkgDispCalcDeskEnPlan`）：开发板实测的次序（复位关了第二个口的 CLUSTER1 `0x40818000`，可见性关 → 第一笔翻页写整张线性表 `0x40000000` → 可见性开）翻页写 0 并清标记、可见性开写 1；系统不调可见性时只写地址的翻页对可见源写 1、对不可见源写 0；先调可见性开时不写、标记保留，随后的翻页写 1；两个标记同时置着时都清；口关着时只记地址的翻页把 `OLD` 改成 `RECORDED`，按记录重写在 `OLD` 时不做、在 `RECORDED` 时按可见状态处置，可见性开在 `RECORDED` 时仍不写；标记清除时多平面全关标记的只写地址翻页写 1、可见性开写 1、整张表按可见状态写，重写与只记地址不动；标记的未知取值按 `OLD`、未知路径回 `HOLD` 且标记不动 |
| `desk enable after tdr, target 2` | 目标 2（CLUSTER0 / VP0）的各条路径经同一个纯函数（多平面全关标记按 0）与提交点亮的交址判定（`RkgDispCalcDpLitPa`）：`OLD`、源可见时可见性开 `HOLD`、随后源 2 的翻页（整张表）`ON` 并清标记；`OLD` 时提交点亮 `HOLD`、不交记录的复位前地址 `0x40818000`、标记不动，随后复制到目标 2 的翻页按可见状态处置并清标记；没点亮时翻页只记地址 `RECORDED`，可见性开仍 `HOLD`，随后点亮按复位之后的地址 `0x40000000` 开窗并清标记；`RECORDED`、源不可见时点亮不交地址、标记不动；这次提交没有地址时标记不动；标记清除时可见性开写 1、整张表按可见状态写、点亮仍然交地址；标记取值 0～3 与处置 0～4 全组合逐格核交址与清标记。开发板上没接 DP，地址取第二个口复位前后的实测值。读改标记的包装（`RkgDispDeskEnTake` / `RkgDispDeskEnDone`）读 `RKG_DISP` 与 Interlocked，不在主机上编译，按目标号 2 的读改由单测里同一写法的模拟函数代替 |
| `DSP-SCAN-FLIP all off standby` | 平面全关时等不等本口 `CFG_DONE` 的那一项（`RkgDispCalcMpoAllOffVpStandby`，规则见[全部平面关闭的规则](../../mpo/plane-flip/design.md#全部平面关闭的规则)）：第一个口取停扫描同一判据 `RkgDispCalcVp2Scanning` 的反值，`DSP_CTRL` 的读回取开发板实测值 —— `Port0VpStandby` 为 1 而读回 `0x0001000f` 时不等，`Port0VpStandby` 为 0 而读回 `0x8001000f` 时不等，读回 `0x0001000f`、`0x0000000f` 时等；未接管、`PortPowerOff[0]` 为 1、`Port0LeftOff` 为 1 各一格都不等。第二个口只看 VP1 `DSP_CTRL` 的待机位：`0x8001000f` 不等、`0x0001000f` 等，第一个口的结论不影响这一支。组合：把三格结论作为 `In.VpStandby` 交给 `RkgDispCalcMpoAllOffPlan`（桌面窗口在光圈之内、`PASSIVE_LEVEL`），`WaitCfgDone` 依次为 0、0、1，三格的 `CloseDesktop` 都为 1 |
| `DSP-SCAN-FLIP resume layout` | 休眠恢复写回上一次地址时按该口记下的布局选写法：该口记录是 AFBC 时计划只写地址，写清单是 AFBC 三笔（MST `0x1410`、`HDR_PTR` `0x1458`、`CFG_DONE` `0x00048004`，两笔地址同值）；写固件帧缓冲（`0xe76e0000`）按线性两笔；记录是线性时写回上一次地址也是两笔。输入取开发板实测的 1920×1080、退役前段 2 地址 `0xdf409000` 与固件帧缓冲地址 |

- 整张表一支的拒绝原因（`RkgDispCalcMpoClWhy`）在 `hosttest_mpo` 的 `DSP-MPO-AFBC cluster` 末尾：开发板开机那一笔（停在
  3840×2160 的窗口、1920×1080 行距 7680 的缓冲、`0xd6a10000`、`SYS_STATUS0` `0x00001002`）线性表按 `pitch` 拒绝，
  取值 7680、界限 15360；重绑后的几何排得出 13 笔；窗口、目标出屏、读通道号、电源各一条；同一块缓冲按 AFBC 表时
  字段是 `afbc buffer width`（1920 对 3840）；结果 OK 或没有入参时不写字段。
- `DSP-SCAN-PORT0 takeover` 覆盖换算前的地址可用性，见[第一个口接管的测试](../port0-takeover/testing.md)。
- `DSP-SCAN-SLINE scanline` 归[扫描行查询](../scanline/README.md)；`DSP-SCAN-FLIP` 的段标志字归
  [光圈段与 `vop_mmu` 映射](../../../kmd/memory/scanout-segment/testing.md)。
- 驱动侧路径（入口、两条写路径、拒绝、生效确认）进不了 `hosttest_disp`；`DSP-SCAN-FLIP` 核的是拒绝路径
  用到的纯函数结论（记账与上报的口径），寄存器一笔都不经它写。第一个口的普通翻页、注入的拒绝与帧开始的确认由
  下文的内核状态机测试在虚拟寄存器上核对，其余只能在开发板上看日志。
- 选口由 `DSP-SCAN-FLIP` 覆盖；就绪筛选与逐口确认的判定由 `DSP-SCAN-FLIP flip per port` 覆盖；换基址本身要真寄存器，没有主机单测。
  端口 1 的图层几何（`DSP-HDMI-VP layer geom`）归[视频端口与图层的测试](../../hdmi/vp-layers/testing.md)。
- 目标 2（DP）的翻页在纯函数一层由 `DPA-OUT-TGT dp afbc`（`test/hosttest_disp.c`）核对：CLUSTER0 是 Cluster 窗口，8 位与
  10 位 AFBC 的主表面都放行（不再判"只收线性"），10 位 AFBC 在 Esmart 窗口上仍拒绝；CLUSTER0 的两张表（线性 13 笔、
  AFBC 20 笔）由 `test/disp/mpo_cluster.c` 的 `DSP-MPO-AFBC cluster` 与 `DSP-MPO-AFBC cluster afbc` 与 CLUSTER1 逐笔对比（偏移差一个块，
  掩码与值相同）。整条翻页路径（`RkgDispFlipDp` 的寄存器写入与 VP0 提交）要真寄存器，没有主机单测，判据见
  [目标 2 的设计](../../../usbc-dp/output/target/design.md#DPA-OUT-TGT-SCAN%20扫描、翻页与中断)。

### 内核状态机测试

`test/kshim/test_kmd_disp.c` 与 `driver/` 下的源文件、内核垫片 kshim 一起编译成 x64 用户态程序，在电脑上运行翻页、帧开始确认与上报、停止设备收尾的生产代码，缺省开 AddressSanitizer。主机上没有 VOP2：测试登记一段虚拟寄存器窗口（`0xFDD90000` 起 `0x4200` 字节），写入照存，`CFG_DONE` 当场锁存；层序、归属与电源状态三个寄存器预置开发板读数。帧开始由测试置 VP2 的 `INT_STATUS`，再调中断服务例程与 DPC。测试不调用 `StartDevice` 与 `CommitVidPn`，而是直接设置这两步完成之后的状态：第一个口已接管，源 0 已按 1080p 提交到第一个口；`vop_mmu` 页表真建，两块缓冲映射进光圈。参数取 `test/fixtures/ddi/disp_board.h`（开发板实测）。kshim 记录全部寄存器读写，在运行中核对 IRQL 与锁序；每个用例结束时核对池、页与映射 0 泄漏，线程回到 `PASSIVE_LEVEL` 且不持锁。

```
pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_disp
```

结果：程序一段末行 `RESULT: PASS`，脚本末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。不带 `-Only` 时运行全部程序。

| 用例 | 条件 | 期望 |
|---|---|---|
| `disp-flip-refuse-recover` | 注入一次拒绝（`FlipRejectOnce` = 1）时翻到上一块缓冲，接着一次帧开始；再翻到新缓冲，接着一次帧开始 | 被拒的一笔一个寄存器都不写，返回成功，拒绝计数为 1，日志有 `no register written`；下一次帧开始报出被拒的地址（记成已扫描）；之后的翻页先写 ESMART2 的扫描地址、再写 `CFG_DONE` ← `0x00048004`，拒绝计数仍为 1；下一次帧开始报出新地址，源 0 的已拒绝标记为 0 |
| `disp-stop-cleanup` | 一笔翻页与一次帧开始之后停止设备的显示一段，之后再来一笔翻页 | 显示上下文释放，日志有 `planes reset (stop)`，用例结束时 0 泄漏；停止之后的翻页回 `STATUS_NOT_IMPLEMENTED`，不访问任何寄存器 |

叠加窗口的开关与停止设备时关叠加窗口在同一程序的 `disp-overlay-on-off`，见[多平面翻页的测试](../../mpo/plane-flip/testing.md)。

## 开发板测试

工具：`tools/gpudiag.ps1` 读 0xE03。先复制到开发板，在该文件所在目录运行下面的命令。

1. 安装驱动包，重启开发板。
2. 在内核日志里找翻页行。结果：有 `disp.flip: source 0 flip issued:` 或 `disp.flip: source 0 mode switch:`。
3. 读扫描地址与计数。

   ```
   gpudiag disp
   ```

   结果：`scan` 一行的 `scan pa 0` 落在光圈段内。
4. 查撕裂：会话 1 运行 `tools/board/paint-screen.ps1`（不带 `-Color`：深灰背景加一列平移的 32×32 小方块），
   Linkr 连拍 20 张，`linkr-pix.py solid` 全部 ≥ 99%，再看整列方块上下有没有左右错开。不要用整屏轮换纯色的画面，
   规则见 [测试画面的防闪烁规则](../../../testing/display-safety.md)。

判据：

- 没有 `disp.flip: source 0 flip rejected`。
- 没有 `disp.vop2: base write rejected`。仍有时，行里写出了不满足的字段与取值，按它查。
- 开机日志（Pixio 在第二个口，系统先按 3840×2160、再按 1920×1080 缩放提交）有一行 `source 0 mode switch (#1): port 1
  window still has the geometry of an earlier commit`，紧接 `port 1 bind (mode switch): desktop bound to vp1 … source
  1920x1080 pitch 7680 target 3840x2160`；没有注入开关时 `gpudiag disp` 的 `reject` 为 0。
- `gpudiag disp` 的 `scan pa 0` 在光圈段内。
- `flip` 的计数随桌面刷新增长（未验证）。

> 注意：桌面稳定时应只有 `flip issued` 行。`mode switch` 只在系统重设扫描地址时出现 `[推断]`，两种行都要能认出来。

被拒的翻转在开发板上这样看：`disp.flip: source <N> flip rejected (<原因>): segment <s> addr <a>;
<已写入的笔>, pa <pa> present id <id> recorded as scanned (targets 0x..), <由谁报>`；已写入的那一句按支不同：预核
之前是 `no register written`，慢路径超时是本口地址已写，每帧写点拒绝是叠加窗口笔进了影子寄存器或前一个口已写。这一笔之后桌面继续换帧、
`gpudiag disp` 的 `reject` 加一、`flip` 继续增长；再没有超时恢复。复现用开关 `FlipRejectOnce`（见
[翻页的线路格式开关](../../hdr/wire-format/reference.md#开关)）。

`FlipRejectOnce` 的两支注入这样复现（开发板判据第 9 步）。两台显示器扩展。开关在显示上下文建立时读一次，此后热插拔
线程每 1 s 重读：改值不用重启 GPU 设备，1 s 内出 `disp: FlipRejectOnce <旧值> -> <新值> …` 一行。值 3 的慢路径翻页
只在开机出现，仍要重启整板才能复现：

1. 慢路径超时（值 3）：设 `FlipRejectOnce` = 3，重启开发板（`bash tools/board/reboot-wait.sh reboot`，再
   `bash tools/board/reboot-wait.sh wait 600`，末行 `WINDOWS UP`）。只重启 GPU 设备不行：之后没有慢路径翻页。判：
   开机日志有一条 `disp.flip: source <N> flip rejected (port <P> window table timed out, the desktop window is closed
   (FlipRejectOnce 3))`，同一端口有 `disp.vop2: switch port <P> 0x... -> 0x... TIMEOUT (injected by FlipRejectOnce 3):
   whole linear table ...` 与 `disp.vop2: port <P> desktop window closed after the table timeout` 两行，随后的翻页把窗口
   重新打开（桌面出图）。这一笔的口没有窗口描述（只写地址）时原因是 `mode switch timed out, the old address is
   confirmed back (FlipRejectOnce 3)`，同一端口有 `disp.vop2: port <P> rollback -> 0x... confirmed`；在它之前可以有一行
   `mode switch on port <P> not injected (FlipRejectOnce 3)`（只写地址那一笔的旧地址不能回写）。`gpudiag disp` 的
   `reject` 为 1、`flip` 5 秒内增长；开机后 2 分钟内没有 `tdr:` 行；纯色判读通过。
2. 每帧路径的写点拒绝（值 2）：设 `FlipRejectOnce` = 2，等 1 s（热插拔线程重读到新值）；运行
   `display-topo.ps1 -Mode clone -KeepTargetModes`（`verify=ok`），再在主显示器运行
   `d3d11probe -mpo -seconds 6 -hold 5`。扩展时只走每帧路径的一个口、系统也不用叠加平面，走不到这一支；复制时源 0
   输出到两个口，第二个口写点之前第一个口已写。判：一条 `disp.mpo: flip3 source 0 rejected #<n> …` 行，原因
   `base write rejected (FlipRejectOnce 2)`，已写入的一句为 `no desktop address written; the earlier port of this call
   was written with its cfg_done`；`reject` 为 1，`flip` 继续增长；探针 `RESULT` 通过；2 分钟内没有 `tdr:` 行。
3. 运行 `display-topo.ps1 -Mode restore -File C:\rock5t\tmp\topo-base.json`（`verify=ok`），删开关，重启 GPU 设备。

重启设备后只用第二台（源 0 → 目标 1）：

1. 设拓扑为只用第二台，运行 `pnputil /restart-device ACPI\RKCP3005\0`。
2. 在内核日志里找提交之后的第一次翻页。结果：有 `disp.flip: source 0 mode switch: targets 0x2` 或
   `disp.flip: source 0 flip issued: targets 0x2`，之后有 `disp.mode: port 1 bind (…): esmart0 bound`。
3. 等 2 分钟。结果：没有 `tdr: ResetFromTimeout`。

出现 `flip ignored` 时，看同一行的 `source target mask`、`commit #` 与 `clone`、`clone source`：位图非 0 却被忽略，
说明复制状态不对，见 [design.md](design.md#源的目标位图在哪几步建立)。

整卡复位之后桌面窗口的重开（`FirstPortModeset` = 0、`HwSch` = 0、`EngineReset` = 0，两个口都接着显示器、都在出桌面；规则见
[design.md](design.md#整卡复位之后桌面窗口的重开)）：

1. 设 `FirstPortModeset` = 0（`reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v FirstPortModeset /t
   REG_DWORD /d 0 /f`），同样将 `EngineReset` 设为 0，再运行 `pnputil /restart-device ACPI\RKCP3005\0`。
   结果：日志有 `disp.mode: FirstPortModeset 0 (registry)` 一行。切片 `tdr-latch` 也将 `EngineReset` 设为 0，结束后恢复原值。
2. 复位前 Linkr 截图一张，`gpudiag disp` 记两口的桌面窗口与扫描地址。
3. 以提升的管理员运行 `gpudiag engine fault 1`（引擎判死注入，原因 1），再 `d3d12probe -compute` 一次，等 65 秒。不用
   `d3d12probe -hang`：死循环作业只引出单引擎复位（引擎本身没有判死，`ResetEngine` 成功），不升级整卡复位，停扫描一步不运行。结果：`tdr: ResetFromTimeout done`；
   `disp.tdr: scanout stop (tdr reset): desktop windows held for the first flip after the reset (TdrDeskHold 1 on ports
   0, 1 and target 2)` 与 `disp.tdr: scanout stop (tdr reset): … latched` 各一行。第一个口的桌面窗口（`CLUSTER2 vp2 …` 或
   `ESMART2 vp2 …`）地址在光圈内时为 `closed`；不在光圈内（经恒等窗口扫描固件画面）时这一项没有覆盖只写地址的重开，记下。
4. 复位之后：每个被关的口有一行 `disp.flip: port N desktop window W after the tdr reset: <处置> with the first address
   written after the reset (…)`，处置为以下两种之一，两种都算通过：
   - `opened`：第一笔翻页到来时源可见，翻页在写新地址的同一笔开窗。
   - `kept closed (source not visible)`：第一笔翻页到来时源不可见（系统在复位之后先调了 `visibility: source <n> -> visible
     0`），翻页写新地址、使能位写 0、清复位关窗标记；其后必须有同一个口的 `visibility: source <n> port N window W: desktop
     window opened` 一行（可见性打开在新地址上开窗）。没有这一行时判失败。

   没有 `vopmmu: grp[01] fault:`、没有 `overlaps active scanout`。系统有没有调 `visibility: source <n> -> visible 1`、在翻页
   行之前还是之后，原文只记；在之前时可见性一支的那一行是 `desktop window stays closed until the first flip after the reset
   writes a new address`。
5. 复位之后 10 秒 Linkr 截图：两个口都是桌面。`gpudiag disp` 两口桌面窗口使能为 1、扫描地址与复位前不同。
6. `d3d12probe -compute` 末行与复位前相同；删开关，重启 GPU 设备：`fw: MCU booted after`、问题码 0。

目标 2（DP）不接显示器时，同一次复位另核三项：

1. 复位段的置标记行写出三个目标（`TdrDeskHold 1 on ports 0, 1 and target 2`）。
2. 复位之后没有目标 2 的开窗或保持关的行（`target 2 desktop window 0 (cluster0) after the tdr reset`、`visibility:
   source <n> target 2 window 0`、`target 2 commit after the tdr reset`）：目标 2 没点亮，没有路径走到。
3. `gpudiag disp` 读 CLUSTER0 使能为 0（与复位前相同）。

目标 2 接 DP 显示器的实机项（插线 1 次，扩展桌面到目标 2，按上面的步骤复现一次复位；未上板验证）：

1. 复位段 CLUSTER0 的地址在光圈内时为 `closed`。
2. 复位之后目标 2 有一行开窗行：第一笔翻页 `disp.flip: target 2 desktop window 0 (cluster0) after the tdr reset: opened
   …`，或提交点亮 `disp.mode: target 2 desktop window 0 (cluster0) after the tdr reset: opened by the commit that lit vp0
   …`；没有 `vopmmu: grp0 fault:`、没有 `overlaps active scanout`。
3. 复位之后 10 秒 DP 显示器是桌面（持续画面，看一眼即可）。

第二个口（源 1）的翻页要等两路输出接线（`Hdmi1Port` = 1 报出源 1）才能测。判据：日志里有 `disp.flip: source 1`
的行，`gpudiag disp` 的 `port mask` 含 bit1；端口 1 点亮后 `FS_FIELD` 已开，每帧翻页由 VP1 的中断读回确认，
`ScanPa[1]` 按确认结果更新。这一段未上板验证。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-SCAN-FLIP[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列翻页本体 `driver/dispout_flip.c`。`tdr-latch` 判的停扫描锁存在 `driver/dispout_core.c`；`driver/dispout_calc.c`、`driver/dispout_vop2.c`、`driver/dispout_irq.c` 与 `driver/dispout_mpo.c` 也装着翻页用到的部分。这几个文件同时属于别的显示模块，写进 `源码` 行会让别的模块的改动把本模块的读数判旧，所以不写进本表；判据文件的 `Paths` 另列了 `driver/dispout_core.c`。

`reject-clone` 无人值守地运行上面开发板判据第 9 步的 2：先重启一次 GPU 设备，让计数与拒绝行的限频从这一次加载算起；两个 HDMI 目标都可用时存下拓扑、切到复制；经 `gpudiag flipreject 2`（写入 Escape 0xE0F，不改注册表）设值 2，在主显示器运行 `d3d11probe -mpo -seconds 6 -hold 5`；按 `gpudiag disp` 的 `flip` 与 `reject` 两个读数之差判只拒一次、翻页继续，再等约 2 分钟判没有超时恢复；收尾设回 0，按存下的文件恢复拓扑。值 3（慢路径超时）只在开机时的慢路径翻页出现，要整板重启才能复现，不在本表。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_flip.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `tdr-latch` | 切片 | `DSP-SCAN-FLIP:tdr-latch` | — |
| `reject-clone` | 切片 | `DSP-SCAN-FLIP:reject-clone` | — |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-21 | 0.0.1021.1139 | 退役前板上读数：只走到慢路径：写入 `0xDEC20000` 并读回确认，`form 1`；没有每帧翻页的记录；换地址之后因第 2 段换出蓝屏 |
| 2026-10-21 | 0.0.1021.2323 | 每帧翻页第一次走通：开机约 2 分钟 `flip 424 / reject 0`；第二次开机扫描地址从 `0xDEC20000` 换到 `0xDF409000`。Linkr 出登录画面和桌面。dwm 退出、改拓扑时系统改调多平面叠加的设扫描地址接口，驱动没挂，蓝屏 `0xD1` |
| 2026-10-22 | 0.0.1022.137 | 挂上多平面叠加的设扫描地址接口后，结束 dwm 两次、在新路径上改拓扑、从新路径重启都不蓝屏；结束 dwm 约 3 秒回桌面。这几次系统都没调这个接口，日志没有 `disp.flip: mpo` 行，入口的运行时行为未验证 |
| 2026-10-23 | 0.0.1023.1133 | 只用第二台。重启设备后提交记 `target mask 0x2`，翻页却记 `target mask 0`、一直被忽略，超时恢复后的重提交也一样，之后蓝屏 `0x116 (…, 0x0, 0xd)`。冷开机第一次提交后同样被忽略，拔线重连后才走到 `mode switch: targets 0x2`。原因是上下文清零后复制源为 0；建上下文时把复制源记成 255 之后修复，未上板 |
| 2026-10-24 | 0.0.1024.926 | 端口 0 的缓冲长度判定（换模式的开关非 0 时缓冲比窗口短就扫描固件帧缓冲、翻页仍报完成）进单测后主机自测与构建通过：`hosttest_disp` 932 ok（`DSP-HDMI-P0SW port0 scan pick` 36 条）、`SELFTEST: PASS`。未上板；开关为 0 时这条路径与改动前逐句相同 |
| 2026-11-07 | 30.0.1106.2320 | 拒绝路径：`FlipRejectOnce` = 1，重启 GPU 设备两次，每次一条 `flip rejected (... (FlipRejectOnce))`、`no register written`；`gpudiag disp` 输出完整，`reject 1`，`flip` 5 秒内由 218 增到 248；`pnputil` 退出。开发板开机约 35 分钟时，`SetTimings` = 1 下依次切 `WireFormat` = 1、2、3 再删开关，连续 3 轮共 14 次重启：`pnputil` 每次都退出，线路依次是 `yuv444`、`yuv422`、`yuv420`、`rgb`，内核日志没有 `E` 行，没有 4101、141、41、1001、6008 事件，Linkr 每次都是桌面。切换期间第二个口的画面没有人逐步看，结束后看 Pixio，RGB 1080p60 的桌面与颜色正常 |
| 2026-11-09 | 30.0.1109.1902 | `FlipRejectOnce` = 3、= 2 各重启 GPU 设备一次，日志都只有开关行，`reject 0`，2 分钟内没有 `tdr:`。重启之后没有一笔慢路径翻页（桌面全走第 3 版设扫描地址，`irql 11`、`ctx 1`）；扩展的两台显示器下 `d3d11probe -mpo` 两个输出 `SupportsOverlays=0`、`overlay=0`，没有叠加窗口写入，也没有前一个口已写。注入条件没有走到，判据的操作改为上面"开机命中值 3、复制拓扑命中值 2" |
| 2026-11-08 | 30.0.1109.2126 | 没有注入开关时，每次开机与每次重启 GPU 设备都有一笔第二个口的模式切换被写点拒绝：`base write rejected (#1): port 1 pa 0x00000000d6a10000 (need port < 2, pa != 0, pa < 4 GiB, page aligned)`，紧接 `source 0 flip rejected (mode switch write point rejected …)`；行里列的四项都满足，`gpudiag disp` 计 `reject` 1。原因是第二次提交之后窗口还停在 3840×2160、整张线性表按行距 7680 排不出来（见 design.md"第二个口的描述与绑定"）。改为记账等重绑、写点拒绝行写出字段与取值之后只有主机单测，板上未验证 |
| 2026-11-08 | 30.0.1109.2126 | 慢路径超时注入（值 3）命中：设 `FlipRejectOnce` = 3 重启开发板，开机一笔慢路径翻页的旧地址为 0 不能回写，正常写并有一行 `mode switch on port 1 not injected (FlipRejectOnce 3)`；下一笔命中：`switch port 1 -> 0xd6a10000 TIMEOUT (injected by FlipRejectOnce 3)`，随后 `port 1 rollback -> 0xd6a10000 confirmed`，`disp.flip` 写 `flip rejected (mode switch timed out, the old address is confirmed back (FlipRejectOnce 3))`；日志没有 `tdr:` 行，`tdr_flushed` 计数为 0 |

慢路径超时的注入（`FlipRejectOnce` 的 3）已上板命中一次，见验证记录。每帧路径的写点拒绝注入（值 2）未上板验证。拒绝路径上的翻转被拒之后设备停不下来，当初是开发板运行约 19 小时后出现的；上面的验证轮次不是那种运行时长。
