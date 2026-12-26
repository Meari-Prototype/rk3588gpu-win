# 接管开机画面的接口与日志

本文件写接管用到的接口、回执的字段与取值、回退后各字段的来源，以及日志行每个字段的含义。工作原理见 [design.md](design.md)。

## 接口

| 接口 | 谁提供 | 调用条件 | 本项目的使用 |
|---|---|---|---|
| `DxgkCbAcquirePostDisplayOwnership` | 系统（dxgkrnl） | 只在 StartDevice 或 D0 电源状态可调；其他状态下返回值没有约定 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkcb_acquire_post_display_ownership] | `RkgDispPostAcquire`（`driver/dispout_post.c`）在 `RkgDispStart` 里调一次 |
| `RkgDispPostAcquire` | 本驱动 | PASSIVE；`RkgDispStart` 完成开关与端口检查之后、读第一个口之前 | 把回执原样存进 `Disp->Post.AcquireInfo`，返回码存进 `Disp->Post.AcquireStatus` |
| `RkgDispPostTakeoverMode` | 本驱动 | PASSIVE；`FwScanPa` 与 `Timing` 都已填好、接管判为可用之后 | 选源 0 的初始模式：回执可用时取回执，否则取回退 |

## 回执的字段

`DXGK_DISPLAY_INFORMATION` [SDK: shared/d3dkmdt.h:1474]。`RkgDispPostAcquire` 记的就是下面这几项。

| 字段 | 日志里的名字 | 取值含义 |
|---|---|---|
| `Width`、`Height` | `w`、`h` | 开机帧缓冲的像素宽高。宽度 0 时不能用，改走回退 |
| `Pitch` | `pitch` | 每行字节数。固件帧缓冲按宽 × 4 排布，不按 256 字节取整 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/LcdGraphicsOutputDxe.c:743] |
| `ColorFormat` | `fmt` | `D3DDDIFORMAT` 枚举值。开发板实测固件那一次报 `22`，本驱动按 `D3DDDIFMT_A8R8G8B8` 使用；不是 `X8R8G8B8` 与 `A8R8G8B8` 两种 32 位格式之一时按 `A8R8G8B8` 报告 |
| `PhysicAddress` | `pa` | 开机帧缓冲的物理地址（`LARGE_INTEGER`，日志记 `QuadPart`） |
| `TargetId` | `target` | 目标号。`4294967295`（即 `-1`）有两种来源，区分看宽高：本设备没被记成 POST 设备时整份回执清零并写 `-1`（宽高也是 0）；dxgkrnl 用系统的开机图形信息填槽时目标号恒为 `-1`，那种宽高是真实值。见[适配器启动](../../../external/dxgkrnl/adapter-startup.md#基本显示驱动占住固件帧缓冲的两种情况) |
| `AcpiId` | `acpi` | ACPI 显示编号。本板的固件路径不报告 ACPI 连接，恒为 0（开发板实测） |
| 返回码 | `status` | 系统回调的返回码。宽度 0 时它仍是 `STATUS_SUCCESS`（开发板实测 `status 0x00000000 w 0 …`），只按状态码判断会把不可用的回执当成可用 |

## 回退后各字段的来源

| 字段 | 来源 |
|---|---|
| 扫描地址（`FwScanPa` 与源 0 的 `ScanPa`） | 接管读回的 ESMART2 |
| 宽高、行距 | VP2 的四个时序寄存器读回，经 `RkgDispCalcSignalFromTiming` 换算；读回不合理（全 0 或有效区为 0）时同一函数返回 CEA-861 1920x1080 |
| 格式 | `D3DDDIFMT_A8R8G8B8`，行距 = 宽 × 4 |
| 目标号与 ACPI 号 | 仍取回执原样 |

## 日志行

前缀 `disp.post:`；地址记物理地址，宽高与行距分别按像素与字节记。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `acquire: status 0x… w … h … pitch … fmt … pa 0x… target … acpi …` | I | 回执原文，一次启动一行。`status` 非 0 或 `w` 为 0 时不能用 |
| `acquire: DxgkCbAcquirePostDisplayOwnership is not available (status 0x…)` | W | 回调指针或设备句柄为空（启动失败的撤销路径上会出现），按未取得回执处理 |
| `acquire: receipt pa 0x… differs from the esmart2 readback 0x…` | W | 回执与读回的扫描地址不同：模式仍取回执，扫描地址与停机交回取读回 |
| `acquire fallback: status 0x… width … -> fb 0x… …x… pitch … A8R8G8B8 (VP2 readback timing 或 CEA-861 1920x1080), source 0 initial mode` | W | 用了回退。括号里写宽高来自 VP2 读回还是 CEA-861 |
| `takeover mode: the acquire receipt is the source 0 initial mode (…x… pitch … fmt …)` | I | 用了回执 |

## 开关

| 名称 | 位置 | 取值与缺省 | 生效时机 |
|---|---|---|---|
| `DisableAutoAcpiPostDeivce`（值名按二进制里的拼写，不是 `Device`） | `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers`（系统的键，本项目只由装包脚本写） | `REG_DWORD`；没有该值按 0 处理；长期 GPU 显示配置写 0 | dxgkrnl 在 `DpiAddDevice` 里读一次：为 1 时 ACPI 显示设备不被选成 POST 设备，接管取得的回执宽高为 0。改值后重启 GPU 设备即可，不必重启系统 |
