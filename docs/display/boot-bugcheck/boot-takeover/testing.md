# 接管开机画面的测试

本文件写接管开机画面的开发板判据与验证记录。

## 开发板判据

1. 安装驱动包后重启开发板。新路径是缺省。
2. 在 GPU 内核驱动日志里找 `disp.post: acquire` 开头的行。
3. 结果：
   - 有一行回执原文 `disp.post: acquire: status …`。
   - 另有一行写明用了回执还是回退。
   - 之后的模式切换是 `confirmed`，Linkr 显示桌面。
   - 回执宽度为 0 时额外看拓扑：拓扑里只剩本驱动一台适配器、第一个口在 (0,0) 才算这一趟结束；出现 `ROOT\BASICDISPLAY` 时按[热更新流程与检查](../../../install/hot-update/procedure/README.md)重启一次 GPU 设备。回退本身不改变系统的这一决定。

`DisableAutoAcpiPostDeivce` 为 1 时本驱动不是 POST 设备（开发板实测：`acquire: status 0x00000000 w 0 h 0 pitch 0 fmt 0 pa 0x0000000000000000 target 4294967295 acpi 0`）。此时经过回退是正常结果，画面与模式都对。这一种宽度 0 的回执出现在原地升级换映像的那一次：`add-driver` 期间该值为 1，本设备没被记成 POST 设备，系统同时留着基本显示适配器在 (0,0)（两种情况的区分见[适配器启动](../../../external/dxgkrnl/adapter-startup.md#基本显示驱动占住固件帧缓冲的两种情况)）。这台设备再重启一次以后回执就是真实几何（开发板实测 `w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e74d0000 target 0 acpi 0`），拓扑里也只剩本驱动一台适配器；`install-resident.ps1` 把这一次重启做进了判定，见[热更新流程与检查](../../../install/hot-update/procedure/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.137 | 系统回执 `status 0x00000000`，宽高、行距与地址全 0，经过回退：`fb 0x00000000e76e0000 1920x1080 pitch 7680 A8R8G8B8 (VP2 readback timing)`。模式切换 `confirmed`，Linkr 显示桌面。重启 GPU 设备后再次接管，结果相同。用回执的那一条路径未验证 |
| 2026-11-02 | 0.0.1102.407 | 只接第一个口时原地升级（0.0.1102.308 → .407）：回执 `status 0x00000000 w 0 h 0 pitch 0 fmt 0 pa 0x0000000000000000 target 4294967295 acpi 0`，经过回退 `fb 0x00000000e74d0000 1920x1080 pitch 7680 A8R8G8B8 (VP2 readback timing)`，随后 `commit: source 0 #1 1920x1080 stride 7680` 正常；这一趟拓扑里 `ROOT\BASICDISPLAY\0000`（适配器 `00000000:0000BB01`）在 (0,0)、本驱动第一个口在 (1920,0)。同一次开机里 `pnputil /restart-device "ACPI\RKCP3005\0"` 一次后只剩本驱动一台适配器在 (0,0)，回执是 `w 1920 h 1080 pitch 7680 fmt 22 pa 0x00000000e74d0000 target 0 acpi 0` |
