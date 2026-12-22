# PanVK 的 Linux 构建与打包：设计

上级：[PanVK 的 Linux 构建与打包](README.md)。职责、边界与代码位置见该文件。

本文件写在电脑的 WSL 里交叉编 aarch64 版 PanVK 的做法、要装的包、依赖库的取舍、ICD 的查找与打包，以及在板上装进来宾的步骤。

## 构建环境

电脑的 WSL 是 Ubuntu 24.04、x86_64。按下一节的清单装好了构建工具：`gcc` 与 `g++` 13.3.0、`aarch64-linux-gnu-gcc` 与 `aarch64-linux-gnu-g++` 13.3.0、meson 1.12.1（装在 `~/.local/bin`）、ninja 1.11.1、Python 的 mako 1.3.2、pkg-config 1.8.1、bison 3.8.2、flex 2.6.4、glslang-tools 15.1.0 与 spirv-tools（电脑 WSL 实测，各工具的 `--version` 输出）。

### 要装的 Ubuntu 包

下表列出这套工具链的包与大小，已按此装在电脑的 WSL 里。查大小的命令是 `apt-get --print-uris -qq -o Debug::NoLocking=1 install <包>`。

| 包 | 大小（字节） | 用在哪一步 |
|---|---|---|
| meson 1.3.2 | 603,950 | 不用：mesa 26.0.8 要求 meson 1.4.0 以上 `[参考: mesa/src/mesa-26.0.8/meson.build:9]`；装的是 pip 的 1.12.1 |
| ninja-build 1.11.1 | 128,926 | 编译 |
| python3-mako 1.3.2 | 63,416 | 生成源码 |
| pkg-config 1.8.1（pkgconf 的包装） | 7,264 | 依赖探测 |
| pkgconf 1.8.1 与 pkgconf-bin、libpkgconf3 | 16,790 + 20,730 + 30,652 | pkg-config 的实现 |
| bison 3.8.2、libfl2、libfl-dev | 748,794 + 9,768 + 6,250 | 解析器（编 in-tree 编译器时要） |
| flex 2.6.4、m4 1.4.19 | 300,754 + 243,640 | 解析器（编 in-tree 编译器时要） |
| glslang-tools 15.1.0、spirv-tools | 2,394,874 + 4,410,456 | 着色器工具（zink 档与测试要用） |

合计 14 个文件、8,986,264 字节。meson 用 pip 的 1.12.1 装在 `~/.local/bin`，登录 shell 的 `PATH` 里有它。`python3 -c "import yaml"` 与 `import mako` 都通过。

交叉 C++ 编译器另查，3 个文件、14,824,766 字节：

| 包 | 大小（字节） | 用在哪一步 |
|---|---|---|
| g++-aarch64-linux-gnu 13.2.0 | 962 | 元包 |
| g++-13-aarch64-linux-gnu | 12,167,358 | `aarch64-linux-gnu-g++`，meson 的项目声明里有 C++ |
| libstdc++-13-dev-arm64-cross | 2,656,446 | 上面的依赖 |

两组合计 23,811,030 字节，另加 pip 的 meson。

### meson 交叉文件

`mesa/cross/linux-aarch64-gnu.txt` 的内容：

```
[binaries]
c     = 'aarch64-linux-gnu-gcc'
cpp   = 'aarch64-linux-gnu-g++'
ar    = 'aarch64-linux-gnu-ar'
strip = 'aarch64-linux-gnu-strip'

[properties]
needs_exe_wrapper = true

[host_machine]
system     = 'linux'
cpu_family = 'aarch64'
cpu        = 'aarch64'
endian     = 'little'
```

`needs_exe_wrapper = true`：x86_64 的电脑不装 qemu，无法运行 aarch64 程序，测试在开发板上运行。`cpu` 写 `aarch64` 而不是 `cortex-a76`，ICD 清单的文件名才是 `panfrost_icd.aarch64.json`；这一项不产生 `-mcpu`，代码按 ARMv8.0 基线生成（`mesa/cross/aarch64-clangcl.txt` 中 `[host_machine]` 的注释）。

