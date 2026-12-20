# new-test-cert.ps1：在当前用户的个人证书存储（Cert:\CurrentUser\My）里准备用于驱动包测试签名的自签代码签名证书。
# 已有主题为 "CN=ROCK5T local driver test" 的代码签名证书时只打印指纹，不重复创建；绝不写入任何信任存储。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  在 Cert:\CurrentUser\My 准备主题为 "CN=ROCK5T local driver test"（或 -Subject 给的主题）的测试代码签名证书并打印指纹。

.DESCRIPTION
  1. 检查 Cert:\CurrentUser\My 是否已有主题为目标主题、带私钥且用途含代码签名
     （OID 1.3.6.1.5.5.7.3.3）的证书。
  2. 已有时只打印证书主题与指纹，不创建新证书。
  3. 没有时用 New-SelfSignedCertificate -Type CodeSigningCert 在 Cert:\CurrentUser\My 建一张自签证书
     并打印指纹。
  4. 本脚本绝不触碰任何信任存储（不写入 LocalMachine、Root 或 TrustedPublisher）；开发板在安装驱动包时
     由安装脚本临时导入包内导出的公钥证书并在安装结束后移除。

.PARAMETER Subject
  证书主题，缺省 "CN=ROCK5T local driver test"（日常开发包用）。发布包用
  "CN=rk3588gpu-win release test"：`pwsh -NoProfile -File tools\new-test-cert.ps1 -Subject 'CN=rk3588gpu-win release test'`。
  只在本机当前用户存储里创建一次即可，私钥不导出、不进仓库。

.EXAMPLE
  pwsh -NoProfile -File tools\new-test-cert.ps1

.EXAMPLE
  pwsh -NoProfile -File tools\new-test-cert.ps1 -Subject 'CN=rk3588gpu-win release test'
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  [string]$Subject = 'CN=ROCK5T local driver test'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$certSubject = $Subject
$codeSigningOid = '1.3.6.1.5.5.7.3.3'
$storeLocation = 'Cert:\CurrentUser\My'

function Test-HasCodeSigningEku($Cert) {
  if ($null -eq $Cert.EnhancedKeyUsageList) { return $false }
  foreach ($eku in @($Cert.EnhancedKeyUsageList)) {
    if ($null -ne $eku -and $eku.ObjectId -eq $codeSigningOid) { return $true }
  }
  return $false
}

$existing = @(Get-ChildItem -LiteralPath $storeLocation |
  Where-Object {
    $_.Subject -ceq $certSubject -and
    $_.HasPrivateKey -and
    (Test-HasCodeSigningEku $_)
  } | Sort-Object NotAfter -Descending)

if ($existing.Count -gt 0) {
  $cert = $existing[0]
  [Console]::WriteLine("existing test certificate: $($cert.Subject)")
  [Console]::WriteLine("thumbprint: $($cert.Thumbprint)")
  exit 0
}

$cert = New-SelfSignedCertificate `
  -Type CodeSigningCert `
  -Subject $certSubject `
  -CertStoreLocation $storeLocation `
  -NotAfter (Get-Date).AddYears(5)

[Console]::WriteLine("created test certificate: $($cert.Subject)")
[Console]::WriteLine("thumbprint: $($cert.Thumbprint)")
