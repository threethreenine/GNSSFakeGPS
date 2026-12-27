# FakeGPS 2.0 - UMDF 2 虚拟 GNSS 驱动

按《FakeGPS 2.0 UMDF2 GNSS 开发与本地签名部署手册》实现的工程：

* **驱动** `FakeGPSGnss.dll`：基于微软 `gnssUmdf` 示例的 UMDF 2 驱动，向 Windows 的 GNSS 适配器提供一个由你设置的虚拟位置（SingleShot 会话）。
* **私有控制接口**：4 个私有 IOCTL（Set / Get / Status / Reset），与标准 `IOCTL_GNSS_*` 并存，不改动 GNSS DDI。
* **客户端库 + CLI** `FakeGPS.exe`：枚举 GNSS 设备接口、按硬件 ID 找到 FakeGPS 设备并发送命令。
* **脚本**：构建、测试证书、打包、Inf2Cat + SignTool 签名、校验、安装、卸载。

> 仅用于开发/实验室测试。本地自签名不是微软签名，不得用来向普通用户发布驱动。
> 本工具只向 Windows 位置平台提供一个用户自己设定的位置；不包含、也不支持绕过第三方应用的风控或检测。

## 系统支持

| 系统 | 状态 |
| --- | --- |
| Windows 10 x64 | 已实机验证安装与定位读回。**需先修改 INF**，见[本地部署第 2 步](./docs/local_signing.md) |
| Windows 11 x64 | 源 INF 按此版本编写，尚无实机验证记录 |

仓库中的 `FakeGPSGnss.inf` 限定 build ≥ 22000，并引用仅 Windows 11 提供的 `WUDFRD.inf`。在 Windows 10 上不修改会找不到兼容驱动，或安装时报 `0xe0000219`。

## 目录

```
FakeGPS2.sln                      驱动 + 客户端库 + CLI
driver/FakeGPSGnss/               驱动源码、INF、WPR 配置
  FakeGpsIoctl.h                  驱动与客户端共用的协议头（唯一一份）
  PositionValidation.h            校验/归一化（无 WDK 依赖，驱动/CLI/测试共用）
  PositionState.*                 唯一的权威位置状态（SRWLOCK）
  PositionConverter.*             位置 -> GNSS_FIXDATA
  FixSession.* / FixHandler.*     SingleShot 会话；挂起/缓存/完成逻辑
  Queue.* / Device.* / Driver.*   WDF 外壳（来自微软示例，已修正）
driver/package/<arch>/            打包输出（只放 INF / DLL / CAT）
client/FakeGPS.Client/            原生客户端库
client/FakeGPS.Cli/               FakeGPS.exe
scripts/                          PowerShell 脚本
tests/                            宿主机测试（见下）与手动验收清单
docs/local_signing.md             本地机器部署步骤（含 Win10 修改与排障）
docs/implementation-notes.md      与手册/微软示例的差异、修复清单、待验证项
THIRD-PARTY-LICENSE-MS-PL.txt     微软示例的许可证（MS-PL）
```

## 安装依赖

