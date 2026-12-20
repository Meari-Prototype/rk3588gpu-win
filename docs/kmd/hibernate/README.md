---
id: KMD-HIB
title: 休眠与恢复
paths: []
---
# 休眠与恢复

本模块让 GPU 的上下文跨一次断电继续可用：断电前挂起任务组、断开整卡电源但保留内存，上电后只重启硬件，组按 `RESUME` 回到槽上继续执行。

五个小模块各管一段：组的挂起与恢复、温断电与温重启的编排、两个内存段的保留标志、不依赖系统休眠的电源循环入口、本板的睡眠平台前提。这里只写它们共用的规则与边界。

## 共用规则

- 电源转换都在 `CtlLock` 下、PASSIVE 级执行。引擎挂起在内部取硬件门（`HwGate`）独占，再取调度锁（`SchedLock`）；调度线程因此停在门外，不会在挂起期间绑槽或推入。
- `HwState` 有六种取值：`OFF`、`ON`、`FW_LOADED`、`FW_RUNNING`、`BROKEN`、`OFF_KEPT`。温路径的终点是 `OFF_KEPT`，表示寄存器不可访问而内存仍是断电前的内容。六个取值的含义见[温断电与温重启 › `HwState` 取值](warm-power/reference.md#HwState%20取值)。
- 冷路径与温路径的差别只在内存是否保留。冷路径终止全部组，并收回固件段、AS0 页表与 GPU 侧内存池；温路径保留这些对象，只断寄存器电。冷路径的拆除归[启动、停止与撤销](../lifecycle/start-stop/README.md)，固件部分归[固件重载](../firmware/reload/README.md)。
- 两条路径都可能回到 D0。冷路径的 D0 从主机侧镜像副本重装固件，温路径的 D0 用原页表重拷段内容。镜像副本的寿命只在[固件重载](../firmware/reload/README.md)写全。
- 注册表开关 `WarmPower` 只在[温断电与温重启](warm-power/reference.md)写全，`PowerCycleTest` 只在[电源循环测试入口](power-cycle-test/reference.md)写全；这里与别处只给结论。

## 下级模块

<!-- docs-tree:begin -->
- [任务组的全部挂起与恢复](group-suspend/README.md)（`KMD-HIB-GSUSP`）：断电前挂起全部在槽任务组、清缓存、解绑地址空间槽并保留进程地址空间；恢复后接着执行。
- [温断电与温重启](warm-power/README.md)（`KMD-HIB-WARM`）：D3 时保留固件段、页表与内存池，只断 GPU 电；D0 时只重启硬件，失败时退回冷路径。
- [段的保留标志](segment-flags/README.md)（`KMD-HIB-SEGF`）：两个内存段设待机与休眠保留标志；查询工具读回系统识别到的标志。
- [电源循环测试入口](power-cycle-test/README.md)（`KMD-HIB-CYCLE`）：系统不休眠时经 Escape 做一次温断电与温重启；kmtsmoke 跨循环继续运行并核对；回归加一步。
- [休眠平台前提](platform/README.md)（`KMD-HIB-PLAT`）：本板睡眠方式的结论、平台阻碍的归属、只读诊断脚本与上板步骤。
<!-- docs-tree:end -->
