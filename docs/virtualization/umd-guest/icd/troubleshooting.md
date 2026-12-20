# Vulkan 与 OpenGL 注册的排障

本文按现象列出来宾里 Vulkan 程序找本驱动时出过的问题。查找链与加载器的行为见 [design.md](design.md)，命令与判据见 [testing.md](testing.md)。

## 现象与处理

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| x64 Vulkan 程序到限时；设 `VK_LOADER_DEBUG=all` 时最后一行是 `DRIVER: Checking for Driver Manifest files in Registry at HKEY_LOCAL_MACHINE\SOFTWARE\Khronos\Vulkan\Drivers`；进程单线程空转 | `VulkanDriverName` 是 `REG_MULTI_SZ` 时，来宾这条路按调用方输出区里的旧内容找值的结尾，值里多出 `"n"` 字符串并越来越长；加载器按第一次回的大小（240 字节）无限重试 | `vkregprobe -loop 50`：有 `LOOP_DIFF`、`second_overflow` 大于 0。再按下文"修改与确认"的第 2 步看宿主上这两个值的类型 | 装 `VulkanDriverName` 与 `VulkanDriverNameWow` 为 `REG_SZ` 的驱动包，再重新做来宾虚拟硬盘，见下文"多出 `"n"` 的判法"的"修改与确认" |
| `Loader is running with elevated permissions. Environment variable VK_DRIVER_FILES will be ignored` | 进程令牌的完整性级别不低于 `High`，加载器忽略 `VK_DRIVER_FILES` 等变量。经 PowerShell Direct 起的进程都是 `High`；`runas /trustlevel:0x20000` 不降完整性级别 | 看 `run-in-guest.ps1` 的 `GUEST RUN token when=before ... elevated=<0\|1>` | 用 `-Limited`：程序以完整性级别降为 `Medium` 的令牌副本运行。`-Limited` 下仍是 `elevated=1` 时宿主打 `FAIL limited token elevated=1` |
| 探针打 `MANIFEST adapter=1 index=1 length=1 text="n"` | 与第一行同一原因：系统把输出区里上一个结果留下的 `n` 计入了 `REG_MULTI_SZ` 的值，`OutputValueSize` 包含它 | 看同一适配器的 `RAW` 行：`tail_text` 以 `json\|n\|\|` 结尾 | 同第一行。`REG_SZ` 的值只有一个字符串，加载器也只取一条路径 |
| 到限时以后，后面的程序也到限时，或退出 0 却没有输出文件；来宾里留着 `vkmini-x64.exe` 一类进程，CPU 时间一直涨 | 只结束了包装脚本 `cmd`，它起的程序留下 | `run-in-guest.ps1` 的 `GUEST RUN kill`、`GUEST RUN tree killed=<n> left=<n>` 与 `FAIL kill-tree` 行 | 现在的 `run-in-guest.ps1` 到限时结束整棵进程树。仍有 `FAIL kill-tree` 时按行里的进程号在来宾里 `Stop-Process -Force`，或重启来宾 |
| `-Limited` 无法启动程序：`FAIL run limited-start-failed step=<步骤> ...` | 来宾脚本编译 C# 失败（`step=add-type type=<异常类型>`），或复制令牌、降完整性级别、建输出文件、起进程中的某一个 Win32 函数失败（`step=<函数名> error=<Win32 错误码>`） | 行里的函数名与错误码。常见的：`CreateProcessAsUserW error=2` 程序不在，`error=193` 或 `216` 不是这个架构能起的程序，`error=1314` 缺特权 | 按函数名与错误码处理。`CreateProcessAsUserW error=1314` 不该出现：从调用方令牌复制出的令牌不需要 `SeAssignPrimaryTokenPrivilege`。出现时记下整行与 `GUEST RUN token` 行，按 [来宾内测试运行](../../platform/guest-run/README.md) 的"不提权运行"核对做法 |
| 程序没起来，宿主的输出目录里却有上一次运行的 `stdout.txt` | 来宾 `C:\rktest\` 里留着上一次的输出文件，宿主照样取回 | 输出里有 `FAIL run ...`，没有 `GUEST RUN exit=` | 现在的 `run-in-guest.ps1` 起程序之前先删来宾里的这两个文件，程序没起来时也不取回。删不掉时打 `FAIL run clean-failed path=<来宾路径>`：上一次的进程还占着文件，先结束它或重启来宾 |

## 多出 `"n"` 的判法

用 `vkregprobe` 分三步定原因，命令见 [testing.md](testing.md) 的"来宾查询探针"。

1. `-loop 50`，ARM64 与 x64 各一次。看 `LOOP_DIFF` 与 `LOOP_RESULT`：
   - 没有 `LOOP_DIFF`，`second_overflow=0`：同一进程里重复查询复现不了，停止响应还依赖加载器所在进程的堆。直接走第 3 步。
   - 有 `LOOP_DIFF`，例如适配器 0 的 `second=234/SUCCESS/...` 或 `second=246/BUFFER_OVERFLOW/... outcome=limit`：探针复现了值变长，`second_overflow` 大于 0 就是复现了加载器的无限重试。
2. ARM64 再跑 `-loop 50 -fill 00` 与 `-loop 50 -fill 6e`：
   - `-fill 00` 下各适配器都是 `strings=1`、没有 `LOOP_DIFF`，`-fill 6e` 下值变长或 `outcome=limit`：系统按输出区里已有的内容找 `REG_MULTI_SZ` 的结尾，把旧内容计入了值（第 1 种原因）。
   - 两种填充与不填时结果相同：旧内容在系统一侧的缓冲区里，与调用方的输出区无关（第 2 种原因）。
3. ARM64 再跑 `-loop 50 -value OpenGLDriverName`。这个值本驱动以 `REG_SZ` 写（加载器先查 `REG_MULTI_SZ` 会回非零，再查 `REG_SZ`），要的话再加 `-fill 6e`：
   - 各轮 `strings=1`、没有 `LOOP_DIFF`，第 2 步也说明与输出区内容有关：把 INF 里的 `VulkanDriverName` 与 `VulkanDriverNameWow` 改成 `REG_SZ`（标志 `0x00000000`）。
   - `REG_SZ` 的值同样变长，或查询回非零：原因在系统组件里，本驱动改值避不开。x64 程序用 `-Limited` 加 `VK_DRIVER_FILES`；ARM64 程序照旧。

### 上板结论

开发板实测属于第 1 种原因，`REG_SZ` 的值不受影响：

| 步 | 结果 |
|---|---|
| 1 | ARM64 `LOOP_RESULT iterations=50 adapters=3 diff_iterations=46 diffs=92 second_overflow=86 limited=86 aborts=0 failed_iterations=0`；x64 `diff_iterations=47 diffs=94 second_overflow=90 limited=90`。典型的一行：`LOOP_DIFF iter=48 adapter=0 first=240/BUFFER_OVERFLOW/0x00000000 second=246/BUFFER_OVERFLOW/0x00000000 calls=12 outcome=limit strings=4`，对应的 `RAW` 行 `tail_text="\|n\|n\|\|\|\|"` |
| 2 | `-fill 00`：适配器 0 与 1 都是 `status=SUCCESS(0) output_size=230 strings=1 tail_text="4.json\|\|"`。`-fill 6e`：适配器 1 从第 2 次调用起都是 `status=BUFFER_OVERFLOW(1) output_size=248 strings=3`，`QUERY_LIMIT adapter=1 calls=12 reason=buffer_overflow` |
| 3 | `-value OpenGLDriverName`：适配器 0 与 1 都是 `status=SUCCESS(0) output_size=222 strings=1 tail_text="dll\|\|\|\|\|"` |

第 2、3 步各只跑了一轮（没加 `-loop 50`）。`-fill 6e` 在第 2 次调用就复现，结论不变。适配器 2 在各次运行里都是 `QUERY_STOP adapter=2 reason=nt status=0xC0000034`，没有这个值，与本问题无关。

### 修改与确认

1. INF 写 `VulkanDriverName` 与 `VulkanDriverNameWow` 为 `REG_SZ`（标志 `0x00000000`），取值不变。各加载器接受 `REG_SZ` 的依据见 [design.md](design.md) 的"注册值类型"。
2. 在宿主装这个驱动包。确认 GPU 适配器软件键的两个值是字符串：

   ```
   $k = Get-Item 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<序号>'
   $k.GetValueKind('VulkanDriverName'); $k.GetValueKind('VulkanDriverNameWow')
   ```

   结果：两行都是 `String`。`MultiString` 说明装的还是旧包。
3. 重新做来宾虚拟硬盘（[来宾虚拟机搭建](../../platform/guest-vm/README.md)的 `-Stage Disk`），让来宾的 `HostDriverStore` 里是新包的驱动库目录。
4. 在来宾里跑 `vkregprobe -loop 50`，ARM64 与 x64 各一次。结果：没有 `LOOP_DIFF`，`second_overflow=0`，适配器 0 与 1 都是 `strings=1`。
5. x64 `vkmini` 与 `vkcompute` 不设 `VK_DRIVER_FILES`、经 PowerShell Direct 提权运行，报 `RESULT devices=1`。

仍有 `LOOP_DIFF` 时先按第 2 步核对值的类型，再按本节的三步重判。
