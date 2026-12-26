---
id: INS-PKG-FW
title: 固件文件
paths:
  - firmware/mali_csffw.bin
  - LICENSES/LicenseRef-Arm-Mali-CSF-Firmware.txt
  - tools/build.ps1
  - THIRD-PARTY-NOTICES.md
  - THIRD-PARTY-NOTICES.en.md
---
# 固件文件

驱动包带一份 Mali CSF 固件 `mali_csffw.bin`。GPU 内核驱动的 INF 把它装进驱动库，与 `rk3588gpu.sys` 同目录；驱动在 `StartDevice` 按服务键 `ImagePath` 的目录找到它并交给 MCU。

## 文件

| 项 | 值 |
|---|---|
| 仓库位置 | `firmware/mali_csffw.bin` |
| 大小 | 282624 字节 |
| SHA-256 | `a27847ea11f8efb3136340c3ba8aab413ae25145eeb4a7f64ff5edd829a2405b` |
| 来源 | 开发板 Armbian 的 `/lib/firmware/arm/mali/arch10.8/mali_csffw.bin`，来自 `armbian-firmware` 26.8.3 |
| CSF 接口版本 | 1.5.0 |

- 许可：上游 `LICENCE.mali_csffw` 允许整体分发。条件是保留版权声明、随附许可证原文、不用 Arm 商标做宣传；禁止逆向。
- 许可证原文入库为 `LICENSES/LicenseRef-Arm-Mali-CSF-Firmware.txt`（取自 `ref/linux-firmware/LICENCE.mali_csffw`），由 `tools/build.ps1` 随 `LICENSES\` 放进驱动包根目录；第三方清单 `THIRD-PARTY-NOTICES.md` 写明固件的权利人与许可。

## 装到哪

- 普通变体与只计算变体都装。两个 INF 都没有固件自己的 `CopyFiles` 段：`mali_csffw.bin` 列在 `[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 里，落点由 `[DestinationDirs] DefaultDestDir = 13` 决定。
- 落点是驱动库 `%13%`，与 `rk3588gpu.sys` 同目录。
- 编包时它进 `wddm\` 与 `mcdm\` 两个目录，由 `tools/build.ps1` 从 `firmware\` 拷入。
- 归档的 HDMI 显示驱动 INF 没有固件的 `CopyFiles`，因此 `disp\` 变体不再生成。
- 限制：新包装上板后 `mali_csffw.bin` 是否在 `rk3588gpu.sys` 同目录、内核日志里的固件路径是否指向那里，未在开发板上确认。

## 驱动从哪读

- INF 不写 `Parameters\FirmwarePath`，并在服务安装节用 `DelReg` 删掉旧包留下的值。
- 缺省路径由驱动自己算：取服务键 `ImagePath`（`ServiceBinary = %13%\rk3588gpu.sys` 展开后的全路径）的目录，再拼 `mali_csffw.bin`。驱动库目录名由系统按包内容生成，INF 写不出这个绝对路径（`driver/fw.c` 的 `GpuFwLoadFromFile`、`driver/fwpath.h` 的 `RkgFwPathSibling`）。
- 服务键 `Parameters\FirmwarePath` 只当覆盖：值是别的路径时驱动只读它，不看驱动库那份。
- 驱动把旧缺省路径 `\SystemRoot\System32\drivers\rk3588gpu\mali_csffw.bin` 当"没有覆盖"。旧包板子上留着这个值时仍读驱动库那份（`driver/fwpath.h` 的 `RkgFwPathSame`）。
- 限制：驱动库那份读不出时退回旧路径的做法在代码里有，这种情况下的 `W`、`E` 日志行没有开发板记录。

镜像格式、段表与装载过程见[固件与 MCU](../../../kmd/firmware/README.md)、[固件读取与解析](../../../kmd/firmware/loading/README.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 镜像格式、段表、地址空间、MCU 启动 | [固件与 MCU](../../../kmd/firmware/README.md) |
| `FirmwarePath` 的生效时机、解析错误码、日志行 | [固件读取与解析 › 注册表开关](../../../kmd/firmware/loading/reference.md#注册表开关) |
| INF 的其他安装内容与注册值 | [INF 与用户态驱动注册](../inf/README.md) |
| 固件怎样进包、签名与 `SHA256SUMS` | [构建与打包](../build/README.md)、[签名](../signing/README.md) |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [testing.md](testing.md) | 固件文件的哈希核对、路径纯函数的单元测试与开发板验证记录。 |
