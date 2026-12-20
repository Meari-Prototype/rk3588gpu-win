# tools/board/compat-pack.ps1：判读 Microsoft.D3DMappingLayers 兼容包在本机上的作用。
# 每项一行 RESULT，末行汇总；探针的原始输出按项存到 -OutDir。
# 解析与判定函数只吃文本行；-SelfTest 用脚本里的样例文本核对它们，不上板、不运行探针。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：D12-LAYR-GLVK、D12-LAYR-CLON
<#
.SYNOPSIS
  判读兼容包：cl 一项核对 OpenCLOn12 平台列出本项目适配器、向量加读回一致；vk 一项核对
  Vulkan 加载器列出的第一个设备是 PanVK、同适配器的 Dozen 排在它之后；gl 一项核对
  WGL 程序的渲染器含 zink、不是 GLOn12。

.DESCRIPTION
  兼容包是应用包 Microsoft.D3DMappingLayers，不经注册表登记，由 OpenCL、Vulkan 的加载器
  按包查找（OpenCL 加载器取 <InstallLocation>\<架构>\OpenCLOn12.dll）。脚本先按包名取
  InstallLocation，再运行 -Item 列出的各项。每项都打印包版本与 vulkan-1.dll 的文件版本；
  包不存在时三项都记 skip。

  cl 一项做两件事，各运行一次 clprobe：
    1. 直连包里的 OpenCLOn12.dll（-icd），用设备名子串选中本项目适配器；平台名必须是 OpenCLOn12。
    2. 经系统加载器（-loader -platform OpenCLOn12），平台列表里同时有本项目的原生平台与
       OpenCLOn12 属于正常，记为读数。
  每次运行打一行读数 "COMPAT cl <icd|loader> args=… platforms=… devices=…"，另有包一行
  "COMPAT cl package …"；三行由主流程写出，与 RESULT 行一样进控制台与日志。探针的原始输出
  另按项存到 -OutDir（cl-icd.txt、cl-loader.txt），读数行里的两份列表就是从那两份解析的。
  平台归属按 context 行选中的平台判：clprobe 先打印全部平台再按 -platform 过滤，选到别的
  平台时平台列表里照样有 OpenCLOn12，不能拿列表里有没有这个名字当判据。
  两次都要 vecadd PASS、末行 exit=0，且选中的设备名含 -DeviceName。名称子串不能区分同名的
  虚拟显示器，所以同一平台里有两个以上设备名含该子串时判失败，不静默取第一个。
  LUID 判据：clprobe 只对报 cl_khr_device_uuid 的设备打 luid 一行（CL_DEVICE_LUID_KHR）。
  OpenCLOn12 的设备不报这个扩展，选中它时这一项记 luid_check=skip 与原因，不算失败；
  报了 LUID 时与两次运行的对方以及 -ExpectLuid 比较，不同即失败。

  vk 一项运行 vkmini（缺省在 <ProbeDir>\vulkan\ 下），按加载器给出的次序取设备列表：
    1. 第一个设备的 driverName 必须是 panvk。加载器列出 ICD 的次序里它排在前面，
       Dozen 是同一适配器上的分层驱动。
    2. 名称或 driverName 含 Dozen 的设备，判它是否列的是本适配器：Dozen 的 deviceName
       形如 "Microsoft Direct3D12 (<D3D12 适配器描述>)"，描述里含 -DeviceName（缺省 RK3588，
       与其它几项认本适配器的子串相同）即视为本适配器，WARP 的那一台描述是
       "Microsoft Basic Render Driver"，不算。本适配器的那一台必须排在第一个设备之后。
    3. 没有 Dozen 设备时记 dozen=none 与一行读数，不判失败：兼容包列 Dozen 要 D3D12 打开
       （RK_D3D12=1），不设时这是预期。
    vkmini 不打印 VkPhysicalDeviceIDProperties 的 deviceLUID，所以第 2 步按适配器描述判
    "列的是本适配器"，不是按 LUID 比较；LUID 的读数由 vkinterop 一类程序给出。

  gl 一项经 x8-run1.ps1 在会话 1 运行 wgltri（缺省 <ProbeDir>\vulkan\wgltri.exe，与
  GL 的两个 DLL 同目录 app-local），取它的末行 RESULT 里的 renderer：含 zink 为通过；
  含 D3D12 为失败，即兼容包的 GLOn12 盖过了原生 ICD。wgltri 建隐藏窗口，屏幕上没有画面。
  给了 -GlInProcess 时不经 x8-run1.ps1，直接在本进程里运行 wgltri（调用方已在会话 1 时用）。

  每项一行 "RESULT <项> <pass|fail|skip> <字段…>"，末行 "RESULT summary items=<n> pass=<n>
  skip=<n> fail=<n> exit=<n>"。有一项 fail 时退出码 1，其余 0。
  探针输出的字符串用英文：经 ssh 传回的中文会变成乱码。脚本不开可见窗口。

.PARAMETER Item
  要运行的项，逗号分隔或分开写；缺省 cl。三项为 cl、vk、gl。写成 "cl,vk,gl" 时脚本自己
  拆分：pwsh -File 不按逗号把参数拆成数组。

.PARAMETER ProbeDir
  clprobe.exe 所在目录，缺省是脚本所在目录；同目录没有这个名字时按 -Arch 找 clprobe-<架构>.exe
  （驱动包把三个位宽的 clprobe 放在包的 opencl\，即 -ProbeDir <包>\opencl）。vkmini.exe 与
  wgltri.exe 缺省取它的 vulkan\ 子目录（驱动包把这两个程序与 GL 的两个 DLL 放在这里）。

.PARAMETER Arch
  取包里哪个架构目录的 OpenCLOn12.dll，也是要运行的 clprobe 的位宽。

.PARAMETER DeviceName
  本项目适配器的设备名子串，缺省 RK3588。

.PARAMETER ExpectLuid
  期望的适配器 LUID，写法 0x<高>:0x<低>（与内核日志、kmtprobe 相同）。给了就要求报出的
  LUID 等于它；没报出 LUID 时只记 luid_check=skip。只用于 cl 一项。

.PARAMETER VkProbe
  vkmini.exe 的路径，缺省 <ProbeDir>\vulkan\vkmini.exe。

.PARAMETER WglProbe
  wgltri.exe 的路径，缺省 <ProbeDir>\vulkan\wgltri.exe。它要在包目录里跑：GL 的
  opengl32.dll 与 libgallium_wgl.dll 在同一个目录按 app-local 解析。

.PARAMETER X8Run1
  会话 1 的运行脚本，gl 一项经它运行 wgltri，缺省 C:\rock5t\tmp\x8\x8-run1.ps1。

.PARAMETER GlInProcess
  gl 一项不经会话 1 的运行脚本，直接在本进程里运行 wgltri。调用方已在控制台会话里时用它：
  判据运行器按 Session = 'console' 把这一步转到会话 1，驱动包里没有 x8-run1.ps1。

.PARAMETER VulkanDll
  打印文件版本的 vulkan-1.dll，缺省 C:\Windows\System32\vulkan-1.dll。

.PARAMETER OutDir
  探针输出的存放目录，缺省 C:\rock5t\tmp\compat-pack。

.PARAMETER TimeoutSec
  单项运行的超时秒数，缺省 300。到点杀进程。

.PARAMETER SelfTest
  电脑上的自测：只用脚本里的样例文本核对解析、判定与读数行的写法，末行 SELFTEST PASS。

.EXAMPLE
  pwsh -NoProfile -File tools\board\compat-pack.ps1 -SelfTest

.EXAMPLE
  pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item cl,vk,gl
#>
#Requires -Version 7.0
[CmdletBinding()]
param(
    [string[]]$Item = @('cl'),
    [string]$ProbeDir = $PSScriptRoot,
    [ValidateSet('arm64', 'x64', 'x86')][string]$Arch = 'arm64',
    [string]$DeviceName = 'RK3588',
    [string]$ExpectLuid = '',
    [string]$VkProbe = '',
    [string]$WglProbe = '',
    [string]$X8Run1 = 'C:\rock5t\tmp\x8\x8-run1.ps1',
    [string]$VulkanDll = 'C:\Windows\System32\vulkan-1.dll',
    [string]$OutDir = 'C:\rock5t\tmp\compat-pack',
    [int]$TimeoutSec = 300,
    [switch]$GlInProcess,
    [switch]$SelfTest
)
$ErrorActionPreference = 'Stop'
$inv = [Globalization.CultureInfo]::InvariantCulture
$script:checks = [Collections.Generic.List[object]]::new()   # -SelfTest 的核对结论
$script:results = [Collections.Generic.List[object]]::new()  # 已打出的 RESULT 行

# ---- 抽取函数：只吃文本行，不碰进程与文件 ----

# clprobe 的平台块：块首是 "platform[<n>] name=<名>"，其后是三空格的 vendor、version、
# profile、icd suffix 各行（extensions 一行太长，这里不取）。TEST 行与下一段 "== " 收块。
function Get-ClPlatforms {
    param([string[]]$Lines)
    $list = [Collections.Generic.List[object]]::new()
    $cur = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^platform\[(\d+)\] name=(.*)$')
        if ($m.Success) {
            $cur = [pscustomobject]@{
                Index   = [int]$m.Groups[1].Value
                Name    = $m.Groups[2].Value.Trim()
                Vendor  = ''
                Version = ''
                Suffix  = ''
            }
            $list.Add($cur)
            continue
        }
        if ($null -eq $cur) { continue }
        if ($l -match '^TEST |^== ') { $cur = $null; continue }
        $m = [regex]::Match($l, '^   (vendor|version|profile|icd suffix)\s+(.*)$')
        if (-not $m.Success) { continue }
        $v = $m.Groups[2].Value.Trim()
        switch ($m.Groups[1].Value) {
            'vendor' { $cur.Vendor = $v }
            'version' { $cur.Version = $v }
            'icd suffix' { $cur.Suffix = $v }
        }
    }
    $list.ToArray()
}

# clprobe 的设备块：块首是 "device[<平台>.<设备>] name=<名>"，其后是三空格的字段。
# luid 一行只在设备报 cl_khr_device_uuid 时出现，写法 "0x<高>:0x<低> valid=<0|1>"。
# 遇到 TEST 行、下一段 "== " 或下一个平台的设备数行时收块。
function Get-ClDevices {
    param([string[]]$Lines)
    $list = [Collections.Generic.List[object]]::new()
    $cur = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^device\[(\d+)\.(\d+)\] name=(.*)$')
        if ($m.Success) {
            $cur = [pscustomobject]@{
                Platform  = [int]$m.Groups[1].Value
                Index     = [int]$m.Groups[2].Value
                Name      = $m.Groups[3].Value.Trim()
                Vendor    = ''
                Luid      = ''
                LuidValid = ''
            }
            $list.Add($cur)
            continue
        }
        if ($null -eq $cur) { continue }
        if ($l -match '^TEST |^== |^   platform\[') { $cur = $null; continue }
        $m = [regex]::Match($l, '^   (vendor|luid)\s+(.*)$')
        if (-not $m.Success) { continue }
        $v = $m.Groups[2].Value.Trim()
        if ($m.Groups[1].Value -eq 'vendor') { $cur.Vendor = $v; continue }
        $lm = [regex]::Match($v, '^(0x[0-9a-fA-F]+:0x[0-9a-fA-F]+)\s+valid=(\d+)$')
        if ($lm.Success) {
            $cur.Luid = $lm.Groups[1].Value
            $cur.LuidValid = $lm.Groups[2].Value
        }
    }
    $list.ToArray()
}

# 每项测试的结论：TEST <名> PASS|FAIL。
function Get-ClTests {
    param([string[]]$Lines)
    $t = [ordered]@{}
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^TEST (\S+) (PASS|FAIL|SKIP)$')
        if ($m.Success) { $t[$m.Groups[1].Value] = $m.Groups[2].Value }
    }
    $t
}

