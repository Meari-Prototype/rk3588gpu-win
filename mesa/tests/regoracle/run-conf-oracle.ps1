# run-conf-oracle.ps1：对一致性码流清单逐份运行解码探针与寄存器对照台。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-TEST-ORCL
#
# 每份码流先运行 `vdecprobe -scan -regs -mem -<格式> -file <码流>`，把它写出的写表交给
# `regoracle -ours <该输出> -file <码流> -codec <格式>` 比较；每份写一行 CONF-ORACLE-STREAM，
# 全部跑完写一行 CONF-ORACLE 汇总。标准输出是英文，便于经 ssh 传回。
#
# 约束：
# - 只读 -Root 下的码流，不在其中写任何文件；全部输出写 -Out。
# - 前台串行运行：同一份码流的两条命令合计限时 600 秒，超时结束进程并记工具错误。
# - 清单行形不对、码流不存在、两个程序报错或超时的份记 segerr=1，不中止整轮。
# - 参数错误（缺 -Out、路径不存在、-Only 的名字不在清单里）写一行原因，退出码 64。
[CmdletBinding()]
# -Root 缺省是 ext-src：取环境变量 RK3588GPU_EXT_SRC，没设时是仓库旁边的 ext-src（docs/external/ext-src.md）。
param(
    [string]$List,
    [string]$Root,
    [string]$Vdecprobe,
    [string]$Regoracle,
    [string]$Out,
    [string[]]$Only
)

# 同一份码流的两条命令合计的限时。
$TimeoutSeconds = 600
$Codecs = @('h264', 'hevc', 'vp9', 'av1')
$Utf8 = [System.Text.UTF8Encoding]::new($false)

# 参数错误：写一行原因后以 64 退出，不进入清单的运行。
function Stop-Usage {
    param([string]$Message)
    Write-Output ("CONF-ORACLE: " + $Message)
    exit 64
}

# 运行一个程序，把标准输出与标准错误分存两个文件，返回是否超时与退出码。
# Deadline 是本次运行的时间上限；进程不退出时结束它，已写出的输出仍然保存。
function Invoke-Program {
    param(
        [string]$Exe,
        [string[]]$ToolArgs,
        [string]$StdoutPath,
        [string]$StderrPath,
        [datetime]$Deadline
    )
    $remaining = [int][math]::Floor(($Deadline - [datetime]::UtcNow).TotalMilliseconds)
    if ($remaining -le 0) {
        return [pscustomobject]@{ TimedOut = $true; ExitCode = -1; Started = $false }
    }
    $startInfo = [System.Diagnostics.ProcessStartInfo]::new($Exe)
    foreach ($item in $ToolArgs) { $startInfo.ArgumentList.Add($item) }
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true
    $process = [System.Diagnostics.Process]::new()
    $process.StartInfo = $startInfo
    if (-not $process.Start()) {
        throw ("cannot start " + $Exe)
    }
    # 两个管道同时读，避免输出多时一方堵住另一方。
    $outTask = $process.StandardOutput.ReadToEndAsync()
    $errTask = $process.StandardError.ReadToEndAsync()
    $exited = $process.WaitForExit($remaining)
    if (-not $exited) {
        try { $process.Kill() } catch { }
        [void]$process.WaitForExit(5000)
    }
    $outText = ''
    $errText = ''
    if ($outTask.Wait(5000)) { $outText = $outTask.Result }
    if ($errTask.Wait(5000)) { $errText = $errTask.Result }
    [System.IO.File]::WriteAllText($StdoutPath, $outText, $Utf8)
    [System.IO.File]::WriteAllText($StderrPath, $errText, $Utf8)
    $code = -1
    if ($exited) { $code = $process.ExitCode }
    $process.Dispose()
    return [pscustomobject]@{ TimedOut = (-not $exited); ExitCode = $code; Started = $true }
}

# 取 SEG 或 RESULT 行里 "键=十进制" 的取值；键按完整单词匹配，免得 unknown 命中 addroff_unknown。
function Get-Counter {
    param([string]$Line, [string]$Key)
    if ($Line -match ('(?<![A-Za-z0-9_])' + $Key + '=(\d+)')) {
        return [int]$Matches[1]
    }
    return 0
}

# 缺省路径：脚本同目录的清单，仓库 mesa/tests/out 下的两个产物，仓库旁边的 ext-src。
$scriptDir = $PSScriptRoot
if (-not $List) { $List = Join-Path $scriptDir 'conf-oracle-list.txt' }
if (-not $Root) {
    $Root = if ($env:RK3588GPU_EXT_SRC) { $env:RK3588GPU_EXT_SRC } else { [System.IO.Path]::GetFullPath((Join-Path $scriptDir '..\..\..\..\ext-src')) }
}
$testsDir = Split-Path $scriptDir -Parent
if (-not $Vdecprobe) { $Vdecprobe = Join-Path $testsDir 'out\x64\vdecprobe.exe' }
if (-not $Regoracle) { $Regoracle = Join-Path $testsDir 'out\regoracle-x64\regoracle.exe' }

