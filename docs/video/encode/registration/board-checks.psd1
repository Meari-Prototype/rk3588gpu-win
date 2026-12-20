# MFT 注册的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板判据”与“判据汇总”两节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENC-REG'
  Title   = 'Encoder MFT registration in a package built with the hardware encoder MFT: adapter software key values, and enumeration and activation in the ARM64, x64 and x86 processes'
  Minutes = 2
  # 只读注册表与运行枚举探针（激活后立即关闭，不编码），不出画面。
  Visible = 'none'
  # 改动到模块的对应：同目录 README.md“代码位置”的三个文件，加上读写这两份注册值的枚举探针。
  Paths   = @(
    'mesa/tests/hmftprobe/hmftreg.h'
    'mesa/tests/hmftprobe/hmftprobe.c'
    'driver/rk3588gpu-hmft-addreg.inf'
    'driver/rk3588gpu.inf'
    'umdfwd/mftshim.c'
  )
  Slices  = @(
    # hmft-reg：testing.md“开发板判据”第 1～4 步与第 6 步，在带硬件编码 MFT 的驱动包上从缺省状态验证（不写开关、不重启）。
    # 前提（Preflight）：板上实装包的 build-info.txt 有 hmft addreg 一行（包由 tools\build.ps1 -WithHmft 出；不带时
    # 本切片判 INVALID，不是注册的错）。前提读的是包的记录，不读被测的注册表。
    # 1. reg（只读）：按 GPU 设备的 DEVPKEY_Device_Driver 取适配器软件键 <A>；两个变换键各一行（友好名、InputTypes、
    #    OutputTypes、Attributes 的字节数与 MFTFlags），编码器类别键下各一项；四个 CLSID 的 InprocServer32 与
    #    ThreadingModel，路径指向的文件在不在；<A>\WOW6432Node 与 <A>\WOW6432Node\MediaFoundation 不在；系统的
    #    HardwareMFT 键下没有指向本驱动的值（值的个数只记录）；第 6 步记下实装包的版本。
    # 2. list：三个进程宽度各跑一次 hmftprobe list -activate（包里的探针）。探针输出之后由同一步把枚举逐组汇总成
    #    OURS-ENUM 行：每次枚举（函数、标志、适配器）一行，写这一组里本驱动两个 MFT 各出现几次、激活失败几次，以及
    #    这个适配器是本驱动的（描述以 RK3588 开头）、Microsoft Basic Render Driver 还是系统范围（MFTEnumEx）。
    #    判据：MFTEnumEx 的 0x4 与 0x44 两组各列出两个且激活成功（三个进程宽度都判）；ARM64 与 x64 另判 0xC4 一组
    #    不列出、本驱动每个适配器的 MFTEnum2 两组都列出两个且激活成功、Basic Render Driver 上一个也不列出（第 2、3 步）；
    #    x86 的这几行只记录（第 4 步只写了 MFTEnumEx 两组）。厂商号、优先级与标志按注册值另判一行。
    # 换回不带 MFT 的驱动包之后键被删去（第 5 步，验的是 DelReg）要换包，不在本切片。
    @{
      Name      = 'hmft-reg'
      Seconds   = 60
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'package'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command', '$b = ''{pkg}\build-info.txt''; if (-not (Test-Path -LiteralPath $b)) { ''HMFTPKG missing '' + $b; return }; $l = @(Get-Content -LiteralPath $b | Where-Object { $_ -match ''^hmft addreg '' }); if ($l.Count) { ''HMFTPKG addreg=present'' } else { ''HMFTPKG addreg=absent (no line starts with hmft addreg: built without -WithHmft, or the build-info was written by an older tools\pkg\build.ps1 that joined these lines into one)'' }') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'hmft-package'; From = 'package'; Kind = 'match'; Pattern = '^HMFTPKG addreg=present$' }
        )
      }
      Steps     = @(
        @{ Name = 'reg'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$gpu = 'ACPI\RKCP3005\0'
$drv = (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data
if (-not $drv) { 'REG nokey: DEVPKEY_Device_Driver of ' + $gpu; exit 1 }
$k = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\' + $drv
'REG classkey ' + $drv
$codecs = @(
  @{ N = 'h264'; T = '8994db7c-288a-4c62-a136-a3c3c2a208a8'; C = '{8994DB7C-288A-4C62-A136-A3C3C2A208A8}' }
  @{ N = 'hevc'; T = 'e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5'; C = '{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}' }
)
function Get-Len($v) { if ($null -eq $v) { return 'absent' }; return [string]@($v).Count }
foreach ($c in $codecs) {
  $t = Get-Item -LiteralPath (Join-Path $k ('MediaFoundation\Transforms\' + $c.T)) -ErrorAction SilentlyContinue
  if ($null -eq $t) { 'REG transform ' + $c.N + ' = absent' } else {
    'REG transform ' + $c.N + ' = ' + $t.GetValue('')
    $fl = $t.GetValue('MFTFlags', $null)
    'REG values ' + $c.N + ' inputtypes=' + (Get-Len $t.GetValue('InputTypes', $null)) + ' outputtypes=' + (Get-Len $t.GetValue('OutputTypes', $null)) + ' attributes=' + (Get-Len $t.GetValue('Attributes', $null)) + ' mftflags=' + $(if ($null -eq $fl) { 'absent' } else { '0x{0:X}' -f [uint32]$fl })
  }
  $cat = Join-Path $k ('MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\' + $c.T)
  'REG category ' + $c.N + ' = ' + $(if (Test-Path -LiteralPath $cat) { 'present' } else { 'absent' })
  foreach ($w in @(@{ W = 'x64'; P = 'Classes\CLSID\' }, @{ W = 'x86'; P = 'Classes\WOW6432Node\CLSID\' })) {
    $i = Get-Item -LiteralPath (Join-Path $k ($w.P + $c.C + '\InprocServer32')) -ErrorAction SilentlyContinue
    if ($null -eq $i) { 'REG inproc ' + $w.W + ' ' + $c.N + ' = absent'; continue }
    $path = [string]$i.GetValue('')
    'REG inproc ' + $w.W + ' ' + $c.N + ' = ' + $path + ' exists=' + [int](Test-Path -LiteralPath $path -PathType Leaf)
    'REG threading ' + $w.W + ' ' + $c.N + ' = ' + $i.GetValue('ThreadingModel')
  }
}
'REG wow6432node = ' + $(if (Test-Path -LiteralPath (Join-Path $k 'WOW6432Node')) { 'present' } else { 'absent' })
'REG wow6432node-mf = ' + $(if (Test-Path -LiteralPath (Join-Path $k 'WOW6432Node\MediaFoundation')) { 'present' } else { 'absent' })
$hk = Get-Item -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT' -ErrorAction SilentlyContinue
$names = if ($null -eq $hk) { @() } else { @($hk.GetValueNames()) }
$ours = @($names | Where-Object { $_ -match '(?i)rk3588|8994db7c|e7ffb8eb' -or [string]$hk.GetValue($_) -match '(?i)rk3588|8994db7c|e7ffb8eb' })
'REG hardwaremft values=' + $names.Count + ' ours=' + $ours.Count
$b = '{pkg}\build-info.txt'
$v = if (Test-Path -LiteralPath $b) { @(Get-Content -LiteralPath $b | Where-Object { $_ -match '^version ' }) | Select-Object -First 1 } else { 'missing' }
'PKG ' + $v + '; device driver ' + (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue).Data
'@) }
        @{ Name = 'list'; PerArch = $true; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', @'
$t = @(& '{probe}\hmftprobe.exe' list -activate 2>&1 | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
$t
'HMFT-EXIT rc=' + $rc
$desc = @{}
foreach ($l in $t) { if ($l -match '^ADAPTER index=\d+ luid=(\S+) .* desc="(.*)"$') { $desc[$Matches[1]] = $Matches[2] } }
$sum = [ordered]@{}
for ($i = 0; $i -lt $t.Count; $i++) {
  $l = $t[$i]
  if ($l -match '^(MFTEnumEx|MFTEnum2) flags=(0x[0-9A-F]+) adapter=(\S+) idx=\d+ name="[^"]*" clsid=(\S+) ') {
    $key = $Matches[1] + ' flags=' + $Matches[2] + ' adapter=' + $Matches[3]
    if (-not $sum.Contains($key)) { $sum[$key] = @{ Avc = 0; Hevc = 0; Bad = 0 } }
    $c = $Matches[4]
    if ($c -eq '{8994DB7C-288A-4C62-A136-A3C3C2A208A8}') { $sum[$key].Avc += 1 } elseif ($c -eq '{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}') { $sum[$key].Hevc += 1 } else { continue }
    if (($i + 1) -ge $t.Count -or $t[$i + 1] -notmatch '^  activate hr=0x00000000( |$)') { $sum[$key].Bad += 1 }
  } elseif ($l -match '^SUMMARY (MFTEnumEx|MFTEnum2) flags=(0x[0-9A-F]+) adapter=(\S+) count=') {
    $key = $Matches[1] + ' flags=' + $Matches[2] + ' adapter=' + $Matches[3]
    if (-not $sum.Contains($key)) { $sum[$key] = @{ Avc = 0; Hevc = 0; Bad = 0 } }
  }
}
foreach ($key in $sum.Keys) {
  $a = ($key -split ' adapter=')[1]
  $kind = if ($a -eq '-') { 'system' } elseif ("$($desc[$a])" -like 'Microsoft Basic Render Driver*') { 'basic-render' } elseif ("$($desc[$a])" -like 'RK3588*') { 'ours' } else { 'other' }
  'OURS-ENUM ' + $key + ' kind=' + $kind + ' avc=' + $sum[$key].Avc + ' hevc=' + $sum[$key].Hevc + ' activate_bad=' + $sum[$key].Bad
}
'@) }
      )
      Checks    = @(
        # 第 1 步：两个变换键、类别键与四个 COM 类（缺省值是驱动库目录里的实体，ThreadingModel 为 Both）。
        @{ Id = 'transform.h264'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG transform h264 = Microsoft AVC DX12 Encoder HMFT$' }
        @{ Id = 'transform.hevc'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG transform hevc = Microsoft HEVC DX12 Encoder HMFT$' }
        @{ Id = 'values.h264'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG values h264 inputtypes=[1-9]\d* outputtypes=[1-9]\d* attributes=[1-9]\d* mftflags=0x4$' }
        @{ Id = 'values.hevc'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG values hevc inputtypes=[1-9]\d* outputtypes=[1-9]\d* attributes=[1-9]\d* mftflags=0x4$' }
        @{ Id = 'category.h264'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG category h264 = present$' }
        @{ Id = 'category.hevc'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG category hevc = present$' }
        @{ Id = 'inproc.x64.h264'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG inproc x64 h264 = .*\\rk3588gpu_hmft_h264\.dll exists=1$' }
        @{ Id = 'inproc.x64.hevc'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG inproc x64 hevc = .*\\rk3588gpu_hmft_hevc\.dll exists=1$' }
        @{ Id = 'inproc.x86.h264'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG inproc x86 h264 = .*\\rk3588gpu_hmft_h264_x86\.dll exists=1$' }
        @{ Id = 'inproc.x86.hevc'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG inproc x86 hevc = .*\\rk3588gpu_hmft_hevc_x86\.dll exists=1$' }
        @{ Id = 'threading'; From = 'reg'; Kind = 'match'; Count = 4; Pattern = '^REG threading (x64|x86) (h264|hevc) = Both$' }
        @{ Id = 'no-wow-key'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG wow6432node = absent$' }
        @{ Id = 'no-wow-mf'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG wow6432node-mf = absent$' }
        @{ Id = 'hardwaremft'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REG hardwaremft values=\d+ ours=0$' }
        @{ Id = 'package'; From = 'reg'; Kind = 'info'; Pattern = '^(PKG |REG classkey |REG hardwaremft )' }
        # 第 2～4 步：系统范围的两组在三个进程宽度里都列出两个且激活成功；探针退出码 0、末行是枚举的汇总。
        @{ Id = '{arch}.enumex-4'; ForEach = 'arch'; From = 'list-{arch}'; Kind = 'match'; Count = 1; Pattern = '^OURS-ENUM MFTEnumEx flags=0x4 adapter=- kind=system avc=1 hevc=1 activate_bad=0$' }
        @{ Id = '{arch}.enumex-44'; ForEach = 'arch'; From = 'list-{arch}'; Kind = 'match'; Count = 1; Pattern = '^OURS-ENUM MFTEnumEx flags=0x44 adapter=- kind=system avc=1 hevc=1 activate_bad=0$' }
        @{ Id = '{arch}.registered'; ForEach = 'arch'; From = 'list-{arch}'; Kind = 'match'; Min = 2; Pattern = '^MFTEnumEx flags=0x4 adapter=- idx=\d+ name="Microsoft (AVC|HEVC) DX12 Encoder HMFT" clsid=\S+ vendor=VEN_50434B52 url="[^"]*" merit=absent luid=absent tflags=0x4$' }
        @{ Id = '{arch}.exit'; ForEach = 'arch'; From = 'list-{arch}'; Kind = 'match'; Count = 1; Pattern = '^HMFT-EXIT rc=0$' }
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'list-{arch}'; Kind = 'match'; Count = 1; Pattern = '^RESULT: [1-9]\d* enumeration\(s\), \d+ MFT line\(s\)$' }
        @{ Id = '{arch}.enum-lines'; ForEach = 'arch'; From = 'list-{arch}'; Kind = 'info'; Pattern = '^(OURS-ENUM |ADAPTER )' }
        # 第 2、3 步：ARM64 与 x64 的策略过滤一组不列出，本驱动每个适配器的 MFTEnum2 两组都列出两个，Basic Render Driver 上不列出。
        @{ Id = 'arm64.enumex-c4'; From = 'list-arm64'; Kind = 'match'; Count = 1; Pattern = '^OURS-ENUM MFTEnumEx flags=0xC4 adapter=- kind=system avc=0 hevc=0 ' }
        @{ Id = 'arm64.enum2-ours'; From = 'list-arm64'; Kind = 'match'; Min = 2; Pattern = '^OURS-ENUM MFTEnum2 flags=0x44? adapter=\S+ kind=ours avc=1 hevc=1 activate_bad=0$' }
        @{ Id = 'arm64.enum2-all-ours'; From = 'list-arm64'; Kind = 'absent'; Pattern = '^OURS-ENUM MFTEnum2 .* kind=ours (?!avc=1 hevc=1 activate_bad=0$)' }
        @{ Id = 'arm64.enum2-basic'; From = 'list-arm64'; Kind = 'absent'; Pattern = '^OURS-ENUM MFTEnum2 .* kind=basic-render (?!avc=0 hevc=0 )' }
        @{ Id = 'x64.enumex-c4'; From = 'list-x64'; Kind = 'match'; Count = 1; Pattern = '^OURS-ENUM MFTEnumEx flags=0xC4 adapter=- kind=system avc=0 hevc=0 ' }
        @{ Id = 'x64.enum2-ours'; From = 'list-x64'; Kind = 'match'; Min = 2; Pattern = '^OURS-ENUM MFTEnum2 flags=0x44? adapter=\S+ kind=ours avc=1 hevc=1 activate_bad=0$' }
        @{ Id = 'x64.enum2-all-ours'; From = 'list-x64'; Kind = 'absent'; Pattern = '^OURS-ENUM MFTEnum2 .* kind=ours (?!avc=1 hevc=1 activate_bad=0$)' }
        @{ Id = 'x64.enum2-basic'; From = 'list-x64'; Kind = 'absent'; Pattern = '^OURS-ENUM MFTEnum2 .* kind=basic-render (?!avc=0 hevc=0 )' }
      )
    }
    # delreg-default：testing.md“开发板判据”第 5 步——用同一棵树、不带 MFT 的驱动包覆盖安装之后，核适配器软件键下
    # 的 MFT 注册已经删掉。这一片验的是缺省驱动包的 INF：它在 [Gpu_Device.NT] 里用 DelReg = Hmft_Device_DelReg
    # 删去那 8 个键。覆盖安装保留旧包的 AddReg 键，残留的变换键让两个 MFT 仍被列出而激活失败（testing.md
    # “开发板验证记录”里 2026-11-18 那一行）。换包在运行切片之前手工完成，切片不装包。
    # 前提（Preflight）：板上实装的是不带 MFT 的包——读 {pkg}\build-info.txt，要求没有 hmft addreg 一行；带 MFT
    # 的包上本片判 INVALID（那时还没换包，不是 DelReg 的错）。
    # reg 一步只读：两个变换键、类别键下两项、两个 CLSID 的 64 位与 32 位视图是否还在（空父键只记录，第 5 步不判）；
    # 另读实装 INF（DEVPKEY_Device_DriverInfPath，例如 oem12.inf）里的 DelReg 引用与 [Hmft_Device_DelReg] 一节。
    # 没有这一行时“键不在”说明不了 DelReg 起了作用，所以与键一起判。list 一步用电脑上的 ARM64 hmftprobe（不带 MFT
    # 的包不带探针）跑 list -activate：板上没有别的硬件编码 MFT（2026-11-17 记录，原有 0 个），MFT 行数应为 0。
    @{
      Name      = 'delreg-default'
      Seconds   = 45
      Why       = 'a REGDEL secrows=10 line instead of 8 means the board still runs the older package, whose [Hmft_Device_DelReg] listed the InprocServer32 of every COM class key; measured on the board: the equivalent read-only registry step plus one ARM64 hmftprobe list -activate took 5.2 to 7.8 s in three runs (docs/video/encode/mjpeg-mft/board-checks.psd1, slice default-reg); 45 s covers that, the upload of hmftprobe and a slower log-on day'
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'package'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command', '$b = ''{pkg}\build-info.txt''; if (-not (Test-Path -LiteralPath $b)) { ''HMFTPKG2 missing '' + $b; return }; $l = @(Get-Content -LiteralPath $b | Where-Object { $_ -match ''^hmft addreg '' }); if ($l.Count) { ''HMFTPKG2 addreg=present'' } else { ''HMFTPKG2 addreg=absent'' }') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'hmft-package'; From = 'package'; Kind = 'match'; Pattern = '^HMFTPKG2 addreg=absent$' }
        )
      }
      Steps     = @(
        @{ Name = 'reg'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$gpu = 'ACPI\RKCP3005\0'
$drv = (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data
if (-not $drv) { 'REGDEL nokey: DEVPKEY_Device_Driver of ' + $gpu; exit 1 }
$k = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\' + $drv
'REGDEL classkey ' + $drv
$codecs = @(
  @{ N = 'h264'; T = '8994db7c-288a-4c62-a136-a3c3c2a208a8'; C = '{8994DB7C-288A-4C62-A136-A3C3C2A208A8}' }
  @{ N = 'hevc'; T = 'e7ffb8eb-fa0b-4fb0-acdf-1202f663cde5'; C = '{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}' }
)
foreach ($c in $codecs) {
  $t = Test-Path -LiteralPath (Join-Path $k ('MediaFoundation\Transforms\' + $c.T))
  $cat = Test-Path -LiteralPath (Join-Path $k ('MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\' + $c.T))
  $c64 = Test-Path -LiteralPath (Join-Path $k ('Classes\CLSID\' + $c.C))
  $c86 = Test-Path -LiteralPath (Join-Path $k ('Classes\WOW6432Node\CLSID\' + $c.C))
  'REGDEL ' + $c.N + ' transform=' + $(if ($t) { 'present' } else { 'absent' }) + ' category=' + $(if ($cat) { 'present' } else { 'absent' }) + ' clsid64=' + $(if ($c64) { 'present' } else { 'absent' }) + ' clsid86=' + $(if ($c86) { 'present' } else { 'absent' })
  # 留下的 CLSID 键下面有什么（AddReg 只写 InprocServer32）：`subkeys=0 values=` 说明父键行没删成、`subkeys=1` 说明节里先列了它的子键（先删子键、再删父键的写法）或键下有别的组件写的项
  foreach ($v in @(@{ W = '64'; P = 'Classes\CLSID\' }, @{ W = '86'; P = 'Classes\WOW6432Node\CLSID\' })) {
    $root = Join-Path $k ($v.P + $c.C)
    if (-not (Test-Path -LiteralPath $root)) { continue }
    foreach ($key in @(@(Get-Item -LiteralPath $root) + @(Get-ChildItem -LiteralPath $root -Recurse -ErrorAction SilentlyContinue))) {
      $rel = $key.Name.Substring($key.Name.IndexOf($c.C))
      $vals = @($key.GetValueNames() | ForEach-Object { $(if ($_) { $_ } else { '(default)' }) + '=' + $key.GetValue($_) })
      'REGDEL tree ' + $c.N + ' clsid' + $v.W + ' ' + $rel + ' subkeys=' + $key.SubKeyCount + ' values=' + ($vals -join ';')
    }
  }
}
foreach ($p in 'MediaFoundation', 'MediaFoundation\Transforms', 'Classes\CLSID', 'Classes\WOW6432Node\CLSID') {
  'REGDEL parent ' + $p + '=' + $(if (Test-Path -LiteralPath (Join-Path $k $p)) { 'present' } else { 'absent' })
}
$inf = (Get-PnpDeviceProperty -InstanceId $gpu -KeyName DEVPKEY_Device_DriverInfPath -ErrorAction SilentlyContinue).Data
$ref = 0
$sec = 0
$rows = 0
if ($inf) {
  $f = Join-Path $env:windir ('inf\' + $inf)
  if (Test-Path -LiteralPath $f -PathType Leaf) {
    $l = @(Get-Content -LiteralPath $f)
    $ref = @($l | Where-Object { $_ -match '^\s*DelReg\s*=\s*Hmft_Device_DelReg\s*$' }).Count
    $sec = @($l | Where-Object { $_ -match '^\[Hmft_Device_DelReg\]\s*$' }).Count
    # 节体行数：装的是哪一版的删除节（两个视图的 COM 类键各一行时是 8 行）
    $s0 = -1
    for ($j = 0; $j -lt $l.Count; $j++) { if ($l[$j].Trim() -eq '[Hmft_Device_DelReg]') { $s0 = $j; break } }
    if ($s0 -ge 0) { for ($j = $s0 + 1; $j -lt $l.Count; $j++) { if ($l[$j] -match '^\[') { break }; if ($l[$j] -match '^\s*HKR,') { $rows++ } } }
  }
}
'REGDEL inf=' + $(if ($inf) { $inf } else { 'absent' }) + ' delreg=' + $ref + ' section=' + $sec
'REGDEL secrows=' + $rows
'@) }
        # 包上不带 MFT 时包里也没有探针，所以用电脑上传的 ARM64 hmftprobe。探针的输出原样记下，末尾一行由
        # 同一步汇总成 MFTGONE：两个友好名各出现几行、探针的退出码。
        @{ Name = 'list'; Session = 'service'; Upload = 'arm64/hmftprobe.exe'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          TimeoutSec = 120; Args = @('-NoProfile', '-Command', @'
$t = @(& '{stage}\arm64\hmftprobe.exe' list -activate 2>&1 | ForEach-Object { "$_" })
$rc = $LASTEXITCODE
foreach ($l in $t) { $l }
$avc = @($t | Where-Object { $_ -match 'name="Microsoft AVC DX12 Encoder HMFT"' }).Count
$hevc = @($t | Where-Object { $_ -match 'name="Microsoft HEVC DX12 Encoder HMFT"' }).Count
'MFTGONE avc=' + $avc + ' hevc=' + $hevc + ' exit=' + $rc
'@) }
      )
      Checks    = @(
        # 第 5 步：两组变换键、类别键下两项与四个 CLSID 的键都不在。空的父键照原样记下，不判。
        @{ Id = 'transform.h264'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REGDEL h264 transform=absent category=absent clsid64=absent clsid86=absent$' }
        @{ Id = 'transform.hevc'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REGDEL hevc transform=absent category=absent clsid64=absent clsid86=absent$' }
        # 实装的 INF 带 DelReg 引用与删除节：键不在是这次 DelReg 删的，不是旧包压根没装过。
        @{ Id = 'inf.delreg'; From = 'reg'; Kind = 'match'; Count = 1; Pattern = '^REGDEL inf=\S+ delreg=1 section=1$' }
        # 实装 INF 的删除节有几行 HKR 行：两个视图的 COM 类键各只列父键一行时是 8 行（只记录，不判）
        @{ Id = 'inf.delreg-rows'; From = 'reg'; Kind = 'info'; Pattern = '^REGDEL secrows=' }
        @{ Id = 'parents'; From = 'reg'; Kind = 'info'; Pattern = '^(REGDEL classkey |REGDEL parent )' }
        # 留下的 CLSID 键的子键与值（只在键还在时出现）：transform.* 判 FAIL 时据此定 DelReg 为什么没删掉
        @{ Id = 'clsid-tree'; From = 'reg'; Kind = 'info'; Pattern = '^REGDEL tree ' }
        # 枚举：系统范围的枚举照常进行，本驱动的两个 MFT 一个也不列出（MFTGONE 的两个计数都是 0）。
        @{ Id = 'mft-gone'; From = 'list'; Kind = 'match'; Count = 1; Pattern = '^MFTGONE avc=0 hevc=0 exit=0$' }
        @{ Id = 'enum-lines'; From = 'list'; Kind = 'info'; Pattern = '^(ADAPTER|SUMMARY|RESULT:) ' }
      )
    }
  )
}
