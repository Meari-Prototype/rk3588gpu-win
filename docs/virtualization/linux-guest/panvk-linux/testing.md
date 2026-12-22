# PanVK 的 Linux 构建与打包：测试

上级：[PanVK 的 Linux 构建与打包](README.md)。做法与选项的含义见 [design.md](design.md)。

## x86_64 来宾档的 meson 构建

用途：在电脑的 WSL（Ubuntu 24.04，x86_64）里用新选项编一棵面向 Linux 的源码树，核对 kmod 的 WDDM 一侧能编进来、DRM 后端与 libdrm 不进构建。这一档不打包。

命令（构建目录放在 Linux 的文件系统上，源码树可以仍在 `/mnt`）：

```sh
export PATH="$HOME/.local/bin:$PATH"
MESA_SRC=<mesa 源码树>
CROSS=<主仓库>/mesa/cross/linux-x86_64-gnu.txt
PRE=<主仓库>/mesa/pregen
BUILD=<构建目录>

meson setup "$BUILD" "$MESA_SRC" \
  --cross-file "$CROSS" --prefix=/usr --libdir=lib \
  -Dplatforms= -Dvulkan-drivers=panfrost -Dgallium-drivers= -Dopengl=false \
  -Dgles1=disabled -Dgles2=disabled -Degl=disabled -Dgbm=disabled -Dglx=disabled \
  -Dllvm=disabled -Dmesa-clc=system -Dprecomp-compiler=system \
  -Dpan-precomp-dir="$PRE" \
  -Dshader-cache=disabled -Dzlib=disabled -Dzstd=disabled \
  -Dexpat=disabled -Dxmlconfig=disabled -Dvalgrind=disabled -Dlibunwind=disabled \
  -Dperfetto=false -Dbuild-tests=false -Dvulkan-layers= -Dtools= -Dvideo-codecs= \
  -Dgallium-va=disabled -Dvulkan-manifest-per-architecture=true \
  -Dpanthor-linux-guest=enabled

ninja -C "$BUILD"
```

判据：

- `meson setup` 退出 0，摘要里 `panthor-linux-guest : enabled`、`libdir : lib`。
- `ninja` 退出 0，产出 `src/panfrost/vulkan/libvulkan_panfrost.so`，`file` 显示 `ELF 64-bit LSB shared object, x86-64`。
- 编译选项里有 `-DPAN_WDDM`、没有 `-DHAVE_LIBDRM`；`src/panfrost/lib/kmod/libpankmod_lib.a` 里有 `pan_kmod.c`、`pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c`、`pan_wddm_kmod_video.c`、`pan_wddm_kmod_video_core.c`、`pan_wddm_kmod_resid.c`、`pan_wddm_fence.c`、`pan_wddm_xport_dxcore.c`、`pan_wddm_xport_enum.c` 九个成员，没有 `panfrost_kmod.c`、`panthor_kmod.c`。
- 本档改到的行 0 条 warning；全量构建的其余 warning 都在既有代码，分布见下。

最近一次结果：

```
meson setup 退出 0（panthor-linux-guest : enabled）
libpankmod_lib.a 成员：pan_kmod.c.o pan_wddm_kmod.c.o pan_wddm_kmod_submit.c.o
                       pan_wddm_kmod_video.c.o pan_wddm_kmod_video_core.c.o
                       pan_wddm_kmod_resid.c.o pan_wddm_fence.c.o
                       pan_wddm_xport_dxcore.c.o pan_wddm_xport_enum.c.o
编译命令里 -DPAN_WDDM 有（852 处）、-DHAVE_LIBDRM 无（0 处）
ninja 退出 0（全量重建 984 步）
src/panfrost/vulkan/libvulkan_panfrost.so 产出（131,332,856 字节），file 显示
  ELF 64-bit LSB shared object, x86-64, version 1 (SYSV), dynamically linked, BuildID[sha1]=…
```

全量重建剩 2 条 warning，都在上游 `src/util/anon_file.c` 的 `asprintf`（`-Wunused-result`，214、216 行）；本仓库的代码 0 条，四类告警的来源与现状如下：

