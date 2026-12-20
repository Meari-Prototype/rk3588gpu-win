# 着色器模型 4.0 与 4.1 的排障

本文件写本模块出过的现象、原因、检查方法和处理。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| dwm 崩溃，事件 1000 的异常码 `c00000fd`，故障模块 `rk3588gpu_umd_arm64.DLL`，偏移落在 `__chkstk` 的页探测指令上 | 建着色器时的栈帧太大。`Shader_tgsi_translate` 原有两个 4096 项的栈数组，共 81,920 B，单帧 89,312 B。dwm 线程的栈大小未查到，越过栈底属推断 | 取 dwm 的转储，`kf 0x400` 看各帧用量，`!teb` 看线程的栈保留大小；或对 DLL 扫描 `bl __chkstk`，按序言的 `mov x15,#…` 算帧大小 | 两个数组改成堆分配，帧降到 7,328 B（`mov x15,#0x1CA`）。见下面"栈溢出" |
| dwm 崩溃循环，日志里 `Assertion failed: !indirect`，事件 1000 的异常码 `0xc0000409`，偏移在 abort 钩子里 | 上游 `tgsi_to_nir` 遇到不支持的 TGSI 就断言并终止进程。dwm 第一个顶点着色器包含索引数组的间接寻址，遇到这条检查 | 日志里搜索 `Assertion failed`，看它提供的文件与行号 | 断言改为返回错误，`Create*Shader` 上报 `E_OUTOFMEMORY` 并把字节码落盘 |
| `shader create failed #… reason=opcode <名字> (<编号>) in <阶段>_<版本>: instruction form not understood by the parser` | 指令的形状解析器无法识别，例如把着色器模型 5.0 的指令混在 4.x 的字节码里。翻译器直接采用解析器记下的原因，因此这一行写出操作码名字与编号 | 按日志里的 `hash=` 到 `C:\rock5t\tmp\shaders\` 找同名 `.dxbc`，用离线普查工具加 `--tgsi` 重放 | 让应用换编译目标（`ps_4_0` 或 `ps_4_1`）；确实要用就补这条指令的翻译 |
| `reason=unsupported opcode <名字> (<编号>) in <阶段>_<版本>: …`，或 `reason=no translation dispatch for SM5 opcode <名字> (<编号>) yet` | 前者是解析器在操作码表里标了错误原因：保留项、域、接口与子程序、调试指令与反馈类。后者是解析器已读懂、翻译分派还没有这一组。着色器模型 5.0 的分派属于[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`） | 按日志里的 `hash=` 到 `C:\rock5t\tmp\shaders\` 找同名 `.dxbc`，用离线普查工具加 `--tgsi` 重放 | 改用 `ps_4_0` 或 `ps_4_1`；要用着色器模型 5.0 就补这条指令的翻译 |
| `reason=unsupported D3D10 opcode`，行里没有操作码名字与编号 | 4.x 的保留项 `D3D10_SB_OPCODE_RESERVED0`（编号 107）在解析时只写原因、不置 `unsupported`，保住已经上板的路径；翻译器按 `opcode_xlate` 表的 `TGSI_LOG_UNSUPPORTED` 表项返回这句 | 按日志里的 `hash=` 找到同名 `.dxbc` 重放；在字节码转储里找操作码编号 107 的指令 | 正常编译器不会生成保留项。确认字节码来源，让应用改用正常编译选项，不补翻译 |
| （旧现象，现已支持）`reason=unsupported TGSI opcode`，且着色器里有函数调用（`call` 或 `label`） | 旧版 `tgsi_to_nir` 不支持子程序；现在 `label`、`call`、`callc` 都能翻，整条着色器可以创建 | 用 `--tgsi` 看 TGSI 里有没有 `CAL` | 无需处理；在旧驱动包里看到这一行时升级到含子程序支持的驱动包 |
| `reason=geometry shader not supported by this driver` | 驱动的 `create_gs_state` 钩子没填：GPU 架构低于 v10，或环境变量 `RK_GS=0` | 看同一份日志里几何着色器的能力位，以及进程环境里的 `RK_GS` | 去掉 `RK_GS=0`。几何着色器的模拟执行见[几何着色器编译与直接绘制](../../gs-so/gs-compile/README.md) |
| `reason=out of memory for temp tables` | 翻译器的两张临时表分配失败 | 看进程内存与提交量 | 内存不足，不是翻译问题 |

## 栈溢出

- 现象来自一次真实的 dwm 崩溃：第二台虚拟显示器创建后约 13 秒，dwm 崩在 `__chkstk` 的页探测指令上，异常码 `c00000fd`。
- 原因：`Shader_tgsi_translate` 里两个 4096 项的数组放在栈上，单帧达到 89,312 B。dwm 线程的栈大小未查到；按 512 KB 参照估算，需要深调用链与大帧叠加才能用到栈底 `[推断]`。
- 检查：同一个 DLL 里共 39 个需要栈探测的调用点，本帧最大。没有转储时，无法确定是哪一个调用点探测失败。
- 改法：两个成员改成指针，在函数入口用清零分配，在两个出口前释放。清零分配是为了保住原先 memset 提供的全 0 初值，翻译结果不变。
- 改后帧 7,328 B，翻译结果与改前逐字节相同。
- 这一改只压掉了最大的那一帧。同一个 DLL 里还有 11,440 B 与 8,304 B 的帧，深调用链上仍可能不够。

## 断言改为返回错误

- 现象：dwm 的第一个顶点着色器包含索引数组的间接寻址，`tgsi_to_nir` 的 `assert(!indirect)` 终止进程，dwm 反复重启。
- 原因：上游 `tgsi_to_nir` 只服务不会发出这类寻址的前端。驱动运行在 dwm 里，进程终止会让整个桌面停止。
- 处理：`tgsi_to_nir.c` 里 6 处同类断言改为记下原因并返回空，经过 `Create*Shader` 的失败路径。开发板实测：断言 0 条，回归全部通过；验证记录见 [testing.md](testing.md)。
- 取证：UMD 日志按进程号追加，重启不清空，旧段落会随新进程一起被读回。判断时只识别包含 `=== log start:` 段头的段落。搜索断言时区分大小写，避免误中每份日志都有的 `abort hooks: on`。

## 取证据

1. 先看日志里的失败行。`shader create failed` 一行日志含阶段、字节码哈希、长度与原因。
2. 按 `hash=` 取字节码。转储缺省关，先建开关文件 `C:\rock5t\tmp\rk_umd_dump_shaders.txt`（空文件即可）再复现；打开后失败的着色器都落盘，文件名就是字节码的 SHA1。
3. 用离线普查工具重放那一份，加 `--tgsi` 看 TGSI、加 `--nir` 看 NIR。
4. 要看全部着色器时，在 `C:\rock5t\tmp\rk_umd_dump_shaders.txt` 里写 `all` 再复现。
