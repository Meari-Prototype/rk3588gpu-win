# hostcl.ps1：主机自测共用的 cl.exe 调用，按源文件缓存目标文件，只重编有改动的源文件。
# 用法：脚本 dot-source 本文件，把直接调用 cl.exe 的
#   $out = & cl.exe @clArgs 2>&1 | ForEach-Object { "$_" }
# 换成
#   $out = Invoke-HostCl $clArgs
# 返回值是 cl.exe 与链接的全部输出行（去掉 /showIncludes 的包含文件行），$LASTEXITCODE 是第一个失败步骤的退出码，
# 全部成功时为 0。调用方照旧按输出里的 warning/error 行与退出码判定。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST-KMD
#
# 为什么：hosttest_core 与 hosttest_disp 的用例分在 test\core\、test\disp\ 下的二十多份 test_*.c 里，合计八万多行，
# 还要连同被测的 driver 源文件一起编，加上 /O2，全部重编很慢。一条 cl.exe 命令编全部源文件时，改一个源文件也要把同一个
# 脚本的全部源文件重编一遍；dispout_calc.c 在 run-core.ps1 与 run-disp.ps1 里共编五次（五支可执行文件都链它）。
#
# 做法：
#   1. 参数按原样拆成编译选项、源文件（.c）、/Fe 可执行文件、/Fo 目录与 /Fd 程序数据库。
#   2. 每个源文件单独以 /c 编译成 <Fo>\obj-<键>\<名字>.obj，同时用 /showIncludes 记下它读过的全部头文件。
#      键由编译选项、cl.exe 的完整路径与 INCLUDE 环境变量算出：选项不同的脚本各用各的目录，互不覆盖。
#      /Zi 换成 /Z7：调试信息写进目标文件，不依赖编译期的程序数据库，缓存的目标文件单独可用。生成的代码不变。
#   3. 目标文件、依赖记录都在，且记录里每个文件（源文件与全部头文件）的修改时刻与大小都与现在相同时，不重编。
#   4. 全部目标文件就绪后链接成 /Fe 指定的可执行文件；原参数有 /Zi 时链接加 /DEBUG，程序数据库写到 /Fd。
#   编译失败（含 /WX 把警告当错误）时不写依赖记录，下次一定重编。读不到包含文件行（编译器输出不是英文或中文）时
#   同样不写记录，退回每次都编。环境变量 GPUWIN_HOSTCL_REBUILD=1 时不看缓存、全部重编（全量模式）；删除 test\out\ 同样全部重编。
#
# AddressSanitizer：Invoke-HostCl -Asan $clArgs。编译与链接都加 /fsanitize=address；选项不同，目标文件另放一个
# obj-<键> 目录，与不加 -Asan 的编译互不覆盖，可执行文件仍按 /Fe 写出（调用方给 ASan 版另起文件名或目录）。
# 程序运行时要装载 clang_rt.asan_dynamic-x86_64.dll：函数在 cl.exe 所在目录（vcvars 的 bin\Hostx64\x64）找到它，
# 该目录不在本进程 PATH 中时加到最前，之后本进程与子进程直接运行编出的程序即可；找不到时报错停止。
#
# 跨工作树编译缓存：环境变量 GPUWIN_SCCACHE=1 时每个源文件的 /c 编译经 sccache 运行，链接仍直接调用 cl.exe。
#   - sccache.exe 在工作区（本仓库的上两级目录）tools-ext\sccache\0.20.1\ 下查找；缓存目录为工作区 cache\sccache，
#     上限 20 GB（SCCACHE_DIR、SCCACHE_CACHE_SIZE，mesa\build.ps1 取同样的值）。各工作树共用同一个缓存目录，
#     同一份源文件与选项在别的工作树编过时直接取出目标文件。
#   - sccache 服务进程启动时读这两个变量，此后的编译沿用它。已在运行的服务进程用的是别的缓存目录时不用 sccache。
#   - 找不到 sccache.exe 或服务进程不可用时，打印一行 INFO 说明原因，回退为直接调用 cl.exe；每个进程只判断一次。
#   - 本文件的目标文件缓存先于 sccache：源文件与头文件都没变时不调用编译器，sccache 也不运行；
#     GPUWIN_HOSTCL_REBUILD=1 或新的产物目录才会经 sccache 编译。
#   - 依赖记录照常写：sccache 未命中与命中时都转出 /showIncludes 的包含文件行，但它把编译器输出按 UTF-8 解码，
#     本机只装了中文资源的 cl.exe（VSLANG=1033 不起作用）输出的 GBK 前缀变成替换字符，按前缀认不出。经 sccache
#     编译时改按行的结构认：行首不是路径，一段以冒号结尾的前缀之后是空格与绝对路径，且该文件存在。有这样的行而
#     文件不存在（路径含非 ASCII 字符时同样被替换）时不写记录，下次照旧重编，不会漏掉头文件的改动。
$script:HostClIncludeRx = [regex]'^(?:Note: including file:|注意: 包含文件:)\s*(.+?)\s*$'
$script:HostClIncludeLooseRx = [regex]'^[^\s\\/][^\\/]*:\s+([A-Za-z]:\\[^:*?"<>|]+?)\s*$'
$script:HostClWorkspace = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$script:HostClSccache = $null   # $null：尚未判断；''：不用；其余为 sccache.exe 的完整路径
$script:HostClCpuHelper = Join-Path $PSScriptRoot '..\tools\lib\cpu-affinity.ps1'
if (Test-Path -LiteralPath $script:HostClCpuHelper -PathType Leaf) { . $script:HostClCpuHelper }

