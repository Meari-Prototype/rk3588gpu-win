# 开发板 GPU 启动失败撤销验证：逐个注入点设置 Parameters\StartFailAt，重启 GPU 设备使 StartDevice 失败，取回新增的内核日志
# 并核对撤销记录；然后删除开关、恢复设备、运行一次 kmtsmoke。注入点编号见 driver\README.md 的"StartFailAt 注入点"表。
# 用法：pwsh -NoProfile -File startfail.ps1 -Smoke <kmtsmoke-arm64.exe 路径> [-Points 1,2,...] [-Cycles 1] [-Out <输出目录>] [-Broken]
#   -Broken：注入值再加 0x100，撤销时模拟一次拆除超时（预期进入 BROKEN）。会永久占用 4 MB 连续内存到重启，不与 Driver Verifier 同用。
# 自检（电脑上即可运行，不访问设备与注册表）：pwsh -NoProfile -File startfail.ps1 -SelfTest [-ReplayLog <inject.log> -Points N [-Broken]]
#   -ReplayLog：对取回的 inject.log 按同一规则重算撤销错误，逐行打印计入的行，末行 REPLAY point=N unwind_errors=M。
# 撤销错误只认 GPU 启停与拆除路径自己的日志行（前缀见 $LifecyclePrefix），其中的 E 行与含大写 TIMEOUT、BROKEN 的行；
#   显示一侧（disp.*、vopmmu 等）的行不算：它们的超时与 GPU 撤销无关，正常重启 GPU 设备时同样出现。
# 管理员 pwsh 7 运行。脚本退出时（含 Ctrl+C）删除 StartFailAt；脚本被强行结束或开发板蓝屏时，残留值在下一次开机的第一次
# StartDevice 被驱动按 0 处理（日志 `left over from the previous boot: ignored`），不会让每次开机都失败；再注入前重写值即可。
# 文档：TST-BRD-STRES
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
param(
    [string]$Smoke = '',                             # 板上运行必填；-SelfTest 不用
    [switch]$SelfTest,
    [string]$ReplayLog = '',
    # 字符串数组：pwsh -File 把 "2,5,8" 当一个字符串传进来，[int[]] 会按千分位把它读成 258；下面按逗号拆开再转成数
    [string[]]$Points = @('1', '2', '3', '4', '5', '6', '7', '8', '9', '10'),
    [int]$Cycles = 1,
    [string]$Out = 'C:\rock5t\tmp\startfail',
    [switch]$Broken,
    [string]$InstanceId = 'ACPI\RKCP3005\0',
    [string]$Service = '',
    [string]$LogFile = 'C:\rock5t\gpu\logs\rk3588gpu-kernel.log',
    [int]$TimeoutSec = 60
)
$ErrorActionPreference = 'Continue'
$Utf8 = [Text.UTF8Encoding]::new($false)

# 注入点：名称（驱动日志里的写法）与预期状态码（driver\device.c 的 GPU_SFA_*）。BrokenOk = 撤销会走到 GpuQuiesce 的 L2 下电
$Expect = @{
    1  = @{ Name = 'before power on';    Status = 'c00000b5'; BrokenOk = $false }   # STATUS_IO_TIMEOUT
    2  = @{ Name = 'after power on';     Status = 'c00000b5'; BrokenOk = $true }
    3  = @{ Name = 'after soft reset';   Status = 'c00000b5'; BrokenOk = $true }
    4  = @{ Name = 'after l2 on';        Status = 'c000007b'; BrokenOk = $true }    # STATUS_INVALID_IMAGE_FORMAT
    5  = @{ Name = 'after fw load';      Status = 'c00000b5'; BrokenOk = $true }
    6  = @{ Name = 'after fw start';     Status = 'c0000483'; BrokenOk = $true }    # STATUS_DEVICE_HARDWARE_ERROR
    7  = @{ Name = 'after engine start'; Status = 'c0000483'; BrokenOk = $true }
    8  = @{ Name = 'before start ok';    Status = 'c0000483'; BrokenOk = $true }
    9  = @{ Name = 'before resources';   Status = 'c0000182'; BrokenOk = $false }   # STATUS_DEVICE_CONFIGURATION_ERROR
    10 = @{ Name = 'after mmio map';     Status = 'c000009a'; BrokenOk = $false }   # STATUS_INSUFFICIENT_RESOURCES
}
$MaxLogBytes = 64MB                                  # 一次最多取回的日志字节数（单个注入点实际只有几十 KB）

