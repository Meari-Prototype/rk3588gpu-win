# 磁盘着色器缓存的测试

- 文档号：`CMP-RCL-DCACH`。

本文件写单测、电脑上的自测、开发板判据与验证记录。设计见 [design.md](design.md)。

## 单元测试

没有主机单测。打开处在 pipe-loader 的 WDDM 后端，要真实的 WDDM 适配器才能建屏；打开函数 `panfrost_screen_open_disk_cache` 本身只有"屏上已有缓存时返回、否则建一份"两步，建缓存要真实的 panfrost 屏。两者由下面的自测与开发板判据覆盖。驱动标识串等纯函数的单测见[磁盘着色器缓存的测试](../../../umd-common/shader-compiler/disk-cache/testing.md)。

## 电脑上的自测

x64 自测档用 llvmpipe，它在建屏时打开自己的缓存；rusticl 的缓存同样打开。这一项核对构建档打开 `shader-cache` 与 `zlib` 之后，OpenCL 进程能在 Windows 上建出数据库类型的缓存，第二次运行全部命中。

1. 编 x64 自测档：`pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64 -Src <源码树> -BuildDir <构建目录>`。
2. 设 `$env:MESA_SHADER_CACHE_DIR='<空目录>'`，连续运行两次 `pwsh -NoProfile -File tools\opencl\selftest-x64.ps1 -Dll <构建目录>\src\gallium\targets\rusticl\RusticlOpenCL.dll -SkipLoader`。
3. 判据：
   - 两次的末行都是 `OPENCL-SELFTEST: PASS`。
   - 第一次之后 `<空目录>\mesa_shader_cache_db\` 下有 `index`（2,097,160 字节）与 `part<k>\mesa_cache.db`、`mesa_cache.idx`。
   - 第二次前后 `part*\mesa_cache.db` 的总长度不变：第二次运行的内核全部命中，没有新条目。

## 开发板判据

判据用到的程序不建可见窗口，不插拔。

1. 设 `MESA_SHADER_CACHE_DIR` 指向一个新建的空目录，缓存建在它下面的 `mesa_shader_cache_db`（记作 `<D>`），不与缺省目录里 D3D9、Vulkan 的条目混在一起。缺省目录见[磁盘着色器缓存的平台事实](../../../umd-common/shader-compiler/disk-cache/platform.md)的"开发板实测"一节。
2. 同一会话里连续运行两次 `clprobe-arm64.exe -loader`（缺省组）：
   - 两次的结果行与上一个驱动包相同（`RESULT pass=6 fail=0`）。
   - 第一次之后 `part*\mesa_cache.db` 的总长度增加：OpenCL 进程写入了条目。
   - 第二次前后总长度不变：第二次运行全部命中。
3. OpenCL 进程不写 `disk shader cache` 统计行：rusticl 的平台对象在进程退出时不析构，屏不拆，统计行所在的 `disk_cache_destroy` 不被调用（见 [design.md](design.md) 的"进程退出时的写队列"）。没有统计行不判失败。
4. 判据不满足时：

   | 现象 | 处理 |
   |---|---|
   | 第一次之后总长度不变 | 构建档没有打开 `shader-cache`（看驱动包里 `RusticlOpenCL.dll` 的 `source.txt` 与构建目录的 `meson-info\intro-buildoptions.json`），或打开处没有执行；取 OpenCL 进程的标准错误，看有没有 `panfrost: disk cache not opened` 一行 |
   | 第二次前后总长度增加 | 记录两次运行的完整输出与 `<D>` 的文件列表；进程退出前没写完的条目会在第二次补写，第三次前后应不再增加 |
   | 程序停止响应 | 取进程转储，看是否阻塞在 `LockFileEx` 或 `thrd_join` |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-25 | 电脑上的 x64 自测档（不生成驱动包） | 两次 `OPENCL-SELFTEST: PASS`；第一次之后有 `index`（2,097,160 字节）与 50 个分片，`part0\mesa_cache.db` 5,794 字节、`part0\mesa_cache.idx` 272 字节，其余分片只有 20 字节的文件头；`part*\mesa_cache.db` 总长度两次之后都是 6,774 字节，第二次没有新条目 |
| 2026-11-27 | 30.0.1127.640，开发板 ARM64 | 与第 1 步不同：没有设 `MESA_SHADER_CACHE_DIR`，先删去 ssh 会话用户的缺省目录 `mesa_shader_cache_db`（删后 0 个文件）再运行。两次 `clprobe -loader` 都 `RESULT pass=6 fail=0`；第一次之后 `index` 2,097,160 字节，`part*\mesa_cache.db` 总长 388,908 字节；第二次之后不变；没有 `disk shader cache:` 统计行。另设 `MESA_SHADER_CACHE_DISABLE=true` 运行一次：`RESULT pass=6 fail=0`，目录下各文件的名字、长度与修改时间都不变。通过 |