# 解析并行编译 worker 数：优先 GPUWIN_HOSTCL_JOBS，否则自动取全机逻辑核配额（12700K 上为 18）。
function Get-HostClJobs {
  if ($env:GPUWIN_HOSTCL_JOBS -match '^\d+$' -and [int]$env:GPUWIN_HOSTCL_JOBS -ge 1) {
    return [int]$env:GPUWIN_HOSTCL_JOBS
  }
  if (Get-Command Get-GpuWinCompileJobs -ErrorAction SilentlyContinue) {
    return [int](Get-GpuWinCompileJobs 1)
  }
  $n = [Math]::Max(1, [Environment]::ProcessorCount)
  if ($n -ge 12) { return [Math]::Max(2, $n - 2) }
  return $n
}

# 启动一个 cl.exe / sccache 编译子进程并异步读取输出，避免 PowerShell runspace 序列化与管道死锁。
function Start-HostClCompile([string]$ExePath, [string[]]$ArgList, [Text.Encoding]$Encoding) {
  $psi = [Diagnostics.ProcessStartInfo]::new($ExePath)
  foreach ($a in $ArgList) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  if ($null -ne $Encoding) {
    $psi.StandardOutputEncoding = $Encoding
    $psi.StandardErrorEncoding = $Encoding
  }
  $p = [Diagnostics.Process]::Start($psi)
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) {
    $null = Set-GpuWinCpuPolicy 'all' $p.Id
  }
  [pscustomobject]@{
    Proc   = $p
    StdOut = $p.StandardOutput.ReadToEndAsync()
    StdErr = $p.StandardError.ReadToEndAsync()
  }
}

