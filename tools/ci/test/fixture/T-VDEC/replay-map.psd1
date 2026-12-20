# 回放一份 vdecprobe 证据用的对应表：那份证据由判据执行器取回，文件按段命名、不在 board-run.ps1 的缺省布局里，
# 所以写明相对路径。本文件与 T-VDEC/vp9/d11dec.txt 一起是一份回放夹具，不是开发板上的原始目录。
# T-VDEC/vp9/d11dec.txt 是开发板实测的一段 vdecprobe 输出（四项 TEST 与末两行），按段名对应到回放夹具。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Modules = @{
    'T-VDEC:vp9' = @{
      'p' = 'T-VDEC/vp9/d11dec.txt'
    }
  }
}
