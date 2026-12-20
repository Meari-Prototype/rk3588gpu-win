# Vulkan 与 OpenGL 注册的测试

本文件写本模块的上板步骤、判据、判读与验证记录。查找链的五步与 x64 路线见 [design.md](design.md)，板上已有的证据见 [README.md](README.md)。本模块没有主机单元测试，判据都在板上。

## 上板步骤

生成驱动包、装包、开来宾与收尾的共用步骤见[中模块的汇总页](../testing.md)。

1. 建好虚拟机后，清点来宾里的加载器。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Inventory
   ```

   结果：`LOADER` 三行都是 `present=1`，`vulkan-1.dll` 是 `1.3.277.0`、`opengl32.dll` 是 `10.0.26100.1150`、`OpenCL.dll` 是 `3.0.6.0`（开发板实测）。
2. 来宾运行 Vulkan 的程序，ARM64 与 x64 各一次。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name vkmini-arm64 -Probe <mesa>\tests\out\arm64\vkmini.exe
   ```

   `vkmini` 与 `vkcompute` 各 ARM64 与 x64 一次。结果按下面的判据分两支判，取回的 `stdout.txt`、`stderr.txt` 与 `d3d10umd-*.log` 保存下来。程序超时或停止响应判 FAIL：来宾无响应时命令不返回、取不到设备名，日志只是写原因的诊断材料，按"未确认项与核对方法"取。
3. 来宾运行 `wgltri`，ARM64 与 x64 各一次。

   结果：报出含 `Panfrost` 的 renderer 即通过。无法创建 WGL 上下文时按下面"判读"一节换交互会话重跑；仍失败判 FAIL。
4. 来宾运行 `clprobe -loader`，ARM64 一次。

   结果：末行 `RESULT pass=6 fail=0 exit=0`，设备名 `Mali-G610 MC4 (Panfrost)`（开发板实测）。

## 判据

| 情形 | 判 |
|---|---|
| 程序报出本 GPU 的设备名或 renderer | 通过 |
| 枚举不到设备（没有报出设备名），或无法创建上下文 | 判 FAIL。没有设备名说明 ICD 没有建起来。`wgltri` 在会话 0 里无法创建上下文时先换交互会话重跑（见"判读"一节），交互会话里仍失败判 FAIL。原因按下一节分 |
| 程序超时 | 判 FAIL。脚本限 300 秒，到时进程被结束、命令不返回，枚举没有走完。开发板实测：两个 Vulkan 值是 `REG_MULTI_SZ` 时，`vkmini` 两个架构都在 301 秒被终止，同一轮的 `vkcompute` 两个架构都通过 |
| 来宾里没有 `vulkan-1.dll` | Vulkan 两项记"缺加载器"，前提不满足、不能记通过；结论里写明缺加载器 |
| 程序停止响应 | 判 FAIL：命令不返回即取不到设备名。记停在哪一步，先看跟踪日志（`RKSHIM TRACE` 与 `RKVKTRACE` 行），再按"未确认项与核对方法"取加载器日志，日志不再增加时按下一节取转储 |

判读先看程序有没有报出设备名。报出即通过；没报出即 FAIL，再按下一节写原因。

## 判读：枚举不到设备时

按[查找链](design.md)的五步定原因，写清是哪一步：

1. 第 1 步失败：加载器没装上。查看模块列表里有没有 `vulkan-1.dll`；x64 进程装入纯 ARM64 的文件会失败，错误码 193。
2. 第 2 步失败：加载器没读到注册值。查适配器键里的 `VulkanDriverName` 在不在，以及 `D3DKMTEnumAdapters2` 枚举到几个适配器。x64 进程读 `VulkanDriverName`，不读 `VulkanDriverNameWow`。
3. 第 3 步失败：路径没翻译。查模块列表里装进来的路径是来宾的 `HostDriverStore` 还是宿主的 `DriverStore`。
4. 第 4 步失败：清单没读到。看 `VK_LOADER_DEBUG=all` 的 stderr 里有没有读到 `panfrost_icd.aarch64.json` 与它的 `library_path`。
5. 第 5 步失败：垫片装不上实体。模块列表里没有 `vulkan_panfrost_x64.dll`（x64）或 `vulkan_panfrost_arm64.dll`（ARM64）时，用调试器或在 DebugView 里找 `RKSHIM` 开头的行，行里有实体全路径与 `GetLastError`（`umdfwd/shimcore.h` 的 `rk_fail`）。

`wgltri` 在会话 0 里可能无法创建 WGL 上下文。这时先换一个交互会话重跑；交互会话里仍然失败判 FAIL（切片 `wgltri-console` 走的就是交互会话）。会话 0 的失败只说明环境限制，换会话后仍失败才是本驱动这条路的问题。开发板实测：会话 0 里 `wgltri` 无法创建 WGL 上下文。

## 程序停止响应时取转储与分析

