# 用户态 API 的 ARM64X DLL

本目录生成并核对六类用户态组件的 ARM64X 注册名 DLL：D3D、D3D12、Vulkan、OpenGL、OpenCL 与 Media Foundation 的 MFT（COM DLL）。每套都是带代码的垫片，按调用进程的架构在自己的目录按全路径装载 ARM64 或 x64 实体，再按完整原型转调。

## 构建入口

`tools/build.ps1` 每次生成驱动包时用 D3D 参数调用构建脚本：

```
pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Umd <ARM64 版路径> -X64Umd <x64 版路径> [-OutDir <目录>] [-WorkDir <目录>]
```

其余五类的垫片用同一脚本的通用参数，由 `tools/build.ps1` 或各自的包脚本调用：

```
pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll <ARM64 DLL> -X64Dll <x64 DLL> -OutputName <垫片文件名> -Arm64Target <ARM64 目标文件名> -X64Target <x64 目标文件名> -ShimSource <vkshim.c | wglshim.c | clshim.c | d3d12shim.c | mftshim.c> -Kind <vk | wgl | cl | d3d12 | mft> [-RequiredExport <导出名,…>] [-OutDir <目录>] [-WorkDir <目录>]
```

参数、检查项、诊断行与核对工具的用法见[转发 DLL 的接口与工具](../docs/d3d-umd/loading/forwarder/reference.md)（`D3D-LOAD-FWD`）。

## `docs/` 中的对应模块

| API | 注册名 | 实体 | 垫片源码 | 文档 |
|---|---|---|---|---|
| D3D | `rk3588gpu_umd.dll` | `rk3588gpu_umd_arm64.dll`、`rk3588gpu_umd_x64.dll` | `d3dshim.c`、`shimcore.h` | [转发 DLL 与多架构](../docs/d3d-umd/loading/forwarder/README.md)（`D3D-LOAD-FWD`） |
| Vulkan | `vulkan_panfrost.dll` | `vulkan_panfrost_arm64.dll`、`vulkan_panfrost_x64.dll` | `vkshim.c`、`shimcore.h` | [图形接口注册迁移](../docs/install/package/api-registration/README.md)；[Vulkan 驱动](../docs/vulkan/README.md) |
| OpenGL | `libgallium_wgl.dll` | `libgallium_wgl_arm64.dll`、`libgallium_wgl_x64.dll` | `wglshim.c`、`shimcore.h` | [OpenGL 加载方式](../docs/opengl/loading/README.md) |
| OpenCL | `RusticlOpenCL.dll` | `RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll` | `clshim.c`、`shimcore.h` | [OpenCL 多架构](../docs/compute/opencl-reg/multi-arch/README.md) |
| D3D12 | `rk3588gpu_umd12.dll` | `rk3588gpu_umd12_arm64.dll`、`rk3588gpu_umd12_x64.dll` | `d3d12shim.c`、`shimcore.h` | [构建与装载](../docs/d3d12/loading/build-load/README.md)（`D12-LOAD-BUILD`） |
| MFT | `rk3588gpu_hmft_h264.dll`、`rk3588gpu_hmft_hevc.dll`（硬件编码）；`rk3588gpu_mjpgdec.dll`（MJPEG 解码） | 各自的 `_arm64`、`_x64`，例如 `rk3588gpu_hmft_h264_arm64.dll`、`rk3588gpu_mjpgdec_x64.dll` | `mftshim.c`、`shimcore.h` | [MFT 注册](../docs/video/encode/registration/README.md)（`VID-ENC-REG`）；[硬件 MJPEG 解码 MFT](../docs/video/encode/mjpeg-mft/README.md)（`VID-ENC-MJMFT`） |

- `-Kind mft` 的 COM 导出名在垫片的 `.def` 里标 `PRIVATE`（`build-umdfwd.ps1` 写 `.def` 处有理由：这些名字也是系统 DLL 的入口名，不标时链接器报 LNK4104）；`DllRegisterServer`、`DllUnregisterServer` 不转调，固定返回失败（`mftshim.c` 文件头）。
- 32 位 x86 实体不经垫片：`rk3588gpu_umd_x86.dll`、`vulkan_panfrost_x86.dll`、`libgallium_wgl_x86.dll`、`RusticlOpenCL_x86.dll` 由 INF 的 `*Wow` 值直接指向，`rk3588gpu_umd12_x86.dll` 是 `driver/rk3588gpu.inf` 的 `UserModeDriverNameWow` 第 4 项。`rk3588gpu_hmft_<codec>_x86.dll` 与 `rk3588gpu_mjpgdec_x86.dll` 出包时直接拷贝、不经垫片，由注册片段 `driver/rk3588gpu-hmft-addreg.inf`、`driver/rk3588gpu-mjpgdec-addreg.inf` 的 `[Hmft_WowDevice_AddReg]`、`[Mjpgdec_WowDevice_AddReg]` 写进 32 位 COM 类（`Classes\WOW6432Node\CLSID\{…}\InprocServer32`）。
- 每类各四件 DLL：一份 ARM64X 垫片与 `_arm64`、`_x64`、`_x86` 三份实体。四件必须位于同一个驱动库目录，Vulkan 的两份 ICD 清单也在这个目录；装包原地升级换目录后，新目录的垫片会在设备重建时装载新实体，旧件留到进程退出。
- 版本资源取 ARM64 实体的文件版本；D3D 用它给出 DXGI 的 `UMDVersion`。
