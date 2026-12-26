# 共享资源与显存让出的测试

- 文档号：`D9-RES-SHR`。

本文件写本模块的判据汇总。单测的输入与判据写在 [README.md](README.md) 各节（`D3D9SharedDesc_test.cpp`、`D3D9Offer_test.cpp`、`D3D9UserMem_test.cpp`）；开发板判据的文字说明写在 [d3d9probe 的测试](../../testing/d3d9probe/testing.md)的"开发板测试"一节（`-share` 的两行），判据文件是同目录的 `board-checks.psd1`。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D9-RES-SHR[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp`、`mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9SharedDesc.h`、`mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Offer.h`、`mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9UserMem.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d10umd-d3d9` | `^meson test 退出码 0（` |
| `share-d3d12` | 切片 | `D9-RES-SHR:share-d3d12` | — |
| `share-formats` | 切片 | `D9-RES-SHR:share-formats` | — |

- `code` 取 README"已接入的入口"表代码一列里只属于本模块的三个纯判定头，加上各入口所在的 `D3D9Resource.cpp`（不含单测）。`D3D9Alloc.h`（`own_path`、`open_cpu_invisible`）归[资源与分配](../alloc/README.md)；`SharedDesc.h` 与 `src/panfrost/lib/kmod/pan_wddm_shared_desc.h` 是与 D3D10/11、D3D12 两侧共用的描述块头；这些都不写进来。`D3D9Resource.cpp` 里还有资源与分配等模块的入口，那些模块改动时本模块的读数同样变旧。判据文件的 `Paths` 另含探针目录与 `pan_wddm_shared_desc.h`，改动它们时切片照样入选。
- `unit` 在 `{mesa-build-x64}`（D3D12 档的 x64 构建目录）里运行 `d3d10umd-d3d9` 套件，其中的 `d3d10umd_d3d9_shared_desc`、`d3d10umd_d3d9_offer`、`d3d10umd_d3d9_user_mem` 是本模块的三项（都登记在 `src/panfrost/lib/kmod/meson.build`）；套件里别的 D3D9 单测失败时这一项同样不通过。
- 两个切片都运行 `d3d9probe -share`，离屏，不需要人在场：`share-d3d12` 判 D3D9Ex 自建共享纹理由子进程打开读回（`sh_child`、`sh_d3d9`）与 D3D11On12 建的共享纹理由 D3D9Ex 打开（`sh_d3d12`），`share-formats` 判 D3D11、D3D9、D3D12 三侧 FP16 与 sRGB 的五项。x86 进程没有 D3D12 用户态驱动，D3D12 的几项只判 ARM64 与 x64。两片的 `share` 步共用 `Share = 'd9-share'`，同一次只按架构运行一次（开发板实测单跑 40.2 s / 39.6 s，各自预算 60 s）。
