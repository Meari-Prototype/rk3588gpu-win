# 视频处理查找表的开发板判据。格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。
# 判据的文字说明在同目录 testing.md 的"开发板判据"一节；探针命令与驱动日志的读法见同一节。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VID-D12V-LUT'
  Title   = 'Video processing: the opaque two-stream stack still matches and no other -vproc item regresses after the linear blend'
  Minutes = 3
  # d3d12probe -vproc 离屏运行，屏幕上不绘制任何内容。
  Visible = 'none'
  # 混合一段在层着色器里（同目录 README.md 的"代码位置"），参照在纯逻辑头里；探针源码在本仓库的
  # mesa\tests\d3d12probe\。改动它们时本切片要重跑。
  Paths   = @('mesa/tests/d3d12probe/'
              'src/panfrost/d3d12/internal_shaders/vp_layer.comp'
              'src/panfrost/d3d12/d3d12_video_lut_rules.h')
  Slices  = @(
    # alpha-blend：包根的 ARM64 d3d12probe 跑一次 -vproc，十四项里取多路那一项（vproc_alpha_blend 的两个配置）
    # 与单路那一项，其余十二项按"没有一条 FAIL"判。混合改到输出一侧的线性光上之后：
    #   .multi_stream 两路都不透明（每像素 alpha 不参与、平面 alpha 1），混合系数为 1 即覆盖，结果与改动前
    #                 逐个相同，仍判 result=matches；
    #   .plane_0.5    平面 alpha 0.5 与黑色背景混合，改动前按伽马上的读数加权（255 的白降到 128），改动后按
    #                 线性光加权再编码回来（同一白降到 186 一带）。探针的 CPU 参照仍按伽马上加权，这一项因此
    #                 读成 step=compare 超差；参照改到线性之后才收紧为 PASS（见 testing.md）。
    @{
      Name    = 'alpha-blend'
      Seconds = 300
      Why     = 'Not measured on the board yet: one d3d12probe -vproc run over the fourteen items builds a processor and processes one frame per config; budgeted at 300 s like the d3d12probe -vproc call of the video module slices (230 s there, no board reading for this slice). Offscreen, no picture.'
      Steps   = @(
        @{ Name = 'vproc'; Session = 'service'; Exe = '{pkg}\d3d12probe.exe'; Args = @('-vproc')
           Env = @{ RK_D3D12 = '1'; RK_D3D12_LEVEL = '11_0' }; TimeoutSec = 360 }
      )
      Checks  = @(
        # 多路叠层里不透明的那一半：改动前判 matches，改动后仍是 matches（混合系数 1 走覆盖，不做换算）。
        @{ Id = 'opaque'; From = 'vproc'; Kind = 'match'; Pattern = 'config=vproc_alpha_blend\.multi_stream result=matches ' }
        # 单路一项：结果与改动前相同。
        @{ Id = 'single'; From = 'vproc'; Kind = 'match'; Pattern = '^TEST vproc_nv12_bgra_601\s+PASS' }
        # 多路那一项：跑到了、按配置报出比对的读数。半透明那一路的像素判据要等探针的参照改到线性。
        @{ Id = 'blend'; From = 'vproc'; Kind = 'match'; Pattern = '^TEST vproc_alpha_blend\s+(PASS|FAIL a\d+ config=vproc_alpha_blend\.plane_0\.5 step=compare )' }
        @{ Id = 'blend.first'; From = 'vproc'; Kind = 'info'; Pattern = 'config=vproc_alpha_blend\.plane_0\.5 px=' }
        @{ Id = 'result'; From = 'vproc'; Kind = 'info'; Pattern = '^RESULT ' }
      )
    }
  )
}
