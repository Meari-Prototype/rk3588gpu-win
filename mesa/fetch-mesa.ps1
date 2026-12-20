# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-PKG-BUILD

<#
.SYNOPSIS
  按 mesa\mesa-source.txt 把 rk3588gpu-mesa 派生仓库的指定提交拉到 mesa\src\<dir>（缺省 mesa\src\mesa-26.0.8）。

.DESCRIPTION
  用户态驱动的 mesa 源码不在本仓库中，维护在派生仓库 rk3588gpu-mesa。本脚本读 mesa\mesa-source.txt
  的 url、commit、tree、dir 四项（branch 只在按提交号浅取失败时作退路），把那个提交检出到目标目录：
    1. 目标目录不存在或为空：git init，加远端 origin，按提交号浅取一层（-Full 取完整历史），分离检出。
    2. 目标目录已是 git 仓库：HEAD 的根树已与清单相同时什么都不做；有未提交的改动时停止；
       HEAD 在某个分支上且与清单不同时也停止（免得把开发分支切走），加 -Force 才拉取并分离检出。
    3. 目标目录存在、非空又不是 git 仓库：停止。
  检出后核对 HEAD^{tree} 等于清单的 tree（清单没写 tree 时核对 HEAD 等于 commit）。根树相同即为同一份
  源码，与提交号无关：开发仓库里重放过的提交与公开仓库的提交号不同，根树相同。

  -Check 只核对，不拉取：目标目录的 HEAD^{tree} 与清单一致、且没有未提交的改动时退出码 0，否则 1。

  输出：末行 fetch-mesa: OK …、fetch-mesa: MATCH …、fetch-mesa: MISMATCH … 或 fetch-mesa: STOP <原因>。
  只写目标目录，不改本仓库的其它文件；拉取要访问 url 所在的网站。

.EXAMPLE
  pwsh -NoProfile -File mesa\fetch-mesa.ps1
.EXAMPLE
  pwsh -NoProfile -File mesa\fetch-mesa.ps1 -Check
#>
[CmdletBinding()]
param(
  # 目标目录，缺省 mesa\src\<清单的 dir>。
  [string] $Dest = '',
  # 来源清单，缺省与本脚本同目录的 mesa-source.txt。
  [string] $SourceFile = '',
  # 只核对，不拉取。
  [switch] $Check,
  # 取完整历史（缺省按提交号浅取一层）。
  [switch] $Full,
  # 目标仓库在某个分支上且与清单不同时，仍然拉取并分离检出。
  [switch] $Force
)

$ErrorActionPreference = 'Stop'

function Stop-Fetch([string]$Why) {
  [Console]::WriteLine("fetch-mesa: STOP $Why")
  exit 1
}

# 运行 git，返回去掉首尾空白的标准输出；-AllowFail 时失败返回 $null，否则停止。
function Invoke-Git([string[]]$GitArgs, [switch]$AllowFail) {
  $out = & git @GitArgs 2>&1
  if ($LASTEXITCODE -ne 0) {
    if ($AllowFail) { return $null }
    Stop-Fetch ("git $($GitArgs -join ' ') failed (exit $LASTEXITCODE): " + (($out | ForEach-Object { "$_" }) -join ' | '))
  }
  (($out | ForEach-Object { "$_" }) -join "`n").Trim()
}

if (-not (Get-Command git -CommandType Application -ErrorAction SilentlyContinue)) { Stop-Fetch 'git not found on PATH' }

# ---- 读清单：每行 键=值，# 开头为注释 ----
if ($SourceFile -eq '') { $SourceFile = Join-Path $PSScriptRoot 'mesa-source.txt' }
if (-not (Test-Path -LiteralPath $SourceFile)) { Stop-Fetch "source file not found: $SourceFile" }
$src = @{}
foreach ($line in [IO.File]::ReadAllLines($SourceFile)) {
  $t = $line.Trim()
  if ($t -eq '' -or $t.StartsWith('#')) { continue }
  $i = $t.IndexOf('=')
  if ($i -lt 1) { Stop-Fetch "bad line in $SourceFile`: $t" }
  $src[$t.Substring(0, $i).Trim()] = $t.Substring($i + 1).Trim()
}
foreach ($k in 'url', 'commit', 'dir') { if (-not $src[$k]) { Stop-Fetch "$SourceFile has no '$k'" } }
if ($src.commit -notmatch '^[0-9a-f]{40}$') { Stop-Fetch "commit is not a 40-digit hash: $($src.commit)" }
if ($src.commit -match '^0{40}$') { Stop-Fetch "$SourceFile still has the placeholder commit (all zeros); the public mesa branch has not been pinned yet" }
if ($src.tree -and $src.tree -notmatch '^[0-9a-f]{40}$') { Stop-Fetch "tree is not a 40-digit hash: $($src.tree)" }
if ($src.dir -match '[\\/]|^\.\.?$') { Stop-Fetch "dir must be a plain directory name: $($src.dir)" }