跟踪日志与加载器日志只能说明停在哪一行。要判断谁持加载器锁、在等什么，取一次停止响应进程的整进程转储。转储里有全部线程的调用栈。

取转储的脚本是 `tools\board\guest-hang-dump.ps1`。它在宿主上运行，经 PowerShell Direct 进来宾。来宾名与账户同 `run-in-guest.ps1`。

1. 在宿主上运行取证脚本。`-Probe` 是宿主上的绝对路径。`-WaitSec` 是启动后等多久才抓转储，缺省 60 秒。`vkmini` 不要给 `-ProbeArgs`：它遇到不认识的参数会打 usage 并退出 64。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\guest-hang-dump.ps1 -Probe C:\rock5t\tmp\vkmini.exe -WaitSec 60
   ```

   结果：每一步先打一行 `STEP`；程序仍不退出时有一行 `DUMP ... bytes=<n> rc=0 type=0x1026`，`rc=0` 表示写出成功。程序在等待期内自己退出的不写转储，照旧打 `EXIT`、`MODULES` 与 `KILL` 行。末行是 `RESULT dump=1 bytes=<n> out=<目录>`。失败时末行是 `FAIL <步骤> <原因>`，退出码 1。

2. 脚本取回的文件在 `-OutDir`，缺省 `C:\rock5t\virt\out\hang-dump\`：

   | 文件 | 内容 |
   |---|---|
   | `hang-<pid>.dmp` | 整进程转储。类型 `0x1026` 含全部线程上下文、全部内存、句柄与已卸载模块 |
   | `vulkan-1.dll` | 来宾进程实际装入的加载器，版本以板上为准 |
   | `vulkan_panfrost*.dll` | 进程装入的垫片与实体 |
   | 同名 `.pdb` | 来宾驱动目录里有这个文件时才取；驱动包通常不带 PDB：驱动包的 INF 只装驱动文件，PDB 不进包 `[推断]` |
   | `guest-hang-dump.ps1` | 来宾里实际执行的那份脚本，与宿主上写的逐字相同 |

   进程在列出模块之后被结束。`MODULE` 行给出每个取回文件的路径。

3. 在电脑上用 `kd` 分析。`dx` 这一条要求 Windows SDK 10.0.2xxxx 及以上的 `kd` 或 WinDbg。用调试器读转储时，命令写进命令文件，读回检查后再运行；`stdin` 从只含 `q` 的文件重定向，外面用超时包住。命令出错时调试器跳过余下的命令（包括 `q`），转入交互模式后不退出。

   a. 把 `.dmp` 与取回的 DLL、PDB 放进同一个目录。

   b. 把下列内容写入 `hang.cmd`。`<转储同目录>` 换成第 a 步的目录。

   ```
   .lines
   .exepath <转储同目录>
   .sympath <转储同目录>;srv*
   .reload /f
   ~*k
   !locks
   !cs -s ntdll!LdrpLoaderLock
   dx @$curprocess.Environment.EnvironmentBlock.Ldr
   lm
   q
   ```

   `.sympath` 末尾保留 `srv*`：只写本地目录会整体替换符号路径，`ntdll` 没符号时 `!locks` 与 `!cs` 都失败（`Bad symbols for NTDLL (error 3)`）。分析机要能访问符号服务器，或已有本地符号缓存。

   c. 建立只含一行 `q` 的 `q.txt`，读回核对两个文件：

   ```
   Get-Content -LiteralPath .\hang.cmd, .\q.txt
   ```

   d. 在 Git Bash 里执行。`timeout` 是 GNU coreutils 的命令，只在 Git Bash 里成立，不要粘到 cmd 或 PowerShell。`q.txt` 作标准输入：

   ```
   timeout 120s "/c/Program Files (x86)/Windows Kits/10/Debuggers/x64/kd.exe" -z '<转储路径>' -cf '<hang.cmd 的路径>' < '<q.txt 的 Git Bash 路径>'
   ```

   结果：`~*k` 给出每个线程的调用栈。模块显示 `private pdb symbols` 才说明 PDB 已匹配。显示 `export symbols` 或没有符号时，栈上只有模块名与偏移。

4. 看下面几处：

   - 栈里停在 `windows_get_device_registry_` 一类的线程：加载器在枚举设备注册表。对照是宿主的一份加载器日志。那份日志里，这一行的下一行是 `windows_get_device_registry_files: found no registry files`（开发板实测）。
   - 栈里停在 `NtWaitForSingleObject`、`NtWaitForMultipleObjects` 或 `WaitForSingleObjectEx` 的线程：它在等一个对象。看同一栈上更靠内的帧，找出是谁要它等。
   - 加载器锁的持有者：`!locks` 列出被持有的临界区，需要 ntdll 符号，用户态转储里可用。加载器锁是 `ntdll!LdrpLoaderLock` 这个 `_RTL_CRITICAL_SECTION`。`!cs -s ntdll!LdrpLoaderLock` 给出它的 `OwningThread`，再到 `~*k` 里找那个线程的编号。
   - 已装入哪些模块：`dx @$curprocess.Environment.EnvironmentBlock.Ldr` 返回 `_PEB_LDR_DATA *`。它给出已装入模块的三个链表（加载、内存、初始化），不是锁的状态。
   - `vkCreateInstance` 是否已经在栈上：没有它，说明进程停在加载器内部、未进入 ICD。有它、且更靠内的帧在本驱动的 DLL 里，说明停在本驱动一侧。来宾加载器 1.3.277.0 没有私有符号，函数名可能只有 `vulkan-1+偏移`，以公开符号给出的名字为准 `[推断]`。

   限制：来宾的 PowerShell 是 ARM64，对 x64 进程写转储是跨架构路径，本机自测无法验证。因此，取 x64 转储时先核对 `DUMP ... rc=0` 与 `MODULES matched>=2`；`rc` 非 0 时记下返回码再核对，不据此判定脚本有误。

   x64 与 ARM64 取哪一份：取停止响应的架构。当 x64 停止响应而来宾 ARM64 的 `vkmini` 通过时，取 x64 的（开发板实测：这种情形出现在两个 Vulkan 值是 `REG_MULTI_SZ` 时）。要对照时用 `guest-hang-dump.ps1 -Probe <arm64 的 vkmini.exe>` 再取一份 ARM64 转储。两份用同一份命令文件看。

> 注意：转储类型 `0x1026` 含全部内存，大小接近进程的提交量。来宾硬盘要先留出足够空间。抓之前不用手工清理：脚本每次运行会先删 `-OutDir` 里的 `.dmp`、`vulkan*.dll` 与 `.pdb`。

### ARM64EC 转储里取 `D3DKMTQueryAdapterInfo` 参数

ARM64EC 帧不能按 x64 的 `kv` 参数列读首参。停在 `win32u!#NtGdiDdDDIQueryAdapterInfo` 时，当前帧使用 ARM64 寄存器：首参在 `x0`，程序计数器是 `@pc`，不是 `@rip`。先 `~0s` 切到主线程，再执行 `r`。`kv` 仍用于看调用栈，但它的 `Args to Child` 不作为这个混合栈的取参依据。

