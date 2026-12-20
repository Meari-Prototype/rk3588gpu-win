# 光圈段与 vop_mmu 映射的测试

## 主机单测

光圈规划与 `vop_mmu` 页表的纯函数在 `driver/vopmmu_calc.c`，测试在 `test/hosttest_core.c` 的 `vopmmu plan`、`vopmmu seq`、`vopmmu aperture` 与 `vopmmu lifecycle` 四节；分配上报表与渲染页表项对光圈页的换算（`driver/vopmmu.h` 的 `RkgVopMmuCalcApPteIova` / `RkgVopMmuCalcApPteEnt`）在 `KMD-MEM-SCAN apertureseg` 与 `KMD-MEM-SCAN aperturepte` 两组。都由 `test/run-core.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-core.ps1
```

判据：输出 `SELFTEST-CORE: PASS`。

| 覆盖什么 |
|---|
| 光圈规划：1080p 与 4K 窗口的基址、恒等窗口的目录项范围（开发板实测 1080p `0xE76E0000` + `0x7E9000` 为 `0x39D`～`0x39F`、4K `0xE5D10000` + `0x1FA4000` 为 `0x397`～`0x39F`，Armbian 页错误地址 `0xE69D0800` 的 `0x39A`/`0x1D0`）；窗口与三个候选相交时基址的退让；与自管区重叠、`FwScanPa` 为 0、窗口越过 4 GiB 时不建恒等窗口 |
| 光圈内的范围与页下标：总数等于 262 144 页时通过、多一页与 0 页拒绝；段内页偏移 0x10 的 3 页落在目录项 0x100 的 0x10～0x12；第 0x3FF 页之后跨到目录项 0x101 |
| 页表项编码：PFN `0x123456`/`0xABCDEF`/`0x1234567` 编码为 `0x23456107`/`0xBCDEFA07`/`0x34567217`，撤下到哑页 `0xE0000000` 为 `0xE0000007` |
| 翻页首末页核对：首末页都已映射通过；首页或末页指向哑页、表项无效、地址在光圈之前或跨光圈尾、长度 0 都拒绝 |
| 恢复分类：`STATUS` `0x19` 目录一致保持、`0x18` 打开、`0x19` 目录不同换目录；Armbian 的 `0x19`/`0x18` 两组各判各的、`0x30B` 换目录；目录物理地址在 4 GiB 以上时按编码的 `[31:4]` 比较 |
| 强制复位：Windows 下固件交来的 `0x18` + `DTE_ADDR` 0 不发；Armbian 的 `0x19`/`0x30B` 发；只有分页位或只有页错误位也发 |
| VOP 的 Bank 与表项：两组在窗口 `+0x000`/`+0x100`、寄存器组 16；带强制复位时一组 15 个子步（复位四步在前）、第 7 步只写不核（掩码 0）；vdec0 的一份仍是 11 个子步、第 7 步仍核对 bit31 |
| 打开分页：Windows 下固件交来的 `STATUS` `0x18`、`DTE_ADDR` 0、`AUTO_GATING` `0x00000003`（读回丢掉 bit31）不发强制复位、两组都打开，写进去的 `AUTO_GATING` 是 `0x80000003`；Armbian 的 `0x19`/`0x30B` 与 `DTE_ADDR` `0xDE406000` 先强制复位再逐组打开、页错误态被清掉；"复位 → 打开"按组，组 0 全部做完再做组 1 |
| 关闭分页：分页已开时先组 1 后组 0 依次停顿、关分页、写 `INT_MASK` 0、`DTE_ADDR` 0、退出停顿；分页没开的一组（`0x18`）只写 `INT_MASK` 0 与 `DTE_ADDR` 0 两笔、不发命令 |
| 换目录与清 TLB：分页已开时组内次序为停顿、写目录、命令 4、退出停顿，两组都换到新目录；清 TLB 的入口两组各一笔命令 4 |
| 故障中断：`INT_STATUS` 1、`STATUS` `0x23`、`PAGE_FAULT_ADDR` `0x1000` → 组 0 的写页错误、IOVA `0x1000`，写序命令 4、命令 5、`INT_CLEAR` 1；`INT_STATUS` 2 → 只写 `INT_CLEAR` 2；认领标志为 0 时一笔不写 |
| 风暴：一帧内 256 次页错误不屏蔽，第 257 次把两组 `INT_MASK` 写 0；下一个垂直同步时 `STATUS` 的页错误位仍为 1 的组（Armbian 的 `0x30B`）先发一次命令 5，再把两组屏蔽写回 3，计数清零 |
| 故障地址的区间归类：光圈、驱动自管区、恒等窗口；Armbian 的页错误 `0xE69D0800` 落在 Windows 恒等窗口之外 |
| 光圈段的 MAP/UNMAP：段号 1 写表；段号 2 拒绝且一个表项也不写；`Flags.CacheCoherent` 0 与 1、`hAllocation` NULL 与非 NULL 各一遍（本平台没收到过这两种分页操作，取值按头文件）；段内偏移 0x10 的 3 页写成目录项 0x100 的 0x10～0x12，表项 0x23456107 / 0xBCDEFA07 / 0x34567217（`MdlOffset` 加在第几页）；撤下到哑页 `0xE0000000` 为 0xE0000007；总数等于 262 144 页通过、多一页与 0 页拒绝；MDL 缺失、`MdlOffset` 越界、32 位下标越界拒绝；哑页 0 与非页对齐拒绝；表未建时 MAP 与 UNMAP 都拒绝、不读 PFN；表已建就写（就绪位不是输入：显示引擎复位期间仍然写表），MAP 写出上面三个表项、UNMAP 写出哑页表项 |
| 打开分页第 8 步超时：`AUTO_GATING` 的 bit1 为 0 时把两组置 1 后重试成功（bit0、bit31 保持，`0x80000003`），第一次的失败记在第 8 步；bit1 本来就是 1 时不重试、原样返回失败 |
| 生命周期的次序（`vopmmu lifecycle` 一节）：接管在能恒等映射、不发强制复位（Windows 下固件交来的 `0x18` + `DTE_ADDR` 0）时共 8 步，没有关窗口与复位；不能恒等映射时关第一个口桌面窗口紧排在打开分页之前；Armbian 的 `0x19`/`0x30B` 要先复位，复位紧排在打开分页之前；每一种次序里建表先于打开分页、认领标志先于两组 `INT_MASK` 写 3、就绪先于换桌面与叠光标 |
| 交回核对：两个口都写回 `0xE76E0000` + `0x7E9000`（开发板实测的 1080p 固件窗口）通过；窗口关着不查地址；有一个窗口在光圈 IOVA 上时指出是哪一个；整面从恒等窗口内起、越过窗口尾时同样不通过；长度不知道（0）只查起点；表里没有恒等窗口时任何开着的窗口都不通过；4K 开机 `0xE5D10000` + `0x1FA4000` 在对应恒等窗口内。驱动侧核对覆盖 VOP2 的 8 个图层窗口（桌面、光标、叠加、CLUSTER0），只核 MST 起点；只跳过已确认不再取数的窗口（第二个口待机确认、DP 输出已关），未确认的仍然要核 |
| 恢复的分类与次序：两组都保持时只重写桌面；组 0 保持、组 1 打开时分页位为 0 的那一组单独打开；一组换目录时换目录的字排在打开的位置（不先关再开）；Armbian 的 `0x19`/`0x30B` 两组都换，次序先组 0 后组 1、桌面最后；设备重启后两组 `0x18` + `DTE_ADDR` 0 都打开 |
| 写表之后要不要清整表（报告第 4.4 节第 5 步）：两组分页开着且窗口已映射才当场清，否则记"待清"；恢复时补恒等窗口用同一条判定（两组都保持时不会再执行带清 TLB 的打开表） |
| 恢复时第一个口读的地址：扫描地址 0（没接管或窗口关着）与已在恒等窗口里都不动；画面换到 `0xE8000000`（原窗口之后）时补目录项 `0x3A0`～`0x3A1`；在光圈内（`0x41000000`）、在自管区内（`0x02000000`）、越过 4 GiB 时先关桌面窗口；补窗口或关窗口的那一步排在每一组写之前 |
| 页错误进行中时的停机次序与排空（`vopmmu stop and unmap` 一节）：两组 `0x19` 按先组 1 后组 0 正常停顿关分页、不排空；开发板实测的现场（组 0 `0x20b` 出错在 `0x3fa8c180`、组 1 `0x10b` 出错在 `0x3fa7c080`，两个地址同在目录项 `0xFE`）与整卡复位之后重启 GPU 设备那次的现场（组 0 `0x10b` 出错在 `0xa5756200`，目录项 `0x295`）排空一轮收工：目录项写成哑页表、命令 5 写在写表之后（模拟器命令 5 到达时表项已有效）、`ResetMask` 为 0、没有写 `0xCAFEB000`、没有命令 6，两组最后分页关、页错误清、重放缓冲为空；同一份输入但排空不可用时两组都走强制复位（修复之前的结局）；页错误永不收工且地址不变时一轮之后收工并强制复位；出错地址每轮都换一个 4 MiB 块时做满 16 轮上限再强制复位；核对未过时零写入、留表；两组都是 `0x18` 时零写入、不留表 |
| 运行期排空（同一节）：组 0 在 `0xa5756200` 出错（光圈之外、目录项 `0x295` 无效）→ 命令 4 与命令 5 之前把目录项 `0x295` 写成哑页表，页错误当场清掉；同一路光圈内的 `0x40001000` 一个表项也不写（留给 MAP/UNMAP），只发命令 4 与命令 5 |
| 交回记录的打包、解包与选用（同一节末，喂模拟的存储内容）：那次交回打包成一条记录（`RKG_VOPMMU_HANDBACK_BYTES`，版本 2 为 64 字节）再解包逐项相同；缓冲短一字节、为空或标识不对时按读不到处理；这份映像里没有记录而存储里有一条更早的记录时用存储那份（跨驱动映像重载读回）；两份都有时用存储那份；读不到存储时退回这份映像里的记录；两份都没有时回 0，关联行写"没有交回记录" |
| 光圈 UNMAP 在扫命中核对（同一节）：开发板实测 CLUSTER1 使能且 MST 为 `0x41030000` 时 UNMAP `[0x41030000, +2072 页)` 命中；同一窗口 `WIN_EN` 为 0 时不命中；MST 为 `0x40000000` 时不命中；ESMART0 半平面 YUV 亮度在 `0x40000000`、色度在 `0x41250000` 时命中色度平面 |
| 可见性关闭等锁存与 `VopMmuFaultTest` 注入规划（`test/hosttest_disp.c` 的 `vis close and vopmmu fault test` 一节）：出帧口窗口开着或 `CFG_DONE` 待自清时返回等待锁存，窗口已关且 `CFG_DONE` 为 0 时不重复等待，待机口不等待；`VopMmuFaultTest` 仅在值为 1 或 2、就绪、未执行过、口在出帧且候选窗口空闲时生成开窗 11 笔与关窗 2 笔——值 1 读 `0x00001000`，值 2 只在第二个口选 ESMART0 读 `0x3FC00000`（`YRGB_MST` 一笔写 `0x3FC00000`、使能一笔置 `WIN_EN`），端口 0 上不注入；0、3 与其它取值都不触发 |
| 全部平面关闭时桌面窗口按扫描地址所在区间处置（`test/hosttest_mpo.c` 的 `DSP-MPO-FLIP all planes off` 与 `DSP-MPO-YUV yuv board` 两节）：IOMMU 就绪、桌面窗口扫描光圈地址 `0x41030000`（开发板实测）时关桌面窗口并发本口 `CFG_DONE`，`PASSIVE_LEVEL` 等自清；恒等窗口地址 `0xE5D10000`、IOMMU 未就绪时的 `0xD5260000`（开发板实测）、口没有就绪时桌面层保持开启；桌面窗口没有开着时只关叠加窗口；光圈边界 `0x40000000`、`0x7FFFF000` 在内，`0x80000000`、`0x3FFFFFFF` 与没有页表规划时不在内 |
| 整卡复位返回之前的关窗计划与窗口归属（`test/hosttest_disp.c` 的 `tdr scanout close` 一节）：按开发板实测的 `OVL_PORT_SEL` `0xa5a47730` 取各窗口归属的视频端口（CLUSTER1 为 VP1、CLUSTER2 与 ESMART3 为 VP2、CLUSTER0 为 VP0、ESMART0 为 VP1）；复位时的现状（VP1 出帧、CLUSTER1 扫描光圈地址 `0x41030000`，VP2 不出帧、CLUSTER2 扫描固件帧缓冲 `0xe74d0000`，光标 ESMART3 在自管区 `0x00400000`）只关 CLUSTER1 并等 VP1；色度地址或 AFBC 头地址在光圈之内时关；光圈末端 `0x80000000` 不关；端口不出帧时关但不等；IOMMU 未就绪、没有光圈规划或窗口归属 VP3 时不关 |
| 整卡复位之后的在扫命中核对（`test/hosttest_core.c` 的 `vopmmu stop and unmap` 一节）：按开发板实测 `OVL_PORT_SEL` `0xa5a47730` 判 CLUSTER1 归属 VP1，三笔 UNMAP `0x40000000`、`0x40818000` 不命中，`0x41030000`（各 2072 页）命中 |

