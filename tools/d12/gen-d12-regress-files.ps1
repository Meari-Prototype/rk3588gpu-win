# gen-d12-regress-files.ps1：生成 tools/board/d12-regress-files.psd1，即 mesa 的 src/panfrost/d3d12/ 下
# 每个文件与中模块号的对照表。D3D12 回归脚本按改动的路径选组时查这张表。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 一个文件的模块取两处来源的并集：
#   1. 文件名前缀规则：一张"<前缀正则> → 中模块"的对照表，规则按模块分组排列，逐条匹配、
#      命中的全部取并集（规则之间不互斥），认得多数的源文件与头文件。
#   2. 模块文档"代码位置"表里写到它的那些文档号，取前两段（`D12-GTS-SO` 取 `D12-GTS`）。
# 只用规则覆盖不全（例如 d3d12_texture.c 只写在共享资源一份文档里），只用文档也覆盖不全（构建文件与
# 一批头文件文档没有写到），所以两者取并集。
# 两边都没有的文件不写进表：回归脚本按"不在表里"处理（全选），以免漏测。
#
# 生成结果随 mesa 的提交与文档更新而变化，改动后重新运行本脚本，不要手改生成的文件。
#
# 用法：
#   pwsh -NoProfile -File tools\d12\gen-d12-regress-files.ps1 -GpuWin . -MesaRepo mesa\src\mesa-a -MesaRef gpu-win
#
# 退出码 0 = 已写出；1 = 出错（原因写在末行）。
#
# 三个纯函数（Get-D12RuleModules、Get-D12DocModuleMap、Get-D12FileModules）只依赖传入的参数，
# 单测可以用点源（. 路径）取得它们，用固定的假文档正文核对。点源时不运行生成。
<#
.SYNOPSIS
  由 mesa 的文件清单与模块文档生成 d12-regress-files.psd1。

.DESCRIPTION
  读 git ls-tree 给出的 mesa 源文件，排除 tests/ 下的单测，逐个文件按规则表与文档取中模块并集，
  写出 d12-regress-files.psd1（Files 与 Source 两节）。

.PARAMETER GpuWin
  gpu-win 主仓库或槽位的根目录。读它的 docs/d3d12/ 下的模块文档，缺省把表写到它的 tools/board/ 下。

.PARAMETER MesaRepo
  mesa 仓库（工作树）的目录，git ls-tree 在它里面运行。

.PARAMETER MesaRef
  mesa 的提交或分支，按它列文件并记进 Source。缺省 gpu-win（mesa 仓库的主线）。

.PARAMETER Out
  输出的 psd1 路径。缺省 <GpuWin>\tools\board\d12-regress-files.psd1。
#>
param(
    [string]$GpuWin = '',
    [string]$MesaRepo = '',
    [string]$MesaRef = 'gpu-win',
    [string]$Out = ''
)