if (-not $Out) { Stop-Usage '-Out is required: the directory for the per-stream output files' }
if (-not (Test-Path -LiteralPath $List -PathType Leaf)) { Stop-Usage ("-List " + $List + " does not exist") }
if (-not (Test-Path -LiteralPath $Root -PathType Container)) { Stop-Usage ("-Root " + $Root + " does not exist") }
if (-not (Test-Path -LiteralPath $Vdecprobe -PathType Leaf)) { Stop-Usage ("-Vdecprobe " + $Vdecprobe + " does not exist") }
if (-not (Test-Path -LiteralPath $Regoracle -PathType Leaf)) { Stop-Usage ("-Regoracle " + $Regoracle + " does not exist") }
if (Test-Path -LiteralPath $Out -PathType Leaf) { Stop-Usage ("-Out " + $Out + " is a file, not a directory") }

$rootFull = [System.IO.Path]::GetFullPath($Root)
$outFull = [System.IO.Path]::GetFullPath($Out)
if ($outFull.TrimEnd('\') -eq $rootFull.TrimEnd('\') -or
    $outFull.StartsWith($rootFull.TrimEnd('\') + '\', [System.StringComparison]::OrdinalIgnoreCase)) {
    Stop-Usage ("-Out " + $Out + " is inside -Root " + $Root + "; the streams are read-only")
}
New-Item -ItemType Directory -Force -Path $outFull | Out-Null

# -Only 的名字写成逗号分隔的一串；pwsh -File 会把整串作为一项传进来，这里再拆一次。
$onlyNames = @()
if ($Only) {
    $onlyNames = @($Only | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
}

# 读清单：跳过空行与 # 开头的行；每行三格，格式必须是四种之一，路径不含空格。
$entries = New-Object System.Collections.Generic.List[object]
$lineNo = 0
foreach ($raw in [System.IO.File]::ReadAllLines($List, $Utf8)) {
    $lineNo++
    $text = $raw.Trim()
    if (-not $text -or $text.StartsWith('#')) { continue }
    $parts = @($text -split '\|' | ForEach-Object { $_.Trim() })
    $codec = '-'
    if ($parts.Count -ge 1 -and $Codecs -contains $parts[0]) { $codec = $parts[0] }
    $name = 'line' + $lineNo
    $path = ''
    if ($parts.Count -eq 3 -and $codec -ne '-' -and $parts[1] -and -not $parts[1].Contains(' ')) {
        $path = $parts[1]
        $name = [System.IO.Path]::GetFileNameWithoutExtension($path)
        $entries.Add([pscustomobject]@{ Bad = $false; Line = $lineNo; Name = $name; Codec = $codec; Path = $path; Text = $text })
    } else {
        $entries.Add([pscustomobject]@{ Bad = $true; Line = $lineNo; Name = $name; Codec = $codec; Path = ''; Text = $text })
    }
}

$selected = $entries.ToArray()
if ($onlyNames.Count -gt 0) {
    $knownNames = @($entries | ForEach-Object { $_.Name })
    foreach ($wanted in $onlyNames) {
        if (-not ($knownNames -contains $wanted)) {
            Stop-Usage ("-Only name " + $wanted + " is not in the list " + $List)
        }
    }
    $selected = @($entries | Where-Object { $onlyNames -contains $_.Name })
}
if ($selected.Count -eq 0) {
    Stop-Usage ("the list " + $List + " has no stream lines")
}

$streams = 0
$cleanCount = 0
$unknownCount = 0
$truncCount = 0
$segerrCount = 0

foreach ($entry in $selected) {
    $streams++
    $seg = $entry.Name
    $scanOut = Join-Path $outFull ($seg + '.scan.txt')
    $scanErr = Join-Path $outFull ($seg + '.scan.err.txt')
    $oursOut = Join-Path $outFull ($seg + '.ours.txt')
    $oursErr = Join-Path $outFull ($seg + '.ours.err.txt')

    $frames = 0
    $compared = 0
    $unknown = 0
    $memUnknown = 0
    $addroffUnknown = 0
    $truncAt = '-'
    $segerr = 0
    $streamExit = 2

    if ($entry.Bad) {
        Write-Output ("CONF-ORACLE: " + $seg + ": line " + $entry.Line + " is not '<codec> | <path> | <reason>': " + $entry.Text)
        $segerr = 1
    } else {
        $streamPath = Join-Path $rootFull $entry.Path
        if (-not (Test-Path -LiteralPath $streamPath -PathType Leaf)) {
            Write-Output ("CONF-ORACLE: " + $seg + ": " + $streamPath + " does not exist")
            $segerr = 1
        } else {
            $deadline = [datetime]::UtcNow.AddSeconds($TimeoutSeconds)
            $scan = Invoke-Program -Exe $Vdecprobe -ToolArgs @('-scan', '-regs', '-mem', ('-' + $entry.Codec), '-file', $streamPath) `
                -StdoutPath $scanOut -StderrPath $scanErr -Deadline $deadline
            # 探针的标准错误通常为空，非空时留在 .scan.err.txt 供查。
            if (-not $scan.TimedOut -and $scan.Started -and (Test-Path -LiteralPath $scanErr) -and
                (Get-Item -LiteralPath $scanErr).Length -eq 0) {
                Remove-Item -LiteralPath $scanErr -Force
            }
            if ($scan.TimedOut) {
                Write-Output ("CONF-ORACLE: " + $seg + ": vdecprobe did not finish within " + $TimeoutSeconds + " s")
                $segerr = 1
            } elseif ($scan.ExitCode -ne 0) {
                Write-Output ("CONF-ORACLE: " + $seg + ": vdecprobe exited " + $scan.ExitCode + "; see " + $scanOut)
                $segerr = 1
            } else {
                $ours = Invoke-Program -Exe $Regoracle -ToolArgs @('-ours', $scanOut, '-file', $streamPath, '-codec', $entry.Codec) `
                    -StdoutPath $oursOut -StderrPath $oursErr -Deadline $deadline
                if ($ours.TimedOut) {
                    Write-Output ("CONF-ORACLE: " + $seg + ": regoracle did not finish within " + $TimeoutSeconds + " s for the whole stream")
                    $segerr = 1
                } else {
                    # 只读本段的行：SEG 与 TRUNC 按段名取，RESULT 取末一行。
                    $resultLine = ''
                    $segLine = ''
                    $firstSegErr = ''
                    foreach ($row in [System.IO.File]::ReadAllLines($oursOut, $Utf8)) {
                        if ($row.StartsWith('SEG ')) {
                            $fields = $row.Split(' ')
                            if ($fields.Count -ge 2 -and $fields[1] -eq $seg) { $segLine = $row }
                        } elseif ($row.StartsWith('TRUNC ')) {
                            if ($truncAt -eq '-' -and $row -match ('^TRUNC\s+' + [regex]::Escape($seg) + '\s+at\s+(\d+):')) {
                                $truncAt = $Matches[1]
                            }
                        } elseif ($row.StartsWith('SEGERR ')) {
                            if (-not $firstSegErr) { $firstSegErr = $row }
                        } elseif ($row.StartsWith('RESULT ')) {
                            $resultLine = $row
                        }
                    }
                    if ($segLine) {
                        $frames = Get-Counter -Line $segLine -Key 'frames'
                        $compared = Get-Counter -Line $segLine -Key 'compared'
                        $unknown = Get-Counter -Line $segLine -Key 'unknown'
                        $memUnknown = Get-Counter -Line $segLine -Key 'mem_unknown'
                        $addroffUnknown = Get-Counter -Line $segLine -Key 'addroff_unknown'
                    }
                    if (-not $resultLine) {
                        Write-Output ("CONF-ORACLE: " + $seg + ": regoracle wrote no RESULT line; see " + $oursOut)
                        $segerr = 1
                    } elseif ($ours.ExitCode -ne 0 -and $ours.ExitCode -ne 1) {
                        if ($firstSegErr) {
                            Write-Output ("CONF-ORACLE: " + $seg + ": " + $firstSegErr)
                        } else {
                            Write-Output ("CONF-ORACLE: " + $seg + ": regoracle exited " + $ours.ExitCode + "; see " + $oursOut)
                        }
                        $segerr = 1
                    } elseif ($truncAt -ne '-' -and -not $segLine) {
                        Write-Output ("CONF-ORACLE: " + $seg + ": regoracle wrote a TRUNC line but no SEG line; see " + $oursOut)
                        $segerr = 1
                    } else {
                        $streamExit = $ours.ExitCode
                    }
                }
            }
        }
    }

    # 四种份数互相独立：trunc 与 unknown 按该份自身的结果计，不因工具错误少算；
    # clean 要求该份没有 TRUNC 行且 exit=0，有工具错误时 exit 为 2，自然不计。
    if ($truncAt -ne '-') { $truncCount++ }
    if ($truncAt -eq '-' -and $streamExit -eq 0) { $cleanCount++ }
    if (($unknown + $memUnknown + $addroffUnknown) -gt 0) { $unknownCount++ }
    if ($segerr -eq 1) { $segerrCount++ }

    Write-Output ("CONF-ORACLE-STREAM " + $seg + " codec=" + $entry.Codec +
        " frames=" + $frames + " compared=" + $compared +
        " unknown=" + $unknown + " mem_unknown=" + $memUnknown + " addroff_unknown=" + $addroffUnknown +
        " trunc=" + $truncAt + " segerr=" + $segerr + " exit=" + $streamExit)
}

$exitCode = 0
if ($segerrCount -gt 0) {
    $exitCode = 2
} elseif ($unknownCount -gt 0) {
    $exitCode = 1
}
Write-Output ("CONF-ORACLE streams=" + $streams + " clean=" + $cleanCount + " unknown=" + $unknownCount +
    " trunc=" + $truncCount + " segerr=" + $segerrCount + " exit=" + $exitCode)
exit $exitCode
