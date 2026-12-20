# 时间戳频率与校准的参考

上级：[时间戳频率与校准](README.md)。运行时与驱动的分工、时间基的来历见 [design.md](design.md)。

## 入口

| 入口 | 位置 | 入参 | 返回值 | 说明 |
|---|---|---|---|---|
| `panvk_d3d12_internal_timestamp_info` | `src/panfrost/vulkan/panvk_d3d12_queue.c` | `struct panvk_device *`、`uint64_t *out_frequency`、`uint64_t *out_counter` | 两项都取到时真；参数为空或频率为 0 时假 | 频率取 `props.timestamp_frequency`，计数取 `pan_kmod_query_timestamp`；失败时两个输出写 0 并写一行原因 |
| `timestamp_info` | `src/panfrost/d3d12/d3d12_queue_panvk.c` | 设备、两个输出 | 同上 | 设备后端表的一项：转给上面的入口；逻辑设备为空时回假并写原因 |

前端在 `src/panfrost/d3d12/d3d12_queue.c` 的 `pfnCreateCommandQueue` 里调用后端表的 `timestamp_info`。调用发生在后端建队列成功、两类未释放计数各加一之后，建成行之前。

## 取值

| 项 | 来源 | 说明 |
|---|---|---|
| 频率 | kmod 设备的 `props.timestamp_frequency` | 内核经 DEV_QUERY 的 TIMESTAMP_INFO 报出；单位 Hz |
| 当前计数 | `pan_kmod_query_timestamp` | 读同一个 TIMESTAMP_INFO 的当前值；单位 ticks |
| 假 kmod 的频率 | 24000000 | `d3d12_panvk_device_test.c` 的 `fake_escape` 按开发板实测值应答 |
| 假 kmod 的当前计数 | 1 | 同上；用例据此确认计数来自假 kmod |
| 假后端的频率 | 24000000 | `tests/d3d12_fake_backend.h` 的常量 |
| 假后端的计数 | 4242 | 同上；与假 kmod 的 1 区分开，用例据此确认建成行的两项来自后端表 |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 队列建成 | `pfnCreateCommandQueue: queue <地址> created: type <3D\|COMPUTE\|COPY>, node mask 0x<x>, creation flags 0x<x>, priority <LOW\|MEDIUM\|HIGH>, timestamp frequency <Hz>, counter <ticks>`；优先级见[队列优先级](../priority/reference.md) |
| 取不到时间戳 | `pfnCreateCommandQueue: queue <地址>: timestamp frequency and counter are unavailable: backend timestamp_info is <NULL (no backend item)\|present but returned false>, the created line reports 0`；同一原因只写第一次 |
| PanVK 一侧参数为空 | `panvk_d3d12: timestamp info rejected: logical device is <NULL\|valid>, kmod device is <NULL\|valid>, out_frequency is <NULL\|valid>, out_counter is <NULL\|valid>`；同一原因只写第一次 |
| PanVK 一侧频率为 0 | `panvk_d3d12: timestamp info unavailable: kmod device reports timestamp frequency 0 (gpu_can_query_timestamp <true\|false>), current counter <值>; the queue create line reports 0`；同一原因只写第一次 |
| 后端入口的逻辑设备为空 | `pfnCreateCommandQueue: cannot read the timestamp info: logical device is <NULL\|valid>, out_frequency is <NULL\|valid>, out_counter is <NULL\|valid>` |

## 拒绝的检查

两个入口在取值之前逐项检查，任一项不合格时两个输出写 0、返回假，并写一行原因：

| 入口 | 检查的项 |
|---|---|
| `panvk_d3d12_internal_timestamp_info` | 逻辑设备非空、它的 kmod 设备非空、`out_frequency` 非空、`out_counter` 非空 |
| `timestamp_info` | 设备非空、它的内部逻辑设备非空、`out_frequency` 非空、`out_counter` 非空 |

- 参数检查先于取值：任一项不合格时不再读 kmod。
- 频率为 0 时先读计数再写原因，原因行里带上读到的计数，便于判断是频率没报还是设备不在。
