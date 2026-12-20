# enable-psrp.ps1：在开发板 OpenSSH 服务端幂等配置 PowerShell 7 原生 PSRP 子系统。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 配置完成后，主机侧在环境变量 GPUWIN_PSRP=1 下可通过 `New-PSSession -HostName $env:RK3588GPU_BOARD_HOST -SSHTransport`
# 复用持久 SSH/PSRP 会话，省去每条板命令的 SSH 握手与 pwsh.exe 冷启动（2～6 s -> ~50 ms）。
# 设 GPUWIN_SSH_LEGACY=1 或未配置子系统时，board-exec.ps1 会自动回退到传统 ssh.exe。
#
# 用法（在开发板管理员 PowerShell 中运行一次；主机单测可传 -ConfigPath <临时文件> -NoRestart）：
#   pwsh -NoProfile -File tools\board\enable-psrp.ps1 [-PwshPath <路径>] [-ConfigPath <sshd_config>] [-DryRun] [-NoRestart]
[CmdletBinding()]
param(
  [string]$PwshPath = '',
  [string]$ConfigPath = 'C:\ProgramData\ssh\sshd_config',
  [switch]$DryRun,
  [switch]$NoRestart
)

$ErrorActionPreference = 'Stop'

# OpenSSH Windows 的 Subsystem 行不支持带空格的长路径，转换为 8.3 短路径并改用正斜杠。
function ConvertTo-OpenSshSubsystemPath([string]$Path) {
  if (-not $Path) { throw 'enable-psrp: empty pwsh path' }
  $p = $Path
  if ($p -match '\s' -and (Test-Path -LiteralPath $p -PathType Leaf)) {
    try {
      $fso = New-Object -ComObject Scripting.FileSystemObject
      $short = $fso.GetFile($p).ShortPath
      if ($short -and $short -notmatch '\s') { $p = $short }
    } catch { }
  }
  if ($p -match '\s') {
    throw "enable-psrp: path contains spaces and has no 8.3 short path: $p (pass -PwshPath with an 8.3 or space-free path)"
  }
  $p.Replace('\', '/')
}

if (-not $PwshPath) {
  $cand = (Get-Process -Id $PID).Path
  if ($cand -and (Split-Path -Leaf $cand) -ieq 'pwsh.exe') {
    $PwshPath = $cand
  } else {
    $cmd = Get-Command pwsh.exe -ErrorAction SilentlyContinue
    if ($cmd) { $PwshPath = $cmd.Source }
  }
}
if (-not $PwshPath) {
  [Console]::WriteLine('ENABLE-PSRP error: pwsh.exe not found; pass -PwshPath explicitly')
  exit 2
}

$subExe = ConvertTo-OpenSshSubsystemPath $PwshPath
$subLine = "Subsystem powershell $subExe -sshs -nologo -noprofile"

if (-not (Test-Path -LiteralPath $ConfigPath -PathType Leaf)) {
  [Console]::WriteLine("ENABLE-PSRP error: sshd_config not found: $ConfigPath")
  exit 2
}

$raw = [IO.File]::ReadAllText($ConfigPath, [Text.Encoding]::UTF8)
$eol = if ($raw.Contains("`r`n")) { "`r`n" } else { "`n" }
$lines = @($raw -split "\r?\n")
# 去掉末尾多余空元素（保留文件尾换行）
if ($lines.Count -gt 0 -and $lines[-1] -eq '' -and $raw.EndsWith("`n")) {
  $lines = @($lines[0..($lines.Count - 2)])
}

$existingIdx = -1
for ($i = 0; $i -lt $lines.Count; $i++) {
  if ($lines[$i] -match '^\s*Subsystem\s+powershell\s+') {
    $existingIdx = $i
    break
  }
}

$changed = $false
$out = [Collections.Generic.List[string]]::new()
foreach ($l in $lines) { $out.Add($l) }

if ($existingIdx -ge 0) {
  if ($out[$existingIdx].Trim() -ceq $subLine) {
    [Console]::WriteLine("ENABLE-PSRP unchanged: $subLine")
  } else {
    $out[$existingIdx] = $subLine
    $changed = $true
  }
} else {
  $insertAt = -1
  for ($i = 0; $i -lt $out.Count; $i++) {
    if ($out[$i] -match '^\s*Subsystem\s+sftp\s+') { $insertAt = $i + 1; break }
  }
  if ($insertAt -ge 0) { $out.Insert($insertAt, $subLine) } else { $out.Add($subLine) }
  $changed = $true
}

if ($DryRun) {
  [Console]::WriteLine("ENABLE-PSRP dry-run changed=$changed line=`"$subLine`" config=`"$ConfigPath`"")
  exit 0
}

if ($changed) {
  $bak = "$ConfigPath.bak-psrp"
  if (-not (Test-Path -LiteralPath $bak -PathType Leaf)) {
    Copy-Item -LiteralPath $ConfigPath -Destination $bak -Force
  }
  $tmp = "$ConfigPath.tmp.$PID"
  $text = ($out -join $eol) + $eol
  [IO.File]::WriteAllText($tmp, $text, [Text.UTF8Encoding]::new($false))
  Move-Item -LiteralPath $tmp -Destination $ConfigPath -Force
  [Console]::WriteLine("ENABLE-PSRP updated: $subLine (backup: $bak)")
}

if (-not $NoRestart -and $changed) {
  $svc = Get-Service -Name sshd -ErrorAction SilentlyContinue
  if ($null -eq $svc) {
    [Console]::WriteLine('ENABLE-PSRP warning: sshd service not found; restart OpenSSH server manually')
    exit 0
  }
  Restart-Service -Name sshd -Force
  [Console]::WriteLine('ENABLE-PSRP restarted sshd service')
}
exit 0
