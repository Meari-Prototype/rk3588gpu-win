# fake-board.ps1：开发板的替身。tools\ci\board-run.ps1 -Run -Backend <本文件> 用它代替 ssh 后端，把执行路径在电脑上
# 走一遍，不连开发板。替身按命令文本回答 tools\ci\lib\board-exec.ps1 发出的三种命令（建工作目录、board-agent.ps1 的
# 各个动作、display-topo.ps1），另外模拟后端的整板重启（Reboot）与 Linkr 截图（Snap），状态放在一个目录里。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST
#
# 环境变量：
#   GPUWIN_FAKE_BOARD_DIR      状态目录（必给）。calls.txt 记下收到的每条命令与传输（整板重启记 REBOOT，截图记 SNAP）；
#                              reg.txt 是注册表开关（<P|C>:<值名>=0x…）；put\ 下是传上来的文件
#   GPUWIN_FAKE_BOARD_OUTPUTS  各步骤的输出取自这里：<文档号>\<步骤实例名>.txt、-klog.txt、-umd12.txt；第 2 版的切片在
#                              <文档号>\<切片名>\ 下。缺省是同目录的 fixture\
# 状态目录下的 build-info.txt 当作板上实装包目录里的那一份：probe 的 FACT package.parts 取它的 profile 一行的 parts
#   列表（与 tools\board\board-agent.ps1 同一条正则）；没有这个文件时为 unknown。
# 内核日志的事件：wait-klog 在“替身的内核日志”里找匹配的行。这份日志由动作追加——GPU 设备重启、停用再启用、整板重启
#   各追加一行固件启动的行（[  100.000000] I fw: MCU booted after 41 us …，整板重启之后的时间戳从 6 秒起），
#   另加状态目录下 klog-events.txt 的各行（单测自己写）。
# 用户态驱动日志：步骤的 -umd12.txt 当作板上 d3d12umd-4242.log 里这一步启动的进程写下的内容（自它的 open 行起）。
#   状态目录下有 umd-before.txt（单测自己写）时，它是这一步开始之前同名文件里已有的内容：umdmark 按它的字节数答 UMDLEN，
#   umdlogs 答的起点与切点是这个字节数、why=appended（旧版驱动在进程号复用时追加写同一个文件，这一步的部分接在后面）；
#   再有 umd-truncated 时按现行驱动答：同进程号的旧文件被这一步的进程截断重写，起点与切点为 0、why=rewritten；没有
#   umd-before.txt 时起点为 0、why=new。首行指纹（board-agent.ps1 的 Get-UmdLogHead）用固定的占位值 0000000000000001。
#   按标记与首行指纹切出这一部分的是 board-agent.ps1 的 umdlogs，它的切法在 tools\test\test-board-exec.ps1 第 13 节直接测；
#   替身只照它的输出格式作答。
# 内核日志的 -KeepHex（kread）：照 board-agent.ps1 同一判法筛掉不匹配任一正则（不分大小写）的 D 级行，末行
#   KLOGR-FILTER dropped=<筛掉的行数> patterns=<正则个数>；正则编不成时一行不筛，末行 KLOGR-FILTER off: …。
# 故障开关（在状态目录下建同名文件即打开）：
#   fault-klen          内核日志长度答成取日志脚本不在时的报错，而不是数字
#   fault-klog-noid     内核日志的 klen 答成 id= 后为空（文件 ID 读不出），长度照常
#   fault-session0      display-topo.ps1 答 QueryDisplayConfig 在会话 0 的拒绝（rc=5）
#   fault-noconsole     没有已登录的控制台用户：task-start 答 TASK nouser
#   fault-noagent       会话 1 的常驻代理不在：lc-agent-run.ps1 -Action ensure 答 LC-AGENT down <原因>（执行器写一行
#                       原因并退回计划任务，task-start 照常作答）
#   fault-version       文件内容是板上包的版本（缺省 30.0.1130.324），即实装状态记的最近一次装包
#   fault-kmd           文件内容是 GPU 设备的驱动版本（缺省等于包版本）：装包时内容未变而保留的旧 KMD
#   fault-pkgwhy        文件内容是实装状态用不上的原因：probe 改按 GPU 设备的驱动版本认包（package.source=driver）
#   fault-arches        文件内容是板上备有的探针架构，逗号分隔（缺省 arm64,x64）
#   fault-notready      GPU 设备重启之后问题码答 43
#   fault-disable       停用设备被拒绝（pnputil 对关键系统设备的回答），启用照常
#   fault-pnp           文件内容是 pnp-check 答的“问题码 状态”（缺省 0 OK）
#   fault-devprob       文件内容是 devprob（GPU 设备的问题码）答的“问题码 状态”，例如 43 Error；没有时按 fault-notready 答
#   fault-reboot        整板重启之后 Windows 回不来（reboot-wait.sh wait 超时）
#   fault-reboot-refused 重启命令没有确认发出（reboot-wait.sh 的 reboot 一步以 4 返回，回答里没有 BootNext 行）
#   fault-reboot-interrupted 等重启时被中断（reboot-wait.sh 的 wait 一步以 130 返回）
#   fault-reboot-sameboot 整板重启答“回来了”（退出码 0），而 WINDOWS UP 一行的开机时刻与 previous boot 的相同：开发板
#                       没有真的重启，用来核对合用整板重启（RebootShare）的开机标识核对
#   fault-events        收尾的事件查询答一个 41 号事件（意外重启）
#   fault-snap          Linkr 截图失败，不写文件
#   fault-rval          文件内容是一个开关的值名：读它的原值时答 RVAL nokey（读不出原值）
#   fault-throw         文件内容是 board-agent.ps1 的一个动作名：后端在发出该动作时抛出异常，模拟运行器或后端自身的错误
#                       （不是取证失效），用来核对异常退出的路径照样还原开关、放板锁
#   fault-stop          文件内容是一个动作名：发出该动作时抛出 PipelineStoppedException（Ctrl+C 中断时 PowerShell 抛出的
#                       异常类型），用来核对中断的路径照写汇总、以非 0 退出；写成 '<动作名> <-Name 的值>' 时只在该名字
#                       的那一次抛出（例如只在第二组的那一步中断）
#   fault-touch         第一行是 '<动作名> <-Name 的值>'，第二行是一个路径：发出该动作时建这个文件（内容为空），例如在
#                       第一组的步骤里建运行器的 -StopFile，核对运行器停在下一个提交点
#   fault-hang          文件内容是一个动作名：发出该动作时先建状态目录下的 hang-reached，再等至多 120 秒，供单测在这期间
#                       调用 PowerShell.Stop()（与 Ctrl+C 同一机制）
#   fault-swset-noop    文件内容是一个开关的值名：对它的 swset 不写注册表，只答当前值（写入没有生效）
#   fault-step-limit    文件内容是一个步骤实例名：这一步的 run-step 答 STEP-START、几行部分输出与一行 STEP-TIMEOUT
#                       （板上时限到了，进程树已结束）。部分输出按开发板证据 20261204-0659-board-run 那一步的形状：
#                       有输出、没有 RESULT 行
#   fault-step-noreply  文件内容是一个步骤实例名：这一步的 run-step 只答得出 STEP-START，随后 ssh 一侧超时（开发板没有
#                       响应），模拟电脑一侧真超时；STEP-START 的进程号是编的，与 fault-step-limit 用同一个
#   fault-step-kill     有这个文件时 step-kill 答 ended=no（结束不了，进程树可能还在）
#   fault-restore-noop  文件内容是一个开关的值名：对它的第一次 swset 照常，紧接着的一次 swset 或 swdel（组末的还原）不改
#                       注册表、只答当前值，之后照常（只一次），用来造出本批没还原成的开关
#   fault-nokeephex     板上是不认 -KeepHex 的旧版 board-agent.ps1：带 -KeepHex 的 kread 只答 pwsh 的参数绑定报错（文本是
#                       本机以 en-US 界面语言对缺这个参数的脚本实测的原文），不带时照常
#   fault-umd-nomark    umdlogs 答板上没有这一步的标记文件（UMDLOGS nomark <路径>）
# 命令里出现 -Session1 时 display-topo.ps1 一律答 rc=5：那是脚本自己转会话之后的内层标记，从 ssh 调用时不能带。
# 回答的出处：pnputil、verifier 与 reboot-wait.sh 的原文是开发板实测，取自 design\31-stage2-board-run-3.md，各处注明行号；
#   FACT、RVAL、KLOGR、WAITKLOG 等行是 board-agent.ps1 自己的输出格式，按该文件文件头构造。
function New-BoardBackend {
  $dir = $env:GPUWIN_FAKE_BOARD_DIR
  if (-not $dir) { throw 'fake-board: set GPUWIN_FAKE_BOARD_DIR' }
  $outputs = if ($env:GPUWIN_FAKE_BOARD_OUTPUTS) { $env:GPUWIN_FAKE_BOARD_OUTPUTS } else { Join-Path $PSScriptRoot 'fixture' }
  $fixture = Join-Path $PSScriptRoot 'fixture'
  New-Item -ItemType Directory -Force (Join-Path $dir 'put') | Out-Null
  $booted = '[  100.000000] I fw: MCU booted after 41 us (by poll), MCU_STATUS 1 (enabled)'
  # 步骤进程号：board-agent.ps1 的 run-step 用 Start-Process -PassThru 的 Id，这里用一个固定的大号（编的：开发板证据里
  # 没有这一步的进程号），STEP-START、STEP-TIMEOUT 与 step-kill 三处用它，单测按它核对清理调用带的是同一个号。
  $stepPid = '7024'
  $state = @{ Klen = 1000; Last = ''; Restarted = $false; Events = [Collections.Generic.List[string]]::new(); VerifierNext = ''; VerifierOn = '' }
  $log = { param($s) Add-Content -LiteralPath (Join-Path $dir 'calls.txt') -Value $s }.GetNewClosure()
  $fault = { param($n) Test-Path -LiteralPath (Join-Path $dir "fault-$n") }.GetNewClosure()
  $faultText = { param($n) [IO.File]::ReadAllText((Join-Path $dir "fault-$n")).Trim() }.GetNewClosure()
  $reg = {
    $h = [ordered]@{}
    $f = Join-Path $dir 'reg.txt'
    if (Test-Path -LiteralPath $f) { foreach ($l in [IO.File]::ReadAllLines($f)) { if ($l -match '^([^=]+)=(.*)$') { $h[$Matches[1]] = $Matches[2] } } }
    $h
  }.GetNewClosure()
  $regSave = { param($h) [IO.File]::WriteAllLines((Join-Path $dir 'reg.txt'), [string[]]@($h.Keys | ForEach-Object { "$_=$($h[$_])" })) }.GetNewClosure()
  $arg = { param([string]$c, [string]$n) if ($c -match "(?:^| )-$n ([^ ]+)") { $Matches[1] } else { '' } }
  # 板上实装包带了哪些部分：状态目录下的 build-info.txt（单测把开发板上那一个包的原文写进去），取 profile 一行的 parts
  # 列表，与 tools\board\board-agent.ps1 的 probe 用同一条正则。没有这个文件、或文件里没有 profile 一行时答 unknown。
  $pkgParts = {
    $p = 'unknown'
    $f = Join-Path $dir 'build-info.txt'
    if (Test-Path -LiteralPath $f) {
      foreach ($l in [IO.File]::ReadAllLines($f)) {
        if ($l -match '^profile\s+(dev|release)\s+parts\s+([a-z,]+)(;|\s|$)') { $p = $Matches[2]; break }
      }
    }
    $p
  }.GetNewClosure()
  $unhex = { param([string]$h) if ($h) { [Text.Encoding]::UTF8.GetString([Convert]::FromHexString($h)) } else { '' } }
  # 板上的名字：第 1 版 <文档号>.<实例名>，第 2 版 <文档号>.<切片名>.<实例名>（实例名里没有点）。
  $stepFile = {
    param([string]$name, [string]$suffix)
    $p = $name -split '\.'
    if ($p.Count -ge 3) { return Join-Path (Join-Path (Join-Path $outputs $p[0]) $p[1]) "$($p[2])$suffix.txt" }
    Join-Path (Join-Path $outputs $p[0]) "$($p[1])$suffix.txt"
  }.GetNewClosure()

  $run = {
    param([string]$Command, [int]$TimeoutSec = 60)
    & $log "RUN $Command"
    if ($Command -match "'MKDIR ok'") { return @('MKDIR ok') }
    # Upload 从板上已装的包复制到 {stage}（board-exec.ps1 的 Copy-BoardUploadFromPackage）：状态目录下有 fault-pkg-lacks
    # 时，包里缺它写的成员（包内相对路径的末段，逗号分隔；空即缺全部），其余答复制成功。
    if ($Command -match "'UPLOAD ok'") {
      if (& $fault 'pkg-lacks') {
        $lacks = @((& $faultText 'pkg-lacks').Split(',') | ForEach-Object { $_.Trim() } | Where-Object { $_ })
        $src = if ($Command -match "Test-Path -LiteralPath '([^']+)'") { $Matches[1] } else { '' }
        if (-not $lacks.Count -or $lacks -contains (Split-Path $src -Leaf)) { return @('UPLOAD missing') }
      }
      return @('UPLOAD ok')
    }
    if ($Command -match 'display-topo\.ps1 -Mode (\w+)') {
      if ($Command -match '-Session1' -or (& $fault 'session0')) {
        return @('ERROR: QueryDisplayConfig(ALL_PATHS) rc=5 (ERROR_ACCESS_DENIED: not the console session (process session 0, console session 1))', "RESULT mode=$($Matches[1]) validate=none apply=none verify=skipped")
      }
      return [IO.File]::ReadAllLines((Join-Path $fixture "probe\topo-$($Matches[1]).txt"))
    }
    if ($Command -notmatch 'board-agent\.ps1 ([a-z-]+)(.*)$') {
      # 会话 1 的常驻代理（tools\board\lc\lc-agent-run.ps1）：ensure 问代理在不在，run 投递一步
      if ($Command -match 'lc-agent-run\.ps1 -Action ensure') {
        if (& $fault 'noagent') { return @('LC-AGENT down no alive.txt update in time (task Ready, last result 0x1, waited 20 s, age=9999 hash=none pid=0 session=0 phase=none)') }
        return @('LC-AGENT alive age=0 hash=FAKE0000 pid=100 session=1 phase=ready')
      }
      if ($Command -match 'lc-agent-run\.ps1 -Action run') {
        if (& $fault 'noagent') { return @('LC-RUN down the resident agent is not running') }
        return @('LC-RUN ok ms=7 done=DONE rc=0 ms=5')
      }
      return @("fake-board: unknown command: $Command")
    }
    $verb = $Matches[1]; $rest = $Matches[2]
    if ((& $fault 'throw') -and (& $faultText 'throw') -ceq $verb) { throw "fake-board: injected failure while sending $verb" }
    if ((& $fault 'stop') -and ((& $faultText 'stop') -ceq $verb -or (& $faultText 'stop') -ceq "$verb $(& $arg $rest 'Name')")) { throw [Management.Automation.PipelineStoppedException]::new() }
    if (& $fault 'touch') {
      $tl = @([IO.File]::ReadAllLines((Join-Path $dir 'fault-touch')))
      if ($tl.Count -ge 2 -and $tl[0].Trim() -ceq "$verb $(& $arg $rest 'Name')") { [IO.File]::WriteAllText($tl[1].Trim(), '') }
    }
    if ((& $fault 'hang') -and (& $faultText 'hang') -ceq $verb) {
      [IO.File]::WriteAllText((Join-Path $dir 'hang-reached'), $verb)
      foreach ($i in 1..600) { Start-Sleep -Milliseconds 200 }
    }
    $name = & $arg $rest 'Name'
    # 动作之后取的内核日志不是任何程序步骤的日志。
    if ($verb -in 'restart-gpu', 'disable-enable', 'pnp-check', 'verifier-oneboot', 'verifier-reset') { $state.Last = '' }
    switch ($verb) {
      'probe' {
        # 板上的包：缺省按实装状态认（package.source=installed-state），GPU 设备的驱动版本等于包版本；fault-kmd 给出
        # 保留下来的旧驱动版本；fault-pkgwhy 时实装状态用不上，按设备的驱动版本认包，原因取文件内容。
        $v = if (& $fault 'version') { & $faultText 'version' } else { '30.0.1130.324' }
        $k = if (& $fault 'kmd') { & $faultText 'kmd' } else { $v }
        $src = 'installed-state'; $why = ''
        if (& $fault 'pkgwhy') { $src = 'driver'; $why = & $faultText 'pkgwhy'; $v = $k }
        $o = @("FACT package.version=$v", "FACT package.dir=C:\rock5t\drivers\rk3588gpu\$v", "FACT package.source=$src",
          "FACT package.why=$why", "FACT kmd.version=$k", 'FACT package.dir.ok=yes', 'FACT package.glprobe=no',
          "FACT probe.arches=$(if (& $fault 'arches') { & $faultText 'arches' } else { 'arm64,x64' })", "FACT package.parts=$(& $pkgParts)", 'FACT boot.filetime=134090000000000000', 'FACT now.filetime=134090000600000000',
          "FACT session.console=$(if (& $fault 'noconsole') { 'no' } else { 'yes' })", 'FACT device.problem=0', 'FACT device.status=OK', 'FACT klog.len=1000', 'FACT classkey=yes')
        $h = & $reg
        foreach ($k in $h.Keys) { if ($k.StartsWith('P:')) { $o += "FACT switch.$($k.Substring(2))=$($h[$k])" } }
        return $o + 'FACT probe.done=yes'
      }
      'now' { return @('NOW 2026-11-30T04:20:00') }
      'klen' {
        if (& $fault 'klen') { return @("pwsh: The argument 'C:\rock5t\tmp\board-run\board-agent.ps1' is not recognized as the name of a script file.") }
        $state.Klen += 1000
        # fault-klog-noid：文件 ID 读不出（开发板 ssh 进程不是管理员时 fsutil 可能如此），board-agent.ps1 答 id= 后为空
        $id = if (& $fault 'klog-noid') { '' } else { '0x1a2b3c4d' }
        return @("KLOG len=$($state.Klen) id=$id")
      }
      'kread' {
        $off = & $arg $rest 'Off'
        $keepHex = & $arg $rest 'KeepHex'
        if ($keepHex -and (& $fault 'nokeephex')) { return @("board-agent.ps1: A parameter cannot be found that matches parameter name 'KeepHex'.") }
        $lines = if ($state.Restarted) { $state.Restarted = $false; @("KLOGR from $off of $($state.Klen)", $booted) }
        else {
          $f = if ($state.Last) { & $stepFile $state.Last '-klog' } else { '' }
          if ($f -and (Test-Path -LiteralPath $f)) { [IO.File]::ReadAllLines($f) }
          else { @("KLOGR from $off of $($state.Klen)", '[  101.000000] I load: busy 0 us of 60000000 us (0%), now idle') }
        }
        if (-not $keepHex) { return $lines }
        # 与 board-agent.ps1 的 New-KlogKeepFilter 同一判法：不是 D 级的行一律留下，D 级行留下匹配任一正则（不分大小写，
        # 去掉行尾回车再比）的。正则编不成时一行不筛。
        $keep = ConvertFrom-Json -InputObject (& $unhex $keepHex) -NoEnumerate
        $keep = @($keep)
        try { $rxs = @($keep | ForEach-Object { [regex]::new("$_", 'IgnoreCase') }) }
        catch { return @($lines) + @("KLOGR-FILTER off: a keep pattern does not compile ($($_.Exception.GetBaseException().Message)); no line is dropped") }
        $dLine = [regex]'^\[[^\]]*\] D '
        $kept = @($lines | Where-Object { $l = "$_".TrimEnd("`r"); -not $dLine.IsMatch($l) -or @($rxs | Where-Object { $_.IsMatch($l) }).Count })
        return @($kept) + @("KLOGR-FILTER dropped=$(@($lines).Count - $kept.Count) patterns=$($keep.Count)")
      }
      'wait-klog' {
        $pat = & $unhex (& $arg $rest 'PatternHex')
        $lim = & $arg $rest 'TimeoutSec'
        $extra = Join-Path $dir 'klog-events.txt'
        $lines = @($state.Events) + @(if (Test-Path -LiteralPath $extra) { [IO.File]::ReadAllLines($extra) })
        $hit = @($lines | Where-Object { $_ -match $pat }) | Select-Object -First 1
        if ($hit) { return @("WAITKLOG match after 0 s: $hit") }
        return @("WAITKLOG timeout after $lim s: no line matching /$pat/ in $($lines.Count) line(s) of the current boot since offset $(& $arg $rest 'Off')")
      }
      { $_ -in 'rval', 'swset', 'swdel' } {
        if ($verb -eq 'rval' -and (& $fault 'rval') -and (& $faultText 'rval') -ceq $name) { return @('RVAL nokey') }
        $h = & $reg
        $key = "$(& $arg $rest 'Scope'):$name"
        $noop = ($verb -eq 'swset') -and (& $fault 'swset-noop') -and (& $faultText 'swset-noop') -ceq $name
        # restore-noop：这个开关第一次写照常，紧接着的一次写或删（组末的还原）不生效，之后照常（只一次）
        if ((& $fault 'restore-noop') -and (& $faultText 'restore-noop') -ceq $name -and $verb -ne 'rval') {
          $armed = Join-Path $dir 'restore-noop-armed'
          $used = Join-Path $dir 'restore-noop-used'
          if (-not (Test-Path -LiteralPath $armed)) { [IO.File]::WriteAllText($armed, '') }
          elseif (-not (Test-Path -LiteralPath $used)) { [IO.File]::WriteAllText($used, ''); $noop = $true }
        }
        if ($verb -eq 'swdel' -and $noop) { return @('RVAL ' + $(if ($h.Contains($key)) { $h[$key] } else { 'absent' })) }
        if ($verb -eq 'swset' -and -not $noop) { $h[$key] = '0x{0:x}' -f [long](& $arg $rest 'Value'); & $regSave $h }
        if ($verb -eq 'swdel') { $h.Remove($key); & $regSave $h }
        return @('RVAL ' + $(if ($h.Contains($key)) { $h[$key] } else { 'absent' }))
      }
      'restart-gpu' { $state.Restarted = $true; $state.Events.Add($booted); return @('RESTART Device restarted.') }
      'devprob' { if (& $fault 'devprob') { return @("PNPPROB $(& $faultText 'devprob')") }; return @($(if ((& $fault 'notready') -and $state.Restarted) { 'PNPPROB 43 Error' } else { 'PNPPROB 0 OK' })) }
      'disable-enable' {
        # pnputil 的回答是开发板实测原文（design\31-stage2-board-run-3.md）：停用被拒 Cannot disable critical system device.
        # 与退出码 -536870351（:1378、:8016），停用成功 Device disabled successfully.（:11965），启用成功（:9379）。
        $id = & $unhex (& $arg $rest 'InstanceIdHex')
        $state.Events.Add($booted)
        $d = if (& $fault 'disable') { 'DISABLE exit=-536870351 Cannot disable critical system device.' } else { 'DISABLE exit=0 Device disabled successfully.' }
        return @("DEVICE $id", $d, 'ENABLE exit=0 Device enabled successfully.', 'PNPPROB 0 OK')
      }
      'pnp-check' {
        $id = & $unhex (& $arg $rest 'InstanceIdHex')
        $p = if (& $fault 'pnp') { & $faultText 'pnp' } else { '0 OK' }
        return @("DEVICE $id", "PNPPROB $p", 'PNPVER 30.0.1130.324')
      }
      # verifier 的回答是开发板实测：/flags 退出码 2 表示要重启才生效（design\31-stage2-board-run-3.md:4537），
      # /query 列出 MODULE: rk3588gpu.sys (load: 1 / unload: 0)（:4538），/reset 答 No settings were changed.（:4541）。
      'verifier-oneboot' {
        $state.VerifierNext = & $arg $rest 'Driver'
        return @('VERIFIER standard exit=2 The system reboot is required for the changes to take effect.', 'VERIFIER bootmode exit=0 The operation completed successfully.')
      }
      'verifier-query' {
        $drv = & $arg $rest 'Driver'
        $on = ($state.VerifierOn -ceq $drv)
        return @(@(if ($on) { "MODULE: $drv (load: 1 / unload: 0)" }) + "VERIFIER module=$drv listed=$(if ($on) { 'yes' } else { 'no' })")
      }
      'verifier-reset' { $state.VerifierNext = ''; return @('VERIFIER reset exit=0 No settings were changed.') }
      'events' {
        if (& $fault 'events') { return @('EVENT 2026-11-30T04:25:00 41 Microsoft-Windows-Kernel-Power', 'EVENTS 1') }
        return @('EVENTS 0')
      }
      'verbose' { return @($(if ($rest -match '-On') { 'VERBOSE on' } else { 'VERBOSE off' })) }
      'umdmark' {
        # 状态目录下的 umd-before.txt 是这一步开始之前 d3d12umd-4242.log 里已有的内容（进程号复用时旧进程写下的行）。
        $pre = Join-Path $dir 'umd-before.txt'
        return @('NOW 2026-11-30T04:20:00') + @(if (Test-Path -LiteralPath $pre) { "UMDLEN d3d12umd-4242.log $(([IO.FileInfo]::new($pre)).Length) 0000000000000001" }) + @('UMDMARK done')
      }
      'umdlogs' {
        # 这一步的部分压缩成一行（与 board-agent.ps1 的 umdlogs 同一格式）：UMDTAIL 行写起点、板上文件的长度、切点与切法
        # （见文件头"用户态驱动日志"一条）。
        if (& $fault 'umd-nomark') { return @("UMDLOGS nomark C:\rock5t\tmp\board-run\umdmark-$name.txt") }
        $f = if ($state.Last) { & $stepFile $state.Last '-umd12' } else { '' }
        if (-not ($f -and (Test-Path -LiteralPath $f))) { return @('UMDLOGS done files=0') }
        $pre = Join-Path $dir 'umd-before.txt'
        $cut = 0; $why = 'new'
        if (Test-Path -LiteralPath $pre) {
          if (Test-Path -LiteralPath (Join-Path $dir 'umd-truncated')) { $why = 'rewritten' } else { $cut = ([IO.FileInfo]::new($pre)).Length; $why = 'appended' }
        }
        $body = [IO.File]::ReadAllBytes($f)
        $ms = [IO.MemoryStream]::new()
        $gz = [IO.Compression.GZipStream]::new($ms, [IO.Compression.CompressionLevel]::Fastest, $true)
        $gz.Write($body, 0, $body.Length)
        $gz.Dispose()
        return @("UMDTAIL d3d12umd-4242.log from=$cut length=$($cut + $body.Length) cut=$cut why=$why", "UMDTAIL-GZ $([Convert]::ToBase64String($ms.ToArray()))", 'UMDLOGS done files=1')
      }
      'run-step' {
        $state.Last = $name
        # 步骤的时限在板上执行：这里按 run-step 收到的 -TimeoutSec 答两种结局之一，见文件头的 fault-step-* 三条。
        $lim = [int]"$(& $arg $rest 'TimeoutSec')"
        if ((& $fault 'step-limit') -and (& $faultText 'step-limit') -ceq $name) {
          return @("STEP-START pid=$stepPid",
            'VP9-RESIZE vp90-2-21-resize_inter_1280x720_5_1-2 pass',
            'VP9-RESIZE vp90-2-22-resize_inter_1280x720_5_1-2 pass',
            "STEP-TIMEOUT pid=$stepPid killed=2 ended=yes")
        }
        if ((& $fault 'step-noreply') -and (& $faultText 'step-noreply') -ceq $name) {
          # 电脑一侧的 ssh 时限是板上时限加 60 秒（board-exec.ps1 的 Invoke-BoardRunStep）。
          return @("SSH-TIMEOUT after $($lim + 60) s", "STEP-START pid=$stepPid")
        }
        $f = & $stepFile $name ''
        $body = if (Test-Path -LiteralPath $f) { [IO.File]::ReadAllLines($f) } else { @("ERROR the fake board has no output for the step $name ($f)") }
        return @("STEP-START pid=$stepPid") + @($body)
      }
      'step-kill' {
        # 电脑一侧真超时时按记下的进程号结束这一步的进程树；给了 -StepPid 就用它，否则当板上的 step.pid 是这个号。
        $sp = & $arg $rest 'StepPid'
        if (-not $sp) { return @('STEPKILL nopid') }
        if (& $fault 'step-kill') { return @("STEPKILL pid=$sp killed=0 ended=no") }
        return @("STEPKILL pid=$sp killed=2 ended=yes")
      }
      'task-start' { $state.Last = $name; return @($(if (& $fault 'noconsole') { 'TASK nouser' } else { 'TASK started' })) }
      'task-poll' { return @('TASK state=Ready end=True') }
      'task-clean' { return @('TASK cleaned') }
      default { return @("ERROR unknown action '$verb'") }
    }
  }.GetNewClosure()

  @{
    Name   = 'fake board'
    Run    = $run
    Put    = {
      param([string]$Local, [string]$Remote)
      & $log "PUT $(Split-Path $Local -Leaf) -> $Remote"
      Copy-Item -LiteralPath $Local -Destination (Join-Path $dir "put\$($Remote -replace '[:/\\]', '_')") -Force
    }.GetNewClosure()
    Get    = {
      param([string]$Remote, [string]$Local)
      & $log "GET $Remote"
      $leaf = ($Remote -split '/')[-1]
      if ($leaf -eq 'topo-probe.json') { Copy-Item -LiteralPath (Join-Path $fixture 'probe\topo-probe.json') -Destination $Local -Force; return }
      if ($leaf -match '^out-(.+)\.txt$') {
        $f = & $stepFile $Matches[1] ''
        $body = if (Test-Path -LiteralPath $f) { [IO.File]::ReadAllLines($f) } else { @("ERROR the fake board has no output for the step $($Matches[1])") }
        [IO.File]::WriteAllLines($Local, [string[]](@('BG-START 2026-11-30T04:20:01 session 1') + $body + @('BG-END exit=0 end 2026-11-30T04:20:02')))
        return
      }
    }.GetNewClosure()
    Sleep  = { param([int]$Seconds) }
    # 整板重启：Verifier 的“下一次开机”设置在这次开机生效，内核日志接着写（开机后的时间戳从 6 秒起）。
    # 过程原文是 tools\board\reboot-wait.sh 的行形：reboot 一步的 previous boot …; reboot issued at …，wait 一步的
    # WINDOWS UP: boot … (waited …s); session 1 logged in 与 TIMEOUT after <n>s。TIMEOUT 行与 WINDOWS UP 的行首是
    # 开发板实测（design\31-stage2-board-run-3.md:4511、:1032），末尾的 session 1 logged in 由现行脚本的判定次序给出。
    Reboot = {
      param([int]$TimeoutSec = 600)
      & $log 'REBOOT'
      if (& $fault 'reboot') { return [pscustomobject]@{ Code = 1; Lines = @('previous boot 04:20:00; reboot issued at 04:21:00', "TIMEOUT after ${TimeoutSec}s") } }
      if (& $fault 'reboot-refused') { return [pscustomobject]@{ Code = 4; Lines = @('previous boot 04:20:00; reboot issued at 04:21:00', "REBOOT NOT CONFIRMED: no 'BootNext:' line in the answer of rock5t-boot.ps1 (ssh exit 255, last line: 'ssh: connect to host board: Connection timed out')") } }
      if (& $fault 'reboot-interrupted') { return [pscustomobject]@{ Code = 130; Lines = @('previous boot 04:20:00; reboot issued at 04:21:00', 't+10s: windows down', 'INTERRUPTED after 11s: windows down') } }
      # 没有真的重启：板上的状态与内核日志都不变，只答这两行。
      if (& $fault 'reboot-sameboot') { return [pscustomobject]@{ Code = 0; Lines = @('previous boot 04:20:00; reboot issued at 04:21:00', 'WINDOWS UP: boot 04:20:00 (waited 77s); session 1 logged in') } }
      $state.VerifierOn = $state.VerifierNext; $state.VerifierNext = ''
      $state.Last = ''
      $state.Events.Clear()
      $state.Events.Add('[    6.000000] I fw: MCU booted after 41 us (by poll), MCU_STATUS 1 (enabled)')
      [pscustomobject]@{ Code = 0; Lines = @('previous boot 04:20:00; reboot issued at 04:21:00', 'WINDOWS UP: boot 04:22:17 (waited 77s); session 1 logged in') }
    }.GetNewClosure()
    Snap   = {
      param([string]$Local)
      & $log "SNAP $(Split-Path $Local -Leaf)"
      if (& $fault 'snap') { return 'linkr.py exit 1: no capture device' }
      [IO.File]::WriteAllBytes($Local, [byte[]](0xFF, 0xD8, 0xFF, 0xD9))
      'linkr.py exit 0: saved'
    }.GetNewClosure()
  }
}
