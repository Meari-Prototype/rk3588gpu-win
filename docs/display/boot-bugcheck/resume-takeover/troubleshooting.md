# 休眠恢复后的重新接管：排障

本文件写恢复接管上出现的问题：现象、原因、检查方法与处理。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 扩展模式、第二个口 4K60 时 `kmtprobe dispresume`：`DISPRESUME ports lit=0x1 wanted=0x3`；日志 `port 1 preflight: ... hdmi1_free 0x00060028 miss`、`port 1 on step 1/4 check: FAILED: preflight did not report ready`、`port 1 re-lit from the applied mode 3840x2160 clk 594000 khz FAILED: port 1 preflight missing` | 恢复路径只把 `PortPowerOff[1]` 记成 1，没有经过关停：VP1 的点亮记录还在，`DSP_IF_EN` 的 hdmi1 位（`0x20`）是本驱动自己置的。端口 1 恢复表的完整核对把它读成“固件在用 hdmi1”；换模式那一路在 VP1 由本驱动点着时不判这一位 | 核对行的 `hdmi1_free` 值 bit5 是 1，且之前没有 `disp.power: port 1 off` 的几步 | 端口 1 恢复时 VP1 仍点着（`RKG_DISP_PWR_F_LIT`）就先执行关停五步，撤回 VP1 把那一位写回进入前值，再核对、点亮；扰码状态同时重置成初值 |
| `kmtsmoke -powercycle 3` 三轮都 `PASS`，内核日志里没有一行 `disp.resume: power D0: scan …` | 电源循环测试的温模式只调 GPU 的温断电与温重启，不经过适配器的 D0 分支，显示恢复入口没有人调 | 同一窗口里有没有 `escape POWER_CYCLE done: mode warm`；有没有 `disp.resume: power D0` | 测试入口在放 `CtlLock` 之后调 `RkgDispAdapterPowerUpBody`（来由写 `power D0`，不置隐藏），与系统唤醒走同一份恢复 |
| `disp.resume: … port 0 timing unchanged, desktop window NOT rewritten: main 0x… -> target 0x… (scan 0x…): the table timed out …` 或 `the address was not confirmed …`，紧邻的 `disp.vop2: switch port 0 -> 0x… TIMEOUT: polls … readback 0x… cfg_done 0x…` | 写点那一笔没被硬件取走：`CFG_DONE` 之后读回一直不等于目标，轮询 100 ms 超时，换基址返回失败并回写旧值。端口在待机（待机的口不取影子寄存器）、链路没开、地址不在可扫描的段里都会这样 | 读紧邻的 `disp.vop2` 两行：`TIMEOUT` 的 `readback` 与 `cfg_done`，以及 `rollback` 是 `confirmed` 还是 `TIMEOUT`；上面几行有没有 `port 0 re-takeover by the mode switch six steps`（时序不同或待机时走六步，不走只换地址这一路） | 先看端口有没有被固件停掉（`vp2 is in standby`、`DSP_CTRL` 的 standby 位）；随后到达的子设备 D0 会按 `PortPowerOff` 重试点亮，改由换模式六步重编时序与扫描地址 |
| `disp.resume: … port 0 timing unchanged, desktop window NOT rewritten: …: the buffer belongs to an earlier commit than the window description`（或别的配不上描述的原因） | 最近一次翻页送来的缓冲配不上第一个口的待写描述，与翻页不写本口是同一个判定；第一个口保持固件写下的地址 | 恢复之前最后几行 `disp.flip: … port 0 window not written (…)` | 等系统送来属于这次提交、宽高等于描述的翻页，翻页写整张表 |
