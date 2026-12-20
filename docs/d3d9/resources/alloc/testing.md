# 资源与分配 › 测试

本文写资源建与打开怎么测、开发板判据是什么、哪些项未补。要求与设计见 [README.md](README.md) 与 [design.md](design.md)。

## 单元测试

`D3D9Alloc_test.cpp`（注册在 mesa `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）覆盖格式双向映射、自建分配判定的资源类型矩阵、两级私有数据的字段构建、打开方的不可信输入校验，以及开发板实测取值的回放；打开方能不能 CPU 映射是第 10 组，逐组内容见 [README.md](README.md) 的“测试”一节。同处的 `D3D9UserMem_test.cpp` 覆盖用户内存资源的形态判定，`D3D9VideoState_test.cpp` 覆盖视频格式资源的布局。

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <构建目录>
```

## 开发板切片

“打开资源”一条写成同目录 `board-checks.psd1` 的切片 `open-share`，由判据运行器 `tools\ci\board-run.ps1` 运行：会话 1 里跑 `d3d9probe -share`，进程设 `D3D10UMD_D3D9_TRACE=1`（详细档才写打开的依据行与出口行）与 `RK_D3D12=1`，等它退出后按它的进程号取 `C:\rock5t\tmp\d3d10umd-<pid>.log`，把打开相关的行原样带回（前缀 `UMD `）。

| 切片 | 运行 | 通过 |
|---|---|---|
| `open-share` | `d3d9probe -share`（会话 1，详细档），随后读该进程的 D3D9 用户态驱动日志 | 末行 `RESULT pass=<n> fail=0 exit=0 mode=default`，`EXIT 0`，没有 `TEST … FAIL`；`sh_child`、`sh_d3d9`、`sh_open_nopriv` 三项 `PASS`；日志里至少一行 `OpenResource exit hr=0x00000000`，没有 `OpenResource rejected`；有打开带不上分配级私有数据时，另要求一行 `OpenResource cpu_invisible=1 basis=no-alloc-priv`（或 `foreign-alloc-priv`），这一批没有这样的打开时该条判 `SKIP` 并写出依据行 |

- 日志行原文：入参 `d3d9ddi: OpenResource #<n>: km=… allocations=… hAllocation0=… private=… bytes magic=…`，出口 `OpenResource exit hr=0x<码> … cpu_invisible=<0|1> cpu_basis=<依据> alloc_priv_flags=0x<标志> source=<路径>`，依据行的 `OpenResource cpu_invisible=1 basis=<依据> …` 只在该依据第一次出现时写一行（`no-alloc-priv`、`foreign-alloc-priv`、`multi-allocation` 三种）。出处见 [design.md](design.md) 的“CPU 映射的判定”与“不可信输入”两节，以及[共享资源与显存让出](../shared-offer/README.md)的“pfnOpenResource 的入参检查与出口”一行。
- 开发板实测的一次打开（同一个探针的 `-share`）：打开行 `allocations=1 hAllocation0=0x40000800 private=56 bytes magic=0x544b4752`，出口行写 `format=21 pool=2 flags=0x00008801 … pipe_format=105 pipe_bind=0x8a`；这类纹理的分配级私有标志是 0，判映射得了。
- 不带分配级私有数据的打开：探针的 `sh_open_nopriv` 在 D3D11 的 WARP 设备上建一张 64x64 `B8G8R8A8` 的 `MISC_SHARED` 纹理（这台设备的分配级私有数据由 `d3d10warp` 写，没有 `RKG_ALLOC_PRIV2`），把它的旧式共享句柄交给同一进程的 D3D9Ex 打开。两种处置各记一行：打开被拒时 `share: record sh_open_nopriv verdict=rejected hr=0x<码>`；打开成功时 `verdict=opened`，另有一行 `read back the opened warp texture hr=0x<码>` 记这次读回，前面那条依据行随之出现。打开的发起行是 `D3D9 CreateTexture(open warp handle 0x<句柄>) hr=0x<码> tex=<指针>`。这一项判 `FAIL` 的只有一种情形：打开之后本进程原来那张共享纹理的读回不再是原来的四象限（`self readback after the no-priv open mismatch`），也就是设备被这次打开弄坏了。WARP 设备建不起来或句柄拿不到时记 `SKIP`（`reason=no-d3d11`、`no-warp-device`、`no-warp-shared-handle`）。
- 判据只判“走到驱动、出口成功、没有资源级拒绝”，不判 `cpu_basis` 的具体取值：那要看打开的是谁建的分配，`-share` 这一次的构成由探针决定，写死会把换一批共享资源之后的读数判错。依据行只记录。
- `open-share` 与 `D9-RES-SHR` 的切片跑同一个程序同样的参数（`d3d9probe -share`），但没有写同一个 `Share`：这一步的 Exe 是 pwsh、命令行与那一片不同（要取日志文件、要详细档），共用不了那一次运行的证据。

### 没补的项

- 别的组件建的共享资源上再取一次 `cpu_basis` 作基线：`sh_open_nopriv` 造的是 WARP 设备的分配，跨适配器的那一次打开在板上可能被运行时或内核在调驱动之前就拒（那时只有 `verdict=rejected` 一行、没有 `cpu_basis` 读数），要在本驱动的分配上取到 `no-alloc-priv` 的依据行，还得有别的组件建、运行时不拒的共享资源，板上没有找到这样的句柄。
- 打开方的不可信输入（坏魔数、坏版本、破布局、越界几何）只有单测逐值覆盖：板上没有能给出这种私有数据的打开方，拒了反而挡正常打开，不另造切片。

