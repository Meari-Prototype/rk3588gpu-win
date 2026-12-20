# 显示引擎复位的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

命令：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`hosttest_disp` 中复位三组分别 26 条、17 条与 18 条通过，末行 `SELFTEST-DISP: PASS`。

覆盖：

| 组 | 输入 | 核对 |
|---|---|---|
| `DSP-TOP-RST plan` | 全部判定输入为"执行" | `RUN`、`STATUS_SUCCESS`、九步全在 |
| `DSP-TOP-RST plan` | `HaveDisp` 为 0、`GpuDisplay` 为 0、VOP2 没有映射 | 各一格 `NO_DISPLAY`，返回 `STATUS_UNSUCCESSFUL`，一步不做 |
| `DSP-TOP-RST plan` | 蓝屏、超时恢复、互锁、Cluster 域关着 | `BUGCHECK`、`TDR_ACTIVE`、`BUSY` 各返回失败；`POWERED_DOWN` 返回成功、一步不做 |
| `DSP-TOP-RST plan` | 多个拒绝同时成立（无上下文 + 超时恢复、互锁 + F1、蓝屏 + 超时恢复） | 取最前的一个 |
| `DSP-TOP-RST plan` | 两个口与目标 2 出图（IOMMU 在用、不在用）、只有目标 2 出图（IOMMU 在用）、全不出图（IOMMU 在用、不在用） | 依次九步、七步、九步、八步、六步；各步的表与码序 |
| `DSP-TOP-RST plan` | 帧长 166 667、200 000、416 667、0（100 ns） | 等提交位 34、40、84、50 ms |
| `DSP-TOP-RST plan` | 出图掩码 0～7 与 IOMMU 在用、不在用的全部 16 种组合 | 每张执行的表第一步都是 `HOLD`：驱动在第 1 步持锁之后换成重定的表，从第 2 项继续 |
| `DSP-TOP-RST plan` | 持锁之后的重定：锁外不出图、持锁时第二个口出图；锁外只有第一个口、持锁时开发板实测的 `0x3`；持锁时 Cluster 域已关；持锁时超时恢复已开始 | 八步换成九步、第 2 项是停口；两遍都是九步；`POWERED_DOWN` 一步不做；`TDR_ACTIVE` 一步不做 |
| `DSP-TOP-RST plan` | 空输入、空输出 | 回 0，不写字 |
| `DSP-TOP-RST words` | 复位字与偏移 | `0xAD0`、`0x02000200`、`0x02000000`、10 µs |
| `DSP-TOP-RST words` | 开发板实测的五项：`SYS_PD_CTRL` 0、`SYS_STATUS0` `0x00001002`、两个口 `VTOTAL_VS_END` `0x04650005`、`CFG_DONE` `0x00008000` | 全同回 1、掩码 0 |
| `DSP-TOP-RST words` | 只改 `SYS_STATUS0`；改第一项与第四项 | 回 0，掩码 `0x2`；掩码 `0x9` |
| `DSP-TOP-RST words` | 空的掩码指针、空的前一组 | 前者只跳过写掩码；后者回 0 并清掩码 |
| `DSP-TOP-RST words` | 六个结论码、九个步骤码、表外值（6、`0xFFFFFFFF`、0、10） | 各有英文名；表外回 `not a reset decision value` / `not a reset step value` |
| `DSP-TOP-RST restore` | 开发板实测复位 #1：复位前 `0x00000000`、`0x00001002`、`0x04650005`、`0x08ca000a`、`0x00008006`，复位后 `0x000000ff`、`0x0000ff02`、`0x00fa000a`、`0x00fa000a`、0，两个口在出图 | 依次电源域上电（掩码 `0x8F`）、写回全局寄存器、第一个口与第二个口的时序重写，都在第 8 步（早于第 9 步） |
| `DSP-TOP-RST restore` | 同一组读回，只有第一个口在出图；只有第二个口在出图（第一个口复位前未点亮） | 不列第二个口；不列第一个口 |
| `DSP-TOP-RST restore` | 开发板实测复位 #2：电源域复位前后都是 `0x000000ff`，没有口在出图 | 电源域上电与写回寄存器两项 |
| `DSP-TOP-RST restore` | 五项全同、电源域开着；空指针 | 不恢复；回 0 |
| `DSP-TOP-RST restore` | 读下的寄存器表 | 82 项，不含提交位、版本、电源域、状态与中断；`DSP_INFACE_CTRL` 排在 `DSP_INFACE_EN` 之前 |
| `DSP-TOP-RST restore` | 读下 `DSP_INFACE_POL` 0、`OVL_CTRL` 0、`DSP_INFACE_EN` `0x00020028`、`OVL_PORT_SEL` `0x80008873` | 85 笔：第一笔 `CFG_DONE` = `0x80008000`（全局提交使能与它的写掩码位，不带提交位；按 TRM 的写掩码规则作用在开发板实测的复位后读回 0 上得 bit15 = 1），第二、三笔是两个寄存器的 `0x10000000`，最后两笔还原为 0，中间每项一笔读下的值、`CFG_DONE` 不再写；读下的 `DSP_INFACE_POL` 已含 bit28 时最后一笔仍含 bit28；表不够长或空指针回 0 |
| `DSP-TOP-RST restore` | 开发板实测 `cmu_status 0x0000025a`；开发板实测三路全开 `0x00000255` | 前者时钟关闭位 `0x0A`、不写控制器；后者允许写 |

判定与步骤表不读寄存器、不取锁，单测直接调纯函数；五项读回按开发板实测值输入一遍。

## 开发板判据

1. 安装 30 档包，重启 GPU 设备。内核日志没有 `ddi: ResetDisplayEngine` 行（30 档没有这个槽位）；有 `disp.pwr: display power component not reported (DisplayRtpm 0, …)`；`E` 行 0。
2. 设 `PowerCycleTest` 为 1，运行 `tools\gpudiag.ps1 disp-reset` 两次（间隔 10 s）。通过：两次的出参结论码都是完成，`LitBefore` 与 `LitAfter` 都含两个口；内核日志各有一组 `disp.reset: #<n> step …` 与 `disp.reset: #<n> done …: port 0 lit, port 1 lit …`；`registers kept` 一项记录下来（写成 `changed` 时把差异补进 [platform.md](platform.md) 的开发板读数，不判失败）；寄存器变化时有 `restore before the relight` 行、`window power domains on` 行（0 个超时）与 `vop2 global registers written back` 行（`global enable on`，读回等于读下的值），没有 `display reset relight: controller clocks off` 行；Linkr 截图是桌面；之后 30 s 桌面能翻页（两张相隔的截图有小区域变化，或光标移动）；`E` 行 0、页错误 0。没有提交或热插拔与复位重叠时没有 `inputs changed while the reset waited for the lock` 行，`display engine reset #<n>` 行的 `ports lit` 与出参的 `LitBefore` 相同。做完删去 `PowerCycleTest`。
3. DDI（32 档包，只在系统确实调过 `ResetDisplayEngine` 时运行）：按读到的时机重做一次，日志有 `disp.reset: #<n> (ddi, input flags 0x…)` 与 `done`；系统没有随后做整卡超时恢复（没有 `tdr reset` 行）。没有读到调用时只核启动行 `ddi: ResetDisplayEngine hooked (DisplayEngineReset=1 …)`，结论写"系统没有调用，复位本体只经测试入口验证"。

画面：测试入口让两个口黑约 1～3 s 再回桌面，一次性，不循环、没有参数。

## 验证记录

尚未上板。
