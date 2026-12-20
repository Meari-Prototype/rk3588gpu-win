@echo off
rem SPDX-License-Identifier: MIT
rem Copyright (c) 2026 Meari
rem 用途：把 wddm_sync_test.c 编成桌面自测程序（x64，PC 任意 WDDM 适配器；不碰开发板）。
rem 前提：已装 VS 2022 BuildTools（下面用 vswhere 找它的 vcvarsall），在仓库内任意目录运行。
rem 路径不写死：vcvarsall 按 VSWHERE 或 %ProgramFiles(x86)% 找，工作目录切到本脚本所在的 mesa\tests 的上两级。
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="
set "VSROOT="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2^>nul`) do set "VSROOT=%%i"
if defined VSROOT if exist "%VSROOT%\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%VSROOT%\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not defined VCVARS (echo vcvarsall not found; install VS 2022 BuildTools or set VCVARS manually & exit /b 1)
call "%VCVARS%" x64 >nul 2>&1
if errorlevel 1 (echo vcvars failed & exit /b 1)
cd /d "%~dp0..\.."
cl /nologo /W3 /O2 /MT /std:c11 /utf-8 ^
  /I mesa\src\mesa-26.0.8\include ^
  /I mesa\src\mesa-26.0.8\src ^
  /I mesa\src\mesa-26.0.8\src\vulkan\runtime ^
  /I mesa\src\mesa-26.0.8\src\vulkan\util ^
  /I mesa\build\x64\src\vulkan\util ^
  /I mesa\src\mesa-26.0.8\src\panfrost\vulkan ^
  mesa\tests\wddm_sync_test.c ^
  mesa\src\mesa-26.0.8\src\panfrost\vulkan\vk_wddm_sync.c ^
  mesa\src\mesa-26.0.8\src\vulkan\runtime\vk_sync_binary.c ^
  /Fe:mesa\tests\out\x64\wddm_sync_test.exe ^
  /link gdi32.lib
