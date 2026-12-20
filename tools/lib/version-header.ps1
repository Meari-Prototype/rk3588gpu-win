# version-header.ps1：tools\build-usbc.ps1 与 tools\build-regpeek.ps1 共用的版本头写回。构建脚本 dot-source 本文件，
#   在编译与签名的 try 之后由 finally 调用：
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
#     . (Join-Path $PSScriptRoot 'lib\version-header.ps1')
#     $packaged = $false
#     try { <写出包版本的版本头、编译、签名>; $packaged = $true }
#     finally { Restore-VersionHeader $versionHeader <缺省内容> $packaged }
#
#   版本头纳入版本管理，提交的是缺省内容；出包时写进本次版本号，结束后写回缺省内容，打包工作树不留改动。
#   写回本身也可能失败（文件被编辑器、杀毒软件或另一个构建进程占用，没有写权限）。finally 里抛出的新异常会盖掉
#   try 里正在抛出的异常，所以写回失败时按编译与签名是否成功分两种处置：
#     - 编译或签名已经失败（$Packaged 为假，包括按 Ctrl+C 中断）：只写一行警告，编译或签名的错误与退出码不变；
#     - 编译与签名成功（$Packaged 为真）：抛错，脚本以失败退出。包本身是好的，但工作树留着出包版本的版本头，
#       不能当作成功。
#   警告与错误都写出版本头的路径与原因（英文，经 ssh 与日志传回不乱码）。
#   本文件只定义函数，不执行动作，不改调用方的选项。

# 把 $Path 写成 $Text（UTF-8 无 BOM，换行由调用方按检出时的形态给出）。内容逐字节相同时不写：一写，包含版本头的
# 源文件下次就要重编。
function Restore-VersionHeader {
  param(
    [Parameter(Mandatory)][string]$Path,
    [Parameter(Mandatory)][string]$Text,
    [Parameter(Mandatory)][bool]$Packaged
  )
  try {
    if (-not (Test-Path -LiteralPath $Path) -or [IO.File]::ReadAllText($Path) -cne $Text) {
      [IO.File]::WriteAllText($Path, $Text, [Text.UTF8Encoding]::new($false))
    }
  } catch {
    $reason = $_.Exception.Message
    if ($Packaged) {
      throw "version header write-back failed: $Path ($reason); the package is built, but the working tree keeps the stamped header"
    }
    Write-Warning "version header write-back failed: $Path ($reason); the build error that follows is the original one"
  }
}
