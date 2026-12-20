# 磁盘着色器缓存的测试

本文件写单测、开发板判据与验证记录。设计见 [design.md](design.md)。

## 单元测试

| 测试项 | 用例 | 覆盖 |
|---|---|---|
| `util_tests` 的 `MesaCacheDb.*` | `RoundTrip`、`TwoHandles`、`Threads`、`Eviction`、`CorruptHeader`、`UnicodePath`、`AdvisoryLock`、`SizeLimitClamp` | 数据库后端的打开与读写、两个句柄同时读写、两个线程各写 200 个键、按上限淘汰、损坏的文件头重建、含"缓存"两字的 UTF-8 路径、建议锁锁住时另一句柄仍能读写数据区、分片上限逐值钳到 1 GiB |
| `util_tests` 的 `Cache.*` | `Database`、`DatabaseMultipartEviction`、`Disabled`、`WindowsDirectory` | 上游的三个用例按原期望通过；`Disabled` 的期望目录名是 `mesa_shader_cache_db`（Windows 只有数据库类型）；`WindowsDirectory` 核对目录次序、`LOCALAPPDATA`、已知文件夹、UTF-8 自定义目录、两个缓存对象看到同一索引、换根判定的六个错误码、多文件类型显式设为真时仍用数据库类型 |
| `util_tests` 的 `Cache.*` 中被跳过的用例 | `MultiFile`、`SingleFile`、`Combined`、`List`、`DoNotDeleteNewCache`、`DoNotDeleteCacheWithNewMarker`、`DeleteOldCache` | 多文件与单文件类型在 Windows 上没有实现，原因串为 `type not implemented on Windows` |
| `pan_shader_cache`（meson 测试项） | 全部 | 驱动标识串：同一版本与同一模块标识得到同一串、长度 64；模块标识或版本号改变时串改变；对测试程序自己的 `main` 取模块标识两次，两次都成功且摘要相同 |
| `panvk_cache_uuid`（meson 测试项） | 全部 | `pipelineCacheUUID` 与 `shaderBinaryUUID` 的摘要随模块标识改变；`driver_build_sha` 不随模块标识变化 |
| `panvk_shader_binary_env`（meson 测试项） | 全部 | 两个 UUID 的编译环境一段：最大核号、`RK_GS_XFB_TRACE`、`PANVK_DEBUG=polygon_mode_positions`、`subgroupSupportedStages` 任一项不同时摘要不同；阶段位取属性表条件下的三种值 `0x3f`、`0x30`、`0xbf`，两两之间编译环境只在阶段位一个字节上不同，`panvk_shader_compile_env_first_diff` 报出该字节与两边的取值；只差已启用特性时摘要相同；设备一侧阶段位换成另一种取值时，原样的二进制读回返回 `VK_INCOMPATIBLE_SHADER_BINARY_EXT`；驱动算 UUID 用的阶段位与属性表报出的相同 |
| `d3d12_panvk_device_test` | 全部 | 已打开磁盘缓存的构建里，内部物理设备建成后 `skip_disk_cache` 为真、`vk.disk_cache` 为空 |

运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <源码树> -BuildDir mesa\build\<前缀>-x64
```

```
& "<构建目录>\src\util\util_tests.exe" --gtest_filter=Cache.*:MesaCacheDb.*
```

结果：meson test 的末行 `Ok: <条数>  Fail: <失败数>  Skipped: <跳过数>`；第二条命令的输出有 `[  PASSED  ]` 一行，没有 `[  FAILED  ]` 一行，跳过的恰是上表 7 个用例。

## 开发板判据

判据用到的程序都不建可见窗口，不插拔。运行方式按各程序的文档；`d3d12probe` 按 [D3D12 计算探针](../../../d3d12/testing/probe-compute/README.md)。缓存目录 `<D>` 取 [platform.md](platform.md) 的"开发板实测"一节里 ssh 会话每用户目录下的 `mesa_shader_cache_db`。

0. 生成驱动包：`SELFTEST: PASS`，两个变体 0 错误 0 警告。安装（常驻安装）。
1. 命中：删除 `<D>`（本项目的临时文件，已批准的操作）。设 `MESA_SHADER_CACHE_SHOW_STATS=1`，`vkcompute`、`wgltri`、`d3d9probe -pointclip` 各连续运行两次：
   - 第一次：每个程序至少一行 `disk shader cache:  hits = 0, misses = <n>`（`<n>` 大于 0；行首前缀由 `util/log.c` 加）。
   - 第二次：每行 `misses = 0`，且至少一行 `hits` 大于 0。
   - 两次的程序结果行与上一个驱动包相同。
   - 某个程序没有统计行时（进程退出前没有拆除设备），改看 `<D>`：第一次之后 `part*\mesa_cache.db` 的总长度大于 0；第二次前后总长度不变 [推断]。记入回执，不判失败。
2. 目录：`<D>` 下有 `index`（2,097,160 字节）与 `part<k>\mesa_cache.db`、`mesa_cache.idx`；没有 `mesa_shader_cache`（多文件类型的目录）。
3. 不打开磁盘缓存的两条：同样设 `MESA_SHADER_CACHE_SHOW_STATS=1`，`d3d11probe`（缺省模式）与 `d3d12probe -compute` 的输出没有 `disk shader cache` 一行；两者的结果行与上一个驱动包相同。
4. OpenCL：按 [rusticl 的磁盘着色器缓存的测试](../../../compute/rusticl-win/disk-cache/testing.md)的"开发板判据"运行 `clprobe -loader` 两次。OpenCL 进程不写统计行（屏在进程退出时不拆），判据看缓存目录的文件长度。
5. 关闭：设 `MESA_SHADER_CACHE_DISABLE=true` 运行一次 `vkcompute`：没有统计行，`<D>` 下各文件的修改时间不变。
6. 换包失效：在下一个驱动包（DLL 的修改时间不同）上不删除 `<D>`，第 1 步三个程序各运行一次：每行 `hits = 0`。
7. 判据不满足时：

   | 现象 | 处理 |
   |---|---|
   | 第二次运行仍有 `misses` 大于 0 | 记录该程序第一、二次运行的完整输出与 `<D>` 的文件列表 |
   | 程序停止响应 | 取进程转储，看是否阻塞在 `LockFileEx` |
   | 第 3 步出现统计行 | 对应的驱动打开了磁盘缓存，见 [design.md](design.md) 的"打开时机" |
   | 第 6 步 `hits` 大于 0 | 模块标识没有进入标识串，见 [design.md](design.md) 的"标识串与驱动版本失效" |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 尚无开发板验证记录。 |
