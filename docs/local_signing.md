# FakeGPS 2.0 本地测试安装步骤（Windows 10 x64）

适用范围：Windows 10 x64（例如 22H2 / build 19045），驱动为 UMDF 2.15。全部命令在**同一个**“管理员 Windows PowerShell 5.1”窗口中执行。建议先在虚拟机上做，或至少先建一个系统还原点。

每执行完一步，确认没有报错再继续。`signtool`、`Inf2Cat`、`devcon` 失败时 PowerShell 不会自动停止。

**如果目标机没有安装 WDK**：第 0～6 步在装有 WDK 的开发机上做；然后把打包目录（INF、DLL、CAT）、第 3 步导出的 `.cer` 和 WDK 里的 `devcon.exe` 拷到目标机，在目标机上设置好 `$DriverDir`、`$InfName`、`$CerPath`、`$Devcon`，再执行第 3 步的两条导入命令和第 7～9 步。私钥不要拷过去。

## 0. 设置变量

```powershell
$RepoDir     = "C:\path\to\GNSSFakeGPS"              # 改成你的仓库路径
$DriverDir   = "$RepoDir\driver\package\x64"         # 放 INF 和 DLL 的目录
$InfName     = "FakeGPSGnss.inf"
$DllName     = "FakeGPSGnss.dll"
$CatName     = "FakeGPSGnss.cat"
$HardwareId  = "Root\FakeGPSGnss"
$CertSubject = "CN=GNSSFakeGPS Dev"
$CerPath     = "$env:USERPROFILE\GNSSFakeGPSDev.cer"

# 自动查找已安装的最新版工具
$Kit = "${env:ProgramFiles(x86)}\Windows Kits\10"
function Find-Tool($pattern) {
  Get-ChildItem $pattern -ErrorAction SilentlyContinue |
    Sort-Object { [version]$_.Directory.Parent.Name } |
    Select-Object -Last 1 -ExpandProperty FullName
}
$Signtool = Find-Tool "$Kit\bin\10.*\x64\signtool.exe"
$Inf2Cat  = Find-Tool "$Kit\bin\10.*\x86\Inf2Cat.exe"
$Devcon   = Find-Tool "$Kit\Tools\10.*\x64\devcon.exe"
$Signtool; $Inf2Cat; $Devcon                          # 三行都应有路径
```

如果 `$DriverDir` 里还没有文件，先在仓库里构建并打包：

```powershell
cd $RepoDir
.\scripts\build.ps1 -Configuration Release -Platform x64
.\scripts\make-package.ps1
```

如果脚本被执行策略拦截，先运行 `Set-ExecutionPolicy -Scope Process Bypass`。

## 1. 检查 INF 和输出目录

```powershell
Get-ChildItem $DriverDir
Select-String -Path "$DriverDir\$InfName" -Pattern 'CatalogFile|ClassGuid|^\s*Class|Root\\|NTamd64|UmdfLibraryVersion|ServiceBinary'
```

应确认：`CatalogFile=FakeGPSGnss.cat`，硬件 ID 为 `Root\FakeGPSGnss`，`UmdfLibraryVersion=2.15.0`，`ServiceBinary` 指向 `FakeGPSGnss.dll`。INF 中不应残留 `$ARCH$`、`$UMDFVERSION$` 占位符（注释里的除外）。

## 2. Win10 兼容修改（必须在生成 CAT 之前）

仓库的 INF 有两处只适用于 Windows 11：型号段限定 `...22000`；通过 `Include/Needs` 引用 `WUDFRD.inf`，而 Win10 没有这个文件（安装时报 `0xe0000219`）。两处都要改：

