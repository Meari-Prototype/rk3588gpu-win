# 映射层共享资源的测试

本文件写共享探针与开发板脚本的运行方法、结果行、判据与验证记录。设计与换算见 [design.md](design.md)，组件介绍见 [README.md](README.md)。

## 编译

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源码目录>
```

结果：末行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64`。

## 探针

```
mesa\tests\out\x64\d3d12probe.exe -on12 -share -warp
```

- 七项共享子测试：`on12s_rt_nt`、`on12s_rt_kmt`、`on12s_keyed`、`on12s_uav`、`on12s_mips`、`on12s_from11`、`on12s_buf_kmt`（1024 字节缓冲、256 个 `R32_UINT`，建时交逐元素初值 7i+3，原生 D3D11 打开后建 SRV 与 UAV 再逐元素比对）；连同 `-on12` 的六项，末行 `RESULT pass=13 fail=<n> exit=<n>`。
- 每项先建、取句柄、打开、比对，明细行写 `step=create|handle|open|compare`、各步的 `hr` 与 `diff`。
- 判据：每项 `diff=0`；`on12s_keyed` 的 `lock11_hr` 与 `unlock11_hr` 为 0；`on12s_buf_kmt` 的 `srv_hr` 与 `uav_hr` 为 0；末行 `RESULT pass=13 fail=0 exit=0`。
- 缓冲一项用旧式共享句柄（`IDXGIResource::GetSharedHandle` 与 `OpenSharedResource`）：D3D11 的 NT 句柄共享不支持缓冲，带 `D3D11_RESOURCE_MISC_SHARED_NTHANDLE` 的 `CreateBuffer` 回 `0x80070057`，旧式 `MISC_SHARED` 才建得出来。
- 打开被运行时拒绝时该项记 `SKIP reason=runtime_open hr=<hr>`；原生 D3D11 设备建不成时记 `SKIP reason=no_d3d11`。

## 开发板脚本

```
pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Item on12share,9on12share
```

```
pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Arch x64 -Item on12share,9on12share -Verbose
```

- 脚本为每项设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`。
- 每项一行 `RESULT <项> <pass|fail|skip> result="<探针末行>" stubs=<入口:次数,…> rejects=<行数> log=<日志文件名> [reason="<原因>"]`，末行 `RESULT on12-run pass=<n> fail=<n> skip=<n>`。
- 判据：
  - `on12share` 的探针末行 `fail=0`。
  - `9on12share` 的 D3D9On12 各项通过；它的两个 D3D11 打开项按 `d3d9on12-shared-handle-not-d3dkmt` 记 `SKIP`，这是正常的。
  - 拒绝行里没有原生 D3D11 打开映射层资源的失败；D3D 用户态驱动日志里没有拒绝行。
- `d3d11probe -sharex` 与 `d3d12probe -share` 的末行与改动前的包相同，用来核对打开路径没有被这次换算改坏。

## 要取的映射层日志

剩下的六位（缓冲的四位、可显示纹理的 `DECODER`/`VIDEO_ENCODER`）与同时访问的验证都要映射层建共享资源时的现场，主机上取不到。上板时按下面三步取：

1. 设 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`，另开 ETW：`wpr -start GPU -filemode`，或按 `docs/d3d12/integration/etw-markers/` 的会话名。跑 `d3d12probe.exe -on12 -share -warp` 与一份 D3D11On12 的 D3D11 应用（Edge 的视频解码页即可）。
2. 驱动日志里要看的行与字段：
   - `pfnCreateHeapAndResource` 的堆与资源描述行：`Flags`（资源标志的原值，看有没有 0x2 深度、0x8 同时访问、0x80 无序访问）与堆的 `Flags`（看有没有 0x10 `PRIMARY`）。
   - `pfnOpenHeapAndResource` 的头部行：`bind_flags` 原值（十一位都收；出现 0x800 之外的其它位时把原值带回）。
   - 描述块一字：第 3 版的块在偏移 136 的 `bind_flags` 栏里记写侧算出的位（缓冲是 0x11F，可显示二维纹理另带 0x200 与 0x400），第 2 版的块这一栏恒 0。
   - 原生 D3D11 打开后的 `CreateShaderResourceView`/`CreateDecoderOutputView`/`CreateVideoEncoderOutputView` 调用是否被拒：D3D 用户态驱动日志的 `OpenResource #<n>` 行与 `shared resource rejected` 行。
