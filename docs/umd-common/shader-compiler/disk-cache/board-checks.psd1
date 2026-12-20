# 磁盘着色器缓存的开发板判据：PanVK 的 pipelineCacheUUID 随编译环境改变。格式见 tools\ci\lib\board-checks.ps1 的文件头；
# 由 tools\ci\board-run.ps1 读取。判据的文字说明在同目录 testing.md 的"开发板判据"一节与 design.md；本文件只有
# 编译环境进 UUID 一条，"开发板判据"一节的命中、目录、关闭与换包失效各步还没有切片。
# 按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
# vkmini 只枚举设备、打印属性，不建窗口、不绘制，不出画面。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'UMC-CC-DISK'
  Title   = 'PanVK pipelineCacheUUID follows the compile environment: the subgroup stages and the UUID change with RK_VK_GS'
  Minutes = 1
  # none 表示不出画面。
  Visible = 'none'
  Paths   = @('src/panfrost/vulkan/panvk_physical_device.c', 'src/panfrost/vulkan/panvk_cache_uuid.h',
              'src/panfrost/vulkan/panvk_shader_compile_env.h')
  Slices  = @(
    # gs-uuid：同一个驱动包上 vkmini -v 运行两次，一次缺省、一次设 RK_VK_GS=0（几何着色器与它带动的各项关闭）。
    # 编译环境里由物理设备与进程决定的各项（含 subgroupSupportedStages）进 pipelineCacheUUID 与 shaderBinaryUUID 的散列
    # （mesa 树 src/panfrost/vulkan/panvk_physical_device.c 的 init_shader_caches），子组阶段位随 RK_VK_GS 变，
    # 两次的 pipelineCacheUUID 因此不同：着色器缓存不会把一种编译环境编出的二进制交给另一种。
    # 期望值：本板的 Mali-G610 是第 10 代，缺省时 subgroupSize 一行的 stages 含 VERTEX、TESS_CTRL、TESS_EVAL、GEOMETRY、
    # FRAGMENT、COMPUTE（panvk_vX_physical_device.c 的 subgroup_supported_stages：基本两位加几何链四位）；RK_VK_GS=0 时
    # 只有 FRAGMENT、COMPUTE。网格与任务两位（报网格时）vkmini 不认名字，写成末尾的 |0x<十六进制>，两次相同。
    # 读数限定在第一台 Mali 设备的一段（deviceName 含 Mali 的一行到 limits: 一行），装载器另报别的设备时不混进来。
    # vkmini 取驱动包 vulkan\ 下 ARM64 的一份（与 GL 动态库同目录，经系统的 Vulkan 装载器找到驱动）。
    @{
      Name    = 'gs-uuid'
      Seconds = 30
      Why     = '被测对象：RK_VK_GS=0 是被测的输入，这一条判的就是它改变编译环境时 pipelineCacheUUID 随之改变；缺省状态的一次照常运行。没有本切片的实测：vkmini -v 只建实例、枚举设备并打印属性，两次合计估 30 s 以内'
      Steps   = @(
        @{ Name = 'gs-on'; Session = 'service'; Exe = '{pkg}\vulkan\vkmini.exe'; Args = @('-v'); TimeoutSec = 60 }
        @{ Name = 'gs-off'; Session = 'service'; Exe = '{pkg}\vulkan\vkmini.exe'; Args = @('-v'); Env = @{ RK_VK_GS = '0' }; TimeoutSec = 60 }
      )
      Extract = @(
        @{ Name = 'uon'; From = 'gs-on'; After = '^\s+deviceName: .*Mali'; Until = '^\s+limits:$'
          Pattern = '^\s+pipelineCacheUUID: (?<uuid>[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12})$' }
      )
      Checks  = @(
        @{ Id = 'on.result'; From = 'gs-on'; Kind = 'match'; Pattern = '^RESULT devices=[1-9][0-9]* mali=[1-9][0-9]* exit=0$' }
        @{ Id = 'off.result'; From = 'gs-off'; Kind = 'match'; Pattern = '^RESULT devices=[1-9][0-9]* mali=[1-9][0-9]* exit=0$' }
        @{ Id = 'on.stages'; From = 'gs-on'; Kind = 'match'; After = '^\s+deviceName: .*Mali'; Until = '^\s+limits:$'
          Pattern = '^\s+subgroupSize: +[0-9]+ \(stages VERTEX\|TESS_CTRL\|TESS_EVAL\|GEOMETRY\|FRAGMENT\|COMPUTE(\|0x[0-9a-f]+)?; ' }
        @{ Id = 'off.stages'; From = 'gs-off'; Kind = 'match'; After = '^\s+deviceName: .*Mali'; Until = '^\s+limits:$'
          Pattern = '^\s+subgroupSize: +[0-9]+ \(stages FRAGMENT\|COMPUTE(\|0x[0-9a-f]+)?; ' }
        @{ Id = 'off.uuid'; From = 'gs-off'; Kind = 'match'; After = '^\s+deviceName: .*Mali'; Until = '^\s+limits:$'
          Pattern = '^\s+pipelineCacheUUID: [0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$' }
        # 关掉几何着色器的一次，Mali 设备一段里不出现缺省一次的 pipelineCacheUUID。
        @{ Id = 'uuid.differs'; ForEach = 'uon'; From = 'gs-off'; Kind = 'absent'; After = '^\s+deviceName: .*Mali'; Until = '^\s+limits:$'
          Pattern = '^\s+pipelineCacheUUID: {uuid}$' }
        @{ Id = 'on.info'; From = 'gs-on'; Kind = 'info'; Pattern = '^\s+(deviceName|driverInfo|pipelineCacheUUID|subgroupSize):' }
        @{ Id = 'off.info'; From = 'gs-off'; Kind = 'info'; Pattern = '^\s+(deviceName|driverInfo|pipelineCacheUUID|subgroupSize):' }
      )
    }
  )
}