`x0` 指向 `D3DKMT_QUERYADAPTERINFO`。64 位布局与注册表私有数据的偏移如下 `[SDK: shared/d3dkmthk.h:2470-2476；SDK: shared/d3dukmdt.h:2014-2064]`：

| 字段 | 偏移或大小 |
|---|---|
| `hAdapter` / `Type` | `0x00` / `0x04` |
| `pPrivateDriverData` / `PrivateDriverDataSize` | `0x08` / `0x10` |
| `QueryType` / `QueryFlags` | 私有数据内 `0x00` / `0x04` |
| `ValueName` | 私有数据内 `0x08`，最多 `MAX_PATH` 个 UTF-16 字符 |
| `ValueType` / `PhysicalAdapterIndex` | 私有数据内 `0x210` / `0x214` |
| `OutputValueSize` / `Status` | 私有数据内 `0x218` / `0x21c` |
| `OutputString` | 私有数据内 `0x220` |
| `sizeof(D3DDDI_QUERYREGISTRY_INFO)` | `0x228`；输出区容量 = `PrivateDriverDataSize - 0x228` |

把下列命令追加到上一节的 `hang.cmd`，读回核对后照旧用 `q.txt` 和超时运行。它们只读转储：

```
~0s
r
u @pc-0x20 @pc+0x20
dq @x0 L4
dq poi(@x0+8) L50
du poi(@x0+8)+8
db poi(@x0+8)+0x210 L20
du poi(@x0+8)+0x220 L78
```

- `dq @x0 L4` 第一个八字节的低 32 位是 `hAdapter`，高 32 位是 `Type`；第二个八字节是私有数据指针；第三个八字节的低 32 位是 `PrivateDriverDataSize`。
- `du poi(@x0+8)+8` 打值名。`db ...+0x210 L20` 依次给出 `ValueType`、`PhysicalAdapterIndex`、`OutputValueSize` 与 `Status`。
- 最后一条按当前转储的 240 字节输出区读 120 个 UTF-16 字符。分析其它转储时先算容量，容量较小时缩短 `L` 的数量，不要越界读取。
- `uf <函数起始地址>` 反汇编加载器函数。公共符号给出返回地址在 `windows_read_manifest_from_d3d_adapters+0x270` 时，从该地址减去 `0x270` 就是这份转储里的函数起始地址。重点看 `Status == BUFFER_OVERFLOW` 分支是否从栈上的初始结构取 `OutputValueSize`、是否扩容后跳回查询，以及有没有次数上限；不要把当前堆缓冲区的回执字段误当成分配来源。

