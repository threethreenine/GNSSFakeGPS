# 实现说明

## 手册章节 -> 代码

| 手册 | 实现 |
|---|---|
| 6.1 INF / 设备树 | `FakeGPSGnss.inf`（Root\FakeGPSGnss，System 类，仅 ASCII） |
| 6.2 私有 IOCTL | `FakeGpsIoctl.h`，`Queue.cpp` 的 4 个处理函数 |
| 6.3 / 6.4 校验、状态 | `PositionValidation.h`，`PositionState.*` |
| 6.5 转换 | `PositionConverter.*` |
| 6.6-6.9 会话、挂起请求、缓存 | `FixSession.*`，`FixHandler.*` |
| 6.10 隐私 | 不改写 OS 的位置开关；日志不记录坐标 |
| 8 CLI / 客户端 | `client/FakeGPS.Client`，`client/FakeGPS.Cli` |
| 9 签名与部署 | `scripts/*.ps1` |
| 11 测试 | `tests/unit`、`tests/integration`（宿主机）、`tests/manual/checklist.md` |
| 12 日志 | `Trace.h` + `FakeGPSGnss.wprp`（独立的 WPP GUID） |

## 与手册的有意偏差

1. **垂直精度不转发给 Windows。** `GNSS_FIXDATA_ACCURACY::AltitudeAccuracy` 在 DDI 中是 "reserved, do not use"。垂直精度保存在驱动状态里，`get` 能读回，但不进入 GNSS Fix。
2. **`HorizontalAccuracy` 是 ULONG 米。** 向上取整、最小 1、上限 `ULONG_MAX`；未提供时用 10（与样例一致）。
3. **Location Service 初值为"关闭"。** 手册示例里 `CPositionState` 默认 `true`；微软 DDI 要求驱动在适配器发出命令前假定为关闭，这里按 DDI。
4. **没有工作线程和轮询。** 样例用线程池每秒轮询；这里是事件驱动：`StartFix` 和每次 `SetPosition` 都调用 `ReportLatestFix()`，要么完成已挂起的 GET_FIXDATA，要么更新缓存。没有线程就没有"线程清理"问题；D0Exit 仍会停止会话并清空队列。有位置时 GetFix 立即返回（样例会延迟 1 秒）。
5. **未提供的可选字段报 NaN**（DDI 约定的"不可用"），样例报 0.0。可通过 `FAKEGPS_REPORT_UNAVAILABLE_AS_NAN` 切换。
6. **`reset` 的语义**：清除虚拟位置并使缓存 Fix 失效，之后不报告 Fix，直到下一次 `set`。
7. **能力声明保持诚实**：只支持 SingleShot；连续跟踪、距离跟踪、地理围栏、AGNSS、SUPL 均不声明。
8. **`TreatWarningAsError=false`**：这份代码还没经过 MSVC/WDK 编译，首次编译干净后请改回 `true`。

## 在微软示例中发现并修正的问题

对照示例原文（Windows-driver-samples / gnss / gnssUmdf）确认：

1. `CDevice::Initialize()`：`AddQueueToDevice()` 的返回值被紧接着的 `WdfDeviceCreateDeviceInterface()` 覆盖，队列创建失败会被忽略。
2. `CFixHandler::StopExistingSinglsShotFix()`：对 `nullptr` 调用 `INIT_POD_GNSS_STRUCT`（先 `memset` 再写字段），会解引用空指针。关闭位置服务且有活动会话时必然触发。（同时修正了函数名拼写。）
3. `CQueue::SetLocationServiceStatus()`：直接读入 `_InternalState`，格式错误的命令会把开关静默清零。
4. `CFixHandler::ModifyFix()`：忽略 `ModifyAcquiringFix()` 的返回值；会话端也不检查 SessionID。
5. `CQueue::ClearAgnssData()`：来自调用方的值直接作为 `_AgnssNeeded[]` 下标，没有范围检查。
6. `HandleDriverCommand()`：声明的长度与实际输入缓冲区不符时返回成功且不处理，也没有与真实缓冲区长度比较。
7. `CompleteRequestWithGnssFix()`：只清零了 `size` 字节，却把整个输出缓冲区长度作为返回信息，尾部未初始化数据会被带回调用方。
8. 位置数据在会话线程里无锁写入、在 GetFix 里持锁读取（数据竞争）；在持有状态锁时完成 WDF 请求；`ReportGnssFix` 失败时已取出的请求不会被完成；`_HasCachedFix` 不随会话重置。这些都随着轮询线程的移除而消失，新的完成逻辑保证"请求取出后在锁外恰好完成一次"。

## 待验证 / 后续

* ACL 与 GNSS 适配器的访问主体（见 README）。
* `GNSS_SetLocationServiceEnabled` 的实际发送时机。
* DOP 字段：`GNSS_FIXDATA_ACCURACY` 的 DOP 值保持为 0（与样例一致）。微软文档提到基于卫星的位置其 DOP 为 0 或大于 10 时可能被适配器过滤；本驱动不含卫星数据，若适配器丢弃 Fix，这是第一个要检查的字段。
* 第二阶段（手册 MVP 之外）：连续/距离跟踪会话、位置路径播放、受保护的用户态 broker。
