# ICD 注册的测试

- 文档号：`CMP-REG-ICD`。

本文件写注册值的测试：电脑上验什么、板上按编号步骤判什么、预期结果与验证记录。

## 单元测试

安装脚本离线自测用 AST 取出 `install-gpu.ps1` 与 `uninstall-gpu.ps1` 里的纯函数，直接输入下表各值，不读写真实注册表。

| 被测函数 | 覆盖什么 | 输入 |
|---|---|---|
| `Get-OpenClKhronosPlan` | 两把键的键名与值名、四件的文件名单、两个脚本里的函数逐字相同 | 目录 `C:\rock5t\gpu\opencl`；再换 `D:\gpu\opencl`，看值名跟着目录变 |
| `Get-OpenClKhronosProblem` | 值不在、类型不是 `REG_DWORD`、数据不是 0 三种原因 | 七种：缺值、`REG_SZ`、`REG_MULTI_SZ`、`Unknown`、`None`、`REG_DWORD` 0、`REG_DWORD` 1 |
| `Get-KhronosKeyCleanup` | 删去本项目的值后，键里既没有别的值也没有子键时删键；还有别的厂商的值或子键时只删自己的值、留键，并写出留键的原因；删值没有成功时不动键；两个脚本里的函数逐字相同 | 空键，按空数组、0 长 `string[]`、`$null` 各输入一次（开发板实测：切回普通变体后两把键各剩 0 个值）；只剩默认值（值名为空串）；带一个别的厂商的值；带一个子键；删值失败 |

- 判据：输出里有 `CL-PLAN OK`、`CL-PROBLEM OK` 与 `KEYCLEANUP OK` 各一行，没有 `BAD` 行；`Get-OpenClKhronosPlan` 与 `Get-KhronosKeyCleanup` 在两个脚本里逐字相同。
- 另有静态核对：只计算变体的那一段对 `mcdm` 写键，`wddm` 与 KMDF 变体删键；`uninstall-gpu.ps1` 删这两把值。

## 主机自测

编三份加载器、核对产物，再让自编的 x64 加载器带一份 ICD 运行一次探针。命令、产物目录与核对项见 [reference.md](reference.md)。

结果：末行是 `OPENCL-LOADER: OK <产物目录>`，退出码 0。中间有 `RESULT pass=6 fail=0 exit=0`，平台列表里有 `rusticl`。

## 开发板测试

前提：板上装了普通变体的驱动包，并重启过一次。命令里的 `<版本>` 是板上包目录名。

1. 装包，然后重启一次。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1 -PackageDir C:\rock5t\drivers\rk3588gpu\<版本>
   ```

   结果：退出码 0 或 3010。

2. 运行一轮回归，核对 OpenCL 各步。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Resident -Session1 -GlExpect pass
   ```

   结果：末行 `RESULT: PASS (0 failed step(s))`，OpenCL 轮各步 PASS。这次运行的步骤与判据见 [回归的 OpenCL 轮的测试](../../opencl-testing/apps/testing.md)（`CMP-CTS-APPS`）。脚本文件名里的 `t4b` 是历史名，判据以链接里的测试文档为准。

3. 查系统自带的两份加载器有没有被改动。

   ```
   Get-Item C:\Windows\System32\OpenCL.dll, C:\Windows\SysWOW64\OpenCL.dll |
     Select-Object FullName, Length, @{n='FileVersion';e={$_.VersionInfo.FileVersion}}
   ```

   结果：两份都在。`System32` 那份 169,472 字节，`SysWOW64` 那份 66,560 字节，版本都是 3.0.6.0。

