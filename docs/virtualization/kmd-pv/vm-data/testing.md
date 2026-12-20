# 虚拟机数据与安全虚拟机：测试

- 文档号：`VRT-KPV-DATA`。

本文件写单元测试的组名与覆盖，以及验证记录。设计见 [design.md](design.md)，DDI 与日志原文见 [reference.md](reference.md)。

## 单元测试

两个组都在 `test/hosttest_core.c`，随 `pwsh -NoProfile -File test\run-core.ps1` 运行。覆盖：

- 组 `VRT-KPV-DATA vm-data`：`SetVirtualMachineData` 拒绝分类的八组输入；开发板实测的两个进程标志（工作者进程 flags 0x8、来宾进程 flags 0x6）；`DXGK_VIRTUALMACHINEDATAFLAGS` 的 0～3 与带未定义位的 0x4（开发板实测仅出现 0x0，其余取值按 SDK 头逐值输入 `[SDK: shared/d3dkmddi.h:5562-5571]`）；安全位只取 bit0；取记录判定的进程分类 × 有无记录 × 有无登记。
- 组 `VRT-KPV-DATA secure-vm`：安全虚拟机 Escape 处理分类的四种组合；`D3DDDI_ESCAPEFLAGS` 的 0x40 与 0x20、0x80 的组合；`D3DDDI_DRIVERESCAPETYPE` 四种与越界值；私有数据比类型字段短；安全层叠加在来宾属性之上的入口语义组合。开发板上无法搭建安全虚拟机，这些输入按 SDK 头逐值写出 `[SDK: shared/d3dukmdt.h:594-629、:611、:633-644]`。

非安全虚拟机一组已上板验证。安全虚拟机在本开发板上搭不出来（GPU 不在系统 IOMMU 后面），那一半只有单元测试。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-30 | 0.0.1030.2026 | 开监控程序启动，`GpuPv` = 1，新建虚拟机 `rk-guest` 开机：`SetVirtualMachineData worker …: vm 4724654d-24fa-4504-843b-d8404d7cb819 secure 0 linux 0 (flags 0x0)`，GUID 等于 `(Get-VM rk-guest).Id`。同一次开机有两行，工作者指针不同。虚拟机停止后再开机，有时没有新的一行、来宾停在启动画面；这是系统一侧的虚拟 PCI 打开流程，见 [fault-cleanup 的 design.md](../fault-cleanup/design.md) 的"已知限制" |
