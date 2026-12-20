# 共享后备存储的测试

本文件写本模块的主机自测、开发板上的判定步骤与判据，以及验证记录。

- 文档号：`KMD-MEM-BSTOR`。

## 主机自测

`hosttest_core` 的 `KMD-MEM-BSTOR` 一组检查建分配的判定与地址检查的纯函数（`driver/bstor_calc.c`），输入取自 SDK 头文件与开发板日志；0x816 的参数结构与静态断言由 `driver/rk3588gpu_wddm.h` 的 `RKGPU_W_STATIC_ASSERT` 在编译期核对，`gpudiag.ps1 selftest` 与 `tools/check-abi.ps1` 另各核一遍。

运行：

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：末行 `SELFTEST-CORE: PASS`。

`kmtprobe` 在电脑上只能检查路径：没有本驱动的适配器时，`bstor` 打印头行与 `T4A-00 INFO` 枚举行，之后输出 `SKIP: no rk3588gpu adapter (nothing to test)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。`tools/check-abi.ps1` 核对码表与结构布局（含 0x816 一行）。

### 内核状态机测试

`test/kshim/test_kmd_mem.c` 与 `driver/` 下的源文件、内核垫片 kshim 一起编译成 x64 用户态程序，在电脑上运行生产代码，缺省开 AddressSanitizer。系统空间视图由测试替身：解除映射之后经旧地址的 `MmCopyMemory` 返回失败，直接访问由 AddressSanitizer 报出。kshim 在运行中按锁序图核对锁序（出现 AB-BA 即违例退出）；每个用例结束时核对池、页与映射 0 泄漏，线程回到 `PASSIVE_LEVEL` 且不持锁。

```
pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_mem
```

结果：程序一段末行 `RESULT: PASS`，脚本末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。不带 `-Only` 时运行全部程序。

| 用例 | 条件 | 期望 |
|---|---|---|
| `bstor-view-vs-destroy` | 用户态建一个 64 KiB 的分配（开发板实测：私有标志 `0x0080`、Label `0x214CB5737B86`），设好后备存储视图。一条工作线程按 0x816 的写法取用视图后持续读；另一条工作线程此时先调 `SetAllocationBackingStore` 换上新视图，再调 `DestroyAllocation` 按资源句柄销毁；每个 DDI 返回之后按系统的做法解除旧视图 | 两个 DDI 都在取用方放手之后才返回，观察的 300 ms 内不返回；取用方放手之前每一次读都读到原内容；换地址之后按 Label 取用，取得新视图并读到新内容；销毁之后按 Label 取用回 `STATUS_NOT_FOUND` |
| `bstor-write-locks-pages` | 用户态建一个 64 KiB 的分配（开发板实测：私有标志 `0x0080`、Label `0x214CB5737B86`），设好后备存储视图并取用。按开发板实测的 `write_through` 在偏移 0 写 16 字节图样 B；再在偏移 `0xFF8` 写图样 A（设想值：16 字节跨两页）；再在开发板实测的越界偏移 65528 写 16 字节；然后锁住偏移 `0x100` 的 16 字节，按系统的做法解除视图，经锁住的映射写图样 C（设想值）并解锁；再写一次 16 字节；最后重新映射视图 | 前三次：图样 B 写入成功、`Done` 为 16、视图前 16 字节是 B 且第 16 字节未变；图样 A 写入成功、前后各一字节未变；越界偏移回 `STATUS_INVALID_PARAMETER`、`Done` 为 0、视图末尾 8 字节未变。解除视图之后：锁住的映射仍可写（AddressSanitizer 不报），解锁之后 MDL 与映射两格为 `NULL`；此刻再写回 `STATUS_ACCESS_VIOLATION`、一个字节也不写；重新映射视图在偏移 `0x100` 读到图样 C |

- `bstor-view-vs-destroy` 防止的缺陷：取用函数只取分配引用就放锁返回，取用方在锁外读视图；销毁与换地址不等在途的访问，系统随即解除视图，访问中途读写无效的系统地址。
- `bstor-write-locks-pages` 防止的缺陷：写入按记下的视图地址直接写，核对读与写入之间系统解除视图时写进已经解除的系统地址（内核里即缺页蓝屏）。锁住页之后写入落在仍锁住的物理页上，不缺页；视图早已解除、地址被别的映射占用的一种锁页也认不出，仍靠调用方保持 `Lock2` 映射（见 [design.md](design.md#访问规则)）。

## 开发板测试

前提：驱动包已安装；在包目录里用管理员 pwsh 7 运行。`kmtprobe bstor` 建一块 64 KiB 的分配、`Lock2` 一次，然后发 5 次 `0x816` 信封（读图样 A、写图样 B 再读、`Offset` 越界、未知 `Label`、销毁后原 `Label`），收尾 `Unlock2` 与 `DestroyAllocation2`，不画任何画面。

### 1. 特性与码表

1. 查系统的特性开关：

   ```
   .\kmtprobe-arm64.exe features
   ```

   结果：5 号 `SHARE_BACKING_STORE_WITH_KMD` 一行 `enabled=1 version=1`；3.0 与 3.2 档各看一次。
2. 读能力位：

   ```
   .\kmtprobe-arm64.exe bstor
   ```

   结果：一行 `bstor: caps ok caps=0x… share_backing_store=1`。`share_backing_store=0` 时建分配预期被拒，后面的行是 `SKIP: share backing store not enabled (caps 0x…)`（末行），退出码 0。

### 2. 16 字节往返

`kmtprobe bstor` 的其余行按顺序：

| 行（前缀 `bstor:`） | 判据 |
|---|---|
| `create ok bytes=65536 … label=0x… flags=0x0080` | `CreateAllocation2` 接受带 `RKG_ALLOC_PRIV_F_SHARE_KMD` 的共享分配 |
| `fill ok cpu_va=… bytes=16` | `D3DKMTLock2` 给出 64 KiB 的 CPU 视图，图样 A 写成功（`cpu_va` 是 Lock2 给的地址） |
| `read_back ok found=1 size=65536` | 0x816（`Flags` 0）读回的 16 字节等于图样 A |
| `write_through ok found=1` | 0x816（`Flags` bit0）先写图样 B 再读，读回 B |
| `user_view ok match=1` | 用户态地址处也读到 B，证明驱动写的是同一块后备存储 |
| `offset_guard ok offset=65528` | `Offset` + 16 越过分配末尾，信封 `status` = `STATUS_INVALID_PARAMETER` |
| `unknown_label ok found=0` | 不存在的 `Label` 回 `Found` = 0、信封成功 |
| `unlock ok` / `destroy ok … flags=0x3` / `after_destroy ok found=0` | 按资源句柄同步销毁（`AssumeNotInUse` + `SynchronousDestroy`）之后，同一个 `Label` 找不到 |

末行 `RESULT pass=<n> fail=<f> skip=<k> exit=<e>`，`<e>` 与退出码相同，退出码 0 = 全部 `ok`。

### 3. 系统侧的调用

1. 查内核日志：

   ```
   pwsh -NoProfile -File .\gpudiag.ps1 log -All
   ```

   结果：`bstor` 运行后有一行 `I ddi: SetAllocationBackingStore allocation <指针>: backing store <指针> size 10000 owner pid <指针> label <值>`；重复调用时末尾带 `(replaced the previous address)`。`0x816` 每次调用另有一行 `escape BSTOR_PEEK: …`。销毁的三行 `alloc: destroy 1 allocation(s) with DestroyResource`、`bstor: allocation … leaves the list on destroy`、`freed in destroy` 在最后一次 `escape BSTOR_PEEK: … not found` 之前，在 `ddi: destroy device` 之前。
2. 停设备时看 DDI 计数（`stop device:` 行在持久化的日志里）：

   ```
   pwsh -NoProfile -File .\gpudiag.ps1 log -All
   ```

   结果：`stop device:` 的 `new ddi counts` 一行里 `SetAllocationBackingStore` 不为 0。现包没有这次调用时为 0（特性还没有分配走过）。
3. 用 kd 核 `pBackingStore` 的性质：对上面日志里的地址执行 `!pte <地址>`，结果应当是有效、可分页的页表项（`Valid` = 1、`Protect` 不含 `no page`），说明驱动只在 PASSIVE 访问是对的。此项需要调试器。

### 4. 让出与收回时的第二次调用

1. 建一块 64 MiB 的共享分配并用 `kmtprobe offer` 的压力块让出段 1 的内存，再调 `D3DKMTTrimProcessCommitment` 解提交。
2. 从内存压力恢复（撤销压力分配、`Offer` 的分配收回），触发 `Reclaim`。
3. 查日志：应当出现第二行 `ddi: SetAllocationBackingStore allocation <同一个指针>: backing store <新地址> … (replaced the previous address)`，地址与第一次不同；再运行一次 `kmtprobe bstor` 前后的 `escape BSTOR_PEEK:` 行确认读到的仍是分配自己的内容。

这一步的第二次地址是否存在属开发板上要定的事实，见 [platform.md](platform.md) 的“生命周期”一节。

在第 1 步解提交之后、第 2 步收回之前（这块分配没有 `Lock2` 映射）对它的 `Label` 发一次 `0x816`（`Flags` 0，只读），核对驱动读不到已解除的视图时不蓝屏：信封 `status` 为失败码、出参全 0，内核日志有一行 `escape BSTOR_PEEK (0x816) refused at …: backing store view <旧地址> …: read via MmCopyMemory -> 0x… , <n>/16 bytes: unmapped (offered and discarded), unreadable or not lockable; nothing written`。视图若没有被解除（系统没有丢弃提交），这一次仍然读到内容，说明这一步没有触发丢弃，不作结论。这一项不发写（`Flags` bit0）：没有 `Lock2` 映射时写入仍有驱动挡不住的情形（见 [design.md](design.md#访问规则)）。

## 判据

| 结论 | 条件 |
|---|---|
| 特性关闭时行为不变 | `features` 的 5 号 `enabled=0`；`bstor` 输出 `SKIP: share backing store not enabled (caps 0x…)` 后结束，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0；建分配被拒的原因行只写第一次 |
| 可用 | `bstor` 全部 `ok`，末行 `RESULT pass=<n> fail=0 skip=<k> exit=0` 且 `<n>` 不小于 1；日志有 `ddi: SetAllocationBackingStore` 行与 `escape BSTOR_PEEK:` 行，没有 `escape BSTOR_PEEK (0x816) refused at` 的拒绝行（`bstor` 在 `Lock2` 期间发 `0x816`，视图不会被解除，这 16 字节也锁得住）；`stop device:` 的 DDI 计数不为 0，停设备时没有 `bstor: stop device: … is still on the list` 行；`!pte` 显示可分页 |
| 不可用 | 下列任一项：`create FAIL`（特性已开的适配器上仍拒绝）；`read_back` / `write_through` 的内容不符；`user_view` 看不到驱动的写；`offset_guard` 没有回 `STATUS_INVALID_PARAMETER`；销毁后仍 `found=1` |
| 必须停止 | 内核日志出现巡查、页错误或整机复位，或用户态地址访问触发异常。保留日志后再写结论 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | 特性与能力位满足（3.0 档）：开机日志有 `I feature: SHARE_BACKING_STORE_WITH_KMD os enabled 1 …` 与 `I wddm3: kmd cpu event on, share backing store on`；`features` 的 5 号一行 `version=1 enabled=1 known=1 drv=1 cfg=1`；`bstor` 一行 `caps ok caps=0xE0 share_backing_store=1` |
| 2026-11-26 | 30.0.1126.737 | 驱动一侧满足：`bstor` 的 `create`、`fill`、`read_back`、`write_through`、`user_view`、`offset_guard`、`unknown_label`、`unlock` 都是 `ok`；内核日志有 `ddi: SetAllocationBackingStore allocation …: backing store … size 10000 owner pid … label 214cb5737b86` 与每次 `0x816` 的 `escape BSTOR_PEEK:` 行，越界一次为 `W` 级拒绝行 |
| 2026-11-26 | 30.0.1126.737 | 探针不满足：末行 `RESULT pass=10 fail=1`，失败一步是 `bstor: destroy FAIL nt=0xC000000D(INVALID_PARAMETER)`，`after_destroy` 没有运行。原因：分配建立时带资源，探针按分配句柄销毁这一分配，系统拒绝。内核日志显示这一分配在设备销毁时随资源一起销毁，并写出 `bstor: allocation … leaves the list on destroy` |
| 2026-11-26 | 30.0.1126.737 | 未做：3.2 档的 `features`（本包只有 3.0 档）；`!pte` 核对（需要调试器）；让出与收回时的第二次调用 |
| 2026-11-27 | 30.0.1127.1549 | 探针不满足：末行 `RESULT pass=11 fail=1`，`destroy ok halloc=0x40000240 hres=0x40000200` 之后 `after_destroy FAIL … found=1`。内核日志里最后一次 `escape BSTOR_PEEK: … found` 在 `CloseAllocation`、`DestroyAllocation` 与摘链之前，这三行之后紧接着是 `ddi: destroy device`。原因：探针销毁时 `Flags` 为 0，系统推迟销毁，查询时驱动还没有收到 `DestroyAllocation`。探针改为置 `AssumeNotInUse` 与 `SynchronousDestroy` |
| 2026-11-29 | 30.0.1129.20 | 通过。`kmtprobe bstor` 末行 `RESULT pass=12 fail=0`；`DestroyResource` 一行在 `destroy device` 之前 |
| 2026-12-03 | 30.0.1203.1212 | 通过（驱动改后复测）。`kmtprobe bstor` 末行 `RESULT pass=12 fail=0 skip=0 exit=0`；`write_through ok found=1`，`user_view ok … bytes=16 match=1`；4 行 `escape BSTOR_PEEK:`，拒绝行只有越界一次（`Offset 0xfff8 + 16 exceeds allocation size 0x10000`），没有 `MmProbeAndLockPages` 与 `nothing written` 的拒绝行；没有页错误 |
