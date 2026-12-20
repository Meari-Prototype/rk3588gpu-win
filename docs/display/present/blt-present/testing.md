# blit 与颜色填充类 Present 的测试

本文件写主机单测、开发板测试与验证记录。

## 主机单测

DSP-PRES-BLT 在 `test/core/test_present.c`，编译 `dispout_calc.c` 的六个纯函数，共 25 条：

| 覆盖 | 检查点 |
|---|---|
| 矩形接受 | 整屏 1920×1080；源与目的同尺寸、位置不同；`Clip` 输出可为空 |
| 矩形拒绝 | 源越左或越右、目的越下、源与目的高度不等（拉伸）、目的矩形为空、源表面宽为 0、矩形指针为空；拒绝时 `Clip` 清零 |
| 行拷贝 | 只写 `WidthPixels` 个 32 位字，前后哨兵不动；空指针、0 宽返回 0 且不写 |
| 颜色填充 | 按行距写 `WidthPixels × Height`，行间与末尾哨兵不动；行距装不下一行时一个像素都不写；空指针、0 宽、0 高返回 0 |
| 块内判断 | 块内、贴块尾、等于块尾、跨出块尾、块前、长度或块长为 0、接近 2^64 不回绕 |
| 读哪几项（`RkgDispCalcBltItems`） | 只按标志定，项数不参与：Blt 在项数 0/0（开发板实测，`flags 0x1`）、1/1、`0xFFFFFFFF` 下都读源与目的两项；ColorFill 在项数 0/0 与 1/1 下只读目的；源 0 或目的 0 不再拒（项数是上下文分配的个数，不是表面是否存在的依据）。系统给的项数由驱动第一次到达时记一行，只作对照 |
| 表面布局（`RkgDispCalcBltLayoutOk`） | 线性（0）放行；AFBC（1）、未定值 2 与 `0xFFFFFFFF` 都回 `RKG_DISP_PBLT_E_TILED`（20），原因串 `surface layout not linear`。原因码个数 21，位图位 `1<<20` 放得进 `LONG`，1～19 的原因串逐个不变。开发板上还没有 Blt 呈现收到非线性表面的记录，取值按 `RKG_SURF_DESC.Layout` 的 0、1 与未定值输入 |

DSP-PRES-BLT 在同一个文件，编译呈现 GPU 拷贝的纯函数：`RkgDispCalcPBltRegCheck`、`RkgDispCalcPBltSwap`、`RkgDispCalcPBltConvVa`、`RkgDispCalcPBltConvReady`、`RkgDispCalcPBltParams`、`RkgDispCalcPBltLayout`、`RkgDispCalcPBltCall`、`RkgDispCalcPBltStream` 与原因串函数，共 248 条：