# 末行 RESULT pass=<n> fail=<n> exit=<n>。没有这一行时返回 $null。
function Get-ClSummary {
    param([string[]]$Lines)
    $last = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^RESULT pass=(\d+) fail=(\d+) exit=(\d+)$')
        if ($m.Success) {
            $last = [pscustomobject]@{
                Pass = [int]$m.Groups[1].Value
                Fail = [int]$m.Groups[2].Value
                Exit = [int]$m.Groups[3].Value
            }
        }
    }
    $last
}

# 实际做后面几项测试的设备：上下文行末尾的 "(platform[<p>] device[<d>])"。
function Get-ClSelected {
    param([string[]]$Lines)
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^   context .*\(platform\[(\d+)\] device\[(\d+)\]\)$')
        if ($m.Success) {
            return [pscustomobject]@{ Platform = [int]$m.Groups[1].Value; Device = [int]$m.Groups[2].Value }
        }
    }
    return $null
}

# 一次运行的解析结果。判据函数都吃这个对象。
function Read-ClProbe {
    param([string[]]$Lines)
    [pscustomobject]@{
        Platforms = @(Get-ClPlatforms $Lines)
        Devices   = @(Get-ClDevices $Lines)
        Tests     = Get-ClTests $Lines
        Summary   = Get-ClSummary $Lines
        Selected  = Get-ClSelected $Lines
    }
}

# 选中的设备对象；没有选中任何设备时为 $null。
function Get-ClSelectedDeviceInfo {
    param([object]$Run)
    if ($null -eq $Run -or $null -eq $Run.Selected) { return $null }
    foreach ($d in $Run.Devices) {
        if ($d.Platform -eq $Run.Selected.Platform -and $d.Index -eq $Run.Selected.Device) { return $d }
    }
    return $null
}

# LUID 的写法折成小写 "高:低" 的 8 位十六进制再比较。clprobe 打 0x 前缀，-ExpectLuid 两边都
# 接受带不带 0x。写法不认识时返回空串。
function ConvertTo-LuidText {
    param([string]$Text)
    if (-not $Text) { return '' }
    $m = [regex]::Match($Text.Trim(), '^(?:0x)?([0-9a-fA-F]{1,8})\s*:\s*(?:0x)?([0-9a-fA-F]{1,8})$')
    if (-not $m.Success) { return '' }
    $high = [uint32]::Parse($m.Groups[1].Value, [Globalization.NumberStyles]::HexNumber, $inv)
    $low = [uint32]::Parse($m.Groups[2].Value, [Globalization.NumberStyles]::HexNumber, $inv)
    '{0:x8}:{1:x8}' -f $high, $low
}

# 一次运行的判据：有末行、exit=0、vecadd PASS、context 行选中的平台是指定的那个、选中的设备名
# 含子串、同名的设备只有一个。返回问题清单，空表示通过。
function Get-ClRunProblems {
    param([object]$Run, [string]$DeviceName, [string]$PlatformName)
    $p = [Collections.Generic.List[string]]::new()
    if ($null -eq $Run.Summary) {
        $p.Add('no RESULT line')
    } elseif ($Run.Summary.Exit -ne 0) {
        $p.Add("exit=$($Run.Summary.Exit)")
    }
    if (-not $Run.Tests.Contains('vecadd') -or $Run.Tests['vecadd'] -ne 'PASS') {
        $p.Add("vecadd=$($Run.Tests['vecadd'])")
    }
    if ($PlatformName) {
        # 平台归属按实际做后续测试的平台（context 行的下标）判。clprobe 先打印全部平台再按
        # -platform 过滤，"打印出的平台列表里有 OpenCLOn12"在选到别的平台时也成立，不能当判据。
        if ($null -eq $Run.Selected) {
            $p.Add("no selected platform matching $PlatformName")
        } else {
            $plat = @($Run.Platforms | Where-Object { $_.Index -eq $Run.Selected.Platform }) | Select-Object -First 1
            if ($null -eq $plat) {
                $p.Add("no platform at index $($Run.Selected.Platform) matching $PlatformName")
            } elseif ($plat.Name -notlike "*$PlatformName*") {
                $p.Add("selected platform $($plat.Name) does not contain $PlatformName")
            }
        }
    }
    $sel = Get-ClSelectedDeviceInfo $Run
    if ($null -eq $sel) {
        $p.Add('no selected device')
    } elseif ($DeviceName -and $sel.Name -notlike "*$DeviceName*") {
        $p.Add("selected device $($sel.Name) does not contain $DeviceName")
    }
    if ($DeviceName) {
        $named = @($Run.Devices | Where-Object { $_.Name -like "*$DeviceName*" })
        if ($named.Count -gt 1) { $p.Add("$($named.Count) devices match $DeviceName") }
    }
    $p.ToArray()
}

# LUID 判据：两次运行报出的 LUID 互相比较，给了 -ExpectLuid 时另与它比较。
# 两边都没报（OpenCLOn12 的设备不报 cl_khr_device_uuid）时记 skip，不算失败。
function Get-ClLuidVerdict {
    param([string]$IcdLuid, [string]$LoaderLuid, [string]$ExpectLuid)
    $icdHex = ConvertTo-LuidText $IcdLuid
    $loaderHex = ConvertTo-LuidText $LoaderLuid
    $expectHex = ConvertTo-LuidText $ExpectLuid
    $reported = @(@($icdHex, $loaderHex) | Where-Object { $_ } | Select-Object -Unique)
    if ($expectHex) {
        foreach ($x in $reported) {
            if ($x -ne $expectHex) {
                return [pscustomobject]@{ Status = 'fail'; Text = $x; Reason = "luid $x is not $expectHex" }
            }
        }
        if (-not $reported.Count) {
            return [pscustomobject]@{
                Status = 'skip'
                Text   = 'n/a'
                Reason = 'the selected device does not report cl_khr_device_uuid, so the luid cannot be compared with -ExpectLuid'
            }
        }
        return [pscustomobject]@{ Status = 'pass'; Text = "0x$($reported[0])"; Reason = '' }
    }
    if ($reported.Count -gt 1) {
        return [pscustomobject]@{ Status = 'fail'; Text = ($reported -join ','); Reason = 'the two runs report different luid values' }
    }
    if ($reported.Count -eq 1) {
        return [pscustomobject]@{ Status = 'pass'; Text = "0x$($reported[0])"; Reason = '' }
    }
    return [pscustomobject]@{
        Status = 'skip'
        Text   = 'n/a'
        Reason = 'the selected device does not report cl_khr_device_uuid'
    }
}

# ---- vk 一项 ----

# vkmini 的设备块：块首是 "== device <n>"，其后是两空格的字段。driverName 只在设备可用
# VkPhysicalDeviceProperties2 时打印（API 1.2 或带 VK_KHR_driver_properties）。limits 段的
# 行是四空格开头，不取。
function Get-VkDevices {
    param([string[]]$Lines)
    $list = [Collections.Generic.List[object]]::new()
    $cur = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^== device (\d+)$')
        if ($m.Success) {
            $cur = [pscustomobject]@{
                Index      = [int]$m.Groups[1].Value
                DeviceName = ''
                DriverName = ''
                DriverID   = ''
                VendorID   = ''
                DeviceID   = ''
            }
            $list.Add($cur)
            continue
        }
        if ($null -eq $cur) { continue }
        $m = [regex]::Match($l, '^  (deviceName|driverName|driverID|vendorID|deviceID):\s+(.*)$')
        if (-not $m.Success) { continue }
        $v = $m.Groups[2].Value.Trim()
        switch ($m.Groups[1].Value) {
            'deviceName' { $cur.DeviceName = $v }
            'driverName' { $cur.DriverName = $v }
            'driverID' { $cur.DriverID = $v }
            'vendorID' { $cur.VendorID = $v }
            'deviceID' { $cur.DeviceID = $v }
        }
    }
    $list.ToArray()
}

# vkmini 的末行 RESULT devices=<n> mali=<k> exit=<码>（标准输出）。崩溃与 abort 时它写的是
# "RESULT devices=? mali=? exit=…"，这一行进标准错误，Invoke-Probe 只读标准输出，标准输出里
# 没有 RESULT 行，这时返回 $null。
function Get-VkSummary {
    param([string[]]$Lines)
    $last = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^RESULT devices=(\d+) mali=(\d+) exit=(-?\d+)$')
        if ($m.Success) {
            $last = [pscustomobject]@{
                Devices = [int]$m.Groups[1].Value
                Mali    = [int]$m.Groups[2].Value
                Exit    = [int]$m.Groups[3].Value
            }
        }
    }
    $last
}

# 一次 vkmini 运行的解析结果。
function Read-VkProbe {
    param([string[]]$Lines)
    [pscustomobject]@{
        Devices = @(Get-VkDevices $Lines)
        Summary = Get-VkSummary $Lines
    }
}

# 型号读数：driverName 为 panvk 的那台设备的 deviceName 的第一段（板上是 "Mali-G610 MC4" 的
# 第一段 "Mali-G610"，名字由 PanVK 给出）。只进读数，不用来认 Dozen 列的是不是本适配器：Dozen 的
# 设备名里是 D3D12 适配器描述（INF 里的设备名），与 PanVK 的型号无关。没有 panvk 设备时返回空串。
function Get-VkDeviceModel {
    param([object[]]$Devices)
    foreach ($d in $Devices) {
        if ($d.DriverName -match '^panvk$' -and $d.DeviceName) {
            return ($d.DeviceName -split ' ')[0]
        }
    }
    return ''
}

# Dozen 设备：driverName 为 Dozen，或名称含 Dozen。
function Get-VkDozenDevices {
    param([object[]]$Devices)
    @($Devices | Where-Object { $_.DriverName -match '^Dozen$' -or $_.DeviceName -like '*Dozen*' })
}

# 读数：设备数、第一台的设备名与驱动名、Dozen 的台数与其中列本适配器的台数、次序判读。
# 列本适配器的 Dozen：设备名里的适配器描述含 $Adapter（缺省取脚本参数 -DeviceName）；$Adapter 为空时写 unknown。
function Get-VkOrderReadout {
    param([object[]]$Devices, [string]$Adapter = $DeviceName)
    $first = $(if ($Devices.Count) { $Devices[0] } else { $null })
    $dozen = @(Get-VkDozenDevices $Devices)
    $model = Get-VkDeviceModel $Devices
    $same = @($dozen | Where-Object { $Adapter -and $_.DeviceName -like "*$Adapter*" })
    $order = 'none'
    if ($first) {
        $order = $(if ($first.DriverName -match '^panvk$') { 'panvk-first' } else { 'first-not-panvk' })
    }
    [pscustomobject]@{
        Devices   = $Devices.Count
        First     = $(if ($first) { $first.DeviceName } else { '' })
        Driver    = $(if ($first) { $first.DriverName } else { '' })
        Dozen     = $dozen.Count
        DozenSame = $(if ($Adapter) { $same.Count } else { 'unknown' })
        Model     = $model
        Order     = $order
        Note      = $(if (-not $dozen.Count) { 'Dozen is not listed for this adapter' } else { '' })
    }
}

# 判定：第一个设备的 driverName 是 panvk。加载器给同一适配器上的各驱动按 LUID 排序，
# 第一台是 PanVK 即同适配器的 Dozen 只能排在它之后；第一台是 Dozen 时这一条失败，原因写
# 第一台的读数原文。返回问题清单，空表示通过。
function Get-VkOrderProblems {
    param([object[]]$Devices)
    $p = [Collections.Generic.List[string]]::new()
    if (-not $Devices -or $Devices.Count -eq 0) {
        $p.Add('no physical device')
        return $p.ToArray()
    }
    $first = $Devices[0]
    if ($first.DriverName -notmatch '^panvk$') {
        $p.Add("first device is '$($first.DeviceName)' with driverName '$($first.DriverName)', expected panvk")
    }
    $p.ToArray()
}