`libdir` 不由交叉文件决定：Debian 与 Ubuntu 把 meson 的缺省值打成 `lib/<多架构三元组>`，本机 x86_64 实测是 `lib/x86_64-linux-gnu`，aarch64 档没有实测，按同一规则应为 `lib/aarch64-linux-gnu` [推断]。命令里要显式给 `--libdir=lib`，安装路径才是 `/usr/lib`。

另有一份 x86_64 的交叉文件 `mesa/cross/linux-x86_64-gnu.txt`，在电脑上核对构建用：

```
[binaries]
c     = 'gcc'
cpp   = 'g++'
ar    = 'ar'
strip = 'strip'

[properties]
needs_exe_wrapper = false

[host_machine]
system     = 'linux'
cpu_family = 'x86_64'
cpu        = 'x86_64'
endian     = 'little'
```

这一档只是把本机工具链固定成目标工具链，把产物与 Windows 构建分开。`needs_exe_wrapper = false` 表示目标程序能在电脑上直接运行；产物不打包进驱动包。

### meson 选项

选项组照 Windows 档（`mesa/build.ps1` 的第 3 步 meson setup），只把 `-Dplatforms=windows` 换成空、去掉 Windows 专用的 `panthor-win`，并加 Linux 来宾的后端选项。这一档同时编 PanVK 与 zink（OpenGL ES 经 Vulkan，见 [OpenGL（zink）](../zink/README.md)）：

```
meson setup <构建目录> <mesa 源码树> \
  --cross-file mesa/cross/linux-aarch64-gnu.txt --prefix=/usr --libdir=lib \
  -Dplatforms= -Dvulkan-drivers=panfrost -Dgallium-drivers=zink -Dopengl=true \
  -Dgles1=disabled -Dgles2=enabled -Degl=enabled -Dglvnd=disabled -Dgbm=disabled -Dglx=disabled \
  -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system \
  -Dpan-precomp-dir=<预生成产物目录> \
  -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled \
  -Dexpat=disabled -Dxmlconfig=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
  -Dperfetto=false -Dbuild-tests=false -Dvulkan-layers= -Dtools= -Dvideo-codecs= \
  -Dgallium-va=disabled -Dvulkan-manifest-per-architecture=true \
  -Dpanthor-linux-guest=enabled \
  "-Dc_args=<前缀映射>" "-Dcpp_args=<前缀映射>"
```

