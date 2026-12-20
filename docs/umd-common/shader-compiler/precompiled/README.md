---
id: UMC-CC-PRE
title: 预编译着色器
paths:
  - mesa/pregen/libpoly.spv
  - mesa/pregen/libpoly.cpp
  - mesa/pregen/libpoly.h
  - mesa/pregen/pregen-info.txt
  - mesa/pregen/regen.sh
  - mesa:src/panfrost/libpan/query_pool.cl
  - mesa:src/panfrost/libpan/draw_helper.cl
  - mesa:src/panfrost/libpan/indirect_dispatch.cl
  - mesa:src/panfrost/libpan/statistics.cl
  - mesa:src/panfrost/libpan/libpan_copy.cl
  - mesa:src/panfrost/libpan/meson.build
  - mesa:src/poly/cl/meson.build
---
# 预编译着色器

上级：[Mali 着色器编译](../README.md)。

主仓库 `mesa/pregen/` 存放 libpan 与 libpoly 内部着色器的预生成产物。Windows 构建关掉 LLVM、没有 OpenCL 编译器，这些产物在 Linux 容器里一次性生成，Windows 构建时直接当源文件编进驱动。生成产物用的是[预编译时的编译器](../compiler/README.md)。

## 文件清单

| 文件 | 内容 | 用途 |
|---|---|---|
| `libpan_v<arch>.spv` | libpan 的 OpenCL C 内核经 `mesa_clc` 编成的 SPIR-V | 中间产物，构建不直接用，留档核对 |
| `libpan_v<arch>.cpp` / `.h` | `vtn_bindgen2` 把 SPIR-V 转成的 NIR 构建代码 | 编进驱动，运行时从内嵌数据建 NIR |
| `libpan_shaders_v<arch>.c` / `.h` | `panfrost_compile` 把 SPIR-V 编成的 Mali 机器码 | 编进驱动，运行时直接上传 GPU 执行 |
| `libpoly.spv` / `libpoly.cpp` / `libpoly.h` | libpoly 的同类产物，与架构无关 | 编进 poly 库，D3D 几何着色器执行时用 |
| `SHA256SUMS` | 全部产物的校验和 | 核对产物 |
| `pregen-info.txt` | 生成时的源码提交号、容器、工具、meson 选项 | 判断产物对应哪份源码 |
| `regen.sh` | 重新生成的脚本 | 用法见该文件头 |

`<arch>` 取 4、5、6、7、9、10、12、13，libpan 共 40 个文件；libpoly 3 个文件。

- libpan 的内核源在 mesa 源码 `src/panfrost/libpan/`：`query_pool.cl`、`draw_helper.cl`、`indirect_dispatch.cl`、`geometry.cl`、`statistics.cl`、`tessellation.cl`、`libpan_copy.cl`，见 `src/panfrost/libpan/meson.build`。
- libpoly 的内核源在 `src/poly/cl/`：`geometry.cl`、`tessellation.cl`，见 `src/poly/cl/meson.build`。

## 对应哪几代 GPU

架构号取自 GPU ID：`pan_arch()` 对新式 GPU 直接取高 4 位，见 `panfrost/model/pan_model.h`；本板的取值见 [Mali-G610 的板上实测值](../../../external/mali-g610/board.md)。

| 架构 | GPU 代 | 型号（mesa 的型号表） |
|---|---|---|
| 4、5 | Midgard | T600～T880，见 `pan_model.c` |
| 6、7 | Bifrost | G71、G72、G51、G31、G76、G52，见 `pan_model.c` |
| 9 | Valhall | G57，见 `pan_model.c` |
| 10 | Valhall | G610、G310，见 `pan_model.c` |
| 12 | Valhall 第五代 | G720，见 `pan_model.c` |
| 13 | Valhall 第六代 | G725，见 `pan_model.c` |

开发板的 Mali-G610 是架构 10：`GPU_ID 0xA8670005`，高 4 位 = 10（开发板实测值见 [Mali-G610 的板上实测值](../../../external/mali-g610/board.md)）。本项目运行时只用架构 10 的产物；8 个架构都出是跟随上游 meson 的固定循环，不能只编 10 一个，见 `src/panfrost/libpan/meson.build`。

## 构建时怎样被用上