```powershell
$inf = "$DriverDir\$InfName"
$t = Get-Content $inf -Raw
if ($t -notmatch 'WUDFRD_ServiceInstall') {
  # 1) 去掉 Win11 build 限制（若还在）
  $t = $t -replace '(NT(?:amd64|\$ARCH\$)\.10\.0)\.\.\.22000', '$1'
  # 2) 去掉对 WUDFRD.inf 的引用
  $t = $t -replace '(?im)^(Include=WUDFRD\.inf|Needs=WUDFRD\.\S+)[ \t]*\r?\n', ''
  # 3) 直接声明反射器服务 WUDFRd
  $svc = @(
    '[FakeGPSGnss_Device.NT.Services]'
    'AddService=WUDFRd,0x000001fa,WUDFRD_ServiceInstall'
    ''
    '[WUDFRD_ServiceInstall]'
    'DisplayName=%WudfRdDisplayName%'
    'ServiceType=1'
    'StartType=3'
    'ErrorControl=1'
    'ServiceBinary=%12%\WUDFRd.sys'
    ''
  ) -join "`r`n"
  $t = $t -replace '(?m)^\[FakeGPSGnss_Device\.NT\.Services\][ \t]*\r?\n', $svc
  $str = "[Strings]`r`nWudfRdDisplayName=`"Windows Driver Foundation - User-mode Driver Framework Reflector`"`r`n"
  $t = $t -replace '(?m)^\[Strings\][ \t]*\r?\n', $str
  Set-Content $inf $t -Encoding Ascii -NoNewline
}
Select-String $inf -Pattern 'NTamd64|NT\$ARCH|WUDFRD\.inf|AddService|WUDFRd\.sys|WudfRdDisplayName'
```

应看到 `NTamd64.10.0`、一行 `AddService=WUDFRd` 和 `WUDFRd.sys`，并且没有 `WUDFRD.inf`。

`make-package.ps1` 会覆盖打包目录里的 INF。要长期生效，把 `$inf` 换成 `"$RepoDir\driver\FakeGPSGnss\FakeGPSGnss.inf"` 再执行一次上面的脚本，然后重新构建。

## 3. 生成测试签名证书并导入

不要导入构建时附带的 `FakeGPSGnss.cer`（`WDKTestCert ...`），本流程用不到它。

```powershell
$cert = New-SelfSignedCertificate `
  -Type CodeSigningCert `
  -Subject $CertSubject `
  -KeyAlgorithm RSA -KeyLength 3072 -HashAlgorithm SHA256 `
  -KeyUsage DigitalSignature `
  -CertStoreLocation Cert:\LocalMachine\My `
  -NotAfter (Get-Date).AddYears(5)

$thumb = $cert.Thumbprint
$thumb

Export-Certificate -Cert "Cert:\LocalMachine\My\$thumb" -FilePath $CerPath
Import-Certificate -FilePath $CerPath -CertStoreLocation Cert:\LocalMachine\Root
Import-Certificate -FilePath $CerPath -CertStoreLocation Cert:\LocalMachine\TrustedPublisher

Get-ChildItem Cert:\LocalMachine\Root, Cert:\LocalMachine\TrustedPublisher |
  Where-Object Thumbprint -eq $thumb                  # 应有两条记录
```

> 导入 `Root` 意味着本机信任这把私钥签出的代码。请保管好私钥，不要导出 PFX 分发；不用时按“清理”一节删除。

如果中途关闭了 PowerShell，重新执行第 0 步后取回指纹：

```powershell
$thumb = (Get-ChildItem Cert:\LocalMachine\My |
  Where-Object Subject -eq $CertSubject |
  Sort-Object NotBefore -Descending |
  Select-Object -First 1).Thumbprint
```

## 4. 生成 CAT 文件

```powershell
& $Inf2Cat /driver:"$DriverDir" /os:10_X64 /verbose
```

本项目只编译了 x64，INF 也只有 `NTamd64`，所以不要加 `10_X86`。如果报 `22.9.7 DriverVer set to incorrect date`，加上 `/uselocaltime` 重试。

## 5. 签名 CAT 和 DLL

```powershell
& $Signtool sign /v /fd sha256 /sha1 $thumb /sm /s My "$DriverDir\$CatName"
& $Signtool sign /v /fd sha256 /sha1 $thumb /sm /s My "$DriverDir\$DllName"
```

这里不加时间戳，证书过期后需要重新签名并安装。

## 6. 验证签名

```powershell
& $Signtool verify /v /pa "$DriverDir\$CatName"
& $Signtool verify /v /pa "$DriverDir\$DllName"
& $Signtool verify /v /pa /c "$DriverDir\$CatName" "$DriverDir\$InfName"   # INF 是否与 CAT 一致
```

三条都应显示 `Successfully verified`。

## 7. 安装驱动并创建设备

`Root\` 软件设备需要用 `devcon` 创建节点。**重复执行 `devcon install` 会产生多个设备**，所以先判断是否已存在：

```powershell
$dev = Get-CimInstance Win32_PnPEntity |
  Where-Object { $_.HardwareID -contains $HardwareId }   # 按硬件 ID 查，没装上驱动的节点也能找到

