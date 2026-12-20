# 显示诊断接口的平台事实

本文件写系统一侧的规则：接口的 GUID、版本与大小，系统什么时候查询与核对，两个读法什么时候被调、参数怎样给，以及 IRQL、锁与行为约束。本驱动怎样取数见 [design.md](design.md)，接口与日志的细节见 [reference.md](reference.md)。

下文的"反汇编结论"指对板上 `dxgkrnl.sys`（10.0.26100.9444）的离线反汇编：系统一侧的这些行为微软文档只写了一部分，其余按映像里的调用点与判定读出。

## 接口与版本

- GUID `{962639F3-E9DC-42AB-94EB-06516DECA126}`，版本常量 `DXGK_DISPLAY_DIAGNOSTICS_INTERFACE_VERSION_1` = 1 `[SDK: km/dispmprt.h:4419-4422]`。
- 结构 `DXGK_DISPLAY_DIAGNOSTICS_INTERFACE` 48 字节：`Size`（0）、`Version`（2）、`Context`（8）、`InterfaceReference`（16）、`InterfaceDereference`（24）、`DxgkDdiGetDisplayStateNonIntrusive`（32）、`DxgkDdiGetDisplayStateIntrusive`（40）`[SDK: km/dispmprt.h:4605-4615]`。
- `Context` 应当按适配器给，不用驱动全局：系统按适配器保存这份接口 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/ns-dispmprt-dxgk_display_diagnostics_interface]`。
- 本模块只交第 1 版。头文件没有定义更高的版本。

## 系统怎样查询与核对

- 系统在每个图形适配器启动时查询一次这个接口 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/ns-dispmprt-dxgk_display_diagnostics_interface]`。反汇编结论：调用点在 `DpiFdoStartAdapter` 里初始化 DP 之后，每次添加设备一次；查询失败不影响启动。
- 查询时 `Size` = 48（0x30）、`Version` = 1、`InterfaceSpecificData` = 0（反汇编结论）。本驱动的接口判定按这三个值写，见 [reference.md](reference.md) 的"接口的交出"。
- 交出之后系统核三项，任一不满足就调 `InterfaceDereference` 再丢弃接口（反汇编结论）：
  1. 驱动写回的 `Interface->Size` 必须正好是 48。"不小于"不行。
  2. `DxgkDdiGetDisplayStateNonIntrusive` 非空。
  3. `DxgkDdiGetDisplayStateIntrusive` 非空。

  因此 `InterfaceDereference` 也不能为空：系统丢弃接口前会调它，这是接口交出之后唯一确定会被调到的引用函数。
- 系统是否在得到接口之后调 `InterfaceReference`，反汇编里没有看到。本驱动照样把两个引用函数都填上：计数只供诊断，不决定接口的生命周期。

## 两个读法什么时候被调

- 说明页的原话：非侵入读法"should not perform any operations that cause visible side effects … should be relatively fast (ideally within a few milliseconds) … calling frequency will be relatively high" `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_getdisplaystatenonintrusive]`；侵入读法可以慢、可以有可见副作用，但"should not change the state of the system intentionally"，系统约 5 秒后超时，超时后可能蓝屏 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_getdisplaystateintrusive]`。
- 系统里的生产路径只有黑屏诊断一条（反汇编结论）：win32k 取到显示状态检查入口后，先调非侵入读法，不论成败再调侵入读法；没有周期调用，TDR 与 ETW rundown 路径上没有调用点。
- 板上能主动触发的只有侵入读法（反汇编结论）：`D3DKMT_ESCAPE_DRT_TEST`（`Type` = 8，私有数据头 +0 = `0x58747244` 'DrtX'，测试签名打开时可用）命令 38 子操作 1，`NumOfTargets` = 1、元素大小 0x108，返回码写回头 +0x2C。这一路不调非侵入读法。
- 接口不交出时系统把"不支持"记下来，读法不会被调；每次调用的结果不返回给用户态，驱动返回失败时系统只记 triage（反汇编结论）。

## 元素、目标数与预置值

- 两个读法的入参都是"目标个数、元素大小、元素指针的数组"。元素结构 `[SDK: km/dispmprt.h:4480-4489、4575-4585]`：非侵入 28 字节（`DXGK_DISPLAYSTATE_NONINTRUSIVE`），侵入 264 字节（`DXGK_DISPLAYSTATE_INTRUSIVE`）。元素大小由系统按 `sizeof` 给出，驱动核它等于自己的要求 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_getdisplaystatenonintrusive]`。
- 系统在当前 VidPN 的路径上遍历，只取有内容的目标（接了显示器或已激活），把 `VidPnTargetId` 预填进每个元素的第一个字段（反汇编结论）。非侵入读法最多 8 个目标；侵入读法最多 4 个，元素 +0xF4（`MinPixelValue`）预置为 −1。没有活动路径时目标数可以是 0。
- 目标号就是本驱动的 `VidPnTargetId`：目标 0 是第一个 HDMI 口、目标 1 是第二个 HDMI 口、目标 2 是 DP。系统只给接了显示器的目标；驱动仍要按目标号判越界与没接两种情况。
- 系统只读写自己预填的那个字段与由驱动写的字段，其余预置值在没有写时不看：没接显示器的目标只要填连接态（非侵入）或子状态 `MONITOR_NOT_CONNECTED`（侵入）`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_getdisplaystatenonintrusive]`。

## IRQL、锁与分页

- 两个读法的原型带 `_IRQL_requires_(PASSIVE_LEVEL)` `[SDK: km/dispmprt.h:4500-4507、4596-4603]`，代码可以分页。
- 系统调它们时持 `VIDPN_MGR` 的独占访问（快速互斥锁），包装函数再取 DDI 同步；驱动被调时在 PASSIVE（持快速互斥锁的短路径上是 APC），可分页（反汇编结论）。
- 驱动返回失败时系统只记 triage，不重试（反汇编结论）。

## 子状态与整体回码

- 每个元素有 `ReturnSubStatus`，按位报错：`CAUSED_GLITCH`、`CHANGED_DISPLAY_STATE`、`MONITOR_NOT_CONNECTED`、`TIMEOUT`、`ERROR_HARDWARE`、`ERROR_DRIVER`、`VIDPNTARGETID_NOT_FOUND` `[SDK: km/dispmprt.h:4468-4478]`。`ReturnSubStatus` 只报错误，不用 `MONITOR_NOT_CONNECTED` 代替连接态：连接态在非侵入读法有专门的字段。
- 某个目标出错时在该项写子状态并继续，不要因为个别路径失败让整个调用失败；整体可以是 `STATUS_DRIVER_INTERNAL_ERROR`、`STATUS_ACCESS_DENIED`、`STATUS_DEVICE_HARDWARE_ERROR`、`STATUS_DEVICE_POWERED_OFF` `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_getdisplaystatenonintrusive]`。
- 非侵入读法不发生可见副作用，因此它从不置 `CAUSED_GLITCH` 与 `CHANGED_DISPLAY_STATE`。

## 目标数与板上的触发方式

- 侵入读法可以从开发板主动触发，见 [testing.md](testing.md) 的"开发板测试"。
- 非侵入读法没有公开的触发接口：它只从黑屏诊断那条路来。装包后按 30 分钟的运行期读计数行判断系统有没有调。