### 内核状态机测试

`test/kshim/test_kmd_mem.c` 与 `driver/` 下的源文件、内核垫片 kshim 一起编译成 x64 用户态程序，在电脑上运行生产代码，缺省开 AddressSanitizer。表页缓存（`driver/gem.c`）换成每页单独分配与归还的桩：归还即解除映射，之后经旧地址的访问由 AddressSanitizer 报出。kshim 在运行中核对 IRQL 与锁序；每个用例结束时核对池、页与映射 0 泄漏，线程回到 `PASSIVE_LEVEL` 且不持锁。

```
pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_mem
```

结果：程序一段末行 `RESULT: PASS`，脚本末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。不带 `-Only` 时运行全部程序。

| 用例 | 条件 | 期望 |
|---|---|---|
| `vopmmu-teardown-readers` | 为固件帧缓冲窗口 `0xE76E0000` + `0x7E9000` 建 `vop_mmu` 页表；VidMm 经 `MAP_APERTURE_SEGMENT` 把 2072 页映射到光圈 `0x41030000`（开发板上 CLUSTER1 扫描的一段）；拆表时每归还一页表页，就调一次渲染页表项的换算 `RkgVopMmuAperturePte`，并在 DIRQL 调一次翻页首末页核对 `RkgVopMmuScanCheck` | 拆表之前两者都按已映射通过，换算出的物理地址等于 MDL 第 0 页；拆表归还全部表页，归还期间每一次调用都回"没有表"，不读已归还的页 |
| `vopmmu-teardown-waits-reader` | 为同一个固件窗口建 `vop_mmu` 页表；主线程先调 `RkgVopMmuReadEnter` 模拟一个已经取得表、正在读表项的读者，拆表在另一条线程上跑，在第 10 次轮询里停住；主线程等它停住之后采样（还页数、页表页张数、翻页核对在 `DIRQL`、渲染页表项的换算），再离开读者、放行拆表 | 拆表停在等读者这一位上：虚拟时钟在走（它在每 1 ms 看一次计数）、一页也没还、在用的页表页张数不变，新来的两个读者都回"没有表"；读者离开之后拆表还掉全部页表页、不写留页的 "E" 行 |

