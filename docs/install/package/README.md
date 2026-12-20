---
id: INS-PKG
title: 驱动包
paths: []
---
# 驱动包

驱动包把全部组件的产物收进一个目录树，供安装脚本按清单取用。本文件写从源码到包的主干，以及包内每类产物由哪个小模块负责。

## 从源码到包

`tools/build.ps1` 按脚本里编号的段落顺序执行，中途失败即停。

| 次序 | 阶段 | 产物 |
|---|---|---|
| 1 | 主机自测：按改动选出的编译检查与主机自测（可由 `test\run-changed.ps1` 或 `test\run.ps1` 直接运行） | 末行 `RUN-CHANGED: PASS (<n> item(s))` 或 `run-changed: nothing to run`；给 `-FullTest` 时运行整套，末行 `SELFTEST: PASS` |
| 2 | 编两个内核变体：wddm、mcdm | 两个 `.sys`，每个变体 0 错误 0 警告 |
| 3 | 建两个变体目录，盖 `DriverVer`，放固件与 UMD，核 INF | `wddm\`、`mcdm\` 的 `.sys`、INF 与附属文件 |
| 4 | 生成 `.cat`、签名、导出证书 | 签好的 `.sys` 与 `.cat`，包根的 `.cer` |
| 5 | 编 ACPI 表，拷进包根 | `ACPITABL.DAT` |
| 6 | 收板上脚本与程序、Vulkan 包；虚拟显示器驱动缺省收，给 `-NoIdd` 才不带 | 包根、`vulkan\`、`idd\` |
| 7 | 写清单 | `build-info.txt`、`SHA256SUMS` |

- 进包前要先有 mesa 的产物：Vulkan 包、三份 D3D 用户态驱动。缺一件，组包停在定位那一步（`Find-Umd`、`Test-IcdShim`）。
- 虚拟显示器驱动不预先编好。默认组包现调 `idd\build.ps1`，把它的整包拷进 `idd\`；给 `-NoIdd` 时不带（`tools/build.ps1` 第 6c 段）。
- 两个内核变体由同一次组包产出，各带自己的 INF。
- 命令、输出目录、成功判据与包目录的逐项说明见 [构建与打包](build/README.md)。
- 版本号缺省按时间生成，`DriverVer` 取前一天（`Stamp-Inf`）。

## 包内每类产物由谁负责

| 包内 | 负责的小模块 | 管什么 |
|---|---|---|
| 两份 `.sys`、两个变体目录、两份清单 | [构建与打包](build/README.md) | 编译、收集、目录布局、清单 |
| 两份 INF 装什么、写哪些注册值 | [INF 与用户态驱动注册](inf/README.md) | 服务、固件落点、UMD 注册值、拒绝名单文件 |
| `mali_csffw.bin` | [固件文件](firmware-file/README.md) | 来源、许可、落点、驱动从哪里读 |
| `.sys` 与 `.cat` 的签名、包根的 `.cer` | [签名](signing/README.md) | 测试证书、`inf2cat`、板上信任 |
| ICD 十件与八个图形接口注册值 | [图形接口注册迁移](api-registration/README.md) | 已迁到 GPU 内核驱动的 INF；32 位的 `*Wow` 值一并在这里；HDMI 显示驱动已归档 |
| `ACPITABL.DAT` | [GPU 设备节点](../acpi/gpu-node/README.md) | 表的编译、逐项核对与开机加载 |

## 跨小模块的约束

- 固件只进 `wddm\` 与 `mcdm\`（`tools/build.ps1`）。
- ICD 件只进 `wddm\`，八个注册值（原生四个、32 位 `*Wow` 四个）写在 GPU 内核驱动的 INF 上（`tools/build.ps1`、`driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg`）。两个适配器各注册一份的后果见 [图形接口注册迁移](api-registration/README.md)。
- `wddm\` 的两份 ICD JSON 由组包改写 `library_path`：aarch64 清单指同目录的 `vulkan_panfrost.dll`（转发 DLL），i686 清单指 `vulkan_panfrost_x86.dll`（`tools/build.ps1` 第 3 段）。
- 安装脚本按包根 `SHA256SUMS` 逐件核哈希。`vulkan\` 与 `idd\` 各带一份自己的清单，清单文件本身不进根清单（`tools/install-gpu.ps1`、`tools/build.ps1`）。
- 同一个包带两个变体，安装脚本按 `-Variant` 取其中一个（`tools/install-gpu.ps1`）。同硬件 ID 的换包约束见[构建变体](../../kmd/lifecycle/build-variants/reference.md)。
- 包只做测试签名，正式签名不实施（`tools/build.ps1` 第 4 段）。

## 包交给谁

- 装包、升级与回退见 [安装与恢复](../setup/README.md)。
- 回归脚本从包目录取测试程序（`tools/run-stage2-t4b.ps1`）。

## 下级模块

<!-- docs-tree:begin -->
- [构建与打包](build/README.md)（`INS-PKG-BUILD`）：运行自测，编译、签名并打包全部组件。
- [INF 与用户态驱动注册](inf/README.md)（`INS-PKG-INF`）：安装 GPU 内核驱动、固件和 D3D 用户态驱动，放入拒绝名单文件；写 Vulkan 与 OpenGL 的注册。
- [图形接口注册迁移](api-registration/README.md)（`INS-PKG-APIR`）：把 Vulkan 和 OpenGL 的注册从 HDMI 显示驱动的 INF 移到 GPU 内核驱动的 INF。
- [固件文件](firmware-file/README.md)（`INS-PKG-FW`）：随驱动包分发 Mali 固件。
- [签名](signing/README.md)（`INS-PKG-SIGN`）：用测试证书签名驱动包。
- [内存完整性兼容](hvci/README.md)（`INS-PKG-HVCI`）：内核驱动在打开内存完整性（HVCI）的系统上加载与运行：Driver Verifier 的代码完整性检查；开发板打开内存完整性后运行回归。
- [通用驱动合规](dch/README.md)（`INS-PKG-DCH`）：INF 过 `infverif /w`（固件改装 DIRID 13），用户态组件过 ApiValidator，INF 按声明式与组件化写。
<!-- docs-tree:end -->
