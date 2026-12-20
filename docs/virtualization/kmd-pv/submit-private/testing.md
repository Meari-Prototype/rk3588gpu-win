# 提交与私有数据：测试

- 文档号：`VRT-KPV-SUB`。

本文件写单元测试的组名与覆盖，以及验证记录。逐字段的核对表与设计选择见 [design.md](design.md)，观测日志原文见 [reference.md](reference.md)。

## 单元测试

组 `VRT-KPV-SUB submit-private`，在 `test/hosttest_core.c`，随 `pwsh -NoProfile -File test\run-core.ps1` 运行。覆盖四个纯判定：

- 提交 flags 的虚拟机判定：`DXGK_SUBMITCOMMANDFLAGS` 逐位与组合，开发板实测的原值 0x100 单独输入一遍，其余位与保留位按 SDK 头逐位输入 `[SDK: shared/d3dkmddi.h:4305-4336]`。
- 建分配的观测分类：`RKG_ALLOC_PRIV` 的 Flags 位（0x1..0x20）与 `Label` 出 bit0/bit1，非虚拟机进程一律 0（按共享头 `driver/rk3588gpu_wddm.h` 逐位输入）。
- 128 KB 上限按各结构尺寸换算的个数（向下取整）。
- 建分配按进程号认调用方（`RkgPvPidPickStep`）：同一进程号下两个不同进程对象的设备（同一台虚拟机的两个来宾）判为无法识别；同一进程对象的两个设备、只有一个设备都认出该进程。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-30 | 0.0.1030.2026 | 来宾 `rk-guest` 运行 `d3d11probe` 缺省套、`clprobe -loader`、`kmtsmoke -Fault`、`kmtsmoke -Hang`：`d3d11probe` `pass=8 fail=0`（页错误与挂死注入之后各再运行一次，仍是 8 项），`clprobe` `pass=6 fail=0`；宿主没有私有数据核对失败的拒绝行。来宾 `vkmini`、`vkcompute` 120 秒超时，归用户态的来宾适配（`VRT-GST`） |