if ($Dest -eq '') { $Dest = Join-Path $PSScriptRoot (Join-Path 'src' $src.dir) }
$Dest = [IO.Path]::GetFullPath($Dest, (Get-Location).ProviderPath)
$want = if ($src.tree) { "tree $($src.tree)" } else { "commit $($src.commit)" }

# 目标仓库的现状：是否 git 仓库的根、HEAD 是否与清单一致、有无未提交改动、当前分支名。
function Get-DestState {
  $st = [ordered]@{ IsRepo = $false; Match = $false; Dirty = $false; Branch = '' }
  if (-not (Test-Path -LiteralPath (Join-Path $Dest '.git'))) { return $st }
  $top = Invoke-Git @('-C', $Dest, 'rev-parse', '--show-toplevel') -AllowFail
  if (-not $top -or [IO.Path]::GetFullPath($top) -ne $Dest.TrimEnd('\', '/')) { return $st }
  $st.IsRepo = $true
  $head = Invoke-Git @('-C', $Dest, 'rev-parse', '--verify', '-q', 'HEAD') -AllowFail
  if ($head) {
    $st.Match = if ($src.tree) { (Invoke-Git @('-C', $Dest, 'rev-parse', 'HEAD^{tree}')) -eq $src.tree } else { $head -eq $src.commit }
  }
  $st.Dirty = [bool](Invoke-Git @('-C', $Dest, 'status', '--porcelain', '--untracked-files=no'))
  $st.Branch = [string](Invoke-Git @('-C', $Dest, 'symbolic-ref', '-q', '--short', 'HEAD') -AllowFail)
  $st
}

$state = Get-DestState

# ---- -Check：只核对 ----
if ($Check) {
  if (-not $state.IsRepo) { [Console]::WriteLine("fetch-mesa: MISMATCH $Dest is not a git repository"); exit 1 }
  if (-not $state.Match) { [Console]::WriteLine("fetch-mesa: MISMATCH $Dest HEAD is not $want"); exit 1 }
  if ($state.Dirty) { [Console]::WriteLine("fetch-mesa: MISMATCH $Dest matches $want but has uncommitted changes"); exit 1 }
  [Console]::WriteLine("fetch-mesa: MATCH $Dest is at $want")
  exit 0
}

# ---- 拉取 ----
if ($state.IsRepo -and $state.Match) {
  [Console]::WriteLine("fetch-mesa: OK already at $want ($Dest)")
  exit 0
}
if ($state.IsRepo) {
  if ($state.Dirty) { Stop-Fetch "$Dest has uncommitted changes; commit or discard them first" }
  if ($state.Branch -and -not $Force) {
    Stop-Fetch "$Dest is on branch '$($state.Branch)' and differs from $want; not switching it away (add -Force to detach it at the pinned commit)"
  }
} elseif (Test-Path -LiteralPath $Dest) {
  if (@(Get-ChildItem -LiteralPath $Dest -Force).Count -gt 0) { Stop-Fetch "$Dest exists, is not empty and is not a git repository" }
}

if (-not $state.IsRepo) {
  New-Item -ItemType Directory -Force -Path $Dest | Out-Null
  Invoke-Git @('init', '-q', $Dest) | Out-Null
  Invoke-Git @('-C', $Dest, 'remote', 'add', 'origin', $src.url) | Out-Null
  [Console]::WriteLine("fetch-mesa: initialized $Dest (origin $($src.url))")
}

$depth = if ($Full) { @() } else { @('--depth', '1') }
[Console]::WriteLine("fetch-mesa: fetching $($src.commit) from $($src.url)")
$got = Invoke-Git (@('-C', $Dest, 'fetch', '--no-tags') + $depth + @($src.url, $src.commit)) -AllowFail
if ($null -eq $got) {
  # 个别服务器不允许按提交号取：退回按分支取（-Full 时完整，否则取最近 200 个提交），再看提交在不在。
  if (-not $src.branch) { Stop-Fetch "fetching $($src.commit) by hash failed and $SourceFile names no branch to fall back to" }
  $depth = if ($Full) { @() } else { @('--depth', '200') }
  [Console]::WriteLine("fetch-mesa: fetch by hash refused; fetching branch $($src.branch)")
  Invoke-Git (@('-C', $Dest, 'fetch', '--no-tags') + $depth + @($src.url, "refs/heads/$($src.branch)")) | Out-Null
}
if ($null -eq (Invoke-Git @('-C', $Dest, 'cat-file', '-e', "$($src.commit)^{commit}") -AllowFail)) {
  Stop-Fetch "commit $($src.commit) is not in what was fetched from $($src.url)"
}
Invoke-Git @('-C', $Dest, '-c', 'advice.detachedHead=false', 'checkout', '-q', '--detach', $src.commit) | Out-Null

$tree = Invoke-Git @('-C', $Dest, 'rev-parse', 'HEAD^{tree}')
if ($src.tree -and $tree -ne $src.tree) { Stop-Fetch "checked out $($src.commit) but its tree is $tree, expected $($src.tree)" }
[Console]::WriteLine("fetch-mesa: OK commit=$($src.commit) tree=$tree dir=$Dest")