# GPUWIN_SCCACHE=1 时返回可用的 sccache.exe 完整路径，否则返回空串。结果按进程缓存。
function Get-HostClSccache {
  if ($env:GPUWIN_SCCACHE -ne '1') { return '' }
  if ($null -ne $script:HostClSccache) { return $script:HostClSccache }
  $script:HostClSccache = ''
  $dir = Join-Path $script:HostClWorkspace 'tools-ext\sccache\0.20.1'
  $exe = if (Test-Path -LiteralPath $dir) {
    Get-ChildItem -LiteralPath $dir -Filter 'sccache.exe' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue | Select-Object -First 1
  }
  if (-not $exe) {
    Write-Host "INFO: GPUWIN_SCCACHE=1 but no sccache.exe under $dir; compiling without sccache"
    return ''
  }
  $cacheDir = Join-Path $script:HostClWorkspace 'cache\sccache'
  New-Item -ItemType Directory -Force $cacheDir | Out-Null
  $env:SCCACHE_DIR = $cacheDir
  $env:SCCACHE_CACHE_SIZE = '20G'
  # 顺带启动服务进程；已在运行时读出它的缓存目录。
  $stats = @(& $exe.FullName --show-stats 2>&1 | ForEach-Object { "$_" })
  $loc = @($stats | Where-Object { $_ -match '^Cache location' }) | Select-Object -First 1
  if ($LASTEXITCODE -ne 0 -or "$loc".Replace('\\', '\') -notlike "*$cacheDir*") {
    Write-Host "INFO: sccache server unusable (exit $LASTEXITCODE, '$loc', expected $cacheDir); compiling without sccache"
    return ''
  }
  $script:HostClSccache = $exe.FullName
  $script:HostClSccache
}

# 返回 ASan 运行库所在目录，并保证它在本进程 PATH 的最前面；找不到时抛出异常。
function Get-HostClAsanRuntime([string]$Cl) {
  $dll = 'clang_rt.asan_dynamic-x86_64.dll'
  $dirs = @((Split-Path $Cl -Parent))
  if ($env:VCToolsInstallDir) { $dirs += (Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x64') }
  $dir = $dirs | Where-Object { Test-Path -LiteralPath (Join-Path $_ $dll) } | Select-Object -First 1
  if (-not $dir) { throw "Invoke-HostCl -Asan: $dll not found in $($dirs -join ' or '); install the MSVC AddressSanitizer component" }
  $full = [IO.Path]::GetFullPath($dir).TrimEnd('\')
  $onPath = @($env:PATH -split ';' | Where-Object { $_ -and [IO.Path]::GetFullPath($_).TrimEnd('\') -ieq $full })
  if (-not $onPath.Count) { $env:PATH = "$full;$env:PATH" }
  $full
}

function Get-HostClFileStamp([string]$Path) {
  $fi = [IO.FileInfo]::new($Path)
  if (-not $fi.Exists) { return '' }
  "$($fi.LastWriteTimeUtc.Ticks)|$($fi.Length)"
}

# 依赖记录：第一行是源文件的完整路径，其余每行"修改时刻|大小|完整路径"。全部一致才算最新。
function Test-HostClFresh([string]$Obj, [string]$Dep, [string]$Src) {
  if (-not (Test-Path -LiteralPath $Obj) -or -not (Test-Path -LiteralPath $Dep)) { return $false }
  $lines = [IO.File]::ReadAllLines($Dep)
  if ($lines.Count -lt 2 -or $lines[0] -ne $Src) { return $false }
  for ($i = 1; $i -lt $lines.Count; $i++) {
    $parts = $lines[$i].Split('|', 3)
    if ($parts.Count -ne 3) { return $false }
    if ((Get-HostClFileStamp $parts[2]) -ne "$($parts[0])|$($parts[1])") { return $false }
  }
  $true
}

function Invoke-HostCl {
  param([string[]]$Arguments, [switch]$Asan)
  $flags = [Collections.Generic.List[string]]::new()
  $srcs = [Collections.Generic.List[string]]::new()
  $exe = ''; $foDir = ''; $fd = ''; $debug = $false
  foreach ($a in $Arguments) {
    if ($a.StartsWith('/Fe')) { $exe = $a.Substring(3) }
    elseif ($a.StartsWith('/Fo')) { $foDir = $a.Substring(3) }
    elseif ($a.StartsWith('/Fd')) { $fd = $a.Substring(3) }
    elseif ($a -ceq '/Zi') { $debug = $true; $flags.Add('/Z7') }
    elseif (-not $a.StartsWith('/') -and $a.EndsWith('.c', [StringComparison]::OrdinalIgnoreCase)) { $srcs.Add([IO.Path]::GetFullPath($a)) }
    else { $flags.Add($a) }
  }
  if (-not $exe -or -not $foDir -or -not $srcs.Count) {
    throw "Invoke-HostCl: need /Fe, /Fo and at least one .c source; got: $($Arguments -join ' ')"
  }
  if ($Asan -and -not $flags.Contains('/fsanitize=address')) { $flags.Add('/fsanitize=address') }
  $cl = (Get-Command cl.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
  if ($flags.Contains('/fsanitize=address')) { $null = Get-HostClAsanRuntime $cl }
  $sccache = Get-HostClSccache
  $keyText = (@($flags) + @($cl, "INCLUDE=$env:INCLUDE")) -join "`n"
  $key = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($keyText))).Substring(0, 12).ToLowerInvariant()
  $objDir = Join-Path $foDir "obj-$key"
  New-Item -ItemType Directory -Force $objDir | Out-Null

  $out = [Collections.Generic.List[string]]::new()
  $objs = [Collections.Generic.List[string]]::new()
  $todo = [Collections.Generic.List[object]]::new()
  $rebuildAll = ($env:GPUWIN_HOSTCL_REBUILD -eq '1')
  foreach ($src in $srcs) {
    # 不同目录里的同名源文件按完整路径的散列区分，免得共用一个目标文件。
    $name = [IO.Path]::GetFileNameWithoutExtension($src)
    $tag = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($src.ToLowerInvariant()))).Substring(0, 6).ToLowerInvariant()
    $obj = Join-Path $objDir "$name-$tag.obj"
    $dep = Join-Path $objDir "$name-$tag.dep"
    $objs.Add($obj)
    if (-not $rebuildAll -and (Test-HostClFresh $obj $dep $src)) { continue }
    Remove-Item -LiteralPath $obj, $dep -Force -ErrorAction SilentlyContinue
    # 先记源文件的时刻再编译：编译期间源文件又被改动时，记录里是旧时刻，下次照样重编。
    $stamps = [ordered]@{}
    $stamps[$src] = Get-HostClFileStamp $src
    $fi = [IO.FileInfo]::new($src)
    $size = if ($fi.Exists) { $fi.Length } else { 0L }
    $todo.Add([pscustomobject]@{
      Order  = $todo.Count
      Src    = $src
      Obj    = $obj
      Dep    = $dep
      TmpObj = Join-Path $objDir "$name-$tag.$PID.$($todo.Count).obj"
      Stamps = $stamps
      Size   = $size
    })
  }

  $jobs = Get-HostClJobs
  $compiledResults = @{}
  if ($todo.Count -eq 1 -or $jobs -le 1) {
    if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' }
    foreach ($item in $todo) {
      $lines = @(if ($sccache) {
        & $sccache $cl @flags '/c' '/showIncludes' "/Fo$($item.TmpObj)" $item.Src 2>&1 | ForEach-Object { "$_" }
      } else {
        & $cl @flags '/c' '/showIncludes' "/Fo$($item.TmpObj)" $item.Src 2>&1 | ForEach-Object { "$_" }
      })
      $compiledResults[$item.Order] = [pscustomobject]@{ Code = $LASTEXITCODE; Lines = $lines }
      if ($LASTEXITCODE -ne 0) { break }
    }
  } elseif ($todo.Count -gt 1) {
    # 大文件优先（LPT）全核 HighQoS 并行编译，拉平多核占用并消除尾部长耗时文件。
    if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'all' }
    $enc = if ($sccache) { [Text.UTF8Encoding]::new($false) } else { [Console]::OutputEncoding }
    $queue = [Collections.Generic.Queue[object]]::new()
    foreach ($item in ($todo | Sort-Object -Property @{ Expression = 'Size'; Descending = $true }, @{ Expression = 'Order'; Ascending = $true })) {
      $queue.Enqueue($item)
    }
    $running = [Collections.Generic.List[object]]::new()
    $limit = [Math]::Min($jobs, $todo.Count)
    $stopQueue = $false
    try {
      while (($queue.Count -gt 0 -and -not $stopQueue) -or $running.Count -gt 0) {
        while (-not $stopQueue -and $queue.Count -gt 0 -and $running.Count -lt $limit) {
          $item = $queue.Dequeue()
          $exeToRun = if ($sccache) { $sccache } else { $cl }
          $argList = @(if ($sccache) {
            @($cl) + $flags.ToArray() + @('/c', '/showIncludes', "/Fo$($item.TmpObj)", $item.Src)
          } else {
            $flags.ToArray() + @('/c', '/showIncludes', "/Fo$($item.TmpObj)", $item.Src)
          })
          $h = Start-HostClCompile $exeToRun $argList $enc
          $running.Add([pscustomobject]@{ Item = $item; Handle = $h })
        }
        $finished = $false
        for ($i = $running.Count - 1; $i -ge 0; $i--) {
          $entry = $running[$i]
          if (-not $entry.Handle.Proc.HasExited) { continue }
          $entry.Handle.Proc.WaitForExit()
          $soText = $entry.Handle.StdOut.GetAwaiter().GetResult()
          $seText = $entry.Handle.StdErr.GetAwaiter().GetResult()
          $code = $entry.Handle.Proc.ExitCode
          $entry.Handle.Proc.Dispose()
          $combined = @()
          if ($soText) { $combined += @($soText -split "`r?`n") }
          if ($seText) { $combined += @($seText -split "`r?`n") }
          $compiledResults[$entry.Item.Order] = [pscustomobject]@{ Code = $code; Lines = [string[]]@($combined | Where-Object { $_ -ne '' }) }
          if ($code -ne 0) { $stopQueue = $true }
          $running.RemoveAt($i)
          $finished = $true
        }
        if (-not $finished -and $running.Count -gt 0) {
          [Threading.Thread]::Sleep(10)
        }
      }
    } finally {
      foreach ($entry in $running) {
        try { if (-not $entry.Handle.Proc.HasExited) { $entry.Handle.Proc.Kill($true) } } catch { }
        try { $entry.Handle.Proc.Dispose() } catch { }
        Remove-Item -LiteralPath $entry.Item.TmpObj -Force -ErrorAction SilentlyContinue
      }
    }
  }

  # 按原始源文件顺序落盘 .obj/.dep 并汇总诊断，保持失败时的输出与退出码完全确定。
  $firstFailCode = 0
  foreach ($item in $todo) {
    if (-not $compiledResults.ContainsKey($item.Order)) { continue }
    $res = $compiledResults[$item.Order]
    $code = $res.Code
    $includes = [Collections.Generic.List[string]]::new()
    $lost = $false   # 经 sccache 编译时有看似包含文件、文件却不存在的行
    $itemOut = [Collections.Generic.List[string]]::new()
    foreach ($l in $res.Lines) {
      $m = $script:HostClIncludeRx.Match($l)
      if (-not $m.Success -and $sccache) {
        $m = $script:HostClIncludeLooseRx.Match($l)
        if ($m.Success -and -not (Test-Path -LiteralPath $m.Groups[1].Value -PathType Leaf)) { $lost = $true }
      }
      if ($m.Success) { $includes.Add($m.Groups[1].Value) } else { $itemOut.Add($l) }
    }
    if ($code -ne 0 -or -not (Test-Path -LiteralPath $item.TmpObj)) {
      Remove-Item -LiteralPath $item.TmpObj -Force -ErrorAction SilentlyContinue
      if ($firstFailCode -eq 0) {
        $out.AddRange($itemOut)
        $firstFailCode = if ($code -ne 0) { $code } else { 1 }
      }
      continue
    }
    Move-Item -LiteralPath $item.TmpObj -Destination $item.Obj -Force
    if ($firstFailCode -eq 0) { $out.AddRange($itemOut) }
    # 有 #include 却读不到包含文件行时，不知道依赖，不写记录。
    $hasInclude = [regex]::IsMatch([IO.File]::ReadAllText($item.Src), '(?m)^[ \t]*#[ \t]*include')
    if (-not $lost -and ($includes.Count -or -not $hasInclude)) {
      foreach ($inc in $includes) {
        $full = [IO.Path]::GetFullPath($inc)
        if (-not $item.Stamps.Contains($full)) { $item.Stamps[$full] = Get-HostClFileStamp $full }
      }
      $rec = [Collections.Generic.List[string]]::new()
      $rec.Add($item.Src)
      foreach ($k in $item.Stamps.Keys) { $rec.Add("$($item.Stamps[$k])|$k") }
      [IO.File]::WriteAllLines($item.Dep, [string[]]$rec)
    }
  }
  if ($firstFailCode -ne 0) {
    $global:LASTEXITCODE = $firstFailCode
    return $out.ToArray()
  }

  # 链接与随后的单线程主机自测切回大核 HighQoS，避免链接器与自测进程落到小核。
  if (Get-Command Set-GpuWinCpuPolicy -ErrorAction SilentlyContinue) { $null = Set-GpuWinCpuPolicy 'pcore' }

  # 全部 .obj 均命中缓存且可执行文件（及调试 PDB）不旧于任何 .obj 时跳过重复链接。
  $needLink = $rebuildAll -or ($todo.Count -gt 0) -or (-not (Test-Path -LiteralPath $exe -PathType Leaf))
  if (-not $needLink -and $debug -and $fd -and (-not (Test-Path -LiteralPath $fd -PathType Leaf))) {
    $needLink = $true
  }
  if (-not $needLink) {
    $exeTick = ([IO.FileInfo]::new($exe)).LastWriteTimeUtc.Ticks
    foreach ($obj in $objs) {
      if (([IO.FileInfo]::new($obj)).LastWriteTimeUtc.Ticks -gt $exeTick) { $needLink = $true; break }
    }
  }
  if (-not $needLink) {
    $global:LASTEXITCODE = 0
    return $out.ToArray()
  }

  # 链接也要 /fsanitize=address：cl.exe 据此链接 ASan 运行库。
  $linkArgs = @('/nologo') + @($flags | Where-Object { $_ -eq '/fsanitize=address' }) + $objs.ToArray() + @("/Fe$exe")
  if ($debug) {
    $linkArgs += @('/link', '/DEBUG')
    if ($fd) { $linkArgs += "/PDB:$fd" }
  }
  $lines = @(& $cl @linkArgs 2>&1 | ForEach-Object { "$_" })
  $code = $LASTEXITCODE
  $out.AddRange([string[]]$lines)
  $global:LASTEXITCODE = $code
  $out.ToArray()
}
