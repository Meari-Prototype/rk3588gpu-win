# 统一内存与默认资源映射的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的“开发板切片”一节。
# 切片运行 fl11probe -opt 组的两个子测试，各在自己的进程里：-only opt_caps 读能力，-only opt_map_tex 判带 CPU 访问标志的
# ROW_MAJOR 默认纹理的映射。负载画在离屏纹理上再读回比对，不建窗口，屏幕上不画任何内容。
# 不写 Switches、不重启 GPU 设备：MapOnDefaultTextures 与接口档由运行时按驱动的类型 145 与接口序号回答，从开发板的
# 当前状态读。探针进程设 RK_UMD_ALLOW=fl11probe.exe（探针说明 fl11probe 一节的写法），不设 RK_UMD_DDI 与 -fl：
# -opt 不带 -fl 时请求 11_1，开发板的缺省接口档报到 2.0（testing.md 的“已知限制”）。
# 只运行包里的原生架构：布局的判定是纯函数（UmdPolicy.h 的 TextureLayoutVerdictFor），ROW_MAJOR 的建法与映射走
# panfrost 同一份源码；三个探针架构的整组 -opt 已由 D11-OPT-VPRT 的切片 opt 各运行一次。
# fl11probe 自己的看门狗是整次运行 60 秒（-t 的缺省），到时以 4 退出；两步的 120 秒在它之外留出建设备与退出的时间。
# 用户态驱动的 mesa_log 行写在探针进程的标准错误里，步骤脚本以 2>&1 收进程序输出，判据直接读程序输出。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'D11-OPT-UMA'
  Title   = 'Unified memory and default resource mapping: MapOnDefaultTextures and the ROW_MAJOR default texture map write, sample and map read on the board'
  Minutes = 2
  Visible = 'none'
  Paths   = @(
    'mesa/tests/fl11probe/'
    'src/gallium/frontends/d3d10umd/common/UmdPolicy.h'
    'src/gallium/frontends/d3d10umd/Resource.cpp'
    'src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp'
  )
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    # map-tex：opt_map_tex 一项 PASS，末行 pass=3 fail=0 skip=0 exit=0。opt_caps 只取读数：它的 TEST 行只记录，
    # 能力字段的判据归功能等级与可选能力的模块。读数的两个值都判等于 1：
    #   MapOnDefaultTextures 由运行时在驱动报到 WDDM 2.0 之后自己置 1（README 的“职责”第三条）；
    #   UnifiedMemoryArchitecture 由类型 145 的应答推出（同一条与 design.md 的应答表）。
    # 用时按同组四个进程的 opt-only 切片在开发板实测 35.8 秒折算，每次约 9 秒。
    @{
      Name    = 'map-tex'
      Seconds = 30
      Steps   = @(
        @{ Name = 'tex'; Session = 'service'; Exe = '{pkg}\fl11probe.exe'; Args = @('-opt', '-only', 'opt_map_tex')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'caps'; Session = 'service'; Exe = '{pkg}\fl11probe.exe'; Args = @('-opt', '-only', 'opt_caps')
          Env = @{ RK_UMD_ALLOW = 'fl11probe.exe' }; TimeoutSec = 120; KernelLog = $true
          Capture = @(
            @{ Name = 'maptex'
               Pattern = '^\s+opt_caps dut D3D11_OPTIONS2 TiledResourcesTier=\d+ MapOnDefaultTextures=(?<value>\d+) ' }
            @{ Name = 'uma'
               Pattern = '^\s+opt_caps dut D3D11_OPTIONS2 TiledResourcesTier=\d+ MapOnDefaultTextures=\d+ StandardSwizzle=\d+ UnifiedMemoryArchitecture=(?<value>\d+)' }
          ) }
      )
      Checks  = @(
        @{ Id = 'tex.result'; From = 'tex'; Kind = 'probe-result' }
        # 两项框架自检 device_created、compare_selfcheck 与点名的 opt_map_tex 一项。
        @{ Id = 'tex.count'; From = 'tex'; Kind = 'match'; Pattern = '^RESULT pass=3 fail=0 skip=0 exit=0 ' }
        # 参照侧不可用时 PASS 行末段是 'dut only; ref <原因>'（fl11probe_opt.h 的 t_opt_map_tex），也算通过。
        @{ Id = 'tex.map'; From = 'tex'; Kind = 'match'
          Pattern = '^TEST opt_map_tex +PASS (ROW_MAJOR default texture map write -> sample -> map read, 1024 bytes identical|dut only; ref )' }
        @{ Id = 'tex.device'; From = 'tex'; Kind = 'absent'; Pattern = '^\s*opt_device ' }
        @{ Id = 'tex.klog'; From = 'tex:klog'; Kind = 'klog-clean' }
        @{ Id = 'maptex'; Kind = 'value'; Value = '{maptex}'; Equals = 1
          Source = 'the runtime sets D3D11_OPTIONS2.MapOnDefaultTextures=1 once the driver reports an interface of WDDM 2.0 or later (README, responsibilities)' }
        @{ Id = 'uma'; Kind = 'value'; Value = '{uma}'; Equals = 1
          Source = 'type 145 answers UMA=TRUE, which the runtime reports as D3D11_OPTIONS2.UnifiedMemoryArchitecture=1 (README, responsibilities)' }
        @{ Id = 'caps.items'; From = 'caps'; Kind = 'info'; Pattern = '^TEST opt_caps +' }
        @{ Id = 'caps.klog'; From = 'caps:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