- `-Wmultichar` 0 条：契约头 `driver/rk3588gpu_wddm.h` 的魔数是四字符常量（`RKG_*_PRIV_MAGIC`，每一处使用各报一条，起点上是 190 条）。契约头是内核与用户态共用的头，不改写法；`src/panfrost/lib/kmod/meson.build` 与 `src/panfrost/vulkan/meson.build` 只给来宾档加 `-Wno-multichar`（Windows 档的 clang-cl 与 MSVC 不报这条告警），两个文件各写一条注释说明原因。三种编译器对四字符常量取同一个值：首字符放在最高字节，`pan_wddm_kmod.c` 有一条 `_Static_assert` 把 `RKG_SUB_PRIV_MAGIC`（`'SKGR'`）钉成 `0x534B4752`，本文件的 Windows 档与来宾档都编，MSVC、clang-cl 与 gcc 都核这一条。
- `-Wmaybe-uninitialized` 0 条：`csf/panvk_vX_bind_queue.c` 的 `panvk_bind_queue_op_wait_all` 在等待个数为 0 时提前返回，`STACK_ARRAY` 的两个栈数组不再被报。
- `-Wdangling-pointer=` 0 条：`pan_wddm_kmod_resid.c` 的三个入口在调用方不给计数时改指本函数的清零结构，不再取复合字面量的地址——那个临时量的生命期到 `if` 的块结束就没了，之后写它是悬空访问。
- `-Wmissing-prototypes` 0 条：来宾档按 `-Werror=missing-prototypes` 编译，编到的非静态函数在定义之前都有原型。

整树编过的前提是 PanVK 里与 WDDM 有关的 `_WIN32` 都写成 `PAN_WDDM`：`jm/panvk_vX_event.c`、`jm/panvk_vX_gpu_queue.c`、`csf/panvk_vX_bind_queue.c`、`csf/panvk_vX_gpu_queue.c` 的 `drmIoctl`/`drmSyncobj*` 按 `_WIN32` 编时，来宾档没有 libdrm，停在隐式声明。来宾档走 WDDM 一侧（CSF 的组/提交/tiler heap/等待与信号、绑定队列的同步三步、事件桩）。

同一档编进来的 PanVK 文件：`vk_wddm_sync.c`、`panvk_wddm_sync_glue.c`（`src/panfrost/vulkan/meson.build` 的条件是 `windows or with_panthor_linux_guest`），`vk_wddm_sync.h` 在非 Windows 档包含 `pan_wddm_abi.h` 而不是 Windows SDK 头。

## aarch64 来宾档的 meson 构建

用途：在电脑的 WSL 里交叉编出上板用的 `libvulkan_panfrost.so` 与 ICD 清单。构建目录放在 Linux 的文件系统上（缺省 `/root/vrt-lnx-aarch64`），源码树可以仍在 `/mnt`，避免编译中间文件经 9p 读写。

命令（在仓库里执行；脚本由自身位置定位仓库根目录）：

```sh
pwsh -NoProfile -File tools/wsl/build-panvk-linux.ps1 [-MesaSrc <源码树>] [-DriverDir <契约头目录>] [-BuildDir <WSL 目录>] [-OutDir <目录>] [-Distro <名>]
```

参数：

| 参数 | 缺省 | 说明 |
|---|---|---|
| `-MesaSrc` | `mesa/src/mesa-26.0.8`（`mesa/src/` 下另有与当前分支同名的 `mesa-<分支>` 时先取它） | mesa 源码树 |
| `-DriverDir` | 仓库的 `driver/` | 共享契约头 `rk3588gpu_wddm.h`、`rk3588gpu_uapi.h` 所在的目录，以 `-Drk3588gpu-driver-dir` 传给 `meson setup`；目录里没有 `rk3588gpu_wddm.h` 时脚本不调 WSL，末行 `PANVK-LINUX-BUILD: FAIL stage=none reason=contract-header-not-found path=<文件>` |
| `-BuildDir` | `/root/vrt-lnx-aarch64` | 构建目录，放在 WSL 的 Linux 文件系统上；同时构建几份源码时各用一个目录 |
| `-OutDir` | `<仓库>/out/linux-aarch64` | 产物目录 |
| `-Distro` | `Ubuntu-24.04` | WSL 发行版 |