# vk 一项的结论与字段。
function Get-VkItemResult {
    param([object]$Run, [string]$PackageText, [string]$VulkanText, [string]$RkD3d12)
    $problems = [Collections.Generic.List[string]]::new()
    if ($null -eq $Run.Summary) { $problems.Add('no RESULT line') }
    elseif ($Run.Summary.Exit -ne 0) { $problems.Add("exit=$($Run.Summary.Exit)") }
    foreach ($x in @(Get-VkOrderProblems $Run.Devices)) { $problems.Add($x) }
    $ro = Get-VkOrderReadout $Run.Devices
    $status = $(if ($problems.Count) { 'fail' } else { 'pass' })
    $fields = @(
        (New-ResultField 'devices' $ro.Devices),
        (New-ResultField 'mali' $(if ($Run.Summary) { $Run.Summary.Mali } else { '' })),
        (New-ResultField 'first_device' $ro.First),
        (New-ResultField 'first_driver' $ro.Driver),
        (New-ResultField 'dozen' $ro.Dozen),
        (New-ResultField 'dozen_same_adapter' $ro.DozenSame),
        (New-ResultField 'order' $ro.Order),
        (New-ResultField 'rk_d3d12' $RkD3d12),
        (New-ResultField 'package' $PackageText),
        (New-ResultField 'vulkan' $VulkanText)
    )
    if ($ro.Note) { $fields += New-ResultField 'note' $ro.Note }
    if ($problems.Count) { $fields += New-ResultField 'reason' ($problems -join '; ') }
    [pscustomobject]@{ Status = $status; Fields = $fields; Readout = $ro }
}

# ---- gl 一项 ----

# wgltri 的末行 RESULT pass=<p> fail=<f> exit=<码> renderer="<GL_RENDERER>"。没有这一行时
# 返回 $null。
function Get-WglResult {
    param([string[]]$Lines)
    $last = $null
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^RESULT pass=(\d+) fail=(\d+) exit=(-?\d+) renderer="(.*)"$')
        if ($m.Success) {
            $last = [pscustomobject]@{
                Pass     = [int]$m.Groups[1].Value
                Fail     = [int]$m.Groups[2].Value
                Exit     = [int]$m.Groups[3].Value
                Renderer = $m.Groups[4].Value
            }
        }
    }
    $last
}

# 判定：渲染器含 zink 为通过；含 D3D12 为失败（GLOn12 盖过原生 ICD）；两者都不含时也是
# 失败。渲染器含 zink 但退出码非 0 时判失败，原因写末行的读数。返回问题清单。
function Get-GlProblems {
    param([object]$Result)
    $p = [Collections.Generic.List[string]]::new()
    if ($null -eq $Result) {
        $p.Add('no RESULT line with a renderer')
        return $p.ToArray()
    }
    if ($Result.Renderer -match 'zink') {
        if ($Result.Exit -ne 0) {
            $p.Add("renderer contains zink but the result line is pass=$($Result.Pass) fail=$($Result.Fail) exit=$($Result.Exit)")
        }
        return $p.ToArray()
    }
    if ($Result.Renderer -match 'D3D12') {
        $p.Add("renderer contains D3D12, so GLOn12 overrides the native ICD: renderer=$($Result.Renderer)")
        return $p.ToArray()
    }
    $p.Add("renderer does not contain zink: renderer=$($Result.Renderer)")
    $p.ToArray()
}

# gl 一项的结论与字段。Result 为 Get-WglResult 的返回值。
function Get-GlItemResult {
    param([object]$Result, [string]$PackageText, [string]$VulkanText)
    $problems = [Collections.Generic.List[string]]::new()
    foreach ($x in @(Get-GlProblems $Result)) { $problems.Add($x) }
    $status = $(if ($problems.Count) { 'fail' } else { 'pass' })
    $fields = @(
        (New-ResultField 'renderer' $(if ($Result) { $Result.Renderer } else { '' })),
        (New-ResultField 'result' $(if ($Result) { "pass=$($Result.Pass) fail=$($Result.Fail) exit=$($Result.Exit)" } else { '' })),
        (New-ResultField 'package' $PackageText),
        (New-ResultField 'vulkan' $VulkanText)
    )
    if ($problems.Count) { $fields += New-ResultField 'reason' ($problems -join '; ') }
    [pscustomobject]@{ Status = $status; Fields = $fields }
}

# ---- 运行与输出 ----

# 一行 RESULT 的一个字段。值里有空格时加双引号，读日志时按空白切分仍是一段。
function New-ResultField {
    param([string]$Key, $Value)
    if ($null -eq $Value -or "$Value" -eq '') { return "$Key=-" }
    $v = "$Value"
    if ($v -match '\s') { return "$Key=`"$v`"" }
    return "$Key=$v"
}

# 打一行 RESULT 并记进汇总。status 取 pass、fail、skip。
function Add-Result {
    param([string]$Name, [string]$Status, [string[]]$Fields = @())
    $line = 'RESULT ' + $Name + ' ' + $Status
    if ($Fields.Count) { $line += ' ' + ($Fields -join ' ') }
    $script:results.Add([pscustomobject]@{ Name = $Name; Status = $Status })
    $line
}

# 跑一个程序，超时杀进程。标准输出存 OutFile，标准错误存同名的 .err.txt。
# 参数里带空格的（兼容包路径在 Program Files 下）要加双引号，Start-Process 的数组参数
# 不会自己补引号。
function Invoke-Probe {
    param([string]$Exe, [string[]]$Arguments, [int]$TimeoutSec, [string]$OutFile)
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $errFile = [IO.Path]::ChangeExtension($OutFile, '.err.txt')
    $argLine = ($Arguments | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
    $p = Start-Process -FilePath $Exe -ArgumentList $argLine -NoNewWindow -PassThru `
        -RedirectStandardOutput $OutFile -RedirectStandardError $errFile
    $timedOut = $false
    if (-not $p.WaitForExit($TimeoutSec * 1000)) {
        $timedOut = $true
        try { $p.Kill($true) } catch { }
        $p.WaitForExit()
    }
    $sw.Stop()
    [pscustomobject]@{
        TimedOut = $timedOut
        ExitCode = $(if ($timedOut) { -1 } else { $p.ExitCode })
        Seconds  = [math]::Round($sw.Elapsed.TotalSeconds, 1)
        Lines    = @($(if (Test-Path -LiteralPath $OutFile) { [IO.File]::ReadAllLines($OutFile) } else { @() }))
    }
}

# 平台与设备的读数：平台列表，以及每个平台下的设备名。
function Format-ClReadout {
    param([object]$Run)
    $plats = (@($Run.Platforms | ForEach-Object { $_.Name }) -join ',')
    $devs = (@($Run.Devices | ForEach-Object { "$($_.Platform):$($_.Name)" }) -join '; ')
    [pscustomobject]@{ Platforms = $plats; Devices = $devs }
}

# 包一行。读数行要与 RESULT 行一样出现在控制台与日志里，所以单独成函数，自测按样例核对写法。
function Format-ClPackageLine {
    param([object]$Package)
    "COMPAT cl package version=$($Package.Version) dir=$($Package.InstallLocation)"
}

# 一次运行的读数行：参数、耗时、平台列表、设备列表。kind 取 icd 或 loader。
function Format-ClRunLine {
    param([string]$Kind, [string[]]$Arguments, [double]$Seconds, [object]$Readout)
    "COMPAT cl $Kind args=$($Arguments -join ' ') secs=$Seconds platforms=$($Readout.Platforms) devices=$($Readout.Devices)"
}

# 把一项的读数行写到输出流。调用处不接返回值：$r = Invoke-ClItem 只接判据对象，读数行留在
# 它的 Log 里一起被接走时，控制台与日志里一个字都没有。
function Write-ClItemLog {
    param([object]$Item)
    if ($null -eq $Item -or $null -eq $Item.Log) { return }
    foreach ($l in $Item.Log) { Write-Output $l }
}

# vk 与 gl 两项的读数行同样由调用处写出，理由与 Write-ClItemLog 相同。
function Write-ItemLog {
    param([object]$Item)
    if ($null -eq $Item -or $null -eq $Item.Log) { return }
    foreach ($l in $Item.Log) { Write-Output $l }
}

# ---- cl 一项 ----

# 两次运行的读数与判据。返回 RESULT 行的字段与结论。
function Get-ClItemResult {
    param([object]$IcdRun, [object]$LoaderRun, [string]$DeviceName, [string]$ExpectLuid, [string]$PackageText)
    $problems = [Collections.Generic.List[string]]::new()
    foreach ($p in @(Get-ClRunProblems $IcdRun $DeviceName 'OpenCLOn12')) { $problems.Add("icd: $p") }
    foreach ($p in @(Get-ClRunProblems $LoaderRun $DeviceName 'OpenCLOn12')) { $problems.Add("loader: $p") }
    $icdSel = Get-ClSelectedDeviceInfo $IcdRun
    $loaderSel = Get-ClSelectedDeviceInfo $LoaderRun
    $luid = Get-ClLuidVerdict $(if ($icdSel) { $icdSel.Luid }) $(if ($loaderSel) { $loaderSel.Luid }) $ExpectLuid
    if ($luid.Status -eq 'fail') { $problems.Add("luid: $($luid.Reason)") }
    $status = $(if ($problems.Count) { 'fail' } else { 'pass' })
    $fields = @(
        (New-ResultField 'icd' (Format-ClSummaryText $IcdRun.Summary)),
        (New-ResultField 'loader' (Format-ClSummaryText $LoaderRun.Summary)),
        (New-ResultField 'device' $(if ($icdSel) { $icdSel.Name } else { '' })),
        (New-ResultField 'luid' $luid.Text),
        (New-ResultField 'luid_check' $luid.Status),
        (New-ResultField 'expect' $ExpectLuid),
        (New-ResultField 'package' $PackageText)
    )
    if ($luid.Status -eq 'skip') { $fields += New-ResultField 'luid_reason' $luid.Reason }
    if ($problems.Count) { $fields += New-ResultField 'reason' ($problems -join '; ') }
    [pscustomobject]@{ Status = $status; Fields = $fields }
}

# 探针末行折成一段，放进 RESULT 行的字段里。
function Format-ClSummaryText {
    param([object]$Summary)
    if ($null -eq $Summary) { return 'no RESULT line' }
    "pass=$($Summary.Pass) fail=$($Summary.Fail) exit=$($Summary.Exit)"
}

function Invoke-ClItem {
    param([object]$Package, [string]$ProbeDir, [string]$Arch, [string]$DeviceName, [string]$ExpectLuid,
          [int]$TimeoutSec, [string]$OutDir)
    # 读数行放进 Log 由调用处写出：函数返回值只能带回一个对象，直接写出会被 $r = 接走。
    $log = [Collections.Generic.List[string]]::new()

    $log.Add((Format-ClPackageLine $Package))
    # 探针按位宽分名放进驱动包的 opencl\（clprobe-arm64.exe 等，tools\build.ps1 出包时这么放）；
    # 手拷的目录里通常就叫 clprobe.exe。先找带位宽的名字，再找不带的那一个。
    $names = @("clprobe-$Arch.exe", 'clprobe.exe')
    $found = @($names | ForEach-Object { Join-Path $ProbeDir $_ } | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf })
    if (-not $found.Count) {
        return [pscustomobject]@{
            Status = 'fail'
            Log    = $log.ToArray()
            Fields = @((New-ResultField 'reason' "clprobe.exe not found in $ProbeDir (tried: $($names -join ', '))"))
        }
    }
    $exe = $found[0]
    # 加载器取的就是包里的这个文件（<InstallLocation>\<架构>\OpenCLOn12.dll），直连一次用来
    # 区分"包里的实现有问题"与"加载器没找到它"。
    $icdDll = Join-Path (Join-Path $Package.InstallLocation $Arch) 'OpenCLOn12.dll'
    if (-not (Test-Path -LiteralPath $icdDll)) {
        return [pscustomobject]@{
            Status = 'fail'
            Log    = $log.ToArray()
            Fields = @((New-ResultField 'reason' "$icdDll not found"))
        }
    }

    $icdArgs = @('-icd', $icdDll, '-device', $DeviceName)
    $icd = Invoke-Probe $exe $icdArgs $TimeoutSec (Join-Path $OutDir "cl-icd.txt")
    $icdRun = Read-ClProbe $icd.Lines
    $log.Add((Format-ClRunLine 'icd' $icdArgs $icd.Seconds (Format-ClReadout $icdRun)))

    $loaderArgs = @('-loader', '-platform', 'OpenCLOn12')
    $loader = Invoke-Probe $exe $loaderArgs $TimeoutSec (Join-Path $OutDir "cl-loader.txt")
    $loaderRun = Read-ClProbe $loader.Lines
    $log.Add((Format-ClRunLine 'loader' $loaderArgs $loader.Seconds (Format-ClReadout $loaderRun)))

    $r = Get-ClItemResult $icdRun $loaderRun $DeviceName $ExpectLuid "$($Package.Version)"
    # 超时与退出码不进判据函数：它只看探针自己打出来的行。进程没有正常结束时补写原因。
    if ($icd.TimedOut -or $loader.TimedOut) {
        $r = [pscustomobject]@{
            Status = 'fail'
            Fields = @($r.Fields) + @((New-ResultField 'reason' "clprobe timed out after $TimeoutSec s (icd=$($icd.TimedOut) loader=$($loader.TimedOut))"))
        }
    }
    [pscustomobject]@{
        Status = $r.Status
        Log    = $log.ToArray()
        Fields = $r.Fields
    }
}

