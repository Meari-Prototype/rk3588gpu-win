# 目标库与导出的测试

- 文档号：`CMP-RCL-TGT`。

## 主机自测

1. 编两档，退出码都是 0，产物名不含 `-1`：

   ```
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch arm64 -Src <mesa 源码树> -BuildDir <OpenCL arm64 构建目录>
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64  -Src <mesa 源码树> -BuildDir <OpenCL x64 构建目录>
   ```

   结果：`RusticlOpenCL.dll` 在 `<BuildDir>\src\gallium\targets\rusticl\` 下，arm64 106,879,488 字节（约 102 MiB），x64 144,514,048 字节（约 138 MiB）。两档的链接行都不含 `-Wl,-Bsymbolic`，日志里没有 `lld-link: warning: ignoring unknown argument '-Wl,-Bsymbolic'`：Windows 分支不加这个 GNU 风格的链接参数（见 `src/gallium/targets/rusticl/meson.build`）。

2. 数导出项与看机器类型。用 VS 内置的 `llvm-readobj`，不用进 vcvars 环境：

   ```
   $r = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin\llvm-readobj.exe'
   & $r --coff-exports <OpenCL arm64 构建目录>\src\gallium\targets\rusticl\RusticlOpenCL.dll | Select-String 'Name:'
   ```

   arm64 档三行：

   ```
   Name: clGetExtensionFunctionAddress
   Name: clGetPlatformInfo
   Name: clIcdGetPlatformIDsKHR
   ```

   x64 档五行，多 `Name: __jit_debug_descriptor` 与 `Name: __jit_debug_register_code`。机器类型用 `--file-headers` 看：arm64 是 `IMAGE_FILE_MACHINE_ARM64 (0xAA64)`，x64 是 `IMAGE_FILE_MACHINE_AMD64 (0x8664)`。

3. 看版本资源：`(Get-Item <DLL 路径>).VersionInfo.FileVersion` 回 `26.0.8.0`，`OriginalFilename` 回 `RusticlOpenCL.dll`。

4. 电脑上整链运行一次（x64 档，llvmpipe）：

   ```
   $env:RUSTICL_ENABLE='llvmpipe'
   mesa\tests\out\x64\clprobe.exe -icd <OpenCL x64 构建目录>\src\gallium\targets\rusticl\RusticlOpenCL.dll
   ```

   关键行：`platform[0] name=rusticl`、`device[0.0] name=llvmpipe (LLVM 20.1.8, 256 bits)`、`mismatches 0 of 1000000`，末行

   ```
   RESULT pass=6 fail=0 exit=0
   ```

## 开发板测试

板上运行 arm64 档的同一条命令，判据是设备名含 `Mali-G610`、类型 GPU、`mismatches 0`。板上的档位与交付流程见[安装与发布](../../../install/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | — | x64 档整链 `clprobe -icd` 通过：`RESULT pass=6 fail=0 exit=0` |
| 2026-10-29 | 0.0.1029.1244 | arm64 档在开发板上经系统加载器通过：`clprobe-arm64 -loader` 为 `RESULT pass=6 fail=0 exit=0`，设备 `Mali-G610 MC4 (Panfrost)`；同一包里 x64-panfrost 与 x86 两份实体的 `clprobe -loader` 也是 6/6 |