为什么要传契约头目录：mesa 顶层 `meson.build` 的 `rk3588gpu-driver-dir` 为空时取源码树上三级的 `driver/`。源码树在 `mesa/src/` 下时上三级是仓库根目录；源码树放在别处时取到的不是本仓库的契约头，来宾档会缺定义编不过。脚本每次都传这一项（`--reconfigure` 与 `--wipe` 两条路径都按本次的值），构建目录原先记的目录与本次不同时以本次为准，并在 `meson setup` 之前输出一行 `PANVK-LINUX-BUILD: setup driver-dir changed prev=<原先的目录，没有记过时为 none> now=<本次的目录>`。原先的值取自构建目录 `meson-private/cmd_line.txt` 的 `rk3588gpu-driver-dir = <路径>` 一行。

脚本取 `mesa/cross/linux-aarch64-gnu.txt` 与 `mesa/pregen`，把源码树、契约头目录、构建目录与产物目录经 `wslpath` 换成 WSL 路径后调 `build-panvk-linux.sh`。meson 选项见 [design.md](design.md) 的"meson 选项"，只把交叉文件换成 aarch64 版本；`ninja` 之后把 `src/panfrost/vulkan/libvulkan_panfrost.so` 与 `panfrost_icd.aarch64.json` 复制到 `<仓库>/out/linux-aarch64/`，供打包脚本读取。复制后对产物目录里的 `.so` 执行 `aarch64-linux-gnu-strip --strip-unneeded`（构建目录里保留未 strip 的原件）。第二次起脚本用 `meson setup --reconfigure`；构建目录记录的交叉文件与本次不同时改用 `--wipe`。这一档同时编 zink，GL 三件收到 `<仓库>/out/linux-aarch64/gl/`，GL 探针编到 `tests/glprobe-linux`。

判据与核对命令：

```sh
OUT=<仓库>/out/linux-aarch64
aarch64-linux-gnu-readelf -h "$OUT/libvulkan_panfrost.so" | grep Machine
sed -n 's/.*"library_path".*/&/p' "$OUT/panfrost_icd.aarch64.json"
```

- `pwsh` 退出 0，末行 `PANVK-LINUX-BUILD: OK <产物目录>`。
- `Machine` 为 `AArch64`。
- `library_path` 为 `/usr/lib/libvulkan_panfrost.so`。
- 产物目录里的 `.so` 已 strip，`readelf -h` 仍显示 `AArch64`；未 strip 的原件在构建目录。
- `gl/` 下有 `libEGL.so.1`、`libGLESv2.so.2` 与正好一份 `libgallium-<mesa 版本>.so`，各行 `machine=AArch64`；`tests/` 下有 `glprobe-linux`。
- 配置不变：构建目录的 `build.ninja` 含 `-DPAN_WDDM`、不含 `-DHAVE_LIBDRM`；meson 摘要 `EGL Drivers: builtin:egl_dri2`、`Platforms: surfaceless`。

电脑实测记录：

| 日期 | 源码 | 结果 |
|---|---|---|
| 2026-11-12 | PanVK 与 zink 合一档，mesa 26.0.8（本项目分支） | 退出 0；`libvulkan_panfrost.so` strip 后 16,752,048 字节；`gl/`：`libEGL.so.1` 396,360、`libGLESv2.so.2` 67,360、`libgallium-26.0.8.so` 19,282,216 字节，均为 AArch64；`build.ninja` 含 `-DPAN_WDDM` 1316 处、`-DHAVE_LIBDRM` 0 处 |
| 2026-12-03 | 同一档，`-Wmissing-prototypes` 不降级；改 `panvk_shader.h` 之后的增量构建，重编 147 个目标 | 退出 0；`libvulkan_panfrost.so` strip 后 18,849,552 字节；`gl/`：`libEGL.so.1` 396,360、`libGLESv2.so.2` 67,360、`libgallium-26.0.8.so` 19,347,784 字节，均为 AArch64；`tests/vkcompute-linux` 为 `ELF 64-bit LSB pie executable, ARM aarch64`；`build.ninja` 含 `-DPAN_WDDM` 1373 处、`-DHAVE_LIBDRM` 0 处；重编的目标共 6 条 warning，都是没改的 `csf/panvk_vX_bind_queue.c` 报的 `-Wmaybe-uninitialized` |
| 2026-12-04 | 同一档，改 `csf/panvk_vX_bind_queue.c` 的等待一步（`STACK_ARRAY` 之前按计数为 0 提前返回）之后的增量构建，重编 3 个目标加链接 | 退出 0；`libvulkan_panfrost.so` strip 后 18,849,552 字节；`gl/`：`libEGL.so.1` 396,360、`libGLESv2.so.2` 67,360、`libgallium-26.0.8.so` 19,347,784 字节，均为 AArch64；`tests/` 的两件照常产出；重编的目标 0 条 warning |
| 2026-12-22 | 以同一份源码重新编译随包的 2026-11-12 版库两次：一次使用原路径，一次加入 `-ffile-prefix-map` | 使用原路径时，六个文件与随包的文件逐字节相同。加入映射后，产物中没有 `/mnt/` 路径；四个库的 `.text` 大小与指令条数不变，去除地址与立即数后的反汇编相同；`vkcompute-linux`、`glprobe-linux` 与 ICD 清单逐字节不变。未在来宾中运行 |