# ---- 共用的读数 ----

# 文件版本；文件不存在或没有版本资源时返回 "not found"。
function Get-FileVersionText {
    param([string]$Path)
    if (-not $Path -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) { return 'not found' }
    $v = (Get-Item -LiteralPath $Path).VersionInfo
    $t = $v.FileVersion
    if (-not $t) { $t = $v.ProductVersion }
    if (-not $t) { return 'no version resource' }
    return $t.Trim()
}

# 每项开头的两行读数：兼容包版本与 vulkan-1.dll 的文件版本。vk 与 gl 都要打印这两行，
# 判读时与事实对照（加载器版本决定是否按 LUID 给同适配器的两个驱动排序）。
function Format-CompatReadout {
    param([string]$ItemName, [object]$Package, [string]$VulkanText, [string]$VulkanPath)
    $pkgLine = $(if ($Package) {
            "COMPAT $ItemName package version=$($Package.Version) dir=$($Package.InstallLocation)"
        } else {
            "COMPAT $ItemName package version=none dir=-"
        })
    @($pkgLine, "COMPAT $ItemName vulkan-1.dll version=$VulkanText path=$VulkanPath")
}

# ---- vk 一项的运行 ----

# vk 一项的读数行：参数、耗时、RK_D3D12 是否已设、设备数、第一台的设备名与驱动名、
# Dozen 的台数与其中列本适配器的台数。单独成函数以便 -SelfTest 核对写法。
function Format-VkRunLine {
    param([double]$Seconds, [string]$RkD3d12, [object]$Readout)
    "COMPAT vk run args=vkmini secs=$Seconds rk_d3d12=$RkD3d12 devices=$($Readout.Devices) " +
        "first=`"$($Readout.First)`" driver=$($Readout.Driver) dozen=$($Readout.Dozen) dozen_same_adapter=$($Readout.DozenSame)"
}

function Invoke-VkItem {
    param([object]$Package, [string]$VkProbe, [string]$VulkanText, [string]$VulkanDll,
          [int]$TimeoutSec, [string]$OutDir)
    $log = [Collections.Generic.List[string]]::new()
    foreach ($l in @(Format-CompatReadout 'vk' $Package $VulkanText $VulkanDll)) { $log.Add($l) }
    $rk = $(if ([Environment]::GetEnvironmentVariable('RK_D3D12', 'Process')) { 'set' } else { 'unset' })
    if (-not (Test-Path -LiteralPath $VkProbe -PathType Leaf)) {
        return [pscustomobject]@{
            Status = 'fail'
            Log    = $log.ToArray()
            Fields = @((New-ResultField 'reason' "vkmini.exe not found: $VkProbe"))
        }
    }
    $run = Invoke-Probe $VkProbe @() $TimeoutSec (Join-Path $OutDir 'vk.txt')
    $parsed = Read-VkProbe $run.Lines
    $ro = Get-VkOrderReadout $parsed.Devices
    $log.Add((Format-VkRunLine $run.Seconds $rk $ro))
    if ($ro.Note) { $log.Add("COMPAT vk note=$($ro.Note)") }
    $r = Get-VkItemResult $parsed "$($Package.Version)" $VulkanText $rk
    # 超时与退出码不进判据函数：它只看探针自己打出来的行。进程没有正常结束时补写原因。
    if ($run.TimedOut) {
        $r = [pscustomobject]@{
            Status = 'fail'
            Fields = @($r.Fields) + @((New-ResultField 'reason' "vkmini timed out after $TimeoutSec s"))
        }
    }
    [pscustomobject]@{
        Status = $r.Status
        Log    = $log.ToArray()
        Fields = $r.Fields
    }
}

# ---- gl 一项的运行 ----

# 会话 1 的 pwsh 子进程要执行的命令行。参数用单引号包起来，内含的单引号写两遍；
# -SetEnv 不给，wgltri 不需要 D3D12 的环境变量（它走 GL，由 opengl32 选路）。
function ConvertTo-SingleQuoted {
    param([string]$Text)
    "'" + ($Text -replace "'", "''") + "'"
}

function Get-Session1Command {
    param([string]$X8Run1, [string]$Name, [string]$Probe, [string]$ProbeArgs, [int]$TimeoutSec)
    '& ' + (ConvertTo-SingleQuoted $X8Run1) + ' -Name ' + (ConvertTo-SingleQuoted $Name) +
        ' -Probe ' + (ConvertTo-SingleQuoted $Probe) + ' -ProbeArgs ' + (ConvertTo-SingleQuoted $ProbeArgs) +
        " -HardTimeoutSec $TimeoutSec -NoKmd"
}

# x8-run1.ps1 把探针的退出码写成输出文件的最后一行 "X8RUN1_EXIT_<码>"。取不到时返回
# 空串。
function Get-X8ExitCode {
    param([string[]]$Lines)
    foreach ($l in $Lines) {
        $m = [regex]::Match($l, '^X8RUN1_EXIT_(-?\d+)$')
        if ($m.Success) { return [int]$m.Groups[1].Value }
    }
    return ''
}

# gl 一项的读数行：运行方式（x8-run1 或 in-process）、任务名、退出码、渲染器原文。单独成函数以便
# -SelfTest 核对。
function Format-GlRunLine {
    param([string]$Name, $Exit, [object]$Result, [string]$Runner = 'x8-run1')
    "COMPAT gl $Runner name=$Name exit=$(if ("$Exit" -eq '') { 'none' } else { $Exit }) " +
        "renderer=`"$(if ($Result) { $Result.Renderer } else { '' })`""
}

function Invoke-GlItem {
    param([object]$Package, [string]$WglProbe, [string]$X8Run1, [string]$VulkanText, [string]$VulkanDll,
          [int]$TimeoutSec, [string]$OutDir, [switch]$InProcess)
    $log = [Collections.Generic.List[string]]::new()
    foreach ($l in @(Format-CompatReadout 'gl' $Package $VulkanText $VulkanDll)) { $log.Add($l) }
    if (-not (Test-Path -LiteralPath $WglProbe -PathType Leaf)) {
        return [pscustomobject]@{
            Status = 'fail'
            Log    = $log.ToArray()
            Fields = @((New-ResultField 'reason' "wgltri.exe not found: $WglProbe"))
        }
    }
    # -GlInProcess：调用方已在控制台会话里，本进程直接运行 wgltri（-t 是探针自己的看门狗）。
    if ($InProcess) {
        $run = Invoke-Probe $WglProbe @('-t', '60000') $TimeoutSec (Join-Path $OutDir 'gl.txt')
        $res = Get-WglResult $run.Lines
        $log.Add((Format-GlRunLine 'compat-pack-gl' $run.ExitCode $res 'in-process'))
        if ($run.TimedOut) {
            return [pscustomobject]@{
                Status = 'fail'
                Log    = $log.ToArray()
                Fields = @((New-ResultField 'reason' "wgltri timed out after $TimeoutSec s"))
            }
        }
        $r = Get-GlItemResult $res "$($Package.Version)" $VulkanText
        if ($null -eq $res) {
            $r = [pscustomobject]@{
                Status = 'fail'
                Fields = @($r.Fields) + @((New-ResultField 'reason' "no RESULT line in wgltri output (exit=$($run.ExitCode))"))
            }
        }
        return [pscustomobject]@{
            Status = $r.Status
            Log    = $log.ToArray()
            Fields = $r.Fields
        }
    }
    if (-not (Test-Path -LiteralPath $X8Run1 -PathType Leaf)) {
        return [pscustomobject]@{
            Status = 'fail'
            Log    = $log.ToArray()
            Fields = @((New-ResultField 'reason' "session 1 runner not found: $X8Run1"))
        }
    }
    # wgltri 建的是隐藏窗口，屏幕上没有画面；它要在包的 vulkan\ 里跑，GL 的两个 DLL
    # 按 app-local 从 exe 所在目录解析。-t 是探针自己的看门狗，避免卡住时等硬超时。
    $name = 'compat-pack-gl'
    $x8Out = Join-Path 'C:\rock5t\tmp\x8\out' "$name.txt"
    Remove-Item -LiteralPath $x8Out -Force -ErrorAction SilentlyContinue
    $cmd = Get-Session1Command $X8Run1 $name $WglProbe '-t 60000' $TimeoutSec
    $x8Log = Join-Path $OutDir 'gl-x8run1.txt'
    & (Join-Path $PSHOME 'pwsh.exe') -NoProfile -Command $cmd *> $x8Log
    $x8Lines = @(if (Test-Path -LiteralPath $x8Log) { [IO.File]::ReadAllLines($x8Log) } else { @() })
    $lines = @(if (Test-Path -LiteralPath $x8Out) { [IO.File]::ReadAllLines($x8Out) } else { @() })
    $exit = Get-X8ExitCode $lines
    $res = Get-WglResult $lines
    $log.Add((Format-GlRunLine $name $exit $res))
    # 会话 1 没有控制台用户登录时 x8-run1.ps1 不启动任务（它的日志里有 NO CONSOLE USER）：
    # 环境不满足，记 skip 并写原因，不算失败。
    if ($null -eq $res -and @($x8Lines | Where-Object { $_ -match 'NO CONSOLE USER' }).Count) {
        return [pscustomobject]@{
            Status = 'skip'
            Log    = $log.ToArray()
            Fields = @((New-ResultField 'reason' 'session 1 has no logged-on console user'))
        }
    }
    $r = Get-GlItemResult $res "$($Package.Version)" $VulkanText
    if ($null -eq $res) {
        $tail = @($x8Lines | Where-Object { $_ -match 'task state|task done|ERROR:|exit ' } | Select-Object -Last 3) -join ' ; '
        # 读数行原样进 reason 会带引号，破坏 RESULT 行的字段切分：换成单引号并压平空白。
        $tail = ($tail -replace '"', "'") -replace '\s+', ' '
        $r = [pscustomobject]@{
            Status = 'fail'
            Fields = @($r.Fields) + @((New-ResultField 'reason' "no RESULT line in wgltri output (x8-run1 exit=$(if ("$exit" -eq '') { 'none' } else { $exit }); $tail)"))
        }
    }
    [pscustomobject]@{
        Status = $r.Status
        Log    = $log.ToArray()
        Fields = $r.Fields
    }
}


# ---- 电脑上的自测 ----