# ---- 撤销错误的判定 ------------------------------------------------------------------------------------------------------
# GPU 启停与拆除路径写日志用的模块前缀，取自驱动里的实际日志串（"<前缀>: …" 或 "<前缀> (<原因>): …"）：
#   start device / stop device / remove device / quiesce / bringup / BROKEN   device.c（撤销、停机、移除、GpuQuiesce、GpuEnterBroken）
#   engine                                                                  engine.c（引擎强停）
#   mcu / glb / fw                                                          fw.c、iface.c（GLB_HALT、MCU 停止、段与镜像的收回）
#   mmu / vm                                                                mmu.c、vm.c（AS0 置 UNMAPPED、清缓存的超时行）
#   gpu suspend / gpu / l2                                                  hw.c（L2 下电、软复位）
#   power off / power P<n>（rollback）                                      hw.c（PMU 下电序列与上电回退）
#   mem / video                                                             mem.c（池）、video_hw.c（视频单元先下电）
# 显示一侧（disp.*、vopmmu）不在其中：撤销里 RkgDispDestroy 交还显示时会写出 cfg_done 等待超时一类的行，
# 这些行在正常重启 GPU 设备时同样出现，与 GPU 撤销是否成功无关。大小写敏感：小写的 "timeout" 不算。
$LifecyclePrefix = '^\[\s*[\d.]+\] [A-Z] (?:start device|stop device|remove device|quiesce|bringup|BROKEN|engine|mcu|glb|fw|' +
                   'mmu|vm|gpu suspend|gpu|l2|power off|power P\d+(?: rollback)?|mem|video)(?::| \()'

# 注入行（含）之后的日志行；找不到注入行时返回全部行，Index 为 -1
function Get-InjectTail([string[]]$Lines, [int]$P) {
    $inj = -1
    for ($i = 0; $i -lt $Lines.Count; $i++) { if ($Lines[$i] -match "fault injection StartFailAt $P \(") { $inj = $i; break } }
    $after = if ($inj -ge 0) { @($Lines[$inj..($Lines.Count - 1)]) } else { @($Lines) }
    [pscustomobject]@{ Index = $inj; After = $after }
}
# 撤销错误：启停与拆除路径的行（$LifecyclePrefix）里，E 行或含大写 TIMEOUT、BROKEN 的行，去掉注入本身带来的失败行。
# -Broken 时 BROKEN 一族、模拟的 "reported as TIMEOUT" 与 "unwind done"（BROKEN 时记 E）也是预期的。
# 小写的 "job timeout"（调度线程启动行）和 "+ simulated teardown timeout"（-Broken 的注入行）不算。
function Get-UnwindErrors([string[]]$After, [bool]$WantBroken) {
    $okPat = 'bringup \(start device\): FAILED|prepare hardware failed:'
    if ($WantBroken) { $okPat += '|BROKEN|reported as TIMEOUT|unwind done' }
    @($After | Where-Object {
        ($_ -cmatch $LifecyclePrefix) -and ($_ -cmatch '^\[\s*[\d.]+\] E ' -or $_ -cmatch 'TIMEOUT|BROKEN') -and $_ -notmatch $okPat
    })
}

New-Item -ItemType Directory -Force -Path $Out | Out-Null
$Summary = Join-Path $Out 'summary.txt'
function Say([string]$s) { $s; Add-Content -LiteralPath $Summary -Value $s -Encoding utf8NoBOM }

