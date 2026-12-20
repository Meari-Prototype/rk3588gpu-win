# install-panvk-linux.ps1：把驱动包里的 Linux 版 PanVK 装进来宾的 WSL 发行版。
# 装两件：/usr/lib/libvulkan_panfrost.so 与
# /usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json。
# 给 -GlDir 或 -WithGl 时另装 zink 的 GL 库与 GL 探针：libEGL.so.1、libGLESv2.so.2、
# libgallium-<mesa 版本>.so 装进 /usr/lib/rk3588gpu-gl/（本项目自己的目录，不覆盖发行版的
# 文件，运行时用 LD_LIBRARY_PATH 指它），glprobe-linux 装成 /usr/local/bin/glprobe-linux。
# 驱动库目录名从服务键 rk3588gpu 的 ImagePath 取，不解析 pnputil 的本地化输出。
# 发行版里用 coreutils 的 install -D -m 644：目标目录不存在时一并建出，权限为 644。
# 不装包、不下载；不修改宿主的注册表与 WSL 配置。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  pwsh -NoProfile -File tools\wsl\install-panvk-linux.ps1 [-Distro <名>] [-ImagePath <值>]
    [-GlDir <宿主目录> | -WithGl] [-DryRun]

.DESCRIPTION
  1. -Distro 不写时取 WSL 的缺省发行版（-l -v 里带 * 的那一行）。
  2. 从服务键 rk3588gpu 的 ImagePath 取驱动库目录名，形如
     rk3588gpu.inf_arm64_<16 位十六进制>。
  3. 在发行版里执行两条 install：驱动库与 ICD 清单。
  4. 给了 -GlDir 或 -WithGl 时，再把 GL 三件（权限 644）与 GL 探针（权限 755）装进来宾。
  -GlDir：宿主上放 GL 库的目录（构建产物是 out\linux-aarch64\gl\）。GL 探针先找
  <GlDir>\glprobe-linux，没有时找构建产物的位置 <GlDir>\..\tests\glprobe-linux。宿主路径按
  WSL 缺省的挂载点换成 /mnt/<盘符小写>/...。
  -WithGl：从驱动库目录取同一组文件（驱动包把它们与 libvulkan_panfrost.so 放在同一目录），
  文件清单读宿主的 %SystemRoot%\System32\DriverStore\FileRepository\<目录名>\。
  -GlDir 与 -WithGl 只能给一个。两个都不给时只装 PanVK 两件。
  GL 库的组成：libEGL.so.1、libGLESv2.so.2 各一份，libgallium-*.so 正好一份（文件名带 mesa
  版本）；缺件或 libgallium 不止一份时写出目录与文件名，退出码 1。
  -ImagePath 只在自测里用：给了它就不读注册表，按这段文本取目录名（空串也算给了，
  按格式不对处理）；板上不写，仍读服务键。
  -DryRun 只列要执行的 install 命令并退出 0，不查 WSL、不读注册表。给 -GlDir 时读该目录列出
  GL 的命令；给 -WithGl 时驱动库目录在宿主上存在就按它列，不存在时（例如电脑上自测）
  libgallium 的文件名写成 libgallium-<version>.so。
  失败时写对象（服务键、路径、文件）、字段与取值，退出码 1。
