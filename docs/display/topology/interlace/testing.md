# 隔行输出的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

命令：

```
pwsh -NoProfile -File test\run-disp.ps1
pwsh -NoProfile -File test\run-dp.ps1
```

结果：`hosttest_disp` 中隔行四组分别 14 条、32 条、17 条与 16 条通过，末行 `SELFTEST-DISP: PASS`；`edid_test` 的 1890 条检查全部通过；`SELFTEST-DP: PASS`。

覆盖：

| 组 | 输入 | 核对 |
|---|---|---|
| `DSP-TOP-ILACE` | 1080i60 与 1080i50 的模式（74 250 kHz、整帧四值） | 两条不是同一条模式；场频 60 与 50；`MilliHz` 60 000 与 50 000 |
| `DSP-TOP-ILACE` | 1080i60 与 1080p30（五项时间参数相同） | 不相同 |
| `DSP-TOP-ILACE` | 含 1080i60 与 1080p60 的表 | DP 表不含隔行项，计数 1，没有别的原因 |
| `edid_test` 的 DTD 用例 | `expect.txt` 的五例：1080i60、1080i50 的场 DTD；1600×540；1080p60 参照；立体位 01 | 前两者翻倍成 1080/1084/1094/1125 且隔行；1600×540 只置位（540/542/547/562）；1080p60 不变；立体位丢掉 |
| `edid_test` 的 VIC 用例 | 九项隔行 VIC 逐字段；VIC 6、22 不命中 | 时钟、八个边界、极性与整帧值 |
| `edid_test` 的真实 EDID | `g_EdidLinkr`（SAMZHE）、`g_EdidPixio`、`g_EdidBoardLinkr`、`g_EdidCtest4k` | Linkr 15 条，第 8 条是 VIC 5 的 1080i60（74 250、1920/2008/2052/2200、1080/1084/1094/1125、正正、隔行）；其余 14 条不变；Ctest4k 扩展块第 0 个 DTD 解成 1920×1080 隔行、纵向 1080/1084/1094/1125（DTD 里已是整帧值，不再翻倍）；Pixio 与 BoardLinkr 与起点逐项相同 |
| `DSP-TOP-ILACE timing` | 1080i60 与 1080i50 | 七笔时序字、两笔后处理、`LINE_FLAG` 1123、`DSP_CTRL` 的 `0xE0` 三位，逐值取参考算式 |
| `DSP-TOP-ILACE timing` | RGB 8 位输出 | `DSP_CTRL` 整字 `0x000100EF` |
| `DSP-TOP-ILACE timing` | 1080p60 | 五笔与起点相同（`0x0898002C`、`0x00C00840`、`0x04650005`、`0x00290461`），`DSP_CTRL` 不带三位 |
| `DSP-TOP-ILACE timing` | 缓冲只给 5 笔而模式是隔行 | 回 0，一个字都不写 |
| `DSP-TOP-ILACE timing` | 隔行七笔的读回换算 | `Interlaced` = 1，总行数 1125，与模式比较对得上 |
| `DSP-TOP-ILACE vidpn` | 1080i60 / 1080i50 / 1080p60 | 报告的总尺寸、行频、像素时钟、场频（60000/1000 与 50000/1000）、扫描顺序 2 与 1 |
| `DSP-TOP-ILACE vidpn` | 同宽高同场频的逐行与隔行两条，pin 值分别是场频与场频 | 扫描顺序 1 与 2 各选中自己那条；隔行 pin 配逐行顺序找不到 |
| `DSP-TOP-ILACE vidpn` | 扫描顺序 0、3、255；名字 | 前三个拒绝；名字是 `uninitialized`、`interlaced lower field first`、`other` |
| `DSP-TOP-ILACE vidpn` | 去重与 CTA 项：隔行 DTD 与同尺寸逐行 CTA 项 | 不合并；隔行 DTD 不被换成逐行的 CTA 项 |
| `DSP-TOP-ILACE scanline` | 行计数 0、562、1079、1080、1124、1125、1687、2249、8191，总行数 1125、有效行 1080 | 有效区内原值；消隐报 1079；超过总行数取模 |
| `DSP-TOP-ILACE scanline` | 总行数 0、有效行 0、有效行大于总行数、空输出 | 回 0，输出清零 |
| `DSP-TOP-ILACE scanline` | 逐行的同一组数 | 仍按时间估算，与原来的 D8 各格相同 |