# ---- 设备与注册表 ----------------------------------------------------------------------------------------------------
function Get-DevProp([string]$Key) {
    $p = Get-PnpDeviceProperty -InstanceId $InstanceId -KeyName $Key -ErrorAction SilentlyContinue
    if ($p -and $p.PSObject.Properties['Data']) { $p.Data } else { $null }
}
function Get-DevState {
    $d = Get-PnpDevice -InstanceId $InstanceId -ErrorAction SilentlyContinue
    $pc = Get-DevProp 'DEVPKEY_Device_ProblemCode'
    $ps = Get-DevProp 'DEVPKEY_Device_ProblemStatus'
    [pscustomobject]@{
        Status        = if ($d) { "$($d.Status)" } else { 'absent' }
        Problem       = if ($null -ne $pc) { [long]$pc } else { 0 }
        ProblemStatus = if ($null -ne $ps) { try { '{0:x8}' -f $ps } catch { "$ps" } } else { '-' }
    }
}
function Test-DevOk($s) { $s.Status -eq 'OK' -and $s.Problem -eq 0 }
# 等到 $Want（'ok' 或 'failed'）并保持 2 s（重启过程中可能短暂经过另一种状态）；超时返回最后一次的状态
function Wait-DevState([string]$Want, [int]$Sec) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    do {
        $s = Get-DevState
        $hit = if ($Want -eq 'ok') { Test-DevOk $s } else { -not (Test-DevOk $s) }
        if ($hit) {
            Start-Sleep -Seconds 2
            $s = Get-DevState
            $hit = if ($Want -eq 'ok') { Test-DevOk $s } else { -not (Test-DevOk $s) }
            if ($hit) { return $s }
        }
        Start-Sleep -Milliseconds 500
    } while ($sw.Elapsed.TotalSeconds -lt $Sec)
    return (Get-DevState)
}
function Invoke-Pnp([string[]]$a) {
    $o = & pnputil.exe @a 2>&1 | ForEach-Object { "$_".Trim() } | Where-Object { $_ }
    [pscustomobject]@{ Code = $LASTEXITCODE; Text = ($o -join ' | ') }
}
# 恢复设备：先 pnputil /restart-device；20 s 内没回到 OK（启动失败的设备可能不响应重启），改用 /disable-device + /enable-device
function Restore-Device {
    $r = Invoke-Pnp @('/restart-device', $InstanceId)
    $s = Wait-DevState 'ok' 20
    if (Test-DevOk $s) { return [pscustomobject]@{ Via = 'restart'; State = $s; Note = "restart-device exit $($r.Code)" } }
    $d = Invoke-Pnp @('/disable-device', $InstanceId)
    Start-Sleep -Seconds 2
    $e = Invoke-Pnp @('/enable-device', $InstanceId)
    $s = Wait-DevState 'ok' $TimeoutSec
    $via = if (Test-DevOk $s) { 'disable-enable' } else { 'none' }
    [pscustomobject]@{ Via = $via; State = $s; Note = "restart-device exit $($r.Code); disable-device exit $($d.Code) [$($d.Text)]; enable-device exit $($e.Code) [$($e.Text)]" }
}
function Set-StartFailAt([int]$v) { New-ItemProperty -Path $ParamKey -Name 'StartFailAt' -Value $v -PropertyType DWord -Force | Out-Null }
function Test-StartFailAt { $null -ne (Get-ItemProperty -Path $ParamKey -Name 'StartFailAt' -ErrorAction SilentlyContinue) }
function Clear-StartFailAt { if (Test-StartFailAt) { Remove-ItemProperty -Path $ParamKey -Name 'StartFailAt' -ErrorAction SilentlyContinue } }
function Save-SavedLog([string]$Path) {
    # SavedLog 在驱动的持久状态键（服务键下与 Parameters 并列的子键，名字由系统给出）：逐个找带这个值的子键。
    # Parameters 跳过：原地升级前旧驱动可能把 SavedLog 留在那里，读到的是旧值。
    $b = $null
    $svcKey = "HKLM:\SYSTEM\CurrentControlSet\Services\$Service"
    foreach ($sub in @(Get-ChildItem -Path $svcKey -ErrorAction SilentlyContinue)) {
        if ($sub.PSChildName -eq 'Parameters') { continue }
        $v = (Get-ItemProperty -Path $sub.PSPath -Name 'SavedLog' -ErrorAction SilentlyContinue).SavedLog
        if ($v) { $b = $v; break }
    }
    $t = if ($b) { $Utf8.GetString([byte[]]$b).TrimEnd([char]0) } else { "(no SavedLog in the persistent state key under $svcKey (Parameters skipped: it can hold a value left by the previous driver); the driver writes it when the device stops or start fails)" }
    [IO.File]::WriteAllText($Path, $t, $Utf8)
}

