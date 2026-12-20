# 缓存的管线状态的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。改动到模块的对应取自同目录 README.md 的“代码位置”表。
# 按切片组织：引用写 'D12-CACH-CPSO:gts' 或 'D12-CACH-CPSO:vmd'；只核对未命中路径时写
# 'D12-CACH-CPSO:gts-miss' 或 'D12-CACH-CPSO:vmd-miss'。
# 适配器的个数不写死：探针对每个适配器写一行 D12P-ADAPTER，判据取其中厂商号是本驱动（0x50434b52）的硬件适配器，
# 按这个个数核对每个适配器一行的读数。测试的条数不写死：以探针自己的 RESULT 行为准。
# 管线库写进探针的缓存文件：同一个驱动包上第二次运行会命中第一次写下的条目，读数以装包后的第一次运行为准。
# 不设任何环境变量：D3D12 缺省打开、功能级缺省 11_0。整组离屏，不出画面。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D12-CACH-CPSO'
  Title   = 'd3d12probe -cache, graphics pipeline states with geometry, tessellation, stream output, view instancing, mesh or depth range through a pipeline library'
  Minutes = 5
  Visible = 'none'
  Slices  = @(
    # 带几何、细分或流输出的管线状态经管线库取回（cpso），与运行时着色器缓存跨进程的命中（dbt1、dbt2）。
    @{
      Name     = 'gts'
      Minutes  = 2
      Seconds  = 120
      # 开发板实测（按各步输出文件的写入时刻分步）：整片 108.2 秒。cpso 一步 41.6 秒（探针 20.9 秒、取回用户态驱动
      # 日志 10.6 秒、内核日志 10.1 秒）；dbt1 29.6 秒（探针 16.8 秒、驱动日志 7.0 秒、内核日志 5.8 秒）；dbt2 34.0 秒
      # （探针 15.3 秒、驱动日志 12.0 秒、内核日志 6.7 秒）。cpso 一步与同文件的 vmd 切片共享（Share = 'd12-cache'），
      # 同批运行只跑一次 -cache（省约 41.6 秒）；单独运行本片仍需 108.2 秒，预算取单跑实测加约一成。
      Why      = 'measured on the board: 108.2 s solo (-cache 41.6 s, -dbt -coldcache 29.6 s, -dbt 34.0 s); cpso shares d12-cache with vmd so batched runs skip the duplicate -cache (~41.6 s saved), while a solo run still takes 108.2 s'
      Switches = @()
      Steps    = @(
        # 本条切片的判据主体：-cache 存五份多段图形管线状态、序列化到内存、建新库取回并画一轮，
        # 另做一次 GetCachedBlob 加 CachedPSO。与 vmd 共用同一批里的 -cache 证据（Share = 'd12-cache'）。
        # 超时沿用改前的 230 秒（同目录 pipeline-library 的 -cache 一步）。
        @{ Name = 'cpso'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-cache')
          TimeoutSec = 230; KernelLog = $true; Share = 'd12-cache' }
        # -dbt 连续两次：第一次先清空运行时替驱动保管的着色器缓存（-coldcache），第二次命中第一次写下的条目，
        # 验证键里的深度范围两位。两次都只用第一个硬件适配器（-adapter first）：要核对的是跨进程的命中，
        # 一个适配器就够；-dbt 在全部适配器上的结论由 vmd-miss 一片核对。超时沿用改前的 230 秒。
        @{ Name = 'dbt1'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-dbt', '-coldcache', '-adapter', 'first')
          TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'dbt2'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-dbt', '-adapter', 'first')
          TimeoutSec = 230; KernelLog = $true }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'cpso'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        # 缓存计数：驱动在设备销毁时写的 K 级汇总行（docs\d3d12\cache\shader-cache\reference.md），每台有过缓存
        # 活动的设备一行。scope 一组取固定的字样 summary，只作 warm 并入 sc1 的连接键。
        # <步骤>-umd12 只含这一步写下的部分：日志按进程号追加，同号旧进程的行由运行器按步前的文件长度切掉
        # （tools\ci\lib\board-exec.ps1 的 Invoke-BoardRunStep），所以这里不按程序名或日志开头一行限定范围。
        @{ Name = 'sc1'; From = 'dbt1-umd12'
          Pattern = 'shader cache (?<scope>summary): device (?<dev>\S+) lookups=(?<lookups>\d+) hits=(?<hits>\d+) misses=(?<misses>\d+) stores=(?<stores>\d+)' }
        @{ Name = 'sc2'; From = 'dbt2-umd12'
          Pattern = 'shader cache summary: device (?<dev>\S+) lookups=(?<lookups>\d+) hits=(?<hits>\d+) misses=(?<misses>\d+) stores=(?<stores>\d+)' }
        # 第二次运行的查询数与未命中数并进第一次的那一行，供冷、热两次比较（两次都只用第一个硬件适配器，各一行）。
        @{ Name = 'warm'; From = 'dbt2-umd12'; Join = 'sc1'; On = 'scope'
          Pattern = 'shader cache (?<scope>summary): device \S+ lookups=(?<warm_lookups>\d+) hits=\d+ misses=(?<warm_misses>\d+) stores=\d+' }
      )
      # 判不出缓存命中的两种情形，整片只出一行 SKIP，切片判 INVALID：
      #   读不到缓存计数：驱动日志里没有汇总行（设备没有咨询过运行时的着色器缓存）；
      #   清不掉缓存：ShaderCacheControl 只在开发者模式下可用（ext-src\DirectX-Specs\d3d\ShaderCache.md 第 171 行），
      #   清空失败时第一次运行可能命中旧条目，冷缓存无从证明。
      SkipWhen = @(
        @{ Id = 'dbt1.counts'; From = 'dbt1-umd12'; Absent = @('shader cache summary: device \S+ lookups=\d+ hits=\d+ misses=\d+ stores=\d+')
          Text = 'no shader cache summary line in the user-mode driver log of dbt1: the device did not consult the runtime shader cache, the cache counts cannot be read' }
        @{ Id = 'dbt2.counts'; From = 'dbt2-umd12'; Absent = @('shader cache summary: device \S+ lookups=\d+ hits=\d+ misses=\d+ stores=\d+')
          Text = 'no shader cache summary line in the user-mode driver log of dbt2: the device did not consult the runtime shader cache, the cache counts cannot be read' }
        @{ Id = 'dbt1.clear'; From = 'dbt1'; Present = @('(?m)^D12P-COLDCACHE [^\n]*clear_hr=0x[89a-fA-F]')
          Text = 'ShaderCacheControl did not clear the implicit shader cache in dbt1 (see the D12P-COLDCACHE line; the call needs developer mode), so a cold first run cannot be shown' }
      )
      Checks  = @(
        # -cache：末行 RESULT 的 fail 与 exit 为 0、pass 不少于 1。
        @{ Id = 'cpso.result'; From = 'cpso'; Kind = 'probe-result' }
        # 两个新子测试：每个本驱动的硬件适配器各一行 PASS。
        @{ Id = 'cpso.lib_gts'; From = 'cpso'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST cache_lib_gts +PASS' }
        @{ Id = 'cpso.cpso_tess_so'; From = 'cpso'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST cache_cpso_tess_so +PASS' }
        # 五种形状的命中行：段组成、拓扑类型与阶段名都按实际描述写定。
        # patch_gs 与 gs_so 带流输出、没有像素段（段组成都是 0x5），so 只有顶点段。
        @{ Id = 'cpso.hit_gs'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x5, topology type 4, stages vertex\+geometry(\s|$)' }
        @{ Id = 'cpso.hit_tess'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x2, topology type 4, stages vertex\+hull\+domain\+pixel(\s|$)' }
        @{ Id = 'cpso.hit_tess_gs'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x3, topology type 4, stages vertex\+hull\+domain\+geometry\+pixel(\s|$)' }
        @{ Id = 'cpso.hit_so'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x4, topology type 3, stages vertex(\s|$)' }
        @{ Id = 'cpso.hit_gs_so'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x5, topology type 1, stages vertex\+geometry(\s|$)' }
        # 可存段的五份形状不应走 0 段条目的原因行。
        @{ Id = 'cpso.stored_by_stage'; From = 'cpso-umd12'; Kind = 'absent'
          Pattern = 'cannot be stored by stage .*view instancing 0, depth bounds with an empty pixel stage 0, mesh 0' }
        # CachedPSO 经管线库到达驱动与否只记录：段组成 0x6 是 gts_so_ds。
        @{ Id = 'cpso.cpso_hit'; From = 'cpso-umd12'; Kind = 'info'
          Pattern = 'pipeline library hit: stage composition 0x6' }
        @{ Id = 'cpso.klog'; From = 'cpso:klog'; Kind = 'klog-clean' }
        @{ Id = 'cpso.count'; From = 'cpso'; Kind = 'info'; Pattern = '^RESULT ' }
        # -dbt 连续两次：各自 fail=0。
        @{ Id = 'dbt1.result'; From = 'dbt1'; Kind = 'probe-result' }
        @{ Id = 'dbt1.klog'; From = 'dbt1:klog'; Kind = 'klog-clean' }
        @{ Id = 'dbt1.count'; From = 'dbt1'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'dbt2.result'; From = 'dbt2'; Kind = 'probe-result' }
        @{ Id = 'dbt2.klog'; From = 'dbt2:klog'; Kind = 'klog-clean' }
        @{ Id = 'dbt2.count'; From = 'dbt2'; Kind = 'info'; Pattern = '^RESULT ' }
        # 冷缓存的期望按驱动的计法推出（mesa 树 src\panfrost\d3d12\d3d12_shader_cache.c 的
        # d3d12_shader_cache_lookup_paired、d3d12_shader_cache_commit、d3d12_shader_cache_note_hits_discarded，
        # d3d12_pipeline_gfx.c 与 d3d12_pipeline.c 建管线状态时的查与存）：
        #   每次查询计一次 lookups，结果是命中、未命中或查失败三者之一；只命中一段的那一段随另一段重编，命中移到未命中；
        #   未命中的段编译后各存一次，运行时答成功或"已有同键条目"都计 stores。
        #   运行时把本进程刚存进的条目当场交回：同一次运行里先未命中、存入，再建同一管线状态就命中。清空之后的第一次
        #   运行因此不是"全部未命中"，hits 含这类先存后查的命中；另有运行时自己在建设备时建的管线状态，查询早于探针
        #   能调用 ShaderCacheControl（它要先有设备），命中的是清空前的条目。
        # 所以冷缓存判三条：未命中各存一次（misses 等于 stores，且至少一次）；两次运行建同一组管线状态（lookups 相同）；
        # 清空后的第一次比紧接着的第二次未命中多（第二次命中第一次存下的条目，没清掉时两次一样多）。
        @{ Id = 'dbt1.cold.{dev}'; ForEach = 'sc1'; Kind = 'value'; Value = '{misses}'; Equals = '{stores}'; Min = 1 }
        @{ Id = 'dbt1.same_lookups.{dev}'; ForEach = 'warm'; Kind = 'value'; Value = '{lookups}'; Equals = '{warm_lookups}' }
        @{ Id = 'dbt1.colder.{dev}'; ForEach = 'warm'; Kind = 'value'; Value = '{misses}'; Min = '{warm_misses}+1' }
        # 第二次命中第一次写下的条目：每台设备至少一次命中。
        @{ Id = 'dbt2.hit.{dev}'; ForEach = 'sc2'; Kind = 'value'; Value = '{hits}'; Min = 1 }
        # 清空缓存的两次调用的返回值与两次运行的汇总行，只记录。
        @{ Id = 'dbt1.coldcache'; From = 'dbt1'; Kind = 'info'; Pattern = '^D12P-COLDCACHE ' }
        @{ Id = 'dbt1.summary'; From = 'dbt1-umd12'; Kind = 'info'; Pattern = 'shader cache summary: ' }
        @{ Id = 'dbt2.summary'; From = 'dbt2-umd12'; Kind = 'info'; Pattern = 'shader cache summary: ' }
      )
    }
    # -gts 不经管线库，确认带几何、细分或流输出的建管线路径在未命中时不变。
    @{
      Name     = 'gts-miss'
      Minutes  = 2
      Seconds  = 75
      # 按 20261204-1847 的实测：这一步 64.6 秒（探针 42 秒，内核日志 13 MB、取回 22 秒）。
      Why      = 'measured 64.6 s for the -gts step in 20261204-1847 (42 s of probe run, 22 s to fetch a 13 MB kernel log)'
      Switches = @()
      Steps    = @(
        # 超时沿用改前的 230 秒。
        @{ Name = 'gts'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-gts')
          TimeoutSec = 230; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'gts.result'; From = 'gts'; Kind = 'probe-result' }
        @{ Id = 'gts.klog'; From = 'gts:klog'; Kind = 'klog-clean' }
        @{ Id = 'gts.count'; From = 'gts'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
    # 视图实例化、补空片元段与网格三类管线状态按段进管线库（视图实例化、网格与放大、深度范围、
    # 缓存的管线状态四个模块）。cpso 步是 -cache 全组：11 项 D12P-CACHE、cache_lib_stage_mismatch、
    # cache_lib_vinst、cache_lib_mdb 与 cache_cpso_tess_so 各一行 TEST；cache_cpso_vmesh 在带网格段的管线状态上
    # 加 CACHED_PSO，本机的 D3D12 运行时返回 E_INVALIDARG（见 testing.md 的“开发板判据”与验证记录），这一项记
    # SKIP，判据只记读数、不判 PASS。
    @{
      Name     = 'vmd'
      Minutes  = 1
      # 没有本切片的实测：按 20261204-1847 里同为 -cache 一次运行、取用户态驱动日志与内核日志的 cpso 一步 37.4 秒估计。
      Seconds  = 45
      Switches = @()
      Steps    = @(
        # 超时沿用改前的 230 秒（同一组库入口、同一次运行、离屏）；与 gts 共用 -cache 证据（Share = 'd12-cache'）。
        @{ Name = 'cpso'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-cache')
          TimeoutSec = 230; KernelLog = $true; Share = 'd12-cache' }
      )
      Extract = @(
        @{ Name = 'adapter'; From = 'cpso'; Pattern = '^D12P-ADAPTER (?<adapter>a\d+) .*ven=0x50434b52 .*software=0' }
        # 网格的两个形状（ms_tri、as_ms）在 cache_lib_mdb 里存入并载回成功的行：运行时放行带网格段的管线状态时
        # 每个适配器各两行，拒绝时（本机的运行时，写 skip=runtime_refuses_mesh_psos）没有。
        @{ Name = 'meshload'; From = 'cpso'; Min = 0
          Pattern = '^D12P-CACHE (?<adapter>a\d+) test=cache_lib_mdb shape=(?<shape>ms_tri|as_ms) store=0x00000000 load=0x00000000 ' }
      )
      Checks  = @(
        # -cache：末行 RESULT 的 fail 与 exit 为 0、pass 不少于 1。
        @{ Id = 'cpso.result'; From = 'cpso'; Kind = 'probe-result' }
        # 每个本驱动的硬件适配器各一行 PASS：视图实例化四项与网格、补空片元段三项。
        @{ Id = 'cpso.lib_vinst'; From = 'cpso'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST cache_lib_vinst +PASS' }
        @{ Id = 'cpso.lib_mdb'; From = 'cpso'; Kind = 'match'; Count = '{#adapter}'
          Pattern = '^TEST cache_lib_mdb +PASS' }
        # cache_cpso_vmesh 在本机的运行时上以 E_INVALIDARG 拒绝（网格与放大两段没有进运行时的缓存数据）；
        # 记读数，另按下面一行确认它没有记 FAIL。
        @{ Id = 'cpso.cpso_vmesh'; From = 'cpso'; Kind = 'info'; Pattern = '^TEST cache_cpso_vmesh ' }
        @{ Id = 'cpso.cpso_vmesh_no_fail'; From = 'cpso'; Kind = 'absent'
          Pattern = '^TEST cache_cpso_vmesh.*FAIL' }
        # 命中行：视图实例化与补空片元段在本驱动上应当出现，共五个。
        @{ Id = 'cpso.hit_vinst_two'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x8, topology type 3, stages vertex\+pixel with 1 variant\(s\)' }
        @{ Id = 'cpso.hit_vinst_mask'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x8, topology type 3, stages vertex\+pixel with 3 variant\(s\)' }
        @{ Id = 'cpso.hit_vinst_gs'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x9, topology type 3, stages vertex\+geometry\+pixel with [23] variant\(s\)' }
        @{ Id = 'cpso.hit_samelayer'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x8, topology type 3, stages vertex\+pixel with 2 variant\(s\)' }
        @{ Id = 'cpso.hit_dbt'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#adapter}'
          Pattern = 'pipeline library hit: stage composition 0x10, topology type 3, stages vertex\+pixel(\s|$)' }
        # 网格的命中行（段组成 0x20）按网格形状的载入结果分两支：每一行载回成功的 D12P-CACHE 对应一条命中行；
        # 运行时拒绝带网格段的管线状态时载入从未到达驱动，命中行为 0 条。
        @{ Id = 'cpso.hit_ms'; From = 'cpso-umd12'; Kind = 'match'; Count = '{#meshload}'
          Pattern = 'pipeline library hit: stage composition 0x20,' }
        # 放大加网格一条命中行的阶段名还没有开发板原文，只记录。
        @{ Id = 'cpso.hit_as_ms'; From = 'cpso-umd12'; Kind = 'info'
          Pattern = 'pipeline library hit: stage composition 0x20, topology type 0, stages amplification\+mesh\+pixel(\s|$)' }
        # 可存段的形状不应走 0 段条目的原因行。
        @{ Id = 'cpso.no_zero_stage'; From = 'cpso-umd12'; Kind = 'absent'; Pattern = 'cannot be stored by stage' }
        # 视图段的比对字段不应出现未命中行。
        @{ Id = 'cpso.no_vi_miss'; From = 'cpso-umd12'; Kind = 'absent'
          Pattern = 'not used: (view count|view instance masking|per view|layer mask|view index table|viewport table|viewport output|view layer|variant count) differs' }
        @{ Id = 'cpso.cpso_vmesh_hit'; From = 'cpso-umd12'; Kind = 'info'
          Pattern = 'pipeline library hit: stage composition 0x28' }
        @{ Id = 'cpso.hit_us'; From = 'cpso-umd12'; Kind = 'info'
          Pattern = 'pipeline library hit in [0-9]+ us' }
        @{ Id = 'cpso.klog'; From = 'cpso:klog'; Kind = 'klog-clean' }
        @{ Id = 'cpso.count'; From = 'cpso'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
    # x12、mesh、dbt 三步不经管线库：各自 fail=0，确认按段进管线库改过的建管线路径在未命中时不变。
    @{
      Name     = 'vmd-miss'
      Minutes  = 2
      # 开发板实测（按各步输出文件的写入时刻分步）：整片 72.3 秒。x12 一步 29.1 秒（探针 19.3 秒、内核日志 9.8 秒），
      # mesh 21.9 秒（16.1 秒、5.8 秒），dbt 19.6 秒（13.4 秒、6.2 秒）。三步都在全部适配器上运行、各取内核日志，
      # 不能合成一次调用；预算取实测加约一成。
      Seconds  = 80
      Why      = 'measured on the board: 72.3 s in all; -x12 29.1 s (probe 19.3 s, kernel log 9.8 s), -mesh 21.9 s (16.1/5.8 s), -dbt 19.6 s (13.4/6.2 s)'
      Switches = @()
      Steps    = @(
        # 三步的超时都沿用改前的 230 秒。
        # -x12 的视图实例化四个形状（cache_lib_vinst 落在 vmd 一片的 cpso 步；这一步核对未命中路径）。
        @{ Name = 'x12'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-x12')
          TimeoutSec = 230; KernelLog = $true }
        # -mesh 的网格与放大两项（cache_lib_mdb 的网格形状在本机的运行时上载不回，这一步确认未命中路径不变）。
        @{ Name = 'mesh'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-mesh')
          TimeoutSec = 230; KernelLog = $true }
        # -dbt 的补空片元段（cache_lib_mdb 的 dbt_occlusion 形状期望 512 个遮挡采样，取自这一步的开发板实测）。
        @{ Name = 'dbt'; Action = 'run'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-dbt')
          TimeoutSec = 230; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'x12.result'; From = 'x12'; Kind = 'probe-result' }
        @{ Id = 'x12.klog'; From = 'x12:klog'; Kind = 'klog-clean' }
        @{ Id = 'x12.count'; From = 'x12'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'mesh.result'; From = 'mesh'; Kind = 'probe-result' }
        @{ Id = 'mesh.klog'; From = 'mesh:klog'; Kind = 'klog-clean' }
        @{ Id = 'mesh.count'; From = 'mesh'; Kind = 'info'; Pattern = '^RESULT ' }
        @{ Id = 'dbt.result'; From = 'dbt'; Kind = 'probe-result' }
        @{ Id = 'dbt.klog'; From = 'dbt:klog'; Kind = 'klog-clean' }
        @{ Id = 'dbt.count'; From = 'dbt'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