- 主构建档（PanVK，`mesa/build.ps1` 缺省）传 `-Dpan-precomp-dir=<mesa/pregen>` 与 `-Dmesa-clc=system -Dprecomp-compiler=system`，见 `mesa/build.ps1` 的 `$Pregen`。
- `-Dpan-precomp-dir` 非空时：libpan 每个架构把 4 个文件（`.cpp/.h/.c/.h`）当源码编进静态库，缺文件在 meson setup 时报错；生成 `.spv/.cpp/.c` 的 24 个 custom_target 全部跳过，见 `src/panfrost/libpan/meson.build`。libpoly 同样直接用 `libpoly.cpp/.h`，拷进构建目录，见 `src/poly/cl/meson.build`。
- meson 也不再要求系统里有 `mesa_clc`、`vtn_bindgen2`、`panfrost_compile`，见 `meson.build` 与 `src/panfrost/clc/meson.build`。
- 消费方：PanVK 的每架构静态库链 libpan，见 `src/panfrost/vulkan/meson.build`；gallium panfrost（D3D 用户态驱动的后端）也链 libpan，见 `src/gallium/drivers/panfrost/meson.build`；poly 的 NIR 库带 libpoly 产物，gallium panfrost 链它做 D3D 几何着色器，见 `src/poly/nir/meson.build` 与 `src/gallium/drivers/panfrost/meson.build`。
- `-Gl` 档（zink / OpenGL）与 `-D3d10umd` 软件档不传 `pan-precomp-dir`：这两档不用 panfrost 驱动，用不到 libpan、libpoly，见 `mesa/build.ps1`。
- 带硬件后端的 D3D 用户态驱动构建（`x4-panfrost.ps1 -D3d10umd`）沿用主档的 meson 参数，同样带 `pan-precomp-dir`，见 `mesa/x4-panfrost.ps1`。

## 为什么构建不需要 OpenCL 编译器

- libpan、libpoly 的内核是 OpenCL C，上游构建要运行三步：`mesa_clc`（OpenCL C → SPIR-V，依赖 LLVM）→ `vtn_bindgen2`（SPIR-V → NIR 构建代码）→ `panfrost_compile`（SPIR-V → Mali 机器码），见 `src/panfrost/libpan/meson.build`。
- 本项目的 Windows 构建口关掉 LLVM（`-Dllvm=disabled`），见 `mesa/build.ps1`，编不出 `mesa_clc`；为编它而在 Windows 上开 LLVM 要数小时与几十 GB 空间 `[推断]`。
- 产物（SPIR-V、NIR 构建代码、Mali 机器码）与主机构建环境无关，可以在 Linux 容器里生成后在 Windows 直接编。

## 什么时候重新生成

产物与生成时的 mesa 源码提交严格对应，`pregen-info.txt` 记有提交号。以下情况要重出：

1. 改了 `src/panfrost/libpan/` 或 `src/poly/` 下的 `.cl` 内核源。
2. 更换 mesa 版本，或 mesa 源码前进到包含上述源码或编译器改动的新提交。
3. 编译器的输出变了：`libpan_shaders_v<arch>.c` 是 `panfrost_compile` 调用 Mali 编译器编出的机器码，编译器改动会改它的内容，见 `src/panfrost/clc/meson.build` 与 `src/panfrost/libpan/meson.build`。
4. 改了 `src/compiler/nir/nir_intrinsics.py` 或 `nir_opcodes.py`，增删了指令：`libpoly.cpp` 里的 NIR 由 `nir_serialize` 序列化，每条 intrinsic 与 ALU 指令按编号存（`nir_serialize.c` 的 `write_intrinsic`、`write_alu`），编号按指令名排序生成（`nir_intrinsics_h.py`、`nir_opcodes_h.py`）。增删一条指令后，名字排在它后面的指令编号全部移动，旧的 `libpoly.cpp` 与新编的驱动失配：开断言的构建在反序列化 libpoly 时断言，关断言的构建读到别的指令。即使 libpoly 的源码与编译器的输出都没有变，也必须重出。`libpan_v<arch>.cpp` 只含 printf 格式串，`libpan_shaders_v<arch>.c` 是 Mali 机器码，两者都不含序列化的 NIR，只按第 3 条判断。

## 怎样重新生成

方法写在 `mesa/pregen/regen.sh` 的文件头：

1. 用 `git archive` 把要对应的 mesa 提交打成源码包。
2. 在 Docker 镜像 `rock5t-accel-build`（相邻项目 rock5t-accel 提供，不联网）里运行 `regen.sh`：先用同一份源码编出主机工具 `mesa_clc`、`vtn_bindgen2`、`panfrost_compile`，再只构建 libpan 的 24 个目标与 libpoly 的 2 个目标。
3. 核对输出目录与 `mesa/pregen/` 的差异，把产物、`SHA256SUMS`、`pregen-info.txt` 拷回。

镜像里没有 `glslangValidator`，而 mesa 把 panfrost 列进 `with_bvh` 之后，`-Dvulkan-drivers=panfrost` 的 meson setup 要求这个程序（顶层 `meson.build` 的 `with_bvh`），重出会在第 3 步之前中止。容器里放一个只回应 `--version` 的 `glslangValidator` 替身即可通过 setup，产物构建（libpan 与 libpoly 的目标，以及三个主机工具）不调用它。

## 产物内容

`pregen-info.txt` 记有生成时的 mesa 提交号、容器与主机工具版本。

### libpan 的内核

架构 10、12、13 的 libpan 有 59 个内核，程序表编号 0～58；编号 48～58 是：