4. 读 GPU 适配器软件键的两个注册值。取法与存档的文件见[回归的 OpenCL 轮](../../opencl-testing/apps/testing.md#步骤与判据)（`CMP-CTS-APPS`）。

   结果：`OpenCLDriverName` 与 `OpenCLDriverNameWow` 都在，类型都是 `REG_MULTI_SZ`。数据各是一条 `%13%` 全路径，文件存在。

5. 让加载器按注册值找平台。

   ```
   C:\rock5t\drivers\rk3588gpu\<版本>\opencl\clprobe-arm64.exe -loader
   ```

   结果：末行 `RESULT pass=6 fail=0 exit=0`。平台恰好一个，名字是 `rusticl`。

6. 切成只计算变体。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-gpu.ps1 -Variant mcdm -PackageDir C:\rock5t\drivers\rk3588gpu\<版本>
   ```

   结果：`C:\rock5t\gpu\opencl\` 有四件。两把 Khronos 键各有一个值，类型 `REG_DWORD`，数据 0。日志有 `opencl khronos: …` 一行，还有 `device class Display -> ComputeAccelerator … takes effect after a reboot` 一行。退出码 3010，脚本不回退到留档包。

   设备类在装包时切换，新类在重启后才生效，重启前设备的问题码 43 是预期现象。脚本此时只核对设备是否已绑定到本包的 INF 与版本，因此这一步不加 `-NoRollback`。

7. 重启开发板进入 Windows，让新变体的设备类生效。

   结果：Windows 重新开机，GPU 设备在 `ComputeAccelerator` 类下。

8. 在只计算变体上运行两个位宽的探针。

   ```
   C:\rock5t\drivers\rk3588gpu\<版本>\opencl\clprobe-arm64.exe -loader
   C:\rock5t\drivers\rk3588gpu\<版本>\opencl\clprobe-x86.exe -loader
   ```

   结果：两次的 `RESULT` 行都是 `fail=0`，平台各恰好一个 `rusticl`。`pass` 的个数未验证。

9. 装回普通变体。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1 -PackageDir C:\rock5t\drivers\rk3588gpu\<版本>
   ```

   结果：两把键不在，`C:\rock5t\gpu\opencl\` 不在。删去本项目的值后键为空时，脚本连键删除，每把键输出一行 `removed empty HKLM\…\OpenCL\Vendors …`；随后逐级删除同样为空的 `…\Khronos\OpenCL` 与 `…\Khronos`，每删一级输出一行 `removed empty HKLM\…`，某一级还有别的值或子键（例如 `Khronos\Vulkan`）时停下，输出一行 `HKLM\… kept: …`。装只计算变体之前两把键的上级都不在时，这一步之后 `HKLM\SOFTWARE\Khronos\OpenCL` 与 `HKLM\SOFTWARE\WOW6432Node\Khronos\OpenCL` 都不在；`Khronos` 一级下没有别的子键时也不在。再运行 `clprobe-arm64.exe -loader`，仍只有一个 `rusticl` 平台。这一条由切片 `CMP-REG-ICD:variant-switch` 判，见下节「开发板判据」。

> 注意：第 3 步判的是"没被改动"。两份的版本或大小变了，说明装包动了系统组件，按失败处理。

> 注意：设备类的切换在下一次开机后才生效。第 9 步只判两把键与那个目录，不判设备类。

## 开发板判据

第 6～9 步的整段是一条切片 `CMP-REG-ICD:variant-switch`（[board-checks.psd1](board-checks.psd1)），一次上板运行完。它整板重启两次（装只计算变体之后、切回普通变体之后），不需要有人在场，但要有会话 1 里登录的桌面：两次装包都以控制台用户的计划任务运行，与 `install-resident.ps1` 平时的做法相同。驱动包要带 `mcdm\` 与 `opencl\` 两个部分。

1. 装只计算变体（同第 6 步）：末行 `RESULT: REBOOT PENDING (exit 3010)`、退出码 3010；汇总行 `opencl khronos: 4/4 file(s) in C:\rock5t\gpu\opencl, 2/2 value(s) ok`；另一行 `device class Display -> ComputeAccelerator (…) takes effect after a reboot`。
2. 第一次重启之后：两把 `Vendors` 键各一个值、`C:\rock5t\gpu\opencl\` 四件、GPU 设备在 `ComputeAccelerator` 类且问题码 0。这一步不过，说明装只计算变体本身没做到，第 4 条的删除没有可删的东西，读数不作数。
3. 装回普通变体（同第 9 步）：末行 `RESULT: REBOOT PENDING (exit 3010)`；汇总的 `kmd` 行写 `installed <版本>, REBOOT PENDING (device class ComputeAccelerator -> Display)`（`install-resident.ps1` 的 `Get-ResidentSwitchNote`，开发板实测装前 `ComputeAccelerator`、装后已是 `Display`、问题码 43、版本与本包相同）。`install-gpu.ps1` 第 4c 段逐级删除的原文以 `  | ` 前缀转出：两把 `Vendors` 键、两把 `Khronos\OpenCL` 各一行 `removed empty HKLM\… (no other value or subkey left)`，目录一行 `removed empty C:\rock5t\gpu\opencl`。`Khronos` 这一级有两种正确结果——没有别的条目时 `removed empty HKLM\SOFTWARE\Khronos (…)`，还有别的子键（例如本项目的 Vulkan ICD 写进去的 `Khronos\Vulkan`）时 `HKLM\SOFTWARE\Khronos kept: kept for other entries (subkey(s): Vulkan)`——两种都只记 INFO。
4. 第二次重启之后（"逐级删除为空的上级键"那一条判在这里）：
   - 两把 `Vendors` 键里本项目写的两个值都不在。键本身留着但装了别的厂商的 ICD 是正确行为（第 4c 段只删自己的值并写出原因），读数里记下每把键的去留与剩下的条目。
   - 六把键（两把 `Vendors`、两把 `Khronos\OpenCL`、两把 `Khronos`）里没有一把留下"既没有值也没有子键"的空键。这条判据与别的厂商有没有在 `Khronos` 下写条目无关。
   - `C:\rock5t\gpu\opencl\` 不在；GPU 设备回到 `Display` 类、状态 `OK`、问题码 0。
   - `clprobe-arm64.exe -loader` 仍只有一个 `rusticl` 平台，`RESULT pass=6 fail=0 exit=0`（六项是 `clprobe.c` 的 load、platforms、devices、context、build、vecadd）。

- 期望值的出处：第 1、3 条的退出码与行文是 `tools\install-gpu.ps1` 第 4c 段（`Remove-OpenClKhronos`、`Remove-EmptyKhronosParents`）与 `tools\install-resident.ps1` 的 `Write-Results`、`Get-ResidentSwitchNote`；第 4 条的注册表、目录与设备状态是下面「验证记录」一表的开发板读数；一个平台与六项见 [x64 与 x86 的测试](../multi-arch/testing.md) 与[回归的 OpenCL 轮](../../opencl-testing/apps/testing.md)。
- 时长预算 1500 秒：两次整板重启各约 150 秒（回来约 60 秒、取内核日志约 63 秒，见 `INS-SET-UNINS` 的 `full` 一片的实测）、`install-resident.ps1` 142～184 秒（同一次实测）、装只计算变体与两次读数最多 300 秒。

## 预期结果

| 步骤 | 预期 | 状态 |
|---|---|---|
| 1 | 装包退出码 0 或 3010 | 通过 |
| 2 | 末行 `RESULT: PASS (0 failed step(s))`，OpenCL 轮各步 PASS | 通过 |
| 3 | 两份加载器都在，版本 3.0.6.0，169,472 与 66,560 字节 | 通过 |
| 4 | 两个值都在，`REG_MULTI_SZ`，路径在 `%13%` 且文件存在 | 通过 |
| 5 | `RESULT pass=6 fail=0 exit=0`，平台一个 `rusticl` | 通过 |
| 6 | 退出码 3010、有 `device class Display -> ComputeAccelerator … takes effect after a reboot` 一行、不回退；目录四件、两把键各一个 `REG_DWORD` 0 | 通过 |
| 7 | 开机后 GPU 设备在 `ComputeAccelerator` 类下 | 通过 |
| 8 | 两次 `fail=0`，平台各一个 | 通过 |
| 9 | 两把键与目录都不在（删去值后键为空时连键删除，再逐级删除为空的上级键），仍只有一个平台 | 部分通过：值、目录与两把 `Vendors` 键已删除，仍只有一个平台；逐级删除为空的上级键未验证（由切片 `CMP-REG-ICD:variant-switch` 判，见上节「开发板判据」） |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.1244 | 普通变体第 1～5 步通过：装包 `RESULT: OK`；回归 0 失败，OpenCL 轮 5 步通过；两份系统加载器没被改动；两个注册值是多字符串，指向 DriverStore 里存在的文件；三个架构 `clprobe -loader` 都是 6/6。只计算变体第 6～9 步没做。 |
| 2026-11-01 | 0.0.1101.755 | 只计算变体第 6～8 步通过：目录四件、两把键各一个 `REG_DWORD` 0；重启后设备在 `ComputeAccelerator` 类、状态 OK；`clprobe-arm64` 与 `clprobe-x86` 的 `-loader` 都是 6/6，各一个 `rusticl` 平台。第 9 步部分通过：两把键的值与目录都删了，键本身留着（装前不存在）；重启后回到 `Display` 类，桌面正常，仍只有一个平台。两次切换装包脚本都在重启前判 `RESULT: FAILED`（设备类现场切换后问题码 43）；第 6 步加了 `-NoRollback`，没有退回老包。 |
| 2026-11-01 | 0.0.1101.1612 | 第 6～9 步通过。第 6 步不加 `-NoRollback`：退出码 3010，有重启后生效的一行，没有退回老包；重启后设备在 `ComputeAccelerator` 类、状态 OK，两把键各一个 `REG_DWORD` 0，ARM64 与 x86 `clprobe -loader` 都是 6/6。第 9 步：切回普通变体退出码 3010，两把键连键删除；重启后回到 `Display` 类，桌面正常，两个位宽仍 6/6。 |