# 文件名规则表：前缀正则 → 中模块号。
# 逐条匹配，命中的全部取并集，不是第一条命中即停。正则用 .NET 的默认区分大小写匹配。
# 规则按模块分组排列：视频、加载、后端、内存、纹理、绑定、命令、绘制、渲染目标、管线、着色器、几何与流输出、
# 查询、队列、呈现、12_x、共享、着色器模型、缓存、集成。一行可以命中多个模块（规则之间不互斥）。
function Get-D12FileRules {
    return @(
        [pscustomobject]@{ Pattern = '^d3d12_video'; Module = 'VID' }
        [pscustomobject]@{ Pattern = '^internal_shaders/(video_|vp_)'; Module = 'VID' }
        [pscustomobject]@{ Pattern = '^d3d12_(adapter|caps|ddi_|device|policy|log|vX_arch|arch)'; Module = 'D12-LOAD' }
        [pscustomobject]@{ Pattern = '^d3d12_(panvk_backend|panvk_layouts|device_panvk|bind_panvk|cmd_panvk|draw_panvk|memory_panvk|queue_panvk|present_panvk|shader_panvk|texture_panvk)'; Module = 'D12-PVK' }
        [pscustomobject]@{ Pattern = '^d3d12_(heap|memory_area|residency|resource|va_map)'; Module = 'D12-MEM' }
        [pscustomobject]@{ Pattern = '^d3d12_(texture|format|sampler|vX_sampler|vX_views|layout_rules)'; Module = 'D12-TEX' }
        [pscustomobject]@{ Pattern = '^d3d12_(descriptor|buffer_view|root_signature|bind_layout|cmd_root)'; Module = 'D12-BIND' }
        [pscustomobject]@{ Pattern = '^d3d12_(cmd_list|cmd_pool|cmd_area|cmd_dispatch|cmd_barrier|cmd_copy|cmd_rules|cmd_signature|indirect)'; Module = 'D12-CMD' }
        [pscustomobject]@{ Pattern = '^internal_shaders/clear_buffer'; Module = 'D12-CMD' }
        [pscustomobject]@{ Pattern = '^d3d12_(cmd_draw|cmd_bundle|cmd_tcopy|tcopy_rules|draw_rules|element_layout|vertex_input|uav_clear)'; Module = 'D12-DRAW' }
        [pscustomobject]@{ Pattern = '^d3d12_(cmd_rt|cmd_pass|cmd_clear|cmd_resolve|resolve_rules)'; Module = 'D12-RT' }
        [pscustomobject]@{ Pattern = '^internal_shaders/b10_convert'; Module = 'D12-RT' }
        [pscustomobject]@{ Pattern = '^d3d12_(pipeline|state_objects|blend|depth_stencil|rasterizer)'; Module = 'D12-PSO' }
        [pscustomobject]@{ Pattern = '^d3d12_(shader|dxbc|gfx_shader|gfx_caps|shader_link|internal_shader|internal_spirv)'; Module = 'D12-GSH' }
        [pscustomobject]@{ Pattern = '^d3d12_(shader_dxil|dxil_)'; Module = 'D12-DXIL' }
        [pscustomobject]@{ Pattern = '^d3d12_(cmd_so|so_rules|tess_rules)'; Module = 'D12-GTS' }
        [pscustomobject]@{ Pattern = '^d3d12_(query|cmd_query|cmd_predicate|cmd_indirect)'; Module = 'D12-QRY' }
        [pscustomobject]@{ Pattern = '^internal_shaders/(query_|predicate_|indirect_count)'; Module = 'D12-QRY' }
        [pscustomobject]@{ Pattern = '^d3d12_(queue|fence)'; Module = 'D12-QUE' }
        [pscustomobject]@{ Pattern = '^d3d12_(present|displayable|dxgi)'; Module = 'D12-PRES' }
        [pscustomobject]@{ Pattern = '^d3d12_(cmd_ebar|ebar_rules|barrier_rules|cmd_istat|cmd_rpass|rpass_rules|vinst_rules|ext_features)'; Module = 'D12-X12' }
        [pscustomobject]@{ Pattern = '^d3d12_(shared)'; Module = 'D12-SHR' }
        [pscustomobject]@{ Pattern = '^d3d12_(sm_rules|shader_caps)'; Module = 'D12-SM6' }
        [pscustomobject]@{ Pattern = '^d3d12_(shader_cache|cache_rules|pipeline_library|pipeline_trace)'; Module = 'D12-CACH' }
        [pscustomobject]@{ Pattern = '^d3d12_(removed_rules)'; Module = 'D12-INTG' }
    )
}

# 纯函数：按序数（不看区域设置）排序并去重，返回字符串数组。
# 生成的表要能逐字比对（同一输入两次生成结果相同），所以不用 Sort-Object（按区域排序且不分大小写）。
function Get-D12Sorted([string[]]$Items) {
    $a = [string[]]@($Items)
    [Array]::Sort($a, [System.StringComparer]::Ordinal)
    $r = [System.Collections.Generic.List[string]]::new()
    foreach ($x in $a) {
        if ($r.Count -eq 0 -or $r[$r.Count - 1] -ne $x) { $r.Add($x) }
    }
    return $r.ToArray()
}

# 纯函数：一个相对 src/panfrost/d3d12/ 的路径按规则表取中模块，命中的全部取并集。
function Get-D12RuleModules([string]$Path, [object[]]$Rules) {
    $hit = [System.Collections.Generic.List[string]]::new()
    foreach ($r in $Rules) {
        if ([regex]::IsMatch($Path, $r.Pattern) -and -not $hit.Contains($r.Module)) { $hit.Add($r.Module) }
    }
    return Get-D12Sorted $hit.ToArray()
}

