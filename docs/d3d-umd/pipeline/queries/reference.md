# 查询的对外接口

## DDI 入口

下表的位置都相对于 `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/`。

| 入口 | 做什么 |
|---|---|
| `pfnCalcPrivateQuerySize` | 返回 `Query` 结构的大小 |
| `pfnCreateQuery` | 翻译类型，建 gallium 查询 |
| `pfnDestroyQuery` | 毁 gallium 查询，放掉 fence |
| `pfnQueryBegin` | 开始计数，没建出查询时什么也不做 |
| `pfnQueryEnd` | 结束计数；事件查询另存 fence |
| `pfnQueryGetData` | 轮询或取结果；未完成返回 `DXGI_DDI_ERR_WASSTILLDRAWING` |
| `pfnSetPredication` | 设置或清除谓词 |
| `pfnCheckCounterInfo`、`pfnCheckCounter` | 统计器查询，返回不支持 |

- 入口在设备函数表里的位置见 `Device.cpp`。

## 错误码与返回值

| 情况 | 返回什么 | 依据 |
|---|---|---|
| 查询未完成 | `DXGI_DDI_ERR_WASSTILLDRAWING`，值是 `0x887B0001` | [SDK: shared/winerror.h:59739]、`Query.cpp` |
| 统计器查询 | `DXGI_DDI_ERR_UNSUPPORTED` | `Query.cpp` |
| 带 `D3D10_DDI_GET_DATA_DO_NOT_FLUSH` 且未完成 | 驱动返回 `DXGI_DDI_ERR_WASSTILLDRAWING`，应用看到 `S_FALSE` | `Query.cpp` |

- `DO_NOT_FLUSH` 的含义是"不许提交驻留的命令"，不是"阻塞等待"（`Query.cpp`）。
- 事件查询的数据是布尔完成位；遮挡计数、时间戳是 64 位整数；时间戳不连续是频率加布尔；管线统计与流输出统计按结构逐字段填。

## 计数器与序号

| 名称 | 含义 | 代码 |
|---|---|---|
| `Device::LastEmittedQuerySeqNo` | 最后发出的查询序号，结束时自增 | `State.h`、`Query.cpp` |
| `Device::LastFinishedQuerySeqNo` | 最后完成的查询序号 | `State.h`、`Query.cpp` |
| `Query::SeqNo` | 本查询的序号 | `State.h` |
| `Query::GetDataCount` | 取结果次数。首次为 0 时先返回"仍在绘制"，完成后置成 `0x80000000` | `Query.cpp` |

- 这两个序号只为满足运行时的顺序要求：查询必须按发出的顺序完成。

## 开关

无。查询没有注册表开关，也没有环境变量。