#>
#Requires -Version 7.0
[CmdletBinding(PositionalBinding = $false)]
param(
  # 不写时用 WSL 的缺省发行版
  [string]$Distro = '',
  # 自测注入用：宿主的 ImagePath。不写表示从注册表读，板上就是这样
  [string]$ImagePath = '',
  # 宿主上放 GL 库的目录；不写时不装 GL
  [string]$GlDir = '',
  # 从驱动库目录装 GL 库与 GL 探针
  [switch]$WithGl,
  [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

$ServiceKey = 'HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu'
$ServiceValue = 'ImagePath'
# 目录名必须正好是 rk3588gpu.inf_arm64_<16 位十六进制>：只取任意一段目录名的话，
# 指向同名前缀的别的目录（例如 FileRepository\foo\rk3588gpu.sys）也会被判合法。
$StorePattern = '^\\SystemRoot\\System32\\DriverStore\\FileRepository\\(rk3588gpu\.inf_arm64_[0-9a-fA-F]{16})\\rk3588gpu\.sys$'
$StorePlaceholder = 'rk3588gpu.inf_arm64_<hash>'
$SoName = 'libvulkan_panfrost.so'
$IcdName = 'panfrost_icd.linux.aarch64.json'
$SoTarget = '/usr/lib/libvulkan_panfrost.so'
$IcdTarget = '/usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json'
$GlTargetDir = '/usr/lib/rk3588gpu-gl'
$GlProbeName = 'glprobe-linux'
$GlProbeTarget = '/usr/local/bin/glprobe-linux'
# GL 库里文件名固定的两件；libgallium 的文件名带 mesa 版本，另按通配找。
$GlFixedNames = @('libEGL.so.1', 'libGLESv2.so.2')
$GlGalliumFilter = 'libgallium-*.so'
$GlGalliumPlaceholder = 'libgallium-<version>.so'

# 程序输出一律英文：经 ssh 传回的中文会乱码，自测也要能逐行比对。
function Out-Line([string]$Text) { [Console]::WriteLine($Text) }

# 失败一律走这里：一行 FAIL，写出阶段、对象、字段与取值，退出码 1。
function Fail([string]$Text) {
  Out-Line "FAIL $Text"
  exit 1
}

# 纯函数：从 ImagePath 取驱动库目录名；形式不合时返回 $null。
function Get-StoreDir([string]$ImagePath) {
  if (-not $ImagePath) { return $null }
  if ($ImagePath -notmatch $StorePattern) { return $null }
  return $Matches[1]
}

# 读服务键的 ImagePath 并取目录名。失败写出服务键、字段与取值：
# key-missing（键不在）、read-failed（读不了）、value-missing（键在但值不在）、
# empty（值为空）、format（形式不合，附原始取值）。
function Read-StoreDir {
  if (-not (Test-Path -LiteralPath $ServiceKey)) {
    Fail "stage=store key=$ServiceKey field=$ServiceValue value=key-missing"
  }
  try {
    $item = Get-ItemProperty -LiteralPath $ServiceKey -ErrorAction Stop
  } catch {
    Fail "stage=store key=$ServiceKey field=$ServiceValue value=read-failed"
  }
  $prop = $item.PSObject.Properties[$ServiceValue]
  if ($null -eq $prop) {
    Fail "stage=store key=$ServiceKey field=$ServiceValue value=value-missing"
  }
  $path = "$($prop.Value)"
  if (-not $path) {
    Fail "stage=store key=$ServiceKey field=$ServiceValue value=empty"
  }
  $dir = Get-StoreDir $path
  if (-not $dir) {
    Fail "stage=store key=$ServiceKey field=$ServiceValue value=format imagepath=$path"
  }
  return $dir
}

# 缺省发行版：-l -v 里带 * 的那一行。星号与列位置不随系统语言变，不解析标签文字。
function Get-DefaultDistro {
  $out = @(& wsl.exe -l -v 2>&1)
  foreach ($line in $out) {
    if (("$line") -match '^\s*\*\s+(\S+)') { return $Matches[1] }
  }
  return ''
}

# 纯函数：宿主的绝对路径换成 WSL 缺省挂载点下的路径（C:\a\b → /mnt/c/a/b）。
# 不经 wslpath：-DryRun 不查 WSL，实装与预演要给出同一条命令。
function ConvertTo-MountPath([string]$HostPath) {
  $full = [IO.Path]::GetFullPath($HostPath)
  if ($full -notmatch '^([A-Za-z]):\\(.*)$') { return $null }
  $rest = $Matches[2] -replace '\\', '/'
  return "/mnt/$($Matches[1].ToLowerInvariant())/$rest".TrimEnd('/')
}

# 在宿主目录里找 GL 库：两件固定名各一份，libgallium-*.so 正好一份。缺件时写出目录与文件名。
# 返回宿主上的文件名列表（不含路径），顺序固定：libEGL、libGLESv2、libgallium。
function Get-GlLibNames([string]$HostDir) {
  foreach ($n in $GlFixedNames) {
    if (-not (Test-Path -LiteralPath (Join-Path $HostDir $n) -PathType Leaf)) {
      Fail "stage=gl dir=$HostDir field=file value=missing name=$n"
    }
  }
  $gallium = @(Get-ChildItem -LiteralPath $HostDir -Filter $GlGalliumFilter -File | ForEach-Object { $_.Name } | Sort-Object)
  if ($gallium.Count -ne 1) {
    Fail "stage=gl dir=$HostDir field=$GlGalliumFilter value=count=$($gallium.Count) expected=1 names=$($gallium -join ',')"
  }
  return @($GlFixedNames + $gallium)
}

# 在发行版里装一个文件。失败写出文件、目标与退出码，wsl.exe 的错误文本附在 detail= 之后。
function Install-File([string]$Name, [string]$Source, [string]$Target, [string]$Mode = '644') {
  $wslArgs = @('-d', $Name, '--exec', 'install', '-D', '-m', $Mode, $Source, $Target)
  $out = & wsl.exe @wslArgs 2>&1
  $code = $LASTEXITCODE
  if ($code -ne 0) {
    $detail = ((@($out) | ForEach-Object { "$_" }) -join ' ') -replace '\s+', ' '
    $line = "stage=install file=$Source target=$Target field=exit value=$code"
    if ($detail.Trim()) { $line += " detail=$($detail.Trim())" }
    Fail $line
  }
}

# 取驱动库目录名：显式给了 -ImagePath 就用它（自测注入，不读注册表；空串也算给了，
# 按格式不对处理），否则读服务键。格式不对时写出原始取值。
$injectedStore = $null
$hasInjected = $PSBoundParameters.ContainsKey('ImagePath')
if ($hasInjected) {
  $injectedStore = Get-StoreDir $ImagePath
  if (-not $injectedStore) {
    Fail "stage=store field=$ServiceValue value=format imagepath=$ImagePath"
  }
}

# wsl.exe 自己的输出按 UTF-8 读；本脚本的输出也统一为 UTF-8。
$env:WSL_UTF8 = '1'
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)

if ($GlDir -and $WithGl) {
  Fail 'stage=args field=GlDir,WithGl value=both (give one of them)'
}

# GL 一组要装的文件：每项是 @{ Source = <来宾里的源路径>; Target = <目标>; Mode = <权限> }。
# -GlDir 的源路径是宿主目录的挂载路径；-WithGl 的源路径是驱动库目录，文件清单读宿主的
# 驱动库目录，-DryRun 且该目录不存在时 libgallium 用占位名。$Store 为驱动库目录名。
function Get-GlPlan([string]$Store) {
  if ($GlDir) {
    if (-not (Test-Path -LiteralPath $GlDir -PathType Container)) {
      Fail "stage=gl dir=$GlDir field=exists value=0"
    }
    $mount = ConvertTo-MountPath $GlDir
    if (-not $mount) { Fail "stage=gl dir=$GlDir field=mount-path value=not-a-drive-path" }
    $libs = Get-GlLibNames $GlDir
    $plan = @($libs | ForEach-Object { @{ Source = "$mount/$_"; Target = "$GlTargetDir/$_"; Mode = '644' } })
    # 探针：同目录优先，其次是构建产物的位置 <GlDir>\..\tests\。
    $probe = Join-Path $GlDir $GlProbeName
    if (-not (Test-Path -LiteralPath $probe -PathType Leaf)) {
      $probe = Join-Path (Split-Path -Parent ([IO.Path]::GetFullPath($GlDir))) "tests\$GlProbeName"
    }
    if (-not (Test-Path -LiteralPath $probe -PathType Leaf)) {
      Fail "stage=gl dir=$GlDir field=file value=missing name=$GlProbeName (looked in the dir and in ..\tests)"
    }
    $plan += @{ Source = (ConvertTo-MountPath $probe); Target = $GlProbeTarget; Mode = '755' }
    return $plan
  }
  $hostStore = Join-Path $env:SystemRoot "System32\DriverStore\FileRepository\$Store"
  if (Test-Path -LiteralPath $hostStore -PathType Container) {
    $libs = Get-GlLibNames $hostStore
    if (-not (Test-Path -LiteralPath (Join-Path $hostStore $GlProbeName) -PathType Leaf)) {
      Fail "stage=gl dir=$hostStore field=file value=missing name=$GlProbeName"
    }
  } elseif ($DryRun) {
    $libs = @($GlFixedNames + $GlGalliumPlaceholder)
  } else {
    Fail "stage=gl dir=$hostStore field=exists value=0"
  }
  $plan = @($libs | ForEach-Object { @{ Source = "/usr/lib/wsl/drivers/$Store/$_"; Target = "$GlTargetDir/$_"; Mode = '644' } })
  $plan += @{ Source = "/usr/lib/wsl/drivers/$Store/$GlProbeName"; Target = $GlProbeTarget; Mode = '755' }
  return $plan
}

$withAnyGl = [bool]$GlDir -or $WithGl

if ($DryRun) {
  $d = if ($Distro) { $Distro } else { '<default>' }
  $store = if ($hasInjected) { $injectedStore } else { $StorePlaceholder }
  Out-Line "CMD wsl.exe -d $d --exec install -D -m 644 /usr/lib/wsl/drivers/$store/$SoName $SoTarget"
  Out-Line "CMD wsl.exe -d $d --exec install -D -m 644 /usr/lib/wsl/drivers/$store/$IcdName $IcdTarget"
  if ($withAnyGl) {
    foreach ($p in (Get-GlPlan $store)) {
      Out-Line "CMD wsl.exe -d $d --exec install -D -m $($p.Mode) $($p.Source) $($p.Target)"
    }
  }
  exit 0
}

if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
  Fail 'stage=wsl key=wsl.exe field=found value=0'
}

$name = $Distro
if (-not $name) {
  $name = Get-DefaultDistro
  if (-not $name) { Fail 'stage=distro key=wsl.exe field=default-distro value=missing' }
}

$store = if ($hasInjected) { $injectedStore } else { Read-StoreDir }
$soSource = "/usr/lib/wsl/drivers/$store/$SoName"
$icdSource = "/usr/lib/wsl/drivers/$store/$IcdName"
# GL 清单在装任何文件之前取齐：缺件时一件都不装，来宾里不留半套库。
$glPlan = @()
if ($withAnyGl) { $glPlan = @(Get-GlPlan $store) }
Install-File $name $soSource $SoTarget
Install-File $name $icdSource $IcdTarget
$glResult = ''
if ($withAnyGl) {
  foreach ($p in $glPlan) { Install-File $name $p.Source $p.Target $p.Mode }
  $glResult = " gl=$GlTargetDir gl_files=$($glPlan.Count - 1) glprobe=$GlProbeTarget"
}
Out-Line "RESULT distro=$name store=$store so=$SoTarget icd=$IcdTarget$glResult exit=0"
exit 0
