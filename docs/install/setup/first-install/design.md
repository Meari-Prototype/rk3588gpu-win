# 首次安装的设计

本文件写全新系统的安装顺序、装后判据、与常驻安装的区别，以及卸载做什么与不做什么。参数与输出见 [reference.md](reference.md)。

- 文档号：`INS-SET-FIRST`。

## 概述

`install-gpu.ps1` 按包形态选一个变体，放表、装驱动、写开关，再做装后核对；核对失败时回退到留档的 KMDF 包。四个微模块各管一段：核包与包形态决定装哪一份，放表与装变体改系统，可选组件的注册写图形接口的键，卸载把改动撤回。

## INS-SET-FIRST-PKG 核包与包形态

### 触发条件

每次运行都先做。`-VerifyOnly` 只做这一步。

### 流程

1. 按包根 `SHA256SUMS` 逐件核哈希（`Test-PackageSums`）。
2. 识别包形态：有 `wddm\` 或 `mcdm\` 按变体装；只有平铺的 `rk3588gpu.inf` 按 KMDF 包装（`Test-KmdfInf`、`$VariantInfo`）。
3. 识别 D3D 用户态驱动的件式：单件式、三件式、四件式。
4. 不带 `-DriverOnly` 时核表头：签名 `SSDT`、OEM ID `RKCP  `、表 ID `RKGPU   `、校验和正确（`Get-AcpiHeader`）。

### 并发与加锁

- 只读包目录。

## INS-SET-FIRST-DRV 放表与装变体

### 触发条件

第 2 步起执行。`-SsdtOnly` 只放表，`-DriverOnly` 只装驱动。

### 流程

全新系统通常要运行两次同一个包，中间重启一次：第一次只把包装进驱动库。

1. 核对包：运行 `pwsh -NoProfile -File .\install-gpu.ps1 -VerifyOnly`。结果：末行 `VerifyOnly: package OK; nothing installed`。这一步不改系统，不需要管理员。
2. 放表并装驱动：运行 `pwsh -NoProfile -File .\install-gpu.ps1`。脚本按顺序做六件事：核包、备份 SYSTEM 并放表、写全局开关、把包装进驱动库、拷工具、装 Vulkan ICD。开关的用途见[构建变体](../../../kmd/lifecycle/build-variants/reference.md)。

   结果：末行 `RESULT: OK`，并打印 `REBOOT REQUIRED`；退出码 0。这一次设备还不出现：表要重启后才加载，脚本只把包装进驱动库。

3. 重启开发板进入 Windows。结果：设备 `ACPI\RKCP3005\0` 出现，PnP 从驱动库绑定。

   > 注意：开发板的缺省启动项不是 Windows 时（例如 Armbian），普通重启会进那个系统，要另选 Windows 启动。

4. 用同一个包再运行第 2 步。结果：末行 `RESULT: OK`，日志里有 `post-install checks: all passed`。驱动这一步仍要求重启时，末行是 `RESULT: REBOOT PENDING (exit 3010)`，退出码 3010，不做装后核对也不回退。
5. 第 4 步退出码是 3010 时重启，命令同第 3 步，再运行一次同一个包。
6. 需要长期 GPU 显示时，再运行常驻安装，装 GPU 内核驱动与 D3D 用户态驱动、写两个开关并停用旧显示设备。

- 开发板实测的耗时：第 2 步约 130 s，第 3 步重启到桌面约 130 s，第 4 步约 70 s，第 6 步约 130 s。
- 限制：完整顺序已在 Windows 11 26300.10251 上验证，未在 26100 的全新系统上验证。

### 装后判据

装后核对逐项判下表。任一项不成立即判失败，并回退到留档 KMDF 包（`Test-WddmInstall`、`Invoke-Rollback`）。

| 判据 |
|---|
| 设备状态 OK、问题码 0 |
| 设备类是 `Display`；只计算变体是 `ComputeAccelerator` |
| `pnputil /enum-devices /class <类>` 列出 `RKCP3005` |
| `DriverInfPath` 与 `DriverVersion` 等于包里的值 |
| 服务键 `Type` 1、`Start` 3、`Group` `Video`；`Parameters\FirmwarePath` 写了却读回空串才判失败，缺席是正常 |
| 固件在服务键 `ImagePath` 所在目录的 `mali_csffw.bin`，且与包里的同哈希；旧包的 INF 仍写 `Gpu_Firmware_CopyFiles` 时按 `System32\drivers\rk3588gpu\` 判 |
| 普通变体：包内 `kmtprobe-arm64.exe enum` 枚举到一个渲染适配器，其 D3D 用户态驱动来自本包；`Parameters\GpuDisplay` 为 1 时还要求 `display=1` |

- Vulkan 不在装后核对里。判据函数只核驱动安装结果与运行映像，不核 Vulkan。装 Vulkan ICD 时用安装模式运行 `install-vulkan.ps1`；退出码非 0 只记 `WARN`，不改本脚本的退出码，也不回退。运行 `-VerifyOnly` 时（第 1 步）才同时运行 `install-vulkan.ps1 -VerifyOnly`，正常装包不做这一步；它失败时 `throw`，不退回到留档包。
- 包内没有 `kmtprobe-arm64.exe` 时，运行映像这一项只警告。
- 适配器的源数（`sources=`）仅输出，不作为判据：系统对所有适配器都报告 0，正在输出画面的适配器也是如此。
- 全新系统上没有留档 KMDF 包，判定失败时不回退，日志写 `ROLLBACK IMPOSSIBLE`，刚安装的驱动保留在原位。
- `FeatureScore` 与 D3D 用户态驱动的注册值只警告，不判失败。`UserModeDriverName` 按包核对（`Get-UmdRegVerdict`）：包带 `rk3588gpu_umd12.dll`（现行包总是带）时 4 项，不带它的旧包 3 项；项数或取值不对写一行 `WARNING`，写出期望值。

### 并发与加锁

- 脚本独占包目录与驱动库；两次运行同时进行时按各自读到的设备状态判断。

## INS-SET-FIRST-OPT 可选组件的注册

### 触发条件

不带 `-NoVulkan` 时装 Vulkan ICD；`-Variant mcdm` 装成后写 OpenCL 的两把全局键。

### 流程

- Vulkan：调包内 `vulkan\install-vulkan.ps1`，它自己核包、把件拷到 `C:\rock5t\gpu\vulkan\`，再在 `HKLM\SOFTWARE\Khronos\Vulkan\Drivers` 下建一个值。`-NoVulkan` 跳过本次安装并保留板上已有的注册；`-NoKhronos` 跳过并清掉已有的注册。
- OpenCL：把包里 `wddm\` 的四件拷到 `C:\rock5t\gpu\opencl\`，写两把 Khronos 全局键（`Open-KhronosKey`）。装回 wddm 变体与卸载时用 `Remove-OpenClKhronos` 删掉这两把键与这个目录。

### 并发与加锁

- 只写注册表的 Khronos 键与 `C:\rock5t\gpu\` 下的目录。

## INS-SET-FIRST-UNINS 卸载

### 触发条件

运行 `pwsh -NoProfile -File .\uninstall-gpu.ps1`；可选 `-DriverOnly`、`-SsdtOnly`、`-Rollback`、`-Force`。

### 流程

1. 撤 Vulkan ICD：调 `C:\rock5t\gpu\vulkan\install-vulkan.ps1 -Uninstall`，删 Khronos 值与该目录下的六个文件。
2. 下电：设备运行 KMDF 驱动且 GPU 上过电时，先执行 `gpudiag power off`。
3. 删驱动包：不带 `-Rollback` 时删驱动库里全部 `rk3588gpu` 包，命令带 `/uninstall /force`。带 `-Rollback` 时先切回留档 KMDF 包，确认设备在它上面后，只删 `Display` 与 `ComputeAccelerator` 类的包。
4. 移走表：只在不带 `-DriverOnly`、不带 `-Rollback` 时做。把 `System32\ACPITABL.DAT` 移到 `C:\rock5t\gpu\backup\ACPITABL.DAT.removed-<时间>`。不是本项目的表时拒绝，`-Force` 才移。

   结果：重启后表才真正卸下。

不做什么：

| 不做什么 | 说明 |
|---|---|
| 不删全局开关 `DisableAutoAcpiPostDeivce` | 卸载脚本不写这个值 |
| 不卸虚拟显示器驱动，不改拒绝名单 | 脚本不修改 `RK3588IDD` 与 `rk_umd_deny.txt` |
| 不删日志与备份 | SYSTEM 蜂巢备份、`logs\`、`backup\` 都保留 |
| 不删板上包目录与 `C:\rock5t\gpu\tools\` | 只动驱动库、表和 Vulkan 目录 |
| 不重启 | 只打印重启命令 |
| 不改显示路径 | 脚本不涉及显示路径切换 |

### 并发与加锁

- 卸载前设备不能运行在本项目的驱动上；`gpudiag power off` 与 pnputil 都是同步命令。

## 与常驻安装的区别

| 项目 | 首次安装 | 常驻安装 |
|---|---|---|
| 入口 | `install-gpu.ps1` | `install-resident.ps1` |
| ACPI 表 | 放入；已有不同的表时备份并停下 | 没有表时不放，只输出警告；表与包不同且 GPU 内核驱动核对通过时，备份旧表后换表，以 3010 结束 |
| 装的组件 | 一个驱动变体，可选 Vulkan ICD | GPU 内核驱动、D3D 用户态驱动注册与拒绝名单、两个开关、停用旧显示设备、虚拟显示器 |
| 跳过判断 | 不按组件判断，整包重装 | 版本和关键文件哈希与包相同时跳过该组件 |
| 回退 | 核对失败时回退到 `-RollbackPackage` | 对旧版本包运行同一个命令 |
| 退出码 | 0、3010、1 | 0、3010、1 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 表另有表头核对 | 表放错或损坏时设备根本不出现，装后核对看不到原因 | 只比文件哈希 | `Get-AcpiHeader` |
| 装后核对失败即回退到留档 KMDF 包 | 全新系统上装完不显示时，至少要回到能显示的状态 | 报错后停在新驱动上 | `Invoke-Rollback` |
| Vulkan 不计入装后核对，也不改退出码 | Vulkan 是可选件，装不上不影响桌面 | 装不上就判整个装包失败 | 结果处理 |
| 只计算变体另写 OpenCL 的两把全局键 | 它不在显示类，OpenCL 加载器按适配器找不到它 | 让加载器按适配器枚举 | `Open-KhronosKey`、`Remove-OpenClKhronos` 的调用 |
| 卸载不删开关与日志 | 开关与日志留着才能查装包过程 | 卸干净 | `tools/uninstall-gpu.ps1` 的"不做什么" |
| 卸表是移走而不是删除 | 同卷改名保留 NTFS 权限，留证据 | 直接删表 | `tools/uninstall-gpu.ps1` |
