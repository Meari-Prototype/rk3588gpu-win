# OpenGL 共享的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 按切片组织：引用写 'CMP-FEAT-GLSH:clinterop-gl'。
# clinterop 不在驱动包里，经 Upload 从电脑的探针产物目录传到板上。clinterop 没有只跑一组的参数（main 只认
# -icd、-loader 与 -help），一次运行全部各组；本切片只判 GL 五项，其余各组归各自模块的切片判。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-FEAT-GLSH'
  Title   = 'cl_khr_gl_sharing: the clinterop GL items on the OpenGL library of the driver package'
  Minutes = 1
  # GL 上下文建在 1x1、WS_POPUP 的隐藏窗口上，从不 ShowWindow，也不 SwapBuffers；不出画面。
  Visible = 'none'
  # 路径相对各自的仓库：mesa 的 tests 目录在本仓库，src 在 mesa 树。照 README.md 的“代码位置”表列全。
  Paths   = @(
    'mesa/tests/clinterop/'
    'src/gallium/frontends/rusticl/rusticl_wgl.h'
    'src/gallium/frontends/rusticl/rusticl_wgl.c'
    'src/gallium/frontends/rusticl/core/gl.rs'
    'src/gallium/frontends/rusticl/core/memory.rs'
    'src/gallium/frontends/rusticl/core/context.rs'
    'src/gallium/frontends/rusticl/api/memory.rs'
    'src/gallium/frontends/rusticl/mesa/pipe/screen.rs'
    'src/gallium/frontends/rusticl/api/context.rs'
    'src/gallium/frontends/rusticl/core/device.rs'
    'src/gallium/frontends/rusticl/core/platform.rs'
  )
  Slices  = @(
    # 带 CL_GL_CONTEXT_KHR 与 CL_WGL_HDC_KHR 的上下文上的五项。期望值取自 testing.md 的“每项的判据”表：
    # glctx、glbuf、gltex、glsync 必须 PASS，glreject 记 PASS rejected（两种拒绝都成立）。另收开关打开的一行与
    # design.md“取得与释放”的两种成功行（glbuf、gltex、glsync 各取得、释放一次）。
    @{
      Name    = 'clinterop-gl'
      # 预算未实测：CMP-FEAT-D3D11:clinterop-share 在开发板上三个架构各跑一次 clinterop 共 27.7 秒（2026-12-07），
      # 本片只跑 arm64 一次，另加拷两个 GL DLL 与 zink 建 Vulkan 设备，取缺省的 60 秒。
      Seconds = 60
      Parts   = @('opencl')
      Needs   = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps   = @(
        # 本项目的 OpenGL 库要程序目录里放驱动包 vulkan\ 下的 opengl32.dll 与 libgallium_wgl.dll 才装载
        # （docs\opengl\loading\app-local）；不放时装载系统的 opengl32，经 ICD 注册能否用上 GPU 未在开发板上验证，
        # 取不到 wglMesaGLInteropQueryDeviceInfo，GL 一组整组跳过。glprobe -glexport 同样在 vulkan\ 里运行。
        # 包里这两个 DLL 只有 ARM64 版，所以只跑 arm64。程序与两个 DLL 拷进 {stage}\arm64-gl\ 再运行，不往
        # {stage}\arm64\ 放 opengl32.dll：同批别的切片也从那里运行探针。包里缺 DLL 时写一行 GLSH-MISSING。
        # 不设 RUSTICL_FEATURES：cl_khr_gl_sharing 在 Windows 上缺省报出（见 README.md 的“开关”）。
        # 这一片判的就是缺省行为；关掉的写法（gl=0）另在 testing.md 的命令里验。
        @{ Name = 'gl'; Session = 'service'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/clinterop.exe'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$src = "{stage}\{arch}\clinterop.exe"; $gl = "{pkg}\vulkan"; $miss = @("opengl32.dll", "libgallium_wgl.dll" | Where-Object { -not (Test-Path -LiteralPath "$gl\$_") }); if ($miss.Count) { "GLSH-MISSING no " + ($miss -join ", ") + " in $gl"; exit 3 }; $dir = "{stage}\{arch}-gl"; New-Item -ItemType Directory -Force -Path $dir -ErrorAction Stop | Out-Null; Copy-Item -LiteralPath $src, "$gl\opengl32.dll", "$gl\libgallium_wgl.dll" -Destination $dir -Force -ErrorAction Stop; "GLSH-RUN $dir\clinterop.exe -loader with opengl32.dll and libgallium_wgl.dll from $gl"; & "$dir\clinterop.exe" -loader 2>&1 | ForEach-Object { "$_" }; exit $LASTEXITCODE') }
      )
      # 两种情形整片记 SKIP，不读成本模块的失败（testing.md“开发板判据”一节的跳过条件）：包里没有 GL 的两个 DLL；
      # OpenGL 一侧在隐藏窗口上建不出带 GL 3.0 入口的 WGL 上下文（glctx 写 FAIL step=WGL setup，其余四项 SKIP），
      # 归 GL-LOAD-LOCAL 与 GL-ZINK。设备不报扩展、入口取不到、带 GL 属性的上下文建不出是本模块的缺陷，照判 FAIL。
      SkipWhen = @(
        @{ Id = 'missing'; From = 'gl-arm64'; Present = @('(?m)^GLSH-MISSING ')
          Text = 'the driver package has no opengl32.dll or libgallium_wgl.dll in its vulkan directory, so clinterop cannot load the OpenGL library of this project'
          Quote = '^GLSH-MISSING ' }
        @{ Id = 'nogl'; From = 'gl-arm64'; Present = @('(?m)^\s+FAIL step=WGL setup object=hidden 1x1 window ')
          Text = 'the OpenGL library of the package made no WGL context with the GL 3.0 entries on the hidden window (GL-LOAD-LOCAL, GL-ZINK), so the GL sharing items did not run'
          Quote = '^\s+FAIL step=WGL setup ' }
      )
      Checks  = @(
        @{ Id = '{arch}.staged'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'info'; Pattern = '^GLSH-RUN ' }
        # 这一步不设 RUSTICL_FEATURES：扩展按缺省报出（core/platform.rs 的 features.gl 在 Windows 上
        # 缺省为真）。缺省时不写开关行，所以这里判“关掉”那一行不出现；TEST glctx PASS 同时说明扩展报出来了。
        @{ Id = '{arch}.switch'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'absent'
          Pattern = 'cl_khr_gl_sharing is turned off' }
        # 只记录 GL 的版本与渲染器：渲染器是 zink 说明装载的是包里的 OpenGL 库。
        @{ Id = '{arch}.wgl'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'info'; Pattern = '^\s+WGL context on a hidden 1x1 window: ' }
        @{ Id = '{arch}.ctx'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glctx PASS$' }
        @{ Id = '{arch}.buf'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glbuf PASS$' }
        @{ Id = '{arch}.tex'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST gltex PASS$' }
        @{ Id = '{arch}.sync'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glsync PASS$' }
        # GL 一侧建不出 2 级 mip 的二维数组纹理时 glreject 记 SKIP，只这一项不判；多重采样渲染缓冲建不出时程序
        # 自己不判那一小步，TEST 行仍是 PASS rejected。
        @{ Id = '{arch}.reject'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glreject PASS rejected$'
          SkipWhen = @{ From = 'gl-arm64'; Present = @('(?m)^\s+skip: the GL side could not create a multi-level 2D array texture$')
            Text = 'the OpenGL side could not create the 2D array texture with two mip levels that glreject imports, so that item was not judged'
            Quote = '^\s+NOTE step=glTexImage3D ' } }
        # 取得与释放：glbuf、gltex、glsync 各一次、每次一个对象。上下文在应用线程上保持当前，取得要等到 GLsync，
        # 写 sync path = gl sync；写 none 说明没有等 GL 一侧做完，glsync 读对了也只是碰巧。
        @{ Id = '{arch}.acquire'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Min = 3
          Pattern = '^rusticl: cl_khr_gl_sharing: clEnqueueAcquireGLObjects: memory object = [0-9]+ count = 1 sync path = gl sync result = CL_SUCCESS$' }
        @{ Id = '{arch}.release'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Min = 3
          Pattern = '^rusticl: cl_khr_gl_sharing: clEnqueueReleaseGLObjects: memory object = [0-9]+ count = 1 sync path = none result = CL_SUCCESS$' }
        # 诊断，只记录（glsync 曾读到全 0）。zink 两行都只写第一次：flush_resource 把挂起的清除落进
        # 批次，GLsync 才盖得住 glsync 不 glFinish 的那次清除；导出换后备对象时等复制上下文做完再交句柄
        # （wait_copy=1），OpenCL 只等 GLsync，看不到复制。glsync 仍 FAIL 时据这两行分辨卡在 GL 一侧还是导入一侧。
        @{ Id = '{arch}.clears'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'info'; Pattern = '^MESA: info: zink: flush_resource: res=' }
        @{ Id = '{arch}.rebind'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'info'; Pattern = '^MESA: info: zink: win32 export rebind: ' }
        # 程序跑到收尾（写出 RESULT 行），自报的 exit 与进程退出码一致（包装脚本以 clinterop 的退出码退出）。RESULT 的
        # 计数含外部内存、D3D11、D3D10 与 D3D9 各组的项，不要求 fail=0、exit=0：那些项归各自模块的切片判。
        @{ Id = '{arch}.ran'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'gl-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # clinterop-gl-sys：同样的五项，程序目录里不放本项目的 opengl32.dll 与 libgallium_wgl.dll，由系统的 opengl32.dll 经
    # ICD 注册（GPU 适配器软件键的 OpenGLDriverName，docs\opengl\loading\system-icd）装载驱动包的 OpenGL 库。系统 opengl32
    # 按窗口 HDC 所属的适配器选 ICD，会话 0 没有本 GPU 的桌面，只能到 GDI Generic；因此这一片在控制台会话（会话 1）运行。
    # 窗口仍是 1x1、WS_POPUP 的隐藏窗口，从不 ShowWindow、不 SwapBuffers，不出画面。期望值同 clinterop-gl（testing.md 的
    # “每项的判据”表与 design.md“取得与释放”两行），另判 GL 渲染器是 zink：系统 opengl32 退到 GDI Generic 时渲染器不是 zink，
    # 也取不到 wglMesaGLInteropQueryDeviceInfo，这正是本片要判的路径，照判 FAIL，不记 SKIP。
    # 程序拷进 {stage}\{arch}-glsys\ 再运行：先删掉这个目录，免得目录里留着别的切片拷进来的 GL 库。
    # 包里两个 GL 库只有 ARM64 版、x64 与 x86 的系统 opengl32 读另一套注册值（docs\opengl\loading\x86），所以只跑 arm64。
    @{
      Name    = 'clinterop-gl-sys'
      # 预算未实测：同模块 clinterop-gl 估 60 秒，本片另经会话代理转进会话 1，取 90 秒。
      Seconds = 90
      Why     = 'Not measured on the board yet: clinterop-gl is estimated at 60 s for one arm64 clinterop run with zink creating its Vulkan device; this slice runs the same program once in session 1 through the session agent, budget 90 s.'
      Parts   = @('opencl')
      Needs   = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps   = @(
        @{ Name = 'gl'; Session = 'console'; PerArch = $true; Arches = @('arm64')
          Upload = '{arch}/clinterop.exe'; Exe = 'C:\Program Files\PowerShell\7\pwsh.exe'
          Env = @{ RUSTICL_FEATURES = 'gl' }; TimeoutSec = 300; KernelLog = $true
          Args = @('-NoProfile', '-Command',
            '$dir = "{stage}\{arch}-glsys"; Remove-Item -LiteralPath $dir -Recurse -Force -ErrorAction SilentlyContinue; New-Item -ItemType Directory -Force -Path $dir -ErrorAction Stop | Out-Null; Copy-Item -LiteralPath "{stage}\{arch}\clinterop.exe" -Destination $dir -Force -ErrorAction Stop; $local = @(Get-ChildItem -LiteralPath $dir -Filter "*.dll" -ErrorAction SilentlyContinue); "GLSH-SYS-RUN $dir\clinterop.exe -loader with the system opengl32.dll; DLLs in the program directory: " + $local.Count; & "$dir\clinterop.exe" -loader 2>&1 | ForEach-Object { "$_" }; exit $LASTEXITCODE') }
      )
      Checks  = @(
        @{ Id = '{arch}.staged'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^GLSH-SYS-RUN .* DLLs in the program directory: 0$' }
        @{ Id = '{arch}.switch'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'
          Pattern = '^rusticl: RUSTICL_FEATURES=gl: cl_khr_gl_sharing is enabled, devices with a UUID report it and create contexts through the WGL interop entries$' }
        # 系统 opengl32 经 ICD 注册装载的是包里的 OpenGL 库：渲染器是 zink。
        @{ Id = '{arch}.renderer'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'
          Pattern = '^\s+WGL context on a hidden 1x1 window: GL_VERSION="[^"]*" GL_RENDERER="[^"]*zink' }
        @{ Id = '{arch}.ctx'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glctx PASS$' }
        @{ Id = '{arch}.buf'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glbuf PASS$' }
        @{ Id = '{arch}.tex'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST gltex PASS$' }
        @{ Id = '{arch}.sync'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glsync PASS$' }
        @{ Id = '{arch}.reject'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Pattern = '^TEST glreject PASS rejected$'
          SkipWhen = @{ From = 'gl-arm64'; Present = @('(?m)^\s+skip: the GL side could not create a multi-level 2D array texture$')
            Text = 'the OpenGL side could not create the 2D array texture with two mip levels that glreject imports, so that item was not judged'
            Quote = '^\s+NOTE step=glTexImage3D ' } }
        @{ Id = '{arch}.acquire'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Min = 3
          Pattern = '^rusticl: cl_khr_gl_sharing: clEnqueueAcquireGLObjects: memory object = [0-9]+ count = 1 sync path = gl sync result = CL_SUCCESS$' }
        @{ Id = '{arch}.release'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'; Min = 3
          Pattern = '^rusticl: cl_khr_gl_sharing: clEnqueueReleaseGLObjects: memory object = [0-9]+ count = 1 sync path = none result = CL_SUCCESS$' }
        @{ Id = '{arch}.ran'; ForEach = 'arch'; From = 'gl-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'gl-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
