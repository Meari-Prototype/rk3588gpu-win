# pkg28-map.psd1：把一次整包上板的证据目录（按旧上板脚本的段存放）对应到判据文件的步骤，供 tools\ci\board-run.ps1 回放，
# 并与旧上板脚本写的各段 summary.txt 逐项比对。证据目录不入库（logs\board\ 被 .gitignore 排除），本文件只写相对路径。用法：
#   pwsh -NoProfile -File tools\ci\board-run.ps1 -Replay <证据目录> -Map tools\ci\test\pkg28-map.psd1 -Compare
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# Facts 的出处（都在证据目录内）：
#   display.paths    topo.txt 首行的“TOPO status=ok n=1 kind=single targets=1”
#   probe.arches     adv\、tier2\、vkgeom\ 下各有 arm64 与 x64 两份输出
#   package.version  各段 summary.txt 首行的 board package
#   package.glprobe  glx\summary.txt 的 glx.probe.package 行：驱动包原本不带 vulkan\glprobe.exe，旧脚本在这一段运行前把
#                    电脑上的探针放进包的 vulkan\ 目录、段末取走。探针运行时确在这个目录，所以对这份证据写 yes
#
# Modules：用户态驱动日志（<名>-umd12.txt）在判据文件里写成名为 <步骤实例名>-umd12 的来源，这里逐个对应到文件。
# Modules 与 Compare 的键：第 1 版的判据文件写文档号，第 2 版写 '<文档号>:<切片名>'，与运行器选取、查找对应表与
#   结果行编号的写法相同；写成文档号时第 2 版的切片不会被选中，也不参与比对。
#
# Compare 的 Pairs 只列与旧脚本一一对应的判据。没有列入的：
#   旧脚本一项对应这里多条：tier2-<架构>.skip（这里是 skip.some 与 skip.all）、taln.items（这里是每个适配器四条 align.*）、
#     sm6-<架构>.bias.got（这里是每个适配器一条 cmp_bias）、sm6-<架构>.lod（这里是每个适配器一条 lod 加一条 lod.mismatch；
#     旧脚本那一项另与旧包的输出逐字比对，这一半没有迁）。
#   这里一条对应旧脚本没有的：rpl 的 flat 与 layered.test（逐项点名的 TEST 行）。
#   这里新加、旧脚本没有的：各模块的 nofail 与 items.allpass、polymode.allpass。旧脚本的逐项判据同时要求“该项的 TEST 行
#     全部是 PASS”，这里拆成每项一条“有 PASS 行”（列入 Pairs）加一条“这些项没有非 PASS 的行”（不列入）。
#   旧脚本有、这里没有迁的：与旧包基线比对的 tools-arm64.p17；脚本自身状态的 plib.first；电脑一侧探针新鲜度的
#     glx.probe.*、stage.*；每段都有的 p28.pkg、p28.tree、restore.params、p28.events（属于运行器的执行层，不属于模块判据）。
@{
  Facts   = @{
    'display.paths'   = 1
    'probe.arches'    = @('arm64', 'x64')
    'package.version' = '30.0.1130.324'
    'package.glprobe' = 'yes'
  }
  Modules = @{
    'D12-CACH-PLIB:cache' = @{
      'plib'       = 'plib/plib.txt'
      'plib:klog'  = 'plib/plib-klog.txt'
      'plib-umd12' = 'plib/plib-umd12.txt'
    }
    'GL-ZINK-EXP:glexport' = @{
      'glx'       = 'glx/glx.txt'
      'glx:klog'  = 'glx/glx-klog.txt'
      'glx-umd12' = 'glx/glx-umd12.txt'
    }
    'D12-ADV-TIL3D'  = @{
      'adv-arm64'        = 'adv/adv-arm64.txt'
      'adv-arm64:klog'   = 'adv/adv-arm64-klog.txt'
      'adv-arm64-umd12'  = 'adv/adv-arm64-umd12.txt'
      'adv-x64'          = 'adv/adv-x64.txt'
      'adv-x64:klog'     = 'adv/adv-x64-klog.txt'
      'adv-x64-umd12'    = 'adv/adv-x64-umd12.txt'
      'adv3-arm64'       = 'adv/adv3-arm64.txt'
      'adv3-arm64:klog'  = 'adv/adv3-arm64-klog.txt'
      'adv3-arm64-umd12' = 'adv/adv3-arm64-umd12.txt'
      'adv3-x64'         = 'adv/adv3-x64.txt'
      'adv3-x64:klog'    = 'adv/adv3-x64-klog.txt'
      'adv3-x64-umd12'   = 'adv/adv3-x64-umd12.txt'
    }
    'D12-TILE-TIER2' = @{
      'tier2-arm64'       = 'tier2/tier2-arm64.txt'
      'tier2-arm64:klog'  = 'tier2/tier2-arm64-klog.txt'
      'tier2-arm64-umd12' = 'tier2/tier2-arm64-umd12.txt'
      'tier2-x64'         = 'tier2/tier2-x64.txt'
      'tier2-x64:klog'    = 'tier2/tier2-x64-klog.txt'
      'tier2-x64-umd12'   = 'tier2/tier2-x64-umd12.txt'
    }
    'D12-TEX-TALN:mem-tight' = @{
      'taln'       = 'taln/taln.txt'
      'taln:klog'  = 'taln/taln-klog.txt'
      'taln-umd12' = 'taln/taln-umd12.txt'
    }
    'D12-INTG-TOOL:tools' = @{
      'tools-agl'       = 'tools/tools-agl.txt'
      'tools-agl:klog'  = 'tools/tools-agl-klog.txt'
      'tools-agl-umd12' = 'tools/tools-agl-umd12.txt'
      # 系统运行时的一次，旧脚本的证据名是 tools-arm64。
      'tools-sys'       = 'tools/tools-arm64.txt'
      'tools-sys:klog'  = 'tools/tools-arm64-klog.txt'
    }
    'VK-GTS-GEOM'    = @{
      'gs-arm64'      = 'vkgeom/gs-arm64.txt'
      'gs-arm64:klog' = 'vkgeom/gs-arm64-klog.txt'
      'gs-x64'        = 'vkgeom/gs-x64.txt'
      'gs-x64:klog'   = 'vkgeom/gs-x64-klog.txt'
    }
    'VK-GTS-TESS'    = @{
      'tess-arm64'      = 'vkgeom/tess-arm64.txt'
      'tess-arm64:klog' = 'vkgeom/tess-arm64-klog.txt'
      'tess-x64'        = 'vkgeom/tess-x64.txt'
      'tess-x64:klog'   = 'vkgeom/tess-x64-klog.txt'
    }
    'VK-GTS-XFB'     = @{
      'xfb-arm64'      = 'vkgeom/xfb-arm64.txt'
      'xfb-arm64:klog' = 'vkgeom/xfb-arm64-klog.txt'
      'xfb-x64'        = 'vkgeom/xfb-x64.txt'
      'xfb-x64:klog'   = 'vkgeom/xfb-x64-klog.txt'
    }
    'VK-CMD-GFX'     = @{
      'rpl-arm64'        = 'vkg256/rpl-arm64.txt'
      'rpl-arm64:klog'   = 'vkg256/rpl-arm64-klog.txt'
      'rpl-x64'          = 'vkg256/rpl-x64.txt'
      'rpl-x64:klog'     = 'vkg256/rpl-x64-klog.txt'
      'vkgfx-arm64'      = 'vkg256/vkgfx-arm64.txt'
      'vkgfx-arm64:klog' = 'vkg256/vkgfx-arm64-klog.txt'
      'vkgfx-x64'        = 'vkg256/vkgfx-x64.txt'
      'vkgfx-x64:klog'   = 'vkg256/vkgfx-x64-klog.txt'
    }
    'D12-SM6-SM66:sm6' = @{
      'sm6-arm64'       = 'sm6/sm6-arm64.txt'
      'sm6-arm64:klog'  = 'sm6/sm6-arm64-klog.txt'
      'sm6-arm64-umd12' = 'sm6/sm6-arm64-umd12.txt'
      'sm6-x64'         = 'sm6/sm6-x64.txt'
      'sm6-x64:klog'    = 'sm6/sm6-x64-klog.txt'
      'sm6-x64-umd12'   = 'sm6/sm6-x64-umd12.txt'
    }
  }
  Compare = @{
    'D12-CACH-PLIB:cache' = @{
      Summary = 'plib/summary.txt'
      Pairs   = @{
        'result'           = 'plib.result'
        'mismatch.test'    = 'plib.test'
        'mismatch.reading' = 'plib.reading'
        'klog'             = 'plib.klog'
        'umd'              = 'plib.umd'
        'count'            = 'plib.count'
      }
    }
    'GL-ZINK-EXP:glexport' = @{
      Summary = 'glx/summary.txt'
      Pairs   = @{
        'info'            = 'glx.info'
        'result'          = 'glx.result'
        'glx_buf'         = 'glx.glx_buf'
        'glx_tex2d'       = 'glx.glx_tex2d'
        'glx_tex_npot'    = 'glx.glx_tex_npot'
        'glx_rb'          = 'glx.glx_rb'
        'glx_rebind_keep' = 'glx.glx_rebind_keep'
        'glx_twice'       = 'glx.glx_twice'
        'glx_array'       = 'glx.glx_array'
        'glx_3d'          = 'glx.glx_3d'
        'glx_reject'      = 'glx.glx_reject'
        'reject'          = 'glx.reject'
        'heap.buf'        = 'glx.heap.buf'
        'heap.3d'         = 'glx.heap.3d'
        'fmt.summary'     = 'glx.fmt.summary'
        'rebind'          = 'glx.rebind'
        'heap.rejected'   = 'glx.heap.rejected'
        'klog'            = 'glx.klog'
        'fault'           = 'glx.fault'
        'opened'          = 'glx.opened'
        'nonpass'         = 'glx.nonpass'
        'count'           = 'glx.count'
      }
    }
    'D12-ADV-TIL3D'  = @{
      Summary = 'adv/summary.txt'
      Pairs   = @{
        'arm64.result'           = 'adv-arm64.result'
        'arm64.tier'             = 'adv-arm64.tier'
        'arm64.til3d'            = 'adv-arm64.til3d'
        'arm64.klog'             = 'adv-arm64.klog'
        'arm64.reserved3d'       = 'adv-arm64.reserved3d'
        'arm64.judged'           = 'adv-arm64.judged'
        'arm64.caps1006'         = 'adv-arm64.caps1006'
        'arm64.count'            = 'adv-arm64.count'
        'arm64.tier3.result'     = 'adv3-arm64.result'
        'arm64.tier3.tier'       = 'adv3-arm64.tier'
        'arm64.tier3.til3d'      = 'adv3-arm64.til3d'
        'arm64.tier3.judged'     = 'adv3-arm64.judged'
        'arm64.tier3.klog'       = 'adv3-arm64.klog'
        'arm64.tier3.reserved3d' = 'adv3-arm64.reserved3d'
        'arm64.tier3.caps1006'   = 'adv3-arm64.caps1006'
        'arm64.tier3.count'      = 'adv3-arm64.count'
        'x64.result'             = 'adv-x64.result'
        'x64.tier'               = 'adv-x64.tier'
        'x64.til3d'              = 'adv-x64.til3d'
        'x64.klog'               = 'adv-x64.klog'
        'x64.reserved3d'         = 'adv-x64.reserved3d'
        'x64.judged'             = 'adv-x64.judged'
        'x64.caps1006'           = 'adv-x64.caps1006'
        'x64.count'              = 'adv-x64.count'
        'x64.tier3.result'       = 'adv3-x64.result'
        'x64.tier3.tier'         = 'adv3-x64.tier'
        'x64.tier3.til3d'        = 'adv3-x64.til3d'
        'x64.tier3.judged'       = 'adv3-x64.judged'
        'x64.tier3.klog'         = 'adv3-x64.klog'
        'x64.tier3.reserved3d'   = 'adv3-x64.reserved3d'
        'x64.tier3.caps1006'     = 'adv3-x64.caps1006'
        'x64.tier3.count'        = 'adv3-x64.count'
      }
    }
    'D12-TILE-TIER2' = @{
      Summary = 'tier2/summary.txt'
      Pairs   = @{
        'arm64.result' = 'tier2-arm64.result'
        'arm64.judged' = 'tier2-arm64.judged'
        'arm64.klog'   = 'tier2-arm64.klog'
        'arm64.caps'   = 'tier2-arm64.caps'
        'arm64.count'  = 'tier2-arm64.count'
        'x64.result'   = 'tier2-x64.result'
        'x64.judged'   = 'tier2-x64.judged'
        'x64.klog'     = 'tier2-x64.klog'
        'x64.caps'     = 'tier2-x64.caps'
        'x64.count'    = 'tier2-x64.count'
      }
    }
    'D12-TEX-TALN:mem-tight' = @{
      Summary = 'taln/summary.txt'
      Pairs   = @{
        'result'           = 'taln.result'
        'tex'              = 'taln.tex'
        'mem_tight_caps'   = 'taln.mem_tight_caps'
        'mem_tight_info'   = 'taln.mem_tight_info'
        'mem_tight_placed' = 'taln.mem_tight_placed'
        'size'             = 'taln.size'
        'umd.tight'        = 'taln.umd.tight'
        'umd.rda'          = 'taln.umd.rda'
        'klog'             = 'taln.klog'
      }
    }
    'D12-INTG-TOOL:tools' = @{
      Summary = 'tools/summary.txt'
      Pairs   = @{
        'agl.result'    = 'tools-agl.result'
        'agl.loader'    = 'tools-agl.loader'
        'agl.table'     = 'tools-agl.table'
        'agl.caps1094'  = 'tools-agl.caps1094'
        'agl.toolscaps' = 'tools-agl.toolscaps'
        'agl.recreate'  = 'tools-agl.recreate'
        'agl.removed'   = 'tools-agl.removed'
        'agl.klog'      = 'tools-agl.klog'
        'agl.asds'      = 'tools-agl.asds'
        'agl.entries'   = 'tools-agl.entries'
        'agl.count'     = 'tools-agl.count'
        'sys.result'    = 'tools-arm64.result'
        'sys.klog'      = 'tools-arm64.klog'
      }
    }
    'VK-GTS-GEOM'    = @{
      Summary = 'vkgeom/summary.txt'
      Pairs   = @{
        'arm64.result'                  = 'gs-arm64.result'
        'arm64.gs-polymode-flat'        = 'gs-arm64.gs-polymode-flat'
        'arm64.gs-polymode-adj'         = 'gs-arm64.gs-polymode-adj'
        'arm64.gs-polymode-xfb'         = 'gs-arm64.gs-polymode-xfb'
        'arm64.gs-polymode-vsxfb'       = 'gs-arm64.gs-polymode-vsxfb'
        'arm64.gs-polymode-vsxfb-point' = 'gs-arm64.gs-polymode-vsxfb-point'
        'arm64.gs-polymode-smoothlines' = 'gs-arm64.gs-polymode-smoothlines'
        'arm64.smooth'                  = 'gs-arm64.smooth'
        'arm64.klog'                    = 'gs-arm64.klog'
        'x64.result'                    = 'gs-x64.result'
        'x64.gs-polymode-flat'          = 'gs-x64.gs-polymode-flat'
        'x64.gs-polymode-adj'           = 'gs-x64.gs-polymode-adj'
        'x64.gs-polymode-xfb'           = 'gs-x64.gs-polymode-xfb'
        'x64.gs-polymode-vsxfb'         = 'gs-x64.gs-polymode-vsxfb'
        'x64.gs-polymode-vsxfb-point'   = 'gs-x64.gs-polymode-vsxfb-point'
        'x64.gs-polymode-smoothlines'   = 'gs-x64.gs-polymode-smoothlines'
        'x64.smooth'                    = 'gs-x64.smooth'
        'x64.klog'                      = 'gs-x64.klog'
      }
    }
    'VK-GTS-TESS'    = @{
      Summary = 'vkgeom/summary.txt'
      Pairs   = @{
        'arm64.result' = 'tess-arm64.result'
        'arm64.klog'   = 'tess-arm64.klog'
        'x64.result'   = 'tess-x64.result'
        'x64.klog'     = 'tess-x64.klog'
      }
    }
    'VK-GTS-XFB'     = @{
      Summary = 'vkgeom/summary.txt'
      Pairs   = @{
        'arm64.result' = 'xfb-arm64.result'
        'arm64.klog'   = 'xfb-arm64.klog'
        'x64.result'   = 'xfb-x64.result'
        'x64.klog'     = 'xfb-x64.klog'
      }
    }
    'VK-CMD-GFX'     = @{
      Summary = 'vkg256/summary.txt'
      Pairs   = @{
        'arm64.rpl.result'     = 'rpl-arm64.result'
        'arm64.rpl.layered'    = 'rpl-arm64.layered'
        'arm64.rpl.pf'         = 'rpl-arm64.pf'
        'arm64.rpl.fault'      = 'rpl-arm64.fault'
        'arm64.rpl.heap'       = 'rpl-arm64.heap'
        'arm64.vkgfx.result'   = 'vkgfx-arm64.result'
        'arm64.vkgfx.noattach' = 'vkgfx-arm64.noattach'
        'arm64.vkgfx.pf'       = 'vkgfx-arm64.pf'
        'arm64.vkgfx.fault'    = 'vkgfx-arm64.fault'
        'arm64.vkgfx.heap'     = 'vkgfx-arm64.heap'
        'arm64.vkgfx.nonpass'  = 'vkgfx-arm64.nonpass'
        'arm64.vkgfx.count'    = 'vkgfx-arm64.count'
        'x64.rpl.result'       = 'rpl-x64.result'
        'x64.rpl.layered'      = 'rpl-x64.layered'
        'x64.rpl.pf'           = 'rpl-x64.pf'
        'x64.rpl.fault'        = 'rpl-x64.fault'
        'x64.rpl.heap'         = 'rpl-x64.heap'
        'x64.vkgfx.result'     = 'vkgfx-x64.result'
        'x64.vkgfx.noattach'   = 'vkgfx-x64.noattach'
        'x64.vkgfx.pf'         = 'vkgfx-x64.pf'
        'x64.vkgfx.fault'      = 'vkgfx-x64.fault'
        'x64.vkgfx.heap'       = 'vkgfx-x64.heap'
        'x64.vkgfx.nonpass'    = 'vkgfx-x64.nonpass'
        'x64.vkgfx.count'      = 'vkgfx-x64.count'
      }
    }
    'D12-SM6-SM66:sm6' = @{
      Summary = 'sm6/summary.txt'
      Pairs   = @{
        'arm64.result'         = 'sm6-arm64.result'
        'arm64.bias'           = 'sm6-arm64.bias'
        'arm64.sm68_cmp'       = 'sm6-arm64.sm68_cmp'
        'arm64.sm67_cmp_level' = 'sm6-arm64.sm67_cmp_level'
        'arm64.sm66_deriv_1d'  = 'sm6-arm64.sm66_deriv_1d'
        'arm64.sm66_deriv_2d'  = 'sm6-arm64.sm66_deriv_2d'
        'arm64.ready.bary'     = 'sm6-arm64.ready.bary'
        'arm64.ready.longvec'  = 'sm6-arm64.ready.longvec'
        'arm64.klog'           = 'sm6-arm64.klog'
        'arm64.cachemiss'      = 'sm6-arm64.cachemiss'
        'x64.result'           = 'sm6-x64.result'
        'x64.bias'             = 'sm6-x64.bias'
        'x64.sm68_cmp'         = 'sm6-x64.sm68_cmp'
        'x64.sm67_cmp_level'   = 'sm6-x64.sm67_cmp_level'
        'x64.sm66_deriv_1d'    = 'sm6-x64.sm66_deriv_1d'
        'x64.sm66_deriv_2d'    = 'sm6-x64.sm66_deriv_2d'
        'x64.ready.bary'       = 'sm6-x64.ready.bary'
        'x64.ready.longvec'    = 'sm6-x64.ready.longvec'
        'x64.klog'             = 'sm6-x64.klog'
        'x64.cachemiss'        = 'sm6-x64.cachemiss'
      }
    }
  }
}
