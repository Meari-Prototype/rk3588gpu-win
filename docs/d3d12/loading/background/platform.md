# 后台处理平台与外部约定

本文件记录 D3D12 后台处理接口的外部规范、Windows SDK/WDK 定义与本机位置，以及开发板上实测确认的运行时行为。

## 规范与头文件出处

| 来源 | 说明 | 本机路径 |
|---|---|---|
| DirectX 后台处理规范 | 应用侧 API、开发者模式要求与工作排队语义 | `ext-src\DirectX-Specs\d3d\BackgroundProcessing.md` |
| Windows SDK `d3d12.h` | `D3D12_FEATURE_D3D12_OPTIONS6`、`ID3D12Device6::SetBackgroundProcessingMode`、两套枚举 | `C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\um\d3d12.h` |
| WDK DDI 头 `d3d12umddi.h` | `D3D12DDI_D3D12_OPTIONS_DATA_0062`、设备核心第 `114` 项 `pfnSetBackgroundProcessingMode`、`pfnQueueBackgroundProcessingWorkCb` | `%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\Include\10.0.26100.0\um\d3d12umddi.h` |
| WDK DDI 参考原文 | 排队回调与模式设置回调说明、两套 DDI 枚举 | `ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3d12umddi\`（见下表） |

WDK DDI 文档目录下直接对应的四篇原文文件如下：

- `nc-d3d12umddi-pfnd3d12ddi_queueprocessingwork_cb_0062.md`：`PFND3D12DDI_QUEUEPROCESSINGWORK_CB_0062`（`pfnQueueBackgroundProcessingWorkCb(hRTDevice, pfnCallback, pfnCancel, pContext)`），接收驱动工作项并由运行时安排在后台执行或取消。
- `nc-d3d12umddi-pfnd3d12ddi_set_background_processing_mode_0063.md`：`PFND3D12DDI_SET_BACKGROUND_PROCESSING_MODE_0063`（设备核心函数表第 `114` 项 `pfnSetBackgroundProcessingMode`），接收模式、度量动作及可选 `*pbFurtherMeasurementsDesired`。
- `ne-d3d12umddi-d3d12ddi_background_processing_mode_0062.md`：`D3D12DDI_BACKGROUND_PROCESSING_MODE_0062` 四个模式值（`ALLOWED`、`ALLOW_INTRUSIVE_MEASUREMENTS`、`DISABLE_BACKGROUND_WORK`、`DISABLE_ALL_PROFILING`；应用侧对应第四项为 `DISABLE_PROFILING_BY_SYSTEM`）。
- `ne-d3d12umddi-d3d12ddi_measurements_action_0062.md`：`D3D12DDI_MEASUREMENTS_ACTION_0062` 四个动作值（`KEEP_ALL`、`COMMIT_RESULTS`、`COMMIT_RESULTS_HIGH_PRIORITY`、`DISCARD_PREVIOUS`）。

## 运行时契约

1. **能力查询**：应用查询 `D3D12_FEATURE_D3D12_OPTIONS6` 时，运行时经 `pfnGetCaps` 查询 `1006`（`D3D12DDICAPS_TYPE_D3D12_OPTIONS`）。结构长度从 `0062` 起包含 `BOOL BackgroundProcessingSupported`。本驱动在结构覆盖该字段时固定回答 `TRUE`。
2. **表与回调**：`pfnQueueBackgroundProcessingWorkCb` 与 `hRTDevice` 在 `pfnCreateDevice` 阶段经核心层设备回调表 `D3D12DDI_CORELAYER_DEVICECALLBACKS_0062` 提供（位于 `D3D12DDIARG_CREATEDEVICE_0109` 的 `p12UMCallbacks_0062` 字段）；驱动通过该回调把后台工作项交由运行时线程池调度。设备核心函数表第 `114` 项 `pfnSetBackgroundProcessingMode` 自 `0062` 版起加入设备核心表（`_0063` 版起新增 `pbFurtherMeasurementsDesired` 出参）。
3. **双回调与完成事件**：驱动经 `pfnQueueBackgroundProcessingWorkCb` 成功排队工作项后，运行时负责决定何时执行 `pfnCallback` 或何时取消并调用 `pfnCancel`；成功排队的每一工作项必然且仅触发 `pfnCallback` 与 `pfnCancel` 两者之一（可能在不同线程异步执行，也可能在排队调用返回前于同线程同步触发）。当应用调用 `SetBackgroundProcessingMode(..., COMMIT_RESULTS, hEvent, &further)` 时，运行时排空当前队列并置位完成事件 `hEvent`。
4. **开发者模式门控**：按 DirectX 规范 `BackgroundProcessing.md`，`DISABLE_BACKGROUND_WORK`、`DISABLE_PROFILING_BY_SYSTEM`（DDI 侧为 `DISABLE_ALL_PROFILING`）与 `COMMIT_RESULTS_HIGH_PRIORITY` 三项仅在开启开发者模式时有效，未开启开发者模式时由运行时限制使用（规范与 SDK/WDK 文档未给出具体返回码 `HRESULT`）；`ALLOW_INTRUSIVE_MEASUREMENTS`（以及 `ALLOWED`、`COMMIT_RESULTS`、`DISCARD_PREVIOUS`）在零售系统上同样允许，无需开启开发者模式。

## 开发板事实

1. **开发板已打开开发者模式**：目标开发板注册表 `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\AppModelUnlock` 下 `AllowDevelopmentWithoutDevLicense` 为 `0x1`（`AllowAllTrustedApps` 未设置），即开发者模式处于开启状态。在此设备上 `ID3D12Device6::SetBackgroundProcessingMode(DISABLE_BACKGROUND_WORK, ...)` 不会被运行时的开发者模式校验拒绝；至于开发者模式关闭时运行时对 `DISABLE_BACKGROUND_WORK` 返回的具体错误码，以关闭开发者模式后 `d3d12probe -bgp` 中 `bgp_disable` 实测输出的 `disable_hr` 为准（规范文档 `BackgroundProcessing.md` 说明非开发者模式不允许进入该模式）。
2. **运行时建销毁不自动调用第 `114` 项**：从开发板多份 `verbose=1` 设备建拆与运行日志核对可见，设备核心表第 `114` 项 `pfnSetBackgroundProcessingMode`（含先前未接线时的桩日志）在 `D3D12CreateDevice` 与设备销毁全过程中出现 `0` 次。`D3D12Core.dll`（10.0.26100.x）不在建设备或销毁设备时隐式下发模式变更，该入口仅在应用调用 `ID3D12Device6::SetBackgroundProcessingMode` 时被调用。