| 选项 | 为什么 |
|---|---|
| `-Dplatforms=`、`-Dglx=disabled`、`-Dgbm=disabled` | 来宾没有显示服务，只用 headless；不编 X、Wayland、DRM 平台文件。打开 EGL 时 mesa 自动加入 surfaceless 平台，`platforms` 不必也不能写它 |
| `-Dgallium-drivers=zink`、`-Dopengl=true`、`-Degl=enabled`、`-Dgles2=enabled` | 同一档出 zink 与 EGL、OpenGL ES 2 的库；PanVK 照编，配置不变（仍定义 `PAN_WDDM`，不定义 `HAVE_LIBDRM`）。mesa 为这一档调整的三处构建条件见 [OpenGL（zink）](../zink/README.md)的"构建" |
| `-Dglvnd=disabled` | 来宾不装 libglvnd，产物自带 `libEGL.so.1` |
| `-Dzlib=disabled`、`-Dzstd=disabled` | 不下载 zlib 与 zstd 的源码；`with_compression` 关掉后必须关 `shader-cache` `[参考: mesa/src/mesa-26.0.8/meson.build:1686-1691]` |
| `-Dexpat=disabled`、`-Dxmlconfig=disabled` | 不下载 expat；不读 `drirc` |
| `-Dllvm=disabled` | PanVK 不用 LLVM |
| `-Dmesa-clc=system -Dprecomp-compiler=system -Dpan-precomp-dir=<预生成产物目录>` | `with_panfrost_vk` 会把 CLC 打上（`with_driver_using_cl`），与 `-Dllvm=disabled` 冲突时报 `CLC requires LLVM`。给 `pan-precomp-dir` 后不找系统的 `mesa_clc`/`vtn_bindgen2`，也不编 CLC。出处：mesa 顶层 `meson.build` 的 `with_driver_using_cl` 列表与 `CLC requires LLVM` 检查是上游代码；`pan-precomp-dir` 的判断是本项目加在同一文件 `mesa-clc` 为 `system` 一段的几行 |
| `-Dvulkan-manifest-per-architecture=true` | 产出 `panfrost_icd.aarch64.json`，`library_path` 是绝对路径 `[参考: mesa/src/mesa-26.0.8/src/vulkan/util/vk_icd_gen.py:69-85]` |
| `--prefix=/usr --libdir=lib` | `library_path` 取 `<prefix>/<libdir>` `[参考: mesa/src/mesa-26.0.8/meson.build:2439-2443]`。`libdir` 必须显式给 `lib`，缺省值在 Debian 与 Ubuntu 上是 `lib/<多架构三元组>`；给了才得到 `/usr/lib/libvulkan_panfrost.so`，ICD 装到 `/usr/share/vulkan/icd.d` |
| `-Dpanthor-linux-guest=enabled` | 新选项（feature，缺省 disabled）：把系统按非 KMS/DRM 处理，`dep_libdrm` 落 `null_dep`、不定义 `HAVE_LIBDRM`；kmod 只编 WDDM 一侧的四个文件，不编 DRM 后端、KMT 与 D3DDDI 传输、ETW |
| `-Dc_args`、`-Dcpp_args` 的 `-ffile-prefix-map` | 断言文本中的 `__FILE__` 按编译命令行的路径展开，源码树在 `/mnt/<盘符>/` 下时本机路径会写入随包发布的库。映射去除源码树的前缀（相对与绝对两种形式），契约头目录替换为 `driver/`，预生成产物目录替换为 `pregen/`；脚本收集产物时再次检查，仍有 `/mnt/` 路径时以退出码 6 停止 |

`-Dpanthor-linux-guest` 的类型是 feature，命令行取值是 `enabled` 或 `disabled`，不能写 `true`。