最近一次输出：

```
PANVK-LINUX-BUILD: stage=setup exit=0
PANVK-LINUX-BUILD: stage=ninja exit=0
PANVK-LINUX-BUILD: stage=collect out=<产物目录>
PANVK-LINUX-BUILD: strip size build=131148024 out=18849552
PANVK-LINUX-BUILD: readelf machine=AArch64
PANVK-LINUX-BUILD: icd library_path=/usr/lib/libvulkan_panfrost.so
PANVK-LINUX-BUILD: stage=testprog exit=0
PANVK-LINUX-BUILD: gl file=libEGL.so.1 build_size=3893568 out_size=396360 machine=AArch64
PANVK-LINUX-BUILD: gl file=libGLESv2.so.2 build_size=212336 out_size=67360 machine=AArch64
PANVK-LINUX-BUILD: gl file=libgallium-26.0.8.so build_size=101253520 out_size=19347784 machine=AArch64
PANVK-LINUX-BUILD: stage=glprobe exit=0
PANVK-LINUX-BUILD: OK <产物目录>
```

`file` 显示 `ELF 64-bit LSB shared object, ARM aarch64`；计算程序的 `file` 显示 `ELF 64-bit LSB pie executable, ARM aarch64`。全量重建（1554 步）剩 2 条 warning，与 x86_64 档相同：都是上游 `src/util/anon_file.c` 的 `asprintf`（`-Wunused-result`），本仓库的代码 0 条；`-Wmultichar`、`-Wmaybe-uninitialized`、`-Wdangling-pointer=` 与 `-Wmissing-prototypes` 各 0 条，由来与处理见 x86_64 一节。从 Git Bash 调用时，命令行里的 Linux 路径要加 `MSYS_NO_PATHCONV=1`（或 `MSYS2_ARG_CONV_EXCL='*'`，两者等效）；在 PowerShell 里不用。

失败路径另行核对：`-Distro NoSuchDistro` 时 `wslpath` 转换失败，末行 `PANVK-LINUX-BUILD: FAIL stage=wslpath reason=wslpath-failed path=<待转换的路径> detail=...`，退出码 1；`detail` 是 wsl.exe 的错误文本，可读。

## 来宾里的计算程序

用途：在板上核对 PanVK 能建实例、取物理设备、建设备、建缓冲、提交一笔计算并读回结果。程序没有画面，不绘制任何内容。

`tools/wsl/vkcompute-linux.c` 由 `build-panvk-linux.sh` 用 `aarch64-linux-gnu-gcc -std=c11 -O2 -Wall -Wextra -Werror -I <源码树>/include` 编到 `out/linux-aarch64/tests/vkcompute-linux`。SPIR-V 内嵌在源码里（`local_size_x=64`，`data.v[i] = data.v[i] * 2 + 1`），不需要另放文件。程序经 `dlopen("libvulkan.so.1")` 取入口，来宾里不需要 Vulkan 开发包；编译时的头文件用 mesa 树的 `include/vulkan`。打包时复制到驱动包根目录（文件名 `vkcompute-linux`）。

命令（构建）：

```
pwsh -NoProfile -File tools/wsl/build-panvk-linux.ps1
file <仓库>/out/linux-aarch64/tests/vkcompute-linux
```

判据：构建退出 0，末行 `PANVK-LINUX-BUILD: OK <产物目录>`；`file` 显示 `ELF 64-bit LSB pie executable, ARM aarch64`；产物目录的 `tests/` 有 `vkcompute-linux`。

