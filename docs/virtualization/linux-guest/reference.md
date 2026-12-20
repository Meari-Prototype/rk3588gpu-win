# Linux 来宾的参考

本文件写[Linux 来宾](README.md)（`VRT-LNX`）在板上安装 WSL 与发行版的步骤。模块分工与一次 Vulkan 调用的路径见 [README.md](README.md)。

## 在板上安装 WSL 与发行版

开发板实测：开发板上是 Windows 11 IoT 企业版 LTSC，26100。RK3588 是 ARM64 处理器，开发板运行 ARM64 驱动包，因此开发板的 CPU 是 ARM64 [推断]。IoT LTSC 的组件清单不含应用商店，因此 LTSC 缺省没有应用商店 [推断]。WSL 程序包与发行版都要单独放上去。

> 注意：以下步骤有两项前提：WSL 程序包与发行版已下载并放到开发板上；已确认可以打开可选组件（会修改系统设置）。开发板已按以下步骤装好 WSL 并运行过探针，记录见[探针的测试](wsl-probe/testing.md#开发板验证)的验证记录。

> 注意：导入发行版要在虚拟机监控程序启动之后做。监控程序关着时 `wsl.exe --import … --version 2` 失败，返回 `Wsl/Service/RegisterDistro/CreateVm/HCS/HCS_E_HYPERV_NOT_INSTALLED`；监控程序启动后导入成功。

1. 开虚拟化平台组件：

   ```
   dism /online /enable-feature /featurename:VirtualMachinePlatform /all /norestart
   ```

   结果：命令返回 0。`/norestart` 表示不立刻重启，功能在重启后才生效。

2. 开 Linux 子系统组件：

   ```
   dism /online /enable-feature /featurename:Microsoft-Windows-Subsystem-Linux /all /norestart
   ```

   结果：命令返回 0。

3. 重启。普通 `shutdown /r` 会进 Armbian，用 `bash tools/board/reboot-wait.sh reboot` 与 `wait 600` 重启（见[开发板测试 › 一次上板的全过程](../../testing/board/README.md#一次上板的全过程)）。

4. 确认原启动项没有打开虚拟机监控程序：

   ```
   pwsh -File tools\board\hv-boot.ps1 status
   ```

   结果：`HVBOOT original id=<标识符> launchtype=Off`，没有 `HVBOOT warn next-boot=hypervisor` 行。开完第 1、2 步的可选组件后，原启动项的 `hypervisorlaunchtype` 仍是 `Off`：虚拟机监控程序不由可选组件打开，由第 9 步的一次性启动项打开。

5. 建目录：

   ```
   New-Item -ItemType Directory -Force C:\rock5t\wsl
   ```

6. 把 WSL 程序包拷到 `C:\rock5t\wsl\`。程序包是 `wsl.3.0.3.0.arm64.msi`，341,086,208 字节，来源是 GitHub `microsoft/WSL` 的 3.0.3 版。

7. 安装程序包：

   ```
   msiexec /i C:\rock5t\wsl\wsl.3.0.3.0.arm64.msi /qn /norestart
   ```

8. 确认 WSL 可用：

   ```
   & "C:\Program Files\WSL\wsl.exe" --version
   ```

   结果：打印版本，退出码 0。装上程序包后 `wsl.exe` 在 `C:\Program Files\WSL\wsl.exe`。系统自带的 `wsl.exe` 只是引导程序；按引导程序的用法，`--update` 也要经过网络 [推断]。没有网络时用程序包里的这一份。

   > 注意：经 ssh 运行 `wsl.exe` 时设环境变量 `WSL_UTF8=1`。不设时 `wsl.exe` 的输出不是 UTF-8 文本。

9. 打开虚拟机监控程序：

   ```
   pwsh -File tools\board\hv-boot.ps1 arm
   ```

   结果：末行 `DONE arm probe=<标识符> launchtype=Auto bootsequence=<标识符>`。这个一次性启动项的 `hypervisorlaunchtype` 是 `Auto`，只用于这一次开机。

10. 重启。同第 3 步，用 `bash tools/board/reboot-wait.sh reboot` 与 `wait 600` 重启（见[开发板测试 › 一次上板的全过程](../../testing/board/README.md#一次上板的全过程)）。

11. 确认启动项：

    ```
    pwsh -File tools\board\hv-boot.ps1 status
    ```

    结果：`from=probe`。

12. 设缺省版本：

    ```
    wsl.exe --set-default-version 2
    ```

13. 准备发行版的根文件系统，放在 `C:\rock5t\wsl\`。二选一：

    - 下载 Ubuntu 24.04 ARM64 基础根文件系统 `ubuntu-base-24.04.5-base-arm64.tar.gz`，29,936,675 字节，来源是 `https://cdimage.ubuntu.com/ubuntu-base/releases/24.04/release/`。
    - 从板上 Armbian 导出：在 Armbian 里打包根文件系统，再拷回 Windows 分区。这条无需下载，但要切到 Armbian；按根文件系统的大小，要占用几 GB 空间 [推断]。

14. 导入发行版：

    ```
    wsl.exe --import Ubuntu-24.04 C:\rock5t\wsl\Ubuntu-24.04 C:\rock5t\wsl\ubuntu-base-24.04.5-base-arm64.tar.gz --version 2
    ```

    结果：导入成功。监控程序关着时这一步失败，返回 `Wsl/Service/RegisterDistro/CreateVm/HCS/HCS_E_HYPERV_NOT_INSTALLED`。

15. 确认发行版与版本：

    ```
    wsl.exe -l -v
    ```

    结果：列出 `Ubuntu-24.04` 一行，`VERSION` 为 2，`STATE` 为 `Stopped`。

16. 确认来宾架构：

    ```
    wsl.exe -d Ubuntu-24.04 -- uname -m
    ```

    结果：`aarch64`。

17. 把驱动开关 `GpuPv` 设为 1。

18. 重启 GPU 设备。

19. 确认设备节点：

    ```
    wsl.exe -d Ubuntu-24.04 -- ls -l /dev/dxg
    ```

    结果：列出字符设备 `/dev/dxg`。没有这个文件时 `ls` 报 `No such file or directory`，说明监控程序或 `GpuPv` 没就位。

20. 运行探针：

    ```
    pwsh -File tools\wsl\wsl-probe.ps1 -ProbeDir C:\rock5t\wsl -ExpectRk3588
    ```

    判据：`RESULT` 末行含 `exit=0`、`rk3588=1`、`paravirt=1`、`driverstore=ok`，且没有 `FAIL` 行。
    判据的说明见[探针的测试](wsl-probe/testing.md)。

21. 装 PanVK 的驱动库与 ICD 清单。安装脚本在驱动包根目录，从包根运行：

    ```
    pwsh -File <包目录>\install-panvk-linux.ps1
    ```

    结果：末行 `RESULT distro=Ubuntu-24.04 store=rk3588gpu.inf_arm64_<16 位十六进制> so=/usr/lib/libvulkan_panfrost.so icd=/usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json exit=0`，退出码 0。脚本从服务键 `rk3588gpu` 的 `ImagePath` 取驱动库目录名；`-Distro` 不写时用 WSL 的缺省发行版；`-DryRun` 只列两条 `install` 命令。做法见 [PanVK 的 Linux 构建与打包](panvk-linux/design.md)的"装进来宾的位置"。

22. 确认来宾里的两件：

    ```
    wsl.exe -d Ubuntu-24.04 -- ls -l /usr/lib/libvulkan_panfrost.so /usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json
    ```

    结果：两个文件都在。

    > 注意：计算程序与 `vulkaninfo` 经 Linux 的 Vulkan 加载器 `libvulkan.so.1` 找本驱动。最小根文件系统 `ubuntu-base` 没有加载器，也没有软件包索引。在电脑上从 Ubuntu Ports 的 noble 池（`http://ports.ubuntu.com/ubuntu-ports/pool/`）下载下表九个包，核对 SHA256（值见 packages.ubuntu.com 各包的下载页），拷到 `C:\rock5t\wsl\debs\`，在来宾里安装：
    >
    > ```
    > wsl.exe -d Ubuntu-24.04 -u root --exec sh -c "dpkg -i /mnt/c/rock5t/wsl/debs/*.deb"
    > ```
    >
    > | 包 | 用途 |
    > |---|---|
    > | `libvulkan1_1.3.275.0-1build1_arm64.deb` | Vulkan 加载器 |
    > | `vulkan-tools_1.3.275.0+dfsg1-1_arm64.deb` | `vulkaninfo` |
    > | `libwayland-client0_1.22.0-2.1build1_arm64.deb`、`libx11-6_1.8.7-1build1_arm64.deb`、`libx11-data_1.8.7-1ubuntu0.1_all.deb`、`libxcb1_1.15-1ubuntu2_arm64.deb`、`libxau6_1.0.9-1build6_arm64.deb`、`libxdmcp6_1.1.3-0ubuntu6_arm64.deb`、`libbsd0_0.12.1-1build1_arm64.deb` | `vulkan-tools` 的依赖，最小根文件系统没有 |
    >
    > 九个包共 1,337,868 字节。装好后 `VK_LOADER_DEBUG=driver vulkaninfo --summary` 打印找到的清单与 `.so`，`deviceName` 为 `Mali-G610 MC4`，`driverName` 为 `panvk`。

23. 把计算程序装进来宾并运行。程序在驱动包根目录（文件名 `vkcompute-linux`，打包时从 `out/linux-aarch64/tests/` 收进），不用再从构建机拷。包放在 `C:\<包目录>` 时，来宾里从 `/mnt/c/<包目录>/vkcompute-linux` 取：

    ```
    wsl.exe -d Ubuntu-24.04 --exec install -D -m 755 /mnt/c/<包目录>/vkcompute-linux /usr/local/bin/vkcompute-linux
    wsl.exe -d Ubuntu-24.04 --exec /usr/local/bin/vkcompute-linux
    ```

    判据：末行 `RESULT devices=1 queue_family=<队列族> words=256 pass=256 fail=0`，退出码 0。程序建实例、取设备、建缓冲、提交一笔计算并读回核对，没有画面。

24. 装 OpenGL ES（zink）并运行 GL 探针。驱动包带 GL 载荷时，驱动库目录里有 `libEGL.so.1`、`libGLESv2.so.2`、`libgallium-<mesa 版本>.so` 与 `glprobe-linux`；从包根运行：

    ```
    pwsh -File <包目录>\install-panvk-linux.ps1 -WithGl
    wsl.exe -d Ubuntu-24.04 --exec env VK_DRIVER_FILES=/usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json LD_LIBRARY_PATH=/usr/lib/rk3588gpu-gl EGL_PLATFORM=surfaceless GALLIUM_DRIVER=zink /usr/local/bin/glprobe-linux /usr/lib/rk3588gpu-gl
    ```

    结果：安装末行 `RESULT … gl=/usr/lib/rk3588gpu-gl gl_files=3 glprobe=/usr/local/bin/glprobe-linux exit=0`；探针的 `INFO GL_RENDERER=` 一行含 `zink Vulkan` 与 `Mali-G610`，末行 `RESULT pass=5 fail=0`，退出码 0。探针画在离屏帧缓冲上，屏幕上不显示任何内容。四个环境变量的作用、只设 `MESA_LOADER_DRIVER_OVERRIDE=zink` 为什么不行，以及失败时的查法，见 [OpenGL（zink）](zink/README.md)的"验证"。

25. 关掉来宾：

    ```
    wsl.exe --shutdown
    ```

26. 删除驱动开关 `GpuPv`。

27. 重启 GPU 设备。

`/dev/dxg` 要监控程序与 `GpuPv` 都就位才出现。
