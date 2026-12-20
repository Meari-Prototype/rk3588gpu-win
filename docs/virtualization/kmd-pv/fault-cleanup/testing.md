# 虚拟机退出清理：测试

- 文档号：`VRT-KPV-FAULT`。

本文件写虚拟机退出清理的上板步骤与判据、单元测试的覆盖，以及验证记录。设计见 [design.md](design.md)，日志原文见 [reference.md](reference.md)。

## 单元测试

五个组都在 `test/hosttest_core.c`，随 `pwsh -NoProfile -File test\run-core.ps1` 运行。

组 `VRT-KPV-FAULT vm-cleanup` 覆盖：

- `RkgPvVmGroupAction`（收不收的判定）全矩阵：已终止与否 × 组状态 0～4 × 在槽与否 × 有无在途作业，共 40 组，并逐项断言在槽与在途两维不改变结论（在槽与否、有无在途作业都收，在途作业带错完成，清理不等 GPU 自己做完）。组状态值取 `driver/render.h` 的 `RKG_GROUP_*`（0 = CREATED，1 = ACTIVE，2 = TERMINATED，3 = DEAD，4 = SUSPENDED）。
- `RkgPvVmCleanupSummaryEmit`（汇总行写不写）全矩阵：工作者进程 × 有记录 × 已写过，共 8 组。
- 开发板实测的两个进程标志（工作者 flags 0x8、来宾 flags 0x6）进"销毁路径按哪类清理走"的口径：分类 2 走工作者清理，分类 1 走来宾清理，0 不进清理路径。

组 `VRT-KPV-FAULT fault-cleanup` 覆盖归属分类的进程分类 0～3 × 有无虚拟机记录全矩阵，见 [README.md](README.md)。

组 `VRT-KPV-FAULT attr-text` 覆盖归属后缀的文字（`RkgPvAttrText`）：三种形态、名字长度 0 与最大长度（64 个字符，超过的部分不写）、最长的后缀与缓冲恰好够和差一个字节、非 ASCII 字符写 `?`；并把五处日志行按改前的三条格式串与现在的一条格式串加后缀各展开一次，三种形态逐字相同；硬件调度节点的页错误行与没有上报的页错误行也各展开三种形态，宿主进程的行与不带后缀的格式串逐字相同，另两种形态的后缀紧跟在 `process %p` 之后（进程名用开发板实测的 `kmtsmoke-arm64.exe` 路径，49 个字符）。

组 `VRT-KPV-FAULT engine-reset-attr` 覆盖：

- 引擎复位肇事行加归属的判定 `RkgPvErCulpritAttr` 三种形态：宿主进程行原样不计数、判不出写 `vm unknown` 不计数、有记录带 GUID 与进程名并自增 `VmTimeouts`。
- 无辜组（`aborted`）与工作者进程自己的组不加后缀。
- 开发板实测的两个进程标志进引擎复位的口径。

组 H41 加进程名截断的用例：`RkgPvNameCharsFrom` 按缓冲区末字符是不是 NUL 去掉结尾 NUL，兼容长度含 NUL 与不含 NUL 两种口径。用开发板实测的两个真实名字（`csrss.exe` 50 个字符、系统报 51；`kmtsmoke-arm64.exe` 49 个字符、系统报 50）与 80 个字符的长名字拼出日志行，核对右括号、`timeouts <n>` 都在同一行、行里没有内嵌 NUL；64 个字符加 NUL 仍记 64，63 个字符加 NUL 记 63。

组 `VRT-KPV-FAULT vm-lifetime` 覆盖来宾与工作者进程对象的生存期：

- `RkgPvVmLifeAction` 逐事件的动作（登记、工作者清理、来宾销毁、来宾最终释放，含工作者已销毁、来宾正在销毁、没登记三种输入），并断言工作者清理与来宾销毁都不放登记引用。
- 按规则函数的返回值写的引用计数模型运行四种销毁次序：工作者先销毁、来宾先销毁、工作者清理时来宾正在销毁（magic 已是 DEAD、未摘链）、工作者取完快照（来宾 VM 的临时引用）之后，来宾走完销毁、临时引用成为来宾 VM 的最后一个。工作者清理分成锁内快照与锁外终止两步，第四种次序的交错落在两步之间。每种都断言每个登记引用恰好放一次、工作者对象在最后一个来宾对象释放之后才释放、来宾的进程对象与 VM 引用归零、没有对已释放对象的访问。
- `RkgPvVmGroupTermKind`（组终止计入哪个计数）按组状态 0～4 × 终止后在槽与否逐项输入。

内核对象本身（链表、锁、真实的组终止）在主机上构造不出，由下面的上板判据覆盖。

## 上板步骤与判据

设 `GpuPv` = 1、来宾有适配器后，经 `run-in-guest.ps1` 在来宾里后台运行 `kmtsmoke -Duration 60`，10 秒后在宿主运行 `Stop-VM -Name rk-guest -TurnOff -Force`。判：

1. 不蓝屏；内核日志在 60 秒内出现一行 `pg vm cleanup: vm <GUID> worker <指针>: guest processes destroyed N, groups terminated N, groups left N, N us`。
   - GUID 等于 `(Get-VM rk-guest).Id`。
   - `guest processes destroyed` ≥ 1（这台虚拟机的来宾进程）。
   - `groups terminated` > 0；`groups left` = 0。
   - `groups left` 大于 0 时看同分钟的 `sched: vm N cleanup: … left on slots` 行与 `sched: CSG N terminate request timed out` 行：TERMINATE 未 ack 是预期内的残留路径，判"部分通过"，提交问题时附上这几行日志原文。
2. 清理期间与之后，内核日志有每个被终止组的 `sched: group N killed` 行；来宾进程销毁行 `pg destroy_process` 在这些行之前或之间。
3. 宿主 `d3d11probe`、`vkmini` 通过；Linkr 截图桌面正常（宿主不受影响）。
4. 直接 `Start-VM -Name rk-guest` 可能停在启动画面（系统一侧的虚拟 PCI 打开流程，见 [design.md](design.md) 的"已知限制"），判据不这样验。先运行 `pwsh -NoProfile -File C:\rock5t\tmp\new-guest-vm.ps1 -Stage Recover`（七步见[来宾虚拟机搭建](../../platform/guest-vm/reference.md)的 `Recover`：去掉 GPU 分区适配器、不带 GPU 开机、正常关机、加回适配器、再开机），末行 `DONE Recover name=rk-guest heartbeat=<心跳值>`。之后在来宾里运行 `d3d11probe`，仍 `pass=8`（重启后新建的进程与组正常）。

同时核对设计遗留的两个"未确认"（见 [design.md](design.md) "系统的销毁顺序"）：把内核日志里这台虚拟机的 `pg destroy_process` 行按时间排序，记下工作者进程与来宾进程谁先销毁、`ddi: destroy context` / `ddi: destroy device` 行与 `pg destroy_process` 行的先后，写进下面的验证记录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-30 | 0.0.1030.2026 | 页错误归属通过：`pagefault: … vm 4724654d-24fa-4504-843b-d8404d7cb819 (\Device\HarddiskVolume3\rktest\kmtsmoke-arm64.exe`。挂死由引擎复位恢复，肇事行的原文见 [reference.md](reference.md) 的"引擎复位判出肇事组的行"。带负载强制关闭：3 秒内 `pg vm cleanup … guest processes destroyed 6, groups terminated 11, groups left 0`，宿主 `d3d11probe`、`vkmini` 通过。之后再开虚拟机，来宾停在启动画面；这是系统一侧的虚拟 PCI 打开流程，见 [design.md](design.md) 的"已知限制" |
