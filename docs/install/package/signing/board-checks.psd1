# 签名的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的"开发板测试"一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'INS-PKG-SIGN'
  Title   = 'Signing: the installed GPU driver is signed by the test certificate and loads under test signing'
  Minutes = 1
  # 只读：查启动项、服务与签名，不改任何设置，屏幕上不绘制任何内容。
  Visible = 'none'
  Paths   = @('tools/build.ps1')
  Slices  = @(
    # loaded：开发板测试三步的只读核对。启动项的 testsigning 为 Yes；GPU 驱动服务在运行，它的映像文件（服务的 ImagePath，
    # 装在驱动库里）的签名者主题是组包脚本用的测试证书 CN=ROCK5T local driver test；服务所属的设备状态为 OK。
    # 签名的 Status 只记录：包根的 .cer 在安装时临时信任，之后是否还在受信存储里不影响已经加载的驱动。
    @{
      Name    = 'loaded'
      Seconds = 30
      Steps   = @(
        @{ Name = 'sig'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
          Args = @('-NoProfile', '-Command', @'
$b = (& bcdedit.exe /enum ('{' + 'current' + '}') 2>&1 | Out-String)
if ($b -match '(?m)^testsigning\s+Yes\s*$') { 'SIGN testsigning Yes' } else { 'SIGN testsigning not Yes' }
$svc = Get-CimInstance Win32_SystemDriver -Filter "Name='rk3588gpu'" -ErrorAction SilentlyContinue
if ($null -eq $svc) { 'SIGN service missing'; return }
'SIGN service ' + $svc.State
$p = $svc.PathName -replace '^\\\?\?\\', ''
$p = $p -replace '^\\SystemRoot', $env:SystemRoot
if ($p -match '^(?i)system32\\') { $p = Join-Path $env:SystemRoot $p }
'SIGN image ' + $p
$s = Get-AuthenticodeSignature -LiteralPath $p
'SIGN sys signer ' + $(if ($s.SignerCertificate) { $s.SignerCertificate.Subject } else { 'none' }) + ' status ' + $s.Status
$cat = Get-ChildItem -LiteralPath (Split-Path -Parent $p) -Filter '*.cat' -ErrorAction SilentlyContinue | Select-Object -First 1
if ($cat) { $c = Get-AuthenticodeSignature -LiteralPath $cat.FullName; 'SIGN cat ' + $cat.Name + ' signer ' + $(if ($c.SignerCertificate) { $c.SignerCertificate.Subject } else { 'none' }) + ' status ' + $c.Status } else { 'SIGN cat none next to the image' }
$d = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.Service -eq 'rk3588gpu' })
foreach ($x in $d) { 'SIGN device ' + $x.InstanceId + ' status ' + $x.Status }
if ($d.Count -eq 0) { 'SIGN device none' }
'@) }
      )
      Checks  = @(
        @{ Id = 'testsigning'; From = 'sig'; Kind = 'match'; Pattern = '^SIGN testsigning Yes$' }
        @{ Id = 'service'; From = 'sig'; Kind = 'match'; Pattern = '^SIGN service Running$' }
        @{ Id = 'signer'; From = 'sig'; Kind = 'match'; Pattern = '^SIGN sys signer CN=ROCK5T local driver test status ' }
        @{ Id = 'device'; From = 'sig'; Kind = 'match'; Pattern = '^SIGN device \S+ status OK$' }
        @{ Id = 'lines'; From = 'sig'; Kind = 'info'; Pattern = '^SIGN (image|sys signer|cat) ' }
      )
    }
  )
}