if ($dev) {
  pnputil /add-driver "$DriverDir\$InfName" /install      # 已有设备：只更新驱动
} else {
  & $Devcon install "$DriverDir\$InfName" $HardwareId     # 首次安装
}
```

## 8. 检查设备状态

```powershell
Get-PnpDevice -FriendlyName 'FakeGPS*' | Format-List Status, Problem, InstanceId

Get-WindowsDriver -Online |
  Where-Object OriginalFileName -like '*\fakegpsgnss.inf' |
  Format-List Driver, Version, Date                       # Driver 即 oemXX.inf
```

`Status` 应为 `OK`。

### 关于 Test Signing

UMDF 驱动运行在用户态，通常只要证书已导入 `Root` 和 `TrustedPublisher` 就能安装，因此这里先不开启测试模式。仓库 README 和 `scripts\install-test.ps1` 则要求开启（脚本在未开启时会直接退出）。如果安装被拒绝，或设备管理器报代码 52（无法验证签名），再执行：

```powershell
bcdedit /set testsigning on
shutdown /r /t 0
```

开启前请备份 BitLocker 恢复密钥；Secure Boot 开启时该命令会被拒绝。

## 9. 功能验证

### 9.1 打开定位权限

```powershell
start ms-settings:privacy-location
```

Win10 路径是“设置 → 隐私 → 位置”（`FakeGPS.exe` 提示里的 “Privacy & security” 是 Win11 的叫法）。以下三项都要打开：

1. 此设备的位置访问权限（点“更改”按钮）
2. 允许应用访问你的位置
3. 允许桌面应用访问你的位置（页面靠下）

### 9.2 设置虚拟位置（管理员窗口）

`FakeGPS.exe` 位于 `client\FakeGPS.Cli\bin\x64\Release\`。

```powershell
cd "$RepoDir\client\FakeGPS.Cli\bin\x64\Release"
Restart-Service lfsvc -Force          # 改过权限后让定位服务重新通知驱动
.\FakeGPS.exe set 1.3521 103.8198 --accuracy 8
.\FakeGPS.exe status
```

`status` 应显示 `Position valid: yes` 和 `Location service enabled: yes`。此时 `Fix session active: no` 只说明当前没有进行中的定位请求。

### 9.3 读回验证（普通窗口即可）

新开一个非管理员的 Windows PowerShell，路径换成你的仓库路径：

```powershell
Set-ExecutionPolicy -Scope Process Bypass
& "C:\path\to\GNSSFakeGPS\scripts\read-windows-location.ps1"
```

成功时显示 `Permission: Granted`，坐标与 `set` 的值一致。如果第一次返回 `Permission: Denied`，再运行一次（本次安装中第二次即变为 `Granted`，原因未确认）。

### 9.4 仍然被拒绝时的只读检查

```powershell
$c = 'SOFTWARE\Microsoft\Windows\CurrentVersion\CapabilityAccessManager\ConsentStore\location'
foreach ($p in "HKLM:\$c", "HKCU:\$c", "HKCU:\$c\NonPackaged") {
  "$p = $((Get-ItemProperty $p -ErrorAction SilentlyContinue).Value)"
}
Get-ItemProperty 'HKLM:\SOFTWARE\Policies\Microsoft\Windows\LocationAndSensors',
  'HKLM:\SOFTWARE\Policies\Microsoft\Windows\AppPrivacy' -ErrorAction SilentlyContinue |
  Format-List Disable*, LetAppsAccessLocation
```

三行都应为 `Allow`。`Disable*` 为 `1`，或 `LetAppsAccessLocation` 为 `2`，说明定位被组策略或优化工具禁用；没有输出表示未设置这些策略。

如果权限正常但读回的不是设置值，按仓库 README 的“首次上机重点核对”检查设备 ACL。

## 日常使用

在管理员窗口中、`FakeGPS.exe` 所在目录运行：

```powershell
.\FakeGPS.exe set <纬度> <经度> --accuracy 8   # 设置或更换位置
.\FakeGPS.exe status                           # 查看状态
.\FakeGPS.exe reset                            # 清除虚拟位置
```

- 重启后先运行 `status`；如果 `Position valid` 为 `no`，重新 `set`。
- 有些应用有位置缓存，或按 IP 等自行定位，读到的位置可能不同。

## 使用建议

- **保留 INF 修改**：重新构建前，按第 2 步把修改写回源 INF，否则打包后又变回只适用于 Win11 的版本。
- **改用仓库脚本时**：`sign-package.ps1` 默认面向 Windows 11 25H2，在 Win10 上要加 `-OS 10_VB_X64`；`install-test.ps1` 要求已开启 Test Signing。
- **删除签名私钥**：短期内不再改驱动时可以删除。已安装的驱动不受影响，以后重签需重新生成证书（第 3 步）。

```powershell
Get-ChildItem Cert:\LocalMachine\My |
  Where-Object Subject -eq $CertSubject |
  Remove-Item
