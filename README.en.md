# rk3588gpu-win: Windows Graphics Driver for RK3588 Mali-G610

[中文](README.md)

This project provides a Windows 11 ARM64 graphics driver for the Mali-G610 GPU on the RK3588 SoC.

> **Statement**: Given the size of the codebase, even though this repository has undergone multiple rounds of review and testing, a large number of edge cases and corner-case issues are still expected to exist and await discovery and fixes through community testing. The maintainer can only support this project on a best-effort basis.

> **Disclaimer**: `rk3588gpu-win` is an independent community project. It is not affiliated with, endorsed by, or associated with Rockchip, Arm, or Radxa. Names such as RK3588, Mali, and ROCK 5T are used solely to identify the compatible hardware and belong to their respective owners.

| Item | Details |
|---|---|
| Development board | Radxa ROCK 5T |
| Operating system | Windows 11 IoT Enterprise LTSC 2024 ARM64 (Build 26100); Windows 11 Pro 26H2 ARM64 (Build 26300) |
| UEFI firmware | Upstream [edk2-porting/edk2-rk3588](https://github.com/edk2-porting/edk2-rk3588); until the related PRs are merged, build ROCK 5T firmware from the maintainer's [`rock5t-gpu-win`](https://github.com/Meari-Prototype/edk2-rk3588/tree/rock5t-gpu-win) fork branch, the merge of `rock5t` ([#293](https://github.com/edk2-porting/edk2-rk3588/pull/293)) with [#292](https://github.com/edk2-porting/edk2-rk3588/pull/292) (memory map), [#291](https://github.com/edk2-porting/edk2-rk3588/pull/291) (I2S0 MCLK), [#295](https://github.com/edk2-porting/edk2-rk3588/pull/295) (thermal) plus enabling thermal on ROCK 5T, FUSB302, and RK806 power-off (all numbers are edk2-porting/edk2-rk3588 PRs). The fan does not spin at low duty with the 4 ms period; see issue [#294](https://github.com/edk2-porting/edk2-rk3588/issues/294) |
| Community driver patches | Upstream [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers); until the patches are merged upstream, use the maintainer's [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) fork branch: it merges into upstream master the `csaudiork3x` HDMI jack ([#64](https://github.com/worproject/Rockchip-Windows-Drivers/pull/64)), DP0 audio (SPDIF_TX2, [#65](https://github.com/worproject/Rockchip-Windows-Drivers/pull/65)), `pl330dma` peripheral request numbers ([#66](https://github.com/worproject/Rockchip-Windows-Drivers/pull/66)), the `rk3xi2c` DPC fix ([#67](https://github.com/worproject/Rockchip-Windows-Drivers/pull/67)), and `rk3588tsadc` ([#63](https://github.com/worproject/Rockchip-Windows-Drivers/pull/63)); the numbers in parentheses are the separate PRs submitted to worproject/Rockchip-Windows-Drivers |
| Graphics and compute APIs | D3D9, D3D10, D3D11, D3D12, Vulkan 1.4, OpenGL 4.6, OpenCL 3.0 |
| Status | Under development. The driver is test-signed; Windows test-signing mode must be enabled before installation. |
| Module index | [docs/README.md](docs/README.md) (in Chinese): current status, design, interfaces, testing, and troubleshooting for each module |

## Screenshots

All screenshots were taken on a Radxa ROCK 5T running this driver and captured remotely through Radxa Linkr; the bottom line of each image is the capture tool's status bar. Task Manager shows RK3588 GPU utilization, memory, and the driver version. The screenshots were taken with development builds made within a day before the snapshot was published (for example 30.26.1226.2111), so the version shown differs from the published snapshot's.

| D3D9 · VA-11 Hall-A | D3D11 · Hollow Knight: Silksong |
|:---:|:---:|
| ![D3D9 · VA-11 Hall-A](docs/images/showcase/d3d9-va-11-hall-a.jpg) | ![D3D11 · Hollow Knight: Silksong](docs/images/showcase/d3d11-hollow-knight-silksong.jpg) |
| **D3D12 · Civilization VI** | **D3D12 · Minecraft Bedrock Edition** |
| ![D3D12 · Civilization VI](docs/images/showcase/d3d12-civilization-vi.jpg) | ![D3D12 · Minecraft Bedrock Edition](docs/images/showcase/d3d12-minecraft-bedrock.jpg) |
| **Vulkan · Satisfactory** | **OpenGL · Slay the Spire** |
| ![Vulkan · Satisfactory](docs/images/showcase/vulkan-satisfactory.jpg) | ![OpenGL · Slay the Spire](docs/images/showcase/opengl-slay-the-spire.jpg) |
| **H.264 8-bit hardware decoding · VLC** | **HEVC Main 10 hardware decoding · VLC** |
| ![H.264 8-bit hardware decoding · VLC](docs/images/showcase/h264-8bit-evangelion.jpg) | ![HEVC Main 10 hardware decoding · VLC](docs/images/showcase/hevc-main10-the-godfather.jpg) |

## Currently Supported

Features marked "(limited)" still have gaps, listed under [Not Yet Supported](#not-yet-supported) or [Known Limitations](#known-limitations). Registry switches are listed in [Switches](#switches).

### Display Output

- DWM composites the entire desktop on the GPU.
- Both HDMI 2.0 ports support hotplug and output up to 4K@60.
- The USB-C port outputs DisplayPort (single-stream) via DP Alt Mode as a third display while USB on the same port remains usable. The Type-C connector driver is built and installed separately.
- Resolutions are exposed from monitor EDID, including 48 Hz modes; both HDMI ports also support interlaced modes such as 1080i (limited).
- Extended and single-display topologies are supported.
- Clone (duplicate) mode is supported. HDR cannot be enabled in clone mode, see [Known Limitations](#display-output-2); the second port has no overlay planes (limited).
- In clone mode, each display uses its own resolution and refresh rate; a display whose resolution differs from the desktop is scaled by the driver.
- Screen rotation is supported.
- Both HDMI ports support hardware cursors, including in clone mode. USB-C DP output and rotated displays use the OS software cursor.
- System gamma ramps take effect on both HDMI ports.
- System color transform matrices (3×4) are approximated via a 3D LUT on both HDMI ports.
- HDMI InfoFrames populate the quantization range according to monitor EDID.
- DDC/CI is supported: system monitor configuration APIs can adjust external monitor brightness and contrast.
- 10-bit output is supported when the monitor advertises 10-bit support and the 10-bit character rate does not exceed 600 MHz (for example, 4K@30); 4K@60 outputs at 8-bit, see [Known Limitations](#known-limitations). In clone mode, each port selects bit depth independently from its monitor's EDID.
- HDR10 output is supported on both HDMI ports and USB-C DP output; it is 8-bit at 4K@60, cannot be enabled in clone mode, and Windows Automatic Color Management is not supported, see [Known Limitations](#display-output-2).
- YCbCr 4:4:4, 4:2:2, and 4:2:0 outputs are supported; modes that only support 4:2:0 in EDID are also exposed.
- Fullscreen applications present directly to the display via flip without DWM composition.
- Multi-plane overlay (MPO) is supported: up to three planes per HDMI port including the desktop, with RGB as well as NV12 and YUY2 video overlay planes (limited). USB-C DP output has a single desktop plane.
- Hardware Flip Queue is implemented. The `HwFlipQueue` switch is off by default and also requires Hardware-Accelerated GPU Scheduling to be active (limited).
- Variable Refresh Rate (per-frame refresh during independent flip) is implemented for USB-C DP output: the `Vrr` switch is on by default and only applies to DP monitors that advertise Adaptive-Sync; it has not yet been verified on a real Adaptive-Sync monitor, see [Known Limitations](#known-limitations).
- Stereoscopic 3D is supported: when a monitor advertises 3D, HDMI outputs stereo primary surfaces using HDMI 1.4 frame packing.
- Desktop Duplication and `Windows.Graphics.Capture` capture complete frames when direct flip, independent flip, and MPO are active.
- Audio output is supported on both HDMI ports and USB-C DP output; the audio driver is a community driver installed separately, see [Known Limitations](#display-output-2) for the reason.
- Built-in virtual monitor: by default takes over as the primary display when no monitor is connected to either HDMI port or USB-C DP; can also be configured to remain active as a resident extended display. Count (1 to 4), resolution, and refresh rate are configurable.

### HDMI Input

- Video received on the HDMI input port is exposed as a Windows video capture device, and audio is exposed as a recording device, usable directly in the Camera app, OBS, and conferencing applications.

### Graphics and Compute APIs

- D3D9 is supported.
- D3D10 and D3D10.1 are supported.
- D3D11 is supported, reporting feature level 11_1 including tessellation.
- Optional D3D11 features are supported: Tiled Resources Tier 1, shader stencil ref, VP/RT array index from any shader stage, runtime shader caching, mapping default resources with CPU access flags, and additional formats for typed UAV loads.
- D3D12 is supported, reporting feature level 11_0 by default, including geometry shaders, tessellation, and stream output. Mesh/amplification shaders, sampler feedback, and depth bounds testing are emulated using compute or shader paths.
- Ray tracing is supported in D3D12 and Vulkan: D3D12 reports Tier 1.2 (including opacity micromaps and shader execution reordering, where reorder is a no-op); Vulkan exposes `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`, `VK_KHR_ray_tracing_pipeline`, `VK_EXT_opacity_micromap`, and `VK_EXT_ray_tracing_invocation_reorder`. Mali-G610 has no dedicated ray-tracing hardware; ray tracing is emulated in compute shaders and is slower than on GPUs with dedicated RT hardware.
- System components D3D11On12, D3D9On12, OpenCLOn12, and PIX frame capture/replay run on this driver's D3D12 implementation; installing the Compatibility Pack does not override the native OpenGL and Vulkan drivers.
- DirectML samples and ONNX Runtime's DirectML backend run on the GPU with results matching CPU execution.
- D3D applications support all three cross-process texture sharing mechanisms: legacy handles, NT handles, and D3D11.1 extended sharing. D3D12 and D3D11 can mutually open NT-handle resources shared by one another.
- Vulkan 1.4 is supported, including geometry shaders, tessellation, mesh shaders, sparse binding and residency, and cooperative matrices. Geometry shaders, tessellation, and mesh shaders are emulated via compute shaders. The Vulkan Roadmap 2022 and 2024 profiles are met; the Roadmap 2026 profile is met except for fragment shading rate, see [Known Limitations](#gpu-and-graphics-apis).
- Windowed Vulkan applications pass frames directly to DWM without CPU readback. HDR10 and 10-bit swapchains as well as fullscreen exclusive mode are supported.
- OpenGL 4.6 is supported via zink over Vulkan: tessellation is emulated by the Vulkan driver and FP64 is lowered to software by zink, see [Known Limitations](#gpu-and-graphics-apis). OpenGL applications can directly use D3D9 and D3D11 resources through `WGL_NV_DX_interop2`.
- OpenCL 3.0 and OpenCL C 1.2 are supported (limited).
- OpenCL supports resource sharing with D3D11, D3D10, D3D9 DXVA2 media surfaces, OpenGL, and Vulkan (the D3D11, D3D10, D3D9, and OpenGL sharing extensions are all advertised by default on Windows).
- Native ARM64 applications, emulated x64 applications, and 32-bit x86 applications running under WoW64 can all use D3D, Vulkan, OpenGL, and OpenCL.
- Hardware video decoding: H.264 (including monochrome 4:0:0 and High 10), HEVC (Main and Main10), VP9 (profiles 0 and 2), and AV1 via D3D11, D3D12, and Vulkan Video APIs, including 10-bit output and video processing; Media Foundation can use it to decode H.264.
- Legacy and JPEG decoding: MPEG-1/2, MPEG-4 Part 2, VP8, and JPEG via D3D11 and D3D12 video APIs; MJPEG streams from cameras and capture cards are decoded by the hardware MJPEG decoder MFT.
- Hardware video encoding: H.264 and HEVC via D3D12 and Vulkan Video APIs with CBR, VBR, CQP, and low-latency rate control. Media Foundation hardware encoders (hardware MFTs) use the encoder core through the D3D12 video interface and are included when packaging with `-WithHmft`.
- Dual decode cores and dual encode cores: concurrent decode or encode workloads from multiple applications are distributed across both cores in parallel; if one encode core faults and resets, the other continues working normally.
- D3D9 applications can use hardware video decoding via DXVA2 and DXVA-HD video processing.
- WebGL, page compositing, and Canvas in Edge and Chrome (ARM64) are GPU-accelerated.
- WebGPU in Edge runs on the GPU via the D3D12 backend, or via D3D11 with launch flags. Default Edge settings do not load this GPU; see [Known Limitations](#known-limitations).
- The Vulkan backends of llama.cpp and Ollama run LLM inference on the GPU.

### Scheduling and Stability

- The GPU preempts running workloads between draw or dispatch calls and prioritizes DWM composition work.
- The Vulkan driver splits compute dispatches estimated to exceed 500 ms into multiple submissions so each submission stays below the OS 2-second timeout (limited).
- When a single application's GPU workload times out or accesses an invalid GPU address, the driver resets only the execution engine and terminates that application's work, leaving the desktop and other applications running (limited).
- Under system memory pressure, the driver offers idle video memory back to the OS and reclaims it when needed.
- Hardware-Accelerated GPU Scheduling (HAGS) is supported. The driver reports support by default (`HwSch` defaults to 1), and Windows settings decide whether it is enabled.
- Mali hardware performance counters can be read through the diagnostic tool. The `HwCounters` switch is off by default (limited).

### Power and Thermal

- GPU frequency scales by load across four steps (198, 297, 396, and 594 MHz), idling at 198 MHz (limited).
- When GPU temperature reaches 85 °C, frequency steps down; once below 83 °C, it steps back up.
- The GPU integrates with Windows thermal zones: when the OS requests throttling, the driver caps GPU frequency according to the OS performance percentage. Threshold notifications rely on firmware `\_SB.TADC` and the `rk3588tsadc` driver: the former needs edk2-rk3588 [#295](https://github.com/edk2-porting/edk2-rk3588/pull/295) and thermal enabled on ROCK 5T in the firmware (both in the `rock5t-gpu-win` branch), the latter is Rockchip-Windows-Drivers [#63](https://github.com/worproject/Rockchip-Windows-Drivers/pull/63) (in the fork's `rock5t` branch); see the table at the top.
- Task Manager displays GPU temperature.

### Installation and Virtualization

- When upgrading a driver package, the install script determines whether a system reboot is required and only restarts the GPU device when no reboot is needed.
- The D3D user-mode driver runs for all applications by default. Processes listed in the deny list `rk_umd_deny.txt` in the driver store fall back to WARP.
- Windows guests in Hyper-V use this GPU via GPU paravirtualization (GPU-PV) and can run D3D11, Vulkan, OpenGL, and OpenCL applications. The `GpuPv` switch is on by default.
- Linux guests in WSL 2 use this GPU via GPU-PV and can run Vulkan applications and OpenGL ES applications through zink. The `GpuPv` switch is on by default (limited).

## Not Yet Supported

The following are planned or in progress.

### Display Output

- EDID DisplayID extension blocks. Modes advertised only in DisplayID are not currently listed.
- Modes requiring pixel repetition, such as 1440-wide and 2880-wide interlaced formats.
- Overlay planes on the second port in clone mode.
- Overlay plane downscaling. Esmart hardware can scale down to 1/8, but the driver currently reports no downscaling so downscaled video is handled by composition.

### HDMI Input

- Using another output port on the same board as the input source (loopback). In this setup the DDC line is held low and EDID cannot be read; external sources work normally.

### Graphics, Video, and Compute

- Remaining failing items in the OpenCL Conformance Test Suite.
- Splitting long compute dispatches in D3D11 and OpenCL.
- Splitting Vulkan indirect dispatches and compute dispatches inside secondary command buffers.
- Several optional Vulkan features: geometry shaders and tessellation with multiview, primitive restart with patch lists, `transformFeedbackPreservesProvokingVertex`, indirect copies to images, and domain-shader-only pipelines. Vulkan exposes only 1 queue.
- Several optional D3D12 features: Sampler Feedback Tier 1.0 (currently 0.9), Tiled Resources Tier 2 (currently Tier 1), multisampled reserved resources, protected resource sessions, and wave MMA; typeless, BC-compressed, and X8B8G8R8 formats for D3D9 shared resources.
- Video processor noise reduction, edge enhancement, anamorphic scaling, stereo, luma key, inverse telecine, frame rate conversion, HDR metadata, xvYCC, and HLG; IEP2 field-order detection.
- Video formats: YUY2 output from RGA3; JPEG 4:4:0 decoding; H.264 4:2:2 decoding (supported by hardware, not implemented in the decode library).
- Video encoding: B-frames, multiple reference frames, intra refresh, L1T3, HEVC long-term references and Main10; D3D12 video encode history buffers. Vulkan video encode supports only IDR and P frames, one slice per frame, and one reference; FFmpeg `async_depth` is capped at 14 (16 DPB slots total, with FFmpeg using `async_depth` + 2).
- Separate-plane interlaced images in Vulkan video decode; AV1 frames with film grain do not write the reconstructed frame into the DPB image (reference decoding is unaffected, but applications reading that image directly see stale contents).

### Kernel Driver and Platform

- Limiting resets strictly to the faulting application. Currently all applications with in-flight work at reset time lose their device.
- Exposing performance counters through D3D, Vulkan, and OS performance data interfaces.
- Load-based voltage scaling. Voltage is currently fixed at 750 mV: the GPU voltage comes from the RK806 over SPI2, on a rail that also feeds the little CPU cores, DDR, and logic, and a wrong write powers off the whole board. The GPU defaults to 594 MHz, with 750 MHz as an optional level (two unexplained failures early on, not reproduced in 489 later runs); 1000 MHz needs 850 mV and will be enabled once voltage can be scaled.
- Hibernation. The image is written to disk, but resume stops in an interrupt storm of the patched NVMe miniport `rk3588nvme`, so the GPU driver's hibernate-resume path has never been reached on the board. System hibernation is off by default and this driver does not change that setting.

### Virtualization

- X11 and Wayland window surfaces in WSL Linux guests (through CPU copies). Guests currently have no X11 or Wayland server; zero-copy is not possible, see Known Limitations.
- Desktop OpenGL in WSL Linux guests. Currently only OpenGL ES via zink has been verified.

## Known Limitations

The following features are not implemented, cannot be implemented until Windows exposes support, or cannot be verified due to hardware and monitor constraints.

### Display Output

- HDMI 2.1 FRL links (4K@120, 8K, 4K@60 10-bit RGB): the HDMI 2.1 specification is restricted to NDA-bound HDMI Forum members and adopters and cannot be licensed by this project. The HDMI Forum has previously rejected open-source FRL implementations. Consequently, 4K@60 outputs at 8-bit (including HDR10), with the driver dithering 10-bit desktops to 8-bit. High-refresh modes that a monitor advertises only in its DisplayID extension block (for example 4K@144 and 4K@160 on the Pixio) exceed the 600 MHz TMDS pixel clock and cannot be output either.
- HDMI Variable Refresh Rate (VRR) and Auto Low Latency Mode (ALLM): high-refresh 4K requires FRL, which is not implemented; implementing VRR only over TMDS would be incomplete and is therefore omitted. When a monitor advertises VRR over HDMI (for example, Pixio advertising 48 to 160 Hz with FreeSync enabled), the driver ignores those declarations and outputs at fixed refresh rates. FreeSync over HDMI is a proprietary AMD protocol.
- USB-C DP VRR, and the DP frame-length groups of present duration and periodic frame, unverified on a real monitor: the driver requires EDID 1.4, continuous-frequency support, range-only descriptor limits, and DPCD Adaptive-Sync support. The only DP monitor currently available for testing does not meet these requirements (EDID 1.3, continuous-frequency bit is 0), so the driver does not enable VRR on it.
- DisplayPort Multi-Stream Transport (MST) and Display Stream Compression (DSC): not supported by the RK3588 DP controller. DisplayPort over USB4: the board has no USB4, only USB 3.0 with DP 1.4 Alt Mode.
- HDMI-CEC: Windows has no system API for CEC.
- Built-in eDP and MIPI-DSI panels and their backlight brightness control: no panel hardware is available to this project for testing.
- Overscan compensation, integer scaling, and custom resolutions: Windows provides no system UI for these settings (they are only exposed by vendor control panels), and this project has no control panel. If a TV crops screen edges, select PC mode or Just Scan / Full Pixel mode on the TV.
- Clone-mode desktop resolution exceeding the smaller monitor's maximum resolution: Windows caps clone-mode desktop width and height to the smaller of the two monitors' maxima.
- HDR in clone mode: Windows does not enable advanced color on a target that shares its source with another target, so neither monitor can use HDR in clone mode.
- Outputting the selected display timing when desktop resolution is lower than the monitor's native resolution: the driver outputs the native or a nearby timing and scales via the GPU, so the selected refresh rate does not take effect.
- Bundling the HDMI and DP audio driver in the driver package: audio uses the community audio driver `csaudiork3x`, which ships no license file, so this project cannot redistribute it. The package installs the test ACPI table containing the audio nodes by default; the audio driver must be installed separately.
- Memory reclaim when the hardware does not confirm it has stopped: when display controller standby is not acknowledged, the display MMU still has readers while its tables are torn down, or HDMI input DMA may still be writing, the related memory and work items are deliberately kept until reboot instead of being returned to the system, so the hardware cannot corrupt memory already handed back; the kernel log records how many times this happened when the device stops.
- Windows 11 Automatic Color Management (ACM): requires 16-bit integer or FP16 primary surfaces, whereas the display controller can only scan out 8-bit and 10-bit surfaces.
- HDR10+ and Dolby Vision: dynamic HDR metadata formats require paid licensing.
- Hardware Flip Queue has no effect with the release package: the release package declares WDDM 3.0, and Windows 11 (26100) on the board does not allow the hardware flip queue at that level, so setting the switch to 1 declares nothing. With a test package that declares WDDM 3.2 the OS allows it and every board check passes.
- Miracast wireless display: setting `PostComp` to 1 establishes the session with normal video, but once connected the sink's mouse drives the board cursor erratically (Windows' inbox sink writes 0 to 65535 normalized motion into an 8-bit relative mouse report), and pressing the Win key on the sink conflicts with local sink hotkeys. Further work waits on Microsoft fixing mouse mapping.

### Content Protection

Videos requiring the following protections cannot be played.

- HDCP link encryption: requires DCP licensing and device keys whose confidentiality terms conflict with open-source licensing.
- Output Protection Manager (OPM): requires vendor licensing and embedded certificates in the driver.
- PlayReady hardware DRM: requires licensing, a Trusted Execution Environment, and production certificates.
- Secure memory and GPU protected mode: requires modifying the firmware to boot OP-TEE and carve out secure memory, and even then no certified DRM would use it.

### Video

- Bit-exact AV1 decoding against the specification: board testing shows VDPU981 still applies warping when shear parameters are invalid, still applies global warp on scaled reference frames, and exhibits additional uncategorized deviations; streams exercising these tools (some segments of the Argon conformance suite) produce occasional blocks differing from the reference output. The driver writes registers according to spec and cannot compensate in software.
- Codecs not supported by hardware: VC-1, AVS2, AVS+, and H.263 decoding; H.264 FMO and SP/SI slices; HEVC range extensions and 12-bit; VP9 profiles 1 and 3 and 12-bit; AV1 profiles 1 and 2 and 12-bit; JPEG with 4 components, 12-bit, or arithmetic coding; MPEG-4 global motion compensation and data partitioning; streams beyond the decoder size limits (for example 8440-wide HEVC, or AV1 larger than 4096x2304 or with more than 128 tiles); AV1 and VP9 encoding.
- Detecting corrupted bitstreams: on RK3588 the vendor user-mode stack disables CABAC error detection for H.264 and HEVC (the vendor code writes 0 only for RK3588, without stating why), and this driver writes the same values. When slice data is modified or truncated, the decoder still decodes a full frame and reports completion, and the D3D12 decode status reports 0.
- D3D12 video motion estimation: no way was found for the encoder unit to output motion vectors standalone.
- Hardware JPEG encoding in the OS camera capture pipeline: per OS documentation, hardware JPEG encoding is invoked by camera drivers or vendor camera encoding components during photo capture; this project has no physical camera connectable to the board, so camera-side integration cannot be implemented or tested.

### GPU and Graphics APIs

- Hardware execution of geometry shaders, tessellation, mesh shaders, and ray tracing: Mali-G610 lacks dedicated units for these stages. The driver emulates them with compute shaders, with lower performance than GPUs with dedicated hardware.
- Double-precision floating point (optional capability in Vulkan, OpenCL, D3D11, and D3D12): Mali-G610 has no native FP64 hardware and software emulation is too slow, so the driver does not advertise the optional capability. FP64 required from OpenGL 4.0 onward is lowered to software by zink.
- Single draw, dispatch, or workgroup executing for more than 2 seconds on the GPU: the GPU can only preempt between draws or dispatches, so Windows resets the GPU after the 2-second TDR timeout.
- All applications, including DWM, lose their device on a full-adapter timeout reset: this is how Windows defines a full-adapter reset. The driver resets the full adapter only when an engine reset cannot recover.
- D3D11 Tiled Resources Tier 2 and min/max filtering: Mali-G610 lacks hardware support for Tiled Resources Tier 2, and the D3D runtime only exposes min/max filtering at Tier 2 and above.
- Programmable sample positions (Vulkan `VK_EXT_sample_locations`, D3D12 `SetSamplePositions`): board testing shows hardware rasterization does not sample at the programmed sample location table.
- Variable Rate Shading (D3D12 VRS, Vulkan fragment shading rate), conservative rasterization, and rasterizer-ordered views: Mali-G610 lacks the required hardware, so the Vulkan Roadmap 2026 profile is not fully met.
- Wrong texels with mirrored-repeat addressing and texture offsets: with a `MIRRORED_REPEAT` sampler and an offset whose absolute value is not smaller than the image size, Mali hardware fetches the wrong texel. Arm registers this as a hardware issue in the Vulkan conformance waiver list (waiver 4936, 504 test cases); the waiver list matches device IDs exactly, and this board's `0xa8670005` is not listed, so conformance results record these cases as failures. The driver does not compensate in shaders.
- Some pipeline statistics query fields: Mali has no matching counters. Pixel shader invocations come from the occlusion pass count of passing samples and are only a lower bound, not counting samples discarded by depth and stencil tests; the disjoint bit is always false. The render target array index field has only 8 bits, so one batch holds at most 256 layers.
- D3D12 3D tiled resources: 3D standard tiles do not align to whole 4 KiB pages in either of Mali's two texture layouts and cannot be block-mapped.
- D3D12 Work Graphs, Metacommands, multi-node / cross-adapter, linear algebra, and cooperative vectors: no GPU-side scheduling; metacommands are vendor-specific operators; multi-node and cross-adapter do not apply to a single GPU; wave matrix multiply and cooperative vectors require Mali 11th-generation or newer hardware, whereas Mali-G610 is 10th-generation.
- Ray-tracing pipeline restrictions: any-hit and intersection shaders cannot trace additional rays; hit attributes are limited to 32 bytes; ray-tracing pipelines are not stored in the pipeline cache.
- OpenGL ES and EGL: Windows applications use OpenGL ES over D3D11 via ANGLE. This driver provides desktop OpenGL only.
- Selecting the OpenGL driver when coexisting with the OpenGL Compatibility Pack (GLOn12): the system `opengl32` loads only one OpenGL driver per process and may pick GLOn12.
- Multiple scheduling nodes: Mali firmware already runs multiple command stream groups concurrently; splitting into multiple nodes does not increase parallelism.
- Native fences, along with user-mode direct submission, D3D12 fence barriers Tier 2, and GPU-side Vulkan native wait/signal depending on them: current Windows (`dxgkrnl.sys` 10.0.26100.9444) permanently disables the native-fence feature at the OS level for all GPUs, so the driver cannot enable it. The official Windows 11 26H2 ARM64 image ships the same `dxgkrnl.sys`. Implementation waits until Microsoft enables it in a stable OS release.
- D3D12 asynchronous commands and fence barriers Tier 1: the latest publicly released WDK (10.0.28000.2526) does not yet include driver entry points for these features. Implementation waits until they are published. Likewise, Shader Model 6.9 requires core DDI 0120, so the driver reports up to 6.8; D3D12 video QP maps (video features 41 to 43) also have no published driver entry points.
- WDDM 3.2 allocation eviction and pre-promotion notifications, and the page-based video memory manager: the former is marked prerelease in Windows documentation, and for the latter Windows only publishes a feature number with no public specification. Implementation waits until Windows exposes them.
- Limits of the inbox D3D12 runtime: Windows 11 24H2's `D3D12Core.dll` (10.0.26100.9457) enables only video feature version 30, so video processing lookup tables require the application to load Agility SDK 1.620.2 or newer locally, and `DecodeFrame1` with empty reference frames is rejected by the runtime; the same runtime does not recognize tight alignment (feature 54); `ShaderCacheControl` works only in Developer Mode.
- Windows constraints: Session 0 (services) has no display output, so D3D, Vulkan, and OpenGL programs cannot present (Vulkan drops the frame and still returns `VK_SUCCESS`; D3D9 `Direct3DCreate9Ex` returns `0x8876086A`); when Windows enables hardware scheduling, keyed mutexes can only use legacy fences, so Vulkan does not report `VK_KHR_win32_keyed_mutex`; exclusive fullscreen swap chains cannot use the frame latency waitable object; the Vulkan loader 1.3.300 on the board does not list the KHR surface maintenance extension.

### Compute

- Custom Windows ML execution providers: applications only obtain execution providers from Microsoft and hardware vendor catalogs. DirectML runs through this driver's D3D12 implementation. LLM inference uses the Vulkan backends of llama.cpp and Ollama.
- OpenCL `cl_khr_subgroups`: this extension requires independent forward progress for subgroups; because this project's compute queues share a single hardware queue, that guarantee cannot be provided and the extension is not advertised. Subgroup shader capabilities, `cl_khr_subgroup_shuffle`, and `cl_khr_subgroup_shuffle_relative` are reported normally.
- NPU driver: out of scope for this project. The RK3588 NPU needs new ACPI nodes and a separate MCDM driver, independent of the GPU driver.

### Performance

- Long compute dispatch splitting overhead: to stay under the OS 2-second timeout, the Vulkan driver splits dispatches estimated to run long into multiple submissions. Across the 35 `benchncnn` models, this is about 7% slower overall than without splitting. Setting `RK_VK_SPLIT=0` disables splitting, but a single dispatch exceeding 2 seconds triggers an OS GPU reset.
- Godot Compatibility mode (via ANGLE over D3D11) runs at roughly 20 FPS: `R10G10B10A2_UNORM` frames are read back and down-converted through GDI for display (~17.5 ms per frame), which limits frame rate.
- GPU 750 MHz step: `benchncnn` and llama.cpp token generation are ~25% faster than at 594 MHz, while llama.cpp batch-512 prompt processing drops from 6.33 to 5.96 t/s; root cause is not yet determined.
- First ray-tracing acceleration-structure build compiles 8 radix-sort pipelines while common builds use 4 of them, making the initial build slower; subsequent builds reuse the cached pipelines.
- CPU reads from D3D12 readback heaps use write-combined mappings: results are correct, but reads are slow.
- Multisampled render targets do not use AFBC or AFRC bandwidth compression and consume more bandwidth than single-sampled targets.

### HDMI Input

- HDCP-encrypted input: not decrypted. HDCP requires licensing and device keys that an open-source driver cannot provide. Sources output a black screen or refuse output for protected content.
- 4K@120 and 8K input: the receiver controller supports up to HDMI 2.0 (600 MHz TMDS character rate) and does not support HDMI 2.1 FRL.
- HDMI-CEC: Windows has no system API for CEC.
- Source renegotiation on software HPD pulses and dynamic EDID variant switches (replug pulse, 720p/no-YCbCr/no-CTA variants, and the 44.1 kHz audio-rate variant) has not been verified against a native HDMI source: hardware sampling confirms the driver pulls the physical HPD pin low (tested up to 2000 ms), writes and verifies the EDID variants, and keeps video capture and audio recording running without interruption, but the test source (a Steam Deck connected through an active USB-C-to-HDMI bridge cable) does not forward downstream HPD drops upstream, so those three board checks (`replug`, `edid-matrix`, `audio-edid`) skip because the source never loses lock.

### Power

- Sleep (S1 to S3) and Modern Standby: the board firmware is a reduced ACPI implementation that supports neither and has no power engine plug-in. As a result, display and virtual display recovery after sleep and OS-driven video unit power states (F1 with `VideoRtpm` set to 1) cannot be tested.

### Virtualization

- GPU Partitioning (GPU-P): requires SR-IOV virtual functions and IOMMU isolation. Mali-G610 has no hardware virtualization, is not a PCIe device, and does not sit behind the system SMMU, so secure VMs cannot be set up either. Guests use the GPU via GPU-PV.
- A Hyper-V guest may hang on the boot screen when started again after being stopped: this happens after forced shutdown, normal shutdown, or device stop alike; this driver is not called during boot, and the hang is in Windows' virtual PCI device open sequence. Workaround: remove the VM's GPU partition adapter, boot once, then add the adapter back; `tools\virt\new-guest-vm.ps1 -Stage Recover` does these steps.
- The host driver store inside the guest is copied when the disk is created: after the host changes driver packages, the guest GPU reports an error, and the VM must be removed and its disk rebuilt (`new-guest-vm.ps1` with `-Stage Remove`, `-Stage Disk -Recreate`, then `-Stage Vm`).
- Zero-copy window output from WSL Linux guests: zero-copy needs a DRM device node in the guest, and WSL does not provide `/dev/dri` to guests, so guest window surfaces can only be presented through CPU copies.

### Signing and Certification

- Production signing: requires an EV code-signing certificate and submission through the Microsoft Partner Center. This project uses test signing.
- WHQL certification: requires full platform certification through the Hardware Lab Kit (HLK). HLK is used in this project solely to uncover defects. The three OPM tests in HLK (no vendor license or certificate) and the HVCI readiness check (virtualization-based security is not running on the board) are expected to fail.
- WebGPU via D3D12 and Vulkan backends in default Edge: Edge's GPU process loads only Microsoft-signed modules, rejecting test-signed D3D12 and Vulkan user-mode drivers and falling back to software rendering. Passing `--allow-third-party-modules` lets pages use this GPU; because Chromium's WebGPU vendor list does not include this GPU, `--enable-unsafe-webgpu` is also required.
- Hardware H.264 encoding for WebRTC and `MediaRecorder` in default Edge and Chrome: for the same reason, browser GPU processes refuse test-signed hardware MFTs and D3D12 user-mode drivers and fall back to OpenH264. With the browser sandbox disabled, both Chrome and Edge can use hardware encoding (this driver advertises 1 long-term reference frame and a DPB capacity of 2 by default for D3D12 H.264 encoding; Edge's D3D12 encoder path still has gaps).
- Programs encoding through the Media Foundation Sink Writer cannot use this project's hardware encoder MFT with a D3D12 device manager: the Sink Writer identifies the adapter by querying the device for `IDXGIDevice`, which a D3D12 device does not implement, so the Sink Writer falls back to the first encoder in merit order. This project's MFT has no merit (merit is assigned by Microsoft and requires a certificate) and sorts after the software encoders; board testing shows the inbox or Store software encoder being selected. With a D3D11 device manager and hardware transforms enabled, the Sink Writer selects this project's MFT. Edge falling back to FFmpeg for WebRTC decoding when the first frame carries a color space and the decoder is reinitialized is an Edge issue unrelated to this driver.

### Development Board

- Open-circuit +5V diode on HDMI port 0 of the maintainer's board: this is a physical defect on that specific board, not a driver limitation. When the Linkr HDMI capture device is connected to port 0, HPD remains constantly low, so several port-0 tests involving Linkr cable swaps or disconnecting sink EDID have not been run.
- Only two monitors are available: the group moving target 2 in and out of the topology (`dp-move`) needs three monitors scanning out at once and has not been run; item 9 of the multi-plane completion report requires switching off the port-0 monitor alone and has not been run.
- The Windows 11 IoT Enterprise LTSC (26100) system on the board lacks Store components and their licenses: the Store extension Edge needs for HEVC playback, Movies & TV, and Game Bar are absent, and the inbox MPEG-2 decoder MFT fails to activate (`0xc004f011`); application tests that need them are skipped.

## Switches

`REG_DWORD` values under `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters`. For the compute-only driver variant, the service name is `rk3588gpuc`. Only commonly used switches are listed below; see the link below for the complete list (including per-unit video enables and diagnostic switches).

| Switch | Effect | Default |
|---|---|---|
| `HwSch` | Hardware-Accelerated GPU Scheduling: 1 reports support, and Windows settings decide whether it is enabled. Set 0 to disable | 1 |
| `HwFlipQueue` | Hardware Flip Queue. Set 1 to enable; also requires HAGS active. The OS does not allow it with the release package; see [Known Limitations](#known-limitations) | 0 |
| `HwCounters` | Mali hardware performance counters. Set 1 to enable | 0 |
| `GpuPv` | GPU paravirtualization (Hyper-V guests and WSL 2). Set 0 to disable | 1 |
| `DeepColor` | 10-bit output. Set 0 to disable | 1 |
| `HdrCaps` | HDR10 output. Set 0 to disable | 1 |
| `Vrr` | Variable Refresh Rate: advertises capability and configures DP link. Set 0 to disable | 1 |
| `Mpo` | Multi-plane overlay. Set 0 to disable | 1 |
| `PostComp` | Advertise virtual modes and report post-composition scaling capability. Set 1 to enable | 0 |
| `VideoRtpm` | Video unit runtime power. 2: driver-managed power-off after 100 ms idle; 1: OS-managed power components; 0: same as 2 | 2 |
| `GpuClockMHz` | GPU frequency cap (MHz); can be set to 750 | 594 |
| `GpuDvfs` | Load-based frequency scaling. Set 0 to lock at the step selected by `GpuClockMHz` | 1 |
| `GpuThermalTripC` | Thermal throttling threshold (°C), range 50 to 85 | 85 |
| `GpuRtpm` | GPU runtime power. 0: off; 1: OS-managed power component; 2: driver-managed power-off after 200 ms idle, powering back on for new work | 0 |

1. Set a switch as Administrator. For example, to disable HDR10 output:

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HdrCaps /t REG_DWORD /d 0 /f
   ```

2. Restart the GPU device (or reboot the system). The screen goes blank for a few seconds and recovers:

   ```
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

All switches are documented in [docs/kmd/diagnostics/registry/reference.md](docs/kmd/diagnostics/registry/reference.md) (in Chinese). Built-in virtual monitor switches reside under its own device key; see [docs/virtual-display/README.md](docs/virtual-display/README.md) (in Chinese).

## Test Pass Rates

Most recent board test results. Detailed records are kept in each module's `testing.md` under `docs/` (in Chinese).

This project currently has only a single physical development board, which is also shared with other uses. As a result, the frequency of real-hardware test runs is significantly constrained, and not every release update is guaranteed to have passed a full regression run.

| Test Suite | Scope | Result |
|---|---|---|
| Vulkan CTS (VK-GL-CTS 1.4.4.2) | 1-in-3 sample of `vk-default`, 946,408 cases | 99.93% pass rate on supported cases (326,566 passed; 238 failed/crashed) |
| Same, second sample | 1-in-3 sample of `vk-default`, 946,407 cases | 98.97% pass rate on supported cases (307,710 passed; 3,190 failed) |
| Same, third sample | 1-in-3 sample of `vk-default`, 946,407 cases | 99.92% pass rate on supported cases (327,077 passed; 269 failed) |
| Same, previously unrun cases from second sample | 56,767 cases; combined with the three samples covers all of `vk-default` | 100% pass on supported cases (19,919 passed; 36,848 not supported) |
| Same, compute group | `dEQP-VK.compute.*`, 60,773 cases | 736 passed, 0 failed |
| Same, timeline semaphores | 5,752 cases | 5,747 passed, 5 not supported |
| Same, geometry shaders | `dEQP-VK.geometry.*`, 199 cases | 100% pass on supported cases (191 cases) |
| Same, tessellation | `dEQP-VK.tessellation.*`, 1,103 cases | 100% pass on supported cases (839 cases) |
| Same, eight groups (compute, query pool, renderpass draw, monolithic pipeline cache, tessellation, shader object binary, clipping, geometry) | 95,916 cases | 22,034 passed, 73,876 not supported, 0 failed; after fixing 6 crashes in tessellation invariance, all 192 cases in that group passed |
| Same, ray tracing | `dEQP-VK.ray_tracing_pipeline.*` and deep-recursion group, 2,736 cases | 2,408 passed (2,374 main + 34 deep recursion), 8 quality warnings, 320 not supported, 0 failed |
| Same, video | `dEQP-VK.video.*`, 2,283 cases | 385 passed, 1,898 not supported, 0 failed |
| OpenCL CTS | Mesa fast list (60 groups), 1,449 subtests | 1,135 passed, 24 failed, 290 not supported |
| Same, rerun of first 35 fast-list groups | 721 subtests | 620 passed, 79 failed, 4 crashed, 1 timed out, 17 not supported |
| Same, Math group | `test_bruteforce -w`, 212 subtests | All passed |
| Same, three groups outside fast list | 19 subtests | All passed |
| Same, Conversions group | `test_conversions -w`, 900 subtests | All passed |
| Same, two previously inconclusive groups | `clCopyImage 2Darrayto3D` (75 subtests), `Kernel 3D float` | Both passed (1,886 s and 9,764 s) |
| Same, semaphores group | 27 subtests | All passed |
| OpenCL applications | clinfo, clpeak, CLBlast | All 6 checks passed |
| llama.cpp backend ops | `test-backend-ops` (Vulkan vs. CPU, including `FLASH_ATTN_EXT`) | 20,539 passed (15,207 general + 5,332 `FLASH_ATTN_EXT`), 4,388 not supported, 0 failed |
| WebGL CTS | WebGL 1.0.4, 971 pages | 962 passed, 9 failed (all 5 driver-side pages passed on subsequent retest; remaining 4 are browser-side) |
| Same, first half of WebGL 2.0.1 | 1,487 pages (of 2,865 total) | 1,445 passed, 41 failed, 1 hung |
| D3D9 probes | 14 subcommands across 3 architectures | All 197 checks passed per architecture |
| D3D9 real applications | 12 DXUT samples and ILSpy (2 architectures each), Unigine Tropics, Unigine Sanctuary, TrackMania | All passed |
| D3D11 optional-feature probes | 22 capabilities across 3 architectures | All 24 checks passed |
| D3D11 regression | 7 groups across 3 architectures | All passed |
| D3D11 real applications | 14 DirectX SDK samples, 5 Unigine apps | All 28 sample runs and all 5 Unigine apps passed |
| D3D12 external suite (vkd3d-proton) | `query` group, 11 tests | 9 passed, 2 crashed (both known upstream) |
| Same, ray tracing | `vkd3d-rt` and Tier 1.2 OMM probe | `vkd3d-rt`: 24/24 passed (excluding 2 known upstream items); Tier 1.2 OMM: 9/9 passed |
| Video decode probes | Direct H.264, HEVC, VP9, and AV1 submissions, ARM64 | All 99 PCM/H.264/HEVC/VP9 cases and all 48 AV1 cases passed; H.264 conformance decode (including monochrome 4:0:0 and High 10): 1,081/1,081 passed |
| Video encode probes | Direct H.264 and HEVC encoding, ARM64 | All 41 H.264 and 22 HEVC cases passed; all 5 rate-control modes passed for both codecs |
| Video conformance bitstreams | 12-clip pack and 8-clip pack, run via both D3D11 and D3D12 | Identical across both APIs: 10 passed and 2 unsupported in 12-clip pack; all 8 passed in 8-clip pack |
| Same, Argon bitstreams | 15 clips | 5 passed, 8 failed (known AV1 hardware deviations), 2 unsupported |
| Full board regression | 88 steps with HAGS off; 87 steps with HAGS on (excluding full-GPU reset) | 87 passed / 1 failed with HAGS off; 86 passed / 1 failed with HAGS on |
| Stress test | 30 minutes | All 305 steps passed |
| HLK | Round 0 (5 items); Round 1 (14 items run) | Round 0: 3 passed, 2 failed; Round 1: 11 passed, 3 failed |

Not yet measured: full OpenGL conformance runs (GL CTS, piglit), WebGPU CTS, second half of WebGL 2.0.1, remaining D3D12 external test groups, and HLK Rounds 2 to 4.

Defects in upstream tests and samples are not counted as failures of this driver; each module's `testing.md` lists them: vkd3d-proton `test_rayquery_root_table` (violates the DXR specification) and one check in `test_raytracing_acceleration_structure_validation` (the runtime passes the driver identical flags), two `query` cases that crash because a return is missing after a skip, and two `dxvk_interop` cases; the overlap precheck in the OpenCL conformance test `bufferreadwriterect` (fixed by a local patch); the uninitialized `m_descriptorsAllocated` in the DirectX ray tracing samples; 4 browser-side pages in WebGL 1.0.4; and Mesa upstream's Vulkan baseline for G610 (3 failures, 179 flakes).

## Components

| Files | Role | Source |
|---|---|---|
| `rk3588gpu.sys`, `rk3588gpu.inf` | GPU kernel driver: manages video memory, GPU page tables, task scheduling, GPU faults, video units, and display output (both HDMI ports and USB-C DP output). | `driver/` |
| `mali_csffw.bin` | Mali firmware loaded when the GPU kernel driver starts. Obtained from Armbian `/lib/firmware/arm/mali/arch10.8/`. | `firmware/` |
| `rk3588gpu_umd.dll` | D3D user-mode driver forwarder DLL. Dispatches to the ARM64 or x64 implementation by process architecture. | `umdfwd/` |
| `rk3588gpu_umd_arm64.dll`, `rk3588gpu_umd_x64.dll`, `rk3588gpu_umd_x86.dll` | D3D user-mode drivers. The x86 build serves 32-bit applications under WoW64. | `rk3588gpu-mesa` |
| `rk3588gpu_umd12.dll`, `rk3588gpu_umd12_arm64.dll`, `rk3588gpu_umd12_x64.dll`, `rk3588gpu_umd12_x86.dll` | D3D12 user-mode drivers. `rk3588gpu_umd12.dll` is an ARM64X shim loading the ARM64 or x64 binary as appropriate; 32-bit processes load the x86 binary directly. | `rk3588gpu-mesa`, `umdfwd/` |
| `vulkan_panfrost.dll` | Vulkan driver. | `rk3588gpu-mesa` |
| `libvulkan_panfrost.so`, `panfrost_icd.linux.aarch64.json` | Vulkan driver for WSL Linux guests. Installed into the guest by `install-panvk-linux.ps1` in the package root. | `rk3588gpu-mesa` |
| `RusticlOpenCL.dll`, `RusticlOpenCL_arm64.dll`, `RusticlOpenCL_x64.dll`, `RusticlOpenCL_x86.dll` | OpenCL driver. `RusticlOpenCL.dll` is an ARM64X forwarder DLL for ARM64 and x64 processes; 32-bit processes load the x86 binary directly. | `rk3588gpu-mesa` |
| `opengl32.dll`, `libgallium_wgl.dll` | OpenGL libraries translating OpenGL calls to Vulkan. System `opengl32` loads `libgallium_wgl.dll` via INF registration; placing `opengl32.dll` beside an application uses it for that application only. | `rk3588gpu-mesa` |
| `rk3588gpu_mjpgdec.dll`, `rk3588gpu_mjpgdec_<arch>.dll` | Hardware MJPEG decoder MFT. `rk3588gpu_mjpgdec.dll` is an ARM64X shim with per-architecture binaries for all three architectures. | `mft/` |
| `rk3588idd.dll` | Virtual display driver. Included by default with new devices enabled by default; resident installs control its state with `-VirtualMonitor`. Omitted when packaging with `-NoIdd`. | `idd/` |
| `rk3588hdmirx.sys`, `rk3588hdmirx.inf` | HDMI input capture driver exposing HDMI input video as a camera/capture device. | `hdmirx/` |
| `rk3588hdmirxaud.sys`, `rk3588hdmirxaud.inf` | HDMI input audio driver exposing HDMI input audio as a recording device. | `hdmirxaud/` |
| `ACPITABL.DAT` | Test ACPI table declaring the GPU device, HDMI input devices, and I2S nodes for audio to Windows. | `acpi/` |

### Architecture Notes

- DWM composites the desktop on the GPU, and the GPU kernel driver programs display controller scanout buffers directly for HDMI output.
- Rendering, video memory, page tables, and display output for Mali-G610 are managed by the single GPU kernel driver `rk3588gpu.sys`.
- The legacy display path is retired. `rk3588disp` is no longer installed by driver packages, and the virtual display driver no longer reads back or forwards frames—it serves solely as a built-in virtual monitor. The legacy display path's source code is not part of the public repository.
- User-mode drivers are based on Mesa 26.0.8 adapted for the Windows display driver model. The full source tree is maintained in the Mesa fork repository [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa) and fetched before building via `mesa/fetch-mesa.ps1` using `mesa/mesa-source.txt`.
  - D3D user-mode driver: Mesa's `d3d10umd` frontend and the Mali `panfrost` driver.
  - D3D12 user-mode driver: custom D3D12 frontend statically linked with PanVK; DXIL is translated to SPIR-V via `dxil-spirv` and DXBC via `dxbc-spirv`.
  - Vulkan driver: PanVK, the Mali Vulkan driver.
  - OpenCL driver: Mesa's `rusticl` OpenCL frontend with `panfrost`.
- The D3D9 DDI and D3D11 video interfaces are compiled into the same D3D user-mode driver DLL. The kernel driver exposes video hardware units as video engines.
- Additional components not listed in the table above:
  - Hardware video-encoding MFTs `rk3588gpu_hmft_h264.dll` and `rk3588gpu_hmft_hevc.dll`, built from Mesa's upstream Media Foundation encoder frontend and included when packaging with `-WithHmft`.
  - HDMI and USB-C DP audio playback uses the community Rockchip Windows audio drivers (`rk3xi2sbus` and `csaudiork3x` from upstream [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers); until the relevant patches are merged upstream, build from the maintainer's [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) fork branch), distributed separately from the driver package.
  - HDMI input audio requires the peripheral request-number patch for the community `pl330dma` driver (upstream [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers); until merged upstream, use the maintainer's [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) fork branch).
  - The USB-C Type-C connector driver `rk3588usbc.sys`, built separately and not bundled in the main driver package.
- For the module documentation index, see [docs/README.md](docs/README.md) (in Chinese).

## Directory Layout

| Directory | Contents |
|---|---|
| `driver/` | GPU kernel driver |
| `common/` | Pure headers shared by the GPU kernel driver and the peripheral drivers (no kernel headers; included by relative path) |
| `idd/` | Virtual display driver and installation scripts |
| `hdmirx/` | HDMI input video capture driver |
| `hdmirxaud/` | HDMI input audio driver |
| `usbc/` | USB-C Type-C connector driver |
| `regpeek/` | Read-only register reader driver used by `regpeek.ps1` |
| `umdfwd/` | Forwarder / ARM64X shim DLLs for D3D, D3D12, and MFT |
| `mft/` | Hardware MJPEG decoder MFT |
| `mesa/` | Mesa build scripts, cross-compilation configs, pregenerated shaders, header shims, source fetch script (`fetch-mesa.ps1`, `mesa-source.txt`), and test probes. Mesa source itself is not stored in this repository. |
| `acpi/` | Test ACPI table source |
| `firmware/` | Mali CSF firmware |
| `tools/` | Packaging, installation, recovery, diagnostics, and test runner scripts; kernel probe tools; board helper scripts (`tools/board/`) |
| `test/` | Host unit tests for pure logic in the GPU kernel driver |
| `docs/` | Module documentation (in Chinese), organized by module: status, design, interfaces, testing, and troubleshooting |
| `LICENSES/` | Full text of third-party licenses |

## Building

### Prerequisites

Prepare the following tools on a Windows x64 host. Exact versions and paths are listed under "环境前提" in [docs/install/package/build/reference.md](docs/install/package/build/reference.md) (in Chinese).

| Tool | Purpose |
|---|---|
| Visual Studio 2022 Build Tools with "C++ Clang Compiler for Windows" (clang-cl 19) | Build kernel drivers and Mesa |
| Windows SDK and WDK 10.0.26100 (WDK NuGet packages, placed in the NuGet package root); D3D12 UMD also requires the 10.0.28000.2526 SDK and WDK packages in the same root | Build kernel drivers, D3D UMD, and D3D12 UMD |
| DirectX 12 Agility SDK 1.620.2 NuGet package (`microsoft.direct3d.d3d12.1.620.2.nupkg`, placed in `ms-agility-sdk\` under the external source root) | Package `D3D12Core.dll` and its license for `d3d12probe-agility.exe` |
| Git repositories of the D3D12 translators dxil-spirv and dxbc-spirv (placed in `dxil-spirv\` and `dxbc-spirv\` under the external source root) | Build D3D12 UMD |
| zlib 1.3.1 source archive and Meson patch (placed in `zlib-wrap\` under the external source root) | Mesa on-disk shader cache |
| Vulkan SDK 1.4.363.0 (the installer sets the `VULKAN_SDK` environment variable and adds the directory containing `glslangValidator` to `PATH`) | Build the Vulkan driver; the D3D12 translators use its SPIR-V headers |
| Python 3 with `meson`, `ninja`, `Mako`, `PyYAML`, and `packaging` | Build Mesa |
| winflexbison (`C:\winflexbison`) | Build OpenGL libraries, D3D UMD, and the OpenCL driver |
| Rust toolchain (with the `aarch64-pc-windows-msvc` and `i686-pc-windows-msvc` targets) and `bindgen`, in `%CARGO_HOME%\bin` (default `%USERPROFILE%\.cargo\bin`) | Build the OpenCL driver (`rusticl`) |
| OpenCL toolchain: LLVM 20.1.8, libclc, SPIRV-LLVM-Translator, SPIRV-Tools (placed in `opencl-toolchain\` under the toolchain root) | Build the OpenCL driver |
| `sccache` (optional; cache directory controlled by `SCCACHE_DIR`, defaulting to `%LOCALAPPDATA%\rk3588gpu\sccache`; skipped if not installed) | Accelerate Mesa compilation |
| `iasl` inside WSL Ubuntu-24.04 | Compile the test ACPI table |
| Test signing certificate `CN=ROCK5T local driver test` in `Cert:\CurrentUser\My` (generate with `tools\new-test-cert.ps1`); release packages (`-Release`) use `CN=rk3588gpu-win release test` instead (generate with `tools\new-test-cert.ps1 -Subject 'CN=rk3588gpu-win release test'`) | Sign driver packages |

Dependencies outside the repository go into the three roots below. When an environment variable is unset, the directory next to this repository is used. Sources, versions, and directory layout of each item are listed under "外部依赖清单" in the same reference (in Chinese).

| Environment variable | Root | When unset |
|---|---|---|
| `RK3588GPU_EXT_SRC` | External source root | `..\ext-src\` |
| `RK3588GPU_TOOLS_DL` | Toolchain root | `..\tools-dl\` |
| `RK3588GPU_NUGET_ROOT` | NuGet package root | `..\if_re\packages\` |

Mesa source is not stored in this repository; it lives in the fork repository [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa). Before building, run `pwsh -NoProfile -File mesa\fetch-mesa.ps1` to fetch the exact repository URL and commit listed in `mesa/mesa-source.txt` into `mesa\src\mesa-26.0.8`.

Board-side runtime prerequisites (built and installed separately from this repository's driver package):

- **UEFI firmware**: upstream [edk2-porting/edk2-rk3588](https://github.com/edk2-porting/edk2-rk3588). Until the related PRs are merged, build ROCK 5T firmware from the maintainer's [`rock5t-gpu-win`](https://github.com/Meari-Prototype/edk2-rk3588/tree/rock5t-gpu-win) fork branch, the merge of `rock5t` ([#293](https://github.com/edk2-porting/edk2-rk3588/pull/293)) with [#292](https://github.com/edk2-porting/edk2-rk3588/pull/292) (memory map), [#291](https://github.com/edk2-porting/edk2-rk3588/pull/291) (I2S0 MCLK), [#295](https://github.com/edk2-porting/edk2-rk3588/pull/295) (thermal) plus enabling thermal on ROCK 5T, FUSB302, and RK806 power-off (all numbers are edk2-porting/edk2-rk3588 PRs). The fan does not spin at low duty with the 4 ms period; see issue [#294](https://github.com/edk2-porting/edk2-rk3588/issues/294).
- **Community driver patches**: upstream [worproject/Rockchip-Windows-Drivers](https://github.com/worproject/Rockchip-Windows-Drivers). Until the patches are merged upstream, build from the maintainer's [`rock5t`](https://github.com/Meari-Prototype/Rockchip-Windows-Drivers/tree/rock5t) fork branch: it merges into upstream master the `csaudiork3x` HDMI jack ([#64](https://github.com/worproject/Rockchip-Windows-Drivers/pull/64)), DP0 audio (SPDIF_TX2, [#65](https://github.com/worproject/Rockchip-Windows-Drivers/pull/65)), `pl330dma` peripheral request numbers ([#66](https://github.com/worproject/Rockchip-Windows-Drivers/pull/66)), the `rk3xi2c` DPC fix ([#67](https://github.com/worproject/Rockchip-Windows-Drivers/pull/67)), and `rk3588tsadc` ([#63](https://github.com/worproject/Rockchip-Windows-Drivers/pull/63)); the numbers in parentheses are the separate PRs submitted to worproject/Rockchip-Windows-Drivers. HDMI / DP audio uses its `rk3xi2sbus` and `csaudiork3x`, HDMI input audio uses `pl330dma`, and thermal uses `rk3588tsadc`.

### Steps

Full commands and options are documented in [docs/install/package/build/README.md](docs/install/package/build/README.md) (in Chinese).

1. Fetch Mesa source into `mesa\src\mesa-26.0.8`: `pwsh -NoProfile -File mesa\fetch-mesa.ps1` (using `mesa\mesa-source.txt`).
2. Prepare the subprojects of the Mesa source tree. The build does not download subprojects.
   - DirectX-Headers: `git clone --depth 1 --branch v1.618.1 https://github.com/microsoft/DirectX-Headers.git mesa\src\mesa-26.0.8\subprojects\DirectX-Headers-1.0`.
   - D3D12 translators: `pwsh -NoProfile -File mesa\tools\d3d12-subprojects.ps1 -Src mesa\src\mesa-26.0.8`. The script copies dxil-spirv and dxbc-spirv from the external source root and the SPIR-V headers from the Vulkan SDK, then applies this project's patches; the last line is `subprojects ok`.
3. Create the test-signing certificate (if not already present on this machine): `pwsh -NoProfile -File tools\new-test-cert.ps1`. For a release package, also create the release test certificate: `pwsh -NoProfile -File tools\new-test-cert.ps1 -Subject 'CN=rk3588gpu-win release test'`.
4. Build Vulkan drivers and OpenGL libraries for all three architectures: run `mesa\build.ps1` and `mesa\build.ps1 -Gl` once each with `-Arch arm64`, `-Arch x64`, and `-Arch x86`.
5. Package Mesa ICDs: `mesa\package.ps1 -WithGl -WithX64 -WithX86`.
6. Build D3D user-mode drivers for all three architectures: run `mesa\x4-panfrost.ps1 -D3d10umd -Src mesa\src\mesa-26.0.8` once each with `-Arch arm64`, `-Arch x64`, and `-Arch x86`.
7. Build D3D12 user-mode drivers for all three architectures: run `mesa\build.ps1 -D3d12` once each with `-Arch arm64`, `-Arch x64`, and `-Arch x86`.
8. Build OpenCL drivers for all three architectures: run `mesa\build-opencl.ps1` once each with `-Arch arm64`, `-Arch x64 -Gallium panfrost`, and `-Arch x86`.
9. Build test probes for all three architectures: run `mesa\tests\build-tests.ps1` once each with `-Arch arm64`, `-Arch x64`, and `-Arch x86`.
10. Package OpenCL: `mesa\package-opencl.ps1`. It takes the three drivers from Step 8 and `clprobe` from Step 9.
11. Build the driver package: `tools\build.ps1` (add `-Release` when building a release package).

    Output: the driver package is created under `out\<timestamp>\`.

> Note: When building the D3D user-mode driver, pass `-Src mesa\src\mesa-26.0.8` to point at the source tree fetched by `mesa\fetch-mesa.ps1`. The default directory points to an earlier experimental tree.

> Note: Step 5 must include all three flags `-WithGl`, `-WithX64`, and `-WithX86`; omitting any of them causes Step 11 to fail.

> Note: When building a release package, also add `-Release` to the Mesa scripts in Steps 4, 6, 7, and 8.

## Installation

Run the following steps as Administrator on the development board.

1. Enable test-signing mode:

   ```
   bcdedit /set testsigning on
   ```

2. Reboot the board.
3. Get the driver package: download a release from [GitHub Releases](https://github.com/Meari-Prototype/rk3588gpu-win/releases), or build one as described in [Building](#building); copy it onto the board.
4. For a first installation, install the test ACPI table and the kernel driver first. Skip this step for upgrades and rollbacks.

   ```
   pwsh -File <package>\install-gpu.ps1
   ```

   The last output line is `RESULT: OK`, and `REBOOT REQUIRED` is printed. Reboot the board into Windows; `RK3588 GPU` appears in Device Manager.

5. Run the installer script:

   ```
   pwsh -File <package>\install-resident.ps1
   ```

   Use the same command for initial installation, upgrades, and rollbacks.

6. Check the last output line:
   - `RESULT: OK`: installation succeeded.
   - `RESULT: REBOOT PENDING (exit 3010)`: reboot the board, then run step 5 again.

For full details, see [docs/install/setup/README.md](docs/install/setup/README.md) and Section 3.1 of [tools/README.md](tools/README.md) (in Chinese).

> Note: To change how multiple monitors are arranged, follow the script prompt to configure the display topology once in the desktop session.

## Recovery

| Symptom | Action |
|---|---|
| Broken desktop after installation | Run `pwsh -File <package>\resident-recover.ps1 -Mode umd-off`. This disables the D3D user-mode driver so the desktop renders with WARP and also disables the virtual display driver. See [tools/README.md](tools/README.md) for other recovery modes. |
| Solid dark-gray screen without taskbar after GPU device restart or full reset while Explorer is still running | Restart `explorer.exe` in the desktop session. Root cause unconfirmed. |
| Solid black screen and frozen desktop after an in-place upgrade while DWM is still running | Run `taskkill /f /im dwm.exe` as Administrator. Windows automatically restarts DWM and restores the desktop. |
| Running D3D applications stop responding during an in-place upgrade | Terminate and relaunch those applications. |

## Documentation

> **Warning**: Before writing or running any test that displays visible output on screen, read [docs/testing/display-safety.md](docs/testing/display-safety.md) (in Chinese). Flashing or strobing test visuals are strictly forbidden because they can trigger photosensitive epilepsy.

To ensure developers who do not use AI coding agents can realistically participate in developing this project, the repository maintains a relatively complete set of documentation and code comments. Consequently, documentation will inevitably lag behind the code at times.

| Document | Contents |
|---|---|
| [docs/README.md](docs/README.md) | Module documentation entry point (in Chinese): status, design, interfaces, testing, troubleshooting, plus Windows display kernel and hardware facts |
| [docs/testing/display-safety.md](docs/testing/display-safety.md) | Display testing safety rules (in Chinese): prohibition on flashing visuals, measurable limits, and permitted visuals |
| [CONTRIBUTING.en.md](CONTRIBUTING.en.md) | Contributing guide ([中文](CONTRIBUTING.md)): development and merge policy, verification methods, and documentation conventions |
| [SECURITY.en.md](SECURITY.en.md) | Security policy and private vulnerability reporting channel ([中文](SECURITY.md)) |
| [THIRD-PARTY-NOTICES.en.md](THIRD-PARTY-NOTICES.en.md) | Inventory of third-party components, copyright holders, and licenses ([中文](THIRD-PARTY-NOTICES.md)) |
| [CHANGELOG.en.md](CHANGELOG.en.md) | Release changelog ([中文](CHANGELOG.md)) |
| [driver/README.md](driver/README.md) | GPU kernel driver (in Chinese) |
| [idd/README.md](idd/README.md) | Virtual display driver (in Chinese) |
| [umdfwd/README.md](umdfwd/README.md) | Forwarder DLLs for D3D user-mode drivers (in Chinese) |
| [mft/README.md](mft/README.md) | Hardware MJPEG decoder MFT (in Chinese) |
| [mesa/README.md](mesa/README.md) | Mesa source fetch, build scripts, and test probes (in Chinese) |
| [tools/README.md](tools/README.md) | Packaging, installation, recovery, and testing tools (in Chinese) |

## Development and Contributing

- Internal development progress may be ahead of published releases; the public repository is exported and updated on a release basis.
- Please report bugs, compatibility issues, or feature requests via [GitHub Issues](https://github.com/Meari-Prototype/rk3588gpu-win/issues); general questions and discussion are welcome in [GitHub Discussions](https://github.com/Meari-Prototype/rk3588gpu-win/discussions).
- External pull requests may be closed or rejected rather than merged verbatim, with the author instead integrating a version compatible with the internal mainline.
- For hardware devices the author does not own, related pull requests will remain open and will only be considered for merging into mainline after the author obtains the hardware and completes end-to-end verification.

See [CONTRIBUTING.en.md](CONTRIBUTING.en.md) ([中文](CONTRIBUTING.md)) for verification commands, documentation conventions, display safety rules, and contribution details. Do not report security issues publicly; follow [SECURITY.en.md](SECURITY.en.md).

## Support This Project

You can support this project via [GitHub Sponsors](https://github.com/sponsors/Meari-Prototype). Sponsorship funds go toward purchasing test hardware to unblock features and fixes that currently cannot be verified or implemented due to missing equipment.

Currently needed test hardware:

- **DisplayPort monitor advertising Adaptive-Sync** (EDID 1.4 with continuous frequency and DPCD Adaptive-Sync): to verify USB-C DisplayPort Variable Refresh Rate (VRR) on real hardware.
- **HDMI monitor with a link limit below 594 MHz**: to verify TMDS link-rate filtering and YCbCr 4:2:0 fallback paths at modes such as 4K@60.
- **Built-in eDP or MIPI-DSI panel**: to implement and verify internal panel output and backlight brightness control.
- **Physical camera connectable to the board** (such as a USB UVC camera): to implement and verify hardware JPEG encoding integration in the Windows photo capture pipeline.
- **Other RK3588 boards**: to verify board-level compatibility and platform adaptation beyond Radxa ROCK 5T.
- **A second Radxa ROCK 5T board**: to dedicate to full regression testing and cover HDMI port 0 hotplug and sink-EDID disconnect tests blocked by the open-circuit +5V diode on the current board.

If you would like to donate or lend any of the hardware above, please contact the maintainer (`@Meari-Prototype`) privately via GitHub; no personal mailing address is published.

## License

Original code and documentation in this project are licensed under the MIT License; see [LICENSE](LICENSE) in the repository root.

Guided by the principle of making computing resources equally and affordably accessible to everyone, the MIT License was chosen intentionally to make studying, modifying, refactoring, and commercial use straightforward.

Key reasons this repository does not pursue a 100% clean-room rewrite from scratch include:
- Greatly reducing unnecessary duplicate engineering done solely to avoid license reuse.
- Hardware-dictated implementations where identical register values and sequences are unavoidable.
- Staying as compatible as possible with existing infrastructure so the community can participate in future maintenance.

The repository and driver packages also include third-party code, data, and binaries governed by their respective licenses. See [THIRD-PARTY-NOTICES.en.md](THIRD-PARTY-NOTICES.en.md) for the complete inventory (component, copyright holder, file location, and usage) and `LICENSES/` for full license texts. Driver packages carry copies of `LICENSE`, `THIRD-PARTY-NOTICES.md`, `THIRD-PARTY-NOTICES.en.md`, and `LICENSES/` in the package root. Summary by license category:

- Used under MIT: Mesa; Linux `panthor` driver (upstream `GPL-2.0 or MIT`); Linux DRM EDID and ELD code; D3D9 code from `virtio-win-mesa` and Gallium Nine; dual-licensed `Apache-2.0 OR MIT` tables from Rockchip MPP; statically linked dxil-spirv and dxbc-spirv (D3D12 user-mode driver), DirectX-Headers (user-mode drivers), and the Rust standard library (OpenCL driver, upstream `MIT OR Apache-2.0`).
- BSD-2-Clause-Patent: display code ported from EDK2-rockchip, marked `MIT AND BSD-2-Clause-Patent` in file headers with original copyright holders preserved.
- BSD-2-Clause with AOM Patent License: AV1 default CDF tables; Mesa's xxHash, compiled into the user-mode drivers, is under BSD-2-Clause only and unrelated to the AOM Patent License.
- BSD-3-Clause: VP9 probability tables from `libvpx` (with the `libvpx` patent grant) and CABAC initialization tables from the HEVC reference software HM; Mesa's Berkeley SoftFloat and the Vulkan runtime's radix sort, compiled into the user-mode drivers; glslang's `SpvBuilder`, statically linked with dxil-spirv.
- Apache-2.0: Khronos API headers, Apache-2.0-only encoder tables from Rockchip MPP (marked as modified by this project in file headers), patched community drivers `pl330dma` and `rk3xi2c`, and SPIRV-Tools statically linked into the OpenCL driver.
- Apache-2.0 WITH LLVM-exception and NCSA: LLVM 20.1.8 with Clang, libclc, and SPIRV-LLVM-Translator, statically linked into the OpenCL driver.
- BSL-1.0: Mesa's C11 threads implementation.
- Zlib: zlib 1.3.1, statically linked into the user-mode drivers to compress the on-disk shader cache.
- LGPL-2.1-or-later: sampler feedback shaders ported from vkd3d-proton, compiled into the D3D12 user-mode driver.
- MS-PL: virtual display driver `idd/rk3588idd.cpp` and `idd/rk3588idd.inf`, derived from Microsoft's IddSampleDriver.
- Non-open-source licenses: Mali firmware `firmware/mali_csffw.bin` distributed under Arm's End User License; `D3D12Core.dll` used by `d3d12probe-agility.exe` in driver packages distributed under the Microsoft Agility SDK license terms placed alongside the DLL.

The D3D12 user-mode driver therefore contains LGPL-2.1-or-later components (shaders ported from vkd3d-proton). The corresponding source, including this project's modifications and generation scripts, is public in the Mesa fork repository [rk3588gpu-mesa](https://github.com/Meari-Prototype/rk3588gpu-mesa), and driver packages include `THIRD-PARTY-NOTICES.md` and `LICENSES/`.

All of the above has undergone at least three complete adversarial repository-wide license audits to maximize compliance. If any omission remains, please report it via [GitHub Issues](https://github.com/Meari-Prototype/rk3588gpu-win/issues); for sensitive or security-related matters, submit a private report as described in [SECURITY.md](SECURITY.md).

## Acknowledgements

### Special Thanks

- **DeepSeek-V4.1-Flash**: authored over 70% of the code in this repository.
- **GLM 5.3 Flash on ZCode**: 300 million free tokens per day.

### Models That Contributed to This Repository

- DeepSeek-V4.1-Flash / V4.1-Flash-1017 / V4.1-Flash-1214
- GLM 5.3 / 5.3 Flash / 5.4
- Claude Opus 5.5 / Haiku 5.5 / Sonnet 5.5 / Fable 5.1 / Mythos 5.1 / Mythos 5.2
- GPT-5.6 Luna / 6 Luna / 6.1 Sol / 6.2 Sol / 6.2 Astra / 6.3 Astra
- Kimi K3 / K3.1 Pro / K2.8 Preview
- Gemini 3.8 Flash / 4 Neon / 4 Carbon / 4 Argon / 4 Hydrogen / 4 Helium
- Grok 4.6 / 4.7
- Hy 4
- Qwen 3.8 Flash / 3.8 Flash-Next / 3.8 Max / 4-Max-Preview
- Sonus
- MiniMax 3.1 Flash
- MiMo V2.6 Flash
- SWE-2 / 2.1
- Muse Spark 1.3

### Harnesses and Providers That Supplied Quota

- ZCode
- Claude Code
- OpenCode
- Command Code
- Open Design
- Codex
- Cursor / Grok Build
- Devin app
- WorkBuddy
- WorkBuddy AI
- Antigravity
- Kimi Code
- MiniMax Code
- Qoder
- Qoder CN
- DeepSeek harness
- GitHub Copilot
- Zed
- Mistral / Vibe Code
- Strata
- 千问办公 (Qianwen Office)
- 豆包工作 (Doubao Work)
