# 设备档案的开发板判据：vkprofile 判定三份 Roadmap 档案；显式打开协作矩阵（RK_VK_CMAT=1）时 Roadmap 2026
# 只缺片元着色速率，v10 缺省不报协作矩阵时缺两项。
# 格式见 tools\ci\lib\board-checks.ps1 的文件头；由 tools\ci\board-run.ps1 读取。判据的文字说明
# 在同目录 testing.md 的“开发板测试”一节。
# 离屏运行，不出画面：探针只读物理设备的能力，不开窗口、不绘制任何内容。
# 判据按开发板证据的格式写：库对缺失的扩展逐条交出一行 MISSING，不另列其特性。若板上另出现
# pipelineFragmentShadingRate 的特性行，按 testing.md 写的判法改为“全部 2026 缺项都与片元着色速率有关”。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-DEV-PROF'
  Title   = 'vkprofile: Roadmap 2026 with only fragment shading rate missing'
  Minutes = 2
  # none 表示不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name = 'roadmap'
      # 开发板实测（按各步输出文件的写入时刻分步）：整片 87.3 秒。四步 vkprofile 各 10～13 秒，其中进程本身只有 3.8～4.7 秒
      # （内核日志里进程的创建到销毁），其余是运行器每步传步骤脚本、记内核日志起点与 ssh 往返；四步各取内核日志 5～6 秒，
      # 合计 22 秒；开片与每步上传探针合计 17 秒。判据按步核对各自的输出与内核日志，四步不能合成一次调用；预算取实测加约 25%。
      # 开发板实测 27.2 s（PSRP 长连）。
      Seconds = 40
      Steps = @(
        # vkprofile 经系统的 Vulkan 装载器找到驱动，放在哪个目录运行都一样：取电脑上探针产物目录的一份，
        # 传到板上再运行。2026 的七项要求里六项已报出，只剩片元着色速率不实施。v10 缺省不报协作矩阵，
        # 这一步显式打开它，判的就是"只缺片元着色速率"这一档。
        @{ Name = 'profile'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkprofile.exe'
          Exe = '{stage}\{arch}\vkprofile.exe'; Env = @{ RK_VK_CMAT = '1' }
          TimeoutSec = 120; KernelLog = $true }
        # 同一命令关掉协作矩阵（RK_VK_CMAT=0，v10 上不写这个变量时缺省也是关）：扩展与特性不报出，
        # 2026 多出协作矩阵这一项缺项。
        @{ Name = 'nocmat'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkprofile.exe'
          Exe = '{stage}\{arch}\vkprofile.exe'; Env = @{ RK_VK_CMAT = '0' }
          TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        # 开协作矩阵：2022 与 2024 达标，2026 只看片元着色速率这一项。
        @{ Id = '{arch}.p22'; ForEach = 'arch'; From = 'profile-{arch}'; Kind = 'match'
          Pattern = '^PROFILE VP_KHR_roadmap_2022 .* supported=1 ' }
        @{ Id = '{arch}.p24'; ForEach = 'arch'; From = 'profile-{arch}'; Kind = 'match'
          Pattern = '^PROFILE VP_KHR_roadmap_2024 .* supported=1 ' }
        @{ Id = '{arch}.p26'; ForEach = 'arch'; From = 'profile-{arch}'; Kind = 'match'
          Pattern = '^PROFILE VP_KHR_roadmap_2026 api=1\.4\.328 device_api=\S+ supported=0 missing=1$' }
        # 唯一缺项逐字点名；条数为 1，防止同一项被报两次。
        @{ Id = '{arch}.fsr'; ForEach = 'arch'; From = 'profile-{arch}'; Kind = 'match'
          Pattern = '^MISSING VP_KHR_roadmap_2026 Unsupported extension: VK_KHR_fragment_shading_rate$'; Count = 1 }
        @{ Id = '{arch}.other'; ForEach = 'arch'; From = 'profile-{arch}'; Kind = 'absent'
          Pattern = '^MISSING VP_KHR_roadmap_2026 (?!Unsupported extension: VK_KHR_fragment_shading_rate$)' }
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'profile-{arch}'; Kind = 'match'
          Pattern = '^RESULT profiles=3 supported=2 exit=0$' }
        # 关协作矩阵：2022 与 2024 不受影响，2026 的两项缺项各自一行，没有第三项。
        @{ Id = '{arch}.nocmat.p22'; ForEach = 'arch'; From = 'nocmat-{arch}'; Kind = 'match'
          Pattern = '^PROFILE VP_KHR_roadmap_2022 .* supported=1 ' }
        @{ Id = '{arch}.nocmat.p24'; ForEach = 'arch'; From = 'nocmat-{arch}'; Kind = 'match'
          Pattern = '^PROFILE VP_KHR_roadmap_2024 .* supported=1 ' }
        @{ Id = '{arch}.nocmat.p26'; ForEach = 'arch'; From = 'nocmat-{arch}'; Kind = 'match'
          Pattern = '^PROFILE VP_KHR_roadmap_2026 api=1\.4\.328 device_api=\S+ supported=0 missing=2$' }
        @{ Id = '{arch}.nocmat.cmat'; ForEach = 'arch'; From = 'nocmat-{arch}'; Kind = 'match'
          Pattern = '^MISSING VP_KHR_roadmap_2026 Unsupported extension: VK_KHR_cooperative_matrix$'; Count = 1 }
        @{ Id = '{arch}.nocmat.fsr'; ForEach = 'arch'; From = 'nocmat-{arch}'; Kind = 'match'
          Pattern = '^MISSING VP_KHR_roadmap_2026 Unsupported extension: VK_KHR_fragment_shading_rate$'; Count = 1 }
        @{ Id = '{arch}.nocmat.other'; ForEach = 'arch'; From = 'nocmat-{arch}'; Kind = 'absent'
          Pattern = '^MISSING VP_KHR_roadmap_2026 (?!(Unsupported extension: VK_KHR_cooperative_matrix$|Unsupported extension: VK_KHR_fragment_shading_rate$))' }
        @{ Id = '{arch}.nocmat.result'; ForEach = 'arch'; From = 'nocmat-{arch}'; Kind = 'match'
          Pattern = '^RESULT profiles=3 supported=2 exit=0$' }
        # 两步的内核日志都不出现 E 级行、页错误与超时恢复事件。
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'profile-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.nocmat-klog'; ForEach = 'arch'; From = 'nocmat-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