# ---- 内核日志：按字节偏移取新增部分，不读整个文件 ------------------------------------------------------------------------
function Open-Shared([string]$Path) {
    [IO.FileStream]::new($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
}
function Get-LogLength {
    if (-not (Test-Path -LiteralPath $LogFile)) { return [long]0 }
    $fs = Open-Shared $LogFile                       # 用句柄取长度：驱动开着文件追加时，目录项里的大小可能滞后
    try { return $fs.Length } finally { $fs.Dispose() }
}
# 把 $Path 从 $From 到文件尾的字节拷进 $To，返回读到的结束偏移（没有新内容时返回 $From）
function Copy-FileRange([string]$Path, [long]$From, [IO.Stream]$To) {
    if (-not (Test-Path -LiteralPath $Path)) { return $From }
    $fs = Open-Shared $Path
    try {
        if ($fs.Length -le $From) { return $From }
        $fs.Position = [Math]::Max($From, $fs.Length - $MaxLogBytes)
        $fs.CopyTo($To)
        return $fs.Position
    } finally { $fs.Dispose() }
}
# 文件比记录的偏移还短 = 期间按 64 MiB 轮转过：旧内容在 .1 的尾部，再接上新文件的全部。返回 Text 与下次读的起点 End
function Read-LogFrom([long]$Offset) {
    $ms = [IO.MemoryStream]::new()
    if ((Get-LogLength) -lt $Offset) {
        [void](Copy-FileRange ($LogFile + '.1') $Offset $ms)
        $Offset = 0
    }
    $end = Copy-FileRange $LogFile $Offset $ms
    [pscustomobject]@{ Text = $Utf8.GetString($ms.ToArray()); End = [long]$end }
}

# ---- 泄漏指标（-Cycles > 1）：CIM 性能类（名称不随系统语言变化）+ 本驱动两个池标记 rGPU/rRKG -------------------------------
$PoolTagOk = [bool]('RkPoolTag' -as [type])
if (-not $PoolTagOk) { try {
    Add-Type -ErrorAction Stop -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class RkPoolTag {
    [DllImport("ntdll.dll")] static extern int NtQuerySystemInformation(int cls, IntPtr buf, int len, out int ret);
    // SystemPoolTagInformation (22)：ULONG Count + SYSTEM_POOLTAG[Count]；64 位下每项 40 字节，数组从偏移 8 开始：
    // Tag[4] @0, PagedAllocs @4, PagedFrees @8, PagedUsed(SIZE_T) @16, NonPagedAllocs @24, NonPagedFrees @28, NonPagedUsed(SIZE_T) @32
    public static long[] Query(string tag) {
        int len = 1 << 20;
        for (int i = 0; i < 8; i++) {
            IntPtr b = Marshal.AllocHGlobal(len);
            try {
                int ret;
                int st = NtQuerySystemInformation(22, b, len, out ret);
                if (st == unchecked((int)0xC0000004)) { len = Math.Max(len * 2, ret + 65536); continue; }
                if (st != 0 || IntPtr.Size != 8) { return null; }
                int count = Marshal.ReadInt32(b);
                for (int k = 0; k < count; k++) {
                    IntPtr e = b + 8 + k * 40;
                    byte[] t = new byte[4];
                    Marshal.Copy(e, t, 0, 4);
                    if (System.Text.Encoding.ASCII.GetString(t) != tag) { continue; }
                    long npAllocs = (uint)Marshal.ReadInt32(e + 24), npFrees = (uint)Marshal.ReadInt32(e + 28);
                    return new long[] { Marshal.ReadInt64(e + 32), npAllocs - npFrees, Marshal.ReadInt64(e + 16) };
                }
                return new long[] { 0, 0, 0 };
            } finally { Marshal.FreeHGlobal(b); }
        }
        return null;
    }
}
'@
    $PoolTagOk = $true
} catch { $PoolTagOk = $false } }
function Get-TagText([string]$Tag) {
    if (-not $PoolTagOk) { return 'n/a' }
    $r = [RkPoolTag]::Query($Tag)
    if ($null -eq $r) { return 'n/a' }
    "{0}B/{1}" -f $r[0], $r[1]                       # 非分页字节 / 未释放的非分页分配数
}
function Get-Metrics {
    $m = Get-CimInstance Win32_PerfRawData_PerfOS_Memory -ErrorAction SilentlyContinue
    $s = Get-CimInstance Win32_PerfRawData_PerfOS_System -ErrorAction SilentlyContinue
    $h = (Get-Process -Id 4 -ErrorAction SilentlyContinue).HandleCount
    [pscustomobject]@{
        PoolNp  = if ($m) { [long]$m.PoolNonpagedBytes } else { -1 }
        Threads = if ($s) { [long]$s.Threads } else { -1 }
        Handles = if ($h) { [long]$h } else { -1 }
        Gpu     = Get-TagText 'rGPU'
        Rkg     = Get-TagText 'rRKG'
    }
}
function Format-Metrics($x) { "pool_np=$($x.PoolNp) threads=$($x.Threads) system_handles=$($x.Handles) rGPU=$($x.Gpu) rRKG=$($x.Rkg)" }
function Get-DwmId { $p = Get-Process dwm -ErrorAction SilentlyContinue | Select-Object -First 1; if ($p) { $p.Id } else { 0 } }

# ---- 一次"注入失败、恢复" ------------------------------------------------------------------------------------------------
function Invoke-Cycle([int]$P, [int]$C) {
    $e = $Expect[$P]
    $dir = Join-Path $Out ('p{0:d2}-c{1:d2}' -f $P, $C)
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $value = $P -bor $(if ($Broken) { 0x100 } else { 0 })
    $wantBroken = [bool]($Broken -and $e.BrokenOk)
    $dwm0 = Get-DwmId

    # 1～3：记偏移 → 设开关 → 重启设备 → 等失败状态
    $off0 = Get-LogLength
    "point $P cycle $C phase inject (StartFailAt 0x$('{0:x}' -f $value)) $(Get-Date -Format s)" | Set-Content -LiteralPath (Join-Path $Out 'current.txt')
    Set-StartFailAt $value
    $rs = Invoke-Pnp @('/restart-device', $InstanceId)
    $st = Wait-DevState 'failed' $TimeoutSec
    Clear-StartFailAt                                # 尽早删：开着它时开发板重启，GPU 设备会启动失败
    Start-Sleep -Seconds 2                           # 让 RemoveDevice 的落盘写完
    # 4：新增日志与 SavedLog
    $rd = Read-LogFrom $off0
    $seg = $rd.Text
    [IO.File]::WriteAllText((Join-Path $dir 'inject.log'), $seg, $Utf8)
    Save-SavedLog (Join-Path $dir 'savedlog.txt')
    $lines = @($seg -split "`r?`n")
    $tail = Get-InjectTail $lines $P
    $inj = $tail.Index
    $after = $tail.After
    $done = $after | Where-Object { $_ -match 'start device: unwind done \(status 0x([0-9a-f]{8})\): HwState (\S+),' } | Select-Object -Last 1
    $doneStatus = ''; $doneState = ''
    if ($done -and $done -match 'unwind done \(status 0x([0-9a-f]{8})\): HwState ([A-Z_]+)') { $doneStatus = $Matches[1]; $doneState = $Matches[2] }
    $ddi = ($after | Where-Object { $_ -match 'ddi: StartDevice -> 0x([0-9a-f]{8})' } | Select-Object -Last 1)
    $ddiStatus = if ($ddi -and $ddi -match 'ddi: StartDevice -> 0x([0-9a-f]{8})') { $Matches[1] } else { '-' }
    $removed = [int][bool]($after | Where-Object { $_ -match 'remove device: done' })
    $brokenHit = [bool]($after | Where-Object { $_ -match 'BROKEN: start device failed' })
    $errs = @(Get-UnwindErrors $after $wantBroken)    # 判定规则见 Get-UnwindErrors 与 $LifecyclePrefix
    [IO.File]::WriteAllLines((Join-Path $dir 'unwind-errors.txt'), [string[]]$errs, $Utf8)
    $wantState = if ($wantBroken) { 'BROKEN' } else { 'OFF' }
    $failedOk = [int](($inj -ge 0) -and -not (Test-DevOk $st) -and ($doneStatus -eq $e.Status) -and ($doneState -eq $wantState))

    # 5：删开关（已删）→ 恢复设备 → 正常启动行 → kmtsmoke
    "point $P cycle $C phase recover $(Get-Date -Format s)" | Set-Content -LiteralPath (Join-Path $Out 'current.txt')
    $rec = Restore-Device
    Start-Sleep -Seconds 3                           # dxgkrnl 登记适配器后 kmtsmoke 才找得到
    $smokeOut = & $Smoke 2>&1 | Out-String
    $smokeCode = $LASTEXITCODE
    [IO.File]::WriteAllText((Join-Path $dir 'smoke.txt'), $smokeOut, $Utf8)
    $smoke = if ($smokeCode -eq 0 -and $smokeOut -match 'RESULT PASS') { 'PASS' } else { 'FAIL' }
    $seg2 = (Read-LogFrom $rd.End).Text
    [IO.File]::WriteAllText((Join-Path $dir 'recover.log'), $seg2, $Utf8)
    $startOk = $seg2 -match 'start device: OK \('
    $reinjected = $seg2 -match 'fault injection StartFailAt'
    $recovered = [int]((Test-DevOk $rec.State) -and $startOk -and -not $reinjected)
    $dwmRestart = [int]($dwm0 -ne (Get-DwmId))
    $pass = ($failedOk -eq 1) -and ($errs.Count -eq 0) -and ($brokenHit -eq $wantBroken) -and ($recovered -eq 1) -and ($smoke -eq 'PASS')

    $detail = "status=$doneStatus/$($e.Status) state=$doneState ddi=$ddiStatus pnp_status=$($st.Status) pnp_problem_status=$($st.ProblemStatus) " +
              "removed=$removed broken=$([int]$brokenHit) recover_via=$($rec.Via) dwm_restart=$dwmRestart"
    @("point $P ($($e.Name)) cycle $C StartFailAt 0x$('{0:x}' -f $value)",
      "  restart-device (inject): exit $($rs.Code) [$($rs.Text)]",
      "  after inject: status $($st.Status), problem $($st.Problem), problem status $($st.ProblemStatus)",
      "  injection line: $(if ($inj -ge 0) { $lines[$inj] } else { 'NOT FOUND' })",
      "  unwind done: $(if ($done) { $done } else { 'NOT FOUND' })",
      "  unwind errors: $($errs.Count) (see unwind-errors.txt)",
      "  recover: $($rec.Via) ($($rec.Note)), status $($rec.State.Status), problem $($rec.State.Problem), start OK line $([int]$startOk)",
      "  kmtsmoke: exit $smokeCode, $smoke") | Set-Content -LiteralPath (Join-Path $dir 'result.txt') -Encoding utf8NoBOM
    [pscustomobject]@{
        Pass = $pass; FailedOk = $failedOk; Problem = $st.Problem; Errors = $errs.Count; Recovered = $recovered; Smoke = $smoke; Detail = $detail
    }
}

# ---- 自检：撤销错误的判定（不访问设备与注册表） ----------------------------------------------------------------------------
# 用例的日志行都是开发板实测原文：
#   vop2 一行：-Points 6 -Broken 时 inject.log 里唯一含大写 TIMEOUT 的显示行（按驱动的单行上限截断在 512 字节），不算；
#   mcu 一行：固件启动失败后 GpuMcuHaltAndDisable 等 MCU_CONTROL = DISABLE 超时，是拆除路径真实的超时，算；
#   -Broken 的预期行：同一次 -Points 6 -Broken 的注入段，都不算。
$StVop2Line = '[ 2170.539672] W disp.vop2: layer order on port 0 (vp 2): ovl_ctrl 0x80000000 -> 0x80000000 (layersel_regdone_sel 2, ' +
    'imd 0); earlier layer order of another vp TIMEOUT waiting for it (pending cfg_done 0x2, not waited for 0x0: vp not scanning ' +
    'out, its cfg_done never clears and the new value already holds its layer order; readback 0x76543120, last written ' +
    '0x74563120, waited 50000 us); ovl_port_sel 0xa5a47730 -> 0xa5a47730 unchanged (readback 0x00000000 after 0 us); ' +
    'ovl_layer_sel 0x74563120 -> 0x76543120 (in '
$StMcuLine = '[ 1677.548274] E mcu: MCU_CONTROL = DISABLE TIMEOUT, MCU_STATUS 1 (enabled)'
$StBrokenLines = @(
    '[ 2170.461206] W start device: fault injection StartFailAt 6 (after fw start) + simulated teardown timeout',
    "[ 2170.461213] E bringup (start device): FAILED: last step 'engine start' status 0xc0000483 step 1, HwState FW_RUNNING, engine 0 (47 ms)",
    '[ 2170.475857] W gpu suspend: fault injection: L2 power-off reported as TIMEOUT (simulated, StartFailAt bit 8)',
    '[ 2170.475883] E BROKEN: start device failed. Pool kept (cpu=FFFF98F101E00000 pa=00000000efaf6000 used 0xe9000), GPU registers no longer touched, power left as is: reboot required',
    '[ 2170.480536] W fw: BROKEN: host-side firmware image copy (282624 bytes) freed; pool and page tables still kept',
    '[ 2171.306168] W quiesce (remove device (no StopDevice before)): BROKEN: nothing touched')
function Invoke-SelfTest {
    $pass = 0; $fail = 0
    $cases = @(
        @{ Name = 'vop2-timeout-broken';   Lines = @($StVop2Line); Broken = $true;  Want = 0 },
        @{ Name = 'vop2-timeout-plain';    Lines = @($StVop2Line); Broken = $false; Want = 0 },
        @{ Name = 'mcu-disable-timeout';   Lines = @($StMcuLine);  Broken = $false; Want = 1 },
        @{ Name = 'mcu-disable-timeout-broken'; Lines = @($StMcuLine); Broken = $true; Want = 1 },
        @{ Name = 'broken-expected-lines'; Lines = $StBrokenLines + @($StVop2Line); Broken = $true; Want = 0 })
    foreach ($c in $cases) {
        $n = @(Get-UnwindErrors $c.Lines $c.Broken).Count
        $ok = ($n -eq $c.Want)
        Write-Host ("SELFTEST {0} {1} unwind_errors={2} want={3}" -f $c.Name, $(if ($ok) { 'PASS' } else { 'FAIL' }), $n, $c.Want)
        if ($ok) { $pass++ } else { $fail++ }
    }
    Write-Host "RESULT pass=$pass fail=$fail"
    return [int]($fail -ne 0)
}
# 对取回的 inject.log 按板上同样的规则重算：注入行取 -Points 的第一个点，-Broken 照板上运行时的写法给
function Invoke-Replay([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { Write-Error "replay log not found: $Path"; return 2 }
    $p = [int](@($Points | ForEach-Object { "$_" -split '[,\s]+' } | Where-Object { $_ })[0])
    if (-not $Expect.ContainsKey($p)) { Write-Error "invalid -Points for -ReplayLog: $p (points 1..10)"; return 2 }
    $lines = @([IO.File]::ReadAllText($Path, $Utf8) -split "`r?`n")
    $tail = Get-InjectTail $lines $p
    $errs = @(Get-UnwindErrors $tail.After ([bool]($Broken -and $Expect[$p].BrokenOk)))
    foreach ($l in $errs) { Write-Host "UNWIND-ERROR $l" }
    Write-Host "REPLAY point=$p injection_line=$(if ($tail.Index -ge 0) { $tail.Index + 1 } else { 'NOT FOUND' }) unwind_errors=$($errs.Count)"
    return 0
}
if ($SelfTest) {
    $rc = Invoke-SelfTest
    if ($ReplayLog -and $rc -eq 0) { $rc = Invoke-Replay $ReplayLog }
    exit $rc
}

# ---- 主流程 --------------------------------------------------------------------------------------------------------------
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin) { Write-Error 'run startfail.ps1 from an elevated pwsh 7'; exit 2 }
$PointList = @(); $bad = @()
foreach ($t in @($Points | ForEach-Object { "$_" -split '[,\s]+' } | Where-Object { $_ })) {
    if ($t -match '^\d{1,2}$' -and $Expect.ContainsKey([int]$t)) { $PointList += [int]$t } else { $bad += $t }
}
if ($bad.Count -gt 0 -or $PointList.Count -eq 0 -or $Cycles -lt 1) { Write-Error "invalid -Points ($($Points -join ',')) or -Cycles $Cycles (points 1..10, cycles >= 1)"; exit 2 }
if (-not $Smoke) { Write-Error 'missing -Smoke <kmtsmoke-arm64.exe path>'; exit 2 }
if (-not (Test-Path -LiteralPath $Smoke)) { Write-Error "kmtsmoke not found: $Smoke"; exit 2 }
if (-not $Service) { $Service = Get-DevProp 'DEVPKEY_Device_Service' }
if (-not $Service) { $Service = 'rk3588gpu' }
$ParamKey = "HKLM:\SYSTEM\CurrentControlSet\Services\$Service\Parameters"
if (-not (Test-Path -LiteralPath $ParamKey)) { Write-Error "registry key not found: $ParamKey"; exit 2 }

$s0 = Get-DevState
Say "startfail start $(Get-Date -Format s): device $InstanceId service $Service status $($s0.Status) problem $($s0.Problem)"
Say "  points $($PointList -join ',') cycles $Cycles broken $([int][bool]$Broken) smoke $Smoke"
Say "  log $LogFile ($(Get-LogLength) bytes), out $Out"
if (Test-StartFailAt) { Clear-StartFailAt; Say '  WARN: StartFailAt was already set: removed before the run' }
if (-not (Test-DevOk $s0)) {
    $r = Restore-Device
    Say "  device was not OK at the start: recover via $($r.Via), status $($r.State.Status) problem $($r.State.Problem)"
    if (-not (Test-DevOk $r.State)) { Say 'RESULT points=0 pass=0 fail=0 note=device not OK before the run'; exit 1 }
}

$passN = 0; $failN = 0; $abort = $false
try {
    foreach ($p in $PointList) {
        if ($abort) { Say "RESULT point=$p skipped=1 note=an earlier point did not recover"; $failN++; continue }
        $m0 = if ($Cycles -gt 1) { Get-Metrics } else { $null }
        if ($m0) { Say "METRICS point=$p begin $(Format-Metrics $m0)" }
        $rs = @()
        for ($c = 1; $c -le $Cycles; $c++) {
            $r = Invoke-Cycle $p $c
            $rs += $r
            $mx = if ($Cycles -gt 1) { ' ' + (Format-Metrics (Get-Metrics)) } else { '' }
            Say ("CYCLE point=$p cycle=$c pass=$([int]$r.Pass) failed_as_expected=$($r.FailedOk) problem=$($r.Problem) " +
                 "unwind_errors=$($r.Errors) recovered=$($r.Recovered) smoke=$($r.Smoke) $($r.Detail)$mx")
            if ($r.Recovered -ne 1) { $abort = $true; break }
        }
        if ($m0) { $m1 = Get-Metrics; Say "METRICS point=$p end   $(Format-Metrics $m1) (pool_np delta $($m1.PoolNp - $m0.PoolNp), threads delta $($m1.Threads - $m0.Threads))" }
        $ok = ($rs.Count -eq $Cycles) -and (@($rs | Where-Object { -not $_.Pass }).Count -eq 0)
        if ($ok) { $passN++ } else { $failN++ }
        $fa = [int](@($rs | Where-Object { $_.FailedOk -ne 1 }).Count -eq 0)
        $rc = [int](@($rs | Where-Object { $_.Recovered -ne 1 }).Count -eq 0)
        $sm = if (@($rs | Where-Object { $_.Smoke -ne 'PASS' }).Count -eq 0) { 'PASS' } else { 'FAIL' }
        $pr = (@($rs | ForEach-Object { $_.Problem }) | Select-Object -Unique) -join '/'
        $ue = ($rs | Measure-Object -Property Errors -Sum).Sum
        Say "RESULT point=$p failed_as_expected=$fa problem=$pr unwind_errors=$ue recovered=$rc smoke=$sm cycles=$($rs.Count)/$Cycles pass=$([int]$ok)"
    }
} finally {
    Clear-StartFailAt
    $sf = Get-DevState
    if (-not (Test-DevOk $sf)) {
        $r = Restore-Device
        Say "cleanup: device was $($sf.Status) problem $($sf.Problem): recover via $($r.Via), status $($r.State.Status) problem $($r.State.Problem)"
    }
    Say "cleanup: StartFailAt present $([int](Test-StartFailAt)), device status $((Get-DevState).Status) $(Get-Date -Format s)"
    Remove-Item -LiteralPath (Join-Path $Out 'current.txt') -ErrorAction SilentlyContinue
}
Say "RESULT points=$($PointList.Count) pass=$passN fail=$failN"
