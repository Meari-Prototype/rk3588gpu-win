# 磁盘着色器缓存的平台事实

本文件写本模块依赖的系统与第三方规则：Windows 的运行时着色器缓存、D3D9 的 DDI、强制锁与文件映射、已知文件夹、驱动包隔离，以及其他厂商与开源实现的目录做法。设计见 [design.md](design.md)。

## 运行时着色器缓存（D3DSCache）

- D3D10/11 与 D3D12 的用户态驱动可以用系统组件的缓存。微软文档把它称为 IHV 自建着色器缓存的替代品："As an alternative to IHV-provided custom-built shader caches for driver shader compilations" `[网页: https://github.com/microsoft/DirectX-Specs/blob/master/d3d/ShaderCache.md]`。
- 运行时按驱动版本把缓存分开存放，驱动用 `D3D12_SHADER_CACHE_FLAG_DRIVER_VERSIONED` 要求这一点 `[网页: https://github.com/microsoft/DirectX-Specs/blob/master/d3d/ShaderCache.md]`。驱动因此不必自己实现"换驱动包后失效"。
- 系统的磁盘清理可以清除 D3DSCache 的缓存；开发电脑上这一项的处理程序是 `C:\Windows\System32\D3DSCache.dll`，登记在 `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Explorer\VolumeCaches\D3D Shader Cache`（开发电脑实测）。
- 两套接口：D3D10/11 是 WDDM 2.2 起的缓存会话与四个回调（能力类型 155 回答 `RequestRuntimeShaderCache`）`[SDK: um/d3d10umddi.h:6299-6302]`、`[SDK: um/d3d10umddi.h:6964-6983]`、`[SDK: um/d3d10umddi.h:7241]`、`[SDK: um/d3d10umddi.h:7612-7616]`；D3D12 是扩展特性 `D3D12DDI_FEATURE_0021_SHADERCACHING` 与表类型 10 的取值、存值回调。
- D3D9 的 DDI 没有着色器缓存：`d3dumddi.h` 中搜索 `ShaderCache`、`SHADERCACHE` 无匹配，搜索 `cache` 只命中 `D3DDDIQUERYTYPE_VCACHE`、`CACHEUTILIZATION` 与 `D3DDDICB_INVALIDATECACHE` `[SDK: um/d3dumddi.h:821, 835, 3943]`。因此 D3D9 的持久缓存只能由驱动自己做。

## 强制锁

- `LockFileEx` 锁住一个区间时，拒绝其他进程对该区间的读写；同一进程另开的句柄同样访问不了锁住的区间："Locking a portion of a file for exclusive access denies all other processes both read and write access to the specified region of the file" `[网页: https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex]`。
- 锁的区间超出文件末尾不是错误："Locking a region that goes beyond the current end-of-file position is not an error" `[网页: https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex]`。
- 进程结束时系统解锁，但时间不确定 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-lockfileex]`。因此等锁的进程只能阻塞等待，不能假设锁很快会放掉。

## 文件映射

- 由同一个文件映射对象得到的视图是一致的，不同进程的视图之间也一致：视图的写入会被别的视图看到 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-createfilemappingw]`。
- 映射时指定的长度大于文件时，文件被扩展到该长度；扩展部分的内容不保证为 0："the contents of the file between the old end of the file and the new end of the file are not guaranteed to be zero" `[网页: https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-createfilemappingw]`。
- 视图保持对映射对象的引用：关闭映射句柄之后视图仍有效，直到 `UnmapViewOfFile` `[网页: https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-createfilemappingw]`。

## 已知文件夹

- `FOLDERID_LocalAppData` 按用户，缺省路径是 `%LOCALAPPDATA%`（即 `%USERPROFILE%\AppData\Local`）；`FOLDERID_LocalAppDataLow` 的缺省路径是 `%USERPROFILE%\AppData\LocalLow` `[网页: https://learn.microsoft.com/en-us/windows/win32/shell/knownfolderid]`、`[SDK: um/KnownFolders.h:126, 129]`。
- `SHGetKnownFolderPath` 返回的路径不以反斜杠结尾；返回值用 `CoTaskMemFree` 释放，成功与否都要释放 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shgetknownfolderpath]`、`[SDK: um/ShlObj_core.h:1046-1049]`。

## 驱动包隔离

- 运行时能写文件的位置是系统给出的位置："Files are written relative to locations supplied by the operating system" `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/driver-isolation]`。
- 写在共享位置时，要建以公司名命名的子目录 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/driver-isolation]`。
- 按用户的已知文件夹是系统给出的位置，符合这一条；本项目的 INF 的 `Provider` 是"ROCK5T local"，不是正式的公司名，因此不照厂商写法建公司名子目录。

## 其他厂商与开源实现

- DXVK 在 Windows 上把缓存放在 `%LOCALAPPDATA%\dxvk`，文件头写版本串，版本不同时重建 `[参考: ext-src\dxvk\src\dxvk\dxvk_shader_cache.cpp:189-216, 612-667]`。
- vkd3d-proton 的驱动内部缓存缺省放在当前目录，注释写明它把管线状态的二进制留给驱动："For internal caches, we're mostly just concerned with caching SPIR-V. We expect the driver cache deals with PSO blobs." `[参考: ext-src\vkd3d-proton\libs\vkd3d\cache.c:3228-3299]`。
- 开发电脑实测：`%LOCALAPPDATA%\D3DSCache\` 下有十余个子目录；NVIDIA 另有 `%LOCALAPPDATA%\NVIDIA\DXCache\`、`GLCache\` 与 `%USERPROFILE%\AppData\LocalLow\NVIDIA\DXCache\`；Intel 只在 `%USERPROFILE%\AppData\LocalLow\Intel\ShaderCache\`。两家厂商的 INF 都没有登记缓存目录或磁盘清理的处理程序。

## 开发板实测

- 每用户目录：ssh 会话的用户与会话 1 启动器（`d3d9probe` 等可见模式所用的路径）分属不同用户（`<电脑名>\<ssh 用户名>` 与 `<电脑名>\<会话 1 用户名>`），各自环境下 `%LOCALAPPDATA%` 与 `[Environment]::GetFolderPath('LocalApplicationData')` 均指向该用户自己的 `%USERPROFILE%\AppData\Local`。两条路径各有独立的缓存目录。
- D3D 运行时缓存的位置：`%LOCALAPPDATA%\D3DSCache`，运行前有 148 个子目录；运行一次 `d3d11probe`（缺省模式，`RESULT pass=8 fail=0 exit=0 fl=11_1`）与一次 `d3d12probe -compute`（`RESULT pass=16 fail=0 exit=0`）之后，多出一个子目录，已有的一个子目录的修改时间更新。运行时缓存按用户放在 `%LOCALAPPDATA%\D3DSCache\<16 位十六进制>\` 下。

## 术语

| 术语 | 定义 |
|---|---|
| D3DSCache | 系统组件的运行时着色器缓存，供 D3D10/11 与 D3D12 的用户态驱动使用，按进程与驱动版本隔离，可由磁盘清理清除。 |
| 已知文件夹 | 系统按用户维护的目录，例如 `FOLDERID_LocalAppData`；路径由 `SHGetKnownFolderPath` 取得。 |
| 建议锁 | 多个进程之间约定遵守的文件锁。`flock` 是建议锁，`LockFileEx` 锁住的区间则由系统强制拒绝其他访问。 |