| 编号 | 内核 | 用途 |
|---|---|---|
| 48 | `panlib_gs_prefix_sum` | 几何模拟：每个工作组的计数按字数做包含式前缀和（grid x = 字数） |
| 49 | `panlib_increment_ia` | 管线统计：输入装配顶点、输入装配图元、顶点调用、没有几何着色器时的裁剪 |
| 50 | `panlib_increment_ia_restart` | 同上，带图元重启，只数不是重启值的索引 |
| 51 | `panlib_increment_cs_invocations` | 计算调用数：工作组数乘每组的线程数 |
| 52 | `panlib_xfb_draw_byte_count` | `vkCmdDrawIndirectByteCountEXT`：按计数缓冲与步长算顶点数，写间接绘制参数 |
| 53 | `panlib_tess_setup_indirect` | 间接细分绘制：从 heap 分 TCS 输出、补丁坐标、计数与顶点输出缓冲，写 VS、TCS、细分器三段的工作组数，按补丁数 × 实例数累加外壳补丁统计 |
| 54 | `panlib_tess_prefix_sum` | 每个补丁的索引数就地改成本文的包含式前缀和，分索引缓冲，写输出绘制参数 |
| 55 | `panlib_tess_isoline` | 隔离线：每个线程一个补丁，数索引数或写坐标与索引 |
| 56 | `panlib_tess_tri` | 三角补丁，同上 |
| 57 | `panlib_tess_quad` | 四边形补丁，同上 |
| 58 | `panlib_copy_mem_indirect` | 间接内存拷贝：从命令缓冲读源、目的与大小，按 16 字节一块循环搬运（`libpan_copy.cl`） |

图元重启的展开内核 `panlib_gs_unroll_restart`（`geometry.cl`）有 10 个入参，最后一个 `swapped_flags` 不为 0 时为每个展开出来的图元另存一个字节的对调标志，用法见[线框与点填充的设计](../../../vulkan/raster/fill-mode/design.md)的"图元重启打开的索引三角形带"一节；预编译头 `libpan_shaders_v<arch>.h` 里它的入参结构 `struct panlib_gs_unroll_restart_args` 是 56 字节。

架构 6、7、9 的内核数分别为 11、11、3；架构 4、5 没有内核。`libpan_v<arch>.cpp` 与 `.h` 由 SPIR-V 转出，内容随内核源。

编号 53～57 的五个细分内核在 `tessellation.cl` 里，编号 58 的间接拷贝内核在 `libpan_copy.cl` 里，都只有架构 10 及以上有：文件按 `PAN_ARCH >= 10` 编，低架构的 SPIR-V 只多一条空源文件记录，转出的 `.cpp/.h` 与内核算不变。产物对应哪份 mesa 源码，以 `pregen-info.txt` 的 `mesa` 行与源码包 sha256 为准。

### libpoly 的产物

`libpoly.spv` 是 62876 字节；`struct poly_geometry_params` 含 `xfb_trace_records`（`uint`）与 `xfb_trace`（指针）两个成员，并去掉 `CPacked` 装饰，字段定义在 `src/poly/geometry.h` 的 `struct poly_geometry_params`。`libpoly.cpp` 与 `libpoly.h` 由它转出。

## 重出时的编译选项

host 工具与产物的构建都传入 `CFLAGS=-Wno-missing-prototypes`，与生成现有产物时同一组选项。警告选项不改变产物。

三个 host 工具的哈希记在 `pregen-info.txt` 里，用来核对重出用的是同一套工具：`mesa_clc` 的哈希 `29064c6434d834cd`、`vtn_bindgen2` 的哈希 `a71b934b61528c8d`、`panfrost_compile` 的哈希 `3aba01446a1c3886`。

## 测试

产物没有单元测试，靠校验和、重出比对与构建三条判据。

1. 校验和：在 `mesa/pregen/` 下运行 `sha256sum -c SHA256SUMS`（Git Bash）。结果：列出的每个文件都 `OK`。
2. 重出比对：按 `regen.sh` 的用法在容器里重出到空目录，与 `mesa/pregen/` 逐文件比较。结果：`libpan_*`、`libpoly.*` 逐字节相同，`SHA256SUMS` 相同，`pregen-info.txt` 只有生成时间一行不同。按全号重出时 `mesa` 行也可能不同，见下一条。不同时先查主机工具的哈希与源码包 sha256。

   机器码由重出时那份源码里的 Mali 编译器生成：编译器改过而产物没有重出时，下一次重出会连同没有改过源的内核一起变。要分清一次重出里哪些差异来自内核源的改动，先按改动之前的提交重出一份作对照，再按内核比较两份 `libpan_shaders_v<arch>.c`（每个内核一个数组）。

   `mesa` 行的提交号按 `regen.sh` 收到的提交号原样抄录：传短号就写短号，传全号就写全号，因此这一行不参与比对。比对以该行括号里的 `git archive` 源码包 sha256 为准：两边的包 sha256 相同，说明用的是同一份源码，提交号写法不同不算差异。
3. 构建：`mesa\build.ps1 -Arch x64`（缺省主档）带 `-Dpan-precomp-dir=<mesa/pregen>`。结果：meson setup 通过、构建成功；缺产物文件时 meson setup 直接报错。带硬件后端的 D3D 用户态驱动档（`x4-panfrost.ps1 -D3d10umd`）同样带这个参数。
4. 运行：libpan 的内核由 PanVK 与 gallium panfrost 在运行时上传，`vkcompute` 等计算测试通过即说明架构 10 的产物可用；libpoly 的几何着色器由 D3D 几何着色器用例验证。
