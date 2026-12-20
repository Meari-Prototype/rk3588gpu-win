# 首次安装的测试

本文件写单元测试覆盖什么、开发板上怎么验（首次安装与形态互换），以及验证记录。运行入口见 [README.md](README.md)。

- 文档号：`INS-SET-FIRST`。

## 离线校验规则

`install-gpu.ps1` 与形态互换相关的纯函数与静态校验要点（可在电脑上结合 `-VerifyOnly` 对假包离线核对）：

| 组名 | 覆盖内容 |
|---|---|
| 假包核包 | 用最小 SSDT 造出的假包运行 `-VerifyOnly`。判据：末行 `VerifyOnly: package OK`；带 `vulkan\` 时多打 Vulkan 的核对行 |
| 变体取值 | 运行 `-Variant disp -VerifyOnly`。判据：退出码 1，`ValidateSet` 报错，`disp` 变体已退役 |
| 件式识别 | 单件式、三件式、四件式假包各运行一次 `-VerifyOnly`。判据：打印的件式与包内文件一致；缺 `rk3588gpu_umd_x64.dll` 或 `rk3588gpu_umd_x86.dll` 时退出码 1，提示该文件不在 `SHA256SUMS` 里 |
| 换表开关 | `-SsdtReplace` 不带 `-SsdtOnly`。判据：退出码 1，打印 `-SsdtReplace needs -SsdtOnly` |
| 表头 | 新表与旧表输入 `Get-AcpiHeader`。判据：两张表都是 `SSDT` / `RKCP` / `RKGPU`、校验和正确 |
| 静态检查 | 脚本参数块里有 `-NoKhronos`；`ValidateSet` 只有 `wddm`、`mcdm`；`uninstall-gpu.ps1` 没有 `$Variant` |
| 形态互换的装后判定 | 用 AST 取出 `install-gpu.ps1` 的 `Get-ClassSwitchDecision`，输入装前类、目标类、装后状态、问题码、INF 与版本。判据：`Display` 与 `ComputeAccelerator` 互换、且 INF 与版本都是本包时判为要重启，问题码 43 不判失败；INF 或版本不是本包、设备不在时判为失败；类相同、装前类未知、装前是 `System` 类时交回常规核对；输出 `CLASSSWITCH OK` |
| 形态互换判定的顺序 | 静态核对 `install-gpu.ps1` 的装后核对。判据：形态互换的判定排在 `-NoRestart` 与"驱动这一步要求重启"两条分支之前 |
| 常驻入口的类切换行 | 用 AST 取出 `install-resident.ps1` 的 `Get-ResidentSwitchNote`。判据：装前 `ComputeAccelerator`、装后 `Display`、版本是本包、`install-gpu.ps1` 返回 3010 时，`kmd` 行写 `REBOOT PENDING (device class ComputeAccelerator -> Display)`；装前已是 `Display`、版本不符、装后还不是 `Display`、`install-gpu.ps1` 没有返回 3010 时不写类切换；输出 `RESIDENTSWITCH OK` |
| Khronos 空键清理 | 用 AST 取出 `Get-KhronosKeyCleanup`，核对 `install-gpu.ps1` 与 `uninstall-gpu.ps1` 里的两份逐字相同。判据：删去本项目的值后键为空时删键，还有别的值或子键时留键；输出 `KEYCLEANUP OK`。输入与判据的全文见[ICD 注册的测试](../../../compute/opencl-reg/icd/testing.md)（`CMP-REG-ICD`） | 同上 |

- 形态互换用例的输入取开发板实测值：`Display`→`ComputeAccelerator` 装包后 `status Error`、问题码 43、类 `ComputeAccelerator`，INF `oem86.inf` 与版本是本包；`ComputeAccelerator`→`Display` 装包后 `status Error`、问题码 43、类 `Display`，INF `oem87.inf` 与版本是本包。
- 判定顺序的原因：常驻入口用 `-DriverOnly -NoRestart` 调用 `install-gpu.ps1`。当形态互换的判定排在 `-NoRestart` 分支之后时，常驻入口切回普通变体会按设备状态判为失败。因此判定排在两条分支之前，常驻入口同样得到 3010。
- 三组纯函数用例（形态互换的装后判定、常驻入口的类切换行、Khronos 空键清理）的输出都没有 `BAD` 行。
- 真实放表、签名验证与设备绑定要管理员与驱动库，电脑上不测；这三项在开发板上按下面的步骤验。

## 开发板测试

### 首次安装

1. 把驱动包复制到 `C:\rock5t\drivers\rk3588gpu\<版本>\`，在包目录里运行 `pwsh -NoProfile -File .\install-gpu.ps1 -VerifyOnly`。

   结果：末行 `VerifyOnly: package OK; nothing installed`。

2. 运行 `pwsh -NoProfile -File .\install-gpu.ps1`。

   结果：末行 `RESULT: OK`，打印 `REBOOT REQUIRED`；设备此时还不出现。

3. 重启开发板进入 Windows。

   结果：设备 `ACPI\RKCP3005\0` 出现。

4. 用同一个包再运行一次第 2 步。

   结果：末行 `RESULT: OK`，日志里有 `post-install checks: all passed`；退出码是 3010 时重启后再运行一次。

5. 要长期 GPU 显示时运行 `install-resident.ps1`，判据见[常驻安装与升级的测试](../resident/testing.md)。

### 形态互换

前提：板上装了普通变体（`Display` 类）的驱动包，并重启过一次。命令里的 `<版本>` 是板上包目录名。

1. 切成只计算变体，不加 `-NoRollback`。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-gpu.ps1 -Variant mcdm -PackageDir C:\rock5t\drivers\rk3588gpu\<版本>
   ```

   结果：退出码 3010，日志有 `device class Display -> ComputeAccelerator … takes effect after a reboot` 一行，脚本不回退到留档包。OpenCL 注册的结果见[ICD 注册的测试](../../../compute/opencl-reg/icd/testing.md)（`CMP-REG-ICD`）第 6 步。

