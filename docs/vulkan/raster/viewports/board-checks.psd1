# 多视口与裁剪数组的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板切片”一节。
# 五个切片都离屏绘制：一致性测试与 vkgeom 都画进离屏图像再读回比对，不建窗口，屏幕上不画任何内容。
# 驱动的 mesa_log 行写在进程的标准错误里：vkgeom 的由步骤脚本以 2>&1 收进程序输出；一致性测试的由运行脚本写进
# 工作目录 logs\ 下各批的 .err，步骤在运行完之后从那里查。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-RAST-VPORT'
  Title   = 'Vulkan multi-viewport: the CTS shader_viewport_index and vp_state groups, the vkgeom -raster viewport items, and RK_VK_GS=0'
  Minutes = 3
  Visible = 'none'
  Paths   = @('mesa/tests/vkgeom/', 'tools/cts/run-deqp-vk.ps1')
  Slices  = @(
    # cts-vpindex：一致性测试的短复现，只运行两组。用例名照 vulkan-cts-1.4.4.2 的 mustpass（vk-default\draw.txt 与
    # vk-default\dynamic-state.txt）由下面的循环生成，共 238 条：
    #   dEQP-VK.draw.{renderpass, dynamic_rendering.{primary,partial_secondary,complete_secondary}_cmd_buff}
    #     .shader_viewport_index.{vertex_shader,fragment_shader,tessellation_shader}_{1..16} 与 fragment_shader_implicit，
    #     4 组 × 49 条 = 196 条，其中细分 64 条；
    #   dEQP-VK.dynamic_state.<7 种管线建法>.vp_state.{viewport,viewport_array,scissor}{,_mesh}，7 × 6 = 42 条。
    # 用例清单在步骤里写进临时目录：不随探针下发是因为上传件只能取电脑上的探针产物目录，那里是构建产物、不入库。
    # CTS 产物取 C:\cts 下含 deqp-vk.exe 的最新目录，运行脚本取 C:\cts\run-deqp-vk.ps1，没有时取产物目录里的一份；
    # 找不到 CTS 时写 CTS-MISSING 一行。4 个进程并行（运行脚本的缺省，与 Mesa 的 FDO_CI_CONCURRENT 相同），每批 30 条。
    # 运行完从 logs\ 下的 .err 与 .out 里查 not dominated by the viewport index，写出读过的文件数与命中的行数，命中的
    # 前 5 行原样写出；最后打印 results.csv（每行 <用例>,<结果>,<秒数>）。
    # 超时按条数估：每条按 3 秒计（建管线、绘制与读回，未在开发板上计时，是估计的上限），238 条依次运行约 12 分钟，
    # 4 个进程并行时约四分之一；TimeoutSec 取依次运行估计的两倍多。CTS-ELAPSED 一行记整次运行的秒数，供改写这一估计。
    @{
      Name    = 'cts-vpindex'
      Minutes = 15
      # 开发板实测：238 条 4 个进程运行时 39.7 s（20261212-1328）与 108.8 s（20261205-1103），中位数约 74 s；预算取 120 s。
      Seconds = 120
      Why     = 'measured on the board: 39.7 s in run 20261212-1328 and 108.8 s in run 20261205-1103 for the 238 cases with 4 jobs (median about 74 s); the budget is 120 s'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 1800; KernelLog = $true
          Args = @('-NoProfile', '-Command', '$clock = [Diagnostics.Stopwatch]::StartNew(); $pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName ''deqp-vk.exe'') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $pkg) { ''CTS-MISSING deqp-vk.exe under C:\cts''; exit 3 }; $run = ''C:\cts\run-deqp-vk.ps1''; if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName ''run-deqp-vk.ps1'' }; $wd = Join-Path $env:TEMP (''cts-vpindex-'' + (Get-Date -Format yyyyMMdd-HHmmss)); New-Item -ItemType Directory -Force $wd | Out-Null; $cases = [Collections.Generic.List[string]]::new(); foreach ($g in ''renderpass'', ''dynamic_rendering.primary_cmd_buff'', ''dynamic_rendering.partial_secondary_cmd_buff'', ''dynamic_rendering.complete_secondary_cmd_buff'') { foreach ($s in ''vertex_shader'', ''fragment_shader'', ''tessellation_shader'') { foreach ($i in 1..16) { $cases.Add(''dEQP-VK.draw.'' + $g + ''.shader_viewport_index.'' + $s + ''_'' + $i) } }; $cases.Add(''dEQP-VK.draw.'' + $g + ''.shader_viewport_index.fragment_shader_implicit'') }; foreach ($p in ''monolithic'', ''fast_linked_library'', ''pipeline_library'', ''shader_object_linked_binary'', ''shader_object_linked_spirv'', ''shader_object_unlinked_binary'', ''shader_object_unlinked_spirv'') { foreach ($c in ''viewport'', ''viewport_array'', ''scissor'', ''viewport_mesh'', ''viewport_array_mesh'', ''scissor_mesh'') { $cases.Add(''dEQP-VK.dynamic_state.'' + $p + ''.vp_state.'' + $c) } }; ''CTS-CASES '' + $cases.Count; $list = Join-Path $wd ''cases.txt''; Set-Content -LiteralPath $list -Encoding ascii -Value $cases; & ''C:\Program Files\PowerShell\7\pwsh.exe'' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 30 -WorkDir (Join-Path $wd ''run''); ''RUNNER-EXIT '' + $LASTEXITCODE; $logs = @(Get-ChildItem -Path (Join-Path $wd ''run\logs\*'') -File -Include ''*.err'', ''*.out'' -ErrorAction SilentlyContinue); $hits = @($logs | Select-String -SimpleMatch ''not dominated by the viewport index''); ''CTS-DRVLOG files={0} notdominated={1}'' -f $logs.Count, $hits.Count; $hits | Select-Object -First 5 | ForEach-Object { ''CTS-DRVLOG-HIT '' + $_.Filename + '': '' + $_.Line }; ''CTS-ELAPSED {0}'' -f [int]$clock.Elapsed.TotalSeconds; Get-Content -LiteralPath (Join-Path $wd ''run\results.csv'')') }
      )
      Checks  = @(
        @{ Id = 'cts'; From = 'cts'; Kind = 'absent'; Pattern = '^CTS-MISSING' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES 238$' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        # 每条用例都有一行结果。
        @{ Id = 'rows'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.(draw|dynamic_state)\.\S+,[A-Za-z]+,'; Count = 238 }
        # 没有 Fail、Crash，也没有运行脚本算作硬失败的其余四种结果（run-deqp-vk.ps1 的 HardFailure）。
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        # 细分的 64 条（4 组 × 16）都是 Pass：域着色器写视口号，驱动要把域着色器计入视口数组的读者。
        @{ Id = 'tess'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.draw\.\S+\.shader_viewport_index\.tessellation_shader_\d+,Pass,'; Count = 64 }
        # 驱动日志读到了（至少一个 .err 或 .out），且没有一行 not dominated by the viewport index。
        @{ Id = 'drvlog.read'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DRVLOG files=[1-9]\d* ' }
        @{ Id = 'drvlog.order'; From = 'cts'; Kind = 'absent'; Pattern = 'not dominated by the viewport index' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        # NotSupported 只记录：网格着色器与着色器对象两类取决于设备报不报这两项能力。
        @{ Id = 'notsupported'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,NotSupported,' }
        @{ Id = 'pass'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.\S+,Pass,' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
    # raster：vkgeom -raster 在 ARM64 与 x64 上各运行一次，判多视口的 10 项（testing.md 的“用例”表）与能力行。
    # vkgeom 不在驱动包里：取电脑上探针产物目录的一份，传到板上再运行；它只编 arm64 与 x64，x86 的程序表里没有它。
    # -raster 共 26 项，其余 16 项归层号、裁剪与剔除、线框与采样位置几个模块，这里只记录末行，不判它们。
    # fence 超时是 10 秒（vkgeom -t 的缺省），超时即以 5 退出，不会每项各等一次；180 秒留出建设备与编着色器的时间。
    @{
      Name    = 'raster'
      # 开发板实测：vkgeom -raster 在 arm64 与 x64 两步 117.8 s（20261212-1328）与 40.7 s（20261205-1103），预算取 140 s。
      Seconds = 140
      Why     = 'measured on the board: 117.8 s in run 20261212-1328 and 40.7 s in run 20261205-1103 for vkgeom -raster on arm64 and x64'
      Needs   = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps   = @(
        @{ Name = 'raster'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkgeom.exe'; Exe = '{stage}\{arch}\vkgeom.exe'; Args = @('-raster')
          TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        # 认出了 PanVK（越界项按本项目的做法判），多视口能力到 16。
        @{ Id = '{arch}.caps'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'
          Pattern = 'raster capabilities: multiViewport yes \(maxViewports 16\), viewportIndex yes, .*out-of-range viewport index follows viewport 0 \(PanVK\)$' }
        # 10 项逐项点名：项被删掉或改名时这里判不通过，不靠总数发现。
        @{ Id = '{arch}.vs1'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-vs1 +PASS' }
        @{ Id = '{arch}.gs1'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-gs1 +PASS' }
        @{ Id = '{arch}.vs2'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-vs2 +PASS' }
        @{ Id = '{arch}.gs2'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-gs2 +PASS' }
        @{ Id = '{arch}.vs4'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-vs4 +PASS' }
        @{ Id = '{arch}.gs4'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-gs4 +PASS' }
        @{ Id = '{arch}.vs16'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-vs16 +PASS' }
        @{ Id = '{arch}.gs16'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-gs16 +PASS' }
        @{ Id = '{arch}.oor'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-oor +PASS' }
        @{ Id = '{arch}.depthclamp'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-depthclamp +PASS' }
        @{ Id = '{arch}.tes1'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'match'; Pattern = '^TEST raster-vport-tes1 +PASS' }
        # 越界项 PASS 时，信息行写明是按 0 号视口画（drawn with viewport 0 and scissor 0）还是整个丢弃，两种都是本项目的做法。
        @{ Id = '{arch}.oor.how'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'info'; Pattern = 'raster-vport-oor: viewport index 15/16 is out of range: ' }
        @{ Id = '{arch}.depthclamp.how'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'info'; Pattern = 'raster-vport-depthclamp: viewport 0 depth range ' }
        # 细分项等待超时或设备丢失时，页错误在内核日志里（地址在 0 附近说明视口数组没有分配）。
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'raster-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'raster-{arch}'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
    # raster-nogs：设 RK_VK_GS=0 再在 ARM64 上运行一次 vkgeom -raster。驱动按这个总开关同时关掉几何着色器、
    # shaderOutputViewportIndex 与多视口三项能力（panvk_lvout.h 的 panvk_lvout_caps；panvk_vX_physical_device.c 的
    # multiViewport 与 maxViewports），多视口的 10 项都按缺的能力记 SKIP，原因写出字段与取值。没有设备报 geometryShader
    # 时 vkgeom 取 0 号设备，能力行仍须认出 PanVK。
    @{
      Name    = 'raster-nogs'
      Minutes = 2
      # 开发板实测：一次 vkgeom -raster 在 ARM64 上 4.5 s（20261212-1328）与 13.2 s（20261205-1103），预算取 20 s。
      Seconds = 20
      Why     = 'measured on the board: 4.5 s in run 20261212-1328 and 13.2 s in run 20261205-1103 for the one vkgeom -raster run on arm64 with RK_VK_GS=0'
      Steps   = @(
        @{ Name = 'nogs'; Session = 'service'; Upload = 'arm64/vkgeom.exe'; Exe = '{stage}\arm64\vkgeom.exe'; Args = @('-raster')
          Env = @{ RK_VK_GS = '0' }; TimeoutSec = 180; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'switch'; From = 'nogs'; Kind = 'match'; Pattern = 'panvk: geometry shader support disabled \(v10, RK_VK_GS=0\)' }
        @{ Id = 'caps'; From = 'nogs'; Kind = 'match'
          Pattern = 'raster capabilities: multiViewport no \(maxViewports 1\), viewportIndex no, .*out-of-range viewport index follows viewport 0 \(PanVK\)$' }
        @{ Id = 'vport'; From = 'nogs'; Kind = 'match'; Count = 8
          Pattern = '^TEST raster-vport-(vs|gs)(1|2|4|16) +SKIP +\(VkPhysicalDeviceVulkan12Features\.shaderOutputViewportIndex=false, VkPhysicalDeviceFeatures\.multiViewport=false, VkPhysicalDeviceLimits\.maxViewports=1 \(this item needs \d+ viewports\)\)' }
        @{ Id = 'oor'; From = 'nogs'; Kind = 'match'
          Pattern = '^TEST raster-vport-oor +SKIP +\(VkPhysicalDeviceVulkan12Features\.shaderOutputViewportIndex=false: the vertex stage cannot write the viewport index\)' }
        @{ Id = 'depthclamp'; From = 'nogs'; Kind = 'match'
          Pattern = '^TEST raster-vport-depthclamp +SKIP +\(VkPhysicalDeviceVulkan12Features\.shaderOutputViewportIndex=false, VkPhysicalDeviceFeatures\.multiViewport=false, VkPhysicalDeviceLimits\.maxViewports=1, VkPhysicalDeviceFeatures\.depthClamp=\w+: this item needs ' }
        @{ Id = 'tes1'; From = 'nogs'; Kind = 'match'
          Pattern = '^TEST raster-vport-tes1 +SKIP +\(VkPhysicalDeviceVulkan12Features\.shaderOutputViewportIndex=false, VkPhysicalDeviceFeatures\.tessellationShader=false: ' }
        @{ Id = 'klog'; From = 'nogs:klog'; Kind = 'klog-clean' }
        @{ Id = 'result'; From = 'nogs'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
    # cts-scissor-mv：dEQP-VK.fragment_operations.scissor.multi_viewport.scissor_1～scissor_16 共 16 条（vulkan-cts-1.4.4.2
    # 的 vk-default\fragment-operations.txt）。这组的顶点着色器不写 gl_Position，几何着色器按常数位置发全屏四边形并写
    # 视口号（testing.md 验证记录里的离线结论）；判据是 16 条都 Pass，没有硬失败。
    # 选设备：VK_LOADER_DRIVERS_SELECT=*panfrost* 让加载器只装本驱动的清单，开发板上另装的 Dozen 不进来；清单前加
    # dEQP-VK.info.device 一条，从 qpa 日志取它记下的设备名写一行 CTS-DEVICE，判它是 Mali。
    # CTS 产物与运行脚本的取法同 cts-vpindex；找不到时写 CTS-MISSING 一行，整片记 SKIP。
    # 没有本切片的实测：D12-ADV-RT:cts-rq 以同样的写法 4 个进程运行 1120 条，开发板实测 240～522 s；本片 17 条，
    # 取缺省的 60 秒的两倍。
    @{
      Name    = 'cts-scissor-mv'
      Seconds = 120
      Why     = 'not yet measured on the board: 17 cases run by run-deqp-vk.ps1 with 4 processes; D12-ADV-RT:cts-rq ran 1120 cases the same way in 240 to 522 s, so the deqp-vk start and the kernel log read dominate here'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$re = [regex]'^dEQP-VK\.fragment_operations\.scissor\.multi_viewport\.'
$cases = [Collections.Generic.List[string]]::new()
$cases.Add('dEQP-VK.info.device')
foreach ($f in @('vk-default\fragment-operations.txt')) {
  $path = Join-Path $pkg.FullName $f
  if (-not (Test-Path -LiteralPath $path)) { 'CTS-MISSING ' + $path; exit 3 }
  foreach ($l in [IO.File]::ReadAllLines($path)) { if ($re.IsMatch($l)) { $cases.Add($l) } }
}
'CTS-PKG ' + $pkg.FullName
'CTS-LOADER VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT
'CTS-CASES ' + ($cases.Count - 1) + ' plus dEQP-VK.info.device'
$wd = Join-Path $env:TEMP ('cts-scissor-mv-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 4 -BatchSize 5 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$dev = @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter '*.qpa' -File -ErrorAction SilentlyContinue | Select-String -Pattern 'deviceName: (.+)$' | Select-Object -First 1)
if ($dev.Count) { 'CTS-DEVICE ' + ($dev[0].Matches[0].Groups[1].Value -replace '</Text>.*$', '').Trim() } else { 'CTS-DEVICE none: no deviceName line from dEQP-VK.info.device in the qpa logs' }
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$rows
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-MISSING ')
          Text = 'the CTS artifacts are not staged under C:\cts; copy the package with deqp-vk.exe and vk-default\fragment-operations.txt there before running this slice'
          Quote = '^CTS-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'loader'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-LOADER VK_LOADER_DRIVERS_SELECT=\*panfrost\*$' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES 16 plus dEQP-VK\.info\.device$' }
        @{ Id = 'info'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.info\.device,Pass,' }
        @{ Id = 'device'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DEVICE Mali' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        @{ Id = 'pass'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.fragment_operations\.scissor\.multi_viewport\.scissor_\d+,Pass,'; Count = 16 }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
    # cts-depthclamp-mv：多视口各自深度范围不同又开着深度夹取的四条（vulkan-cts-1.4.4.2 的
    # vk-default\draw.txt：dEQP-VK.draw.{renderpass, dynamic_rendering.primary_cmd_buff}.depth_clamp.
    # {d32_sfloat, d32_sfloat_s8_uint}_clamp_four_viewports）。这四条的四个视口深度范围各不相同
    # （[0,0.5]、[0.9,1]、[0.5,1]、[0.5,0.9]），深度夹取开着，几何着色器按调用号写视口号并把顶点深度
    # 换成各自的 depthValue，判据是四个视口区域里读回的深度等于"该视口范围换算后的值"。驱动按所属
    # 视口夹时四条 Pass；把别处的范围用在这个视口上时读回的深度不对，四条 Fail。
    # 选设备与 cts-scissor-mv 相同：VK_LOADER_DRIVERS_SELECT=*panfrost* 只装本驱动的清单。
    # 驱动日志里查片元深度写不认形态的那一行：有它说明某个片元着色器的深度输出没有夹，深度按并集夹。
    # 四个视口要 multiViewport 与 geometryShader，深度格式要能作深度附件；缺能力时 CTS 自己记
    # NotSupported，本片按"没有 Fail"判，并把 NotSupported 记进 info。
    # 没有本切片的实测：5 条用例单个进程运行，deqp-vk 的启动与内核日志读取占主导，取 60 秒的两倍。
    @{
      Name    = 'cts-depthclamp-mv'
      Seconds = 120
      Why     = 'not yet measured on the board: 5 cases (four clamp_four_viewports cases plus dEQP-VK.info.device) run by run-deqp-vk.ps1 with one process; the deqp-vk start and the kernel log read dominate'
      Steps   = @(
        @{ Name = 'cts'; Session = 'service'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 900; KernelLog = $true
          Env = @{ VK_LOADER_DRIVERS_SELECT = '*panfrost*' }
          Args = @('-NoProfile', '-Command', @'
$ErrorActionPreference = 'Continue'
$clock = [Diagnostics.Stopwatch]::StartNew()
$pkg = Get-ChildItem -LiteralPath C:\cts -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'deqp-vk.exe') } | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $pkg) { 'CTS-MISSING deqp-vk.exe under C:\cts'; exit 3 }
$run = 'C:\cts\run-deqp-vk.ps1'
if (-not (Test-Path -LiteralPath $run)) { $run = Join-Path $pkg.FullName 'run-deqp-vk.ps1' }
$cases = [Collections.Generic.List[string]]::new()
$cases.Add('dEQP-VK.info.device')
foreach ($g in 'renderpass', 'dynamic_rendering.primary_cmd_buff') {
  foreach ($f in 'd32_sfloat', 'd32_sfloat_s8_uint') {
    $cases.Add('dEQP-VK.draw.' + $g + '.depth_clamp.' + $f + '_clamp_four_viewports')
  }
}
'CTS-PKG ' + $pkg.FullName
'CTS-LOADER VK_LOADER_DRIVERS_SELECT=' + $env:VK_LOADER_DRIVERS_SELECT
'CTS-CASES ' + ($cases.Count - 1) + ' plus dEQP-VK.info.device'
$wd = Join-Path $env:TEMP ('cts-depthclamp-mv-' + (Get-Date -Format yyyyMMdd-HHmmss))
New-Item -ItemType Directory -Force $wd | Out-Null
$list = Join-Path $wd 'cases.txt'
Set-Content -LiteralPath $list -Encoding ascii -Value $cases
& 'C:\Program Files\PowerShell\7\pwsh.exe' -NoProfile -File $run -PkgDir $pkg.FullName -Caselist $list -Jobs 1 -BatchSize 5 -TestTimeoutSec 180 -WorkDir (Join-Path $wd 'run') | Where-Object { $_ -match '^(status|results|RUN-DEQP-VK):' }
'RUNNER-EXIT ' + $LASTEXITCODE
$dev = @(Get-ChildItem -LiteralPath (Join-Path $wd 'run\logs') -Filter '*.qpa' -File -ErrorAction SilentlyContinue | Select-String -Pattern 'deviceName: (.+)$' | Select-Object -First 1)
if ($dev.Count) { 'CTS-DEVICE ' + ($dev[0].Matches[0].Groups[1].Value -replace '</Text>.*$', '').Trim() } else { 'CTS-DEVICE none: no deviceName line from dEQP-VK.info.device in the qpa logs' }
$logs = @(Get-ChildItem -Path (Join-Path $wd 'run\logs\*') -File -Include '*.err', '*.out' -ErrorAction SilentlyContinue)
$hits = @($logs | Select-String -SimpleMatch 'depth keeps the clamp range of all viewports')
'CTS-DRVLOG files={0} depthstore={1}' -f $logs.Count, $hits.Count
$hits | Select-Object -First 5 | ForEach-Object { 'CTS-DRVLOG-HIT ' + $_.Filename + ': ' + $_.Line }
$csv = Join-Path $wd 'run\results.csv'
$rows = @(if (Test-Path -LiteralPath $csv) { Get-Content -LiteralPath $csv | Where-Object { $_ -and -not $_.StartsWith('case,') } })
'CTS-COMPLETE ' + $(if ($rows.Count -eq $cases.Count) { 'yes' } else { 'no (' + $rows.Count + ' of ' + $cases.Count + ')' })
$rows
'CTS-ELAPSED {0}' -f [int]$clock.Elapsed.TotalSeconds
'@) }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-MISSING ')
          Text = 'the CTS artifacts are not staged under C:\cts; copy the package with deqp-vk.exe and vk-default\draw.txt there before running this slice'
          Quote = '^CTS-MISSING ' }
      )
      Checks  = @(
        @{ Id = 'loader'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-LOADER VK_LOADER_DRIVERS_SELECT=\*panfrost\*$' }
        @{ Id = 'cases'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-CASES 4 plus dEQP-VK\.info\.device$' }
        @{ Id = 'info'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.info\.device,Pass,' }
        @{ Id = 'device'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DEVICE Mali' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^RUNNER-EXIT 0$' }
        @{ Id = 'complete'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-COMPLETE yes$' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^dEQP-VK\.\S+,(Fail|Crash|Timeout|DeviceLost|InternalError|ResourceError),' }
        # 四条都 Pass：四个视口各自的深度范围都对上。能力不够时 CTS 记 NotSupported，下面的 pass 只记录。
        @{ Id = 'pass'; From = 'cts'; Kind = 'match'; Pattern = '^dEQP-VK\.draw\.\S+\.depth_clamp\.d32_sfloat(_s8_uint)?_clamp_four_viewports,Pass,'; Count = 4 }
        @{ Id = 'notsupported'; From = 'cts'; Kind = 'info'; Pattern = '^dEQP-VK\.draw\.\S+\.depth_clamp\.\S+,NotSupported,' }
        # 驱动日志读到了（至少一个 .err 或 .out），且没有一行"片元深度写不认形态"。
        @{ Id = 'drvlog.read'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DRVLOG files=[1-9]\d* ' }
        @{ Id = 'drvlog.depth'; From = 'cts'; Kind = 'absent'; Pattern = 'depth keeps the clamp range of all viewports' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
        @{ Id = 'elapsed'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-ELAPSED ' }
      )
    }
  )
}