# 样例 1 是电脑上用 -loader 实际运行的节选（扩展列表省略，原文在
# docs/compute/opencl-testing/clprobe/testing.md 的"输出样例"一节）。样例 2 是同一格式按
# 兼容包的平台名改写的一份：平台名与厂商取 OpenCLOn12 的源码常量（platform.hpp 的 Name、
# Vendor、ICDSuffix）；设备名取开发板上的适配器名，LUID 取本次实测本 GPU 的 0:97d3。
# OpenCLOn12 的平台按 DXCore 的 D3D12_CORE_COMPUTE 属性列适配器，一个适配器一个设备
# [参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp:138-145]。开发板上这一
# 属性列两个适配器（本 GPU 与 Basic Render Driver，d3d12_core_compute count=2），所以样例是
# 一个平台两个设备。第二个设备只保留解析用到的行。
# 样例 3 是电脑上没有实现时的真实输出。样例 4 把两个设备的次序对调，用来核对 -device 选中
# 第二个设备时 context 行打印的下标。样例 5 是 -loader 选到 rusticl、OpenCLOn12 只在平台
# 列表里的情形：平台归属判据必须判它失败。五个样例都不跑程序、不连开发板。
function Get-SelfTestSamples {
    [pscustomobject]@{
        Loader = @(
            'mode=loader dll=OpenCL.dll'
            '== load'
            '   module C:\WINDOWS\SYSTEM32\OpenCL.dll'
            '   clGetPlatformInfo                      00007FFA1ECF24A0 (module export)'
            'TEST load PASS'
            '== platforms'
            '   2 platform(s)'
            'platform[0] name=NVIDIA CUDA'
            '   vendor     NVIDIA Corporation'
            '   version    OpenCL 3.0 CUDA 13.1.123'
            '   profile    FULL_PROFILE'
            '   icd suffix NV'
            '   extensions cl_khr_global_int32_base_atomics ...'
            'TEST platforms PASS'
            '   modules: no RusticlOpenCL* module is loaded in this process'
            '== devices'
            '   platform[0]: 1 device(s)'
            'device[0.0] name=NVIDIA GeForce RTX 4070 SUPER'
            '   vendor               NVIDIA Corporation'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 3.0 CUDA'
            '   driver version       591.86'
            '   opencl c version     OpenCL C 1.2'
            '   max compute units    56'
            '   max work group size  1024'
            '   max work item sizes  1024 1024 64'
            '   local memory         49152 bytes (CL_LOCAL)'
            '   global memory        12878086144 bytes (12281 MiB)'
            '   max mem alloc        3219521536 bytes'
            '   extensions           cl_khr_global_int32_base_atomics ...'
            'TEST devices PASS'
            '== context'
            '   context 000001E60A18ED00 queue 000001E60AC0A970 (platform[0] device[0])'
            'TEST context PASS'
            '== build'
            '   build time 1178.1 ms (clBuildProgram)'
            'TEST build PASS'
            '== vecadd'
            '   N=1000000 elements, global=1000000 local=64 groups=15625'
            '   mismatches 0 of 1000000'
            'TEST vecadd PASS'
            'RESULT pass=6 fail=0 exit=0'
        )
        IcdOn12 = @(
            'mode=icd dll=C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe\arm64\OpenCLOn12.dll'
            '== load'
            '   module C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe\arm64\OpenCLOn12.dll'
            'TEST load PASS'
            '== platforms'
            '   1 platform(s)'
            'platform[0] name=OpenCLOn12'
            '   vendor     Microsoft'
            '   version    OpenCL 1.2 D3D12 Implementation'
            '   profile    FULL_PROFILE'
            '   icd suffix oclon12'
            '   extensions cl_khr_icd cl_khr_extended_versioning ...'
            'TEST platforms PASS'
            '   modules: no RusticlOpenCL* module is loaded in this process'
            '== devices'
            '   platform[0]: 2 device(s)'
            'device[0.0] name=RK3588 GPU'
            '   vendor               Microsoft'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 1.2 D3D12 Implementation'
            '   driver version       1.1.0'
            '   opencl c version     OpenCL C 1.2 '
            '   max compute units    4'
            '   max work group size  1024'
            '   max work item sizes  1024 1024 64'
            '   local memory         32768 bytes (CL_LOCAL)'
            '   global memory        12878086144 bytes (12281 MiB)'
            '   max mem alloc        3219521536 bytes'
            '   extensions           cl_khr_global_int32_base_atomics cl_khr_il_program ...'
            'device[0.1] name=Microsoft Basic Render Driver'
            '   vendor               Microsoft'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 1.2 D3D12 Implementation'
            '   extensions           cl_khr_global_int32_base_atomics cl_khr_il_program ...'
            'TEST devices PASS'
            '== context'
            '   context 000001E60A18ED00 queue 000001E60AC0A970 (platform[0] device[0])'
            'TEST context PASS'
            '== build'
            '   build time 240.5 ms (clBuildProgram)'
            'TEST build PASS'
            '== vecadd'
            '   N=1000000 elements, global=1000000 local=64 groups=15625'
            '   mismatches 0 of 1000000'
            'TEST vecadd PASS'
            'RESULT pass=6 fail=0 exit=0'
        )
        LoaderOn12 = @(
            'mode=loader dll=OpenCL.dll'
            '== load'
            '   module C:\WINDOWS\SYSTEM32\OpenCL.dll'
            'TEST load PASS'
            '== platforms'
            '   2 platform(s)'
            'platform[0] name=rusticl'
            '   vendor     Mesa/X.org'
            '   version    OpenCL 3.0 '
            '   profile    FULL_PROFILE'
            '   icd suffix rusticl'
            '   extensions cl_khr_icd cl_khr_device_uuid ...'
            'platform[1] name=OpenCLOn12'
            '   vendor     Microsoft'
            '   version    OpenCL 1.2 D3D12 Implementation'
            '   profile    FULL_PROFILE'
            '   icd suffix oclon12'
            '   extensions cl_khr_icd cl_khr_extended_versioning ...'
            'TEST platforms PASS'
            '   platform filter "OpenCLOn12": 1 of 2 platform(s)'
            '   modules: no RusticlOpenCL* module is loaded in this process'
            '== devices'
            '   platform[1]: 2 device(s)'
            'device[1.0] name=RK3588 GPU'
            '   vendor               Microsoft'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 1.2 D3D12 Implementation'
            '   driver version       1.1.0'
            '   opencl c version     OpenCL C 1.2 '
            '   max compute units    4'
            '   max work group size  1024'
            '   max work item sizes  1024 1024 64'
            '   local memory         32768 bytes (CL_LOCAL)'
            '   global memory        12878086144 bytes (12281 MiB)'
            '   max mem alloc        3219521536 bytes'
            '   extensions           cl_khr_global_int32_base_atomics cl_khr_il_program ...'
            'device[1.1] name=Microsoft Basic Render Driver'
            '   vendor               Microsoft'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 1.2 D3D12 Implementation'
            '   extensions           cl_khr_global_int32_base_atomics cl_khr_il_program ...'
            'TEST devices PASS'
            '== context'
            '   context 000001E60A18ED00 queue 000001E60AC0A970 (platform[1] device[0])'
            'TEST context PASS'
            '== build'
            '   build time 240.5 ms (clBuildProgram)'
            'TEST build PASS'
            '== vecadd'
            '   N=1000000 elements, global=1000000 local=64 groups=15625'
            '   mismatches 0 of 1000000'
            'TEST vecadd PASS'
            'RESULT pass=6 fail=0 exit=0'
        )
        # 同一平台两个设备、-device 选中第二个（这里把次序对调，本 GPU 排在 device[0.1]）：
        # 核对 context 行打印的是选中的下标，不写死 device[0]。
        IcdSecond = @(
            'mode=icd dll=C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe\arm64\OpenCLOn12.dll'
            '== load'
            '   module C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe\arm64\OpenCLOn12.dll'
            'TEST load PASS'
            '== platforms'
            '   1 platform(s)'
            'platform[0] name=OpenCLOn12'
            '   vendor     Microsoft'
            '   version    OpenCL 1.2 D3D12 Implementation'
            '   profile    FULL_PROFILE'
            '   icd suffix oclon12'
            '   extensions cl_khr_icd cl_khr_extended_versioning ...'
            'TEST platforms PASS'
            '   modules: no RusticlOpenCL* module is loaded in this process'
            '== devices'
            '   platform[0]: 2 device(s)'
            'device[0.0] name=Microsoft Basic Render Driver'
            '   vendor               Microsoft'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 1.2 D3D12 Implementation'
            '   extensions           cl_khr_global_int32_base_atomics cl_khr_il_program ...'
            'device[0.1] name=RK3588 GPU'
            '   vendor               Microsoft'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 1.2 D3D12 Implementation'
            '   driver version       1.1.0'
            '   extensions           cl_khr_global_int32_base_atomics cl_khr_il_program ...'
            'TEST devices PASS'
            '== context'
            '   context 000001E60A18ED00 queue 000001E60AC0A970 (platform[0] device[1])'
            'TEST context PASS'
            '== build'
            '   build time 240.5 ms (clBuildProgram)'
            'TEST build PASS'
            '== vecadd'
            '   N=1000000 elements, global=1000000 local=64 groups=15625'
            '   mismatches 0 of 1000000'
            'TEST vecadd PASS'
            'RESULT pass=6 fail=0 exit=0'
        )
        # -loader 的 -platform 选到 rusticl，OpenCLOn12 只出现在打印出的平台列表里：
        # 平台归属判据必须看选中的那个平台，不能看列表里有没有这个名字。
        LoaderRusticl = @(
            'mode=loader dll=OpenCL.dll'
            '== load'
            '   module C:\WINDOWS\SYSTEM32\OpenCL.dll'
            'TEST load PASS'
            '== platforms'
            '   2 platform(s)'
            'platform[0] name=rusticl'
            '   vendor     Mesa/X.org'
            '   version    OpenCL 3.0 '
            '   profile    FULL_PROFILE'
            '   icd suffix rusticl'
            '   extensions cl_khr_icd cl_khr_device_uuid ...'
            'platform[1] name=OpenCLOn12'
            '   vendor     Microsoft'
            '   version    OpenCL 1.2 D3D12 Implementation'
            '   profile    FULL_PROFILE'
            '   icd suffix oclon12'
            '   extensions cl_khr_icd cl_khr_extended_versioning ...'
            'TEST platforms PASS'
            '   platform filter "rusticl": 1 of 2 platform(s)'
            '   modules: no RusticlOpenCL* module is loaded in this process'
            '== devices'
            '   platform[0]: 1 device(s)'
            'device[0.0] name=RK3588 GPU'
            '   vendor               Mesa/X.org'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 3.0 '
            '   driver version       26.0.8'
            '   extensions           cl_khr_icd cl_khr_device_uuid ...'
            'TEST devices PASS'
            '== context'
            '   context 000001E60A18ED00 queue 000001E60AC0A970 (platform[0] device[0])'
            'TEST context PASS'
            '== build'
            '   build time 1178.1 ms (clBuildProgram)'
            'TEST build PASS'
            '== vecadd'
            '   N=1000000 elements, global=1000000 local=64 groups=15625'
            '   mismatches 0 of 1000000'
            'TEST vecadd PASS'
            'RESULT pass=6 fail=0 exit=0'
        )
        NativeOn12 = @(
            'mode=loader dll=OpenCL.dll'
            '== load'
            '   module C:\WINDOWS\SYSTEM32\OpenCL.dll'
            'TEST load PASS'
            '== platforms'
            '   2 platform(s)'
            'platform[0] name=rusticl'
            '   vendor     Mesa/X.org'
            '   version    OpenCL 3.0 '
            '   profile    FULL_PROFILE'
            '   icd suffix rusticl'
            '   extensions cl_khr_icd cl_khr_device_uuid ...'
            'platform[1] name=OpenCLOn12'
            '   vendor     Microsoft'
            '   version    OpenCL 1.2 D3D12 Implementation'
            '   profile    FULL_PROFILE'
            '   icd suffix oclon12'
            '   extensions cl_khr_icd cl_khr_extended_versioning ...'
            'TEST platforms PASS'
            '== devices'
            '   platform[0]: 1 device(s)'
            'device[0.0] name=RK3588 GPU'
            '   vendor               Mesa/X.org'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 3.0 '
            '   driver version       26.0.8'
            '   opencl c version     OpenCL C 3.0 '
            '   max compute units    4'
            '   max work group size  256'
            '   max work item sizes  256 256 256'
            '   local memory         32768 bytes (CL_LOCAL)'
            '   global memory        12878086144 bytes (12281 MiB)'
            '   max mem alloc        3219521536 bytes'
            '   extensions           cl_khr_icd cl_khr_device_uuid ...'
            '   luid                 0x00000000:0x000097d3 valid=1'
            '   platform[1]: 1 device(s)'
            'device[1.0] name=RK3588 GPU'
            '   vendor               Microsoft'
            '   type                 GPU (0x00000004)'
            '   version              OpenCL 1.2 D3D12 Implementation'
            '   driver version       1.1.0'
            '   extensions           cl_khr_global_int32_base_atomics cl_khr_il_program ...'
            'TEST devices PASS'
            '== context'
            '   context 000001E60A18ED00 queue 000001E60AC0A970 (platform[1] device[0])'
            'TEST context PASS'
            '== build'
            '   build time 240.5 ms (clBuildProgram)'
            'TEST build PASS'
            '== vecadd'
            'TEST vecadd PASS'
            'RESULT pass=6 fail=0 exit=0'
        )
        Failed = @(
            'mode=icd dll=C:\nope\nothere.dll'
            '== load'
            '   FAIL step=LoadLibraryW object=C:\nope\nothere.dll param=-icd werr=126 (Win32 error)'
            'TEST load FAIL'
            'TEST platforms FAIL'
            '   not run: load failed'
            'TEST devices FAIL'
            '   not run: load failed'
            'TEST context FAIL'
            '   not run: load failed'
            'TEST build FAIL'
            '   not run: load failed'
            'TEST vecadd FAIL'
            '   not run: load failed'
            'RESULT pass=0 fail=6 exit=1'
        )
        # vkmini 的设备块，格式照 vkmini.c 的 print_device。driverID 按 driver_id_str 打印枚举名
        # 的后缀（"MESA_PANVK"、"MESA_DOZEN"），不写 "VK_DRIVER_ID_" 前缀。driverName 的常量取
        # PanVK 的 "panvk"（panvk_vX_physical_device.c 的 driverName 常量）与 Dozen 的 "Dozen"（dzn_device.c 的常量）；
        # Dozen 的 deviceName 是 "Microsoft Direct3D12 (<D3D12 适配器描述>)"（dzn_device.c 的 deviceName 常量），
        # WARP 那一台的描述是 "Microsoft Basic Render Driver"（DXCore 列表里另一项）。第一个
        # 设备名 "Mali-G610 MC4" 是开发板实测（docs/opengl/zink/window/testing.md 的 GL_RENDERER）。
        # 样例 1：PanVK 在前，本适配器的 Dozen 与 WARP 的 Dozen 都在它之后。
        VkPanvkFirst = @(
            'vkmini: loaded C:\WINDOWS\System32\vulkan-1.dll'
            '== device 0'
            '  deviceName:      Mali-G610 MC4'
            '  apiVersion:      1.3.310 (0x00403100)'
            '  driverVersion:   0x01000000 (as VK_MAKE_VERSION: 1.0.0)'
            '  vendorID:        0x13b5'
            '  deviceID:        0x00000000'
            '  deviceType:      integrated GPU (1)'
            '  driverID:        MESA_PANVK (17)'
            '  driverName:      panvk'
            '  driverInfo:      Mesa 26.0.8 (git-837faf365e)'
            '  limits:'
            '    maxComputeWorkGroupInvocations   1024'
            '== device 1'
            '  deviceName:      Microsoft Direct3D12 (RK3588 GPU)'
            '  apiVersion:      1.1.287 (0x0040110f)'
            '  driverVersion:   0x00000001 (as VK_MAKE_VERSION: 0.0.1)'
            '  vendorID:        0xffff'
            '  deviceID:        0xffff'
            '  deviceType:      integrated GPU (1)'
            '  driverID:        MESA_DOZEN (18)'
            '  driverName:      Dozen'
            '  driverInfo:      Mesa 26.0.8 (git-837faf365e)'
            '== device 2'
            '  deviceName:      Microsoft Direct3D12 (Microsoft Basic Render Driver)'
            '  apiVersion:      1.1.287 (0x0040110f)'
            '  vendorID:        0xffff'
            '  deviceID:        0xffff'
            '  deviceType:      CPU (4)'
            '  driverID:        MESA_DOZEN (18)'
            '  driverName:      Dozen'
            'RESULT devices=3 mali=1 exit=0'
        )
        # 样例 2：次序相反，本适配器的 Dozen 排在第一台，判据必须失败。另有 WARP 的 Dozen：
        # 按适配器描述认，本适配器的台数只能是 1，WARP 那一台不计入。
        VkDozenFirst = @(
            '== device 0'
            '  deviceName:      Microsoft Direct3D12 (RK3588 GPU)'
            '  vendorID:        0xffff'
            '  deviceID:        0xffff'
            '  deviceType:      integrated GPU (1)'
            '  driverID:        MESA_DOZEN (18)'
            '  driverName:      Dozen'
            '== device 1'
            '  deviceName:      Microsoft Direct3D12 (Microsoft Basic Render Driver)'
            '  vendorID:        0xffff'
            '  deviceID:        0xffff'
            '  deviceType:      CPU (4)'
            '  driverID:        MESA_DOZEN (18)'
            '  driverName:      Dozen'
            '== device 2'
            '  deviceName:      Mali-G610 MC4'
            '  vendorID:        0x13b5'
            '  deviceID:        0x00000000'
            '  deviceType:      integrated GPU (1)'
            '  driverID:        MESA_PANVK (17)'
            '  driverName:      panvk'
            'RESULT devices=3 mali=1 exit=0'
        )
        # 样例 3：兼容包没有为 Vulkan 列出 Dozen（RK_D3D12 不设时的预期），不判失败。
        VkNoDozen = @(
            '== device 0'
            '  deviceName:      Mali-G610 MC4'
            '  vendorID:        0x13b5'
            '  deviceID:        0x00000000'
            '  driverID:        MESA_PANVK (17)'
            '  driverName:      panvk'
            'RESULT devices=1 mali=1 exit=0'
        )
        # wgltri 的末行，格式照 wgltri.c 的 finish。zink 那一行是开发板实测的 GL_RENDERER
        # （docs/opengl/zink/window/testing.md）；D3D12 那一行是 GLOn12 的渲染器写法。
        WglZink = @(
            '[     1.234 ms] loader                             ok'
            'GL_VENDOR Mesa'
            'GL_RENDERER zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))'
            'GL_VERSION 2.1 Mesa 26.0.8 (git-837faf365e)'
            'RESULT pass=5 fail=0 exit=0 renderer="zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))"'
        )
        WglD3D12 = @(
            'GL_RENDERER D3D12 (RK3588 GPU)'
            'RESULT pass=3 fail=2 exit=1 renderer="D3D12 (RK3588 GPU)"'
        )
        WglNone = @(
            'GL_RENDERER GDI Generic'
            'RESULT pass=3 fail=2 exit=1 renderer="GDI Generic"'
        )
    }
}