# 纯函数：一组模块文档的正文 → 文件（相对 src/panfrost/d3d12/）→ 中模块。
# 文档号取同一份文档文件头 id: 的值（旧写法"文档号：`…`"一行也认）的前两段；文件取表里 `src/panfrost/d3d12/<文件>` 的写法。
# 没有文档号的文档跳过（索引、参考、验证记录一类）。
function Get-D12DocModuleMap([string[]]$Texts) {
    $acc = @{}
    foreach ($t in $Texts) {
        if (-not $t) { continue }
        $mn = [regex]::Match($t, '(?m)^id:[ \t]*(D12-[A-Z0-9-]+)[ \t]*\r?$')
        if (-not $mn.Success) { $mn = [regex]::Match($t, '文档号：`(D12-[A-Z0-9-]+)`') }
        if (-not $mn.Success) { continue }
        $parts = $mn.Groups[1].Value.Split('-')
        $mid = $parts[0] + '-' + $parts[1]
        foreach ($m in [regex]::Matches($t, '`src/panfrost/d3d12/([A-Za-z0-9_./]+)`')) {
            $f = $m.Groups[1].Value
            if (-not $acc.ContainsKey($f)) { $acc[$f] = [System.Collections.Generic.List[string]]::new() }
            if (-not $acc[$f].Contains($mid)) { $acc[$f].Add($mid) }
        }
    }
    $out = @{}
    foreach ($k in $acc.Keys) { $out[$k] = @(Get-D12Sorted $acc[$k].ToArray()) }
    return $out
}

# 纯函数：一个文件的中模块 = 规则命中集合 ∪ 文档写到它的那些文档号（前两段）。
function Get-D12FileModules([string]$Path, [hashtable]$DocModules, [object[]]$Rules) {
    $all = [System.Collections.Generic.List[string]]::new()
    foreach ($m in @(Get-D12RuleModules -Path $Path -Rules $Rules)) { $all.Add($m) }
    if ($DocModules -and $DocModules.ContainsKey($Path)) {
        foreach ($m in $DocModules[$Path]) { $all.Add($m) }
    }
    return Get-D12Sorted $all.ToArray()
}

