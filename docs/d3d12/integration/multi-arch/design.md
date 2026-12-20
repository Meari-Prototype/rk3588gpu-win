# x64 与 x86 的设计

本文件写 D3D12 用户态驱动在 x64 与 x86 两个架构上的设计判断：DDI 入口的调用约定与 32 位的结构布局。包内文件名、打包参数与 INF 里的 D3D12 各行见 [reference.md](reference.md)；三个架构各装载哪个文件见 [README.md](README.md)。

- 模块文档：`D12-INTG-ARCH`。

## 调用约定

### 规则

- 装进十张 DDI 表、扩展特性表与适配器函数表的每个函数，在声明与定义处都写 `APIENTRY`。位置在返回类型之后、函数名之前，与返回类型同一行：

  ```c
  HRESULT APIENTRY
  d3d12_heap_map(D3D12DDI_HDEVICE hDevice, D3D12DDI_HHEAP hHeap, void **ppData);
  ```

- 文件内只装表、不对外声明的静态入口，同样在定义处写 `APIENTRY`（例如 `static HRESULT APIENTRY d3d12_memory_create_heap_and_resource(...)`）。
- 装表处直接赋值 `table->pfnMapHeap = d3d12_heap_map;`，不写强制转换。
- DDI 入口以外的函数不写 `APIENTRY`：内部函数、后端表的成员、单测的辅助函数都不经运行时的函数指针调用，写了反而使 64 位与 32 位的声明不一致。两处例外：DLL 的导出 `OpenAdapter12`；扩展特性的登记表 `struct d3d12_ext_feature_row`（`d3d12_ext_features.h`），它的三个函数指针成员 `supported`、`enable`、`set_callbacks` 都带 `APIENTRY`，对应的四个函数（`d3d12_video_caps_video_feature_supported`、`video_feature_enable`、`shader_cache_feature_enable`、`shader_cache_set_callbacks`）因此在定义处写 `APIENTRY`。这三项成员与四个函数早于本规则，保持原样。

### 原因

- DDI 表的每个成员都是带调用约定的函数指针。表结构的成员类型例：`PFND3D12DDI_MAPHEAP` 是 `HRESULT ( APIENTRY* )(D3D12DDI_HDEVICE, D3D12DDI_HHEAP, VOID **)` [SDK: um/d3d12umddi.h:1820]。`APIENTRY` 展开为 `WINAPI`，在 x86 上是 `__stdcall`，在 x64 与 ARM64 上展开为空、调用约定被编译器忽略 [SDK: shared/minwindef.h:126-130]。
- x86 上 `__stdcall` 由被调用方清栈，`__cdecl` 由调用方清栈。入口按缺省的 `__cdecl` 写、装进 `__stdcall` 的槽位后，运行时的调用方与被调用方对栈的清理方式不一致，返回后栈指针错位；第一次调用就可能读到错误的参数或返回地址。
- 编译器按函数指针类型核对。入口漏写 `APIENTRY` 时，直接装表的那一行在 x86 档报 `incompatible-function-pointer-types`，x86 档因此无法编过。这条诊断在 clang 下按错误报，不依赖把警告当作错误；本工程没有开全局的 `werror`（meson 的 `werror` 为 `false`），只在 `meson.build` 里按 `-Werror=` 与 `/we` 列出几项。x64 与 ARM64 上调用约定被忽略，同样的漏写编过、产物也不变，两个档查不出来。

### 核对手段

- 编译 x86 档：`pwsh -File mesa\build.ps1 -D3d12 -Arch x86`。漏写 `APIENTRY` 的入口在这一档报 `incompatible-function-pointer-types`（错误行写出槽位的函数指针类型与本驱动入口的类型）。
- 相反方向的核对：新增入口后，x64 与 ARM64 的 `rk3588gpu_umd12.dll` 在加 `APIENTRY` 前后逐字节不变，大小相同。变了说明改动落在调用约定以外，需要查明。

### 设计选择