function Add-SelfCheck {
    param([string]$Name, $Want, $Got)
    $script:checks.Add([pscustomobject]@{ Name = $Name; Ok = ("$Want" -eq "$Got"); Want = "$Want"; Got = "$Got" })
}

function Invoke-SelfTest {
    $s = Get-SelfTestSamples

    $run = Read-ClProbe $s.Loader
    # 这份样例是节选：文档的原文只完整列出 platform[0]，Intel 那一段省略了。
    Add-SelfCheck 'loader.platforms' 1 $run.Platforms.Count
    Add-SelfCheck 'loader.platform-names' 'NVIDIA CUDA' (@($run.Platforms | ForEach-Object { $_.Name }) -join ',')
    Add-SelfCheck 'loader.platform0-vendor' 'NVIDIA Corporation' $run.Platforms[0].Vendor
    Add-SelfCheck 'loader.platform0-version' 'OpenCL 3.0 CUDA 13.1.123' $run.Platforms[0].Version
    Add-SelfCheck 'loader.platform0-suffix' 'NV' $run.Platforms[0].Suffix
    Add-SelfCheck 'loader.devices' 1 $run.Devices.Count
    Add-SelfCheck 'loader.device-name' 'NVIDIA GeForce RTX 4070 SUPER' $run.Devices[0].Name
    Add-SelfCheck 'loader.device-luid-absent' '' $run.Devices[0].Luid
    Add-SelfCheck 'loader.selected' '0/0' ("$($run.Selected.Platform)/$($run.Selected.Device)")
    Add-SelfCheck 'loader.vecadd' 'PASS' $run.Tests['vecadd']
    Add-SelfCheck 'loader.summary' '6/0/0' ("$($run.Summary.Pass)/$($run.Summary.Fail)/$($run.Summary.Exit)")
    Add-SelfCheck 'loader.no-openclon12' 1 @(Get-ClRunProblems $run 'GeForce' 'OpenCLOn12').Count
    Add-SelfCheck 'loader.missing-name' 1 @(Get-ClRunProblems $run 'NoSuchGpu' 'NVIDIA').Count

    $icd = Read-ClProbe $s.IcdOn12
    Add-SelfCheck 'icd.platform-name' 'OpenCLOn12' $icd.Platforms[0].Name
    Add-SelfCheck 'icd.platform-suffix' 'oclon12' $icd.Platforms[0].Suffix
    # OpenCLOn12 在开发板上是一个平台两个设备（DXCore 的 d3d12_core_compute 列本 GPU 与 WARP）。
    Add-SelfCheck 'icd.devices' 2 $icd.Devices.Count
    Add-SelfCheck 'icd.device-name' 'RK3588 GPU' $icd.Devices[0].Name
    Add-SelfCheck 'icd.device1-name' 'Microsoft Basic Render Driver' $icd.Devices[1].Name
    Add-SelfCheck 'icd.device1-index' 1 $icd.Devices[1].Index
    Add-SelfCheck 'icd.device-luid-absent' '' $icd.Devices[0].Luid
    Add-SelfCheck 'icd.selected' '0/0' ("$($icd.Selected.Platform)/$($icd.Selected.Device)")
    Add-SelfCheck 'icd.problems-none' 0 @(Get-ClRunProblems $icd 'RK3588' 'OpenCLOn12').Count

    # 同一平台两个设备、-device 选中第二个：context 行报的下标要与选中的设备一致。
    $icdSecond = Read-ClProbe $s.IcdSecond
    Add-SelfCheck 'icdsecond.devices' 2 $icdSecond.Devices.Count
    Add-SelfCheck 'icdsecond.selected' '0/1' ("$($icdSecond.Selected.Platform)/$($icdSecond.Selected.Device)")
    Add-SelfCheck 'icdsecond.selected-name' 'RK3588 GPU' (Get-ClSelectedDeviceInfo $icdSecond).Name
    Add-SelfCheck 'icdsecond.problems-none' 0 @(Get-ClRunProblems $icdSecond 'RK3588' 'OpenCLOn12').Count

    $loaderOn12 = Read-ClProbe $s.LoaderOn12
    Add-SelfCheck 'loaderon12.platform-names' 'rusticl,OpenCLOn12' (@($loaderOn12.Platforms | ForEach-Object { $_.Name }) -join ',')
    Add-SelfCheck 'loaderon12.devices' 2 $loaderOn12.Devices.Count
    Add-SelfCheck 'loaderon12.device1-name' 'Microsoft Basic Render Driver' $loaderOn12.Devices[1].Name
    Add-SelfCheck 'loaderon12.selected' '1/0' ("$($loaderOn12.Selected.Platform)/$($loaderOn12.Selected.Device)")
    Add-SelfCheck 'loaderon12.problems-none' 0 @(Get-ClRunProblems $loaderOn12 'RK3588' 'OpenCLOn12').Count

    # -loader 选中 rusticl、OpenCLOn12 只在打印出的平台列表里：平台归属判据必须判它失败。
    $loaderRusticl = Read-ClProbe $s.LoaderRusticl
    Add-SelfCheck 'loader-rusticl.selected' '0/0' ("$($loaderRusticl.Selected.Platform)/$($loaderRusticl.Selected.Device)")
    Add-SelfCheck 'loader-rusticl.problems' 1 @(Get-ClRunProblems $loaderRusticl 'RK3588' 'OpenCLOn12').Count
    Add-SelfCheck 'loader-rusticl.reason' 1 @(Get-ClRunProblems $loaderRusticl 'RK3588' 'OpenCLOn12' |
            Where-Object { $_ -eq 'selected platform rusticl does not contain OpenCLOn12' }).Count

    # 同一个平台里两个设备名都含子串时判失败，不静默取第一个（同名的虚拟显示器就是这样）。
    $native = Read-ClProbe $s.NativeOn12
    Add-SelfCheck 'native.devices' 2 $native.Devices.Count
    Add-SelfCheck 'native.device0-luid' '0x00000000:0x000097d3' $native.Devices[0].Luid
    Add-SelfCheck 'native.device0-luid-valid' '1' $native.Devices[0].LuidValid
    Add-SelfCheck 'native.device1-luid-absent' '' $native.Devices[1].Luid
    Add-SelfCheck 'native.ambiguous' 1 (@(Get-ClRunProblems $native 'RK3588' 'OpenCLOn12') -match '^2 devices match RK3588$').Count
    Add-SelfCheck 'native.selected-device1' 'RK3588 GPU' (Get-ClSelectedDeviceInfo $native).Name

    $failed = Read-ClProbe $s.Failed
    Add-SelfCheck 'failed.no-summary-null' $false ($null -eq $failed.Summary)
    Add-SelfCheck 'failed.summary-exit' 1 $failed.Summary.Exit
    Add-SelfCheck 'failed.load' 'FAIL' $failed.Tests['load']
    # 四项问题：末行 exit=1、vecadd 没有 PASS、没有 OpenCLOn12 平台、没有选中设备。
    Add-SelfCheck 'failed.problems' 4 @(Get-ClRunProblems $failed 'RK3588' 'OpenCLOn12').Count

    Add-SelfCheck 'luid.hex-both-prefix' '00000000:000097d3' (ConvertTo-LuidText '0x00000000:0x000097d3')
    Add-SelfCheck 'luid.hex-no-prefix' '00000000:000097d3' (ConvertTo-LuidText '00000000:000097d3')
    Add-SelfCheck 'luid.garbage' '' (ConvertTo-LuidText 'not-a-luid')
    Add-SelfCheck 'luid.same' 'pass' (Get-ClLuidVerdict '0x00000000:0x000097d3' '0x00000000:0x000097d3' '').Status
    Add-SelfCheck 'luid.differ' 'fail' (Get-ClLuidVerdict '0x00000000:0x000097d3' '0x00000000:0x00014c6e' '').Status
    Add-SelfCheck 'luid.absent' 'skip' (Get-ClLuidVerdict '' '' '').Status
    Add-SelfCheck 'luid.expect-match' 'pass' (Get-ClLuidVerdict '' '0x00000000:0x000097d3' '0:0x97d3').Status
    Add-SelfCheck 'luid.expect-mismatch' 'fail' (Get-ClLuidVerdict '' '0x00000000:0x000097d3' '0x00000000:0x00014c6e').Status
    Add-SelfCheck 'luid.expect-absent' 'skip' (Get-ClLuidVerdict '' '' '0x00000000:0x000097d3').Status

    $item = Get-ClItemResult $icd $loaderOn12 'RK3588' '' '1.2608.3.0'
    Add-SelfCheck 'item.pass' 'pass' $item.Status
    Add-SelfCheck 'item.luid-skip' 'luid_check=skip' (@($item.Fields) -match '^luid_check=')[0]
    Add-SelfCheck 'item.no-reason' 0 @($item.Fields | Where-Object { $_ -like 'reason=*' }).Count
    # 设备报 LUID 时与 -ExpectLuid 比较：0x14c6e 是开发板上同名虚拟显示器的 LUID。
    # 只给 device[0.0] 一段补一行 luid，第二个设备保持不报。
    $icdLuidLines = [Collections.Generic.List[string]]::new()
    $inDevice0 = $false
    $luidAdded = $false
    foreach ($l in $s.IcdOn12) {
        $icdLuidLines.Add($l)
        if ($l.StartsWith('device[')) {
            $inDevice0 = $l.StartsWith('device[0.0]')
            continue
        }
        if ($inDevice0 -and -not $luidAdded -and $l.StartsWith('   extensions')) {
            $icdLuidLines.Add('   luid                 0x00000000:0x00014c6e valid=1')
            $luidAdded = $true
        }
    }
    $icdLuid = Read-ClProbe $icdLuidLines.ToArray()
    Add-SelfCheck 'icdluid.device-luid' '0x00000000:0x00014c6e' $icdLuid.Devices[0].Luid
    Add-SelfCheck 'icdluid.device1-luid-absent' '' $icdLuid.Devices[1].Luid
    Add-SelfCheck 'icdluid.match' 'pass' (Get-ClItemResult $icdLuid $loaderOn12 'RK3588' '0x00000000:0x00014c6e' '1.2608.3.0').Status
    $itemBad = Get-ClItemResult $icdLuid $loaderOn12 'RK3588' '0x00000000:0x000097d3' '1.2608.3.0'
    Add-SelfCheck 'icdluid.mismatch' 'fail' $itemBad.Status
    Add-SelfCheck 'icdluid.mismatch-reason' 1 @($itemBad.Fields -match '^reason=.*luid').Count
    $itemLoaderBad = Get-ClItemResult $icd $failed 'RK3588' '' '1.2608.3.0'
    Add-SelfCheck 'item.loader-fail' 'fail' $itemLoaderBad.Status

    # 读数行由调用处写出：走一遍真实的调用路径。探针目录里没有 clprobe.exe 时 Invoke-ClItem
    # 只产出包一行就返回 fail，Write-ClItemLog 把它写到输出流（主流程同样这样调用）。
    $noProbe = Join-Path (Join-Path $OutDir 'no-such-probe') 'bin'
    $noPkg = [pscustomobject]@{ Version = '1.2608.3.0'; InstallLocation = (Join-Path $noProbe 'pkg') }
    $noItem = Invoke-ClItem $noPkg $noProbe 'arm64' 'RK3588' '' 5 $noProbe
    Add-SelfCheck 'log.item-fail' 'fail' $noItem.Status
    $logLines = @(Write-ClItemLog $noItem)
    Add-SelfCheck 'log.lines' 1 $logLines.Count
    Add-SelfCheck 'log.package-line' (Format-ClPackageLine $noPkg) $logLines[0]
    # 两份列表都要真的出现在行里：平台列表按平台名，设备列表按"平台下标:设备名"。
    Add-SelfCheck 'log.icd-line' ('COMPAT cl icd args=-icd C:\pkg\arm64\OpenCLOn12.dll -device RK3588 secs=1.2 ' +
        'platforms=OpenCLOn12 devices=0:RK3588 GPU; 0:Microsoft Basic Render Driver') `
        (Format-ClRunLine 'icd' @('-icd', 'C:\pkg\arm64\OpenCLOn12.dll', '-device', 'RK3588') 1.2 (Format-ClReadout $icd))
    Add-SelfCheck 'log.loader-line' ('COMPAT cl loader args=-loader -platform OpenCLOn12 secs=0.4 ' +
        'platforms=rusticl,OpenCLOn12 devices=1:RK3588 GPU; 1:Microsoft Basic Render Driver') `
        (Format-ClRunLine 'loader' @('-loader', '-platform', 'OpenCLOn12') 0.4 (Format-ClReadout $loaderOn12))

    # vk：PanVK 在前、Dozen 在后为通过。
    $vk = Read-VkProbe $s.VkPanvkFirst
    Add-SelfCheck 'vk.devices' 3 $vk.Devices.Count
    Add-SelfCheck 'vk.first-name' 'Mali-G610 MC4' $vk.Devices[0].DeviceName
    Add-SelfCheck 'vk.first-driver' 'panvk' $vk.Devices[0].DriverName
    Add-SelfCheck 'vk.vendor' '0x13b5' $vk.Devices[0].VendorID
    Add-SelfCheck 'vk.dozen-count' 2 @(Get-VkDozenDevices $vk.Devices).Count
    Add-SelfCheck 'vk.dozen-same-adapter' 1 (Get-VkOrderReadout $vk.Devices).DozenSame
    Add-SelfCheck 'vk.order' 'panvk-first' (Get-VkOrderReadout $vk.Devices).Order
    Add-SelfCheck 'vk.mali' 1 $vk.Summary.Mali
    Add-SelfCheck 'vk.panvk-first-problems' 0 @(Get-VkOrderProblems $vk.Devices).Count
    $vkOk = Get-VkItemResult $vk '1.2608.3.0' '1.3.300.0' 'unset'
    Add-SelfCheck 'vk.panvk-first-status' 'pass' $vkOk.Status
    Add-SelfCheck 'vk.no-reason' 0 @($vkOk.Fields | Where-Object { $_ -like 'reason=*' }).Count

    # vk：次序相反（Dozen 在第一台）必须失败，原因写第一台的读数。
    $vkBac = Read-VkProbe $s.VkDozenFirst
    Add-SelfCheck 'vk.dozen-first-problems' 1 @(Get-VkOrderProblems $vkBac.Devices).Count
    Add-SelfCheck 'vk.dozen-first-reason' 1 @(Get-VkOrderProblems $vkBac.Devices |
            Where-Object { $_ -match "^first device is 'Microsoft Direct3D12 \(RK3588 GPU\)' with driverName 'Dozen', expected panvk$" }).Count
    Add-SelfCheck 'vk.dozen-first-status' 'fail' (Get-VkItemResult $vkBac '1.2608.3.0' '1.3.300.0' 'unset').Status
    Add-SelfCheck 'vk.dozen-first-field' 1 @((Get-VkItemResult $vkBac '1.2608.3.0' '1.3.300.0' 'unset').Fields |
            Where-Object { $_ -like 'order=first-not-panvk' }).Count
    # 型号读数取自 panvk 那一台；Dozen 两台，按适配器描述认，列本适配器的只有 1 台。
    Add-SelfCheck 'vk.dozen-first-dozen-count' 2 @(Get-VkDozenDevices $vkBac.Devices).Count
    Add-SelfCheck 'vk.dozen-first-model' 'Mali-G610' (Get-VkOrderReadout $vkBac.Devices).Model
    Add-SelfCheck 'vk.dozen-first-same-adapter' 1 (Get-VkOrderReadout $vkBac.Devices).DozenSame
    # 没有 panvk 设备时取不到型号；列本适配器的 Dozen 照样按适配器描述认。没给适配器子串时写 unknown。
    $vkNoPanvk = @([pscustomobject]@{
            DeviceName = 'Microsoft Direct3D12 (RK3588 GPU)'; DriverName = 'Dozen'
        })
    Add-SelfCheck 'vk.no-panvk-model' '' (Get-VkDeviceModel $vkNoPanvk)
    Add-SelfCheck 'vk.no-panvk-same-adapter' 1 (Get-VkOrderReadout $vkNoPanvk).DozenSame
    Add-SelfCheck 'vk.no-adapter-same-adapter' 'unknown' (Get-VkOrderReadout $vkNoPanvk '').DozenSame

    # vk：没有 Dozen 时只记读数，不判失败。
    $vkNone = Read-VkProbe $s.VkNoDozen
    Add-SelfCheck 'vk.no-dozen-problems' 0 @(Get-VkOrderProblems $vkNone.Devices).Count
    Add-SelfCheck 'vk.no-dozen-note' 'Dozen is not listed for this adapter' (Get-VkOrderReadout $vkNone.Devices).Note
    Add-SelfCheck 'vk.no-dozen-status' 'pass' (Get-VkItemResult $vkNone '1.2608.3.0' '1.3.300.0' 'unset').Status

    # vk：崩溃时标准输出只有设备块、没有 RESULT 行（崩溃与 abort 的 RESULT devices=? … 写在
    # 标准错误，脚本只读标准输出），解析不到末行，判失败。
    $vkCrash = Read-VkProbe @(
        '== device 0'
        '  deviceName:      Mali-G610 MC4'
        '  driverName:      panvk'
    )
    Add-SelfCheck 'vk.crash-summary' $true ($null -eq $vkCrash.Summary)
    Add-SelfCheck 'vk.crash-status' 'fail' (Get-VkItemResult $vkCrash '1.2608.3.0' '1.3.300.0' 'set').Status
    Add-SelfCheck 'vk.crash-reason' 1 @((Get-VkItemResult $vkCrash '1.2608.3.0' '1.3.300.0' 'set').Fields |
            Where-Object { $_ -like 'reason="no RESULT line"' }).Count

    # gl：渲染器含 zink 通过；含 D3D12 失败（GLOn12 盖过原生 ICD）；都不含也失败。
    $glZink = Get-GlItemResult (Get-WglResult $s.WglZink) '1.2608.3.0' '1.3.300.0'
    Add-SelfCheck 'gl.zink-renderer' 'zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))' (Get-WglResult $s.WglZink).Renderer
    Add-SelfCheck 'gl.zink-status' 'pass' $glZink.Status
    Add-SelfCheck 'gl.zink-no-reason' 0 @($glZink.Fields | Where-Object { $_ -like 'reason=*' }).Count
    $glD3d12 = Get-GlItemResult (Get-WglResult $s.WglD3D12) '1.2608.3.0' '1.3.300.0'
    Add-SelfCheck 'gl.d3d12-status' 'fail' $glD3d12.Status
    Add-SelfCheck 'gl.d3d12-reason' 1 @($glD3d12.Fields -match '^reason=.*D3D12').Count
    Add-SelfCheck 'gl.none-status' 'fail' (Get-GlItemResult (Get-WglResult $s.WglNone) '1.2608.3.0' '1.3.300.0').Status
    Add-SelfCheck 'gl.no-result' 'fail' (Get-GlItemResult $null '1.2608.3.0' '1.3.300.0').Status
    # zink 但退出码非 0：判失败，原因写末行读数。
    $glZinkBad = Get-GlItemResult ([pscustomobject]@{ Pass = 4; Fail = 1; Exit = 1; Renderer = 'zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))' }) '1.2608.3.0' '1.3.300.0'
    Add-SelfCheck 'gl.zink-exit-status' 'fail' $glZinkBad.Status

    # 两项的读数行：包一行与 vulkan-1.dll 一行，值原样写进 RESULT 的 package、vulkan 字段。
    $readout = @(Format-CompatReadout 'vk' $noPkg '1.3.300.0' 'C:\Windows\System32\vulkan-1.dll')
    Add-SelfCheck 'readout.lines' 2 $readout.Count
    Add-SelfCheck 'readout.package' "COMPAT vk package version=1.2608.3.0 dir=$($noPkg.InstallLocation)" $readout[0]
    Add-SelfCheck 'readout.vulkan' 'COMPAT vk vulkan-1.dll version=1.3.300.0 path=C:\Windows\System32\vulkan-1.dll' $readout[1]
    Add-SelfCheck 'readout.no-package' 'COMPAT gl package version=none dir=-' (@(Format-CompatReadout 'gl' $null '1.3.300.0' 'C:\Windows\System32\vulkan-1.dll'))[0]

    # 会话 1 的命令行：单引号包参数，内含的单引号写两遍。
    Add-SelfCheck 'x8.command' ("& 'C:\rock5t\tmp\x8\x8-run1.ps1' -Name 'compat-pack-gl' " +
        "-Probe 'C:\pkg\vulkan\wgltri.exe' -ProbeArgs '-t 60000' -HardTimeoutSec 90 -NoKmd") `
        (Get-Session1Command 'C:\rock5t\tmp\x8\x8-run1.ps1' 'compat-pack-gl' 'C:\pkg\vulkan\wgltri.exe' '-t 60000' 90)
    Add-SelfCheck 'x8.quote' "'a''b'" (ConvertTo-SingleQuoted "a'b")
    Add-SelfCheck 'x8.exit-0' 0 (Get-X8ExitCode @('probe line', 'X8RUN1_EXIT_0'))
    Add-SelfCheck 'x8.exit-none' '' (Get-X8ExitCode @('no exit line'))

    # 两项的读数行：第一台的设备名与驱动名、渲染器原文都要真的出现在行里。
    Add-SelfCheck 'log.vk-run-line' ('COMPAT vk run args=vkmini secs=0.4 rk_d3d12=unset devices=3 ' +
        'first="Mali-G610 MC4" driver=panvk dozen=2 dozen_same_adapter=1') `
        (Format-VkRunLine 0.4 'unset' (Get-VkOrderReadout $vk.Devices))
    Add-SelfCheck 'log.gl-run-line' ('COMPAT gl x8-run1 name=compat-pack-gl exit=0 ' +
        'renderer="zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))"') `
        (Format-GlRunLine 'compat-pack-gl' 0 (Get-WglResult $s.WglZink))
    Add-SelfCheck 'log.gl-run-none' 'COMPAT gl x8-run1 name=compat-pack-gl exit=none renderer=""' `
        (Format-GlRunLine 'compat-pack-gl' '' $null)
    # -GlInProcess 的读数行：运行方式写 in-process，其余字段写法与上面两行相同。
    Add-SelfCheck 'log.gl-run-in-process' ('COMPAT gl in-process name=compat-pack-gl exit=0 ' +
        'renderer="zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))"') `
        (Format-GlRunLine 'compat-pack-gl' 0 (Get-WglResult $s.WglZink) 'in-process')

    # RESULT 行的写法：判据文件按字段名取值，字段的次序与引号不能变。三种行都由生产函数拼出来，与下面
    # 写死的原文逐字比较；那三段原文同时是判据文件里 match 的取样来源。
    $script:results.Clear()
    Add-SelfCheck 'result.vk-line' 'RESULT vk pass devices=3 mali=1 first_device="Mali-G610 MC4" first_driver=panvk dozen=2 dozen_same_adapter=1 order=panvk-first rk_d3d12=unset package=1.2608.3.0 vulkan=1.3.300.0' (Add-Result 'vk' $vkOk.Status $vkOk.Fields)
    # rk_d3d12 字段跟着实参走：设了 D3D12 的那一步写 set。
    $vkSet = Get-VkItemResult $vk '1.2608.3.0' '1.3.300.0' 'set'
    Add-SelfCheck 'result.vk-line-d12' 'RESULT vk pass devices=3 mali=1 first_device="Mali-G610 MC4" first_driver=panvk dozen=2 dozen_same_adapter=1 order=panvk-first rk_d3d12=set package=1.2608.3.0 vulkan=1.3.300.0' (Add-Result 'vk' $vkSet.Status $vkSet.Fields)
    $glOk = Get-GlItemResult (Get-WglResult $s.WglZink) '1.2608.3.0' '1.3.300.0'
    Add-SelfCheck 'result.gl-line' 'RESULT gl pass renderer="zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))" result="pass=5 fail=0 exit=0" package=1.2608.3.0 vulkan=1.3.300.0' (Add-Result 'gl' $glOk.Status $glOk.Fields)
    $clOk = Get-ClItemResult $icd $loaderOn12 'RK3588' '' '1.2608.3.0'
    Add-SelfCheck 'result.cl-line' 'RESULT cl pass icd="pass=6 fail=0 exit=0" loader="pass=6 fail=0 exit=0" device="RK3588 GPU" luid=n/a luid_check=skip expect=- package=1.2608.3.0 luid_reason="the selected device does not report cl_khr_device_uuid"' (Add-Result 'cl' $clOk.Status $clOk.Fields)
    $script:results.Clear()

    foreach ($c in $script:checks) {
        if ($c.Ok) { "SELFTEST $($c.Name) PASS" } else { "SELFTEST $($c.Name) FAIL want=$($c.Want) got=$($c.Got)" }
    }
    $bad = @($script:checks | Where-Object { -not $_.Ok }).Count
    "SELFTEST summary checks=$($script:checks.Count) pass=$($script:checks.Count - $bad) fail=$bad"
    $script:selfTestCode = $(if ($bad -eq 0) { 0 } else { 1 })
    if ($bad -eq 0) { 'SELFTEST PASS' } else { 'SELFTEST FAIL' }
}

# ---- 主流程 ----

if ($SelfTest) {
    Invoke-SelfTest
    exit $script:selfTestCode
}

New-Item -ItemType Directory -Force $OutDir | Out-Null
"COMPAT-PACK: items=$($Item -join ',') probe=$ProbeDir out=$OutDir"

$pkg = Get-AppxPackage -Name 'Microsoft.D3DMappingLayers' -ErrorAction SilentlyContinue | Select-Object -First 1
$vulkanText = Get-FileVersionText $VulkanDll
# 驱动包把 vkmini.exe 与 wgltri.exe 放在包根的 vulkan\ 下（GL 的两个 DLL 也在那里，
# wgltri 按 app-local 解析它们）。
$vkProbePath = $(if ($VkProbe) { $VkProbe } else { Join-Path (Join-Path $ProbeDir 'vulkan') 'vkmini.exe' })
$wglProbePath = $(if ($WglProbe) { $WglProbe } else { Join-Path (Join-Path $ProbeDir 'vulkan') 'wgltri.exe' })

$itemNames = @($Item | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
if (-not $itemNames.Count) { $itemNames = @('cl') }
$unknown = @($itemNames | Where-Object { $_ -notin @('cl', 'vk', 'gl') })
if ($unknown.Count) {
    "COMPAT-PACK: unknown item(s): $($unknown -join ', ')"
    "COMPAT-PACK: items are: cl, vk, gl"
    exit 64
}

foreach ($name in $itemNames) {
    switch ($name) {
        'cl' {
            if (-not $pkg) {
                Add-Result 'cl' 'skip' @((New-ResultField 'reason' 'no D3DMappingLayers package'))
            } else {
                $r = Invoke-ClItem $pkg $ProbeDir $Arch $DeviceName $ExpectLuid $TimeoutSec $OutDir
                # 读数行由这里写出：Invoke-ClItem 的返回值只带判据字段，不接这一句就不打印。
                Write-ClItemLog $r
                Add-Result 'cl' $r.Status $r.Fields
            }
        }
        'vk' {
            if (-not $pkg) {
                Add-Result 'vk' 'skip' @(
                    (New-ResultField 'reason' 'no D3DMappingLayers package'),
                    (New-ResultField 'vulkan' $vulkanText))
            } else {
                $r = Invoke-VkItem $pkg $vkProbePath $vulkanText $VulkanDll $TimeoutSec $OutDir
                Write-ItemLog $r
                Add-Result 'vk' $r.Status $r.Fields
            }
        }
        'gl' {
            if (-not $pkg) {
                Add-Result 'gl' 'skip' @(
                    (New-ResultField 'reason' 'no D3DMappingLayers package'),
                    (New-ResultField 'vulkan' $vulkanText))
            } else {
                $r = Invoke-GlItem $pkg $wglProbePath $X8Run1 $vulkanText $VulkanDll $TimeoutSec $OutDir -InProcess:$GlInProcess
                Write-ItemLog $r
                Add-Result 'gl' $r.Status $r.Fields
            }
        }
    }
}

$pass = @($script:results | Where-Object { $_.Status -eq 'pass' }).Count
$skip = @($script:results | Where-Object { $_.Status -eq 'skip' }).Count
$fail = @($script:results | Where-Object { $_.Status -eq 'fail' }).Count
$code = $(if ($fail) { 1 } else { 0 })
"RESULT summary items=$($script:results.Count) pass=$pass skip=$skip fail=$fail exit=$code"
exit $code