现有转储的解释是：`Type=48`，值名 `VulkanDriverName`，`QueryType=ADAPTERKEY`，`TranslatePath=1`，`ValueType=REG_MULTI_SZ`。第一次取大小要求 240 字节；提供 240 字节输出区后，上一轮回执是 `Status=BUFFER_OVERFLOW`、`OutputValueSize=246`。转储没有提供 246 字节容量。实际加载器的后续重试仍按栈上 `initial.OutputValueSize=240` 分配，当前堆上的 246 不参与容量计算。完整字段与归因见 [design.md](design.md) 的"来宾里的现象"。

快照停在 `svc` 之后、系统调用包装返回之前，因此 `w0` 不是当前调用已经返回的 NTSTATUS，输出字段也只能视为进入当前调用前的上一轮回执。反汇编显示上一轮 NTSTATUS 为 0 才会进入重试。分析时不要把"当前调用尚未返回"写成"当前调用返回失败"。

## 来宾查询探针

`vkregprobe` 复现加载器的查询顺序与参数，但给重试加上限。源码与独立构建脚本在 `mesa\tests\vkregprobe\`。它不加载 Vulkan，也不修改注册表或系统文件。

1. 在电脑上构建两个架构：

   ```
   pwsh -NoProfile -File mesa\tests\vkregprobe\build.ps1 -Arch all
   ```

   产物是 `mesa\tests\out\x64\vkregprobe.exe` 与 `mesa\tests\out\arm64\vkregprobe.exe`。脚本要求编译 0 警告，并核对 PE Machine 分别为 `0x8664`、`0xAA64`。
2. 在宿主分别运行一次，由来宾运行脚本拷入并执行：

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name vkregprobe-arm64 -Probe <mesa>\tests\out\arm64\vkregprobe.exe -ProbeArgs "-loop 50"
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name vkregprobe-x64 -Probe <mesa>\tests\out\x64\vkregprobe.exe -ProbeArgs "-loop 50"
   ```

3. 第 2 步有 `LOOP_DIFF` 时，再用 ARM64 那份各运行一次三种对照，参数依次换成 `-loop 50 -fill 00`、`-loop 50 -fill 6e`、`-loop 50 -value OpenGLDriverName`，名字各取一个不同的 `-Name`。前两种看结果随不随输出区的旧内容变，第三种看本驱动以 `REG_SZ` 写的值会不会多出字符串。

### 一轮做什么

探针的一轮与加载器 1.3.277 的 `windows_read_manifest_from_d3d_adapters` 相同。下面几条取自来宾 `vulkan-1.dll` 1.3.277.0 的反汇编：

1. 两次 `D3DKMTEnumAdapters2`：先取个数，再取适配器表。适配器句柄不关，加载器也不关。两次枚举的任何非零 NTSTATUS 都算该轮失败。
2. 每个适配器在栈上建查询：`ADAPTERKEY`、`TranslatePath=1`、`REG_MULTI_SZ`、值名，`PrivateDriverDataSize` 是 `0x228`。NTSTATUS 非零时改 `REG_SZ` 再查一次；仍非零、或状态不是 `BUFFER_OVERFLOW` 时跳到下一个适配器（`QUERY_STOP`）。
3. 溢出时按栈上第一次回的 `OutputValueSize` 加 `0x228` 给堆缓冲区 `realloc`。这块堆缓冲区一轮里各适配器共用：只在第一次分配时拷入栈上的请求头，后面的适配器沿用上一个适配器留下的请求头与输出区内容，输出区不清零。
4. 在堆缓冲区上反复查，直到状态不是 `BUFFER_OVERFLOW`。加载器不数次数，也不看堆上本次回的大小。NTSTATUS 非零、或最后的状态不是 `SUCCESS` 时，加载器退出整个函数，后面的适配器在该轮不再查（`QUERY_ABORT`）。
5. 成功时加载器把 `REG_MULTI_SZ` 里的每一个字符串都当成一份清单路径加进列表，直到遇到空串为止。

探针只多加两个上限：每个适配器最多查 12 次（`QUERY_LIMIT`），输出区最多 1 MiB（`SIZE_LIMIT`）。

### 参数

| 参数 | 取值 | 缺省 | 说明 |
|---|---|---|---|
| `-loop N` | 1 到 1000 | 1 | 同一进程里做 N 轮。第 1 轮打全部行，之后只打与第 1 轮不同的适配器 |
| `-fill XX` | 十六进制字节，例如 `00`、`6e` | 不填 | 每次在堆缓冲区上查之前，把输出区（从结构里的 `OutputString` 起到缓冲区末尾）填成这个字节。不给时与加载器一样保留旧内容 |
| `-value NAME` | 值名 | `VulkanDriverName` | 查别的注册值，例如本驱动以 `REG_SZ` 写的 `OpenGLDriverName` |

参数不合时打 `USAGE` 与 `RESULT usage=<原因> arg="<参数>" exit=2`，退出码 2。

### 输出行