2. 重启开发板进入 Windows，让新类生效。

   结果：Windows 重新开机，GPU 设备在 `ComputeAccelerator` 类，状态 OK。再运行 `clprobe-arm64.exe -loader` 与 `clprobe-x86.exe -loader`，各有一个 `rusticl` 平台。

3. 切回普通变体。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1 -PackageDir C:\rock5t\drivers\rk3588gpu\<版本>
   ```

   结果：`kmd` 行是 `installed <版本>, REBOOT PENDING (device class ComputeAccelerator -> Display)`，`vmon` 行有结果，`DisableAutoAcpiPostDeivce` 为 0。末行 `RESULT: REBOOT PENDING (exit 3010)`，退出码 3010。两把 Khronos 键都不在，判据见[ICD 注册的测试](../../../compute/opencl-reg/icd/testing.md)（`CMP-REG-ICD`）第 9 步。

4. 重启开发板进入 Windows。

   结果：GPU 设备在 `Display` 类，状态 OK，桌面正常。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | `0.0.1025.1552` | 装包 `RESULT: OK`；设备 `ACPI\RKCP3005\0` 状态正常 |
| 2026-10-27 | `0.0.1027.1150` | 首次安装换表以 3010 结束，重启后 `RESULT: OK` |
| 2026-11-01 | `0.0.1101.755` | 形态互换两个方向装包后设备都是问题码 43，当时的装包脚本判 `RESULT: FAILED`；重启后两个方向设备都正常，只计算变体的 OpenCL 注册正确 |
| 2026-11-01 | `0.0.1101.1612` | 形态互换两个方向装包都以 3010 结束、没有回退；重启后两个方向设备都正常，`clprobe -loader` 两个位宽都是 6/6；同版本重新运行跳过内核驱动；只计算变体下屏幕停在开机画面 |

- 限制：全新系统的完整顺序没有在开发板上走过。
- 限制：形态互换按"设备已绑定到本包"以 3010 结束的判定未经开发板验证。
