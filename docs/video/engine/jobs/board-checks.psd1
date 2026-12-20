# 视频作业执行与完成的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-ENG-JOB'
  Title   = 'Video jobs: the job after a failed job always writes its done line'
  Minutes = 4
  Visible = 'none'
  Slices  = @(
    # 失败作业之后的完成行：完成行按 GPU 设备启动以来的前 64 个作业限次；同一节点上一个完成的作业判为失败、超时或
    # 页错误时，紧接着的完成行不受限次，与失败行同量。d3d12probe -vaux 的错误帧一段造出失败作业。
    # 只有作业序号超过限次时这一项才有判别力：-vaux 单独运行即越过 64 个作业，错误帧一段的后半在限次之外。
    # H.264 解码按缺省开：包的 INF 把适配器键 VideoDecodeH264 写成 1（设 0 才关），本切片因此不写开关、不重启
    # GPU 设备；前提写在切片的 Preflight 里——读适配器键这一项，写成 0、读不出或键不在时判 INVALID，不判 FAIL。
    # 配对要算 n+1，本文件的正则写不出，由 pair 一步在开发板上算：读内核日志文件（当前文件里没有设备启动行时先接上
    # 轮转出的 .log.1），从最后一行 'I start device: OK (' 起（作业序号与完成行的限次都从这一次设备启动起算），对序号
    # 大于 64 的每一行 'E vdec: job <n> failed ('，在它之后找 'I vdec: job <n+1> done ('，每个失败作业写一行
    # PAIRED 或 UNPAIRED，末行 PAIRS 写检查了几个、几个没有配上。按作业序号配对，不分节点：本切片只解 H.264，
    # 作业都在节点 1。
    @{
      Name      = 'next-done'
      # 开发板实测 44.1 s（五次 PASS 的中位数：包 30.0.1203.413 起 59.4 s，30.0.1207.238 起 54.6 s，
      # 30.26.1210.1154/30.26.1210.1338/30.26.1210.1631 为 36.8、37.3、44.1 s）。
      # 时间在 d3d12probe -vaux 的错误帧一段（TimeoutSec 230）与 pair 一步读内核日志（TimeoutSec 120）；
      # 预算取最长一次 59.4 s 加约两成。
      Seconds   = 75
      Why       = 'measured 44.1 s median over five passing runs (packages 30.0.1203.413 to 30.26.1210.1631: 59.4 and 54.6 s in the two earliest, 36.8, 37.3 and 44.1 s in the three latest); the time is the d3d12probe -vaux error-frame run and the pair step reading the kernel log file with its log.1 rollover; budget 75 s, about a fifth over the longest measured run'
      Minutes   = 2
      # 前提（Preflight）：本切片不写开关，按缺省状态验证，所以先读一次适配器键的这一项与 GPU 设备状态。
      Preflight = @{
        Steps  = @(
          @{ Name = 'gpu-device'; Action = 'pnp-check' }
          @{ Name = 'switches'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 60
            Args = @('-NoProfile', '-Command',
              '$d = (Get-PnpDeviceProperty -InstanceId ''ACPI\RKCP3005\0'' -KeyName DEVPKEY_Device_Driver -ErrorAction SilentlyContinue).Data; $c = if ($d) { ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\'' + $d } else { '''' }; function Read-Sw($k, $n) { if (-not $k -or -not (Test-Path -LiteralPath $k)) { return ''nokey'' }; $q = Get-ItemProperty -LiteralPath $k -Name $n -ErrorAction SilentlyContinue; if ($null -eq $q) { return ''absent'' }; return [string]([int]$q.$n) }; ''SWITCH VideoDecodeH264='' + (Read-Sw $c ''VideoDecodeH264'')') }
        )
        Checks = @(
          @{ Id = 'device'; From = 'gpu-device'; Kind = 'match'; Pattern = 'PNPPROB 0 OK' }
          @{ Id = 'h264.read'; From = 'switches'; Kind = 'match'; Pattern = '^SWITCH VideoDecodeH264=' }
          @{ Id = 'h264.default'; From = 'switches'; Kind = 'absent'; Pattern = '^SWITCH VideoDecodeH264=(?!(absent|1)$)' }
        )
      }
      Steps     = @(
        @{ Name = 'vaux'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vaux')
          Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'pair'; Session = 'service'; Exe = 'powershell.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command', '$f = ''C:\rock5t\gpu\logs\rk3588gpu-kernel.log''; function Read-Klog($p) { $s = [IO.File]::Open($p, ''Open'', ''Read'', ''ReadWrite''); try { (New-Object IO.StreamReader($s)).ReadToEnd() } finally { $s.Dispose() } }; $k = ''] I start device: OK (''; $t = Read-Klog $f; if ($t.IndexOf($k, [StringComparison]::Ordinal) -lt 0 -and (Test-Path -LiteralPath ($f + ''.1''))) { $t = (Read-Klog ($f + ''.1'')) + $t }; $i = $t.LastIndexOf($k, [StringComparison]::Ordinal); $from = ''the whole log''; if ($i -ge 0) { $t = $t.Substring($i); $from = ''the last start device line'' }; $n = 0; $u = 0; foreach ($m in [regex]::Matches($t, ''\] E vdec: job (\d+) failed \('')) { $j = [long]$m.Groups[1].Value; if ($j -le 64) { continue }; $n++; $want = ''] I vdec: job '' + ($j + 1) + '' done (''; if ($t.IndexOf($want, $m.Index, [StringComparison]::Ordinal) -ge 0) { ''PAIRED job '' + $j + '' failed, job '' + ($j + 1) + '' done after it'' } else { $u++; ''UNPAIRED job '' + $j + '' failed: no done line of job '' + ($j + 1) + '' after it'' } }; ''PAIRS '' + $n + '' failed job(s) above 64, '' + $u + '' unpaired, read from '' + $from') }
      )
      Checks    = @(
        # d3d12probe 的 RESULT 行不带 skip= 一项（RESULT pass=<N> fail=<M> exit=<E>），probe-result 读不了，按原文匹配。
        @{ Id = 'result'; From = 'vaux'; Kind = 'match'; Pattern = '^RESULT pass=[0-9]+ fail=0 exit=0' }
        # 判据本身：每个越过限次的失败作业之后都有下一个作业的完成行。FAIL 的原文是第一行 UNPAIRED，写出作业号。
        @{ Id = 'next-done'; From = 'pair'; Kind = 'absent'; Pattern = '^UNPAIRED ' }
        # 至少检查到一个越过限次的失败作业，配对一步也走到了末行；一个都没有时上一条没有判别力，判 FAIL。
        @{ Id = 'pairs'; From = 'pair'; Kind = 'match'; Pattern = '^PAIRS [1-9][0-9]* failed job\(s\) above 64, ' }
        @{ Id = 'paired'; From = 'pair'; Kind = 'info'; Pattern = '^PAIRED ' }
        @{ Id = 'failed'; From = 'vaux:klog'; Kind = 'info'; Pattern = 'vdec: job [0-9]+ failed \(' }
        @{ Id = 'done'; From = 'vaux:klog'; Kind = 'info'; Pattern = 'vdec: job [0-9]+ done \(' }
      )
    }
  )
}