| 行 | 什么时候打 | 内容 |
|---|---|---|
| `ARCH`、`LIMIT`、`MODE` | 开头 | 架构；两个上限、结构大小 552 与 `OutputString` 的偏移 544；轮数、填充字节、值名 |
| `ENUM`、`ADAPTER`、`QUERY` | 第 1 轮 | 枚举、每个适配器、每一次查询的类型、容量、NTSTATUS、注册表状态与 `OutputValueSize` |
| `RAW` | 第 1 轮每次堆缓冲区查询之后；后面各轮有差别的适配器 | 见下 |
| `MANIFEST` | 第 1 轮成功时 | 每个字符串一行 |
| `QUERY_STOP`、`QUERY_LIMIT`、`SIZE_LIMIT`、`QUERY_ABORT` | 第 1 轮 | 见上一节 |
| `LOOP_DIFF` | 第 2 轮起，某个适配器与第 1 轮有任何一项不同 | 第几轮、适配器、栈上那次与堆上第一次的 `大小/状态/NTSTATUS`、查了几次、结果、字符串个数，后面是第 1 轮的同一组值 |
| `LOOP_RESULT` | `-loop` 大于 1 时 | 轮数、适配器数、有差别的轮数与条数、堆上第一次仍回溢出的次数（`second_overflow`）、到上限的次数、提前结束的次数 |
| `RESULT` | 末行 | 各轮累计的查询数、清单数、上限数与停下数，`exit=` |

`RAW` 行写出这一次回执的原始字节：

```
RAW iter=1 adapter=2 call=3 status=SUCCESS(0) output_size=190 area=214 strings=1 tail=360034002e006a0073006f006e000000 tail_text="64.json|" after=6e000000000000000000000000000000
```

- `area` 是输出区的字节数，等于容量加结构里联合体的 8 字节。
- `tail` 是 `OutputValueSize` 以内末尾的 16 个字节；`tail_text` 把它按 UTF-16 字符写出，NUL 写 `|`，不可打印的写 `.`。
- `after` 是紧跟在 `OutputValueSize` 后面、输出区以内的至多 16 个字节。
- `strings` 是 `OutputValueSize` 以内、空串之前的字符串个数。

多出的字符在 `tail` 里，说明系统把它计入了值；只在 `after` 里，说明它是输出区的旧内容，不属于这次的值。上面这行取自电脑：共用的堆缓冲区里，上一个适配器的路径长 2 个字符，它最后的 `n` 留在 `after` 的开头，`OutputValueSize` 不含它。

### 判读

逐项比较两个架构的第 1 轮与各轮的 `LOOP_DIFF`：

- 两个 Vulkan 值是 `REG_SZ` 时：适配器 0 与 1 都是 `strings=1`，没有 `LOOP_DIFF`，`LOOP_RESULT` 里 `second_overflow=0`；适配器 2 `QUERY_STOP ... 0xC0000034`。两个值还是 `REG_MULTI_SZ` 时第 1 轮是：适配器 0 先 240、后 `SUCCESS` 230，`strings=1`；适配器 1 先 240、后 `SUCCESS` 234，`strings=2`，`tail_text` 以 `json|n||` 结尾。
- `LOOP_DIFF` 里堆上第一次的大小变了、或 `second=.../BUFFER_OVERFLOW/...` 与 `outcome=limit`：探针在同一进程里复现了加载器的无限重试，`second_overflow` 大于 0。先核对宿主上两个值的类型是不是 `REG_SZ`、来宾虚拟硬盘是不是按新包重做的。
- 不同的填充字节下结果不同：系统按输出区的旧内容算值的长度。三步判法、上板结果与修改方法见 [troubleshooting.md](troubleshooting.md) 的"多出 `"n"` 的判法"。

`QUERY_LIMIT ... reason=buffer_overflow` 表示探针主动停止重试，不是停在系统调用里；`initial_output_size` 是实际采用的容量，`current_output_size` 只是当前回执。单个适配器没有这个值只记 `QUERY_STOP`，不使进程失败；API 解析、适配器枚举、`QUERY_ABORT` 或内存分配失败才退出 1。诊断完成时末行是 `RESULT adapters=<n> queries=<n> manifests=<n> limited=<n> stops=<n> exit=0`。

电脑实测（x64、`-loop 20`，电脑没有本 GPU）：5 个适配器、4 份清单，NVIDIA 与 Intel 的 `VulkanDriverName` 都是 `REG_SZ`（先查 `REG_MULTI_SZ` 回 `0xC000000D`），首次大小比实际多 16 字节，20 轮没有差别：`LOOP_RESULT iterations=20 adapters=5 diff_iterations=0 diffs=0 second_overflow=0 limited=0 aborts=0 failed_iterations=0`。加 `-fill 6e` 时 `after` 全是 `6e`，大小不变：电脑上系统不读输出区的旧内容。

### 强制清单绕法

