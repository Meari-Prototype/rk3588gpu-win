# build-dir-lock.ps1：同一构建目录同一时间只一个构建或单测。脚本 dot-source 本文件，在第一次写构建目录之前调用：
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
#     . (Join-Path <仓库根> 'tools\lib\build-dir-lock.ps1')
#     Enter-BuildDirLock <构建目录> <脚本名>
#
#   锁由 tools\gwlib\heavy.py 的 hold 子命令持有：锁文件在主工作树的 tmp\heavy\，按目录的绝对路径取，规则只在 heavy.py
#   一处。本函数起一个 python 子进程、接管它的标准输入，等它打印 BUILD-DIR-HELD 一行后返回。本进程结束（正常结束、出错、
#   Ctrl+C、被强行结束）时系统关掉管道的写端，子进程读到标准输入结束、随即释放锁，调用方不必写 finally。
#   取不到时子进程第一次立即、之后每 60 秒打印一行，本函数照原样转出并一直等，不报错退出：
#     BUILD-DIR-BUSY: <目录> held by <谁> since <时刻>; waiting
#
#   嵌套：取得后把目录记进环境变量 GPUWIN_BUILD_DIRS_HELD。子进程与同一进程里随后再调用本函数的脚本（test\run.ps1 调用
#   run-core.ps1）见到它就不再取，主机测试（tools/ci/host-ci.py）自己持有目录锁运行的项同样如此：子进程打印 BUILD-DIR-NESTED 后立即退出。
#   子进程起不来，或没打印这两行之一就退出时抛出错误，写明退出码。
#   本文件只定义函数，不执行动作。

# 持锁的子进程留在这张表里直到本进程结束：引用丢掉后 .NET 回收时会关掉管道的写端，子进程随之提前释放锁。
if (-not (Get-Variable -Name BuildDirLockHolders -Scope Global -ErrorAction SilentlyContinue)) {
  $global:BuildDirLockHolders = [Collections.Generic.List[object]]::new()
}

# 取得 $Dir 的目录锁（外层已持有时直接返回）；$Who 写进锁文件，等待的一方看到的就是它。
function Enter-BuildDirLock {
  param([Parameter(Mandatory)][string]$Dir, [Parameter(Mandatory)][string]$Who)
  $py = [IO.Path]::GetFullPath((Join-Path (Split-Path -Parent $MyInvocation.MyCommand.ScriptBlock.File) '..\gwlib\heavy.py'))
  $python = (Get-Command python -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
  $psi = [Diagnostics.ProcessStartInfo]::new($python)
  foreach ($a in @('-I', '-X', 'utf8', $py, 'hold', '--dir', $Dir, '--who', $Who)) { $psi.ArgumentList.Add($a) }
  $psi.UseShellExecute = $false
  $psi.RedirectStandardInput = $true
  $psi.RedirectStandardOutput = $true
  $psi.StandardOutputEncoding = [Text.UTF8Encoding]::new($false)
  $p = [Diagnostics.Process]::Start($psi)
  $state = ''
  $key = ''
  while ($null -ne ($line = $p.StandardOutput.ReadLine())) {
    if ($line -match '^BUILD-DIR-(HELD|NESTED): (.+)$') {
      $state = $Matches[1]
      $key = $Matches[2]
      break
    }
    Write-Host $line
  }
  if (-not $state) {
    $p.WaitForExit()
    throw "build-dir-lock: $py hold --dir $Dir exited $($p.ExitCode) without taking the lock"
  }
  if ($state -eq 'NESTED') {
    $p.WaitForExit()
    return
  }
  $global:BuildDirLockHolders.Add($p)
  $sep = [IO.Path]::PathSeparator
  $env:GPUWIN_BUILD_DIRS_HELD = (@(@($env:GPUWIN_BUILD_DIRS_HELD -split $sep) | Where-Object { $_ }) + $key) -join $sep
}