最近一次结果（电脑 WSL 交叉编译，运行留给板上）：

```
PANVK-LINUX-BUILD: stage=testprog exit=0
ELF 64-bit LSB pie executable, ARM aarch64, version 1 (SYSV), dynamically linked, interpreter /lib/ld-linux-aarch64.so.1
```

板上运行与判据见[在板上安装 WSL 与发行版](../reference.md#在板上安装%20WSL%20与发行版)的第 23 步：末行 `RESULT devices=1 queue_family=<队列族> words=256 pass=256 fail=0`，退出码 0。

## 安装脚本（DryRun）

用途：核对板上装 `.so` 与清单的两条 `install` 命令；`-DryRun` 不查 WSL、不读注册表，电脑上没有 WSL 与 `rk3588gpu` 服务键也能跑。

```
pwsh -NoProfile -File tools/wsl/install-panvk-linux.ps1 -DryRun
```

判据：退出 0，只输出两行，分别为

```
CMD wsl.exe -d <default> --exec install -D -m 644 /usr/lib/wsl/drivers/rk3588gpu.inf_arm64_<hash>/libvulkan_panfrost.so /usr/lib/libvulkan_panfrost.so
CMD wsl.exe -d <default> --exec install -D -m 644 /usr/lib/wsl/drivers/rk3588gpu.inf_arm64_<hash>/panfrost_icd.linux.aarch64.json /usr/share/vulkan/icd.d/panfrost_icd.linux.aarch64.json
```

`-Distro` 给出时命令里写该发行版名。板上实际运行（不带 `-DryRun`）从服务键取目录名，成功末行 `RESULT distro=… store=… so=… icd=… exit=0`；失败写 `FAIL stage=store key=… field=ImagePath value=…` 或 `FAIL stage=install file=… target=… field=exit value=…`，退出码 1。`-ImagePath` 是自测注入：给了就不读注册表，板上不写；不合格式时写 `FAIL stage=store field=ImagePath value=format imagepath=<原始取值>`，退出 1。

离线回归检查覆盖脚本语法、无 BOM、上述两条命令以及 `ImagePath` 解析：真实取值解析出 `rk3588gpu.inf_arm64_d5224e0122d4b74d`；没有驱动库目录段、哈希位数不够、目录段不是 `rk3588gpu.inf_arm64_`、只有文件名与空串都判不合格式并写出原始取值。

GL 一组的校验场景（直接用 `tools\wsl\install-wsl-panvk.ps1 -DryRun` 配合目录参数核对）：

- `-DryRun -GlDir <GL 产物目录>`：目录含四个产物文件名（`libEGL.so.1`、`libGLESv2.so.2`、`libgallium-26.0.8.so`、`glprobe-linux`）。输出 6 行：PanVK 两条，三件库各一条 `install -D -m 644 /mnt/<盘符>/…/<名> /usr/lib/rk3588gpu-gl/<名>`，探针一条 `install -D -m 755 … /usr/local/bin/glprobe-linux`。
- `-DryRun -WithGl -ImagePath <开发板实测取值>`：同样 6 行，源路径是 `/usr/lib/wsl/drivers/rk3588gpu.inf_arm64_d5224e0122d4b74d/<名>`；电脑上没有该驱动库目录，libgallium 写成 `libgallium-<version>.so`。
- 都不给：只有 PanVK 两行，不出现 `rk3588gpu-gl` 与 `glprobe`。
- `-GlDir` 与 `-WithGl` 同给：`FAIL stage=args field=GlDir,WithGl value=both (give one of them)`，退出 1。
- 目录里有两份 libgallium：`FAIL stage=gl … field=libgallium-*.so value=count=2 expected=1 names=…`，退出 1；目录缺 `libEGL.so.1`：`FAIL stage=gl … value=missing name=libEGL.so.1`，退出 1。

电脑实测：94 项检查全部通过，末行 `ALL PASSED`。

## 出包（组包）

用途：核对产物目录里的 `.so` 与清单进驱动包的驱动库目录，包内文件名与 `library_path` 正确。用户态驱动的四个输入按 [构建与打包](../../../install/package/build/README.md) 的第 8 步指定。

命令（在仓库里执行；脚本由自身位置定位仓库根目录与 `out/linux-aarch64/`）：

```
pwsh -NoProfile -File <仓库>\tools\build.ps1 `
  -UmdDll <UMD 包>\arm64\rk3588gpu_umd.dll -UmdX64Dll <UMD 包>\x64\rk3588gpu_umd_x64.dll -UmdX86Dll <UMD 包>\x86\rk3588gpu_umd_x86.dll `
  -VulkanPkg <mesa 包> -OpenClPkg <OpenCL 包>
```

判据：

- 主机自测末行 `SELFTEST: PASS`；两个变体各打 `msbuild (<变体>) ok: 0 errors, 0 warnings`。
- 日志有 `wddm linux-guest ICD: libvulkan_panfrost.so (ELF AArch64, <字节数> bytes) + panfrost_icd.linux.aarch64.json (library_path=/usr/lib/libvulkan_panfrost.so, api_version=<版本>)`。
- 包内 `wddm\` 有 `libvulkan_panfrost.so` 与 `panfrost_icd.linux.aarch64.json`，根 `SHA256SUMS` 各有一行；两份 INF 都过 `infverif`。
- 包根有 `install-panvk-linux.ps1` 与 `vkcompute-linux`，根 `SHA256SUMS` 各有一行；缺件时生成驱动包停在 `FAILED: board scripts not packaged (missing): …`。
- 清单内容与产物目录的 `panfrost_icd.aarch64.json` 相同，只有文件名不同。
- 失败路径：`out/linux-aarch64/` 缺文件时停在收件，末行以 `FAILED: Linux guest ICD: path=<产物目录> field=<文件名> value=missing` 开头，退出非 0。

最近一次结果：

```
SELFTEST: PASS
msbuild (wddm) ok: 0 errors, 0 warnings -> <仓库>\driver\build\ARM64\Release\rk3588gpu.sys
msbuild (mcdm) ok: 0 errors, 0 warnings -> <仓库>\driver\build\ARM64\Release-Mcdm\rk3588gpu.sys
wddm linux-guest ICD: libvulkan_panfrost.so (ELF AArch64, 16555440 bytes) + panfrost_icd.linux.aarch64.json (library_path=/usr/lib/libvulkan_panfrost.so, api_version=1.4.335) from <仓库>\out\linux-aarch64
infverif ok (default mode)
output: <包目录>
```

包内 `wddm\` 的两件与根清单：

```
libvulkan_panfrost.so             16555440
panfrost_icd.linux.aarch64.json        179
bb49b8046d18a5fa0649e7f8e207553452db683aacbb43688d6fb8cc80512af4  wddm\libvulkan_panfrost.so
83c5880b5f2d566406dc1cc8e21cb07c7c00a61f30574838565067ba88d5ea53  wddm\panfrost_icd.linux.aarch64.json
```

包内那份 `.so` 经 WSL 的 `readelf -h` 核对：`Class: ELF64`、`Data: 2's complement, little endian`、`Type: DYN (Shared object file)`、`Machine: AArch64`。

## 枚举核对（电脑 WSL，期望 0 个设备）

用途：核对 x86_64 来宾档的 `libvulkan_panfrost.so` 能经 Vulkan 加载器建实例并走新的枚举钩子。电脑上没有本 GPU，期望枚举到 0 个设备、不崩、退出 0。

来宾里没有 Vulkan 开发头，测试程序自声明用到的结构体与四个入口，`dlopen("libvulkan.so.1")` 后经 `vkGetInstanceProcAddr` 转发；源码放在临时目录，不提交。

```
gcc -std=c11 -Wall -Wextra -Werror -o <临时目录>/enum_devices <临时目录>/enum_devices.c -ldl
cd <临时目录>
VK_DRIVER_FILES=<构建目录>/src/panfrost/vulkan/panfrost_devenv_icd.x86_64.json ./enum_devices
```

`panfrost_devenv_icd.x86_64.json` 的 `library_path` 指向构建目录里的 `.so`；另一份 `panfrost_icd.x86_64.json` 指向 `/usr/lib`，只用于安装后的包。

最近一次结果：

```
RKVKTRACE pid=403 physical-devices-in
MESA: error: pan_wddm_kmod: adapter enumeration: 2 adapter(s)
MESA: error: pan_wddm_kmod: adapter[0] luid=00000000:6A150553 … -> not ours, not given to Vulkan
MESA: error: pan_wddm_kmod: adapter[1] luid=00000000:6A150664 … -> not ours, not given to Vulkan
MESA: error: pan_wddm_kmod: 0 of 2 adapter(s) given to Vulkan/OpenGL/OpenCL: none
MESA: info: no RK3588 WDDM adapter
RKVKTRACE pid=403 physical-devices-out result=0 devices=0
vkCreateInstance result=0
vkEnumeratePhysicalDevices result=-3 count=0
```

判据：`devices=0`、进程退出 0。`vkEnumeratePhysicalDevices` 的 `-3`（`VK_ERROR_INITIALIZATION_FAILED`）来自加载器：实例下一台有效 GPU 都没有时，加载器自己回这个码（`VK_LOADER_DEBUG=driver,error` 打 `Failed to detect any valid GPUs in the current config`），不是驱动的返回值。驱动侧 `physical-devices-out` 为 `result=0`。

## Windows 档的 Vulkan 三架构构建

用途：核对新增的 meson 选项与 PanVK 的 `PAN_WDDM` 换宏没有改变 Windows 档的行为。

命令（`-Src` 指向同一棵源码树，各架构用自己的构建目录）：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch arm64 -Src <源码树> -BuildDir <arm64 构建目录>
pwsh -NoProfile -File mesa\build.ps1 -Arch x64   -Src <源码树> -BuildDir <x64 构建目录>
pwsh -NoProfile -File mesa\build.ps1 -Arch x86   -Src <源码树> -BuildDir <x86 构建目录>
```

判据：三次都退出 0，各产出 `src/panfrost/vulkan/vulkan_panfrost.dll`；改动过的编译文件 0 警告。

最近一次结果：

```
arm64 EXIT=0  vulkan_panfrost.dll
x64   EXIT=0  vulkan_panfrost.dll
x86   EXIT=0  vulkan_panfrost.dll
pan_wddm_kmod.c 的 warning 计数：arm64 0、x64 0、x86 0
PanVK 换宏的文件（panvk_instance.c、panvk_physical_device.c、panvk_vX_device.c、
csf/panvk_vX_gpu_queue.c、csf/panvk_vX_bind_queue.c、jm/panvk_vX_gpu_queue.c、
jm/panvk_vX_event.c、panvk_wddm_sync_glue.c）的 warning 计数：三档都是 0
```

"改动文件 0 警告"的判据：本档只改 meson 文件、新增交叉文件与 `pan_wddm_kmod.c` 的几处 `(uint64_t)` 转换；三次构建的日志里 `pan_wddm_kmod.c` 的 warning 计数都是 0。其余 warning 都在未改的文件里（例如 `nir_builder.h` 的 `-Wmisleading-indentation`、`panvk_*.h` 的未用函数），不随本档变化。

PanVK 换宏不改 Windows 档的目标代码：改动前后各编一次，对上面 8 个 `.c` 在 x64 与 arm64 的每个 `.obj` 取 `llvm-objdump -d --section=.text | sed '1,2d' | sha256sum`，48 个目标文件的哈希全部相同。`PAN_WDDM` 在 Windows 档恒等于 `_WIN32`，换宏不改变预处理结果；`panvk_instance.c` 与 `panvk_physical_device.c` 改动时保持行数不变，`assert` 与日志宏里嵌入的 `__LINE__` 常量因此也不变。

## mesa 单测（x64）

用途：确认改到的共享头（`panvk_physical_device.h`、`vk_wddm_sync.h`、`csf/panvk_queue.h`）没有破坏 Windows 档的单元测试。

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <源码树> -BuildDir <x64 测试构建目录>
```

判据：退出 0，`<构建目录>\meson-logs\testlog.txt` 的条数不比基线少。基线为改动之前对同一棵树跑出的 `Ok: 91`、`Fail: 0`、`Skipped: 1`。

最近一次结果：

```
Ok:                91
Fail:              0
Skipped:           1
meson test 退出码 0
```

## gcc 下的缺原型检查

`-Dpanthor-linux-guest=enabled` 不降级 `-Werror=missing-prototypes`：缺原型在这一档是编译错误。Windows 档用 clang-cl 编，不报这一类，新加的非静态函数缺原型只能在这一档查出。上面全量重建记下的 3 条 `-Wmissing-prototypes`（`pan_nir_lower_xfb.c`、`pan_wddm_kmod_shared_priv_check_d3d_open`、`panvk_sample_locations.c`）是当时降级之后的警告。

这一档编到的非静态函数按下表给原型：

| 函数 | 原型所在 |
|---|---|
| Vulkan 入口，例如 `panvk_GetPhysicalDeviceMultisamplePropertiesEXT` | 生成的 `panvk_entrypoints.h`；定义入口的 `.c` 包含它 |
| 按版本函数 `panvk_per_arch(...)`，例如光追的 `rt_stage_to_nir`、`compile_generated_compute` | 模块头，例如 `panvk_shader.h`。gcc 把这类报错的位置写在 `panvk_macros.h` 的 `panvk_arch_name` 宏上，那只是 `panvk_per_arch` 宏展开的位置，原型不放在 `panvk_macros.h` |
| 本项目的 NIR 降低中没有声明头、由调用方在使用处声明的：`panvk_nir_lower_ray_queries`、`panvk_rt_switch_from_text`、`panvk_nir_lower_unaligned_dispatch` | 定义所在的 `.c` 里，定义之前先写一次原型；改签名时与各使用处一起改 |
| `panvk_has_sample_locations` | `panvk_sample_locations.h` |
| `pan_wddm_kmod_shared_priv_check_d3d_open` | `pan_wddm_kmod_priv.h` |

同一档另有两类 Windows 档不报的错误，写法如下：

- 日志的 `%" PRIu64` 对应的实参是 `1ull << n` 一类的 `unsigned long long` 常量时，实参先转 `uint64_t`：Linux aarch64 上 `uint64_t` 是 `unsigned long`，`-Werror=format=` 报类型不符；Windows 上两者同宽，不报。
- 对枚举的 `switch` 各分支都返回、最后一个分支是 `UNREACHABLE` 时，`switch` 之后仍要写一个返回值：gcc 不把对枚举的 `switch` 视为穷尽，报 `control reaches end of non-void function [-Werror=return-type]`。

当前结果：去掉降级之后，aarch64 来宾档构建退出 0，末行 `PANVK-LINUX-BUILD: OK <产物目录>`，没有 `-Wmissing-prototypes`（记录见上文"aarch64 来宾档的 meson 构建"的电脑实测记录）。

## gcc 的 `-Wmaybe-uninitialized` 与 `STACK_ARRAY`

`src/util/stack_array.h` 的 `STACK_ARRAY(type, name, size)` 展开为定长栈数组 `_stack_<名>`（长度 `STACK_ARRAY_SIZE`，即 8）与一个指向它的指针：计数不超过 8 时指针指栈数组，否则指 `malloc` 的结果；`STACK_ARRAY_FINISH` 按指针是否仍在栈上决定 `free`。栈数组在声明处就存在，计数为 0 时一个元素都没写过；被调函数在计数为 0 时不读这个指针，gcc 看不到这一点，把整个调用报成 `'_stack_<名>' may be used uninitialized [-Wmaybe-uninitialized]`。`stack_array.h` 的注释写明这不是真实的未初始化读，建议用"计数为 0 时提前返回"消除。

本项目的写法：用 `STACK_ARRAY` 的函数在计数可能为 0 时，于宏之前按计数为 0 提前返回，走到 `STACK_ARRAY` 的计数因此不小于 1。`vk_wddm_sync.c` 的 `vk_wddm_sync_gpu_wait`、`panvk_video_queue.c` 的 `panvk_video_kmod_app_gpu_wait`、`csf/panvk_vX_bind_queue.c` 的 `panvk_bind_queue_op_wait_all` 都这样写；绑定队列的等待一步本来就只在有等待对象时被调用（`panvk_sparse_ops.h` 的 `panvk_sparse_queue_run` 判 `wait_count > 0`），提前返回不改变行为。不用 `#pragma` 屏蔽，也不改构建参数。

绑定队列这个文件在来宾档按 v10、v12、v13 各编一次，一处这样的报告在日志里是 6 行。现在 `src/panfrost/vulkan/` 下本项目的文件 0 条 warning；其余 warning 在 `src/panfrost/lib/kmod/` 的 WDDM 文件、`driver/rk3588gpu_wddm.h` 的多字符常量与上游 `util/anon_file.c` 的 `asprintf`，不随本模块的改动变化。