| 覆盖 | 检查点 |
|---|---|
| 契约尺寸 | 登记载荷 48 字节、参数块 64 字节、魔数 `0x50424752`、码 `0xC41`、提交标志是 bit1 且不与空流同步位重叠；10 位源格式常量 31、模板流对齐 64、参数块字节序 0 与 1 |
| 登记通过 | 1 条队列、组 64、两段 48 字节；队列数比登记号大；源格式 21、22、32、33 四个都接受；组 4 与 1024 两个边界；开发板登记原值第 1 版照收（`template 29980/120 swap 29a00/120 reserved 0`）；第 2 版带转换模板流（`Reserved` 48）与 10 位源格式 31 都通过 |
| 登记拒绝 | 魔数、版本 3（只认 1 与 2）、`Flags`、队列号越界、组 0、2、2048、两段模板流的地址为 0、长度为 0、长度 4097、源格式 0、指针为空；第 1 版不收 10 位源格式 31；第 2 版缺转换模板（`Reserved` 0）与转换模板长度 4097 各拒一次；交换流 `201010`、普通流 `200020` 不按 64 字节对齐各拒一次；交换流 `ffffffffffc0/48` 收、`/96` 越过 48 位拒；第 2 版交换流 `ffffffffff80/48`（转换流派生到 48 位末尾）收、`ffffffffffc0/48`（转换流越过 48 位）拒 |
| 选模板 | 同族（21/21、22/22、32/33）用普通模板；跨族（21 与 32、32 与 22、33 与 21）用红蓝交换模板；一边不是 32 位 RGB 返回 `BAD`；10→10 用普通模板；10→21、22、32、33 都用转换模板；8→10 位与 10 位配不认识的格式返回 `BAD` |
| 转换模板就绪与派生 | 10 位源：第 1 版登记没就绪（0）、第 2 版就绪（1）；8 位源两版都就绪；派生地址 `SwapVa + align64(SwapSize)`：29a00/120 派生 29a80，长度恰为 64 的倍数时不留空隙，121 也取整到 +128 |
| 参数块（开发板原值） | 源与目的矩形 0,0-256,256、子矩形 1 个、源 VA `0x2d000`、目的 VA `0x1a3000` 取自开发板日志；行距 1024、表面 256×256 与格式 21 是按宽度推的推断值：1 块参数块，工作组数 1×256×1；`Reserved[0]` 写目的字节序（21/21 都是 BGRA 族，值为 0）、`Reserved[1]` 清零 |
| 参数块（1920×1080） | 行距 7680、没有子矩形（整个 `DstRect` 一块）：工作组数 8×1080×1 |
| 参数块（两个子矩形） | 第二块按 (64,64) 偏移：源与目的地址各加 64 × 1024 + 64 × 4 字节 |
| 参数块拒绝 | 拉伸（256×256 到 128×128）、两个矩形都到 257、源矩形到 300（越界且与目的宽不等，报越界不报拉伸）、子矩形越出 `DstRect`、子矩形 7 个、输出缓冲 0 块、子矩形表为空、源地址 0、目的宽 0、源行距 1020、目的格式 0、组 0、帧指针为空 |
| 命令行 | 参数块地址取开发板 DMA 缓冲的 GPU 地址加 0x100：三条指令（`MOV48` 寄存器 92、`MOV32` 寄存器 94、`CALL`），且与 `jobseq.c` 环序言的 `MOV48`、`MOV32`、`CALL` 三条逐位相等 |
| 命令行拒绝 | 五条分支各有原因码：`OutMax` 2 与 `Out` 为空返回 `instruction output buffer`（不写半截指令）、参数块地址 0 与超 48 位返回 `parameter block address`、模板长度 0 与 4097 返回 `template stream`、地址寄存器 256、值寄存器 300、两个寄存器号相同返回 `instruction registers`；原因指针可为空 |
| 整段命令流（8 位） | 逐条解码 `REQ_RESOURCE`、`MOV48`、`MOV32`、`CALL`：指令区第一条是 `REQ_RESOURCE`，值 `0x220000000000000D`（计算、分块、IDVS），只出现一次且在第一条 `CALL` 之前；核 `CALL` 的目标与长度、参数块地址、`StreamSize`（`8 + 32 × 子矩形数`）与前移量（`8 + 96 × 子矩形数`）、参数块不在执行范围里 |
| 整段命令流（开发板实测的 D3D9On12 帧） | DMA `800000010000`、模板 `1fffc3700+144`、256×256 一块参数块（取自 `disp.pblt: copy #1 ok … dma 800000010000+96 stream 800000010040 template 1fffc3700+144 (plain) queue 0 group 64`）：执行范围仍从 `800000010040` 起，长 40 字节，前移 104 字节；源与目的 VA 是设想值 |
| 整段命令流（10 位） | 10 位源的第 2 版登记（交换流 29a00/120）派生转换流 29a80/120；10→BGRA 与 10→RGBA 的 `CALL` 目标都是派生出的转换模板流，两帧只有参数块 `Reserved[0]`（0 与 1）不同；10→10 的 `CALL` 目标是登记的普通模板流；同一份登记改成第 1 版后 10 位源不就绪、8 位源照旧 |
| 原因串 | `ok`、`registration magic`、`stretch blt`、三个命令行原因串、未知码返回 `unknown`，其余原因串非空；四个交换码各有自己的串，`no 10-bit conversion template in the version-1 registration` 单独一条，且与拒绝码 1、2、3 不同值 |

常量与表面、一帧的两个结构（`RKG_DISP_PBLT_SURF`、`RKG_DISP_PBLT_FRAME`，矩形是与 `RECT` 同布局的四个 `int32_t`）都在纯头 `dispout_calc.h`，内核、`dispout_calc.c` 与 `hosttest_core.c` 包含同一份。`hosttest_core.c` 不包含 `dispout.h`，原因码比的是自己的数字副本。登记拒绝行的字段名 `RkgDispCalcPBltRegField` 也在 DSP-PRES-BLT 里核：第 2 版缺转换模板流长度时字段名带 `Reserved`。

