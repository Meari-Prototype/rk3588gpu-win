# ICD 注册的设计

- 文档号：`CMP-REG-ICD`。

本文件写注册走哪份加载器、加载器读哪个值名与接受哪种值类型、只计算变体的全局键在哪，以及这些结论的依据。

加载器源码是 Khronos 的 `OpenCL-ICD-Loader`，标签 `v2026.05.29`（解压在 `<工作区>\tools-dl\opencl-icd-loader\src\OpenCL-ICD-Loader-2026.05.29\`）。下文的出处标签写成 `OpenCL-ICD-Loader v2026.05.29/<路径>`。开发板上的加载器是 3.0.6.0，这份源码声明的是 3.1.0，旧版本的行为可能有差别，最终由开发板判定。

## 用哪份加载器

驱动包不带加载器，用 Windows 提供的两份。哪个进程用哪一份，见 [README.md](README.md) 的"加载器由 Windows 提供"一表。

| 判断 | 结论 | 依据 |
|---|---|---|
| 系统有没有加载器 | 开发板实测 `System32` 与 `SysWOW64` 各一份，版本 3.0.6.0，所有者 SYSTEM，文件在 WinSxS 里 | 开发板实测 |
| 32 位进程能不能用 `System32` 那份 | 不能：那份是 ARM64X 映像，32 位进程装不进去，只能用 `SysWOW64` 的 x86 那份 | 开发板实测 `System32` 为 AA64、`SysWOW64` 为 14C |
| 微软兼容包在不在 | 开发板上已装 `Microsoft.D3DMappingLayers` 1.2608.3.0（包里有 `arm64\OpenCLOn12.dll`）。加载器经应用包这条路能找到 OpenCLOn12，平台列表里可能多出一个 OpenCLOn12 平台 [推断，未实测]。测试程序按平台名或 LUID 选本驱动的平台，不按序号 0 选 | 开发板实测（包的文件清单） |

## 加载器读哪个值名

- 加载器按进程位宽选值名，函数是 `getOpenCLRegKeyName()`。64 位编出的加载器直接返回 `OpenCLDriverName` [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:48、55-58]。
- 32 位编出的加载器在 `IsWow64Process` 为真时返回 `OpenCLDriverNameWow`，否则返回 `OpenCLDriverName` [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:50-71]。
- 设备管理器那条路与 D3DKMT 那条路都用这一个函数取值名 [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:98-104；OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_dxgk.c:90]。

## 加载器接受哪种值类型

两条路都接受 `REG_SZ` 与 `REG_MULTI_SZ`：

| 路径 | 做法 | 依据 |
|---|---|---|
| 设备管理器（HKR） | `RegQueryValueExA` 读出类型后判断：`REG_SZ` 直接用；`REG_MULTI_SZ` 也接受，写一行 trace 后继续；其它类型跳过这个设备 | [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:132-143] |
| D3DKMT | 先按 `REG_SZ` 查询；失败再按 `REG_MULTI_SZ` 查一次；两次都失败就跳过这个适配器，写一行 trace | [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_dxgk.c:97-133] |

由此得出的结论：

- "设备管理器那条路只认 `REG_MULTI_SZ`"不成立。那条路 `REG_SZ` 与 `REG_MULTI_SZ` 都认，只有其它类型才拒绝。
- INF 写 `REG_MULTI_SZ`（`0x00010000`）两条路都能读到，取值不用改（`driver/rk3588gpu.inf` 的 `[Gpu_Software_AddReg]` 段，`OpenCLDriverName` 与 `OpenCLDriverNameWow` 两行）。
- 同一段的两个 Vulkan 值 `VulkanDriverName`、`VulkanDriverNameWow` 是 `REG_SZ`（`0x00000000`），在同一段 `[Gpu_Software_AddReg]` 里，两个 OpenCL 值仍是 `REG_MULTI_SZ`；两种类型两条路都接受。Vulkan 值改用 `REG_SZ` 的原因：在 Hyper-V 来宾中查询 `REG_MULTI_SZ` 的值时，系统把调用方输出区中已有的内容计入值的长度，Vulkan 加载器因此反复重试。见[驱动包的 API 注册](../../../install/package/api-registration/README.md)。
- `REG_MULTI_SZ` 只放一个字符串时，数据是字符串后跟两个 0。设备管理器那条路把它当 C 字符串用，读到第一个 0 就停，路径完整 [推断]。

## 只计算变体的全局键

- 加载器读全局键的方式是 `RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Khronos\\OpenCL\\Vendors", 0, KEY_READ, …)`，没有带 `KEY_WOW64_32KEY` 或 `KEY_WOW64_64KEY` [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:194、223-228]。
- 因此 32 位加载器在 64 位 Windows 上被 WOW64 重定向，读到的是 `HKLM\SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors` [网页: https://learn.microsoft.com/en-us/windows/win32/winprog64/registry-redirector]。
- 全局键的值必须是 `REG_DWORD`：类型不是 `REG_DWORD` 的值跳过，数据不为 0 的值也跳过 [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:264-273]。
- 值名本身是 DLL 的绝对路径，加载器按库句柄去重；路径不同的同名 DLL 各算一个平台 [网页: https://github.com/KhronosGroup/OpenCL-ICD-Loader/blob/main/loader/icd.c]。

结论：只计算变体写两把键，值名是 DLL 的绝对路径，类型 `REG_DWORD`，数据 0。64 位那把写在 `HKLM\SOFTWARE\Khronos\OpenCL\Vendors`，32 位那把写在 `HKLM\SOFTWARE\WOW6432Node\Khronos\OpenCL\Vendors`。

## 加载器的查找顺序

- 加载器依次收集四类来源：`OCL_ICD_FILENAMES` 环境变量、D3DKMT、设备管理器的软件键、应用包；最后读全局键 [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:186-233]。
- 有 LUID 的来源按 DXGI 适配器的顺序排列，其余追加在后面 [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows.c:280-321]。
- 四类来源的规则与依据写在[工具链](../../opencl-build/toolchain/design.md)（`CMP-BLD-TOOL`）的"ICD 加载器怎样找驱动"两表，本文件不再重复。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 加载器随 Windows，驱动包不带 | 开发板上的两份是系统组件：所有者 SYSTEM，文件在 WinSxS 里，被驱动包覆盖后会被系统更新或 `sfc` 还原 | 驱动包放自己的 `OpenCL.dll` 并复制到 `System32` 与 `SysWOW64` | 开发板实测 |
| 自己编三份加载器，只给测试程序与电脑自测用 | 测试程序要 `OpenCL.lib` 才能链接；电脑自测要一份能放在自己目录里的 `OpenCL.dll`，开发板上那两份在系统目录里 | 用从开发板拷回的 DLL 生成导入库：三份要分别做，且文件不回写进仓库 | [推断] |
| 注册值类型用 `REG_MULTI_SZ` | 两条路都接受；来宾里测试通过（开发板实测：来宾 ARM64 `clprobe` 为 `pass=6 fail=0`），不改。同一段的两个 Vulkan 值是 `REG_SZ`，原因见上文"加载器接受哪种值类型" | `REG_SZ`：两条路也接受，但现有写法已在来宾里测试通过，不必改 | [参考: OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_hkr.c:132-143；OpenCL-ICD-Loader v2026.05.29/loader/windows/icd_windows_dxgk.c:97-133] |