`VK_DRIVER_FILES` 仅在不提权的进程里生效，因此用 `run-in-guest.ps1 -Limited` 运行。`-Probe` 给一个 `.cmd` 包装脚本：它把进程级 `VK_DRIVER_FILES` 设为来宾 `C:\Windows\System32\HostDriverStore\FileRepository\rk3588gpu.inf_arm64_*\panfrost_icd.aarch64.json` 的全路径，再起同目录的 x64 `vkmini` 或 `vkcompute`；`-Files` 带上那个程序。

```
pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name vkdf-vkmini-x64-lim -Probe C:\rock5t\tmp\vkdf-vkmini-x64.cmd -Files <包里的 x64 vkmini.exe> -Limited -TimeoutSec 120
```

结果：两行 `GUEST RUN token ... elevated=0`；设 `VK_LOADER_DEBUG=all` 时 `stderr.txt` 里没有 `Loader is running with elevated permissions`，也没有 `Checking for Driver Manifest files in Registry`；末行 `RESULT exit=0`，`stdout.txt` 里 `RESULT devices=1`。不设 `VK_DRIVER_FILES`、只加 `-Limited` 时程序仍走注册表扫描，结果与提权时一样时有时无。不要用 `VK_ADD_DRIVER_FILES` 代替，它不会跳过自动注册表扫描。系统 `vulkan-1.dll` 保持不变。

## 未确认项与核对方法

下表把 ARM64 与 x64 两条路线的结论与仍未确认的环节列在一起。命令都在开发板上用 PowerShell Direct 进来宾执行；`run-in-guest.ps1` 的取回文件在宿主 `C:\rock5t\virt\out\<名>\`。

| 项 | 现状 | 上板看什么 |
|---|---|---|
| 来宾 `vulkan-1.dll` 的 x64 视图 | 已确认。x64 进程的模块表里有 `vulkan-1.dll`，因此这份 1.3.277.0 有 x64 可装的视图（开发板实测）。它是 ARM64X（PE 头机器类型 `0xAA64`），见 [design.md](design.md#结论与未确认) 的"结论与未确认"；系统自带的 `System32` 加载器是 ARM64X（`tools/build.ps1` 中打包 OpenCL 一段的说明） | 不需要再查。要区分视图时读 `vulkan-1.dll` 的 PE 头；没有 x64 视图时 x64 进程报错误码 193 |
| x64 进程走到哪一步 | 已确认。开发板实测：两个 Vulkan 值是 `REG_MULTI_SZ` 时，主线程在第一次 `vkEnumerateInstanceExtensionProperties` 的驱动扫描里反复调 `D3DKMTQueryAdapterInfo(QUERYREGISTRY)`，不在 `vkCreateInstance`，也没有等待加载器锁。改成 `REG_SZ` 后，`vkregprobe -loop 50` 在 ARM64 与 x64 上都是 `diff_iterations=0 diffs=0 second_overflow=0`；x64 `vkmini` 在提权与受限令牌下各 5 次通过，`vkcompute` 在提权下 5 次通过 | 不需要再查。要复核时先运行两种架构的 `vkregprobe`，比较每轮 `OutputValueSize` 与 `Status`。需要再看进程时按跟踪日志判加载器有没有向本驱动索取入口 |
| `HostDriverStore` 里的 x64 实体 | 已确认。`vulkan_panfrost_x64.dll` 在来宾的同一个 HostDriverStore 目录里，19,660,288 字节（开发板实测） | 不需要再查。装新包后按原命令列一遍长度：`$d=(Get-ChildItem "$env:SystemRoot\System32\HostDriverStore\FileRepository" -Directory -Filter 'rk3588gpu.inf_arm64_*').FullName; Get-ChildItem $d -Filter 'vulkan_panfrost*.dll' \| Select-Object Name,Length` |
| x64 实体的机器类型 | 已确认 `8664`（开发板实测）。构建时也按 x64 PE 核（`tools/build.ps1` 的 `Test-PeMachine`） | 不需要再查 |
| 来宾适配器键里的 Vulkan 值 | 已确认。两条显示类适配器键的 `VulkanDriverName` 与 `VulkanDriverNameWow` 都读不到值；加载器经 PnP 注册表找到清单（开发板实测） | 不需要再查。换包后要复核时在来宾执行 `Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\000*' \| Select-Object PSChildName,VulkanDriverName,VulkanDriverNameWow`，两个值都为空时与本次相同 |
| 加载器调试输出 | 已确认。来宾设机器级 `VK_LOADER_DEBUG=all` 后重新运行，`stderr.txt` 有 15540 字节，能看到两次扫描（开发板实测） | 命令：`Invoke-Command -VMName rk-guest -Credential rkguest -ScriptBlock { [Environment]::SetEnvironmentVariable('VK_LOADER_DEBUG','all','Machine') }`，重新运行 `run-in-guest.ps1`，看 `stderr.txt`；运行结束后把它设回 `$null` |
| 强制清单能不能绕过 | 实际加载器有搜索路径优先、跳过注册表的分支；提权进程里加载器忽略这个变量（开发板实测，PowerShell Direct 与 `runas /trustlevel:0x20000` 起的都算提权）。开发板实测：`-Limited` 降为 `Medium` 的令牌（`integrity=Medium elevated=0`）能启动程序，注册值是 `REG_SZ` 时，x64 `vkmini` 5 次都通过。不提权时设这个变量的效果没有开发板记录 | 按"强制清单绕法"用 `-Limited` 运行。不设与设 `VK_DRIVER_FILES` 各运行 5 次，记下通过次数。旧名 `VK_ICD_FILENAMES` 只在前者不可用时试。不要用 `VK_ADD_DRIVER_FILES`，它仍走自动扫描 |
| 事件日志 | 未确认 | 在来宾执行 `Get-WinEvent -FilterHashtable @{LogName='Application'; StartTime=(Get-Date).AddMinutes(-20)} -ErrorAction SilentlyContinue \| Where-Object { $_.ProviderName -in @('Application Hang','Application Error') } \| Select-Object TimeCreated,ProviderName,Id,Message`。判据：有 `vkmini` 的 AppHang 时看等待链；有 AppCrash 时看异常码；没有事件说明进程是被脚本的限时结束的 |
| ARM64 的 Vulkan 注册与翻译 | 已确认。开发板实测：来宾里 `vkmini` ARM64 装入加载器并枚举到设备 | 不需要再查；那两个设备是 kmod 的旧判定，见 [kmod 的测试](../../umd-guest/kmod/testing.md) |
| OpenGL 的注册值在来宾里被翻译 | 未确认。`wgltri` 的 ARM64 与 x64 都停在 `pixel format + wglCreateContext`（开发板实测） | 切片 `VRT-GST-ICD:wgltri-console` 在来宾的交互会话里运行 ARM64 的 `wgltri`（见下文"开发板切片"），看它越过这一行后的 `GL_RENDERER` 是否含 `Panfrost` |
| Vulkan、OpenGL 的垫片装实体 | 来宾的 Vulkan 两个架构与 OpenCL 的 ARM64 已确认：x64 进程的模块表里 `vulkan_panfrost.dll` 与 `vulkan_panfrost_x64.dll` 都装入了（开发板实测）。OpenGL 未确认 | 看两行的设备名或 renderer 名；没有时按"实体装不上"一行找诊断 |
| 32 位进程的路径 | 已确认。开发板实测：来宾 x86 `vkmini` 提权运行通过 | 不需要再查。要看装入的模块路径时放一个 x86 探针进来宾 |