| 选择 | 理由 | 另一种做法与不采用的原因 |
|---|---|---|
| 每个 DDI 入口的声明与定义都写 `APIENTRY` | 编译器按函数指针类型逐项核对，漏写在 x86 档直接报错；x64 与 ARM64 上 `APIENTRY` 为空，生成代码与产物不变 | 在 x86 档对整个前端加 `/Gz`（缺省 `__stdcall`）：前端与 PanVK 一侧经同一份头文件互相调用，一侧 `/Gz`、一侧 `/Gd` 时两边的调用约定不一致，编译器不报，运行时破坏栈 |
| 装表处直接赋值，不用强制转换 | 强制转换会同时关掉参数类型与调用约定的核对；直接赋值让编译器逐项核对原型 | 强制转换后编译通过：漏写调用约定的入口只剩到 32 位进程第一次调用时才暴露 |
| 文件内的静态入口只在定义处写 `APIENTRY` | 静态入口没有声明，同一文件内的调用由编译器按定义处的类型核对 | 为它们补一份声明：多一处需要与定义同步的文字 |

## 32 位

x86 实体与 64 位实体编同一份源码，差别只在指针与 `SIZE_T` 是 4 字节。运行时自己的结构（能力查询的数据结构、函数表）由运行时按自己的结构大小经 `DataSize` 与 `TableSize` 交给驱动，驱动用同一份 WDK 头取大小，两边同时变，因此不要求这些结构在两种架构上同大小。要求逐字节相同的是固定二进制布局的数据：描述符记录与它的载荷、交给内核驱动的私有数据。

- 函数表按 `sizeof` 核对与装填（`d3d12_ddi_tables.c` 的填表入口），不写死字节数。十二张表的 32 位大小见[函数表的设计](../../loading/ddi-tables/design.md#表大小)：设备核心 496 字节、命令列表 300 字节、命令队列 28 字节、DXGI 1.4 84 字节、DXGI 1.5 与 1.6.1 88 字节、扩展特性 16 字节、视频设备 104 字节、视频解码与处理命令列表各 60 字节、视频编码命令列表 72 字节、视频队列 20 字节。
- 描述符记录是固定布局：每条 64 字节、增量 64 字节，渲染目标与深度模板视图的载荷 56 字节。载荷里的视图与资源地址按 `uint64_t` 存放、写入时经 `(uint64_t)(uintptr_t)` 转存，两种架构逐字节相同；每个字段的偏移由 `d3d12_texture_view.h` 的静态断言核对。记录的第 56～63 字节是所属堆的地址，同法存放。
- 只在本进程内使用的结构不要求与 64 位同布局，但要满足自己的对齐要求。包块（bundle）的块头在 32 位下补一个保留字段，使块头在两种架构上都是 16 字节，块头之后的数据区都从 8 的倍数处开始。
- 视频能力查询的 `PROCESSOR_SIZE` 三版结构在 32 位下大小不同：`_0032` 与 `_0043` 的两个 `UINT64` 出参紧接在流个数之后，`_0072` 多一个 `BOOL Protected` 落在补齐字节处，因此前者比后者小 8 字节、两个出参各前移 8 字节。回答按运行时给的 `DataSize` 分两支读写（`d3d12_video_caps.c`）。
- 与内核驱动交换的私有数据只用共享契约头 `rk3588gpu_wddm.h` 与 `rk3588gpu_uapi.h` 里的定长结构：堆与分配的 `RKG_ALLOC_PRIV2`、可显示资源的 `RKG_SURF_PRIV`、视频的 `RKG_VID_SUB_PRIV` 等。这些结构没有指针与 `SIZE_T` 字段，32 位进程经 WoW64 原样交给 64 位内核驱动时布局不变。前端自己定义、整块交给内核驱动的私有数据一处也没有。
- 核对两处：布局由 `d3d12_layout_probe.c` 按 i686 编出并运行，打印的取值写进 `d3d12_layout_assert.h` 的 `_M_IX86` 一支，与 64 位一支分别核对；调用约定由 x86 档的编译本身核对。命令见[构建与装载的测试](../../loading/build-load/testing.md)。

### 32 位的设计选择

| 选择 | 理由 | 另一种做法与不采用的原因 |
|---|---|---|
| 32 位的修改按 `_M_IX86` 分条件，64 位代码一行不改 | x64 与 ARM64 的产物逐字节不变，合并时不引入 64 位的回归 | 统一改写成与指针宽度无关的写法：64 位产物随之变化，无法再用大小与导出的对照判定没有改到别处 |
| 运行时自己的结构按 `sizeof` 读，不按 64 位的偏移读 | 两种架构各按自己的 WDK 头取大小，运行时的 `DataSize` 与之一致 | 写死 64 位偏移：32 位进程的输入结构被读错位置的字段 |
| 布局有疑问时加静态断言，而不是在文档里记偏移 | 改了头文件或结构时编译立刻失败 | 只写进文档：改动时无人复核 |