普通上下文的 GPU 拷贝路线（`driver/dispout_pblt.c`）也不进主机单测：它依赖 `DXGKARG_PRESENT`、`RkgAllocQueryOpen`、`GpuLog` 与队列的 CS 参数，`test/run-core.ps1` 的编译列表里没有它。它用的核对与编码全在 DSP-PRES-BLT 覆盖的纯函数里，文件本身靠单文件内核编译查 `/W4 /WX`。

普通上下文的拒绝详情行（`RkgLogBltOnAppContext`）与映射查询（`RkgDispBltQueryMapped`）依赖内核接口（`MmCopyMemory`、`RkgProcessQueryPt`、`__try`），不进主机单测，靠开发板判据验证。

系统内存一侧在 `test/kshim/test_kmd_disp.c` 的三节里（程序连同 `driver/*.c` 整份链接）：`disp-blt-sysmap-verdict` 核两个判据的边界值（`RkgDispCalcBltSysMapPage` 的四种结论、`RkgDispCalcBltSysMapPageMoved` 的同一页与换页）；`disp-blt-exec-sysmap-refuse` 经 `RkgDispBltExecute` 造一份 ColorFill 记录与 4 级页表现场，核叶表项指向不归 Windows 管的物理地址、叶表项无效这两种现场下拷贝被拒与日志里的原因串，以及一行映射都没建、第一次进来时那行 `borrowed MDL_PAGES_LOCKED` 的残余风险说明；`disp-blt-read-va` 直接调 `RkgDispBltReadVa` 核源侧按物理地址读 —— 读回固定页的内容、跨页按页切开、两块内存之间的空页判 `the physical copy came back short`、512 GiB 与 2^40 与无效项各回一条原因，并用 kshim 的 MDL 计数断言这条路径一个 MDL 都没建。判据不在 `test/core/test_present.c` 里核：它们要的页表页、进程与物理页现场只在 kshim 一侧有。

**目的侧两条支路，主机只跑得完"页归驱动"那一条**：目的页在驱动自留区（`paging.c` 的 `RkgPgOwn*`）里时按块内那份映射写 —— 不建 MDL，`disp-blt-exec-sysmap-refuse` 的第 5 段把整条路跑通（ColorFill `STATUS_SUCCESS`、`kshim_mem_mdls()` 不变、填进去的颜色在块里读得到）。目的页归 VidMm 时退回自建 MDL 并借 `MDL_PAGES_LOCKED`，那一条在主机上只核得到拒绝路径与"为什么没走自留区"那行日志：真建出映射会被 kshim 按 Driver Verifier `0xC4/0x85` 报违例退出（`test_kshim_self` 的 `death-mdl-map-unlocked` 就是这条规则，也正好是回退那一支的反证）。源侧不受这条限制：它按物理地址读，`disp-blt-read-va` 在主机上跑得完。两支的成因与剩下的那一步见 [design.md](design.md) 的"为什么只有源的读能按物理地址做"。上板判据是 `D3D-PRES-BLT:disp-blt` 第 3 版（整板重启一次，判这次开机的内核日志 `boot:klog`）：合成器在位时对桌面 DC 的 GDI 填充落进 win32k 的重定向位图、由 dwm 用它自己上下文的 GPU 交帧上屏，系统不发 `Blt`/`ColorFill` 这两位，所以对桌面 DC 填充取不到这一条路；空（GDI）上下文的呈现只在设备加载建起空上下文并重建桌面时出现。判 `ddi: Present … (blt/fill) … (null) … -> STATUS_SUCCESS (copy in the null submission)`、`blt/fill record executed`、`disp.blt: exec … -> STATUS_SUCCESS`（目的抽样至少一个非零点）、没有超时恢复；另看 `qai: segments:`、`pg own: driver-managed block …` 与 `disp.blt: the destination …` 三行，确认段与块建起来了、这一笔走的哪条支路。`D3D-PRES-BLT:rgb10-conv` 走的是 GPU 拷贝那一支，与这条不是同一片。

```text
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\dispout_pblt.c driver\ddi.c
  ok    driver\dispout_pblt.c (0 warnings)
  ok    driver\ddi.c (0 warnings)
RESULT: OK (2 file(s), /kernel ARM64 /W4 /WX)
```

```text
pwsh -NoProfile -File test\run-core.ps1
...
  DSP-PRES-BLT blt       27 passed, 0 failed
  DSP-PRES-BLT pblt     208 passed, 0 failed
RESULT: PASS
hosttest_core: 836 ok, 0 FAIL, exit 0
SELFTEST-CORE: PASS
```

