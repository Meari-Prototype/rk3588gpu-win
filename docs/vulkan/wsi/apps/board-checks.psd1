# 实际应用的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 一个切片：Blender 以后台模式（-b）渲染，不建窗口，屏幕上不画任何内容。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-WSI-APPS'
  Title   = 'Real applications: Blender renders the default scene in the background on the Vulkan backend'
  Minutes = 10
  Visible = 'none'
  Paths   = @('docs/vulkan/wsi/apps/')
  Slices  = @(
    # blender：testing.md“做法”第 4 步的复跑。Blender 5.2.3 ARM64 版解在开发板的 C:\rock5t\vk-apps\ 下（testing.md“测过的
    # 程序”一节；不安装，不进驱动包），步骤在那里找 blender.exe（两层以内），找不到时写一行 BLENDER-MISSING，整片记
    # SKIP。渲染脚本由步骤写进临时目录：工厂设置的缺省场景，渲染器取 EEVEE（5.x 叫 BLENDER_EEVEE，4.2～4.4 叫
    # BLENDER_EEVEE_NEXT），320x180 一帧写成 PNG；渲染之后取 gpu.platform 的后端类型与渲染器名写一行 BL-GPU，取不到时写
    # BL-GPU unavailable 与原因。命令行 blender.exe -b --factory-startup --gpu-backend vulkan --python <脚本> -- <PNG>。
    # VK_LOADER_DRIVERS_SELECT=*panfrost* 让加载器只装本驱动的清单，开发板上另装的 Dozen 不进来。
    # 判据：进程退出码 0；脚本写出 BL-RENDER-DONE；PNG 存在且不是空文件；后端是 VULKAN（取不到时这一条记 SKIP）；
    # 内核日志干净。上一次复跑不通过：Vulkan 后端缺几何着色器、顶点阶段存储与原子操作、多视口、裁剪距离四项，
    # 退回 OpenGL 后后台模式崩溃（testing.md 验证记录）。
    # 没有本切片的实测：Blender 启动约十几秒，EEVEE 第一次在本驱动上编着色器的用时未知，预算按 10 分钟写，步骤限时 20 分钟。
    # 步骤脚本的输出行（testing.md“空输出的排查”一节有板上证据）：BL-STAGE 第一行立即写（后面的每一步都可能失败），
    # BL-ENV 写这次的 pwsh 版本、会话号、TEMP 与工作目录；找到程序写 BLENDER-EXE，找不到写 BLENDER-MISSING 并 exit 3；
    # BL-PATH 写临时文件（脚本、PNG、stdout 日志、stderr 日志）的路径；blender 用 [Diagnostics.Process]（UseShellExecute = $false、
    # CreateNoWindow = $true，不与步骤共享控制台）起、stdout/stderr 分别异步重定向到 blender.log 与 blender.err.log，退出后读
    # 两份文件把内容原样打印出来（BL-LOG 写 stdout 日志的字节数），再写 BL-EXIT、BL-ERR、BL-PNG、BL-ELAPSED；blender 抛异常
    # 时先写一行 BL-ERROR 再写这几行——这样这一步跑起来之后证据不会被“什么都没打印”占掉。关键输出行后及时 [Console]::Out.Flush()。
    # BL-ENGINE、BL-GPU、BL-RENDER-DONE 由渲染脚本（blender 进程）写，经重定向日志回放。
    # 环境变量 VK_LOADER_DRIVERS_SELECT=*panfrost* 只装本驱动的清单，PYTHONUNBUFFERED=1 让渲染脚本的行及时落盘。
    @{
      Name    = 'blender'
      Seconds = 600
      Why     = 'not yet measured on the board: Blender starts in a few tens of seconds, but how long EEVEE takes to compile its shaders on this driver the first time is unknown, so the budget is a 10 minute estimate'
      Steps   = @(
        @{ Name = 'blender'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1200; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*'; PYTHONUNBUFFERED = '1' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
'BL-STAGE start ' + (Get-Date -Format s)
[Console]::Out.Flush()
'BL-ENV pwsh=' + $PSVersionTable.PSVersion.ToString() + ' session=' + (Get-Process -Id $PID).SessionId + ' temp=' + $env:TEMP + ' cwd=' + (Get-Location).Path
[Console]::Out.Flush()
$root = 'C:\rock5t\vk-apps'
$exe = @(if (Test-Path -LiteralPath $root) { Get-ChildItem -LiteralPath $root -Filter 'blender.exe' -File -Recurse -Depth 2 -ErrorAction SilentlyContinue | Sort-Object FullName })
if ($exe.Count -eq 0) { 'BLENDER-MISSING no blender.exe within two levels of ' + $root; [Console]::Out.Flush(); exit 3 }
$bl = $exe[0].FullName
'BLENDER-EXE ' + $bl + ' (' + $exe.Count + ' found)'
[Console]::Out.Flush()
$wd = Join-Path $env:TEMP ('blender-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$py = Join-Path $wd 'bl-render.py'
$png = Join-Path $wd 'render.png'
$log = Join-Path $wd 'blender.log'
$errLog = Join-Path $wd 'blender.err.log'
'BL-PATH py=' + $py + ' png=' + $png + ' log=' + $log + ' err=' + $errLog
[Console]::Out.Flush()
$src = @(
  'import sys',
  'import bpy',
  'out = sys.argv[sys.argv.index("--") + 1]',
  'sc = bpy.context.scene',
  'for e in ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT"):',
  '    try:',
  '        sc.render.engine = e',
  '        break',
  '    except TypeError:',
  '        pass',
  'print("BL-ENGINE " + sc.render.engine, flush=True)',
  'sc.render.resolution_x = 320',
  'sc.render.resolution_y = 180',
  'sc.render.resolution_percentage = 100',
  'sc.render.image_settings.file_format = "PNG"',
  'sc.render.filepath = out',
  'bpy.ops.render.render(write_still=True)',
  'try:',
  '    import gpu',
  '    print("BL-GPU backend=" + gpu.platform.backend_type_get() + " renderer=" + gpu.platform.renderer_get() + " vendor=" + gpu.platform.vendor_get(), flush=True)',
  'except Exception as ex:',
  '    print("BL-GPU unavailable: " + repr(ex), flush=True)',
  'print("BL-RENDER-DONE " + out, flush=True)'
)
Set-Content -LiteralPath $py -Encoding utf8NoBOM -Value $src
$env:VK_LOADER_DRIVERS_SELECT = '*panfrost*'
$env:PYTHONUNBUFFERED = '1'
$code = 'not-run'
$bp = $null; $outFs = $null; $errFs = $null; $tOut = $null; $tErr = $null
try {
  # [Diagnostics.Process]（UseShellExecute = $false、CreateNoWindow = $true）起 Blender：不与步骤 pwsh 共享控制台，
  # 崩溃/控制台信号不会把 PipelineStoppedException 打进步骤脚本；stdout/stderr 各自异步重定向到 $log / $errLog。
  $psi = [Diagnostics.ProcessStartInfo]::new($bl)
  $psi.UseShellExecute = $false
  $psi.CreateNoWindow = $true
  $psi.RedirectStandardOutput = $true
  $psi.RedirectStandardError = $true
  $psi.RedirectStandardInput = $true
  foreach ($a in @('-b', '--factory-startup', '--gpu-backend', 'vulkan', '--python', $py, '--', $png)) { $psi.ArgumentList.Add($a) }
  $outFs = [IO.FileStream]::new($log, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
  $errFs = [IO.FileStream]::new($errLog, [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
  $bp = [Diagnostics.Process]::Start($psi)
  $bp.StandardInput.Close()
  $tOut = $bp.StandardOutput.BaseStream.CopyToAsync($outFs)
  $tErr = $bp.StandardError.BaseStream.CopyToAsync($errFs)
  $bp.WaitForExit()
  $code = "$($bp.ExitCode)"
  if (-not $code) { $code = 'noexit' }
} catch {
  'BL-ERROR ' + $_.Exception.GetType().Name + ': ' + $_.Exception.Message
  [Console]::Out.Flush()
  $code = 'exception'
  if ($bp) { try { if (-not $bp.HasExited) { $bp.Kill($true); [void]$bp.WaitForExit(10000) } } catch { } }
} finally {
  if ($tOut) { try { [void]$tOut.Wait(10000) } catch { } }
  if ($tErr) { try { [void]$tErr.Wait(10000) } catch { } }
  if ($outFs) { try { $outFs.Dispose() } catch { } }
  if ($errFs) { try { $errFs.Dispose() } catch { } }
  if ($bp) { try { $bp.Dispose() } catch { } }
}
foreach ($tf in @($log, $errLog)) {
  if (Test-Path -LiteralPath $tf) {
    try { foreach ($l in [IO.File]::ReadAllLines($tf)) { $l } } catch { 'BL-READ-ERR ' + $tf + ': ' + $_.Exception.Message }
  }
}
'BL-EXIT ' + $code
if (Test-Path -LiteralPath $log) { 'BL-LOG bytes=' + (Get-Item -LiteralPath $log).Length } else { 'BL-LOG bytes=0 (missing)' }
if (Test-Path -LiteralPath $errLog) { 'BL-ERR bytes=' + (Get-Item -LiteralPath $errLog).Length }
if (Test-Path -LiteralPath $png) { 'BL-PNG bytes=' + (Get-Item -LiteralPath $png).Length } else { 'BL-PNG missing ' + $png }
'BL-ELAPSED ' + [int]$clock.Elapsed.TotalSeconds
[Console]::Out.Flush()
'@) }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'blender'; Present = @('(?m)^BLENDER-MISSING ')
          Text = 'Blender is not unpacked on the board under C:\rock5t\vk-apps (testing.md, programs tested); unpack blender-5.2.3-windows-arm64.zip there before running this slice'
          Quote = '^BLENDER-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'exe'; From = 'blender'; Kind = 'info'; Pattern = '^BLENDER-EXE ' }
        # 这一片以前的证据是 0 字节（步骤什么都没打印，见 testing.md“空输出的排查”一节）。下面五条只记录步骤开跑时写了
        # 什么，判据（engine/done/exit/png）照旧；有了它们，0 字节这一类失败下一次能看出停在哪一步。
        @{ Id = 'stage'; From = 'blender'; Kind = 'info'; Pattern = '^BL-STAGE ' }
        @{ Id = 'env'; From = 'blender'; Kind = 'info'; Pattern = '^BL-ENV ' }
        @{ Id = 'path'; From = 'blender'; Kind = 'info'; Pattern = '^BL-PATH ' }
        @{ Id = 'error'; From = 'blender'; Kind = 'info'; Pattern = '^BL-ERROR ' }
        @{ Id = 'log'; From = 'blender'; Kind = 'info'; Pattern = '^BL-LOG ' }
        @{ Id = 'engine'; From = 'blender'; Kind = 'match'; Pattern = '^BL-ENGINE BLENDER_EEVEE' }
        @{ Id = 'done'; From = 'blender'; Kind = 'match'; Pattern = '^BL-RENDER-DONE ' }
        @{ Id = 'exit'; From = 'blender'; Kind = 'match'; Pattern = '^BL-EXIT 0$' }
        @{ Id = 'png'; From = 'blender'; Kind = 'match'; Pattern = '^BL-PNG bytes=[1-9]\d*$' }
        # 渲染用的是 Vulkan 后端：gpu.platform 在后台模式取不到时这一条记 SKIP，由上面几条判渲染做完。
        @{ Id = 'backend'; From = 'blender'; Kind = 'match'; Pattern = '^BL-GPU backend=VULKAN '
          SkipWhen = @{ From = 'blender'; Present = @('(?m)^BL-GPU unavailable: ')
            Text = 'Blender did not report its GPU backend through gpu.platform in background mode, so the backend was not judged'
            Quote = '^BL-GPU unavailable: ' } }
        @{ Id = 'gpu'; From = 'blender'; Kind = 'info'; Pattern = '^BL-GPU ' }
        @{ Id = 'klog'; From = 'blender:klog'; Kind = 'klog-clean' }
        @{ Id = 'elapsed'; From = 'blender'; Kind = 'info'; Pattern = '^BL-ELAPSED ' }
      )
    }
  )
}
