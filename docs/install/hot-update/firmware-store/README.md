---
id: INS-HU-FW
title: 固件随驱动库目录
paths:
  - driver/fw.c
  - driver/log.c
  - driver/fwpath.h
  - driver/rk3588gpu.inf
  - driver/rk3588gpu-mcdm.inf
---
# 固件随驱动库目录

固件 `mali_csffw.bin` 随驱动包装进驱动库，与 `rk3588gpu.sys` 同目录。驱动从服务键 `ImagePath` 的目录推出固件路径，不靠 INF 写死 `System32\drivers\rk3588gpu`。运维要查的是三件事：固件在哪、驱动按什么顺序找它、找不到时日志写什么。

## 为什么装进驱动库

- 驱动包隔离要求包内文件全部放驱动库，不往 `System32` 拷文件 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/develop/driver-isolation]`。
- 驱动库目录名由系统按包内容生成，例如 `rk3588gpu.inf_arm64_5ec66abe7ad28d14`。
- INF 里写不出这个绝对路径；写死 `System32\drivers\rk3588gpu` 的结果是固件与驱动包分开升级，读到哪一份要看注册表。
- 改后固件的版本跟驱动包一致：装上新包就是新包里的那一份。

## 驱动怎么找固件

`StartDevice` 第 5 步先读 `Parameters\FirmwarePath`，再按三种情况选路径：

| 情形 | 读哪里 |
|---|---|
| 没有这个值，或值等于旧缺省路径 `\SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin` | 先读服务键 `ImagePath` 所在目录的 `mali_csffw.bin`；读不出再退回去读 `FirmwarePath` 的值 |
| 值是别的路径 | 只读这个值，不看驱动库目录（覆盖语义与改前相同） |
| 值是空串或读不出来 | 按缺省路径处理，即上表第一行 |

- 服务键 `ImagePath` 是 `ServiceBinary = %13%\rk3588gpu.sys` 展开后的全路径，系统装服务时写进去。
- 取目录与拼文件名的规则：取 `ImagePath` 里最后一个分隔符之前的目录部分，接上 `mali_csffw.bin`。写成纯函数 `RkgFwPathSibling`，驱动与主机自测编同一份（`driver/fwpath.h`）。
- 驱动读服务键字符串值的函数是 `GpuRegQueryServiceString`，取值规则与 `Parameters` 下的同名读法一致，不展开环境变量（`driver/log.c`）。
- 拼不出路径的三种情况都不读驱动库目录：`ImagePath` 是空串、里面没有分隔符（不是全路径）、拼出来超过 260 个字符。这时写一行 `W` 说明原因，再读 `FirmwarePath` 的值。
- 驱动库那份读不出的判据与改前相同：文件打不开、大小为 0、超过 4 MiB、读到的字节数不足。
- 两份文件都读不出时不进解析：`StartDevice` 的 bringup 返回失败，状态码取最后那次读的结果。

## 日志

| 行 | 级别 | 含义 |
|---|---|---|
| `fw: reading <路径>` | I | 开始读一份固件；两条路径各写一行 |
| `fw: no FirmwarePath override and the service ImagePath is not readable (status 0x…)` | W | 服务键整条读不出，直接读 `FirmwarePath` 的值 |
| `fw: no FirmwarePath override and the service ImagePath "…" gives no directory (…)` | W | `ImagePath` 空、没有分隔符或拼出来超过 260 个字符 |
| `fw: <驱动库路径> is not usable (status 0x…): falling back to <FirmwarePath 的路径>` | W | 驱动库那份读不出，改读 `FirmwarePath` 的值 |
| `fw: cannot read <路径>: status 0x…` | E | 这一份读不出，写明路径与状态码 |
| `fw: firmware not found: tried <A> (status 0x…) and <B> (status 0x…)` | E | 两份都读不出；A 是驱动库路径，B 是 `FirmwarePath` 的值 |

`fw: reading` 之后的 `fw: image …` 与 `fw: sec…` 两行来自解析与装载，见[固件读取与解析](../../../kmd/firmware/loading/README.md)。

## 安装时的行为

- 两个 INF 把 `mali_csffw.bin` 放进 `DefaultDestDir`（13），删掉了原来 `Gpu_Firmware_CopyFiles = 12, rk3588gpu` 的落点（`driver/rk3588gpu.inf`、`driver/rk3588gpu-mcdm.inf`）。
- INF 不再写 `Parameters\FirmwarePath`，并在服务安装节加 `DelReg` 删掉旧值。
- 服务安装节在装包与升级时都执行，`DelReg` 按 INF 语义删掉旧值。开发板实测：一次升级日志里有 `{Add Service: rk3588gpu}`、`Updated service 'rk3588gpu'.` 与 `Service image path changed.`。
- 限制：装过旧包的板上，这个旧值是否真被 `DelReg` 删掉未确认。留着也能工作：驱动把旧缺省路径当"没有覆盖"，仍读驱动库那份。
- 要用别的固件：手工写回 `Parameters\FirmwarePath`，`REG_SZ`、NT 路径、不用盘符，驱动按覆盖读。写回后驱动不再看驱动库那份。
- `%12%\rk3588gpu\` 里的旧文件不会自动删除：装包只拷不删。它不再被读，可以手工删。

## 边界

| 不管什么 | 归谁 |
|---|---|
| INF 的其余节、`DriverVer`、签名、`SHA256SUMS` | [INF 与用户态驱动注册](../../package/inf/README.md)、[构建与打包](../../package/build/README.md) |
| 固件的解析、段装载、地址空间 | [固件读取与解析](../../../kmd/firmware/loading/README.md) |
| `StartDevice` 的其余步骤与失败处理 | [设备生命周期 › 启动、停止与撤销](../../../kmd/lifecycle/start-stop/README.md) |
| 驱动库目录本身、装包与回退 | [常驻安装与升级](../../setup/resident/README.md) |
| 注册表读写助手 | [内核日志 › 注册表开关](../../../kmd/diagnostics/kernel-log/reference.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/fw.c` | `GpuFwReadImage` 读一份固件（两条路径共用）；`GpuFwLoadFromFile` 的选路与日志；旧缺省路径常量 `GpuFwLegacyPath` |
| `driver/log.c` | `GpuRegQueryServiceString` 读服务键自己的字符串值，服务键路径在 `GpuLogInit` 里另存一份 |
| `driver/fwpath.h` | 纯函数 `RkgFwPathSame`（比路径）、`RkgFwPathSibling`（推目录拼文件名），内核与主机自测编同一份 |
| `driver/rk3588gpu.inf` | 固件进 `%13%`，`DelReg` 删旧值 |
| `driver/rk3588gpu-mcdm.inf` | 同上，只计算变体 |

## 依赖

- 被设备生命周期依赖：`StartDevice` 的第 5 步读出固件路径，bringup 用它调 `GpuFwLoadFromFile`（`driver/device.c`）。
- 依赖内核日志：读文件的每一步都写日志，失败时写路径与状态码。
- 被主机自测依赖：`test\hosttest_core.c` 的 `INS-PKG-FW fwpath` 一组用服务键 `ImagePath` 与旧缺省路径作输入。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| `README.md` | 本页，固件放在哪、按什么顺序找、日志与安装行为 |
| [testing.md](testing.md) | 主机自测与开发板测试、验证记录 |