- `vopmmu-teardown-readers` 防止的缺陷：两个读者不拿互斥体，只看"已建好"与页表页指针。拆表先逐页归还页表页、最后才清这两项时，归还期间的读者按已解除映射的指针读表项，内核里即缺页蓝屏。
- `vopmmu-teardown-waits-reader` 防止的缺陷：读者一侧没有同步时，拆表可以在读者已经取到页表页指针、读表项之前把页还掉，读者按已解除映射的指针读表项，内核里即缺页蓝屏。观察点取虚拟时钟：kshim 的 `KeDelayExecutionThread` 推进的是虚拟时钟、真实耗时只有微秒级，所以时钟被推走就说明拆表进了等读者的循环。先后由 kshim 的延时钩子 `kshim_delay_hook` 确定，不靠真实调度：拆表线程每轮询一次（调一次 `KeDelayExecutionThread`）钩子计一次数，到第 10 次（虚拟时钟前进 10 ms）就停在钩子里，主线程采样、离开读者之后才放行。电脑负载高、主线程迟迟得不到 CPU 时，拆表线程同样停在第 10 次轮询，不会先跑满 1000 次轮询的上限、带着读者超时返回。

## 开发板测试

工具：`kmtprobe scanseg` 光圈探针与 `gpudiag disp`；判据从 0xE03 和内核日志读。

