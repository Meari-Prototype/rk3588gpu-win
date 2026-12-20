# WebGPU 的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明与判读表写在同目录 testing.md 的"开发板判据"一节，依据写在 platform.md。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# sigpolicy 切片不启动 Edge，屏幕上不绘制任何内容，不改注册表与开关文件，不需要有人在场。
# 它在开发板上直接核对"只装载微软签名映像"这一进程缓解策略（Chromium 的 GPU 沙箱在降权时打开它）对本驱动的
# 用户态驱动文件的作用：两步各是一个独立的 pwsh 进程。
#   on  先给本进程打开 ProcessSignaturePolicy 的 MicrosoftSignedOnly 位并读回，再逐个映射下列文件；
#   off 不开策略，映射同一组文件作对照，再写出各文件的签名，读代码完整性日志与缓解日志。
# 映射用 LoadLibraryExW(DONT_RESOLVE_DLL_REFERENCES)：只建映像映射，不解析导入、不调入口，文件里的代码一行都不运行；
#   签名策略在映射这一步由内存管理器核对，因此这一步就能读出拒绝与否。映射成功后立即 FreeLibrary。
# 文件：系统的 d3d12.dll（微软签名，对照）；注册表里本驱动的 D3D12 与 D3D11 用户态驱动（UserModeDriverName 的
#   rk3588gpu_umd12.dll 与 rk3588gpu_umd.dll）；VulkanDriverName 清单同目录的 vulkan_panfrost.dll；系统与 Edge 安装
#   目录里的 vulkan-1.dll，Edge 安装目录里的 vk_swiftshader.dll（不存在时写 result=missing）。
# 策略只作用于该步自己的 pwsh 进程，进程结束即失效。被拒绝的映射会在 CodeIntegrity 的 Operational 日志里留下事件，
#   这是本切片对开发板仅有的改动。
# 两步的脚本只有开头一句不同（$on 与 $pol），其余逐字相同；改一处时两处同改。
# C# 源码里的双引号用 [char]34 拼出：脚本作为命令行参数经两层 PowerShell 传给 pwsh，不在参数里写双引号。
@{
  Schema  = 2
  Module  = 'D12-LAYR-WGPU'
  Title   = 'In a process with the Microsoft-signed-only image policy the test-signed D3D12 and Vulkan user-mode drivers are refused, and they map without it'
  Minutes = 1
  # none 表示不出画面。
  Visible = 'none'
  # 本模块的页面与开发板脚本；本切片判的是这两者所取证的现象在系统一侧的原因。
  Paths   = @('tools/board/r-edge-webgpu.sh', 'mesa/tests/webgl/webgpu-d3d12.html')
  Slices  = @(
    @{
      Name     = 'sigpolicy'
      Switches = @()
      Steps    = @(
        @{ Name = 'on'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 120
          Args = @('-NoProfile', '-Command',
            '$on = 1; $pol = ''on'';',
            '$q = [char]34; $imp = ''[DllImport('' + $q + ''kernel32.dll'' + $q + '', SetLastError = true, CharSet = CharSet.Unicode)] public static extern '';',
            'Add-Type -TypeDefinition (''using System; using System.Runtime.InteropServices; public static class RkSig { '' + $imp + ''bool SetProcessMitigationPolicy(int policy, ref uint flags, UIntPtr size); '' + $imp + ''bool GetProcessMitigationPolicy(IntPtr process, int policy, ref uint flags, UIntPtr size); '' + $imp + ''IntPtr LoadLibraryExW(string file, IntPtr reserved, uint flags); '' + $imp + ''bool FreeLibrary(IntPtr module); }'');',
            '$k = Get-ChildItem -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'' -ErrorAction SilentlyContinue | ForEach-Object { Get-ItemProperty -LiteralPath $_.PSPath -ErrorAction SilentlyContinue } | Where-Object { [string]$_.UserModeDriverName -match ''rk3588gpu_umd12\.dll'' } | Select-Object -First 1;',
            '$umd = @($k.UserModeDriverName); $vkj = [string]$k.VulkanDriverName; $f = [ordered]@{};',
            '$f[''d3d12.dll''] = Join-Path $env:SystemRoot ''System32\d3d12.dll'';',
            '$f[''rk3588gpu_umd12.dll''] = @($umd | Where-Object { $_ -match ''rk3588gpu_umd12\.dll$'' })[0];',
            '$f[''rk3588gpu_umd.dll''] = @($umd | Where-Object { $_ -match ''rk3588gpu_umd\.dll$'' })[0];',
            '$f[''vulkan_panfrost.dll''] = $(if ($vkj) { Join-Path (Split-Path $vkj -Parent) ''vulkan_panfrost.dll'' });',
            '$f[''vulkan-1.dll''] = Join-Path $env:SystemRoot ''System32\vulkan-1.dll'';',
            '$ed = Get-ChildItem -LiteralPath ''C:\Program Files (x86)\Microsoft\Edge\Application'' -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match ''^[0-9]+(\.[0-9]+){3}$'' } | Sort-Object { [version]$_.Name } | Select-Object -Last 1;',
            'if ($ed) { $f[''edge-vulkan-1.dll''] = Join-Path $ed.FullName ''vulkan-1.dll''; $f[''edge-vk_swiftshader.dll''] = Join-Path $ed.FullName ''vk_swiftshader.dll'' };',
            'foreach ($n in @($f.Keys)) { ''UMDPATH '' + $n + '' '' + $f[$n] };',
            'if ($on) { $v = [uint32]1; $ok = [RkSig]::SetProcessMitigationPolicy(8, [ref]$v, [UIntPtr]::new([uint32]4)); $e = [Runtime.InteropServices.Marshal]::GetLastWin32Error(); ''POLICY MicrosoftSignedOnly set '' + $(if ($ok) { ''ok'' } else { ''err '' + $e }) };',
            '$r = [uint32]0; $null = [RkSig]::GetProcessMitigationPolicy([IntPtr]::new(-1), 8, [ref]$r, [UIntPtr]::new([uint32]4)); ''POLICY readback MicrosoftSignedOnly='' + ($r -band 1) + '' flags=0x'' + $r.ToString(''x'');',
            'foreach ($n in @($f.Keys)) { $p = $f[$n]; if (-not $p -or -not (Test-Path -LiteralPath $p)) { ''LOADTEST policy='' + $pol + '' name='' + $n + '' result=missing''; continue }; $h = [RkSig]::LoadLibraryExW($p, [IntPtr]::Zero, 1); $e = [Runtime.InteropServices.Marshal]::GetLastWin32Error(); if ($h -ne [IntPtr]::Zero) { $null = [RkSig]::FreeLibrary($h); $res = ''ok'' } else { $res = ''err '' + $e }; ''LOADTEST policy='' + $pol + '' name='' + $n + '' result='' + $res };',
            '''LOADTEST done policy='' + $pol') }
        @{ Name = 'off'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 180
          Args = @('-NoProfile', '-Command',
            '$on = 0; $pol = ''off'';',
            '$q = [char]34; $imp = ''[DllImport('' + $q + ''kernel32.dll'' + $q + '', SetLastError = true, CharSet = CharSet.Unicode)] public static extern '';',
            'Add-Type -TypeDefinition (''using System; using System.Runtime.InteropServices; public static class RkSig { '' + $imp + ''bool SetProcessMitigationPolicy(int policy, ref uint flags, UIntPtr size); '' + $imp + ''bool GetProcessMitigationPolicy(IntPtr process, int policy, ref uint flags, UIntPtr size); '' + $imp + ''IntPtr LoadLibraryExW(string file, IntPtr reserved, uint flags); '' + $imp + ''bool FreeLibrary(IntPtr module); }'');',
            '$k = Get-ChildItem -LiteralPath ''HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'' -ErrorAction SilentlyContinue | ForEach-Object { Get-ItemProperty -LiteralPath $_.PSPath -ErrorAction SilentlyContinue } | Where-Object { [string]$_.UserModeDriverName -match ''rk3588gpu_umd12\.dll'' } | Select-Object -First 1;',
            '$umd = @($k.UserModeDriverName); $vkj = [string]$k.VulkanDriverName; $f = [ordered]@{};',
            '$f[''d3d12.dll''] = Join-Path $env:SystemRoot ''System32\d3d12.dll'';',
            '$f[''rk3588gpu_umd12.dll''] = @($umd | Where-Object { $_ -match ''rk3588gpu_umd12\.dll$'' })[0];',
            '$f[''rk3588gpu_umd.dll''] = @($umd | Where-Object { $_ -match ''rk3588gpu_umd\.dll$'' })[0];',
            '$f[''vulkan_panfrost.dll''] = $(if ($vkj) { Join-Path (Split-Path $vkj -Parent) ''vulkan_panfrost.dll'' });',
            '$f[''vulkan-1.dll''] = Join-Path $env:SystemRoot ''System32\vulkan-1.dll'';',
            '$ed = Get-ChildItem -LiteralPath ''C:\Program Files (x86)\Microsoft\Edge\Application'' -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match ''^[0-9]+(\.[0-9]+){3}$'' } | Sort-Object { [version]$_.Name } | Select-Object -Last 1;',
            'if ($ed) { $f[''edge-vulkan-1.dll''] = Join-Path $ed.FullName ''vulkan-1.dll''; $f[''edge-vk_swiftshader.dll''] = Join-Path $ed.FullName ''vk_swiftshader.dll'' };',
            'foreach ($n in @($f.Keys)) { ''UMDPATH '' + $n + '' '' + $f[$n] };',
            'if ($on) { $v = [uint32]1; $ok = [RkSig]::SetProcessMitigationPolicy(8, [ref]$v, [UIntPtr]::new([uint32]4)); $e = [Runtime.InteropServices.Marshal]::GetLastWin32Error(); ''POLICY MicrosoftSignedOnly set '' + $(if ($ok) { ''ok'' } else { ''err '' + $e }) };',
            '$r = [uint32]0; $null = [RkSig]::GetProcessMitigationPolicy([IntPtr]::new(-1), 8, [ref]$r, [UIntPtr]::new([uint32]4)); ''POLICY readback MicrosoftSignedOnly='' + ($r -band 1) + '' flags=0x'' + $r.ToString(''x'');',
            'foreach ($n in @($f.Keys)) { $p = $f[$n]; if (-not $p -or -not (Test-Path -LiteralPath $p)) { ''LOADTEST policy='' + $pol + '' name='' + $n + '' result=missing''; continue }; $h = [RkSig]::LoadLibraryExW($p, [IntPtr]::Zero, 1); $e = [Runtime.InteropServices.Marshal]::GetLastWin32Error(); if ($h -ne [IntPtr]::Zero) { $null = [RkSig]::FreeLibrary($h); $res = ''ok'' } else { $res = ''err '' + $e }; ''LOADTEST policy='' + $pol + '' name='' + $n + '' result='' + $res };',
            '''LOADTEST done policy='' + $pol;',
            # 以下只在 off 一步：签名、代码完整性日志（近 15 分钟含 on 一步留下的事件；另取 Edge 以往被拒的记录）与缓解日志。
            # 事件只写 EventData 的字段名与取值（英文与路径），不写本地化的消息文字：经 ssh 传回的中文会成为乱码。
            'foreach ($n in @($f.Keys)) { $p = $f[$n]; if ($p -and (Test-Path -LiteralPath $p)) { $s = Get-AuthenticodeSignature -LiteralPath $p; ''SIG name='' + $n + '' status='' + $s.Status + '' type='' + $s.SignatureType + '' signer='' + $(if ($s.SignerCertificate) { $s.SignerCertificate.Subject } else { ''none'' }) } };',
            '$fmt = { param($ev, $tag) $x = [xml]$ev.ToXml(); $tag + '' log='' + $ev.LogName + '' id='' + $ev.Id + '' time='' + $ev.TimeCreated.ToString(''yyyy-MM-ddTHH:mm:ss'') + '' '' + ((@($x.Event.EventData.Data) | ForEach-Object { $_.Name + ''='' + $_.InnerText }) -join '' '') };',
            '$since = (Get-Date).AddMinutes(-15); $log = ''Microsoft-Windows-CodeIntegrity/Operational'';',
            '$rec = @(Get-WinEvent -FilterHashtable @{ LogName = $log; Id = 3033, 3089; StartTime = $since } -MaxEvents 40 -ErrorAction SilentlyContinue); foreach ($ev in $rec) { & $fmt $ev ''CIEVENT recent'' };',
            '$old = @(Get-WinEvent -FilterHashtable @{ LogName = $log; Id = 3033 } -MaxEvents 2000 -ErrorAction SilentlyContinue | Where-Object { $t = $_.ToXml(); $t -match ''msedge\.exe'' -and $t -match ''rk3588gpu|vulkan_panfrost'' } | Select-Object -First 10); foreach ($ev in $old) { & $fmt $ev ''CIEVENT edge'' };',
            '''CICOUNT recent='' + $rec.Count + '' edge='' + $old.Count;',
            'foreach ($l in @(Get-WinEvent -ListLog ''*Security-Mitigations*'' -ErrorAction SilentlyContinue)) { foreach ($ev in @(Get-WinEvent -LogName $l.LogName -MaxEvents 500 -ErrorAction SilentlyContinue | Where-Object { $t = $_.ToXml(); ($_.TimeCreated -ge $since -and $t -match ''pwsh\.exe'') -or $t -match ''msedge\.exe'' } | Select-Object -First 20)) { & $fmt $ev ''MITEVENT'' } };',
            '''INFO done''') }
      )
      Checks   = @(
        # 取证有效：注册表里找到本驱动的 D3D12 用户态驱动；on 一步的策略已打开并读回；微软签名的 d3d12.dll 在策略下
        # 照常映射；不开策略时本驱动的 D3D12 与 Vulkan 两个文件都能映射（文件本身可装）。
        @{ Id = 'path'; From = 'on'; Kind = 'match'; Pattern = '^UMDPATH rk3588gpu_umd12\.dll \S+rk3588gpu_umd12\.dll$' }
        @{ Id = 'policy'; From = 'on'; Kind = 'match'; Pattern = '^POLICY readback MicrosoftSignedOnly=1 ' }
        @{ Id = 'ms'; From = 'on'; Kind = 'match'; Pattern = '^LOADTEST policy=on name=d3d12\.dll result=ok$' }
        @{ Id = 'plain.umd12'; From = 'off'; Kind = 'match'; Pattern = '^LOADTEST policy=off name=rk3588gpu_umd12\.dll result=ok$' }
        @{ Id = 'plain.vk'; From = 'off'; Kind = 'match'; Pattern = '^LOADTEST policy=off name=vulkan_panfrost\.dll result=ok$' }
        # 本切片要判的两项：策略下本驱动的 D3D12 与 Vulkan 用户态驱动被拒绝映射。预期错误码 577（ERROR_INVALID_IMAGE_HASH），
        # 判据只要求失败，错误码按 testing.md 的判读表读。
        @{ Id = 'umd12'; From = 'on'; Kind = 'match'; Pattern = '^LOADTEST policy=on name=rk3588gpu_umd12\.dll result=err [0-9]+$' }
        @{ Id = 'vk'; From = 'on'; Kind = 'match'; Pattern = '^LOADTEST policy=on name=vulkan_panfrost\.dll result=err [0-9]+$' }
        # 只记录：D3D11 用户态驱动、系统与 Edge 自带的 Vulkan 加载器与 SwiftShader 在策略下的结果，各文件的签名，
        # 代码完整性日志（recent 是近 15 分钟，含 on 一步；edge 是 msedge.exe 以往被拒的本驱动文件）与缓解日志
        # （近 15 分钟 pwsh.exe 的，以及任何时候 msedge.exe 的）。
        @{ Id = 'umd11'; From = 'on'; Kind = 'info'; Pattern = '^LOADTEST policy=on name=rk3588gpu_umd\.dll ' }
        @{ Id = 'loaders'; From = 'on'; Kind = 'info'; Pattern = '^LOADTEST policy=on name=(edge-)?(vulkan-1|vk_swiftshader)\.dll ' }
        @{ Id = 'sig'; From = 'off'; Kind = 'info'; Pattern = '^SIG ' }
        @{ Id = 'ci'; From = 'off'; Kind = 'info'; Pattern = '^CIEVENT ' }
        @{ Id = 'cicount'; From = 'off'; Kind = 'info'; Pattern = '^CICOUNT ' }
        @{ Id = 'mit'; From = 'off'; Kind = 'info'; Pattern = '^MITEVENT ' }
      )
    }
  )
}
