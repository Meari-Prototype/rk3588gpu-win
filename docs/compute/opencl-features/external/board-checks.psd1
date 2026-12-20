# 外部内存与同步的开发板判据里“与本项目 Vulkan 驱动互操作”这一组。格式见 tools\ci\lib\board-checks.ps1 的文件头；
# 由 tools\ci\board-run.ps1 读取。判据的文字说明在同目录 testing.md 的“开发板判据”一节。
# 判据按切片组织：其它文档以 '<文档号>:<切片名>' 引用切片，运行器按切片名选取。
#
# 这一组切片的两项测试在 clinterop 里（mesa/tests/clinterop/clinterop_vk.c，这个程序的第四组），判据的文字说明
# 在同目录 testing.md 的「开发板判据」一节与「每项的判据」的 vkexport、vkuuid 两行。
#   项 vkexport  Vulkan 一侧导出分配给 OpenCL：一个 16384 字节的缓冲、一张线性布局的二维图像（两例两侧都读回
#                逐字节比）、一张两级 mip 与一张两层的二维图像（这两例期望 OpenCL 按形状拒绝），另试一张最优布局
#                （OPTIMAL）的图像（只在 CL 一侧写一遍再读回比对；Vulkan 一侧建不出时该例记 SKIP）。
#   项 vkuuid    OpenCL 设备报的 CL_DRIVER_UUID_KHR 与本项目 Vulkan 驱动报的 driverUUID 逐字节相同；程序另打印
#                两行原值（driver uuid: opencl = <32 位小写十六进制>，driver uuid: vulkan = <同>）。
# 反向（OpenCL 导出内存给 Vulkan 导入）不做：OpenCL 这一侧没有内存对象的 NT 句柄导出入口，
# 只有信号量能导出（见 testing.md 的 extsemaexp），因此这一组只判 Vulkan 导出 → OpenCL 导入。
# OpenCL 一侧要 opencl 部分（dev 档缺省不带 OpenCL）；clinterop 不在驱动包里，经 Upload 从电脑的
# 探针产物目录传到板上，三架构都编，按板上备好的探针架构各运行一次；Vulkan 一侧要板上装好本项目的
# Vulkan 驱动（clinterop 经 Vulkan 加载器取 deviceUUID 与 driverUUID，取不到时该项记 SKIP）。
# clinterop 不开窗口，不出画面。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
@{
  Schema  = 2
  Module  = 'CMP-FEAT-EXTM'
  Title   = 'cl_khr_external_memory against this project''s Vulkan driver: buffers, optimal-tiling images and one driver UUID'
  Minutes = 6
  # clinterop 不开窗口，不出画面。
  Visible = 'none'
  Paths   = @(
    'mesa/tests/clinterop/'
    'mesa/tests/clinterop/clinterop_vk.c'
    'src/gallium/drivers/panfrost/pan_resource_ext_mem_win32.h'
    'src/gallium/drivers/panfrost/pan_resource.c'
    'src/gallium/drivers/panfrost/pan_screen.c'
    'src/gallium/drivers/panfrost/pan_device_id.h'
    'src/gallium/frontends/rusticl/core/memory.rs'
    'src/gallium/frontends/rusticl/mesa/pipe/screen.rs'
    'src/panfrost/lib/kmod/pan_wddm_shared_desc.h'
    'src/panfrost/lib/pan_wddm_shared_layout.c'
    'src/panfrost/lib/pan_driver_uuid.h'
    'src/panfrost/vulkan/panvk_ext_mem_win32.h'
    'src/panfrost/vulkan/panvk_device_memory.c'
    'src/panfrost/vulkan/panvk_vX_physical_device.c'
  )
  Slices  = @(
    # Vulkan 导出 → OpenCL 导入，四例加一张可选的最优布局图像：16384 字节的缓冲、线性二维图像、两级 mip
    # 与两层的二维图像（后两例期望按形状被拒）、最优布局（OPTIMAL）的二维图像（只在 CL 一侧写读比对）。
    # 判据行是程序打印的 TEST vkexport 一行；程序在各例都比对上之后才打 PASS，任何一例不符打 FAIL 并写
    # step、object、param 与 err。最优布局的图像按转换布局导出（修饰符是 16x16 交错或 AFBC 0x51），
    # OpenCL 一侧走头部无效、描述块带 VK_EXPORT 的还原路（见 docs/compute/opencl-features/external/
    # design.md 的“头部无效、描述块带 VK_EXPORT 的分配”一节）。
    @{
      Name  = 'clinterop-vulkan-mem'
      # 未上板，时长预算按 clinterop 的 extmem 切片（60 s）取：这一片多装一个 Vulkan 加载器，
      # 四例的读写比对与 extmem 同量级。
      Seconds = 60
      Parts = @('opencl')
      Needs = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps = @(
        @{ Name = 'vk'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          Env = @{ RUSTICL_FEATURES = '' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks = @(
        @{ Id = '{arch}.vkexport'; ForEach = 'arch'; From = 'vk-{arch}'; Kind = 'match'
          Pattern = '^TEST vkexport PASS$' }
        # 程序跑到收尾（写出 RESULT 行），自报的 exit 与进程退出码一致。RESULT 的计数含其它模块的项，
        # 不要求 fail 为 0：同一份输出里另有外部内存、D3D10、D3D9 与信号量各组的项，归各自模块的切片判。
        @{ Id = '{arch}.ran'; ForEach = 'arch'; From = 'vk-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'vk-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
    # 两侧驱动 UUID：OpenCL 的 CL_DRIVER_UUID_KHR 与本项目 Vulkan 驱动的 driverUUID 逐字节相同。
    # 两侧同一串、同一取法（版本号与提交号取摘要的前 16 字节，不含编译时刻），见
    # src/panfrost/lib/pan_driver_uuid.h。取不到 Vulkan 设备或它不报 driverUUID 时程序记 SKIP 并写原因。
    @{
      Name  = 'clinterop-vulkan-uuid'
      Seconds = 60
      Parts = @('opencl')
      Needs = @(
        @{ Fact = 'probe.arches'; Min = 1; Text = 'at least one probe architecture staged on the board' }
      )
      Steps = @(
        @{ Name = 'vk'; Session = 'service'; PerArch = $true
          Upload = '{arch}/clinterop.exe'; Exe = '{stage}\{arch}\clinterop.exe'; Args = @('-loader')
          Env = @{ RUSTICL_FEATURES = '' }; TimeoutSec = 300; KernelLog = $true }
      )
      Checks = @(
        @{ Id = '{arch}.vkuuid'; ForEach = 'arch'; From = 'vk-{arch}'; Kind = 'match'
          Pattern = '^TEST vkuuid (PASS|SKIP)$' }
        # 比对的两行原值只记录（16 字节的十六进制），便于两侧不等时看出差在哪一段。
        @{ Id = '{arch}.uuid.values'; ForEach = 'arch'; From = 'vk-{arch}'; Kind = 'info'
          Pattern = '^\s+driver uuid: (opencl|vulkan) = [0-9a-f]{32}$' }
        @{ Id = '{arch}.ran'; ForEach = 'arch'; From = 'vk-{arch}'; Kind = 'match'
          Pattern = '^RESULT pass=[0-9]+ fail=[0-9]+ skip=[0-9]+ exit=[0-9]+$' }
        @{ Id = '{arch}.klog'; ForEach = 'arch'; From = 'vk-{arch}:klog'; Kind = 'klog-clean' }
      )
    }
  )
}
