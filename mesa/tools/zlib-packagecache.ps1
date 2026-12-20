# 核对磁盘着色器缓存需要的 zlib 源码包与 meson 补丁在源码树的
# subprojects\packagecache 里。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-PKG-BUILD
#
# 构建使用 --wrap-mode=nodownload，meson 按 subprojects\zlib.wrap 的
# source_filename、source_hash、patch_filename 与 patch_hash 核对这两个文件；
# 缺一个或哈希不符时 meson 无法配置 zlib 子项目，磁盘缓存也就编不出来。
#
# 两份文件的上游原件在外部源码根的 zlib-wrap 目录。外部源码根优先读环境变量
# RK3588GPU_EXT_SRC，不设时取仓库相邻目录 ..\ext-src。目标源码树缺文件时从那里
# 复制进去，再按 wrap 里的哈希核对一次。-Check 仅核对，不复制。
#
# 输出约定：每份缺文件写一行 missing:，哈希不符写一行
# hash mismatch: <文件名> <实际> <期望>；齐全时末行 zlib packagecache ok。
# 齐全且退出码 0，否则退出码 1。脚本只读 wrap 与外部源码根，写入的只有目标源码
# 树的 subprojects\packagecache。

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Src,
    [switch]$Check
)

$ErrorActionPreference = 'Stop'

# 外部源码根下的原材料目录：与 mesa\tools\d3d12-subprojects.ps1 的缺省值同一取法，
# 不随构建目录或源码树变化。仓库根是本脚本的上两级。
$ExtSrc = if ($env:RK3588GPU_EXT_SRC) { [System.IO.Path]::GetFullPath($env:RK3588GPU_EXT_SRC) } else { [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\ext-src')) }
$Origin = Join-Path $ExtSrc 'zlib-wrap'

# 读 wrap 文件里 wrap-file 一节的键值。忽略节名、注释与空行；同一键只保留
# 第一次出现的值，因为本脚本只用到四项，它们在文件里各出现一次。
function Read-Wrap([string]$Path) {
    $map = @{}
    foreach ($line in [System.IO.File]::ReadAllLines($Path)) {
        $text = $line.Trim()
        if ($text -eq '' -or $text.StartsWith('#') -or $text.StartsWith(';') -or $text.StartsWith('[')) {
            continue
        }
        $i = $text.IndexOf('=')
        if ($i -gt 0) {
            $map[$text.Substring(0, $i).Trim()] = $text.Substring($i + 1).Trim()
        }
    }
    return $map
}

if (-not [System.IO.Path]::IsPathRooted($Src)) {
    $Src = Join-Path (Get-Location).Path $Src
}
$Src = [System.IO.Path]::GetFullPath($Src).TrimEnd('\')

$WrapPath = Join-Path $Src 'subprojects\zlib.wrap'
$PackageCache = Join-Path $Src 'subprojects\packagecache'

$reasons = New-Object System.Collections.Generic.List[string]

$wrap = $null
if (-not (Test-Path -LiteralPath $WrapPath)) {
    $reasons.Add('missing: subprojects\zlib.wrap') | Out-Null
} else {
    $wrap = Read-Wrap $WrapPath
}

# 两份文件各由 wrap 里的一对键描述。键缺一个时 meson 同样无法核对，按缺失计。
$items = @()
if ($null -ne $wrap) {
    foreach ($pair in @(@('source_filename', 'source_hash'), @('patch_filename', 'patch_hash'))) {
        $nameKey = $pair[0]
        $hashKey = $pair[1]
        if ([string]::IsNullOrWhiteSpace($wrap[$nameKey]) -or [string]::IsNullOrWhiteSpace($wrap[$hashKey])) {
            $reasons.Add("missing: subprojects\zlib.wrap has no $nameKey or $hashKey") | Out-Null
            continue
        }
        $items += [pscustomobject]@{
            Name = $wrap[$nameKey]
            Hash = $wrap[$hashKey].ToLowerInvariant()
        }
    }
}

if ($items.Count -gt 0) {
    $copied = 0
    foreach ($item in $items) {
        $destination = Join-Path $PackageCache $item.Name

        if (-not (Test-Path -LiteralPath $destination) -and -not $Check) {
            $from = Join-Path $Origin $item.Name
            if (Test-Path -LiteralPath $from) {
                New-Item -ItemType Directory -Force -Path $PackageCache | Out-Null
                Copy-Item -LiteralPath $from -Destination $destination -Force
                $copied++
            }
        }

        if (-not (Test-Path -LiteralPath $destination)) {
            $reasons.Add("missing: $($item.Name)") | Out-Null
            continue
        }

        $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $destination).Hash.ToLowerInvariant()
        if ($actual -ne $item.Hash) {
            $reasons.Add("hash mismatch: $($item.Name) $actual $($item.Hash)") | Out-Null
        }
    }

    if ($copied -gt 0) {
        Write-Output "copied zlib package files: $copied"
    }
}

foreach ($reason in $reasons) {
    Write-Output $reason
}

if ($reasons.Count -gt 0) {
    exit 1
}

Write-Output 'zlib packagecache ok'
exit 0
