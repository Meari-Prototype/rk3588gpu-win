# M.2 B 键槽控制线的检查

本文件写节点 `\_SB.WWS0` 在电脑上怎样编译与核对，以及在开发板上怎样验证。

## 电脑上的检查

```
pwsh -NoProfile -File tools\build-ssdt.ps1
```

结果：末行 `RESULT: OK`，退出码 0。脚本编出两张表（`acpi\out\ACPITABL.DAT` 不含音频节点，`acpi\out\ACPITABL-audio.DAT` 含音频节点），两张表都含 `WWS0`。

| 检查项 | 判据 |
|---|---|
| 位置与标识 | 恰一个 `Device (WWS0)`，在 `Device (USBC)` 之后；`_HID` `"PNP0C02"`、`_UID` `0x09` |
| 不该有的对象 | 块内没有 `_CID`、`_ADR`、`_CRS`、`_STA`、`_DEP`、`_PS0`、`_PS3`、`_PR0`、`_PR3`、`_RST`、`_DSD`、`_DSM` |
| 三个内存域 | `G2PT` `0xFEC30000`/`0x0C`、`G3PT` `0xFEC40000`/`0x0C`、`WCRU` `0xFD7C0844`/`0x04`；字段 `G2DR`、`G2DD`、`G3DR`、`G3DD` 在 `+0x00`、`+0x08`，`G017` 在 `+0x00`；`DWordAcc, NoLock, WriteAsZeros` |
| 六笔写入的值 | 每根线的值等于 `(1 << (16 + 位号)) \| (1 << 位号)`；掩码与数据都只含本位；掩码不含 `GPIO2_B6`；线所在的域是它的 GPIO 控制器 |
| `_INI` 的方法体 | 与脚本按线表生成的期望文本逐行相同：`GATE_CON17 & 0x05` 为 0 时才写；power、airplane、reset 各写 DR、DDR 一笔；相邻两根之间 `Sleep (0x01F4)`（500 毫秒） |
| 两张表一致 | 带音频节点的表里 `WWS0` 的块与缺省表逐字相同 |
| 全表计数 | 缺省表 `OperationRegion` 五个、`_INI` 一个；带音频节点的表 `OperationRegion` 七个、`_INI` 三个 |

- 线表在脚本的 `$WwanLines` 与 `$WwanDelayMs` 里，与 ASL 有意双重录入。改线、次序或间隔时两处一起改。
- 断言能查出错误：把 `Sleep (500)` 改为 400、把一笔写入的掩码改为 `0xFFFF`、去掉时钟门的判断，`_INI` 的方法体一项都失败。
- 六笔写入的地址与值与诊断驱动 `rk3588peek-lte`（不在本仓库）的用户态测试 `test\test-lines.c` 的输出逐项相同：

  ```
  power    GPIO2 pin  9: DR 0xFEC30000 <- 0x02000200, DDR 0xFEC30008 <- 0x02000200
  airplane GPIO3 pin  6: DR 0xFEC40000 <- 0x00400040, DDR 0xFEC40008 <- 0x00400040
  reset    GPIO2 pin 11: DR 0xFEC30000 <- 0x08000800, DDR 0xFEC30008 <- 0x08000800
  ```

## 开发板验证