```

## win10安装遇到的问题记录

| 阶段    | 现象                                                          | 原因与处理                                                   |
| ----- | ----------------------------------------------------------- | ------------------------------------------------------- |
| 第 7 步 | `Device node created` 后 `devcon.exe failed`，日志 `0xe0000219` | INF 引用了 Win10 没有的 `WUDFRD.inf`；按第 2 步改为直接声明 `WUDFRd` 服务 |
| 第 7 步 | 半成品设备按名称查不到，重跑可能建出重复节点                                      | 改为按硬件 ID 查找                                             |
| 安装日志  | `0x800b0109`，随后识别出签名者并导入成功                                  | 正常现象，不用处理                                               |
| 第 9 步 | `Location service enabled: no`                              | 打开定位权限并重启 `lfsvc` 后变为 `yes`                             |
| 第 9 步 | 读回脚本 `Permission: Denied`                                   | 打开权限后换普通窗口运行，第二次变为 `Granted`，读回成功                       |

## 常见问题

| 现象                                       | 原因                             | 处理                                                                     |
| ---------------------------------------- | ------------------------------ | ---------------------------------------------------------------------- |
| `signtool verify` 报证书链不受信任（`0x800B0109`） | 根存储没有导入，或指纹不对                  | 重做第 3 步                                                                |
| 提示 INF 没有数字签名信息                          | CAT 未生成，或 `CatalogFile` 名称不一致  | 检查第 1 步，重跑第 4～6 步                                                      |
| 安装时提示无法验证发布者                             | `TrustedPublisher` 没有导入        | 补做第 3 步                                                                |
| 找不到兼容的驱动（`0xe0000228`）                   | INF 仍含 `...22000`              | 执行第 2 步，重跑第 4～7 步                                                      |
| `0xe0000219`，或日志提示找不到 `WUDFRD.inf`       | INF 仍引用 Win11 才有的 `WUDFRD.inf` | 执行第 2 步，删除旧驱动包，重跑第 4～7 步                                               |
| 哈希不匹配（`0x80096010`）                      | 签名后改过 INF 或 DLL                | 重跑第 4～6 步                                                              |
| `devcon.exe failed`                      | 节点已建但驱动安装失败                    | 先运行 `& $Devcon remove $HardwareId`，再查 `setupapi.dev.log` 中的错误码         |
| `Location service enabled: no`           | 定位权限或定位服务未开启                   | 做 9.1，再执行 `Restart-Service lfsvc -Force`                               |
| 读回脚本 `Permission: Denied`                | 运行脚本的会话未获得定位权限                 | 按 9.3、9.4 排查                                                           |
| 其他安装或启动错误                                | 需看日志                           | 查 `C:\Windows\INF\setupapi.dev.log` 和事件查看器中的 DriverFrameworks-UserMode |

`setupapi.dev.log` 里单独出现 `0x800b0109`、随后有 `Signer Name = GNSSFakeGPS Dev` 且驱动包导入成功，属于正常现象，不用处理。

## 重新安装

改过 INF 或 DLL 后，先删除旧设备和旧驱动包，再重跑第 4～7 步。`oemXX.inf` 的编号每台机器都不同，必须按名称查找，**不要照抄别处的编号**。

```powershell
& $Devcon remove $HardwareId
Get-WindowsDriver -Online |
  Where-Object OriginalFileName -like '*\fakegpsgnss.inf' |
  ForEach-Object { pnputil /delete-driver $_.Driver /uninstall }
```

## 清理（不再需要时）

先执行上面“重新安装”中的删除命令，再按证书主题删除（私钥已提前删除时也适用）：

```powershell
Get-ChildItem Cert:\LocalMachine\Root, Cert:\LocalMachine\TrustedPublisher, Cert:\LocalMachine\My |
  Where-Object Subject -eq $CertSubject |
  Remove-Item
Remove-Item $CerPath -ErrorAction SilentlyContinue
```

如果开启过测试模式，最后执行 `bcdedit /set testsigning off` 并重启。