在开发板上测试时，先按本节的表取 x64 的日志。程序本身按四项判定。来宾里的 `vkmini`、`vkcompute` 在 ARM64 与 x64 上各运行一次，报出本 GPU 的设备名。`wgltri` 报出含 `Panfrost` 的 renderer。`wgltri` 在 PowerShell Direct 的会话 0 里无法创建 WGL 上下文时，换交互会话重跑；交互会话里仍失败判 FAIL。`vulkan-1.dll` 不在来宾时 Vulkan 两项记"缺加载器"，前提不满足、不能记通过。程序停止响应判 FAIL，记停在哪一步。程序超时或没有报出设备名同样判 FAIL。失败原因按[查找链](design.md)的五步分。第 1 步是加载器没装上。第 2 步是加载器没读到值。第 3 步是路径没翻译。第 4 步是清单没读到。第 5 步是垫片无法装入实体。

## 开发板切片

切片 `VRT-GST-ICD:wgltri-console`（同目录 `board-checks.psd1`）把 `wgltri` 从 PowerShell Direct 的会话 0 换到来宾的交互会话里运行，判定全部取读数，不需要有人在场。它要开虚拟机监控程序的那次启动（这次启动可能停止响应或蓝屏，前提与恢复见[平台与工具的测试](../../platform/testing.md)）与一台正在运行、带 GPU 分区适配器的 `rk-guest`；切片自己不改启动项、不重启整板，普通启动下前提不满足，判 INVALID。