- [下载 Visual Studio 2026](https://visualstudio.microsoft.com/downloads/)

- [下载最新的Windows SDK](https://developer.microsoft.com/windows/downloads/windows-sdk/)

- [下载最新的 WDK](https://go.microsoft.com/fwlink/p/?LinkId=2388152)

或者：

- [下载包含 Visual Studio Build Tools 的 EWDK](https://learn.microsoft.com/zh-cn/legal/windows/hardware/enterprise-wdk-license-2026)

参考：

[下载Windows 驱动程序工具包 (WDK) - Windows drivers | Microsoft Learn](https://learn.microsoft.com/zh-cn/windows-hardware/drivers/download-the-wdk)

## 构建与部署（开发机 -> 测试 VM）

环境：Visual Studio 2022 + 匹配的 WDK（含 VS 扩展）+ Windows SDK。给测试 VM 建快照。

```powershell
# 开发/签名机，管理员 PowerShell
.\scripts\build.ps1 -Configuration Release -Platform x64
.\scripts\create-test-cert.ps1               # 私钥留在 LocalMachine\My，只导出 .cer
.\scripts\make-package.ps1                   # 取最新一次构建里已 StampInf 的 INF + DLL -> driver\package\x64
.\scripts\sign-package.ps1                   # Inf2Cat 生成 CAT，再用测试证书签 CAT
.\scripts\verify-package.ps1                 # 需本机已信任该证书，见下
```

顺序不可颠倒：DLL -> INF -> CAT -> 签名。签名后再改 INF/DLL，必须重新 `make-package` 和 `sign-package`。

在 Windows 10 上使用脚本时还需注意：

- 构建前按[本地部署第 2 步](./docs/local_signing.md)修改源 INF `driver\FakeGPSGnss\FakeGPSGnss.inf`。
- `sign-package.ps1` 默认面向 Windows 11 25H2，需加 `-OS 10_VB_X64`。

把 `driver\package\x64\`、`FakeGPS-LocalTest.cer`、`FakeGPS.exe`（在 `client\FakeGPS.Cli\bin\...`）拷到测试 VM，然后：

```powershell
# 测试 VM，管理员 PowerShell
.\scripts\install-test.ps1                   # 导入证书（会确认）、检查 Test Signing、devcon 安装
.\FakeGPS.exe status
.\FakeGPS.exe set 1.3521 103.8198 --accuracy 8
.\scripts\read-windows-location.ps1          # 用 Windows Location API 读回
```

Test Signing 需要测试机已开启（`bcdedit /set testsigning on` + 重启；脚本不会擅自改，除非加 `-EnableTestSigning`）。
如果 Secure Boot 策略拒绝修改，请用关闭 Secure Boot 的测试 VM，不要用来路不明的脚本绕过。

卸载（先卸载，再关 Test Signing）：

```powershell
.\scripts\uninstall-test.ps1 [-RemoveCertificate]
bcdedit /set testsigning off
```

## 本地机器部署（开发版本）

在本机自签名安装，**不用开启测试机模式**。完整命令见 [本地部署](./docs/local_signing.md)。

流程概要（管理员 Windows PowerShell 5.1）：

1. 构建 Release x64 并打包到 `driver\package\x64`。
2. Windows 10：修改 INF（放宽版本限制，直接声明 `WUDFRd` 服务）。
3. 生成自签名代码签名证书，导入 `LocalMachine\Root` 和 `TrustedPublisher`。
4. 用 `Inf2Cat` 生成 CAT，再用 `signtool` 签名并验证。
5. 用 `devcon install` 创建 `Root\FakeGPSGnss` 设备。重复执行会产生多个设备。
6. 打开定位权限（含“允许桌面应用访问你的位置”），设置位置并读回验证。

> 导入根证书意味着本机信任该私钥签出的代码。请妥善保管私钥；短期内不再改驱动时建议删除。

这套手动流程与 `scripts\install-test.ps1` 不同：该脚本要求已开启 Test Signing，否则直接退出。

## CLI

```
FakeGPS status
FakeGPS get
FakeGPS set <lat> <lon> [--alt m] [--accuracy m] [--vaccuracy m] [--speed m/s] [--heading deg]
FakeGPS reset                  清除虚拟位置：之后不再报告 Fix，直到下一次 set
```

| 退出码 | 含义                                                    |
| ---:| ----------------------------------------------------- |
| 0   | 成功                                                    |
| 2   | 命令行参数错误（含坐标越界、NaN/Inf）                                |
| 3   | 找不到 FakeGPS 设备                                        |
| 4   | 设备打开失败 / 权限不足（需管理员提升）                                 |
| 5   | IOCTL 通信失败                                            |
| 6   | 驱动拒绝数据                                                |
| 7   | Windows Location Service 未开启（由 `status` 返回；`set` 只提示） |
| 8   | 设备存在但未启动                                              |
| 9   | `get`：尚未设置位置（手册未定义，新增）                                |

示例（管理员 PowerShell）：

```powershell
.\FakeGPS.exe set 33.7455 -117.8677 --accuracy 8   # Santa Ana, CA
.\FakeGPS.exe status
.\FakeGPS.exe reset
```

- 参数顺序为纬度、经度；南纬和西经用负数。
- 坐标使用 WGS-84。GCJ-02、BD-09 坐标需先转换。
- 位置只保存在驱动内存中，**重启后需重新 `set`**。
- 只影响 Windows 定位接口，不改变 IP 归属地和时区。

`set` 成功只表示驱动接受并保存了位置，不表示所有应用已刷新：Windows 位置栈、应用权限和应用自身的缓存/请求节奏仍起作用。

## 私有 IOCTL（`FakeGpsIoctl.h`，协议版本 1）

| IOCTL            | 访问    | 输入                           | 输出                                            |
| ---------------- | ----- | ---------------------------- | --------------------------------------------- |
| `SET_POSITION`   | Write | `FAKEGPS_POSITION_V1`（80 字节） | 可选 `FAKEGPS_STATUS_V1`（含 Sequence）            |
| `GET_POSITION`   | Read  | -                            | `FAKEGPS_POSITION_V1`；未设置则 `STATUS_NOT_FOUND` |
| `GET_STATUS`     | Read  | -                            | `FAKEGPS_STATUS_V1`（32 字节）                    |
| `RESET_POSITION` | Write | -                            | 可选 `FAKEGPS_STATUS_V1`                        |

可选字段（高度、精度、速度、航向、时间戳）只有设置了对应 `FAKEGPS_POS_HAS_*` 标志才有效；驱动不会因为数值恰好为 0 而推断"有值"。驱动对每个请求重新校验，CLI 的预检查只是为了更友好的报错。

## 常见问题

| 现象                                                      | 原因与处理                                                                                                                                |
| ------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------ |
| 找不到 `WindowsUserModeDriver10.0` 生成工具                    | 没装 WDK 的 Visual Studio 扩展。装好 WDK（SDK 与 WDK 的 build 号必须一致）和扩展；**不要**点"重定解决方案目标"，那会把工具集换成 v143。已经点过的话，用压缩包里的 `.sln` / `.vcxproj` 覆盖回去。 |
| 无法打开 `wdf.h`                                            | 同上：WDK 的 include 路径由 WDK 工具集提供。                                                                                                      |
| 编辑器里提示无法打开 `Device.tmh`（错误代码 E1696）                     | 正常。`.tmh` 由 WPP 在构建时生成，首次构建前不存在。直接生成，看"输出"窗口。只有构建里出现 `C1083` 才是真错误。                                                                  |
| `make-package.ps1` 报 `No stamped FakeGPSGnss.inf found` | 构建没有留下已盖章的 INF。看脚本打印的候选列表：`HasPlaceholders` 为 True 说明那份 INF 里还有未替换的占位符；列表为空说明驱动项目没有构建成功（或配置/平台不对）。不带 `-Configuration` 时脚本会自动选最新构建。   |

### 安装与运行

| 现象 | 原因与处理 |
| --- | --- |
| 安装报 `0xe0000219`，或日志提示找不到 `WUDFRD.inf` | Windows 10 上使用了未修改的 INF。见本地部署第 2 步 |
| 找不到兼容的驱动（`0xe0000228`） | INF 仍限定 `...22000`。见本地部署第 2 步 |
| `devcon.exe failed` | 设备节点已建但驱动安装失败。先 `devcon remove Root\FakeGPSGnss`，再查 `C:\Windows\INF\setupapi.dev.log` |
| `Location service enabled: no` | 打开定位权限，执行 `Restart-Service lfsvc -Force` |
| 读回脚本显示 `Permission: Denied` | 检查三项定位开关，换普通 PowerShell 窗口再运行 |
| 重启后位置失效 | 正常现象，重新 `set` |

## 验证状态（请先读这一节）

**已在本仓库的开发环境中做过：**

* `tests/run-host-tests.sh`：用 g++ 编译**真实的**驱动源码（`PositionState`、`PositionConverter`、`FixSession`、`FixHandler`、`PositionValidation.h`），配合一个很小的 WDF/GNSS 假实现运行 240 项检查，包括：请求挂起后设置位置、先设置后请求、缓存刷新、Stop/关闭位置服务时清空挂起请求、Reset、错误 SessionID、缓冲区错误时恰好完成一次、2000 轮会话 + 3 个并发更新线程的压力测试。ThreadSanitizer、AddressSanitizer + UBSan 下均通过。12 个人为引入的逻辑错误中 11 个被测试发现（另 1 个是不可达状态下的等价变异）。
* 用 mingw-w64 对**真实 Windows 头文件**交叉编译：客户端库、CLI、以及驱动里依赖 Win32 API 的 4 个源文件，`-Wall -Wextra` 无警告。这一步抓到并修复了一个真实的命名空间错误。
* 结构体字段、`GNSS_FIXDATA_ACCURACY` 类型、`GUID_DEVINTERFACE_GNSS` 的值已对照微软文档 / windows-sys 源码核实。

**已在 Windows 10 x64 实机上验证：**

* 构建出的 Release x64 驱动经手动流程签名、安装。
* `FakeGPS.exe status` / `set` 正常，Windows 定位服务通知到驱动（`Location service enabled: yes`）。
* `read-windows-location.ps1` 读回的经纬度和水平精度与设置值一致（1.3521, 103.8198，8 m）。

**尚未验证：**

* Windows 11 实机安装（包括改为直接声明 `WUDFRd` 服务后的 INF）。
* HLK / WDF 测试。
* `create-test-cert.ps1`、`sign-package.ps1`、`install-test.ps1`、`uninstall-test.ps1` 的完整实机流程（上述验证走的是手动流程）。
* 工程里 `TreatWarningAsError` 暂设为 `false`，确认干净编译后请改回 `true`。

## 实机核对要点

建议在新环境上按 `tests/manual/checklist.md` 逐项验证，尤其是下面三项。

1. **设备 ACL**：INF 把设备限制为 `SY` / `BA` / `UD`。Windows 10 实测可以读回位置，无需放宽。其他系统上如果 `FakeGPS.exe status` 正常但 Windows 拿不到位置，先查是谁在打开接口；不要给 Everyone/Users 写权限。
2. **Location Service 标志**：按 DDI，驱动在收到适配器的 `GNSS_SetLocationServiceEnabled` 之前必须视为“关闭”，此时 StartFix 会被拒绝。实测打开定位权限并重启 `lfsvc` 后变为 yes。
3. **“不可用”字段**：未提供的高度/速度/航向按 DDI 报 NaN（样例报 0.0）。如适配器对 NaN 表现异常，把 `Defaults.h` 里的 `FAKEGPS_REPORT_UNAVAILABLE_AS_NAN` 改成 0 即与样例一致。

## 许可证

驱动外壳派生自微软 Windows-driver-samples 的 `gnss/gnssUmdf`，该示例使用 **Microsoft Public License (MS-PL)**，许可证全文见 `THIRD-PARTY-LICENSE-MS-PL.txt`；分发源码时须一并保留。