1. 测主表面路径：用一次性启动项进新路径，步骤见[第一个口接管的测试](../../../display/scanout/port0-takeover/testing.md)。结果：日志有上屏分配进入光圈段的记录，`disp.vop2: switch port 0 -> <光圈 IOVA> confirmed`。
2. 测整卡复位之前的关窗：按 TDR 测试的[造整卡复位](../../recovery/tdr/testing.md#造整卡复位)把开关 `EngineReset` 写 0 并重启 GPU 设备（硬件调度关），运行 `d3d12probe -hang` 引发整卡复位（开发板上一次运行两次，两个适配器各一次），之后重启 GPU 设备，共 3 轮；每轮之间隔至少 60 s（`TdrLimitTime` 内第 6 次整卡复位蓝屏 `0x117`）。做完把 `EngineReset` 改回 1 并重启 GPU 设备。开关缺省开时 `-hang` 只引出单引擎复位，不走关窗。结果：每次复位那一段内核日志有 `disp.tdr: scanout stop (tdr reset): …`，第二个口的桌面窗口 CLUSTER1 为 `closed`、行末为 `latched`；`ResetFromTimeout -> 0x00000000` 之后没有 `vopmmu: grp0 fault:` 与 `vopmmu: grp1 fault:`，没有 `overlaps active scanout`；重启 GPU 设备的内核日志有 `fw: MCU booted after`，没有 `E fw:`，没有 `active fault … cleared by force reset`；复位之后桌面恢复显示。画面：每次复位期间关了桌面窗口的口只显示背景色（黑），系统的第一笔翻页之后恢复桌面；每次复位只有一次变黑与一次恢复，一轮的两次复位相隔数秒，不闪烁。
3. 测 `VopMmuFaultTest` 受控页错误注入与停机恢复：在服务键 `Parameters` 下设 `REG_DWORD` `VopMmuFaultTest` = 1（开关在每次尝试注入之前重读，不必重启 GPU 设备；改完下一次可见性打开即触发，日志先有 `disp: VopMmuFaultTest 0 -> 1 …` 一行）。结果：内核日志出现 `vopmmu: fault test (Parameters\VopMmuFaultTest = 1): port … idle window … read iova 0x00001000 for one frame …` 与对应组的 `W vopmmu: grp… fault: … last iova 0x00001000 (read access)`，桌面画面无闪烁，行尾写运行期排空把该 IOVA 的目录项指到哑页表的次数（`… the directory entry of that iova was pointed at the dummy page table 1 time(s)`）；重启 GPU 设备（为看停机交回），停机阶段出现 `I vopmmu: handback drain: grp… drained after …` 与 `I vopmmu: paging off: grp0 status … dte 0x00000000, grp1 status … dte 0x00000000 (force reset mask 0x0)`，没有 `cleared by force reset during handback`，0 条 `leaked`、0 条 `Failed to boot MCU`、0 条 `BROKEN`，重启后显示接管与 Mali 固件启动均成功；删去 `VopMmuFaultTest`（下一次可见性打开起不再注入，不必为它重启）后恢复缺省状态。
4. 测值 2 的注入（造出"光圈基址之下的越界读"，即开发板上那次致命故障的诱因形状）：把 `VopMmuFaultTest` 设为 2（不必重启 GPU 设备，下一次可见性打开按新值注入一次）。结果：出现一行 `vopmmu: fault test`（`… = 2`）与 `W vopmmu: grp0 fault: … outside every mapped interval …`；重启一次 GPU 设备的停机阶段有 `vopmmu: handback drain: grp0 drained …`、`(force reset mask 0x0)`、`fw: MCU booted after …`，设备 `0 OK`，没有 `cleared by force reset during handback`、`Failed to boot MCU`、`MCU could not be stopped after a failed FW_START`；再跑一遍切片 `pnp-restart`。注入之后若 MCU 照常启动、没有 `grp0 fault` 行，说明注入没有落在组 0 的读上，改到 CLUSTER0 或 CLUSTER1 再试一次。另核对交回记录跨映像重载：每次停机交还都有一行交回记录写进设备硬件键下的易失子键，没有 `W vopmmu: the handback record was NOT written to the device key`；若这一次重启之后固件启动失败，`fw: vop_mmu link:` 的掩码之后应写 `read back from the device key, the image may have been reloaded since that handback`，而不是"没有交回记录"。

判据：

- 光圈探针输出 `RESULT PASS`，没有 FAIL 行。
- `gpudiag disp` 的光圈基址 4 KiB 对齐、长度 1 GiB；MAP/UNMAP 次数（`MapCount`/`UnmapCount`）随驻留与逐出增减，`FaultCount` 为 0；测试分配 `TestAllocSeg` 落在光圈段、`TestAllocAddr` 非 0，不蓝屏。
- 没有 `pg map_aperture … rejected` 之后仍写表项。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module KMD-MEM-SCAN:pnp-restart` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

`README.md` 的代码位置表里另有 `driver/qai.c`、`driver/paging.c`、`driver/alloc.c` 与 `driver/escape.c`：它们各只含本模块的一段代码（一个光圈段描述符、段 1 的应答入口、`F_SCANOUT` 与 `F_SCANOUT_TEST` 段标志、0xE03 的计数字段），文件本身归[适配器能力报告](../../lifecycle/adapter-caps/README.md)、[GPU 页表与分页操作](../page-tables/README.md)、[分配与共享](../allocations/README.md)与[诊断类 Escape](../../diagnostics/diag-escapes/README.md)，不写进本表，免得那些模块的改动牵连本模块。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/vopmmu.c`、`gpu-win:driver/vopmmu_calc.c`、`gpu-win:driver/vopmmu.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `pnp-restart` | 切片 | `KMD-MEM-SCAN:pnp-restart` | — |

`开发板测试` 一节的其余步骤（光圈探针、`gpudiag disp` 的读数与 `VopMmuFaultTest` 注入）是造条件与取读数的步骤，判据文件里没有对应切片，不写进本表。切片 `KMD-MEM-SCAN:pnp-restart` 用 `Repeat` 连续执行 3 次 `restart-gpu`（覆盖开机后首次交回、重启后交回覆写 `RkgVopMmuHandback\Last` 与连续多轮重启复现窗口）、1 次 `disable-enable` 与 1 次 `pnp-check`，逐次核对 20 项（实测 29.9 s，预算 45 s）。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

下列记录是连续块（段 2）退役之前的路径读数，只作历史记录；表内最后一条起为光圈路径。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-20 | 0.0.1020.1102 | 64 MB 块在 `0xE9F0E000`；系统接受第 2 段；8 MiB 测试分配在段 2 地址 0，`Lock2` 写读一致，`SegPlacedBytes` 增 8 MiB |
| 2026-10-20 | 0.0.1020.2224 | `VIRTUAL_FILL` 由 CPU 执行，4 条填充记录；新分配读回全 0；`SegPlacedBytes` 增 16 MiB |
| 2026-10-21 | 0.0.1021.1139 | 128 MB 块在 `0xDEC20000`；主表面放进第 2 段，翻页换到块并读回确认；约 0.36 秒后第 2 段换出蓝屏 |
| 2026-10-21 | 0.0.1021.1327 | 只设 `ScanSegMB`：`kmtprobe scanseg` 的换出再换入一步通过、不蓝屏；系统没有把分配真正搬出第 2 段，改过的拷贝没有走到 |
| 2026-10-21 | 0.0.1021.1558 | 新路径 433 s：`seg_counts xfer 7360, fill 24831, bad addr 0`，分页记录没有被拒的，不蓝屏。换出用 MDL 系统映射的修改通过 |
| 2026-10-21 | 0.0.1021.1745 | 新路径约 1270 s：`xfer 11602, fill 41053, bad addr 0`，不蓝屏 |
| 2026-10-21 | 0.0.1021.2025 | 新路径约 130 s：`xfer 1140, fill 2436, bad addr 0`，不蓝屏 |
| 2026-10-21 | 0.0.1021.2124 | 新路径开机后十几分钟（中间结束过一次 dwm）：`xfer 10196, fill 36615, bad addr 0`，不蓝屏 |
| 2026-10-21 | 0.0.1021.2245 | 新路径开机后约 6 分钟（中间结束过一次 dwm）：`xfer 3042, fill 7578, bad addr 0`，不蓝屏 |
| 2026-10-21 | 0.0.1021.2323 | 新路径开机约 2 分钟：`xfer 2, fill 3, bad addr 0`。dwm 能翻页以后，第 2 段几乎不再换出 |
| 2026-10-24 | 0.0.1024.1258 | H9 组全部通过；主机自测 `SELFTEST-CORE: PASS` |
| 2026-11-10 | — | 主机单测 H9 组 65 条通过（新增丢弃内容清零的范围 15 条） |
| 2026-11-10 | 30.0.1110.2202 | 复制模式与扩展模式各两次换分辨率、独占全屏进出：每条 `discard` 后都有 `discard zero` 一行（共 56 对）。清零耗时 8 294 400 字节 1 851～2 202 us（40 次平均 1 868 us），3 686 400 字节 822～824 us。常态桌面 60 秒与 `d3d11probe` 缺省组期间 0 次。复制模式换分辨率不再显示旧像素，切换处黑一两张连拍；E 0 |
| 2026-11-24 | 30.0.1123.1741 | 带 `AccessedPhysically` 的扫描测试分配（`F_SCANOUT_TEST`，8 MiB，光圈段）在驻留时收到 `MAP_APERTURE_SEGMENT`（段 1、偏移 0、2048 页，IOVA `0x40000000`），销毁时收到 `UNMAP_APERTURE_SEGMENT`；逐出后再驻留一次中间不撤下映射。`kmtprobe scanseg` 的 `lock2_rw` 与 `evict_reload_compare` 都一致，`RESULT PASS`，页错误 0。同一次开机里不带这一位的 dwm 主表面换入隐式系统内存段，翻页带回段号 0、地址 0，整次开机没有光圈映射 |
| 2026-11-25 | 30.0.1125.1200 | 开机前提、开机接管、直接翻转与独立翻转的能力查询、用户态预算满足：扫描分配映射到 IOVA `0x40000000`，`seg_counts map 7, unmap 2, faults 0`，`flip 763 / reject 0`；两组 `vop_mmu` 分页位为 1，固件窗口按恒等映射接管；`QueryAdapterInfo` 类型 19、28 都是 `Supported=1`；dwm 读到 `budget=5832613991`。VLC 窗口内硬件解码、拖动调整窗口 20 秒满足：显存 ETW 的 `MemoryTransfer` 事件 0 个，MAP 1699 次、UNMAP 1692 次，内核日志 E 行 0、故障 0。VLC 全屏加 PresentMon、第一个口叠加层探针、复制模式与第一个口 4K 与 DP 各翻页一次、停机交还、蓝屏与休眠恢复未运行（需要人在场） |
| 2026-12-10 | 30.0.1209.2345 | DP 目标下的翻页：Linkr 接第二个口、Pixio 经 USB-C 接 DP（1920×1080），扩展模式运行一晚，其间跑过 `DSP-MPO-FLIP:dp-source` 与停用、重新启用 GPU 设备各一次。停用之前 `gpudiag disp`：光圈 1024 MiB、已映射 57286656 字节，`seg_counts map 22, unmap 13, faults 0`，`flip 2148 / reject 0`，当前内核日志 55251 行里 E 行 0、`vop_mmu` 页错误 0、`map_aperture … rejected` 0；重新启用之后 `seg_counts map 8, unmap 2, faults 0`，`flip 33 / reject 0`，E 行 0。第一个口的叠加层与 4K 翻页、全屏视频的直接翻转仍未运行 |
| 2026-12-10 | 30.0.1210.147 | 第一个口的叠加层与 4K 翻页：Pixio 接第一个口 3840×2160@60、Linkr 接第二个口，切片 `DSP-MPO-YUV:caps-rgb` 通过；第一个口的 `-mpo` 探针 `mode composed=0 overlay=15`，叠加平面 `flip3 source 1 … layer 1 enabled 1 … window CLUSTER3, … seg 1 … dst 1440,810,2400,1350`，拒绝 0；探针之后 `seg_counts map 14, unmap 2, faults 0`，`flip 306 / reject 0` |
| 2026-12-10 | 30.0.1210.147 | 全屏视频的直接翻转：同一接法，VLC 3.0.24（`-I dummy --fullscreen`，放在 Pixio 那块桌面）全屏放 `pattern-720p-h264.mp4` 约 60 s。内核翻页行：VLC 的交换链 2560×1440 的三块缓冲（`seg 1`，pa `0x49ffc000`、`0x4836a000`、`0x491b3000` 轮换）作为第一个口的层 1（`CLUSTER3`）直接扫描，`src 0,0,2560,1440 dst 0,0,3840,2160`，`flip3 source 1 pass` 序号走到 #1536 以上；VLC 退出后 `set` 一笔回到层 0 的桌面（`CLUSTER2`、3840×2160）。期间 `seg_counts` 由 `map 18, unmap 12` 到 `map 24, unmap 18`，`faults 0`，翻页拒绝 0；这一段 32578 行日志里 E 行 0、页错误 0，W 行一条为 VLC 进程建的共享表面没有描述（`shared surface not described`）。`dflip-trace.ps1` 同时录了 20 s：DxgKrnl 285367 条，dwm 一侧没有录到 Dwm-Core 事件，这一次的判定只取内核翻页行 |
