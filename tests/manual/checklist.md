# 手动验收清单（测试 VM）

先做 VM 快照。每一项记录：CLI 输出的 Sequence、`FakeGPS.exe status`、Windows 读到的位置、必要时 WPP 日志
（`wpr -start driver\FakeGPSGnss\FakeGPSGnss.wprp!FakeGPS.Verbose.File` / `wpr -stop FakeGPS.etl`）。

## A. 安装与枚举

- [ ] `verify-package.ps1` 全部 ok（在信任了测试证书的机器上）
- [ ] `install-test.ps1` 成功；设备管理器"系统设备"下 FakeGPS Virtual GNSS Device 无黄色感叹号
- [ ] `FakeGPS.exe status` 能连上（管理员）；普通用户运行得到退出码 4
- [ ] 重启 VM 后设备重新枚举，`status` 仍可用
- [ ] DriverFrameworks-UserMode 事件日志无初始化失败；`WUDFHost.exe` 在运行

## B. 私有 IOCTL

- [ ] 未设置时 `get` 退出码 9；`status` 显示 Position valid: no
- [ ] `set 1.3521 103.8198` 成功，Sequence 递增；`get` 与设置值一致
- [ ] `set 91 0`、`set 0 181`、`set nan 0` 被 CLI 拒绝（退出码 2）
- [ ] 绕过 CLI 发送越界/错误 Size/错误 Version 的结构：驱动返回拒绝（退出码 6），`status` 的 Last error 非 0
- [ ] `reset` 后 `get` 退出码 9，`status` Position valid: no

## C. Windows 位置栈

先打开：设置 -> 隐私和安全性 -> 位置（含"让桌面应用访问你的位置"）。

- [ ] `status` 显示 Location service enabled: yes（记录适配器是什么时候通知的）
- [ ] `set` 之后 `read-windows-location.ps1` 读到相同的纬度/经度
- [ ] 再 `set` 另一组坐标，Windows 读到新值（注意应用自身缓存/轮询节奏）
- [ ] 内置地图应用"显示我的位置"可用
- [ ] 关闭系统位置开关：驱动不再提供新 Fix；`status` 返回 7
- [ ] 带 `--accuracy`、`--alt`、`--speed`、`--heading` 设置，Windows 端数值合理（航向 [0,360)，精度向上取整）
- [ ] 未带可选字段时 Windows 端不出现荒谬的高度/航向（若出现异常，参见 README 的 NaN 开关）

## D. 生命周期

- [ ] 设备管理器禁用 -> 启用：无死锁，位置请求仍可完成
- [ ] 有挂起请求时（先 `reset`，让应用请求定位）禁用设备：请求被取消，不挂死
- [ ] 休眠/唤醒（或 VM 暂停/恢复）：设备状态正确，之后 `set` 仍生效
- [ ] `uninstall-test.ps1` 后设备、驱动包都消失；`WUDFHost.exe` 退出

## E. 卸载与清理

- [ ] `bcdedit /set testsigning off` 并重启后，机器恢复正常（卸载在前）
- [ ] 如需移除证书：`uninstall-test.ps1 -RemoveCertificate`，核对 Subject/Thumbprint 后确认

## F. 之后（MVP 之外，按需）

- [ ] WDF 运行时测试；HLK 中的 GNSS Driver Test（`TE.exe GNSSDriverTest.dll`）
- [ ] 能力声明只含 SingleShot，其余可选能力应被测试按"不支持"处理