3. 头部的 56 字节原样（`d3d12probe -share` 的 `head ...` 明细行，或内核 `RkgSurfValidate` 的拒绝行）用来核对交换链一段：`bind_flags` 从开发板实测的 0xa8 变成 0x6a8（另加 `DECODER` 0x200 与 `VIDEO_ENCODER` 0x400），`misc_flags` 仍是 0x20002，其余字段不变。

同时访问一项的判据：DRED/驱动日志里该资源打开后 `d3d12_shared_resource_flags` 换出的资源标志含 0x8（`SIMULTANEOUS_ACCESS`），且原生 D3D11 一侧没有把它当独占资源拒绝（D3D11 运行时对所有共享资源按同时访问处理）。CPU 可见堆、带深度、多采样三种形状不加这一位。主机单测的这一条在 `src/panfrost/d3d12/tests/d3d12_shared_rules_test.c` 的 `case_bind_flags_channel`：头部一路恒加 0x8，描述块一路按创建方记下的资源标志。

## 上板切片：缓冲共享后原生 D3D11 建视图

切片名 `on12share`（`pwsh -NoProfile -File C:\rock5t\tmp\on12-run.ps1 -Item on12share`，探针 `d3d12probe.exe -on12 -share`）。七项共享子测试里有六张纹理与一条缓冲：缓冲那一项 `on12s_buf_kmt` 建 1024 字节缓冲（逐元素初值 7i+3）、取旧式共享句柄、原生 D3D11 按 `IID_ID3D11Buffer` 打开、在该缓冲上建着色器资源视图与无序访问视图、拷进暂存缓冲逐元素比对。

切片编进包之后的步骤与判据：

1. 编译：`pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源码目录>`，末行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64`。
2. 电脑上先跑 `mesa\tests\out\x64\d3d12probe.exe -on12 -share -warp`：末行 `RESULT pass=13 fail=0 exit=0`，含缓冲一项 `on12s_buf_kmt`，明细 `step=create|handle|open|view|compare`、`diff=0`。
3. 开发板上跑第 1 段的 `on12share`：该项一行 `pass`，末行 `RESULT on12-run pass=<n> fail=0`；D3D 用户态驱动日志里缓冲共享的打开行没有拒绝行。
4. 判据：缓冲那一项 `diff=0`、`srv_hr=0`、`uav_hr=0`（256 个 uint 逐个等于 7i+3）；缓冲的共享打开路径已打通（描述块一路按字节数展开成 `PIPE_BUFFER`），判定口径与 [design.md](design.md) 的"补写的六位：承载位置与兼容性"同一份。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-12 | 未取 | `d3d12probe -on12 -share -warp`，x64：`RESULT pass=13 fail=0 exit=0`；新增的 `on12s_buf_kmt` `create_hr`/`handle_hr`/`open_hr`/`srv_hr`/`uav_hr` 全 0、`diff=0`。通过：缓冲的共享打开路径与两处视图在同一进程里跑通（WARP 的 D3D11 一侧） |
| 2026-11-26 | 未取 | `d3d12probe -on12 -share -warp`，x64：`RESULT pass=12 fail=0 exit=0`；六项 `diff=0`；`on12s_keyed` 的 `lock11_hr=0x00000000`、`unlock11_hr=0x00000000`。通过：两个方向在同一进程里互开，WARP 上数值一致 |
| 2026-11-25 | 30.0.1124.2311 | 开发板 `d3d9probe -9on12 -share`，ARM64、x64、x86：三个架构都是 `RESULT pass=9 fail=0`；`share: kmt d3d9-created handle=0x40000302 query nt=0x00000000 runtime=280 total=48 resource=200 allocations=1`。D3D9On12 之间的共享通过；句柄不是 D3DKMT 旧式句柄，原生 D3D11 两个方向打不开，探针记 `SKIP` |