前提：开发板装了含本表的驱动包并重启过；诊断驱动 `rk3588peek-lte` 在开发板的 `C:\rock5t\tools\rk3588peek-lte\`。以下步骤都不带 `-Drive`，诊断驱动只读，不写三根线。第 2、3 步要求插槽上装着 LTE 模块；2026-12-26 起开发板的这个插槽空着，只做第 1、4、5 步。

1. 在开发板上运行诊断驱动，只读一次。

   ```
   powershell -NoProfile -ExecutionPolicy Bypass -File C:\rock5t\tools\rk3588peek-lte\run-peek-lte.ps1
   ```

   结果：三根线都是 `iomux=0 dir=output out=1 level=1`。GPIO2 的 `SWPORT_DR_L` 比没有本节点时多出 `0x00000A00`，`SWPORT_DDR_L` 多出 `0x00000A00`；GPIO3 的两个寄存器各多出 `0x00000040`；其余位与没有本节点时相同。没有本节点时 GPIO2 的四个寄存器为 `0x00000000`、`0x00000001`、`0x00004000`、`0x00000001`（开发板实测）。

   - `GPIO2_B6`（第 14 位）的输出值随 USB-C 口是否供电而变，不作判据。
   - 三根线仍是输入时，先查 CRU `GATE_CON17`（`0xFD7C0844`）的 bit0 与 bit2：任一位为 1 时 `_INI` 不写。

2. 运行诊断驱动并观察 180 秒。

   ```
   powershell -NoProfile -ExecutionPolicy Bypass -File C:\rock5t\tools\rk3588peek-lte\run-peek-lte.ps1 -WatchSeconds 180
   ```

   结果：每 2 秒一行，`VID_1199&PID_9077` 一直 `present=True`，`MI_0C` 为 `OK`，没有 `PID_9076`。

3. 查询模块的注册状态。

   ```
   netsh mbn show connection
   ```

   结果：注册在 `440-11`。再用系统设置的"手机网络"连接一次数据（APN `rakuten.jp`），打开一个网页。

4. 列出本节点。

   ```
   Get-PnpDevice -InstanceId 'ACPI\PNP0C02\*' | Format-List Status, InstanceId, FriendlyName, Problem
   ```

   结果：除固件的 `ACPI\PNP0C02\0`（`\_SB.SCMI`）之外多一项本节点，`Status` 为 `OK`，问题码为 0，名称为"主板资源"（英文界面为 `Motherboard resources`）。实例 ID 按 `_UID` 9 应为 `ACPI\PNP0C02\9` [推断]；用 `Get-PnpDeviceProperty` 读 `DEVPKEY_Device_LocationPaths`，本节点为 `ACPI(_SB_)#ACPI(WWS0)`。

5. 列出状态不正常的设备，与装本表之前的清单比较。

   ```
   Get-PnpDevice -PresentOnly | Where-Object Status -ne 'OK' | Format-Table -AutoSize Status, Class, InstanceId
   ```

   结果：没有新增的 ACPI 设备；无线网卡、蓝牙 `USB\VID_13D3&PID_3572` 与 GPU 设备 `ACPI\RKCP3005\0` 都是 `OK`。

   - 模块在位后，它的三个厂商自定义接口 `MI_00`、`MI_02`、`MI_03` 没有驱动，状态为 `Error`（开发板实测）。它们属于模块，不是本节点新增的设备，不计入本项。

6. 重启一次，再做第 1、2 步。重启在电脑上的 `rk3588gpu-win` 仓库根目录下运行，分两次：

   ```
   bash tools/board/reboot-wait.sh reboot
   ```

   ```
   bash tools/board/reboot-wait.sh wait 600
   ```

   结果：最后一行为 `WINDOWS UP: boot <时刻>`；第 1、2 步的结果与重启前相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-14 | 30.0.1113.2259 的驱动，只把 `System32\ACPITABL.DAT` 换成含本节点与音频节点的表（2143 字节） | 通过。第 1 步：两次开机三根线都是 `iomux=0 dir=output out=1 level=1`；GPIO2 的 `SWPORT_DR_L` 由 `0x00000000` 变为 `0x00000A00`、`SWPORT_DDR_L` 由 `0x00004000` 变为 `0x00004A00`，GPIO3 的两个寄存器由 `0x00000100` 变为 `0x00000140`，其余寄存器不变。第 2 步：两次各 180 秒，`9077` 一直在位，`MI_0C` 为 `OK`，没有 `9076`。第 3 步：开机后系统自动连上，`Connected`、`Home`、`44011`、`LTE`、APN `rakuten.jp`；经蜂窝地址取 `http://www.msftconnecttest.com/connecttest.txt` 与 `https://example.com/` 都是 200。第 4 步：本节点为 `ACPI\PNP0C02\9`，`OK`，位置路径 `ACPI(_SB_)#ACPI(WWS0)`；新增的问题设备只有模块的 `MI_00`、`MI_02`、`MI_03`；蓝牙与 GPU 设备 `OK`。第 6 步：重启 62 秒回到 Windows，第 1、2 步结果相同。 |
