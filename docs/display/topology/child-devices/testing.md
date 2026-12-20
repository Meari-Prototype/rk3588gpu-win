# 子设备与连接状态的测试

- 文档号：`DSP-TOP-CHILD`。

本文件写本模块的单元测试、开发板测试与验证记录。

## 单元测试

子设备表与 UID 校验是纯函数，测试在 `test/hosttest_disp.c` 的 `DSP-TOP-CHILD child` 组，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`compile: ok (0 warnings)`、`RESULT: PASS`、末行 `SELFTEST-DISP: PASS`。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `D2` | `RkgDispCalcChildTable` 与 `RkgDispCalcChildUidValid`：只有第一个口时报告 1 项，两个口时报告 UID 0 与 UID 1 两项，含 bit2 时加 UID 2，`Out` 容量不足时只写前几项并返回需要的项数，`Out` 为空时只取数量 | `test/run-disp.ps1` |
| `D2`（源数） | `RkgDispCalcSourceCount`：`PortMask` 取 0x1、0x3、0x7、0x5、0x4，第一个口的接管地址（`FwScanPa`）可用与不可用各一遍 → 1/0、2/2、3/3、3/3、3/3 | `test/run-disp.ps1` |

- 输入取自 `PortMask` 的五种取值：0x1（只第一个口）、0x3（两个 HDMI 口，开发板实测的口组合）、0x7（三个目标）、0x5 与 0x4（含 bit2 的合成输入，0x4 只有 DP 一位）。合成输入验证项的排列与"UID 0 恒报"：0x4 仍先列 UID 0，再列 UID 2，共 2 项。
- 表尾的空位保持全 0。接口类型不进表：`dispout_child.c` 按 UID 报 `D3DKMDT_VOT_HDMI` 或 `D3DKMDT_VOT_DISPLAYPORT_EXTERNAL`，由开发板判据核对。
- 描述符的缓存序号（`RkgDispCalcConnDescSeq`）：偏移 0、128、256 三块序号不变时都拷；第一块之后序号变了时拒绝、记下的序号不变；系统从偏移 0 重新查询时记下新序号；没有记录位时拒绝。

## 开发板测试

1. 装包并重启开发板，两个口都接显示器。

   结果：`disp.child: relations: 3 child(ren) (uid 0 VOT_HDMI hpd polled; uid 1 VOT_HDMI hpd interruptible; uid 2 VOT_DISPLAYPORT_EXTERNAL hpd interruptible), PortMask 0x7`；系统看到两台 HDMI 显示器（第三个目标的显示器要等 DP 的接上处置接进来之后才出现），`dxdiag /t` 的两台显示器 `Output Type` 都是 `HDMI`。`DpPort` 写 0 并重启 GPU 设备时回到 `relations: 2 child(ren) (uid 0 VOT_HDMI hpd polled; uid 1 VOT_HDMI hpd interruptible), PortMask 0x3`。

   启动日志另有 `disp: DpPort 1 (default): target 2 (displayport) and source 2 are reported; …`，写开关的取值与来源。

2. 运行 `tools/board/display-topo.ps1 -Query` 或查看显示设置。

   结果：`disp.child: status: uid 1 connection = connected 1 (debounced hpd)`；UID 0 在采第一个口时是 `connected 1 (debounced hpd)`，`Port0Hotplug` = 0 时是 `connected (always)`。UID 2 在 DP 的接上处置接进来之前恒为 `disp.child: status: uid 2 (dp) connection = connected 0 (Tgt[2].Connected)`。

3. 拔掉第二个口的线。

   结果：`disp.child: status: uid 1 connection = connected 0`，系统把第二台显示器移除；插回后回到 1，并重读 EDID。

4. 查询显示器属性。

   结果：`disp.child: descriptor: uid 1 (hdmi1): 384 byte(s) at offset 0 of 384`；缓存为空时是 `no EDID cached yet -> generic monitor`，系统显示通用监视器。`FirstPortModeset` 为 0 时 UID 0 是 `no descriptor while FirstPortModeset 0 -> generic monitor`。

5. 把显示器电源请求（`D3`）发给第二个口。

   结果：`disp.child: power: uid 1 -> D3 recorded` 或 `-> D3 stopped`，输出由[显示器电源](../../monitors/monitor-power/README.md)按端口停掉。

判读要点：

- `relations` 行的项数与 `PortMask` 一致；`PortMask` 不含第二个口时 UID 1 的任何查询都写 `uid 1 is not reported (PortMask 0x1)`，不含 bit2 时 UID 2 的任何查询都写 `uid 2 is not reported (PortMask 0x3)`。
- 容器 ID 行是 `disp.child: container id: uid <n> accepts the OS default`，表示驱动不覆盖系统按 EDID 生成的 ID。
- 唤醒失败时的断开报告是 `disp.child: child 1 reported connected 0 after the power request`；`DxgkCbIndicateChildStatus` 失败另有 `W` 行，写出状态码。
- 目标 2 的子设备电源请求是 `disp.child: power: uid 2 (dp) -> D3 recorded, no hardware action yet`：只记 `Tgt[2].PowerState`，不动硬件，不排等待。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.2118 | 连接态随 HPD 变化：两口都接时报告连接，强制断开第二个口后报告断开，删掉强制后恢复；其间系统一直看到两台显示器 |
| 2026-10-29 | 0.0.1029.1713 | 真插拔：第二个口断电时 HPD 掉约 20 秒，清 EDID 缓存并报告断开；上电后重读 EDID 并报告连接，系统按 1080p 重新提交。拔掉两根线时两个子设备都报告断开 |
| 2026-10-30 | 0.0.1030.33 | 第一个口的连接态：缺省开机是 `uid 0 connection = connected 1 (debounced hpd)`，`Port0Hotplug` = 0 时是 `connected (always)`；拔线后 UID 0 报告断开，接上后重读 EDID 并恢复 |
