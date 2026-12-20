# 把 dxil-spirv、dxbc-spirv 与本机 Vulkan SDK 的 SPIR-V 头复制到 mesa 源码树的
# subprojects。构建使用 --wrap-mode=nodownload，不会下载。复制进去的源码不进 git
# （subprojects/.gitignore 放行的是 *.wrap 与 packagefiles/ 下的补丁）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：INS-PKG-BUILD
#
# 三处：
#   <Src>\subprojects\dxil-spirv\
#   <Src>\subprojects\dxbc-spirv\
#   <Src>\subprojects\dxil-spirv\third_party\spirv-headers\include\spirv\unified1\
# 每处写 SOURCE.txt：来源路径、git 提交（SPIR-V 头没有 git 仓库时 commit 为 none，
# 另记 SPV_VERSION、SPV_REVISION 与 spirv.hpp 的 sha256）、复制时刻。
#
# dxil-spirv 复制 meson.build 列出的源文件、它的包含目录、这些文件引用到的头，
# 以及 LICENSE.MIT。不复制 .git、reference、reference-dxbc、shaders。
# dxbc-spirv 放在主项目的 subprojects 下：meson 配置子项目时，子项目再要的子项目
# 从主项目的 subprojects 取。翻译库的 meson.build 还写了
# include_directories('subprojects/dxbc-spirv')，配置时该目录必须存在，因此在
# 翻译库目录下建一个连接，指向主项目的那一份。
#
# 本项目对翻译库的补丁放在 <Src>\subprojects\packagefiles\<库名>\*.patch（随 mesa
# 树提交，以 LF 保存）。复制之后按文件名的序数次序逐个 git apply 打上；打之前把
# 补丁涉及的文件规范成 LF，原件仓库检出的是 CRLF 还是 LF 都能打上。SOURCE.txt
# 每个补丁记一行 "patch <文件名>: <sha256>"。补丁目录不存在或没有补丁时不打、
# 不记，行为与没有补丁时相同。复制、打补丁与写 SOURCE.txt 都先在
# subprojects\.d3d12-subprojects.stage 里做，全部成功后才换掉旧目录；失败时旧目录
# 不动。因此对打过补丁的目录重跑结果相同。git apply 的运行方式与"打上"的判定见
# Invoke-GitApply。
#
# -Check 仅核对，不复制。缺项时每项写一行 missing:，退出码 1。齐全时末行
# subprojects ok，退出码 0。补丁一项核对三件事：SOURCE.txt 记的补丁与补丁目录
# 里的一一对应、sha256 相同，且每个补丁能反向打（git apply -R --check，即已经
# 打上）。
#
# -DxilOrigin、-DxbcOrigin 换掉翻译库原件仓库的位置。缺省为外部源码根下的 dxil-spirv 与
# dxbc-spirv：外部源码根优先读环境变量 RK3588GPU_EXT_SRC，不设时取仓库相邻目录 ..\ext-src。
# 用于核对补丁与原件行尾无关：例如以 core.autocrlf=false 克隆一份 LF 检出的原件。
#
# SPIR-V 头取自 Vulkan SDK 的 Include\spirv\unified1。SDK 目录优先读安装器设的环境变量
# VULKAN_SDK，不设时取 C:\VulkanSDK\1.4.363.0。

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$Src,
    [switch]$Check,
    # 缺省按 RK3588GPU_EXT_SRC 或 <仓库根>\..\ext-src 求（仓库根是本脚本的上两级）。
    [string]$DxilOrigin = (Join-Path $(if ($env:RK3588GPU_EXT_SRC) { [System.IO.Path]::GetFullPath($env:RK3588GPU_EXT_SRC) } else { [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\ext-src')) }) 'dxil-spirv'),
    [string]$DxbcOrigin = (Join-Path $(if ($env:RK3588GPU_EXT_SRC) { [System.IO.Path]::GetFullPath($env:RK3588GPU_EXT_SRC) } else { [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\ext-src')) }) 'dxbc-spirv')
)

$ErrorActionPreference = 'Stop'

# 环境里的 GIT_DIR、GIT_WORK_TREE、GIT_INDEX_FILE 改变 git 找仓库的方式：读原件仓库的
# 提交号会读到别的仓库，git apply 会按别的仓库解释路径并跳过文件。本脚本以单独的进程
# 运行（pwsh -File），开头清掉这三个变量，只影响本进程。用 Remove-Item 删：PowerShell
# 把传给 .NET 的 $null 换成空串，SetEnvironmentVariable($n, $null) 会留下值为空的变量。
foreach ($n in @('GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE')) {
    Remove-Item -LiteralPath "Env:$n" -ErrorAction SilentlyContinue
}

$VulkanSdk = if ($env:VULKAN_SDK) { [System.IO.Path]::GetFullPath($env:VULKAN_SDK) } else { 'C:\VulkanSDK\1.4.363.0' }
$SpirvOrigin = Join-Path $VulkanSdk 'Include\spirv\unified1'

$DxilExcludePrefixes = @(
    '.git',
    '.github',
    'reference',
    'reference-dxbc',
    'shaders',
    'misc',
    'external',
    'subprojects',
    'pkg-config',
    'third_party\SPIRV-Cross',
    'third_party\SPIRV-Tools',
    'third_party\cli_parser',
    'third_party\spirv-headers'
)

function Normalize-Full([string]$Path) {
    return [System.IO.Path]::GetFullPath($Path).TrimEnd('\')
}

function Same-Path([string]$A, [string]$B) {
    return [string]::Equals((Normalize-Full $A), (Normalize-Full $B), [StringComparison]::OrdinalIgnoreCase)
}

if (-not [System.IO.Path]::IsPathRooted($Src)) {
    $Src = Join-Path (Get-Location).Path $Src
}
$Src = Normalize-Full $Src
$DxilOrigin = Normalize-Full $DxilOrigin
$DxbcOrigin = Normalize-Full $DxbcOrigin

$DxilDst = Join-Path $Src 'subprojects\dxil-spirv'
$DxbcDst = Join-Path $Src 'subprojects\dxbc-spirv'
$SpirvDst = Join-Path $DxilDst 'third_party\spirv-headers\include\spirv\unified1'
$SpirvMeta = Join-Path $DxilDst 'third_party\spirv-headers'
$DxbcLink = Join-Path $DxilDst 'subprojects\dxbc-spirv'

function Assert-UnderSrc([string]$Path) {
    $full = Normalize-Full $Path
    if (-not ($full.Equals($Src, [StringComparison]::OrdinalIgnoreCase) -or
              $full.StartsWith($Src + '\', [StringComparison]::OrdinalIgnoreCase))) {
        throw "refuse to write outside the source tree: $full"
    }
}

function Get-GitHead([string]$Repo) {
    $out = & git -C $Repo rev-parse HEAD 2>&1
    if ($LASTEXITCODE -ne 0) { return $null }
    return ("$out".Trim() -split "`n")[0].Trim()
}

function Read-SourceTxt([string]$Path) {
    $map = @{}
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    foreach ($line in [System.IO.File]::ReadAllLines($Path)) {
        $i = $line.IndexOf(':')
        if ($i -gt 0) {
            $map[$line.Substring(0, $i).Trim()] = $line.Substring($i + 1).Trim()
        }
    }
    return $map
}

function Write-SourceTxt([string]$Path, [string[]]$Lines) {
    $dir = Split-Path -Parent $Path
    if (-not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }
    $enc = New-Object System.Text.UTF8Encoding $false
    [System.IO.File]::WriteAllLines($Path, $Lines, $enc)
}

function Get-Stamp {
    return (Get-Date).ToString('yyyy-MM-ddTHH:mm:ssK')
}

function Get-SpirvIdentity([string]$HeaderPath) {
    if (-not (Test-Path -LiteralPath $HeaderPath)) { return $null }
    $text = [System.IO.File]::ReadAllText($HeaderPath)
    $ver = $null
    $rev = $null
    if ($text -match '(?m)^#define\s+SPV_VERSION\s+(0x[0-9A-Fa-f]+)\s*$') { $ver = $Matches[1].ToLower() }
    if ($text -match '(?m)^#define\s+SPV_REVISION\s+(\d+)\s*$') { $rev = $Matches[1] }
    $sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $HeaderPath).Hash.ToLower()
    return @{ version = $ver; revision = $rev; sha256 = $sha }
}

function Test-ExcludedRel([string]$Rel) {
    $rel = ($Rel -replace '/', '\').TrimStart('\')
    foreach ($ex in $DxilExcludePrefixes) {
        if ($rel.Equals($ex, [StringComparison]::OrdinalIgnoreCase) -or
            $rel.StartsWith($ex + '\', [StringComparison]::OrdinalIgnoreCase)) {
            return $true
        }
    }
    return $false
}

function Remove-Junctions([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return }
    $dirs = @(Get-ChildItem -LiteralPath $Path -Force -Directory -ErrorAction SilentlyContinue)
    foreach ($d in $dirs) {
        if ($d.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
            & cmd.exe /c "rmdir `"$($d.FullName)`"" | Out-Null
        } else {
            Remove-Junctions $d.FullName
        }
    }
}

function Remove-Tree([string]$Path) {
    Assert-UnderSrc $Path
    if (-not (Test-Path -LiteralPath $Path)) { return }
    Remove-Junctions $Path
    Remove-Item -LiteralPath $Path -Recurse -Force
}

function Copy-DxilTree([string]$DstDir) {
    Assert-UnderSrc $DstDir
    $mesonPath = Join-Path $DxilOrigin 'meson.build'
    if (-not (Test-Path -LiteralPath $mesonPath)) {
        throw "dxil-spirv meson.build is missing: $mesonPath"
    }
    $meson = [System.IO.File]::ReadAllText($mesonPath)
    $seeds = New-Object System.Collections.Generic.List[string]
    $seeds.Add('meson.build') | Out-Null
    $seeds.Add('LICENSE.MIT') | Out-Null
    foreach ($m in [regex]::Matches($meson, "'([^']+\.(?:cpp|cc|c|h|hpp))'")) {
        $seeds.Add(($m.Groups[1].Value -replace '/', '\')) | Out-Null
    }
    $bulk = @(
        'bc',
        'debug',
        'util',
        'opcodes',
        'third_party\bc-decoder',
        'third_party\glslang-spirv'
    )
    $copied = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $queue = New-Object System.Collections.Generic.Queue[string]
    if (-not (Test-Path -LiteralPath $DstDir)) {
        New-Item -ItemType Directory -Force -Path $DstDir | Out-Null
    }

    function Add-One([string]$Rel) {
        $rel = ($Rel -replace '/', '\').TrimStart('\')
        if ([string]::IsNullOrWhiteSpace($rel)) { return }
        if ($copied.Contains($rel)) { return }
        if (Test-ExcludedRel $rel) { return }
        $from = Join-Path $DxilOrigin $rel
        if (-not (Test-Path -LiteralPath $from -PathType Leaf)) {
            throw "dxil-spirv is missing a file meson.build uses: $rel"
        }
        $to = Join-Path $DstDir $rel
        Assert-UnderSrc $to
        $parent = Split-Path -Parent $to
        if ($parent -and -not (Test-Path -LiteralPath $parent)) {
            New-Item -ItemType Directory -Force -Path $parent | Out-Null
        }
        Copy-Item -LiteralPath $from -Destination $to -Force
        [void]$copied.Add($rel)
        $queue.Enqueue($rel)
    }

    foreach ($dir in $bulk) {
        $abs = Join-Path $DxilOrigin $dir
        if (-not (Test-Path -LiteralPath $abs -PathType Container)) {
            throw "dxil-spirv include directory is missing: $dir"
        }
        Get-ChildItem -LiteralPath $abs -Recurse -File -Force | ForEach-Object {
            $rel = $_.FullName.Substring($DxilOrigin.Length).TrimStart('\')
            Add-One $rel
        }
    }
    foreach ($rel in $seeds) { Add-One $rel }

    $incDirs = @(
        '',
        'bc',
        'debug',
        'util',
        'opcodes',
        'third_party\bc-decoder',
        'third_party\glslang-spirv'
    )
    while ($queue.Count -gt 0) {
        $rel = $queue.Dequeue()
        $text = [System.IO.File]::ReadAllText((Join-Path $DstDir $rel))
        foreach ($m in [regex]::Matches($text, '^\s*#\s*include\s*[<"]([^">]+)[">]', 'Multiline')) {
            $inc = ($m.Groups[1].Value -replace '/', '\').Trim()
            if ($inc -match '^[A-Za-z]:\\' -or $inc.StartsWith('\\')) { continue }
            $candidates = New-Object System.Collections.Generic.List[string]
            $incDir = Split-Path -Parent $rel
            if ([string]::IsNullOrEmpty($incDir)) { $candidates.Add($inc) | Out-Null }
            else { $candidates.Add((Join-Path $incDir $inc)) | Out-Null }
            foreach ($d in $incDirs) {
                if ($d -eq '') { $candidates.Add($inc) | Out-Null }
                else { $candidates.Add((Join-Path $d $inc)) | Out-Null }
            }
            foreach ($cand in $candidates) {
                $norm = ($cand -replace '/', '\').TrimStart('\')
                if ($norm.Contains('..')) { continue }
                if (Test-ExcludedRel $norm) { continue }
                $from = Join-Path $DxilOrigin $norm
                if (Test-Path -LiteralPath $from -PathType Leaf) {
                    Add-One $norm
                    break
                }
            }
        }
    }
    Write-Host ("copied dxil-spirv files: {0}" -f $copied.Count)
}

function Copy-DxbcTree([string]$DstDir) {
    Assert-UnderSrc $DstDir
    if (-not (Test-Path -LiteralPath (Join-Path $DxbcOrigin 'meson.build'))) {
        throw "dxbc-spirv meson.build is missing: $DxbcOrigin"
    }
    New-Item -ItemType Directory -Force -Path $DstDir | Out-Null
    # /XD .git：不把仓库元数据复制进来。退出码 0～7 表示 robocopy 已复制或没有差异。
    # robocopy 以 1 表示成功复制；关掉原生命令的错误升级，避免被当成失败。
    $savedNative = $PSNativeCommandUseErrorActionPreference
    $PSNativeCommandUseErrorActionPreference = $false
    & robocopy $DxbcOrigin $DstDir /E /XD .git /NFL /NDL /NJH /NJS /nc /ns /np > $null
    $rc = $LASTEXITCODE
    $PSNativeCommandUseErrorActionPreference = $savedNative
    if ($rc -ge 8) { throw "robocopy dxbc-spirv failed with exit $rc" }
}

function Copy-SpirvHeaders([string]$DstDir) {
    Assert-UnderSrc $DstDir
    $header = Join-Path $SpirvOrigin 'spirv.hpp'
    if (-not (Test-Path -LiteralPath $header)) {
        throw "SPIR-V header is missing: $header"
    }
    New-Item -ItemType Directory -Force -Path $DstDir | Out-Null
    Copy-Item -Path (Join-Path $SpirvOrigin '*') -Destination $DstDir -Force
}

function New-DxbcLink {
    Assert-UnderSrc $DxbcLink
    $parent = Split-Path -Parent $DxbcLink
    if (-not (Test-Path -LiteralPath $parent)) {
        New-Item -ItemType Directory -Force -Path $parent | Out-Null
    }
    if (Test-Path -LiteralPath $DxbcLink) {
        $item = Get-Item -LiteralPath $DxbcLink -Force
        if ($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
            & cmd.exe /c "rmdir `"$DxbcLink`"" | Out-Null
        } else {
            Remove-Item -LiteralPath $DxbcLink -Recurse -Force
        }
    }
    New-Item -ItemType Junction -Path $DxbcLink -Target $DxbcDst | Out-Null
}

$PatchRoot = Join-Path $Src 'subprojects\packagefiles'

# 一个库的补丁文件，按文件名的序数次序。目录不存在时返回空数组。
function Get-LibPatches([string]$Lib) {
    $dir = Join-Path $PatchRoot $Lib
    if (-not (Test-Path -LiteralPath $dir -PathType Container)) { return @() }
    $files = @(Get-ChildItem -LiteralPath $dir -File -Filter '*.patch')
    $names = [string[]]@($files | ForEach-Object { $_.Name })
    [Array]::Sort($names, [StringComparer]::Ordinal)
    return @($names | ForEach-Object { Join-Path $dir $_ })
}

# 补丁涉及的文件（diff --git 行的 b/ 路径，相对库目录），按补丁里的次序。
function Get-PatchFiles([string]$Patch) {
    $files = New-Object System.Collections.Generic.List[string]
    foreach ($line in [System.IO.File]::ReadAllLines($Patch)) {
        if ($line -match '^diff --git a/\S+ b/(\S+)\s*$') { $files.Add($Matches[1]) | Out-Null }
    }
    return $files.ToArray()
}

# 把补丁涉及的已有文件的 CRLF 换成 LF。补丁以 LF 保存；翻译库原件的行尾随原件仓库的
# core.autocrlf 而定（CRLF 或 LF），先规范成 LF，补丁才与原件行尾无关。
function ConvertTo-LfFiles([string]$Dir, [string[]]$Rels) {
    foreach ($rel in $Rels) {
        $path = Join-Path $Dir ($rel -replace '/', '\')
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { continue }
        $bytes = [System.IO.File]::ReadAllBytes($path)
        $out = New-Object System.Collections.Generic.List[byte] $bytes.Length
        for ($i = 0; $i -lt $bytes.Length; $i++) {
            if ($bytes[$i] -eq 13 -and $i + 1 -lt $bytes.Length -and $bytes[$i + 1] -eq 10) { continue }
            $out.Add($bytes[$i])
        }
        if ($out.Count -ne $bytes.Length) { [System.IO.File]::WriteAllBytes($path, $out.ToArray()) }
    }
}

# 在 $Dir 下运行 git apply --verbose（$ApplyArgs 是 apply 之后、补丁文件之前的参数），
# 返回退出码、输出与判定。git apply 在某个仓库里运行时按该仓库的根目录解释补丁路径，
# 静默跳过不在当前目录下的文件（输出 Skipped patch，退出码仍为 0）。因此运行时以
# GIT_CEILING_DIRECTORIES 挡住向上的仓库发现（GIT_DIR 等三个变量在脚本开头已清掉），
# 并固定 core.autocrlf=false，使行尾不随本机配置换算。判定：退出码 0、没有
# Skipped patch，且补丁里每个文件都有一行 Applied patch <文件> cleanly.（--check 时为
# Checking patch <文件>...，--check 不写 Applied 行）。
function Invoke-GitApply([string]$Dir, [string[]]$ApplyArgs, [string]$Patch) {
    $savedCeiling = $env:GIT_CEILING_DIRECTORIES
    $savedNative = $PSNativeCommandUseErrorActionPreference
    $env:GIT_CEILING_DIRECTORIES = Split-Path -Parent $Dir
    $PSNativeCommandUseErrorActionPreference = $false
    Push-Location -LiteralPath $Dir
    try {
        $out = @(& git -c core.autocrlf=false -c core.safecrlf=false apply --verbose @ApplyArgs $Patch 2>&1 |
                 ForEach-Object { "$_" })
        $rc = $LASTEXITCODE
    } finally {
        Pop-Location
        if ($null -eq $savedCeiling) { Remove-Item -LiteralPath 'Env:GIT_CEILING_DIRECTORIES' -ErrorAction SilentlyContinue }
        else { $env:GIT_CEILING_DIRECTORIES = $savedCeiling }
        $PSNativeCommandUseErrorActionPreference = $savedNative
    }
    $problems = New-Object System.Collections.Generic.List[string]
    if ($rc -ne 0) { $problems.Add("exit $rc") | Out-Null }
    foreach ($l in $out) {
        if ($l -match '^Skipped patch') { $problems.Add($l.Trim()) | Out-Null }
    }
    $checkOnly = $ApplyArgs -contains '--check'
    foreach ($f in (Get-PatchFiles $Patch)) {
        $want = if ($checkOnly) { "Checking patch $f..." } else { "Applied patch $f cleanly." }
        if (-not ($out | Where-Object { $_.Trim() -eq $want })) {
            $problems.Add("no '$want'") | Out-Null
        }
    }
    return @{ rc = $rc; ok = ($problems.Count -eq 0); problems = ($problems -join '; '); out = ($out -join ' ') }
}

# 复制之后打补丁，返回写进 SOURCE.txt 的行。打不上时抛出，带补丁名与 git 的输出。
function Apply-LibPatches([string]$Lib, [string]$Dst) {
    $lines = New-Object System.Collections.Generic.List[string]
    foreach ($p in (Get-LibPatches $Lib)) {
        ConvertTo-LfFiles $Dst (Get-PatchFiles $p)
        $r = Invoke-GitApply $Dst @('--whitespace=nowarn') $p
        if (-not $r.ok) {
            throw "git apply $p in $Dst failed ($($r.problems)): $($r.out)"
        }
        $sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $p).Hash.ToLower()
        $lines.Add("patch $(Split-Path -Leaf $p): $sha") | Out-Null
        Write-Host ("applied {0} patch {1}" -f $Lib, (Split-Path -Leaf $p))
    }
    return $lines.ToArray()
}

$reasons = New-Object System.Collections.Generic.List[string]
function Add-Reason([string]$Msg) { $reasons.Add($Msg) | Out-Null }

# 核对一个库的补丁：SOURCE.txt 的补丁行与补丁目录一一对应、sha256 相同、已经打上。
function Test-LibPatches([string]$Lib, [string]$Dst, [hashtable]$Map) {
    $want = @{}
    foreach ($p in (Get-LibPatches $Lib)) {
        $want[(Split-Path -Leaf $p)] = $p
    }
    $have = @{}
    if ($null -ne $Map) {
        foreach ($k in $Map.Keys) {
            if ($k.StartsWith('patch ')) { $have[$k.Substring(6)] = $Map[$k] }
        }
    }
    foreach ($name in $want.Keys) {
        $sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $want[$name]).Hash.ToLower()
        if (-not $have.ContainsKey($name)) {
            Add-Reason "$Lib SOURCE.txt does not record patch $name (rerun without -Check)"
            continue
        }
        if ($have[$name] -ne $sha) {
            Add-Reason "$Lib patch $name sha256 mismatch: SOURCE.txt $($have[$name]), file $sha"
        }
        $r = Invoke-GitApply $Dst @('-R', '--check') $want[$name]
        if (-not $r.ok) {
            Add-Reason "$Lib patch $name is not applied in ${Dst} ($($r.problems)): $($r.out)"
        }
    }
    foreach ($name in $have.Keys) {
        if (-not $want.ContainsKey($name)) {
            Add-Reason "$Lib SOURCE.txt records patch $name that is not in $PatchRoot\$Lib"
        }
    }
}

function Test-Key([hashtable]$Map, [string]$Key, [string]$Where) {
    if ($null -eq $Map -or -not $Map.ContainsKey($Key) -or [string]::IsNullOrWhiteSpace($Map[$Key])) {
        Add-Reason "$Where SOURCE.txt has no $Key"
        return $false
    }
    return $true
}

function Test-Three {
    if (-not (Test-Path -LiteralPath (Join-Path $Src 'subprojects'))) {
        Add-Reason "subprojects directory is missing under $Src"
        return
    }

    $dxilTxt = Read-SourceTxt (Join-Path $DxilDst 'SOURCE.txt')
    $dxbcTxt = Read-SourceTxt (Join-Path $DxbcDst 'SOURCE.txt')
    $spvTxt = Read-SourceTxt (Join-Path $SpirvMeta 'SOURCE.txt')

    if ($null -eq $dxilTxt) { Add-Reason 'dxil-spirv SOURCE.txt is missing' }
    if ($null -eq $dxbcTxt) { Add-Reason 'dxbc-spirv SOURCE.txt is missing' }
    if ($null -eq $spvTxt) { Add-Reason 'spirv-headers SOURCE.txt is missing' }

    $dxilHead = Get-GitHead $DxilOrigin
    $dxbcHead = Get-GitHead $DxbcOrigin
    if (-not $dxilHead) { Add-Reason "cannot read git commit of $DxilOrigin" }
    if (-not $dxbcHead) { Add-Reason "cannot read git commit of $DxbcOrigin" }

    if ($dxilTxt) {
        if ((Test-Key $dxilTxt 'source' 'dxil-spirv') -and -not (Same-Path $dxilTxt['source'] $DxilOrigin)) {
            Add-Reason "dxil-spirv SOURCE.txt source is $($dxilTxt['source']), expected $DxilOrigin"
        }
        if ((Test-Key $dxilTxt 'commit' 'dxil-spirv') -and $dxilHead -and ($dxilTxt['commit'] -ne $dxilHead)) {
            Add-Reason "dxil-spirv commit mismatch: SOURCE.txt $($dxilTxt['commit']), origin $dxilHead"
        }
        Test-Key $dxilTxt 'copied' 'dxil-spirv' | Out-Null
        $meson = Join-Path $DxilDst 'meson.build'
        if (-not (Test-Path -LiteralPath $meson)) {
            Add-Reason 'dxil-spirv meson.build is missing'
        } else {
            $text = [System.IO.File]::ReadAllText($meson)
            foreach ($m in [regex]::Matches($text, "'([^']+\.(?:cpp|cc|c|h|hpp))'")) {
                $rel = $m.Groups[1].Value -replace '/', '\'
                if (-not (Test-Path -LiteralPath (Join-Path $DxilDst $rel))) {
                    Add-Reason "dxil-spirv is missing $rel"
                }
            }
        }
        if (-not (Test-Path -LiteralPath (Join-Path $DxilDst 'LICENSE.MIT'))) {
            Add-Reason 'dxil-spirv LICENSE.MIT is missing'
        }
        foreach ($dir in @('bc', 'debug', 'util', 'third_party\bc-decoder', 'third_party\glslang-spirv')) {
            if (-not (Test-Path -LiteralPath (Join-Path $DxilDst $dir) -PathType Container)) {
                Add-Reason "dxil-spirv include directory is missing: $dir"
            }
        }
    }

    if ($dxbcTxt) {
        if ((Test-Key $dxbcTxt 'source' 'dxbc-spirv') -and -not (Same-Path $dxbcTxt['source'] $DxbcOrigin)) {
            Add-Reason "dxbc-spirv SOURCE.txt source is $($dxbcTxt['source']), expected $DxbcOrigin"
        }
        if ((Test-Key $dxbcTxt 'commit' 'dxbc-spirv') -and $dxbcHead -and ($dxbcTxt['commit'] -ne $dxbcHead)) {
            Add-Reason "dxbc-spirv commit mismatch: SOURCE.txt $($dxbcTxt['commit']), origin $dxbcHead"
        }
        Test-Key $dxbcTxt 'copied' 'dxbc-spirv' | Out-Null
        foreach ($rel in @('meson.build', 'meson_options.txt', 'LICENSE', 'ir\ir.cpp', 'dxbc\dxbc_api.cpp')) {
            if (-not (Test-Path -LiteralPath (Join-Path $DxbcDst $rel))) {
                Add-Reason "dxbc-spirv is missing $rel"
            }
        }
    }

    $liveHeader = Join-Path $SpirvOrigin 'spirv.hpp'
    $live = Get-SpirvIdentity $liveHeader
    $copiedHeader = Join-Path $SpirvDst 'spirv.hpp'
    $copiedId = Get-SpirvIdentity $copiedHeader
    if (-not $live) { Add-Reason "SPIR-V header is missing: $liveHeader" }
    if (-not $copiedId) { Add-Reason "copied spirv.hpp is missing: $copiedHeader" }
    if ($spvTxt) {
        if ((Test-Key $spvTxt 'source' 'spirv-headers') -and -not (Same-Path $spvTxt['source'] $SpirvOrigin)) {
            Add-Reason "spirv-headers SOURCE.txt source is $($spvTxt['source']), expected $SpirvOrigin"
        }
        if ((Test-Key $spvTxt 'commit' 'spirv-headers') -and ($spvTxt['commit'] -ne 'none')) {
            Add-Reason "spirv-headers commit is $($spvTxt['commit']), expected none (Vulkan SDK has no git commit)"
        }
        Test-Key $spvTxt 'copied' 'spirv-headers' | Out-Null
        if ($live) {
            foreach ($key in @('spv-version', 'spv-revision', 'sha256')) {
                if (-not (Test-Key $spvTxt $key 'spirv-headers')) { continue }
            }
            if ($spvTxt.ContainsKey('spv-version') -and $spvTxt['spv-version'] -ne $live.version) {
                Add-Reason "spirv.hpp SPV_VERSION mismatch: SOURCE.txt $($spvTxt['spv-version']), header $($live.version)"
            }
            if ($spvTxt.ContainsKey('spv-revision') -and $spvTxt['spv-revision'] -ne $live.revision) {
                Add-Reason "spirv.hpp SPV_REVISION mismatch: SOURCE.txt $($spvTxt['spv-revision']), header $($live.revision)"
            }
            if ($spvTxt.ContainsKey('sha256') -and $spvTxt['sha256'] -ne $live.sha256) {
                Add-Reason "spirv.hpp sha256 mismatch: SOURCE.txt $($spvTxt['sha256']), header $($live.sha256)"
            }
        }
        if ($live -and $copiedId -and $copiedId.sha256 -ne $live.sha256) {
            Add-Reason "copied spirv.hpp sha256 $($copiedId.sha256) differs from $liveHeader"
        }
    }

    if (-not (Test-Path -LiteralPath $DxbcLink -PathType Container)) {
        Add-Reason 'dxil-spirv/subprojects/dxbc-spirv is missing; meson include_directories requires this directory'
    }

    if (Test-Path -LiteralPath $DxilDst -PathType Container) { Test-LibPatches 'dxil-spirv' $DxilDst $dxilTxt }
    if (Test-Path -LiteralPath $DxbcDst -PathType Container) { Test-LibPatches 'dxbc-spirv' $DxbcDst $dxbcTxt }
}

if (-not $Check) {
    if (-not (Test-Path -LiteralPath (Join-Path $Src 'subprojects') -PathType Container)) {
        Write-Output "missing: subprojects directory is missing under $Src"
        exit 1
    }
    $stamp = Get-Stamp
    $dxilHead = Get-GitHead $DxilOrigin
    $dxbcHead = Get-GitHead $DxbcOrigin
    if (-not $dxilHead -or -not $dxbcHead) {
        Write-Output "missing: cannot read git commit of the origin repositories"
        exit 1
    }
    $id = Get-SpirvIdentity (Join-Path $SpirvOrigin 'spirv.hpp')
    if (-not $id -or -not $id.version -or -not $id.revision) {
        Write-Output "missing: cannot read SPV_VERSION from $SpirvOrigin\spirv.hpp"
        exit 1
    }

    # 先在暂存目录里复制、打补丁、写 SOURCE.txt，全部成功后才删掉旧目录、换上新目录。
    # 复制或打补丁失败时删掉暂存目录、退出码 1，subprojects 里原有的两个目录不动，
    # 不会留下复制了一半或补丁打了一半的拷贝。
    $Stage = Join-Path $Src 'subprojects\.d3d12-subprojects.stage'
    $StageDxil = Join-Path $Stage 'dxil-spirv'
    $StageDxbc = Join-Path $Stage 'dxbc-spirv'
    Remove-Tree $Stage
    try {
        Copy-DxbcTree $StageDxbc
        Copy-DxilTree $StageDxil
        Copy-SpirvHeaders (Join-Path $StageDxil 'third_party\spirv-headers\include\spirv\unified1')
        $dxilPatches = @(Apply-LibPatches 'dxil-spirv' $StageDxil)
        $dxbcPatches = @(Apply-LibPatches 'dxbc-spirv' $StageDxbc)
        Write-SourceTxt (Join-Path $StageDxil 'SOURCE.txt') (@(
            "source: $DxilOrigin",
            "commit: $dxilHead",
            "copied: $stamp"
        ) + $dxilPatches)
        Write-SourceTxt (Join-Path $StageDxbc 'SOURCE.txt') (@(
            "source: $DxbcOrigin",
            "commit: $dxbcHead",
            "copied: $stamp"
        ) + $dxbcPatches)
        Write-SourceTxt (Join-Path $StageDxil 'third_party\spirv-headers\SOURCE.txt') @(
            "source: $SpirvOrigin",
            "commit: none",
            "spv-version: $($id.version)",
            "spv-revision: $($id.revision)",
            "sha256: $($id.sha256)",
            "copied: $stamp"
        )
    } catch {
        $msg = $_.Exception.Message
        Remove-Tree $Stage
        Write-Output "missing: $msg (subprojects left unchanged)"
        exit 1
    }
    Remove-Tree $DxilDst
    Remove-Tree $DxbcDst
    Move-Item -LiteralPath $StageDxbc -Destination $DxbcDst
    Move-Item -LiteralPath $StageDxil -Destination $DxilDst
    Remove-Tree $Stage
    New-DxbcLink
}

Test-Three
if ($reasons.Count -gt 0) {
    foreach ($r in $reasons) { Write-Output "missing: $r" }
    exit 1
}
Write-Output 'subprojects ok'
exit 0