这一档与其余档一样按 `-Werror=missing-prototypes` 编译，不降级：来宾档编到的非静态函数在定义之前都有原型（例如 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_shared_priv_check_d3d_open` 声明在 `pan_wddm_kmod_priv.h`）。各类函数的原型放在哪里，见 [testing.md](testing.md) 的"gcc 下的缺原型检查"。

### 构建脚本与产物

`tools/wsl/build-panvk-linux.ps1` 是这一档的入口。它由脚本位置定位仓库根目录，取 `mesa/cross/linux-aarch64-gnu.txt` 与 `mesa/pregen`，把源码树、构建目录、产物目录、契约头目录与同目录的 `vkcompute-linux.c`、`glprobe-linux.c` 经 `wslpath` 换成 WSL 路径，再调同目录的 `build-panvk-linux.sh`。契约头目录缺省是仓库的 `driver/`（`-DriverDir` 可改），每次都以 `-Drk3588gpu-driver-dir` 传给 `meson setup`，原因见[测试](testing.md)"aarch64 来宾档的 meson 构建"一节的参数表之后。`.sh` 依次运行 `meson setup`、`ninja`，复制产物并核对 `.so` 的 `Machine` 与清单的 `library_path`，编计算程序，再收 GL 库、编 GL 探针。

第二次起用 `meson setup --reconfigure`。meson 在构建目录里记下首次配置时交叉文件的绝对路径（`meson-private/cmd_line.txt` 的 `cross_file`），`--reconfigure` 先读这份文件；换了仓库位置（旧路径已删或不是本次的交叉文件）时，脚本改用 `meson setup --wipe`：同一构建目录清空后按本次参数重新配置，代价是全部重编一次。

- 源码树缺省取 `mesa/src/mesa-26.0.8`（`mesa/src/` 下另有与当前分支同名的 `mesa-<分支>` 时先取它）；也可用 `-MesaSrc` 指定。
- 构建目录放在 Linux 文件系统上，缺省 `/root/vrt-lnx-aarch64`；可用 `-BuildDir` 改。
- 产物复制到仓库的 `out/linux-aarch64/`（`-OutDir` 可改）：`libvulkan_panfrost.so` 与 `panfrost_icd.aarch64.json`。打包脚本从这里读，不用 WSL 构建目录里的文件。复制后对产物目录里的那一份 `.so` 执行 `aarch64-linux-gnu-strip --strip-unneeded`，构建目录里保留未 strip 的原件；体积从约 108 MB 降到约 16 MB，`readelf` 仍为 `AArch64`，清单的 `library_path` 不变。
- 同一脚本把 `tools/wsl/vkcompute-linux.c` 编到 `out/linux-aarch64/tests/vkcompute-linux`（`aarch64-linux-gnu-gcc -I <源码树>/include`）。程序经 `dlopen("libvulkan.so.1")` 取入口，编译时仍用 mesa 树的 `include/vulkan` 头，链接只需 `libdl`。它不 strip；打包时复制到驱动包根目录（文件名 `vkcompute-linux`），供在开发板上核对。
- GL 库收到 `out/linux-aarch64/gl/`：`libEGL.so.1`、`libGLESv2.so.2`、`libgallium-<mesa 版本>.so`，文件名取各库的 SONAME（构建目录里是带完整版本号的文件与符号链接，驱动包只能带普通文件），复制后 strip 并核对 `Machine` 为 `AArch64`。收之前先清空 `gl/`，换 mesa 版本后不留旧的 `libgallium`。GL 探针 `tools/wsl/glprobe-linux.c` 编到 `out/linux-aarch64/tests/glprobe-linux`。打包时这四件进 wddm 一份，见 [OpenGL（zink）](../zink/README.md)。
- 成功末行 `PANVK-LINUX-BUILD: OK <产物目录>`，退出码 0（`.ps1` 另核两个测试程序、`gl/` 的两件固定名与正好一份 `libgallium-*.so`）；失败末行 `PANVK-LINUX-BUILD: FAIL stage=<步骤> exit=<码>`（`.sh` 以非 0 退出）或 `PANVK-LINUX-BUILD: FAIL stage=<步骤> reason=<原因> path=<对象>`（`New-Item`、`wslpath` 或 `wsl.exe` 抛异常，原始错误文本附在 `detail=` 之后），退出码 1。

从 Git Bash 调用时，命令行里的 Linux 路径要加 `MSYS_NO_PATHCONV=1`，否则会被当成 Windows 路径改写；在 PowerShell 里不用。

## 依赖库

| 库 | 能不能不要 | 结论 |
|---|---|---|
| libdrm | 能 | 来宾档不编 DRM 后端，`dep_libdrm` 落 `null_dep`、不定义 `HAVE_LIBDRM`。`pan_kmod.h` 在来宾档包含 `util/libdrm.h` 的无 libdrm 替身，给出 `drmVersion`、`drmDevicePtr` 与 `drmGetDevices2` 等内联桩。PanVK 引用的 `drm-uapi/drm_fourcc.h` 在源码树 `include/drm-uapi/` 里 `[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_afbc.h:15]`，不需要 `libdrm-dev:arm64` |
| zlib | 能 | `-Dzlib=disabled`。不用压缩缓存 |
| expat | 能 | `-Dexpat=disabled -Dxmlconfig=disabled` |
| libdrm 的同步对象 | 能 | 同步用 `vk_wddm_sync`，见 [kmod dxg 后端的设计](../kmod-dxg/design.md)。PanVK 里 `drmSyncobj*` 的分支按 `PAN_WDDM` 关掉：系统里没有这些符号，编到就会停在隐式声明 |

### 要下载源码的 wrap

| wrap | 源码地址 | 版本 | 本档 |
|---|---|---|---|
| `zlib.wrap` | `http://zlib.net/fossils/zlib-1.3.1.tar.gz` | 1.3.1 | 不用 |
| `expat.wrap` | `https://github.com/libexpat/libexpat/releases/download/R_2_5_0/expat-2.5.0.tar.xz` | 2.5.0 | 不用 |
| `libdrm.wrap` | `https://dri.freedesktop.org/libdrm/libdrm-2.4.123.tar.xz` | 2.4.123 | 不用 |
| `DirectX-Headers.wrap` | `https://github.com/microsoft/DirectX-Headers.git` | v1.618.1 | 不用：`D3DKMT` 结构自己声明。源码已在 `subprojects/DirectX-Headers-1.0` |