单测的真实输入：`edid_test` 的四份 EDID 是原字节；1080i60 的数值取 CTA 表与开发板 `g_EdidLinkr` 里那条 CTA 项；逐行的读回取开发板实测的 1080p60。

## 开发板判据

第二个口接 Linkr，不需要人在场。下面五步写成切片 `DSP-TOP-ILACE:i1080`（同目录 `board-checks.psd1`）：开发板上 Linkr 自己的 EDID 不带隔行项，切片按第 1 步用 `reg add` 写入替换的 EDID，第 5 步删去并再重启一次 GPU 设备，中间任何一步失败时其后的步骤照常运行。第 4 步看画面由 Linkr 截图代替，只记录：采集卡不一定锁得住隔行信号，驱动一侧以寄存器读回与内核日志判。

1. 用 `EdidTestPort1` 给第二个口写入 `g_EdidLinkr`（SAMZHE，带 VIC 5）的 256 字节，重启 GPU 设备。
2. 运行 `tools\board\display-mode.ps1 -ListModes`：应列出 1920×1080 隔行一条（键是 `1920x1080i@30`，键里的刷新率是帧频）。
3. 运行 `tools\board\display-mode.ps1 -Width 1920 -Height 1080 -Hz 60 -Native -Interlaced` 换到 1080i60。
4. 通过：`disp.vop2` 的 `vp timing write group` 行写出 7 笔、`field 2` = `0x02470463`，`disp.mode` 的 `port <n> lit` 行是 1920×1080；`gpudiag` 的显示状态读回 VP1 的 `DSP_CTRL` 含 `0xE0` 三位、`VTOTAL_VS_END` = `0x04650005`、`VS_ST_END_F1` = `0x02320237`；垂直同步按 60 Hz 上报（`disp` 的刷新率行 60）；用接在第二个口的 Linkr 截图核对画面一次：桌面正常、没有上下错位。
5. 换回 1080p60，删去 `EdidTestPort1`，重启 GPU 设备：模式表与起点相同。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-TOP-ILACE[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列隔行的两处纯函数：模式比较、场频、时序字、`DSP_CTRL` 三位、报告值与扫描行在 `driver/dispout_calc.c`，DTD 的隔行换算、VIC 表与过滤在 `driver/dispout_edid.c`。两个文件同时含别的显示模块的代码（`dispout_edid.c` 的文档号是 [EDID](../../monitors/edid/README.md) 的），它们的改动同样让本模块的读数变旧。目标模式报告与扫描顺序拒绝所在的 `driver/dispout_vidpn.c`、写表调用点 `driver/dispout_mode.c` 与 `driver/dispout_vop2.c`、`GetScanLine` 隔行一支所在的 `driver/dispout_flip.c` 与 AVI 规则所在的 `driver/dispout_hdmiqp.h` 只有本模块的个别函数，主体归别的模块；`dispout_edid.h` 与 `dispout_regs.h` 是共用头，`tools/board/display-mode.ps1` 是各模块共用的板上脚本，`test/` 下的单测，都不写进来。

`unit` 与 `unit-dp` 是"主机单测"一节的两条命令。`i1080` 是"开发板判据"一节的五步，不带 `Attended`：第 4 步的 Linkr 截图只记录，判定取寄存器读回与内核日志，自动批次收它；前提是第二个口接 Linkr、有登录的控制台会话。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_calc.c`、`gpu-win:driver/dispout_edid.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `unit-dp` | L2 | `pwsh -NoProfile -File test/run-dp.ps1` | `^SELFTEST-DP: PASS$` |
| `i1080` | 切片 | `DSP-TOP-ILACE:i1080` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-05 | 30.0.1205.343 | 通过（切片 `DSP-TOP-ILACE:i1080`，接 Linkr 的第二个口）：注入带 1080i 的 EDID 后模式表有 `1920x1080i@30`；换到 1080i 后本口 VP 时序写 7 个寄存器，像素时钟 74250 kHz，读回 `0xFDD90D00 = 0x100100EF`、`0xFDD90D50 = 0x04650005`、`0xFDD90D58 = 0x02320237`；换回逐行时写 5 个时序寄存器；删去注入的 EDID 后模式表没有隔行模式，拓扑按存档恢复；内核日志没有 E 行。Linkr 在 1080i 下的截图只有 38 字节，这一项只记录 |
