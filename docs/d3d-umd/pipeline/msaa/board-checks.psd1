# 多重采样的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明写在同目录 testing.md 的“开发板测试”一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 只运行 d3d11probe -fl101 -ms16：在 FL 10_1 设备上建离屏目标、画完读回比对，不建窗口，屏幕上不画任何内容。
# 4x 的 12 项与 testing.md 第 1 步相同；-ms16 另加两项 16x：fl101_sampleinfo16（Texture2DMS 的采样数与 D3D 标准 16x
# 位置）与 fl101_raster_ms16（16x 渲染目标上取光栅化器的采样数与位置，再解析到单采样目标逐像素比对）。两项先打印
# R8G8B8A8_UNORM 在 16x 下的档数，0 档判 FAIL（前端按公式报 16x 可用，见 design.md 的“已知限制”）。
# 期望的 16 个位置取 D3D11_STANDARD_MULTISAMPLE_PATTERN，与 panfrost 的 D3D 16x 栅格同表；电脑上 x64 版
# -fl101 -ms16 -warp 实测 RESULT pass=14 fail=0。
@{
  Schema  = 2
  Module  = 'D3D-PIPE-MSAA'
  Title   = 'Multisampling on the FL 10_1 device: the 4x items of d3d11probe -fl101 plus 16x sample info and a 16x resolve'
  Minutes = 2
  Visible = 'none'
  Paths   = @(
    'mesa/tests/d3d11probe/'
    'src/gallium/frontends/d3d10umd/Resource.cpp'
    'src/gallium/frontends/d3d10umd/Rasterizer.cpp'
    'src/gallium/frontends/d3d10umd/Device.cpp'
  )
  Slices  = @(
    # 一步：ARM64 包里的 d3d11probe（采样样式与解析在 GPU 上，与进程架构无关，只运行一个架构）。
    @{
      Name    = 'fl101-ms16'
      Seconds = 60
      Steps   = @(
        @{ Name = 'fl101'; Session = 'service'; Exe = '{pkg}\d3d11probe.exe'; Args = @('-fl101', '-ms16', '-t', '60000'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        @{ Id = 'result'; From = 'fl101'; Kind = 'probe-result' }
        # 12 项 4x 加 2 项 16x，全部 PASS；任何一项 SKIP 都说明没有判到，同样不通过。
        @{ Id = 'count'; From = 'fl101'; Kind = 'match'; Pattern = '^RESULT pass=14 fail=0 exit=0 ' }
        @{ Id = 'allpass'; From = 'fl101'; Kind = 'absent'; Pattern = '^TEST \S+\s+(FAIL|SKIP)' }
        @{ Id = 'sampleinfo16'; From = 'fl101'; Kind = 'match'; Pattern = '^TEST fl101_sampleinfo16 +PASS' }
        @{ Id = 'raster16'; From = 'fl101'; Kind = 'match'; Pattern = '^TEST fl101_raster_ms16 +PASS' }
        @{ Id = 'positions16'; From = 'fl101'; Kind = 'match'; Pattern = 'FL101 raster_ms: rasterizer count 16 \+ standard positions, resolved' }
        # 16x 的档数与 4x、8x 的能力行只记录。
        @{ Id = 'levels'; From = 'fl101'; Kind = 'info'; Pattern = '(16x MSAA levels|FL101-MSAA R8G8B8A8_UNORM )' }
        @{ Id = 'klog'; From = 'fl101:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
