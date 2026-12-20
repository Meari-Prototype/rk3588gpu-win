# D3D10 共享与 D3D9 媒体表面的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 判据按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# 两个 clinterop 切片要 opencl 部分（dev 档缺省不带 OpenCL）；clinterop 不在驱动包里，经 Upload 从电脑的
# 探针产物目录传到板上，三架构都编，按板上备好的探针架构各运行一次。
# 两个扩展在 Windows 上缺省报出（见 ../../opencl-features/README.md 的“开关”），步骤里不设 RUSTICL_FEATURES：
# 这一批判据要的是缺省行为。验证关闭写法另在 testing.md 的命令里写 d3d10=0 与 d3d9=0。
# cts-d3d10 与 cts-dx9 的产物也不在驱动包里，运行前先放到板上的 C:\cts 下（见 testing.md 同一节）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-FEAT-DX9'
  Title   = 'cl_khr_d3d10_sharing and cl_khr_dx9_media_sharing: shared resources, the copy path for the rest, and the two OpenCL CTS groups'
  Minutes = 6
  # clinterop 不开窗口；test_d3d10.exe 开一个静止窗口，测试不 Present、内容不绘制。
  Visible = 'none'
  Paths   = @(
    'mesa/tests/clinterop/'
    'src/gallium/frontends/rusticl/rusticl_d3d10.h'
    'src/gallium/frontends/rusticl/rusticl_d3d10.c'
    'src/gallium/frontends/rusticl/core/d3d10.rs'
    'src/gallium/frontends/rusticl/rusticl_dx9.h'
    'src/gallium/frontends/rusticl/rusticl_dx9.c'
    'src/gallium/frontends/rusticl/core/dx9.rs'
    'src/gallium/frontends/rusticl/rusticl_d3d_wait.h'
    'src/gallium/frontends/rusticl/core/d3d_share.rs'
    'src/gallium/frontends/rusticl/api/memory.rs'
    'src/gallium/frontends/rusticl/core/platform.rs'
    'src/gallium/frontends/rusticl/rusticl_sharing_defaults.h'
  )
  Slices  = @(
    # 带 CL_CONTEXT_D3D10_DEVICE_KHR 的上下文上的五项。期望值取自 testing.md 的“每项的判据”表，
    # 五项都记 PASS：d3d10noshare 判拷贝式路径（不带共享标志的纹理与缓冲取得、内核写、释放、
    # 读回比对）与规范要求拒的几种（IMMUTABLE 的二维与三维纹理、多重采样、同一子资源建第二次、
    # 另一台设备建的纹理，都回 CL_INVALID_D3D10_RESOURCE_KHR）。
    # d3d10tex 另收取得与释放的两行 rusticl 日志（选路为 event query）与选路行。
    @{
      Name  = 'clinterop-d3d10'
      # 与 CMP-FEAT-D3D11:clinterop-share 同量级（三个架构各跑一次 clinterop 共 27.7 秒），
      # 本片只判 D3D10 与 D3D9 两组，取缺省的 60 秒。
      Seconds = 60
      Parts = @('opencl')
      Needs = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps = @(
        @{ Name = 'share'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          TimeoutSec = 300; KernelLog = $true }
      )
      Checks = @(
        @{ Id = '{arch}.dev'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d10dev PASS$' }
        @{ Id = '{arch}.ctx'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d10ctx PASS$' }
        @{ Id = '{arch}.tex'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d10tex PASS$' }
        @{ Id = '{arch}.args'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d10args PASS$' }
        # 拷贝式路径与规范要求拒的几种：整项 PASS，行尾写 copy path and rejects。
        @{ Id = '{arch}.noshare'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST d3d10noshare PASS( \S.*)?$' }
        # 建不出某种资源时的那一行（那一小步不判），只记录。
        @{ Id = '{arch}.noshare.why'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = '^\s+NOTE step=(CreateTexture2D|CreateBuffer|CreateTexture3D|CreateKernel|D3D10CreateDevice1) ' }
        # 选路行：二维共享纹理走零拷贝，缓冲与三维纹理走 CPU 暂存。同一理由只写第一次。
        @{ Id = '{arch}.route'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_d3d10_sharing: clCreateFromD3D10(Buffer|Texture2D|Texture3D)KHR: route = (zero copy|cpu staging): ' }
        @{ Id = '{arch}.acquire'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_d3d10_sharing: clEnqueueAcquireD3D10ObjectsKHR: memory object = [0-9]+ count = 1 sync path = event query result = CL_SUCCESS$' }
        @{ Id = '{arch}.release'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_d3d10_sharing: clEnqueueReleaseD3D10ObjectsKHR: memory object = [0-9]+ count = 1 sync path = event query result = CL_SUCCESS$' }
        # 程序跑到收尾（写出 RESULT 行），自报的 exit 与进程退出码一致。RESULT 的计数含其它模块的项，
        # 不要求 fail 为 0：程序里另有外部内存、D3D11 与 GL 各组的项，归各自模块的切片判。
        @{ Id = '{arch}.ran'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'share-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # D3D9Ex 媒体表面的四项。dx9dev、dx9rgb 必须 PASS；dx9nv12 在 NV12 离屏表面建不出时 SKIP 也算通过
    # （testing.md 的跳过条件）；dx9noshare 只记录。
    # 这一步要在控制台会话（会话 1）里运行：D3D9Ex 的设备要在接了显示器的会话里建，服务会话（会话 0）
    # 里 Direct3DCreate9Ex 回 D3DERR_NOTAVAILABLE（0x8876086a），四项全部 SKIP。转会话由运行器做，
    # 与 D3D9 各探针切片同一条路。
    @{
      Name  = 'clinterop-dx9'
      # 与 clinterop-d3d10 同一次运行的耗时量级，取缺省的 60 秒。
      Seconds = 60
      Parts = @('opencl')
      Needs = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps = @(
        @{ Name = 'share'; Session = 'console'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          TimeoutSec = 300; KernelLog = $true }
      )
      Checks = @(
        @{ Id = '{arch}.dev'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST dx9dev PASS$' }
        @{ Id = '{arch}.rgb'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST dx9rgb PASS$' }
        @{ Id = '{arch}.nv12'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'; Pattern = '^TEST dx9nv12 (PASS|SKIP)$' }
        @{ Id = '{arch}.noshare'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'; Pattern = '^TEST dx9noshare (PASS( [a-z]+)?|FAIL)$' }
        # 选路行：带共享句柄的 DEFAULT 池表面走零拷贝，其余可读回的表面走 CPU 暂存。
        @{ Id = '{arch}.route'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_dx9_media_sharing: clCreateFromDX9MediaSurfaceKHR: route = (zero copy|cpu staging): ' }
        @{ Id = '{arch}.acquire'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_dx9_media_sharing: clEnqueueAcquireDX9MediaSurfacesKHR: memory object = [0-9]+ count = 1 sync path = event query result = CL_SUCCESS$' }
        @{ Id = '{arch}.release'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^rusticl: cl_khr_dx9_media_sharing: clEnqueueReleaseDX9MediaSurfacesKHR: memory object = [0-9]+ count = 1 sync path = event query result = CL_SUCCESS$' }
        @{ Id = '{arch}.ran'; ForEach = 'arch'; From = 'share-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'share-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # OpenCL CTS 的 D3D10 共享整组：test_d3d10.exe 自己枚举 DXGI 适配器，对每个能建出 D3D10 设备的
    # 适配器运行一遍，子测试名不起筛选作用。判据取 CTS 的总结行与末行（见 docs\compute\opencl-testing\cts\reference.md）。
    # 本项目的 CTS 构建脚本给 -DD3D10_IS_SUPPORTED=OFF（只做 D3D11 与 D3D12），所以产物要另编一份；
    # 找不到时记 SKIP，不读成失败。
    @{
      Name     = 'cts-d3d10'
      # 预算未实测：D3D11 整组在开发板上是 34.1～38.1 秒（见 CMP-FEAT-D3D11:cts-d3d11），
      # D3D10 一组项数相近，取 60 秒。
      Seconds  = 60
      Why      = 'Not measured on the board yet: the cl_khr_d3d11_sharing group takes 34 to 38 s there, and the d3d10 group has about as many items; budget 60 s'
      Visible  = 'static'
      Screen   = 'A 256x256 window with a dark, never drawn or presented client area, static for the whole run'
      Parts    = @('opencl')
      Steps    = @(
        # CTS 产物不在驱动包里：运行前先拷到板上 C:\cts 下；这里取最新的 test_d3d10.exe，找不到时写一行 MISSING。
        # OCL_ICD_FILENAMES 指向板上驱动包里的 ARM64 实体，只让加载器用本驱动；不设 RUSTICL_FEATURES，
        # 缺省报出 cl_khr_d3d10_sharing。
        @{ Name = 'cts'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$cts = @(Get-ChildItem -LiteralPath "C:\cts" -Recurse -Filter "test_d3d10.exe" -ErrorAction SilentlyContinue) | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $cts) { "CTS-D3D10-MISSING no test_d3d10.exe under C:\cts"; exit 3 }; $icd = "{pkg}\wddm\RusticlOpenCL_arm64.dll"; if (-not (Test-Path -LiteralPath $icd)) { "CTS-D3D10-MISSING no RusticlOpenCL_arm64.dll in the package"; exit 3 }; $env:OCL_ICD_FILENAMES = $icd; Remove-Item Env:\RUSTICL_FEATURES -ErrorAction SilentlyContinue; "CTS-D3D10-RUN " + $cts.FullName; Set-Location -LiteralPath $cts.DirectoryName; & $cts.FullName 2>&1 | ForEach-Object { "$_" }; $code = $LASTEXITCODE; "CTS-D3D10-EXIT " + $code; exit $code') }
      )
      # 产物没拷到板上时记 SKIP，不读成失败：切片没有运行，条件不满足。
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-D3D10-MISSING ')
          Text = 'the CTS d3d10 artifacts are not staged under C:\cts; the CTS build of this project sets D3D10_IS_SUPPORTED=OFF, so test_d3d10.exe has to be built separately and copied there before running this slice'
          Quote = '^CTS-D3D10-MISSING ' }
      )
      Checks   = @(
        @{ Id = 'run'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-D3D10-RUN ' }
        @{ Id = 'passed'; From = 'cts'; Kind = 'match'; Pattern = '^PASSED [0-9]+ of [0-9]+ tests\.\s*$' }
        @{ Id = 'final'; From = 'cts'; Kind = 'info'; Pattern = '^&&&& cl_khr_d3d10_sharing test PASSED\s*$' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^\*\*\*FAILED\*\*\*' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-D3D10-EXIT 0$' }
        # 选路日志只记录（零拷贝与 CPU 暂存，同一理由只写第一次）：CTS 的资源全按 MiscFlags = 0 建，
        # 二维、缓冲与三维都走 CPU 暂存。
        @{ Id = 'route'; From = 'cts'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_d3d10_sharing: clCreateFromD3D10(Buffer|Texture2D|Texture3D)KHR: route = (zero copy|cpu staging): ' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
      )
    }
    # OpenCL CTS 的 DX9 媒体共享整组：extensions\cl_khr_dx9_media_sharing\test_cl_khr_dx9_media_sharing.exe。
    # 这一组不受 D3D 开关控制，缺省构建就有（见 cts 的 reference.md）。
    @{
      Name     = 'cts-dx9'
      # 预算未实测：与 cts-d3d10 同一量级，取 60 秒。
      Seconds  = 60
      Why      = 'Not measured on the board yet: the dx9 media sharing group has about as many items as the d3d11 group, which takes 34 to 38 s there; budget 60 s'
      Parts    = @('opencl')
      Steps    = @(
        # 与 clinterop-dx9 同一理由：D3D9Ex 要在控制台会话里建，服务会话里建不出、整组会失败。
        @{ Name = 'cts'; Session = 'console'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'; TimeoutSec = 3600; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$cts = @(Get-ChildItem -LiteralPath "C:\cts" -Recurse -Filter "test_cl_khr_dx9_media_sharing.exe" -ErrorAction SilentlyContinue) | Sort-Object LastWriteTime -Descending | Select-Object -First 1; if (-not $cts) { "CTS-DX9-MISSING no test_cl_khr_dx9_media_sharing.exe under C:\cts"; exit 3 }; $icd = "{pkg}\wddm\RusticlOpenCL_arm64.dll"; if (-not (Test-Path -LiteralPath $icd)) { "CTS-DX9-MISSING no RusticlOpenCL_arm64.dll in the package"; exit 3 }; $env:OCL_ICD_FILENAMES = $icd; Remove-Item Env:\RUSTICL_FEATURES -ErrorAction SilentlyContinue; "CTS-DX9-RUN " + $cts.FullName; Set-Location -LiteralPath $cts.DirectoryName; & $cts.FullName 2>&1 | ForEach-Object { "$_" }; $code = $LASTEXITCODE; "CTS-DX9-EXIT " + $code; exit $code') }
      )
      SkipWhen = @(
        @{ Id = 'missing'; From = 'cts'; Present = @('(?m)^CTS-DX9-MISSING ')
          Text = 'the CTS dx9 artifacts are not staged under C:\cts; copy test_cl_khr_dx9_media_sharing.exe there before running this slice'
          Quote = '^CTS-DX9-MISSING ' }
      )
      Checks   = @(
        @{ Id = 'run'; From = 'cts'; Kind = 'info'; Pattern = '^CTS-DX9-RUN ' }
        @{ Id = 'passed'; From = 'cts'; Kind = 'match'; Pattern = '^PASSED [0-9]+ of [0-9]+ tests\.\s*$' }
        # 末行按 harness 的写法记录，不判：这一组的末行在不同 CTS 版本里写法不同。
        @{ Id = 'final'; From = 'cts'; Kind = 'info'; Pattern = '^&&&& cl_khr_dx9_media_sharing test ' }
        @{ Id = 'nofail'; From = 'cts'; Kind = 'absent'; Pattern = '^\*\*\*FAILED\*\*\*' }
        @{ Id = 'exit'; From = 'cts'; Kind = 'match'; Pattern = '^CTS-DX9-EXIT 0$' }
        @{ Id = 'route'; From = 'cts'; Kind = 'info'
          Pattern = '^rusticl: cl_khr_dx9_media_sharing: clCreateFromDX9MediaSurfaceKHR: route = (zero copy|cpu staging): ' }
        @{ Id = 'klog'; From = 'cts:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
