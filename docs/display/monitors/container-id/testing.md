# 显示器容器 ID 的测试

本模块没有主机单测：入口要显示上下文、子设备号与 `DXGK_CHILD_CONTAINER_ID` 结构，只在系统枚举显示器时调用。

## 开发板测试

1. 在开发板上列出显示器设备：

   ```
   Get-PnpDevice -Class Monitor
   ```

   结果：两个物理口各有一个显示器设备；打开虚拟显示器时再多一个 `RK3588IDD` 设备。

2. 读每个设备的容器 ID：

   ```
   Get-PnpDevice -Class Monitor | ForEach-Object { $_.InstanceId; (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_ContainerId).Data }
   ```

   结果：每个设备都有一个非空的 GUID；两个物理口的 GUID 不相同，也不等于虚拟显示器的 GUID。

3. 重启 GPU 设备后重复第 2 步。结果：同一台显示器在同一端口上的 GUID 不变。

## 回归脚本

`tools/run-stage2-t4b.ps1` 的显示状态判据读取每个在场显示器的 `DEVPKEY_Device_ContainerId`，要求非空，并用它把两个物理口与 `RK3588IDD` 报告的显示器分开。读不到或读到空 GUID 判失败，写出设备实例与原因。

## 日志与计数

- 每次调用在 `disp.child:` 前缀下写一行 `container id: uid N accepts the OS default {…}`；子设备号不合格时写 `container id: uid N is not reported (PortMask 0x…)`。
- 停止设备时 `disp:` 的 DDI 计数行里有 `GetChildContainerId=N`，可确认系统调用过本入口。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 未单独上板验证；容器 ID 的检查并入显示状态回归，与两个物理口、虚拟显示器一起判定 |