1. 只读一步：监控程序与 `vmms` 在、`rk-guest` 在运行且心跳正常、有 GPU 分区适配器、密码文件在（不读文件内容）。
2. 展开 `virt-tools.zip`（与 `VRT-PLAT-VM:recover` 同一个包，生成方法见[来宾搭建的测试](../../platform/guest-vm/testing.md)的"开发板切片"）。
3. 在板上写两个小文件：`wgl-console.cmd` 用来宾的 Windows PowerShell 运行 `wgl-console.ps1`；后者在来宾里以当前账户 `rkguest` 注册一个登录类型为 Interactive 的计划任务，任务用 `cmd` 运行 `C:\rktest\wgltri.exe -t 60000` 并把输出写进文件，启动任务、至多等 120 秒，打印任务状态、退出码与 `wgltri` 的输出，最后删去任务。`run-in-guest.ps1` 把这两个文件与包里 `vulkan\` 下的 ARM64 `wgltri.exe` 拷进来宾运行。`wgltri` 不带 app-local 的 `opengl32.dll`，走来宾的系统 `opengl32` 与本驱动注册的 OpenGL 驱动。

| 项 | 判据 |
|---|---|
| 交互会话 | 来宾控制台有 `rkguest` 的桌面（`explorer` 进程，`rkguest` 开机自动登录）。没有时是前提不满足，判 INVALID |
| 计划任务 | `task state=Ready lastresult=0` |
| `wgltri` | 末行 `RESULT pass=5 fail=0 exit=0`，renderer 含 `Panfrost` |
| 运行脚本 | `run-in-guest.ps1` 末行 `RESULT exit=0` |
| 宿主内核日志 | 没有 `E` 级行，没有页错误与超时恢复 |

`wgltri` 只建隐藏窗口，画面也只在来宾的虚拟显示器上，开发板的显示器上没有画面。x64 的 `wgltri` 不在包的固定位置（只随探针名单进 `probe-x64\`），本切片只运行 ARM64。

## 判据汇总

本表列出本模块的源码范围与开发板切片：`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VRT-GST-ICD:wgltri-console`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/rk3588gpu.inf`、`gpu-win:umdfwd/shimcore.h` | — |
| `wgltri-console` | 切片 | `VRT-GST-ICD:wgltri-console` | — |

- `code` 取来宾里找到驱动要经过的两处：INF 写的六个注册值与装进 `%13%` 的文件（[README.md](README.md)"代码位置"表的第一行），以及垫片按同目录装实体的代码。两者都是与别的模块共用的文件，改动时本模块的读数同样变旧。
- 本表暂不列 `L2` 行：注册值与垫片的主机核对在生成驱动包时执行（`tools/build.ps1` 的 `Test-ShimDll`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | 0.0.1101.2327 | 通过：宿主注册值：`0001 VulkanDriverName kind=String`、`0001 VulkanDriverNameWow kind=String`；另有 `0000 VulkanDriverName kind=MultiString`。来宾 `vkregprobe -loop 50`：ARM64 与 x64 都是 `LOOP_RESULT iterations=50 adapters=3 diff_iterations=0 diffs=0 second_overflow=0 limited=0 aborts=0 failed_iterations=0`。提权运行（`integrity=High elevated=1`）：x64 `vkmini` 5 次 `RESULT devices=1 mali=1 exit=0`、`vkcompute` 5 次 `RESULT pass=3 fail=0`；ARM64 `vkmini`、`vkcompute` 各 3 次通过，`clprobe -loader` 3 次 `RESULT pass=6 fail=0`；x86 `vkmini` 1 次通过。`-Limited`（`integrity=Medium elevated=0`）：x64 `vkmini` 5 次 `RESULT devices=1 mali=1 exit=0`。宿主 `vkmini -q` 三个架构都是 `RESULT devices=1 mali=1 exit=0` |
| 2026-11-01 | 0.0.1101.1055 | `vkregprobe` 的 ARM64 与 x64 输出相同：适配器 0 先 240、后 `SUCCESS` 230；适配器 1 先 240、后 `SUCCESS` 234，多一个 `"n"`；适配器 2 `QUERY_STOP ... 0xC0000034`。x64 程序在来宾里跑 6 次，1 次通过、5 次到限时；同一次开机里 ARM64 的 `vkmini`、`vkcompute`、`clprobe` 单独跑都通过。`runas /trustlevel:0x20000` 起的进程加载器仍判提权，以密码登记的计划任务停在 `Queued`。限时只结束了包装脚本，`vkmini-x64.exe` 留下空转 |
| 2026-11-01 | 0.0.1101.9 | 来宾 ARM64 `vkmini` 是 `RESULT devices=1 mali=1 exit=0`。x64 转储确认 `KMTQAITYPE_QUERYREGISTRY` 读 `VulkanDriverName`：首次要求 240 字节，提供 240 后上一轮回执要求 246，但未提供 246。加载器后续仍按首次 240 容量无上限重试，当前 246 不参与分配。主线程不在 `vkCreateInstance`，加载器锁未持有 |
| 2026-10-31 | 0.0.1031.1214 | `vkcompute` 的 ARM64 与 x64 都 `RESULT pass=3 fail=0 exit=0 device="Mali-G610 MC4"`。`vkmini` 的 ARM64 与 x64 都在 301 秒被脚本结束：ARM64 的标准输出到 `instance extensions: 11`，标准错误 0 字节；x64 设 `VK_LOADER_DEBUG=all` 后停在第二次驱动扫描的 `Checking for Driver Manifest files in Registry ...` 这一行之后，没有向本驱动索取入口。`clprobe` ARM64 是 `RESULT pass=6 fail=0`。`wgltri` 的 ARM64 与 x64 都停在 `pixel format + wglCreateContext` |