# 生成。点源本脚本时这一段不运行，只取得上面几个函数。
if ($MyInvocation.InvocationName -ne '.') {
    function Fail([string]$Step, [string]$Why) {
        Write-Output "GEN-D12-REGRESS-FILES: FAIL $Step $Why"
        exit 1
    }

    if (-not $GpuWin) { Fail 'args' 'GpuWin is required (-GpuWin <gpu-win root>)' }
    if (-not $MesaRepo) { Fail 'args' 'MesaRepo is required (-MesaRepo <mesa repo>)' }
    # 两个参数都留一份原值：生成命令原样记进文件头，所以保留传进来的写法（相对路径可用）；
    # 解析失败的消息要写出用户给的原值，只写参数名无法判断是哪一个路径没找到。
    $GpuWinArg = $GpuWin
    $MesaRepoArg = $MesaRepo
    $GpuWin = (Resolve-Path -LiteralPath $GpuWin -ErrorAction SilentlyContinue).Path
    if (-not $GpuWin) { Fail 'args' "GpuWin does not exist: $GpuWinArg" }
    $MesaRepo = (Resolve-Path -LiteralPath $MesaRepo -ErrorAction SilentlyContinue).Path
    if (-not $MesaRepo) { Fail 'args' "MesaRepo does not exist: $MesaRepoArg" }
    if (-not $Out) { $Out = Join-Path (Join-Path (Join-Path $GpuWin 'tools') 'board') 'd12-regress-files.psd1' }

    # 来源提交：记进表里，改动的路径要能对回生成时的 mesa 状态。
    $commit = ((& git -C $MesaRepo rev-parse --verify --quiet "$MesaRef^{commit}") 2>$null) -join ''
    if (-not $commit) { Fail 'source' "cannot resolve MesaRef '$MesaRef' in $MesaRepo" }
    $commit = $commit.Trim()

    # 文件清单：src/panfrost/d3d12/ 下的非测试文件，路径相对该目录，正斜杠。
    $lines = & git -C $MesaRepo ls-tree -r --name-only $MesaRef -- src/panfrost/d3d12
    if ($LASTEXITCODE -ne 0) { Fail 'ls-tree' "git ls-tree failed for '$MesaRef' in $MesaRepo" }
    $prefix = 'src/panfrost/d3d12/'
    $files = [System.Collections.Generic.List[string]]::new()
    foreach ($l in $lines) {
        $l = $l.Trim()
        if (-not $l.StartsWith($prefix)) { continue }
        $rel = $l.Substring($prefix.Length)
        if (-not $rel -or $rel.StartsWith('tests/')) { continue }
        if (-not $files.Contains($rel)) { $files.Add($rel) }
    }
    $files = @(Get-D12Sorted $files.ToArray())
    if ($files.Count -eq 0) { Fail 'files' "no file under $prefix at '$MesaRef'" }

    # 模块文档：<GpuWin>\docs\d3d12 下的全部 Markdown，按路径的序数次序读入，正文交给纯函数。
    $docRoot = Join-Path (Join-Path $GpuWin 'docs') 'd3d12'
    if (-not (Test-Path -LiteralPath $docRoot)) { Fail 'docs' "no $docRoot" }
    $docPaths = [System.Collections.Generic.List[string]]::new()
    foreach ($d in (Get-ChildItem -LiteralPath $docRoot -Recurse -File -Filter '*.md')) { $docPaths.Add($d.FullName) }
    $docPaths = @(Get-D12Sorted $docPaths.ToArray())
    $texts = [System.Collections.Generic.List[string]]::new()
    foreach ($p in $docPaths) { $texts.Add((Get-Content -LiteralPath $p -Raw -Encoding utf8)) }
    $docMap = Get-D12DocModuleMap -Texts $texts.ToArray()

    # 逐个文件取并集；两边都没有的不进表。
    $rules = Get-D12FileRules
    $table = [ordered]@{}
    $byRules = 0
    $byDocs = 0
    foreach ($f in $files) {
        $rulesHit = @(Get-D12RuleModules -Path $f -Rules $rules)
        $docsHit = @(if ($docMap.ContainsKey($f)) { $docMap[$f] } else { @() })
        if ($rulesHit.Count -gt 0) { $byRules++ }
        if ($docsHit.Count -gt 0) { $byDocs++ }
        $mods = @(Get-D12FileModules -Path $f -DocModules $docMap -Rules $rules)
        if ($mods.Count -eq 0) { continue }
        $table[$f] = $mods
    }

    # 写 psd1。键与值都按序数排好，同一输入两次生成逐字相同。
    $sb = [System.Text.StringBuilder]::new()
    [void]$sb.AppendLine('# d12-regress-files.psd1：mesa 的 src/panfrost/d3d12/ 下每个非测试文件对应的中模块号。由')
    [void]$sb.AppendLine('# tools\d12\gen-d12-regress-files.ps1 生成，不要手改。')
    [void]$sb.AppendLine('# SPDX-License-Identifier: MIT')
    [void]$sb.AppendLine('# Copyright (c) 2026 Meari')
    [void]$sb.AppendLine('#')
    [void]$sb.AppendLine('# 一个文件的模块 = 文件名前缀规则的命中集合 ∪ 模块文档"代码位置"表写到它的那些文档号（取前两段）。')
    [void]$sb.AppendLine('# 只有 VID 的文件归硬件视频的回归（vid-regress.ps1 -D3d12Video），D3D12 回归不选组。')
    [void]$sb.AppendLine('# 不在这张表里的文件由调用方按"不在表里"处理：全选，以免漏测。')
    [void]$sb.AppendLine('#')
    [void]$sb.AppendLine('# 键：')
    [void]$sb.AppendLine('#   Files   文件（相对 mesa 的 src/panfrost/d3d12/，正斜杠）→ 中模块号，升序。')
    [void]$sb.AppendLine('#   Source  生成时用的 mesa 引用与提交号。')
    [void]$sb.AppendLine('#')
    [void]$sb.AppendLine('# 生成命令（在 gpu-win 仓库根目录运行）：')
    [void]$sb.AppendLine('#   pwsh -NoProfile -File tools\d12\gen-d12-regress-files.ps1 -GpuWin . `')
    [void]$sb.AppendLine("#       -MesaRepo $MesaRepoArg -MesaRef $MesaRef")
    [void]$sb.AppendLine('#')
    [void]$sb.AppendLine('@{')
    [void]$sb.AppendLine('    Files = @{')
    foreach ($k in $table.Keys) {
        $vals = ($table[$k] | ForEach-Object { "'$_'" }) -join ', '
        [void]$sb.AppendLine("        '$k' = @($vals)")
    }
    [void]$sb.AppendLine('    }')
    [void]$sb.AppendLine("    Source = '$MesaRef $commit'")
    [void]$sb.AppendLine('}')
    $text = $sb.ToString()

    # 先写到同目录的临时文件再换名：中途失败时不留半份表。
    $dir = Split-Path -Parent $Out
    if ($dir -and -not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    $tmp = "$Out.tmp"
    [System.IO.File]::WriteAllText($tmp, $text, [System.Text.UTF8Encoding]::new($false))
    Move-Item -LiteralPath $tmp -Destination $Out -Force

    Write-Output "GEN-D12-REGRESS-FILES: OK files=$($table.Count) of=$($files.Count) rules=$byRules docs=$byDocs docsRead=$($texts.Count) source='$MesaRef $commit' out=$Out"
    exit 0
}
