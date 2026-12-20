# 计算的开发板判据：vkcompute -copyind 的间接内存拷贝。格式见 tools\ci\lib\board-checks.ps1
# 的文件头；由 tools\ci\board-run.ps1 读取。判据的文字说明在同目录 testing.md 的“开发板测试”一节。
# 离屏运行，不出画面：探针不开窗口、不绘制任何内容。
# skip=0 的前提是设备档案（VK-DEV-PROF）已报出 VK_KHR_copy_memory_indirect、indirectMemoryCopy、
# bufferDeviceAddress 与 synchronization2，且 supportedQueues 含计算位；未报出时探针按项写 SKIP 或一行 FAIL，
# 本判据随之不成立。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'VK-CMD-COMP'
  Title   = 'vkcompute -copyind: indirect memory copy sizes, command strides, GPU-written commands and bandwidth'
  Minutes = 3
  # none 表示不出画面。
  Visible = 'none'
  Needs   = @(
    @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
  )
  Slices  = @(
    @{
      Name  = 'copy-indirect'
      Seconds = 60   # 开发板实测 50.1 s（含第 4 项停止响应后的超时复位）
      Steps = @(
        # vkcompute 经系统的 Vulkan 装载器找到驱动，放在哪个目录运行都一样：取电脑上探针产物目录的一份，
        # 传到板上再运行。缺省三项加四项拷贝检查，另有一行 16 MiB 的带宽读数。
        @{ Name = 'probe'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkcompute.exe'
          Exe = '{stage}\{arch}\vkcompute.exe'; Args = @('-copyind'); TimeoutSec = 240; KernelLog = $true }
      )
      Checks  = @(
        # 缺省三项加四项拷贝检查共 7 项；skip=0 说明扩展、特性与 supportedQueues 都齐备，没有一项被跳过。
        # copyind_multi 先核命令结构位于 4 字节对齐地址的拷贝；PanVK 的内核按 32 位字读命令，应当执行，
        # 否则该项记 SKIP，本判据的 skip=0 随之不成立。
        @{ Id = '{arch}.result'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=7 fail=0 skip=0 exit=0 ' }
        # 四项逐项点名：某项被删掉、改名或记 SKIP 时这里判不通过，不靠总数发现。
        @{ Id = '{arch}.sizes'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST copyind_sizes +PASS' }
        @{ Id = '{arch}.multi'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST copyind_multi +PASS' }
        @{ Id = '{arch}.gpu'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST copyind_gpu +PASS' }
        @{ Id = '{arch}.zero'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'match'
          Pattern = '^TEST copyind_zero +PASS' }
        @{ Id = '{arch}.nofail'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'absent'
          Pattern = '^TEST \S+\s+(FAIL|SKIP)' }
        # 16 MiB 的带宽只记读数，不设门槛：本项目的内核与内存路径与上游 G610 MC4 的测量不同。
        @{ Id = '{arch}.bw'; ForEach = 'arch'; From = 'probe-{arch}'; Kind = 'info'
          Pattern = '^TEST copyind_bw size=16777216 ' }
        # 内核日志不出现 E 级行、页错误与超时恢复事件。
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'probe-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # longvec：VK_EXT_shader_long_vector 的三项（vkcompute -longvec），另运行一次不带参数的缺省三项。长向量、子组与
    # SPIR-V 前端的改动经过公共的 NIR 降低，缺省三项的着色器同样经过它。期望值取自同目录 testing.md“开发板测试”表的
    # “计算三项”与“长向量”两行：不带参数为 RESULT pass=3 fail=0 exit=0；-longvec 为缺省三项加长向量三项，
    # RESULT pass=6 fail=0 skip=0 exit=0（设备不报扩展、longVector 为假或分量数超过 maxVectorComponents 时对应项记 SKIP，
    # 本判据随之不成立）。
    # 没有本切片的实测：copy-indirect 一片开发板实测 50.1 s（两个架构各一次 vkcompute、各取内核日志，含一次挂死后的
    # 超时复位）；本片两个架构各两次、每次都取内核日志，没有挂死的一项，估 90 s。
    @{
      Name    = 'longvec'
      Seconds = 90
      Why     = '没有本切片的实测：按同模块 copy-indirect 的开发板实测 50.1 s（两个架构各一次 vkcompute、各取内核日志，含一次挂死后的超时复位）估计；本片两个架构各运行两次（不带参数与 -longvec），每次都取内核日志，估 90 s'
      Steps   = @(
        @{ Name = 'defaults'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkcompute.exe'
          Exe = '{stage}\{arch}\vkcompute.exe'; TimeoutSec = 120; KernelLog = $true }
        @{ Name = 'longvec'; Session = 'service'; PerArch = $true; Arches = @('arm64', 'x64')
          Upload = '{arch}/vkcompute.exe'
          Exe = '{stage}\{arch}\vkcompute.exe'; Args = @('-longvec'); TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        # 不带参数：缺省三项逐项点名，末行与此前的驱动包相同。
        @{ Id = '{arch}.defaults'; ForEach = 'arch'; From = 'defaults-{arch}'; Kind = 'match'
          Pattern = '^TEST (dispatch|fill\+copy|resubmit) +PASS'; Count = 3 }
        @{ Id = '{arch}.defaults-result'; ForEach = 'arch'; From = 'defaults-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=3 fail=0 exit=0 ' }
        # -longvec：三项逐项点名，某项记 SKIP 或 FAIL 时这里判不通过。
        @{ Id = '{arch}.longvec5'; ForEach = 'arch'; From = 'longvec-{arch}'; Kind = 'match'; Pattern = '^TEST longvec5_u32 PASS ' }
        @{ Id = '{arch}.longvec8'; ForEach = 'arch'; From = 'longvec-{arch}'; Kind = 'match'; Pattern = '^TEST longvec8_f32 PASS ' }
        @{ Id = '{arch}.longvec1024'; ForEach = 'arch'; From = 'longvec-{arch}'; Kind = 'match'; Pattern = '^TEST longvec1024_f32 PASS ' }
        @{ Id = '{arch}.longvec-result'; ForEach = 'arch'; From = 'longvec-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=6 fail=0 skip=0 exit=0 ' }
        @{ Id = '{arch}.defaults-klog'; ForEach = 'arch'; From = 'defaults-{arch}:klog'; Kind = 'klog-clean' }
        @{ Id = '{arch}.longvec-klog'; ForEach = 'arch'; From = 'longvec-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # queue-diag：资源申请的诊断行，判据取自同目录 testing.md“资源申请的诊断行（RK_VK_QUEUE_DIAG）”一节。
    # 带 RK_VK_QUEUE_DIAG=1 运行 vkgeom -gs（几何着色器用例：几何链的计算作业发在顶点/分块子队列上），输出里要有
    # 开关生效的一行，以及顶点/分块子队列（subqueue 0）申请 0xd（计算 1、分块 4、IDVS 8）并运行 1 号流（base 加
    # optional）的一行；不设开关再运行一次 vkcompute 的缺省三项，输出里没有一行诊断。两行都经 mesa 日志写到标准
    # 错误，运行器以 2>&1 收进程序输出。几何着色器各项是否通过归 VK-GTS-GEOM:gs，这里只要求程序跑到末行。
    # 两个程序都不在驱动包里，经 Upload 取电脑上探针产物目录的 arm64 一份；只跑 arm64。
    # 没有本切片的实测：VK-GTS-GEOM:gs 两个架构各一次 vkgeom -gs 预计 2 分钟，本片 arm64 一次 vkgeom -gs 加一次
    # vkcompute 缺省三项，估 90 s。
    @{
      Name    = 'queue-diag'
      Seconds = 90
      Why     = 'not yet measured on the board: VK-GTS-GEOM:gs runs vkgeom -gs once per architecture in an estimated 2 minutes; this slice runs it once on arm64 plus one vkcompute default run, each with its kernel log, so about 90 s'
      Steps   = @(
        @{ Name = 'diag'; Session = 'service'; Upload = 'arm64/vkgeom.exe'; Exe = '{stage}\arm64\vkgeom.exe'; Args = @('-gs')
          Env = @{ RK_VK_QUEUE_DIAG = '1' }; TimeoutSec = 230; KernelLog = $true }
        @{ Name = 'off'; Session = 'service'; Upload = 'arm64/vkcompute.exe'; Exe = '{stage}\arm64\vkcompute.exe'
          TimeoutSec = 120; KernelLog = $true }
      )
      Checks  = @(
        # 开关生效：进程第一次用到诊断时写一行说明（csf/panvk_vX_gpu_queue.c 的 queue_diag_init）。
        @{ Id = 'diag.on'; From = 'diag'; Kind = 'match'
          Pattern = 'panvk: RK_VK_QUEUE_DIAG=1: each submit that requests resources for a subqueue logs the mask and the REQ_RESOURCE stream it runs \(first 256 lines\)$' }
        # 顶点/分块子队列第一次发计算的提交：申请 0xd，运行 1 号流。
        @{ Id = 'diag.gs'; From = 'diag'; Kind = 'match'
          Pattern = 'panvk: queue diag #[0-9]+: queue \S+ subqueue 0 requests resources 0xd \(stream uses 0x[0-9a-f]+, held before 0x[0-9a-f]+, base 0x[0-9a-f]+, optional 0x[0-9a-f]+\): REQ_RESOURCE stream 1 at 0x[0-9a-f]+$' }
        @{ Id = 'diag.lines'; From = 'diag'; Kind = 'info'; Pattern = 'panvk: queue diag #[0-9]+: ' }
        @{ Id = 'diag.ran'; From = 'diag'; Kind = 'match'; Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ ' }
        @{ Id = 'diag.klog'; From = 'diag:klog'; Kind = 'klog-clean' }
        # 不设开关：缺省三项照常通过，输出里没有开关说明，也没有申请行。
        @{ Id = 'off.result'; From = 'off'; Kind = 'match'; Pattern = '^RESULT pass=3 fail=0 exit=0 ' }
        @{ Id = 'off.none'; From = 'off'; Kind = 'absent'; Pattern = 'panvk: (queue diag|RK_VK_QUEUE_DIAG=)' }
        @{ Id = 'off.klog'; From = 'off:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
