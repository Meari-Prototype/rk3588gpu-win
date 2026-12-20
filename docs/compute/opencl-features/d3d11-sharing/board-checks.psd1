# D3D11 互操作的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 判据按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 两个 clinterop 切片要 opencl 部分（dev 档缺省不带 OpenCL）；clinterop 不在驱动包里，经 Upload 从电脑的
# 探针产物目录传到板上，三架构都编，按板上备好的探针架构各运行一次。
# cts-d3d11 的 test_d3d11.exe 也不在驱动包里，运行前先放到板上的 C:\cts 下（见 testing.md 同一节）；
# 它开一个 256×256 的静止窗口，测试不 Present、窗口内容不绘制，不出闪烁画面。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-FEAT-D3D11'
  Title   = 'cl_khr_d3d11_sharing: shared resources, context attributes and the OpenCL CTS d3d11 group'
  Minutes = 5
  # clinterop 不开窗口，不出画面。
  Visible = 'none'
  Paths   = @(
    'mesa/tests/clinterop/'
    'src/gallium/frontends/rusticl/rusticl_d3d11.h'
    'src/gallium/frontends/rusticl/rusticl_d3d11.c'
    'src/gallium/frontends/rusticl/core/d3d11.rs'
    # 入口在应用线程上等什么、拷回这一步要不要做：三种 D3D 互操作共用的纯判定，
    # 与 core/queue.rs 的 last_event 一起决定 release 的等待顺序
    'src/gallium/frontends/rusticl/rusticl_d3d_wait.h'
    'src/gallium/frontends/rusticl/core/queue.rs'
    'src/gallium/frontends/rusticl/api/memory.rs'
    'src/gallium/frontends/rusticl/api/platform.rs'
    'src/gallium/frontends/rusticl/api/context.rs'
  )
  Slices  = @(
    # 带 CL_CONTEXT_D3D11_DEVICE_KHR 的上下文上的十三项。期望值取自 testing.md 的“每项的判据”表（`d3d11noshare` 要求不带共享标志的纹理建成、IMMUTABLE 的被拒，`d3d11subres` 要求有效子资源 15 建成 8x8 图像；`d3d11shadow` 判 GPU 影子路线 PASS，另收 `DIAG` 判读行）：
    # d3d11buf 按开发板实测记 SKIP（D3D11 一侧建不出共享缓冲），PASS rejected 表达同一件事，两者都算通过；
    # d3d11xdev 与 d3d11fmt 在环境建不出第二台设备或两张纹理时记 SKIP，也算通过；其余必须 PASS。
    # d3d11tex 另收取得与释放的三行 rusticl 日志（选路为 user sync）与反向检查的通过行。
    @{
      Name  = 'clinterop-share'
      # 开发板实测 18.2～50.3 s（12-05～12-07 九次），包 30.26.1213.442 一次 90.4 s；超时预算取 120 s。
      Seconds = 120
      Why   = 'three clinterop -loader runs, one per staged probe architecture (arm64, x64, x86): 47.6 to 50.3 s in most passing runs, 90.4 s once on 30.26.1213.442 with the same three architectures; 120 s keeps that slow run inside the budget'
      Parts = @('opencl')
      Needs = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps = @(
        @{ Name = 'share'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          Env = @{ RUSTICL_FEATURES = 'd3d11' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks = @(
        @{ Id = '{arch}.buf'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^TEST d3d11buf (PASS( rejected)?|SKIP)$' }
        @{ Id = '{arch}.tex'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11tex PASS$' }
        @{ Id = '{arch}.tex.reverse'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^\s+the create in a context without a D3D11 device was rejected with CL_INVALID_D3D11_RESOURCE_KHR$' }
        @{ Id = '{arch}.map'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11map PASS$' }
        @{ Id = '{arch}.noshare'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11noshare PASS$' }
        @{ Id = '{arch}.subres'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11subres PASS$' }
        @{ Id = '{arch}.xdev'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11xdev (PASS|SKIP)$' }
        @{ Id = '{arch}.misc'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11misc PASS$' }
        @{ Id = '{arch}.fmt'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11fmt (PASS|SKIP)$' }
        @{ Id = '{arch}.sync'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11sync PASS$' }
        @{ Id = '{arch}.sync2q'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11sync2q PASS$' }
        # GPU 影子路线（缺省已开）：d3d11shadow 要求 PASS，另记录选路行与 d3d11sync、d3d11shadow 读回不对时的判读行。
        @{ Id = '{arch}.shadow'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11shadow PASS$' }
        @{ Id = '{arch}.shadow.route'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11Texture2DKHR: route = (gpu shadow: |cpu staging: falling back from the gpu shadow: )' }
        @{ Id = '{arch}.diag'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = '^\s+DIAG d3d11(sync|shadow|waithold): ' }
        # d3d11waithold 要 PASS：D3D11 先 Wait(栅栏, 1) 再拷贝，CL 300 ms 内不发信号，拷贝要等到信号之后才完成
        # （UMD 的同步令牌入口把 Wait 交给运行时，在本设备的上下文上排 GPU 等待）。d3d11sync 的时序行与 rusticl 的
        # release 栅栏诊断行只记录（Wait 排好与 CL 排信号的时刻、完成值，与时序行同一个时钟），怎么对见 testing.md 的“每项的判据”。
        @{ Id = '{arch}.sync.timing'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = '^\s+timing d3d11sync: ' }
        @{ Id = '{arch}.waithold'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11waithold PASS$' }
        # d3d11waitlist 要 PASS：拷贝式对象（MiscFlags = 0）上 release 的等待表里那个尚未置位的用户事件要挡住
        # D3D11 的拷贝，置位之后读回是图案。判读行（wait-list-not-honoured）只记录。
        @{ Id = '{arch}.waitlist'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11waitlist PASS$' }
        @{ Id = '{arch}.release.diag'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: release fence diag: point [0-9]+: CL GPU signal queued at t=' }
        # d3d11sync 的选路两条路都算通过：只记录走的是共享栅栏还是事件查询。
        @{ Id = '{arch}.sync.path'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: clEnqueueAcquireD3D11ObjectsKHR: memory object = [0-9]+ count = 1 sync path = (shared fence|event query) result = CL_SUCCESS$' }
        # d3d11tex 的上下文声明了 CL_CONTEXT_INTEROP_USER_SYNC：选路行与取得、释放的成功行各一行。
        @{ Id = '{arch}.user.path'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: CL_CONTEXT_INTEROP_USER_SYNC is CL_TRUE, acquire and release do not sync$' }
        @{ Id = '{arch}.user.acquire'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: clEnqueueAcquireD3D11ObjectsKHR: memory object = [0-9]+ count = 1 sync path = user sync result = CL_SUCCESS$' }
        @{ Id = '{arch}.user.release'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: clEnqueueReleaseD3D11ObjectsKHR: memory object = [0-9]+ count = 1 sync path = user sync result = CL_SUCCESS$' }
        # 程序跑到收尾（写出 RESULT 行），自报的 exit 与进程退出码一致。RESULT 的计数含其它模块的项，
        # 不要求 fail 为 0：程序里另有外部内存、D3D10 与 D3D9 各组的项，归各自模块的切片判。
        @{ Id = '{arch}.ran'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'share-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # d3d11ctxinfo、d3d11ctx、d3d11args 三项在 testing.md 里按缺省与 d3d11=0 各判一次：
    # 缺省（d3d11 开）时三项 PASS（d3d11ctx 在 WARP 建不出时 SKIP 也算通过），d3d11=0 时
    # PREFER_SHARED 与 CL_CONTEXT_D3D11_DEVICE_KHR 回 CL_INVALID_VALUE、WARP 属性表回
    # CL_INVALID_PROPERTY，三项 PASS。
    # on 步把 RUSTICL_FEATURES 写成空串（缺省，并清掉板上残留），off 步写 d3d11=0。
    @{
      Name  = 'clinterop-context'
      # 开发板实测 72.6 s（30.0.1207.313，六次运行）。
      Seconds = 90
      Why   = 'six probe runs: clinterop -loader with the d3d11 feature on and then off on each of the three probe architectures, about 12 s each including the OpenCL platform load (72.6 s measured on 30.0.1207.313)'
      Parts = @('opencl')
      Needs = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps = @(
        @{ Name = 'on'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          Env = @{ RUSTICL_FEATURES = '' }; TimeoutSec = 300; KernelLog = $true }
        @{ Name = 'off'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          Env = @{ RUSTICL_FEATURES = 'd3d11=0' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks = @(
        @{ Id = 'on.{arch}.ctxinfo'; ForEach = 'arch'; From = 'on-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11ctxinfo PASS$' }
        @{ Id = 'on.{arch}.ctx'; ForEach = 'arch'; From = 'on-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11ctx (PASS|SKIP)$' }
        @{ Id = 'on.{arch}.args'; ForEach = 'arch'; From = 'on-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11args PASS$' }
        # 本切片不判 d3d11sync（归 clinterop-share）；它在这里同样跑一遍，结果只记录，
        # 便于看出偶发失败落在哪个架构（30.0.1207.1243 的 on-arm64 失败过，当时没有判也没有记录）
        @{ Id = 'on.{arch}.sync'; ForEach = 'arch'; From = 'on-{arch}'; Kind = 'info'; Pattern = '^TEST d3d11sync (PASS|FAIL|SKIP)$' }
        @{ Id = 'on.{arch}.ran'; ForEach = 'arch'; From = 'on-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = 'on.{arch}.klog'; ForEach = 'arch'; From = 'on-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = 'off.{arch}.ctxinfo'; ForEach = 'arch'; From = 'off-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11ctxinfo PASS$' }
        @{ Id = 'off.{arch}.ctx'; ForEach = 'arch'; From = 'off-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11ctx (PASS|SKIP)$' }
        @{ Id = 'off.{arch}.args'; ForEach = 'arch'; From = 'off-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11args PASS$' }
        @{ Id = 'off.{arch}.ran'; ForEach = 'arch'; From = 'off-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = 'off.{arch}.klog'; ForEach = 'arch'; From = 'off-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # OpenCL CTS 的 D3D11 共享整组：test_d3d11.exe 自己枚举 DXGI 适配器，对每个能建出 D3D11 设备的
    # 适配器运行一遍，子测试名不起筛选作用。判据取 CTS 的总结行与末行（见 docs\compute\opencl-testing\cts\reference.md）。
    # 整组逐项运行，耗时数十分钟以上 [推断]；本切片按 60 分钟估算、步骤超时留 5400 秒。
    # 这类完整一致性测试耗时较长，按需在开发板上单独运行。
    # test_d3d11.exe 开一个 256×256 的静止窗口，测试不 Present、窗口内容不绘制，全程静止、不闪烁。
    @{
      Name     = 'cts-d3d11'
      Minutes  = 60
      # 开发板实测：整组 34.1～38.1 s，五次运行中位数 35.7 s（30.0.1207.313 起）；预算取 60 s，不是原先按 [推断] 写的数十分钟。
      Seconds  = 60
      Why      = 'measured on the board: 35.7 s median of five runs (34.1, 36.3, 35.7, 34.9 and 38.1 s) for the whole cl_khr_d3d11_sharing group; the budget is 60 s'
      Visible  = 'static'
      Screen   = 'A 256x256 window with a dark, never drawn or presented client area, static for the whole run'
      Parts    = @('opencl')
      Steps    = @(
        # CTS 产物不在驱动包里：运行前先拷到板上 C:\cts 下；这里取最新的 test_d3d11.exe，找不到时写一行 MISSING。
        # OCL_ICD_FILENAMES 指向板上驱动包里的 ARM64 实体，只让加载器用本驱动；RUSTICL_FEATURES 打开共享。
        @{ Name = 'cts'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 5400; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$cts = @(Get-ChildItem -LiteralPath "C:\cts" -Recurse -Filter "test_d3d11.exe" -ErrorAction SilentlyContinue) | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $cts) { "CTS-D3D11-MISSING no test_d3d11.exe under C:\cts"; exit 3 }; $icd = "{pkg}\wddm\RusticlOpenCL_arm64.dll"; if (-not (Test-Path -LiteralPath $icd)) { "CTS-D3D11-MISSING no RusticlOpenCL_arm64.dll in the package"; exit 3 }; $env:OCL_ICD_FILENAMES = $icd; $env:RUSTICL_FEATURES = "d3d11"; "CTS-D3D11-RUN " + $cts.FullName; Set-Location -LiteralPath $cts.DirectoryName; & $cts.FullName 2>&1 | ForEach-Object { "$_" }; $code = $LASTEXITCODE; "CTS-D3D11-EXIT " + $code; exit $code') }
      )
      # 产物没拷到板上时记 SKIP，不读成失败：切片没有运行，条件不满足。
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-D3D11-MISSING ')
          Text = 'the CTS d3d11 artifacts are not staged under C:\cts; copy test_d3d11.exe there before running this slice' }
      )
      Checks   = @(
        @{ Id = 'run'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-D3D11-RUN ' }
        @{ Id = 'passed'; From = 'cts'; Kind = 'match'; Pattern = '^PASSED [0-9]+ of [0-9]+ tests\.\s*$' }
        @{ Id = 'final'; From = 'cts'; Kind = 'match'; Pattern = '^&&&& cl_khr_d3d11_sharing test PASSED\s*$' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^\*\*\*FAILED\*\*\*' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-D3D11-EXIT 0$' }
        # 选路日志只记录（零拷贝、GPU 影子、CPU 暂存与退回原因，同一理由只写第一次）：核对 RG 等格式实际走了哪条路。
        # CTS 的资源全按 MiscFlags = 0 建，缺省二维纹理走 GPU 影子（不支持 NT 共享或线性导入的格式退回 CPU 暂存），缓冲与三维走 CPU 暂存（设 RUSTICL_D3D11_GPU_SHADOW=0 可强制全走 CPU 暂存）。
        @{ Id = 'route'; From = 'cts'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11(Buffer|Texture2D|Texture3D)KHR: route = (zero copy|gpu shadow|cpu staging): ' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
      )
    }
    # clinterop-shadow：与 clinterop-share 同一个程序，进程显式设 RUSTICL_D3D11_GPU_SHADOW=1。
    # GPU 影子已恢复缺省打开，且 d3d11shadow 已升格为 clinterop-share 的判定项；保留本切片继续严判：
    # 选路行写出 gpu shadow、没有退回 CPU 暂存，d3d11shadow 与 d3d11tex、d3d11sync 都 PASS。
    @{
      Name  = 'clinterop-shadow'
      # 与 clinterop-share 同一个程序与参数，开发板实测 47.6～50.3 s；超时预算取 60 s。
      Seconds = 60
      Parts = @('opencl')
      Needs = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps = @(
        @{ Name = 'shadow'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          Env = @{ RUSTICL_FEATURES = 'd3d11'; RUSTICL_D3D11_GPU_SHADOW = '1' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks = @(
        @{ Id = '{arch}.route'; ForEach = 'arch'; From = 'shadow-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_d3d11_sharing: clCreateFromD3D11Texture2DKHR: route = gpu shadow: ' }
        @{ Id = '{arch}.fallback'; ForEach = 'arch'; From = 'shadow-{arch}'; Kind = 'absent'
          Pattern = 'route = cpu staging: falling back from the gpu shadow: ' }
        @{ Id = '{arch}.shadow'; ForEach = 'arch'; From = 'shadow-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11shadow PASS$' }
        @{ Id = '{arch}.tex'; ForEach = 'arch'; From = 'shadow-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11tex PASS$' }
        @{ Id = '{arch}.sync'; ForEach = 'arch'; From = 'shadow-{arch}'; Kind = 'match'; Pattern = '^TEST d3d11sync PASS$' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'shadow-{arch}'; Kind = 'absent'; Pattern = '^TEST d3d11\S+ FAIL' }
        @{ Id = '{arch}.diag'; ForEach = 'arch'; From = 'shadow-{arch}'; Kind = 'info'; Pattern = '^\s+DIAG d3d11(sync|shadow|waithold): ' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'shadow-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