```text
pwsh -NoProfile -File testun-kshim.ps1 -Only test_kmd_disp
test_kmd_disp: 172 ok, 0 FAIL
RESULT: PASS
kshim: 172 ok, 0 FAIL, 0 warning(s)
SELFTEST-KSHIM: PASS (172 ok, 0 warnings)
```

`hosttest_core` 的总数随别的模块加单测变化，本模块只看 DSP-PRES-BLT 与 DSP-PRES-BLT 两行。

## 构建

完整构建用 `tools\build.ps1`。需要三档用户态驱动与 Vulkan 包时，按下面的形式传入：

```text
pwsh -NoProfile -File tools\build.ps1 -UmdDll <arm64 的 rk3588gpu_umd.dll> -UmdX64Dll <x64 的 dll> -UmdX86Dll <x86 的 dll> -VulkanPkg <Vulkan 包目录>
```

结果应为 `SELFTEST: PASS`，`msbuild (wddm)`、`(mcdm)`、`(disp)` 三个变体都是 0 错误、0 警告。

## 开发板测试

1. 装好驱动包后重启，确认新显示路径生效。
2. 在内核日志里找 `ddi: Present … (blt/fill) … seg 1 … seg 2 … -> STATUS_SUCCESS (copy in the null submission)` 与 `disp.blt: present … seg src rec 1 sys 0 dst rec 2 sys 0`；不应有同类 `STATUS_NOT_SUPPORTED`。
3. 每次位块 Present 之后的空提交 `dma … size` 应为 16，行尾是 `blt/fill record executed`；不应有 `blt/fill record not executed` 或 `private data head is 'DBLT' but …`。
4. `disp.blt: exec …` 的 `bytes` 非 0；失败时按 [troubleshooting.md](troubleshooting.md) 查原因串。
5. `gpudiag disp` 的 `present calls … (flip n, blt n, fill n, other n), reject 0`。
6. 模式切换后到源被停用之前，Linkr 不是全黑。源被停用之后的情况照实记录，不作为本模块判据。
7. 普通上下文的 GPU 拷贝：应用建 blit 交换链后，日志应有 `escape PRESENT_BLT_REG: … registered`、`disp.pblt: copy #1 ok …` 与提交行的 `(present blt)`；屏幕取点通过，没有 `CS_FATAL` 与 TDR。D3D12 用户态驱动（PanVK）登记的上下文另运行一次 D3D9On12：会话 1、`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`，`d3d9probe -9on12 -clear/-tri/-ff/-states/-const/-tex/-query` 各一次（256×256 静止窗口），每条 `(present blt)` 提交的原号都有 `DMA_COMPLETED`，没有 `tdr:` 与 `CollectDbgInfo reason 0x141`，`clear_red` 通过，`-tri` 没有 `0x88760874`。
8. 普通上下文的拒绝详情：运行带窗口的 D3D 应用，前 8 次被拒时各有一行 `ddi: app-context blt #<n>/8`。记下 `layout`、源与目的的句柄与段号、`mapped src/dst/dma` 与 `priv`。停设备的 `disp present counts` 里，`blt_app_ctx` 等于普通上下文被拒的次数，且不大于 `rejected`。
9. 项数 0/0 不拒（硬件调度关）：`HwSch` = 0 时会话 1 运行 `d3d11probe -window 60 5`，`RESULT pass=7 fail=0`；内核日志有 `disp.pblt: copy … ops 1 bytes 40 dma <x>+104 stream <x+64>`，没有 `reject present allocation layout`；`d3d9probe -tri` 的 `tri_scr_in1～4` PASS，`-states` 的 `st_draw18～20` 不再回 `0x08760878`。
10. 项数 0/0 不拒（硬件调度开）：`HwSch` = 2 重启后会话 1 运行 `d3d11probe -window 600 1`，`RESULT pass=7 fail=0`；内核日志有 `hwq: kernel fence on grouped hw queue … GPU writes … appended`；没有 `disp.pblt: reject`；`gpudiag disp` 的 `reject` 为 0。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-26 | `0.0.1026.2119` | 登记加第 2 版（10 位转换模板流：长度在 `Reserved`、地址按 `SwapVa + align64(SwapSize)` 派生）、格式核对收 10 位源格式 31、模板选择改按源与目的两个格式、参数块 `Reserved[0]` 写目的字节序。`test\run-core.ps1` 836 ok（DSP-PRES-BLT 22、DSP-PRES-BLT 198）；完整构建 `SELFTEST: PASS`，wddm 与 mcdm 两个变体 0 错误 0 警告。未上板：用户态未登记第 2 版与转换模板，8 位行为与 `0.0.1026.1455` 相同 |
| 2026-10-26 | `0.0.1026.1455` | 普通上下文的 GPU 拷贝在开发板上通过：登记被接受（`PRESENT_BLT_REG … registered … template 29980/120 swap 29a00/120`），Present 写出 `disp.pblt: copy #1 ok ops 1 bytes 32 dma 800000010000 template 29980+120 (plain)`，提交 `stream 800000010000+32`，执行范围只含 4 条指令。256 与 1080p 两轮各 120 次 `(present blt)` 提交，没有 `CS_FATAL`、TDR，屏幕取点通过 |
| 2026-10-26 | `0.0.1026.1235` | 第一次在开发板上走普通上下文的 GPU 拷贝：登记被接受，Present 写出 `disp.pblt: copy #3 ok ops 1 bytes 88 dma 800000010000`，提交 `stream 800000010000+88`。GPU 执行时出现 `CS_FATAL … exception 0x4a … info 0x800000010050`：0x4a 是命令流调用栈溢出，出错在偏移 0x50 的 `CALL`。该应用的组被杀，后面的提交都取消；遇到桌面抢占时挂起失败，升级成整卡 TDR。不通过。原因是命令流调用栈溢出；把执行范围缩到指令区后，下一行通过 |
| 2026-10-25 | `0.0.1025.1259` | 接上普通上下文的 GPU 拷贝路线。`test\run-core.ps1` 585 ok（DSP-PRES-BLT 22、DSP-PRES-BLT 72）；单文件内核编译 `dispout_pblt.c`、`ddi.c` 各 0 警告；完整构建 `SELFTEST: PASS`，内核两变体各 0 警告。未上板：用户态未登记，行为与改动前逐位相同 |
| 2026-10-25 | `0.0.1025.433` | 打开用户态驱动的实验交帧开关后，普通上下文的 Blt 被拒时内核记下一行：`flags 0x1`、`dma 65536`、`priv 0 @null []`（用户态带的 32 字节没到内核）、`layout 1`、源与目的都在第 1 段、`mapped src yes dst yes dma yes`。返回码照旧 `0xc00000bb`；新路径回归 0 失败 |
| 2026-10-21 | `0.0.1021.2245` | 空上下文路线的三次位块 Present 都执行了：空提交 `size 16`、`blt/fill record executed`，`disp.blt: exec … bytes 8294400 … -> STATUS_SUCCESS`；`present calls 3 … reject 0`；ETW 里没有 9448、9497。Linkr 从模式切换起全黑，当轮判不了是源本来就黑还是没写到扫描的地方。不蓝屏 |
| 2026-10-21 | `0.0.1021.2323` | 两次位块执行的抽样都是 `sample src 0/64 dst 0/64`：开机画面的源本来就是黑的，拷贝没写错地方。之后 dwm 翻页上屏，Linkr 出登录画面和桌面 |
| 2026-10-21 | `0.0.1021.2025` | 新路径两次位块 Present 都返回 `0xc000000d`（`destination segment`），没走到执行。布局识别为 `pAllocationInfo`，句柄是本驱动的，但系统提供的 `SegmentId` 都是 0，目的的 `PhysicalAddress` 也是 0；`present calls 2 (flip 0, blt 2, fill 0, other 0), reject 2`。Linkr 全黑，不蓝屏 |
| 2026-10-21 | `0.0.1021.2222` | Present 写 16 字节 DMA 标记并前移 `pDmaBuffer`；`RkgSubmitNull` 按私有数据记录执行，`DmaBufferSize` 不再是条件。主机单测 327 ok、完整构建 `SELFTEST: PASS`；未上板 |
| 2026-10-21 | `0.0.1021.2124` | 新路径三次位块 Present 都返回成功，`seg src rec 1 sys 0 dst rec 2 sys 0`，`present calls 3 … reject 0`。但 Present 没写 DMA，空提交 `size 0`、写 `no-op`，没有 `disp.blt: exec`；dxgkrnl 记 triage 9448、9497。Linkr 全黑，不蓝屏 |
| 2026-10-25 | `0.0.1025.423` | 加普通上下文的拒绝详情行与 `blt_app_ctx` 计数。`test\run-core.ps1` 513 ok；完整构建 `SELFTEST: PASS`，三个变体 0 警告；未上板 |
