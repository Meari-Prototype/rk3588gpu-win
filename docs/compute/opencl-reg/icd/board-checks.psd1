# OpenCL ICD 注册的开发板判据。格式与键见 tools\ci\lib\board-checks.ps1 的文件头，由 tools\ci\board-run.ps1 读取。
# 判据的文字说明、期望值与出处写在同目录 testing.md 的“开发板判据”一节；其它文档引用写 'CMP-REG-ICD:variant-switch'。
# variant-switch 是 testing.md“开发板测试”第 6～9 步的收尾那一段：装只计算变体、整板重启（设备类 Display -> ComputeAccelerator
#   在开机时才生效）、切回普通变体、再整板重启，核对只计算变体写下的两把 Khronos 键与 C:\rock5t\gpu\opencl\ 都撤掉，
#   并且没有留下“既没有值也没有子键”的上级键。
#   两次整板重启是切变体的必经步骤（设备类只在开机时切换）。
#   期间桌面由系统的基本显示输出（只计算变体不在显示类），不是本切片画的：Visible 为 none。
#   注入点只有一件事：运行包里现成的两个安装入口 install-gpu.ps1 -Variant mcdm 与 install-resident.ps1
#   （后者以 -Variant wddm -DriverOnly 调 install-gpu.ps1，删键与逐级删空键都在它的第 4c 段）。opencl\ 三个探针随包走。
#   两把 Vendors 键里的值删掉后，键里没有别的值也没有子键时连键删除；板上有别的厂商的值时只删我们的值、键留着并写出原因
#   （tools\install-gpu.ps1 的 Remove-OpenClKhronos）。因此本片判“我们的值不在”与“没有留下空键”，不判两把键一定不在：
#   键留着但装了别的厂商的 ICD 是正确行为，读数里记下键的去留。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-REG-ICD'
  Title   = 'The compute-only variant and back: the two Khronos Vendors keys and the opencl directory lose this project''s values and no empty parent key is left behind'
  Minutes = 12
  Visible = 'none'
  # 两个安装入口都在 tools\（出包时拷到包根）。按改动选判据文件时看这两份。
  Paths   = @('tools/install-gpu.ps1', 'tools/install-resident.ps1')
  Slices  = @(
    @{
      Name    = 'variant-switch'
      Minutes = 12
      Seconds = 1500
      Why     = 'subject under test: the switch between the two variants is what this slice follows, and the device class only changes at boot, so it reboots the board twice (install-gpu.ps1 -Variant mcdm, reboot, install-resident.ps1, reboot). The budget adds the measured parts: two whole-board reboots at about 150 s each (about 60 s to come back and 63 s to pull the kernel log, measured in INS-SET-UNINS full on 30.0.1208.1934), install-resident.ps1 at 142 s to 184 s (same run), the mcdm install and the two registry, device and probe reads at most 300 s; 1500 s.'
      # 两次装包都以控制台用户的计划任务运行，与常驻安装（install-resident.ps1）平时的做法相同：切换设备类会重建显示适配器，
      # 不在会话 1 里做会把桌面留在基本显示上。只计算变体是包的 mcdm\ 部分，探针在包根 opencl\：两个部分缺一即本片不运行。
      Parts   = @('opencl', 'mcdm')
      Needs   = @(
        @{ Fact = 'session.console'; Equals = 'yes'; Text = 'a logged-on console session (both installs run as the console user''s task, as the resident install does)' }
      )
      # 前提：GPU 设备正常、包里两个入口与 mcdm\、opencl\clprobe-arm64.exe 都在。不满足时不重启开发板，只判本片 INVALID。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu'; Action = 'pnp-check' }
          @{ Name = 'pkg'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
             Args = @('-NoProfile', '-Command', 'foreach ($f in ''install-gpu.ps1'', ''install-resident.ps1'') { ''CL-PRE '' + $f + ''='' + (Test-Path -LiteralPath (Join-Path ''{pkg}'' $f)) }; ''CL-PRE mcdm='' + (Test-Path -LiteralPath (Join-Path ''{pkg}'' ''mcdm'')); ''CL-PRE probe='' + (Test-Path -LiteralPath (Join-Path ''{pkg}'' ''opencl\clprobe-arm64.exe''))') }
        )
        Checks = @(
          @{ Id = 'gpu'; From = 'gpu'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'pkg.gpu'; From = 'pkg'; Kind = 'match'; Pattern = '^CL-PRE install-gpu\.ps1=True$' }
          @{ Id = 'pkg.resident'; From = 'pkg'; Kind = 'match'; Pattern = '^CL-PRE install-resident\.ps1=True$' }
          @{ Id = 'pkg.mcdm'; From = 'pkg'; Kind = 'match'; Pattern = '^CL-PRE mcdm=True$' }
          @{ Id = 'pkg.probe'; From = 'pkg'; Kind = 'match'; Pattern = '^CL-PRE probe=True$' }
        )
      }
      Steps   = @(
        # 第 6 步：装只计算变体。包里 wddm\ 的四件拷到 C:\rock5t\gpu\opencl\、写两把 Khronos 键（各一个 REG_DWORD 0），
        # 设备类 Display -> ComputeAccelerator 在重启后生效，所以这一步以 3010 结束（testing.md 第 6 步的读数）。
        @{ Name = 'mcdm'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 600
           Args = @('-NoProfile', '-File', '{pkg}\install-gpu.ps1', '-Variant', 'mcdm', '-PackageDir', '{pkg}') }
        # 第 7 步：整板重启，让新变体的设备类生效。
        @{ Name = 'boot1'; Action = 'reboot'; TimeoutSec = 420 }
        # 第 8 步的读数（只读）：两把键各一个值、目录四件、设备已在 ComputeAccelerator 类。
        # 有这些，第 9 步的删除才有可删的东西；这一步不过说明装只计算变体本身没做到，后一步的结论不作数。
        @{ Name = 'onmcdm'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
function Get-KeyState([string]$sub) {
  $p = 'HKLM:\' + $sub
  if (-not (Test-Path -LiteralPath $p)) { return 'absent' }
  $it = Get-Item -LiteralPath $p
  return ('present values=' + @($it.GetValueNames()).Count + ' subkeys=' + (@($it.GetSubKeyNames()) -join ','))
}
foreach ($s in 'SOFTWARE\Khronos\OpenCL\Vendors', 'SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors') {
  'CL-STATE ' + $s + ' ' + (Get-KeyState $s)
  $p = 'HKLM:\' + $s
  # 值名是 DLL 的完整路径（Khronos 加载器的约定，install-gpu.ps1 第 4c 段照写），不是文件名（包 30.26.1214.613 按文件名比，
  # 键里明明有这一项也读成 absent）
  $v = 'C:\rock5t\gpu\opencl\' + $(if ($s -like '*WOW6432Node*') { 'RusticlOpenCL_x86.dll' } else { 'RusticlOpenCL.dll' })
  $ours = (Test-Path -LiteralPath $p) -and (@((Get-Item -LiteralPath $p).GetValueNames()) -contains $v)
  'CL-VALUE ' + $s + ' ' + $(if ($ours) { 'present' } else { 'absent' })
}
$dir = 'C:\rock5t\gpu\opencl'
if (Test-Path -LiteralPath $dir) { 'CL-DIR ' + $dir + ' present files=' + @(Get-ChildItem -LiteralPath $dir -File).Count }
else { 'CL-DIR ' + $dir + ' absent' }
$d = Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0' -ErrorAction SilentlyContinue
'CL-DEV ACPI\RKCP3005\0 class=' + $(if ($d) { $d.Class } else { 'absent' }) + ' status=' + $(if ($d) { $d.Status } else { 'absent' }) + ' problem=' + $(if ($d) { [int]$d.ConfigManagerErrorCode } else { 'absent' })
'@) }
        # 第 9 步：装回普通变体。常驻安装以 -Variant wddm -DriverOnly -NoRollback -NoRestart 调 install-gpu.ps1，它的第 4c 段
        # 删两把键的值与目录，键空了连键删，再逐级删同样为空的 Khronos\OpenCL 与 Khronos 两级（每级一行 removed empty，
        # 遇到还有别的条目的那一级写一行 kept: 并停下）；设备类 ComputeAccelerator -> Display 同样在重启后生效，也是 3010。
        @{ Name = 'wddm'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900
           Args = @('-NoProfile', '-File', '{pkg}\install-resident.ps1', '-PackageDir', '{pkg}') }
        # 第 9 步的后半：再整板重启，回到 Display 类。
        @{ Name = 'boot2'; Action = 'reboot'; TimeoutSec = 420 }
        # 重启之后逐级读六把键（两把 Vendors、两把 OpenCL、两把 Khronos）与目录、设备类。既没有值也没有子键的那一级
        # 另打一行 CL-STATE-EMPTY：这一行是“为空的上级键没有删掉”的唯一判据，与本项目的那两个值在不在无关。
        @{ Name = 'after'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
           Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
function Get-KeyState([string]$sub) {
  $p = 'HKLM:\' + $sub
  if (-not (Test-Path -LiteralPath $p)) { return 'absent' }
  $it = Get-Item -LiteralPath $p
  return ('present values=' + @($it.GetValueNames()).Count + ' subkeys=' + (@($it.GetSubKeyNames()) -join ','))
}
foreach ($s in 'SOFTWARE\Khronos\OpenCL\Vendors', 'SOFTWARE\Khronos\OpenCL', 'SOFTWARE\Khronos',
                 'SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors', 'SOFTWARE\WOW6432Node\Khronos\OpenCL', 'SOFTWARE\WOW6432Node\Khronos') {
  $st = Get-KeyState $s
  'CL-STATE ' + $s + ' ' + $st
  if ($st -eq 'present values=0 subkeys=') { 'CL-STATE-EMPTY ' + $s }
}
foreach ($s in 'SOFTWARE\Khronos\OpenCL\Vendors', 'SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors') {
  $p = 'HKLM:\' + $s
  # 值名是 DLL 的完整路径（Khronos 加载器的约定，install-gpu.ps1 第 4c 段照写），不是文件名（包 30.26.1214.613 按文件名比，
  # 键里明明有这一项也读成 absent）
  $v = 'C:\rock5t\gpu\opencl\' + $(if ($s -like '*WOW6432Node*') { 'RusticlOpenCL_x86.dll' } else { 'RusticlOpenCL.dll' })
  $ours = (Test-Path -LiteralPath $p) -and (@((Get-Item -LiteralPath $p).GetValueNames()) -contains $v)
  'CL-VALUE ' + $s + ' ' + $(if ($ours) { 'present' } else { 'absent' })
}
$dir = 'C:\rock5t\gpu\opencl'
if (Test-Path -LiteralPath $dir) { 'CL-DIR ' + $dir + ' present files=' + @(Get-ChildItem -LiteralPath $dir -File).Count }
else { 'CL-DIR ' + $dir + ' absent' }
$d = Get-PnpDevice -InstanceId 'ACPI\RKCP3005\0' -ErrorAction SilentlyContinue
'CL-DEV ACPI\RKCP3005\0 class=' + $(if ($d) { $d.Class } else { 'absent' }) + ' status=' + $(if ($d) { $d.Status } else { 'absent' }) + ' problem=' + $(if ($d) { [int]$d.ConfigManagerErrorCode } else { 'absent' })
'@) }
        # 第 9 步末句：经系统加载器再跑一次 ARM64 探针，仍只有一个 rusticl 平台（同一个 DLL 按两个路径注册会被算成两个）。
        @{ Name = 'probe'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 300
           Args = @('-NoProfile', '-Command', '$o = @(& ''{pkg}\opencl\clprobe-arm64.exe'' -loader 2>&1 | ForEach-Object { [string]$_ }); $code = $LASTEXITCODE; $o; ''CL-PLATFORM rusticl count='' + @($o | Where-Object { $_ -match ''^platform\[\d+\] name=rusticl$'' }).Count; exit $code') }
        # 装回普通变体会按 INF 重建适配器软件键，INF 不写四个视频专利开关（公开包缺省关）；测试板装包后由管理员
        # 把这四项写成 1，这里照样补回。不补时本片之后的视频切片前提不过
        # （包 30.26.1214.613 之后 VID-VKV-DEC:cts-video、VID-VKV-ENC:cts-encode 读到 absent，判 INVALID）。
        @{ Name = 'patent'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
           Args = @('-NoProfile', '-Command', '$k = ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction Stop).Data; $set = @(); foreach ($n in ''VideoDecodeH264'', ''VideoDecodeHevc'', ''VideoEncodeH264'', ''VideoEncodeHevc'') { if ($null -eq (Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue)) { New-ItemProperty -LiteralPath $k -Name $n -PropertyType DWord -Value 1 -Force -ErrorAction Stop | Out-Null; $set += $n } }; ''PATENT-SW set='' + ($set -join '','')') }
      )
      Checks  = @(
        # ---- 第 6 步：装只计算变体 ----
        @{ Id = 'mcdm.result'; From = 'mcdm'; Kind = 'match'; Pattern = '^RESULT: (OK$|REBOOT PENDING \(exit 3010\))' }
        @{ Id = 'mcdm.exit'; From = 'mcdm'; Kind = 'match'; Pattern = '^exit=(0|3010)$' }
        # 四件拷齐、两把键各一个 REG_DWORD 0 的汇总行；键或文件有问题时这行写成 3/4、1/2 之类，WARN 行另行记录。
        @{ Id = 'mcdm.khronos'; From = 'mcdm'; Kind = 'match'; Count = 1; Pattern = '^opencl khronos: 4/4 file\(s\) in C:\\rock5t\\gpu\\opencl, 2/2 value\(s\) ok$' }
        @{ Id = 'mcdm.switch'; From = 'mcdm'; Kind = 'match'; Pattern = 'device class Display -> ComputeAccelerator \(status .*\) takes effect after a reboot' }
        @{ Id = 'mcdm.warn'; From = 'mcdm'; Kind = 'info'; Pattern = '^\s*WARN' }
        # ---- 第 7 步之后：只计算变体这一趟的读数 ----
        @{ Id = 'onmcdm.value64'; From = 'onmcdm'; Kind = 'match'; Pattern = '^CL-VALUE SOFTWARE\\Khronos\\OpenCL\\Vendors present$' }
        @{ Id = 'onmcdm.value32'; From = 'onmcdm'; Kind = 'match'; Pattern = '^CL-VALUE SOFTWARE\\WOW6432Node\\Khronos\\OpenCL\\Vendors present$' }
        @{ Id = 'onmcdm.dir'; From = 'onmcdm'; Kind = 'match'; Pattern = '^CL-DIR C:\\rock5t\\gpu\\opencl present files=4$' }
        @{ Id = 'onmcdm.class'; From = 'onmcdm'; Kind = 'match'; Pattern = '^CL-DEV ACPI\\RKCP3005\\0 class=ComputeAccelerator status=OK problem=0$' }
        @{ Id = 'onmcdm.state'; From = 'onmcdm'; Kind = 'info'; Pattern = '^CL-STATE ' }
        # ---- 第 9 步：切回普通变体 ----
        @{ Id = 'wddm.result'; From = 'wddm'; Kind = 'match'; Pattern = '^RESULT: (OK$|REBOOT PENDING \(exit 3010\))' }
        @{ Id = 'wddm.exit'; From = 'wddm'; Kind = 'match'; Pattern = '^exit=(0|3010)$' }
        # 装了驱动、类切回 Display 但还没重启：常驻安装的 kmd 行写类切换的原因（tools\install-resident.ps1 的 Get-ResidentSwitchNote）。
        @{ Id = 'wddm.kmd'; From = 'wddm'; Kind = 'match'; Pattern = '^\s+kmd +installed [\d.]+, REBOOT PENDING \(device class ComputeAccelerator -> Display\)$' }
        # kmd 行的原文与 WARN 行只记录：上一条不过时从这里看是哪一种 3010 或哪个组件出了问题。
        @{ Id = 'wddm.kmdinfo'; From = 'wddm'; Kind = 'info'; Pattern = '^\s+kmd +' }
        @{ Id = 'wddm.warn'; From = 'wddm'; Kind = 'info'; Pattern = '^\s*WARN' }
        # 第 4c 段逐级删除的原文（子进程的输出以 '  | ' 前缀转出）：两把 Vendors 键、两把 OpenCL 键各一行，目录一行。
        @{ Id = 'wddm.vendors64'; From = 'wddm'; Kind = 'match'; Pattern = '\| +removed empty HKLM\\SOFTWARE\\Khronos\\OpenCL\\Vendors \(no other value or subkey left\)$' }
        @{ Id = 'wddm.vendors32'; From = 'wddm'; Kind = 'match'; Pattern = '\| +removed empty HKLM\\SOFTWARE\\WOW6432Node\\Khronos\\OpenCL\\Vendors \(no other value or subkey left\)$' }
        @{ Id = 'wddm.opencl64'; From = 'wddm'; Kind = 'match'; Pattern = '\| +removed empty HKLM\\SOFTWARE\\Khronos\\OpenCL \(no other value or subkey left\)$' }
        @{ Id = 'wddm.opencl32'; From = 'wddm'; Kind = 'match'; Pattern = '\| +removed empty HKLM\\SOFTWARE\\WOW6432Node\\Khronos\\OpenCL \(no other value or subkey left\)$' }
        @{ Id = 'wddm.dir'; From = 'wddm'; Kind = 'match'; Pattern = '\| +removed empty C:\\rock5t\\gpu\\opencl$' }
        # Khronos 这一级有两种正确结果：没有别的条目时连键删掉，还有别的子键（例如 Khronos\Vulkan，本项目的 Vulkan ICD 就写在那里）
        # 时留着并写原因。两种都记成一行 INFO，按 after 一步的读数判“没有留下空的 Khronos”。
        @{ Id = 'wddm.khronos'; From = 'wddm'; Kind = 'info'; Pattern = '\| +(removed empty HKLM\\SOFTWARE\\(WOW6432Node\\)?Khronos \(|HKLM\\SOFTWARE\\(WOW6432Node\\)?Khronos kept: )' }
        # ---- 第 9 步之后：再整板重启之后的读数 ----
        # 本项目写进两把键的值不在了（键本身可留、留给别的厂商的 ICD）。
        @{ Id = 'after.value64'; From = 'after'; Kind = 'match'; Pattern = '^CL-VALUE SOFTWARE\\Khronos\\OpenCL\\Vendors absent$' }
        @{ Id = 'after.value32'; From = 'after'; Kind = 'match'; Pattern = '^CL-VALUE SOFTWARE\\WOW6432Node\\Khronos\\OpenCL\\Vendors absent$' }
        # 逐级删除：六把键里没有一把留下“既没有值也没有子键”的空键。
        @{ Id = 'after.empty'; From = 'after'; Kind = 'absent'; Pattern = '^CL-STATE-EMPTY ' }
        @{ Id = 'after.dir'; From = 'after'; Kind = 'match'; Pattern = '^CL-DIR C:\\rock5t\\gpu\\opencl absent$' }
        @{ Id = 'after.class'; From = 'after'; Kind = 'match'; Pattern = '^CL-DEV ACPI\\RKCP3005\\0 class=Display status=OK problem=0$' }
        # 每把键去留与剩下的条目只记录：键留着但装了别的厂商的 ICD 是正确行为（第 4c 段写出原因）。
        @{ Id = 'after.state'; From = 'after'; Kind = 'info'; Pattern = '^CL-STATE ' }
        # 只剩一个 rusticl 平台；六项（load、platforms、devices、context、build、vecadd）全过。
        @{ Id = 'probe.result'; From = 'probe'; Kind = 'probe-result' }
        @{ Id = 'probe.platform'; From = 'probe'; Kind = 'match'; Pattern = '^CL-PLATFORM rusticl count=1$' }
        # 四个视频专利开关已补回（补写的名字列在行里，已在的不动）。
        @{ Id = 'patent.set'; From = 'patent'; Kind = 'match'; Pattern = '^PATENT-SW set=' }
      )
    }
  )
}