结论：本档不下载任何 mesa wrap。`subprojects/DirectX-Headers-1.0` 里已有 DirectX-Headers 源码（被 `.gitignore` 忽略），其余 wrap 只有描述文件（`mesa/src/mesa-26.0.8/subprojects/` 下的 `*.wrap` 与 `DirectX-Headers-1.0/` 目录）。

## Windows 构建用的补丁哪些要用

本项目 mesa 派生源码树相对上游 26.0.8 的改动见 [mesa 构建区](../../../../mesa/README.md#1.%20概述)。Linux 档用同一棵源码树，不另打补丁；下表说明哪些改动会进 Linux 构建。

| 补丁组 | 内容 | 本档 |
|---|---|---|
| 0001～0006 | libdrm 与 `panthor-win` 的 meson 改动、`precomp` 目录 | 不用：Linux 用新选项 |
| 0007～0014 | Windows DLL 导出、Win32 WSI、build-id 用 SHA1、W1 的 fd | 不用：Linux 用 ELF build-id 与 headless WSI |
| 0015、0016 | clang-cl 的 `__atomic` 与 `packed` 写法 | 不用：gcc 原样接受 |
| 0017 | Windows 下仍定义 `HAVE_LIBDRM` | 不用：来宾档不定义 |
| 0018～0026 | Windows 的 POSIX 头与 MSVC ABI 修正 | 不用编：glibc 有原实现，相关分支只在 Windows 档编 |
| 0027 | `pan_kmod_dev_create` 的 Windows 分支 | 要用，并加 Linux 来宾分支 |
| 0028～0040 | panvk 的 WDDM 后端、`vk_wddm_sync`、时间戳校准 | 全用：这是 Linux 后端的基础 |
| 其余（D3D、D3D12、OpenCL、视频） | 其他大模块 | 不用 |

## ICD 的查找

WSL 用的是 Linux 的 Vulkan 加载器。这个加载器只读 ICD 清单文件，不读 Windows 的适配器键。依据是电脑 WSL 的加载器 `libvulkan.so.1.3.275`：它的字符串里有 `VK_DRIVER_FILES`、`VK_ICD_FILENAMES` 与 `vulkan/icd.d`，而 `/usr/share/vulkan/icd.d` 里 8 份 Mesa 清单都是同一形状的文件（电脑 WSL 实测，`strings` 与 `ls` 的输出）。Windows 加载器的做法见 [Vulkan 加载器与 ICD](../../../external/vulkan-loader/README.md)：它按适配器键下的 `VulkanDriverName` 找清单。

| 规则 | 行为 | 依据 |
|---|---|---|
| 环境变量 | 设了 `VK_DRIVER_FILES`（新名）或 `VK_ICD_FILENAMES`（旧名）时，只读它指向的清单 | 电脑 WSL 实测：`libvulkan.so.1.3.275` 里有这两个名字与 `vulkan/icd.d` 路径串 |
| 系统目录 | 读 `/usr/share/vulkan/icd.d/*.json` 与 `/etc/vulkan/icd.d/*.json`。电脑的 WSL 两个目录都在，`/etc/vulkan/icd.d` 为空，`/usr/share/vulkan/icd.d` 里有 8 份 Mesa 清单 | 电脑 WSL 实测（`ls`） |
| 清单内容 | `file_format_version`、`ICD.library_path`、`ICD.api_version`。绝对路径直接加载 | 电脑 WSL 实测：`/usr/share/vulkan/icd.d/nouveau_icd.json` 的内容 |
| 适配器键一路 | Linux 加载器不采用这一路。电脑 WSL 的两块适配器（Intel 与 NVIDIA）都有 `VulkanDriverName`（`REG_SZ`），值是 Windows 驱动的清单路径（例如 Intel 的 `igvk64.json`），不是 Linux 能加载的 ICD | [探针的测试](../wsl-probe/testing.md#驱动名值的类型) |
| 厂商的做法 | NVIDIA 的 Linux 库放在 `/usr/lib/wsl/lib/`，驱动库在 `/usr/lib/wsl/drivers/nv_dispig.inf_amd64_<哈希>/`；适配器键只登记 OpenGL 驱动名 `nvoglv64.dll`。在电脑 WSL 上，Vulkan 不在这条路上 | 电脑 WSL 实测：`dxgprobe` 原文与 `/usr/lib/wsl/lib` 的文件列表 |

微软对 WSL 里 Vulkan ICD 该装在哪里的规定：未查到（已核对仓库的虚拟化文档与电脑 WSL 的 Vulkan 清单目录）。开发板上的确认方法：装好清单后运行

```
VK_LOADER_DEBUG=driver wsl.exe -d Ubuntu-24.04 -- vulkaninfo --summary
```

看加载器是否打印本清单的路径与 `libvulkan_panfrost.so`，再看 `deviceName` 是不是本 GPU。

## 打包

### 驱动包与 INF 要多放的文件

| 文件 | 来源 | 放在哪 | 理由 |
|---|---|---|---|
| `libvulkan_panfrost.so` | 交叉构建的产物目录 `out/linux-aarch64/` | 驱动包的驱动库目录（INF 的 `Gpu_CopyFiles` 拷到 `%13%`），安装脚本再拷进来宾 | 驱动包是板上唯一的文件来源；`/usr/lib/wsl/drivers` 在来宾里只读，路径里还有安装时才知道的哈希 |
| `panfrost_icd.linux.aarch64.json` | 同一产物目录的 `panfrost_icd.aarch64.json`，收件时改名，内容原样：`library_path` 已是 `/usr/lib/libvulkan_panfrost.so`（构建时给了 `--prefix=/usr --libdir=lib`，见上面的 meson 选项） | 驱动包的驱动库目录（INF 的 `Gpu_CopyFiles` 拷到 `%13%`），安装脚本再拷进来宾 | 与 Windows 的清单分开命名，两份都在驱动库目录时不混淆 |
| `install-panvk-linux.ps1` | 本仓库 `tools/wsl/` | 驱动包根目录（`tools/build.ps1` 收件），随包上板 | 驱动包是板上唯一的文件来源；在包根执行，把上面两个文件拷进发行版 |
| `vkcompute-linux` | 交叉构建的产物目录 `out/linux-aarch64/tests/` | 驱动包根目录（`tools/build.ps1` 收件），文件名不变 | 板上核对来宾里的 Vulkan；进来宾时可用 `/mnt/<盘符>/<包目录>/vkcompute-linux` 直接运行，或先 `install` 到 `/usr/local/bin` |
| `libEGL.so.1`、`libGLESv2.so.2`、`libgallium-<mesa 版本>.so`、`glprobe-linux` | 产物目录的 `gl/` 与 `tests/glprobe-linux` | 驱动包的驱动库目录（同 `.so`），`install-panvk-linux.ps1 -WithGl` 再装进来宾 | 来宾的 OpenGL ES（zink）与它的探针；`gl/` 不在时不带，INF 的这几行在盖章时去掉。核对与文件名规则见 [OpenGL（zink）](../zink/README.md) |

`tools/build.ps1` 在组包的第 3 段（只对 wddm 变体）把 `.so` 与清单收进 `wddm\`。收件与其它载荷同在 inf2cat 之前，因此也进根 `SHA256SUMS`，并随包装进驱动库目录。同一段还把 `install-panvk-linux.ps1` 与 `vkcompute-linux` 收到**包根**：两者不进 `wddm\`、不进 INF，只随包上板；缺件时按板脚本的规则记入 `missing` 并打 `WARNING`，不静默跳过。收件时核对：

- 两个文件都在。缺任一件即停：`FAILED: Linux guest ICD: path=<产物目录> field=<文件名> value=missing`，不静默跳过。
- `.so` 的 ELF 头：64 位、小端、`ET_DYN`、机器类型 `EM_AARCH64`（183），且不小于 1 MiB。不符即停，日志写出大小与各字段的取值。
- 清单的 `ICD.library_path` 为 `/usr/lib/libvulkan_panfrost.so`。不符即停并写出取值，不改写：来宾按这个绝对路径加载。

INF 只改两处：`[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各加这两行（`driver/rk3588gpu.inf` 的这两节）。不要在 `[Gpu_Software_AddReg]` 里登记它们：Windows 不加载这两个文件，它们只是载荷。

### 装进来宾的位置

| 文件 | 来宾里的路径 | 说明 |
|---|---|---|
| `.so` | `/usr/lib/libvulkan_panfrost.so` | 由清单的绝对路径加载，不需要 `ldconfig` |
| 清单 | `/usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json` | 加载器按目录读 |
| GL 三件 | `/usr/lib/rk3588gpu-gl/` | 只在给 `-GlDir` 或 `-WithGl` 时装；本项目自己的目录，运行时用 `LD_LIBRARY_PATH` 指它 |
| `glprobe-linux` | `/usr/local/bin/glprobe-linux` | 同上，权限 755 |

安装脚本 `tools/wsl/install-panvk-linux.ps1` 在板上执行（从驱动包根目录运行）。它取驱动库目录的办法照[来宾虚拟机搭建](../../platform/guest-vm/README.md)：从服务键 `rk3588gpu` 的 `ImagePath` 取目录名（`tools/virt/new-guest-vm.ps1` 的 `Get-DriverStoreInfo` 与 `Get-DriverStoreDirName`），不解析 `pnputil` 的本地化输出。`-Distro` 不写时取 WSL 的缺省发行版（`wsl.exe -l -v` 里带 `*` 的那一行）；`-ImagePath` 只用来自测注入，板上不写，仍读服务键；`-DryRun` 只列两条命令并退出 0，不查 WSL、不读注册表。脚本用 `--exec` 直传参数，不经默认 shell；`<store>` 是解析出的目录名，实际执行的是：

```powershell
wsl.exe -d Ubuntu-24.04 --exec install -D -m 644 "/usr/lib/wsl/drivers/<store>/libvulkan_panfrost.so" /usr/lib/libvulkan_panfrost.so
wsl.exe -d Ubuntu-24.04 --exec install -D -m 644 "/usr/lib/wsl/drivers/<store>/panfrost_icd.linux.aarch64.json" /usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json
```

成功末行 `RESULT distro=<名> store=<目录名> so=/usr/lib/libvulkan_panfrost.so icd=/usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json exit=0`，退出码 0。失败写对象、字段与取值并退出 1：读服务键失败为 `FAIL stage=store key=<服务键> field=ImagePath value=<key-missing|read-failed|value-missing|empty|format>`；`install` 非 0 为 `FAIL stage=install file=<源文件> target=<目标> field=exit value=<码>`，wsl.exe 的错误文本附在 `detail=` 之后。

驱动包根目录带 `install-panvk-linux.ps1` 与 `vkcompute-linux`，驱动库目录里带 `.so` 与清单：板上只从包取文件，不再从构建机另拷。先装 WSL 与发行版、开监控程序与 `GpuPv`，再到包根运行安装脚本；计算程序从包根装进来宾后运行。命令与判据见[在板上安装 WSL 与发行版](../reference.md#在板上安装%20WSL%20与发行版)的第 21、23 步。

## 未验证

- x86_64 档整棵 PanVK 的构建：选项、`null_dep` 与 kmod 的四个文件都已编过；PanVK 里仍残留按 `_WIN32` 判断的 DRM 分支（`jm/` 与 `csf/` 的 `drmIoctl`/`drmSyncobj*`），这些分支改成 `PAN_WDDM` 之前整树停在链接前的编译。详见 [testing.md](testing.md)。
- 加载器版本 1.3.275 与 ICD 声明 `api_version 1.4` 的搭配。电脑的 `/usr/share/vulkan/icd.d` 里已有声明 1.4.318 的 Mesa 清单，说明清单能被装进去；实际调用未验证。
- INF 把 Linux 的 `.so` 当普通载荷拷贝是否被驱动签名或安装流程拒绝。判据：板上装包后驱动库目录里两个文件都在，Windows 设备管理器无报错。
