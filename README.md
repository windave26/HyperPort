# HyperPort 使用说明（中文版）

> 测试平台：Windows 10 22H2 / Windows 11 25H2
>
> 程序：`HyperPort_all.exe`、`port.exe`、`bugfix.exe`
>
> 面向**使用者**（第 18、19 节除外），不需要会写代码。

## 阅读目录

**按身份选入口**

| 你是谁            | 建议顺序                                                |
| -------------- | --------------------------------------------------- |
| 第一次用           | 0 简要说明 → 3 运行环境 → 4 目录结构 → 5 第一次这样尝试 → 附录 B 自检清单    |
| 已装好、正在刷        | 7 adb 预检 → 8 设备身份（最容易填错）→ 9 源包定级 → 13 老设备四类架构       |
| 卡在某一步          | 20 常见问题 → 17 断点续跑 → 18 环境变量                         |
| 老设备（安卓 10 及以下） | 6 输入包的五条路线 → 9 源包定级 → 13 四类架构与 fastboot → 14 第 16 步 |
| 换机型再打一个包       | 16 bugfix.exe（第 3 项一包多用）→ 附录 A4                     |
| 想自己编译          | 19 从源码编译 → 18 环境变量与参数                               |

**正文**

- [0. 简要说明](#0-简要说明)
- [1. 免责声明](#1-免责声明)
- [2. 能与不能](#2-能与不能)
- [3. 运行环境、准备与注意事项](#3-运行环境准备与注意事项)
- [4. 目录结构](#4-目录结构)
- [5. 使用方法：第一次这样尝试](#5-使用方法第一次这样尝试)
- [6. 输入包的五条路线](#6-输入包的五条路线)
- [7. 设备连接与 adb 预检](#7-设备连接与-adb-预检)
- [8. 设备身份：14 行 + 5 行（最容易填错）](#8-设备身份14-行--5-行最容易填错)
- [9. 源包定级与 first_api](#9-源包定级与-first_api)
- [10. 对编码的支持](#10-对编码的支持)
- [11. port.exe 的 18 步](#11-portexe-的-18-步)
- [12. VNDK 与 LLNDK](#12-vndk-与-llndk)
- [13. 老设备四类架构与 fastboot](#13-老设备四类架构与-fastboot)
- [14. 第 16 步：打包与超时](#14-第-16-步打包与超时)
- [15. 第 17 步：DSU 推送](#15-第-17-步dsu-推送)
- [16. bugfix.exe](#16-bugfixexe)
- [17. 断点续跑与超时分层](#17-断点续跑与超时分层)
- [18. 环境变量与参数](#18-环境变量与参数供重新编译的开发者参考)
- [19. 从源码编译](#19-从源码编译供重新编译的开发者参考)
- [20. 常见问题](#20-常见问题)
- [21. 已知限制](#21-已知限制)
- [22. 术语表](#22-术语表)
- [23. 引用与许可声明](#23-引用与许可声明)
- [24. AI 使用声明](#24-ai-使用声明)
- [附录 A：常见设备场景](#附录-a常见设备场景)
- [附录 B：操作前自检](#附录-b操作前自检)

---

## 0. 简要说明

HyperPort 把小米 / 红米 MIUI、HyperOS 的卡刷包或线刷包，整理成可以在一加 / OPPO / 真我设备上用 **DSU** 或 **Fastboot** 试刷的移植包。

三句话划边界：它**主要改你电脑上的文件**，只有走到推送 / 刷入且你明确同意时才动手机；**不替你解锁 Bootloader、不替你点「允许 USB 调试」、不保证开机**；不提供任何系统镜像，包的来源与合法性由你负责。

最快路径（DSU 路线）：包放进 `source\` → 双击 `HyperPort_all.exe` → 按提示走 → 等 DNA 打包 → 安装 DSU → 按提示手动在 DSU Sideloader 上进行手动操作。

## 1. 免责声明

**使用本工具即表示你已阅读、理解并接受以下全部条款。**

1. **风险自负**。解锁 Bootloader、修改系统分区、刷入非官方镜像可能导致变砖、无法开机、数据全失、失去保修，或相机 / 指纹 / NFC / 快充 / 基带等硬件功能永久失效，后果由使用者承担。
2. **务必备份**。开始前完整备份数据并确认可恢复；本工具不备份、不恢复、不保管任何用户数据。
3. **仅供学习研究**。面向个人在自己的设备上做技术试验；不得用于商业用途、批量刷机、二手翻新牟利，也不得用于他人或任何未经授权的设备，如你非法使用，产生的法律风险由你自己承担。
4. **非官方、无关联**。作者与小米、Redmi、OPPO、一加、真我、Google 及任何 ROM 发布方均无关联、无授权、无背书；品牌与机型名仅用于说明兼容性。
5. **不提供内容**。不附带、不下载、不分发任何 ROM、镜像；输入文件由使用者自行获取，其来源、版权状态、合法性与完整性由使用者独立负责，请遵守当地法律、著作权法规与原厂许可协议。
6. **不保证结果**。只对文件层面的整理与校验负责，不对能否开机、联网、通过完整性校验或长期使用作任何明示或暗示保证；源包与硬件不匹配时任何自动化都救不回来。
7. **不绕过安全机制**。不解锁 Bootloader、不绕过 FRP / 账号锁 / 屏幕锁、不规避 SafetyNet / Play Integrity / DRM / 应用检测，也不提供规避方法。改过 build.prop 的系统可能无法使用银行、支付、流媒体应用。
8. **不破坏系统、不获取数据**。不上传、不回传任何信息，不含读取通讯录、短信、账号、位置或窃取数据的代码；网络行为仅限你本地调用 adb / fastboot 与手机通信。但你放入 `source\` 的第三方包不在本工具控制范围内，请从可信来源获取并自行查毒。
9. **操作确认与不可撤销**。凡写手机的动作（push / flash / reboot）均有提示与确认，未确认不执行；一旦确认，工具无法撤销已写入的分区，请在确认前复核槽位、分区名与镜像路径。
10. **测试建议与无担保**。首次请用可承受清空的备用机，别用日常主力机；保持电量 50% 以上、用可靠数据线、刷写中勿拔线或强制关机。本工具按「现状」提供，不附带任何担保；在适用法律允许的最大范围内，作者与贡献者不对任何直接、间接、附带或后果性损失负责。
11. **第三方组件与条款变更**。D.N.A3、Platform-Tools、payload_dumper、DSU Sideloader、7-Zip 的许可、缺陷与责任归各自作者；本声明可能随版本更新调整，继续使用即视为接受最新版本。

不接受上述任一条，**请停止使用并删除本工具**。

## 2. 能与不能

**能做**：识别 OTA zip、tgz、images zip、已解包目录、super.img；纯 C++ 读 ZIP 目录，兼容 Win10 22H2 的 `Restricted` 策略；全量解镜像后按**分区名**清理；调用 D.N.A3 解包 / 打包；推断源包安卓版本并与接收机 `first_api_level` 比对；把老设备没有的 `vendor / product / system_ext` 折入 `/system/system`；补齐并校验 VNDK / LLNDK；识别 VAB、动态分区、AB 槽位并决定 DSU 或 fastboot；监控打包防 0 字节误判；断点续跑；10 项 bug 修复与一包多用。

**不能做**：不提供 / 下载 / 校验 ROM 包；不解锁 Bootloader、不绕过 FRP / 账号锁 / 屏幕锁、不替你点 USB 调试授权；不保证开机（驱动、内核匹配取决于包本身）；**不改手机 vendor / odm**，fastboot 也只刷 system / product；不备份恢复数据、不处理加密 userdata；不修复 OTA、不绕过 Play Integrity / 银行类检测；不支持 macOS / Linux 原生与 Windows 8 及以前的设备；不兼容极少数动态 AB 双系统的极端 super 布局。所有写手机的动作都有确认，结束前等回车，不闪退。

## 3. 运行环境、准备与注意事项

**电脑**：64 位 Win10 1803 及以上系统；静态链接，换机不需装运行库；不需要 Python、.NET 或放开 PowerShell 策略；建议预留 **64GB 以上**空闲（现在常见系统包都为 10–12G，本程序操作时需要解压、解包镜像、打包镜像，仅存储就约占整个系统包 4–5 倍空间）；**路径不要含中文、空格、特殊符号**（D.N.A3 明确不支持），推荐 `D:\HyperPort\`；不要放在 `C:\Program Files\` 这类需管理员权限的目录。

**手机**：电量 50% 以上并已完整备份；打开「开发者选项 → USB 调试」，首次连接需在手机上手动勾选授权；fastboot 路线需已解锁 Bootloader，DSU 路线通常不需要但需系统支持动态系统更新；一次只接一台目标机。

**`tools\` 下必须齐全**：`platform-tools\` 整个文件夹（`adb.exe`、`fastboot.exe`、`AdbWinApi.dll`、`AdbWinUsbApi.dll`、`libwinpthread-1.dll`）——**不要只拷 adb.exe**，DLL 必须同目录；`payload_dumper-win64.exe`；`DNA\run.exe` 及它自带的 `Insides`、`configs`（保持原样，勿删）；`DSU Sideloader.apk`；`Provision.apk`、`Nfc_st.apk`（bugfix 第 5、9 项用，交付包已预置）；`7z.exe`（可选）；`bug修复.txt` 放程序同级。

注意 `platform-tools\libwinpthread-1.dll` 是 32 位 adb 的依赖，别拿去配 64 位主程序。

## 4. 目录结构

```
D:\HyperPort\
├── HyperPort_all.exe / port.exe / bugfix.exe
├── README_CN.md / README_EN.md
├── build.cmd / fix_dll.cmd          源码编译用，使用者可忽略
├── source\                          放原始包
├── tools\
│   ├── platform-tools\              adb / fastboot + 3 个 DLL
│   ├── payload_dumper-win64.exe
│   ├── DSU Sideloader.apk / Provision.apk / Nfc_st.apk    修复 bug 时使用
│   └── DNA\                        D.N.A3（run.exe 等）
├── extract\ 或 source_unpack\      解包中间产物，可随时删
├── input\ / output\                编辑前镜像 / 打包结果
├── <工程名>\                       system\system\build.prop 等
└── .hp_resume / .hp_identity / .hp_bugfix / .hp_arch / .hp_rom
                                    进度与缓存（隐藏文件）
```

移植过程第 16 步生成的 `HyperGSI_*.zip` 由内置 STORED + ZIP64 写入器产出，纯「仅存储」，**不依赖** PowerShell 或 .NET，便于 DSU 直接读大镜像。

## 5. 使用方法：第一次这样尝试

1. 把包放进 `source\`（OTA zip / tgz / images zip）。
2. 双击 `HyperPort_all.exe`。启动会打印工作目录、包大小、文件头探测、`tar.exe` 解析路径——出问题时这几行最有用，建议截图。
3. 选包：输入编号回车。若上次中断过，会先问是否续跑。
4. 等解包：OTA 走 payload_dumper 全量解压到 `tools\extract\`；tgz 走 `tar.exe` 解到 `source_unpack\`。期间打印监控行，10 秒内无新写入且必需镜像齐全才算完成。
5. 清理：逐条打印被删的 `boot.img`、`vbmeta.img`、`firmware-update\` 等，只留 6 分区（`System, Vendor, Product, system_ext, mi_ext, odm`）镜像与 `super.img`。
6. 进入 DNA：程序拉起 `tools\DNA\run.exe`，提示你在 DNA 窗口选「1 进入之前创建的工程」再选解包 / 打包选项。DNA 窗口是独立的，别关掉。
7. 交接 `port.exe`：回车继续，此时留意第 8 节的身份核对表。
8. 走完移植 18 步：第 16 步等打包，第 17 步推送 zip 或 fastboot，最后打印「18 个步骤全部执行完毕」并等你按回车。

凡程序拿不准的（机型代号、系统版本、first_api、槽位、打包模式）都会停下提问，不会猜。所以「一路回车」并不总对，请留意带「请输入」的行。

## 6. 输入包的五条路线

**OTA 卡刷 zip（payload.bin）**：纯 C++ 读 ZIP 中央目录找条目，交给 `payload_dumper-win64.exe` **全量**解压（不再用 `-p` 只解部分，部分包上会异常）。镜像按名字保留：`system` 必需，`vendor / product / odm / system_ext / mi_ext` 有就留、缺了不报错；`HP_PART_REQUIRED` 可改严格组合。

**tgz / 线刷包**：先读魔数判真实格式，再选 `tar.exe -xf` 或 `7z.exe x`；**退出码 0 不算成功**，必须确有产出，否则换下一种工具。整条路线不调用 PowerShell。解压路径是 `source_unpack\`（不是 `extract\`），程序识别得到即可。

**images zip / 已解包目录**：`images\` 里可能是六个散装 img、只有一个 `super.img`，或已是分区目录，三种都认。注意 **`super.img` 与散装 `system_ext.img` 互斥只成立于这一层**；super 再解开完全可能解出 `system_ext`，出厂安卓 10 的设备没有也正常，不判失败。

**super.img**：只保留 `super.img`，其余全删（对移植没用）。然后问 DNA 是「只解到 img」（复用输入 4 再解目录）还是「彻底解到目录」（直接进 `port.exe`）。两种方式都支持，DNA 窗口**只启动一次**。解出的分区按名字校验，多余的 `my_product`、`odm_dlkm` 等文件夹删掉（但镜像不会删掉）——**不是按文件夹数量判断**。

**老设备包（只有 system）**：安卓 7.1 及更旧解开后**只有 `system.img`**——vendor 是安卓 8.0（API 26）才引入。早期强求六件会让老设备永远超时，现在必需集只剩 `system`；有 vendor 无 product 是 8.x，有 product 且静态是 9/10。布局与识别到的 MIUI / HyperOS 代际不符会告警。

## 7. 设备连接与 adb 预检

`port.exe` 启动后先做一次**只读**预检：定位 adb（优先 `tools\platform-tools\adb.exe`，调用用绝对路径、工作目录设为该目录以加载同目录 DLL，缺哪个指名报出）；打印 `adb version`；解析 `adb devices -l`：

| 状态                      | 该做什么                   |
| ----------------------- | ---------------------- |
| `device`                | 已授权，继续                 |
| `unauthorized`          | 看手机弹窗，勾选「一律允许」后确认再重跑   |
| `offline`               | 重插数据线、换 USB 口，必要时重启手机  |
| `recovery` / `sideload` | 重启回系统，或按 fastboot 路线处理 |
| `no permissions`        | 换原厂线、装驱动、换 USB 2.0 口   |
| 列表为空                    | 确认 USB 调试已开、数据线支持传输    |

随后用 `echo __HP_OK__` 哨兵验证 shell 真通（不只看退出码），并采集出厂 / 当前 SDK、VNDK、vendor API、LLNDK、ABI 等属性供后续复用。

预检**不改手机、不执行 `adb kill-server`**，也不阻塞流程：没 adb 或没授权时本地编辑照常，需要读手机的步骤转手动输入。多设备列编号让你选。设备代号优先 `mod_device` / `model` / `name`，从 fingerprint 兜底，并**拒绝** `OP6xxxLx` 这类板级代号——应拿到 `PLQ110`；拿不到会请你手输。

## 8. 设备身份：14 行 + 5 行（最容易填错）

### 填哪台机器的？

**全部填目标机——接收移植的那台一加 / OPPO / 真我（例如 ColorOS）的原值，不是源包 HyperOS / MIUI 的值。**

`ro.build.version.incremental` 是「这台机器当前系统构建的增量标识」（如果获取不到，本行较长，请仔细核对以后再按回车确认），用于 OTA 精确版本比对，必须与 `ro.build.id`、`ro.build.display.id`、`ro.build.description`、`ro.build.fingerprint` 成套匹配。移植改的是**随包刷入的** `system/system/build.prop`；若 fingerprint 写 `PLQ110` 而 incremental 是 `17OS4.0.261030...QCPECN.S`（小米串），系统应用与 OTA 校验会认出矛盾。源包自己的 incremental 留在原值即可，**不参与覆盖**。

### 什么时候读？

**必须在刷入 / DSU 安装之前读原机**。手机一旦刷过移植包，`ro.build.*` 就变成源包值，只能手输原机 ColorOS 的值：

```
adb shell getprop ro.build.version.incremental
adb shell getprop ro.build.id
adb shell getprop ro.build.display.id
adb shell getprop ro.build.description
adb shell getprop ro.build.fingerprint
```

程序会自己先读（环境变量 → adb → 缓存），读不到才问；**留空 = 不写入**，不会编一个 HyperOS 串塞进去。

### 屏幕上看到什么

第 8–10 步（及打包前复核、`--resume`）打印 **14 行设备参数核对表**（代号、marketname、model、品牌、制造商及对应 `odm.*`、`*_for_attestation`、plain 键）与 **5 行构建标识**（上述 incremental / id / display.id / description / fingerprint），每行标注「(未提供，不写入)」或实际值。能自动读到的只让你确认；读不清楚的（空值、`OP6xxxLx` 板级代号、`ossi` / `missi` 短小写内部代号）逐项提问。结果缓存 `.\.hp_identity`，续跑不重复问；`HP_IDENTITY_ASSUME=1` 不提问，`HP_IDENTITY_RECONFIRM=1` 强制复核，`--fresh` 清缓存。

### 为什么不用改你们手机里的 vendor

`vendor/build.prop` 里常见 `ro.product.vendor.model=ossi`，系统 prop 里是 `missi`，且都写着 `ro.product.property_source_order=odm,vendor,product,system_ext,system`——`ro.*` **先设置者胜**，原机 vendor 排第二，于是 `ossi` 盖掉后面所有分区。

DSU / GSI 只换 system / system_ext / product，vendor、odm 留在手机上。所以程序两步解决：把随包 `system/build.prop` 的顺序改成 `system,system_ext,product,vendor,odm`，再把 system 自身身份键写正确。无论 AOSP 先读 plain 键还是按 order 映射，第一条命中都是 `PLQ110`，vendor 的 `ossi` 永远轮不到。**vendor / odm 一个字节不改**，也不需要你提供原机 odm.img。一包多用换机型时，5 行里残留的旧代号 / 源包内部代号会被换成新代号，构建号、安卓版本、日期逐字节保留。

---

## 9. 源包定级与 first_api

**硬规则：移植包安卓 API 必须 ≥ 接收机 `first_api_level`**，在**任何编辑和打包之前**判定。

以下为**通常情况下**原包与 API 版本的关系：

| 解包后布局                  | 源包版本    | API   |
| ---------------------- | ------- | ----- |
| 只有 `system`            | 7.1 及更旧 | ≤ 25  |
| 有 `vendor` 无 `product` | 8.x     | 26–27 |
| 有 `product` 且静态        | 9 / 10  | 28–29 |
| 有 `super` / 动态分区       | 10+     | ≥ 29  |

程序还会逐个读 `system / vendor / odm` 的 build.prop 交叉核对 sdk、first_api、product 标记：只有 system+vendor 看着像安卓 8，但 vendor 写 `first_api=31`，就按 31 定级。识别到的 MIUI / HyperOS 版本与布局代际不符会告警。**原 MIUI 包 API 不得低于 8**，低于 8 报错终止。

接收机 `first_api_level` 优先 `HP_DEVICE_FIRST_API` / `HP_FIRST_API`，其次 adb；**读不到请手输 1..40 的纯整数**（13 这类老 API 允许，38/39/40 为未来的系统做准备），`13.5` / `v13` / `0` / `41` 一律无效。这条口径**只认目标机**：早期版本拿源包 MIUI 档位判断 fastboot / DSU（MIUI 12.5 包刷安卓 9 机会误判），现已拆开，源包档位只用于后续 fastboot 章节。

拿到值后决定是否折分区（读不到一律不合并）：

| 分区           | 引入版本   | 折入 `/system/system` 条件 |
| ------------ | ------ | ---------------------- |
| `vendor`     | API 26 | first_api < 26         |
| `product`    | API 28 | first_api < 28         |
| `system_ext` | API 29 | first_api < 29         |

另外：源包是 super / 动态而接收机是静态分区时**拒绝**（不能硬塞）；读不到 first_api 就不合并并提示重跑。

**HyperOS 的 mi_ext**：`mi_ext` 在 MIUI 14 过渡包和 HyperOS 上都存在，光看名字分不出来。程序改**解压读内容**——PD 后的 `mi_ext/`，或 `DNA_*/mi_ext/`，读 build.prop 判断。识别为 HyperOS 但内容是 MIUI（过渡包）、读不出、或找不到 mi_ext，都**终止移植**并给排查指引：缺 mi_ext 会卡在 HyperOS 开机画面进不了系统。MIUI 或识别不出时按可选处理。`HP_MIEXT_REQUIRED=0` 仅诊断用，不保证能开机。

---

## 10. 对编码的支持

本程序经过 **Win10 22H2** 和 **Win11 25H2** 下进行验证，完美支持 GBK 和 UTF-8 编码。多编码兼容的原因是本代码**完全使用 ASCII 转义宽字符进行编码中文**，所有的中文都以 `L"\uXXXX"` 的形式保存在文件中。

---

## 11. port.exe 的 18 步

| 步    | 内容                                                             |
| ---- | -------------------------------------------------------------- |
| 1–3  | 把 `mi_ext/product`、`mi_ext/system`、`mi_ext/system_ext` 合并到对应分区 |
| 4–7  | 整理工程、识别 ROM 与大版本、读设备代号、核对 14+5 行身份                             |
| 8–10 | 写入 system 优先顺序、plain 键、`*_for_attestation`、5 行构建标识             |
| 11   | 把 `mi_ext` 整个移进 `system/`（所以 DNA 实际只打包 5 个镜像，不是 6 个）           |
| 12   | 清理 build.prop 中的身份残留与 fingerprint / description / flavor       |
| 13   | VNDK / LLNDK 检查与 APEX 补齐                                       |
| 14   | 属性与库一致性复核                                                      |
| 15   | 架构探测（VAB、动态分区、槽位）；SDK<30 时完成 `system_ext` 合并与刷入计划              |
| 16   | 选打包模式，拉起 DNA，监控镜像完整性                                           |
| 17   | SDK≥30 生成 zip 推 DSU；SDK<30 走 fastboot / fastbootd              |
| 18   | 收尾自检、清断点                                                       |

1–8、10–12、14、16、18 只动电脑文件；需要 adb 的只有 9、13、15、17。第 16 步是唯一需要你在 DNA 窗口动手的地方。

---

## 12. VNDK 与 LLNDK

移植第 13 步自动校验 **LLNDK 供给版本 ≥ 需求版本**，不满足就报错终止并写断点，不再只打印两行让你自己看；属性缺失会先请手动补，实在补不了醒目提示人工核对，**不会把「缺信息」当成「通过」**。

输入 `30`–`34` 补对应 VNDK APEX；**>34 直接走 LLNDK**，不再反复询问或列出 VNDK APEX。带字母也认：`v35` / `V35` / `vndk35` / `OS35` / `v202404` 提取首段数字得 35 / 202404，纯字母或空输入保持「跳过」。安卓 15 起 `ro.vndk.version` 被移除，出厂 API ≥ 35 且读不到属性时直接视为等效 >34，不会错误补 v34。HyperOS 大版本同理：`OS2.0.1.0.VNAMIXM` 直接取 `OS2`，不靠 `ro.mi.os.version.code` 兜底。

**注意：** 对于 API 在 26–29 的设备，本工具没有提供相应的 VNDK 文件，请自行寻找 VNDK 解决问题。

---

## 13. 老设备四类架构与 fastboot

SDK < 30 时，架构判定与分区整理在**第 16 步之前**完成：

| 类型         | 代表       | 分区名                              | 模式                  |
| ---------- | -------- | -------------------------------- | ------------------- |
| onlyA 静态   | 一加 3 一代  | `system` / `product`             | bootloader fastboot |
| AB 静态（非动态） | 一加 7 系列  | `system_a` / `product_a`         | bootloader fastboot |
| onlyA 动态   | 小米 10 一代 | super 内 `system` / `product`     | **fastbootd**       |
| AB 动态      | 一加 8 系列  | super 内 `system_a` / `product_a` | **fastbootd** + 槽位  |

VAB（小米 11 一类）从 API 30 起步，程序识别 `ro.virtual_ab.*` 与 `vendor_boot_a/b` 等特征，明确打印「第 5 型 VAB / 走 zip-DSU」。未知分区机型一律以 adb 读到的槽位、动态分区标志、`/dev/block/mapper/` 逻辑分区划分为准；`HP_LEGACY_ARCH=1..4`、`HP_LEGACY_SLOT=a|b` 可覆盖。

四类都没有 `system_ext`，程序把它递归合并到 `system/system/`，原目录移到工程外备份。**打包后只剩 4 个镜像**（`system / vendor / product / odm`）：完整模式等 4 个，宽容模式等 2 个。

刷入保险：先 `fastboot getvar` 复检 `slot-count` / `current-slot` / `is-logical:system[_a]` / `super-partition-name`，AB 分区名带 `_a` / `_b`；`first_api=29` 或动态分区**强制进 fastbootd**，`reboot fastboot` 后每 2 秒轮询 `fastboot devices` 最多 30 秒并打印进度，上线后才复核逻辑分区；逐条 `getvar partition-size:<分区>` 预检，早期静态 onlyA 可能没有 `product` 分区，此时**跳过、只刷 system** 并提示把 product 像 `system_ext` 一样合并进 `/system/system` 重打包，缺 `system` 则零 flash 终止；**只刷 system / product**，vendor / odm 虽打包但不刷；每条 flash 校验退出码 0 + `OKAY` + `finished`，首条失败即中止、不 reboot、打印剩余手动命令。选 `n` 拒绝则完全不碰手机。

---

## 14. 第 16 步：打包与超时

第 16 步一开始问模式：

| 模式  | 输入             | 等待                                                       |
| --- | -------------- | -------------------------------------------------------- |
| 完整  | 回车 / `1` / `5` | 5 个镜像（老设备 4 个）                                           |
| 宽容  | `3` / `2`      | `system / system_ext / product`（老设备仅 `system / product`） |

DNA 按首字母 `odm → product → system → system_ext → vendor` 打包，核心镜像都早于 vendor，所以**3 个齐了即可打断 DNA 打包 vendor 直接开始**。稳定性采样只统计必需集合，后台仍在增长或 0 字节的 `vendor.img` 不会一直重置判定。完成后默认不杀进程，加 `--kill-dna` 才按完整路径结束本工程 `run.exe`。非交互覆盖：`--lenient3` / `--strict5`、`HP_PACK_MODE=3` 或 `5`。

DNA 是「先生成空 img 再写数据」，防误判措施：必需镜像**全部非空且本次新写出**；大小 + mtime 连续 5 次采样不变；判定瞬间复核；压缩前最后一道校验；`DNA_output / DNA_out / output / out` 每秒全扫，冲突优先取「更新」而非「更大」。`run.exe` 启动失败有四级回退（直接 PE → `cmd /k` → ShellExecute → runas），进程表按完整路径匹配，别处同名 `run.exe` 不会冒充。

**超时统一 1 小时**：dumper 解压静默判定、DNA 等待工程、第一部分解包、第 16 步打包。辅助子进程卡死也会在 1 小时处 `TerminateProcess` 并走续跑，不会无限干等。但 `port.exe` 自己是长交互流程（第 13 步手输、内层打包、第 17 步等你装完 apk 再回车），外层给**独立 8 小时**并每满 1 小时提醒一次；`HP_PORT_TIMEOUT_MS` 可改，`HP_PORT_NO_TIMEOUT=1` 设无强制上限。监控前 30 分钟每 5 秒一行，30–60 分钟每 15 秒一行并标注；只改打印，采样与判定始终每秒。在基于 Ryzen 5 5600 的 CPU、512G PCIe 3.0 硬盘和 DDR4 16G 内存的电脑上实测跑 17 分钟解完 6 镜像。

---

## 15. 第 17 步：DSU 推送

SDK ≥ 30 时生成 `output\HyperGSI_*.zip`，推送 `DSU Sideloader.apk` 与 zip 到 `/sdcard/HyperGSI/`，给安装 / 重启指引（含手动命令）。

旧版程序踩过的坑：`adb.exe` 在 `tools\platform-tools\`，子进程工作目录就是那里，而 `push` 的本地路径**由 adb 客户端按自己工作目录解析**，`./output\HyperGSI_1.zip` 会被找成 `platform-tools\output\...`（差两层），报 `adb: error: cannot stat`。现在所有交给 adb / fastboot 的本地路径统一转**绝对 + 规范化 + 正斜杠 + 加引号**并打印说明，legacy 的 `fastboot flash` 与手动清单同样处理；中文目录、含空格 apk、换盘符都稳定。没连 adb 时不会假装成功，会给手动复制指引。

---

## 16. bugfix.exe

循环菜单：`1`–`10` 单项、`a` 全修、`0` 退出；未修完一直循环，全修完自动结束并清进度。找不到文件时统一提示把文件放进 `input\`，回车重扫、新文件自动重试、`y` 记手动完成；进度写 `.\.hp_bugfix` 可续跑。第 3 / 8 / 10 项支持原机 odm / vendor（目录或 `.img` 调 DNA 解包）；DNA 会话是进程内单全局会话，启动前记下已有 `DNA_*` 工程名、只认新出现的工程，重试不重复拉起 `run.exe`，旧工程不会被误当本次结果（默认轮询 30 秒，`HP_BUGFIX_DNA_POLL_SEC` 可调）。

**第 3 项「一包多用」**：不要原机 odm.img，直接问代号 / 名称 / 型号 / 品牌 / 制造商 + 第 8 节那 5 行，打印 14+5 行表，写入随包刷入的 build.prop 并设 system 优先顺序。同目录换手机再选一次第 3 项即可；缓存 `.\.hp_bugfix_identity`。

**退出前询问打包**（选 `0` 或全修完都会问）：选 `y` → 选模式 → 清掉工程顶层与各 output 里的旧 `.img`（`input\` 不动，逐条打印）→ 拉起 DNA → 按第 14 节同样规则监控 → 按 `first_api_level`（读不到手输 1..40，默认 30）分流：SDK≥30 生成 `output\HyperGSI_bugfix.zip` 并推 DSU；SDK<30 走 fastboot（槽位复检、API 29 / 动态分区自动 fastbootd、partition-size 预检、只刷 system / product、`OKAY`+`finished` 校验、失败即中止）。选 `n` 直接退出。

---

## 17. 断点续跑与超时分层

`.\.hp_resume` 记录 `phase / stage / step / project / zip / code / status`，各阶段进入写 `RUNNING`、失败写 `FAILED`、完成自动删除。`HyperPort_all.exe` 启动检测到未完成记录就问「是否从中断处继续（回车=继续 / n=重来）」；若 `phase=PORT` 额外提示**「上次移植步骤（port.exe）没有跑完」**。`port.exe` 自己启动也读同一文件并询问，18 步可跳过已完成步骤组，从 N 步开始并打印提示；主程序带 `--resume` 时不重复问。

超时分层：辅助子进程（dumper / tar / 7z / PS / DNA 内部等待）1 小时；`port.exe` 交互独立 8 小时；第 16 步内层打包 1 小时。

---

## 18. 环境变量与参数（供重新编译的开发者参考）

**参数**：`--resume N`（从第 N 步续跑）、`--no-pause`（供主程序调用）、`--fresh`（清身份缓存）、`--lenient3` / `--strict5`（打包模式）、`--kill-dna`（按完整路径结束本工程 run.exe）、`--new-dna`（强制重开 DNA 窗口）、`--auto-identity`。

| 组      | 变量                                                                                                                 | 用途                        |
| ------ | ------------------------------------------------------------------------------------------------------------------ | ------------------------- |
| 设备     | `HP_DEVICE_CODE` / `HP_DEVICE_MODEL` / `HP_DEVICE_MARKETNAME`                                                      | 强制指定身份                    |
| 构建标识   | `HP_DEVICE_INC` / `HP_DEVICE_BUILD_ID` / `HP_DEVICE_BUILD_DISPLAY` / `HP_DEVICE_BUILD_DESC` / `HP_DEVICE_BUILD_FP` | 预填第 8 节 5 行               |
| 身份流程   | `HP_IDENTITY_ASSUME=1` / `HP_IDENTITY_RECONFIRM=1` / `HP_IDENTITY_BRAND` / `HP_IDENTITY_MANUFACTURER`              | 不提问 / 强制复核 / 品牌制造商        |
| 版本门禁   | `HP_DEVICE_FIRST_API` / `HP_FIRST_API` / `HP_TARGET_SDK` / `HP_LEGACY_ARCH` / `HP_LEGACY_SLOT`                     | first_api、目标 SDK、架构槽位     |
| 分区     | `HP_PART_REQUIRED`                                                                                                 | 缩小必需集，如 `system,vendor`   |
| mi_ext | `HP_MIEXT_REQUIRED=0`                                                                                              | 缺失时降级为告警（仅诊断）             |
| 打包     | `HP_PACK_MODE=3` 或 `5` / `HP_DNA_LAUNCH=n` / `HP_PD_QUIET=<秒>` / `HP_MONITOR_FAKE_SEC=<秒>`                         | 打包模式、DNA 启动方式、静默判定阈值、调试快进 |
| 超时     | `HP_PORT_TIMEOUT_MS` / `HP_PORT_NO_TIMEOUT=1` / `HP_BUGFIX_DNA_POLL_SEC`                                           | 交互上限与轮询                   |

---

## 19. 从源码编译（供重新编译的开发者参考）

装 MinGW-w64（x86_64-posix-seh），版本不要低于 13。双击 `build.cmd`，默认 `-std=c++20 -static -static-libgcc -static-libstdc++`。单文件版：`g++ -std=c++20 -static -static-libgcc -static-libstdc++ HyperPort_all.cpp -o HyperPort_all.exe`。

**为什么要 `-static`**：MinGW 默认动态链接 `libgcc_s_seh-1.dll`、`libstdc++-6.dll`、`libwinpthread-1.dll`，Windows 加载器在 `main()` 之前就要解析它们，换一台没装 MinGW 的电脑会直接弹「找不到 libgcc_s_seh-1.dll」，程序一行未跑。静态后只依赖系统自带 DLL，exe 大几 MB 是正常的。验证：`objdump -p HyperPort_all.exe | findstr "DLL Name"` 不应出现 `lib*.dll`。工具链不支持全静态时运行 `build.cmd dll`，它会把 3 个 DLL 拷到 exe 同目录，分发时必须三者同行；也可双击 `fix_dll.cmd` 补拷。如果你使用的是 Dev-C++，在「编译选项 → 在连接器命令行加入以下命令」填 `-static -static-libgcc -static-libstdc++ -std=c++20`。

---

## 20. 常见问题

**双击闪退**：新版所有退出路径都等回车。多半是 exe 与 `tools\` 不同目录、或直接从压缩包里双击；先解压到 `D:\HyperPort\`。

**找不到 libgcc_s_seh-1.dll**：动态链接的旧产物。用 `build.cmd` 重编（默认 `-static`）或跑 `fix_dll.cmd`；DLL 必须与 exe 同目录。

**输入编号后直接关窗**：旧版 payload_dumper 带 `-p` 会异常。现已全量解压 + 全程异常捕获 + 回车暂停，重编即可。

**`adb: error: cannot stat './output\HyperGSI_1.zip'`**：见第 15 节，新版已改绝对路径；仍出现说明跑的是旧 exe。

**型号变成 `ossi` / `missi`**：见第 8 节，属性源顺序里 vendor 排在 system 前。新版改 system 优先并补齐 system 身份键，无需提供 vendor；**需重新 DSU 安装本次生成的包**才生效。

**读到 `OP6xxxLx` 而非 `PLQ110`**：板级代号。新版分级解析并拒绝，拿不到会请你手输。

**一直等 6 个镜像 / `system_ext.img`**：必需集已改为只剩 `system`，其余全可选，Payload dumper / DNA / tgz 三条路线口径一致。若你设了 `HP_PART_REQUIRED=system,vendor,product,odm`，那是主动要求严格校验。

**HyperOS 包被终止，说 mi_ext 不对**：见第 9 节。MIUI 14 过渡包也带 mi_ext，程序读内容判定；确认是完整 HyperOS 源包且 mi_ext 已彻底解到目录再重跑，别用 `HP_MIEXT_REQUIRED=0` 绕过。

**第 16 步 DNA 窗口没出现 / 报 error**：屏幕会打印四级回退的错误码与「常见原因：另一个 run.exe 未关闭 / setup.json 缺失 / 需管理员权限」。关旧窗口、加 `--new-dna` 或 `HP_DNA_LAUNCH=n`，不要重跑整个程序。

**打包还在写却提前判定完成**：DNA 先生成 0 字节 img。新版要求全部非空 + 本次新写出 + 5 次采样稳定 + 瞬间复核；若设了 `HP_MONITOR_FAKE_SEC`，那是调试快进变量，去掉。

**tgz 会不会被 PowerShell 卡住**：不会，整条 tgz 路线零 PowerShell 调用。如果存在，那是旧版本程序。

---

## 21. 已知限制

仅 Windows x86_64；宽容模式的 zip 只适合 DSU 试验，不要正式刷入；改过 build.prop 后 OTA、Play Integrity 与银行类应用可能失效；首次适配新机型若 adb 读不到 first_api / 槽位需手输；DSU 安装与刷完重启仍需你在手机上完成；不校验 ROM 包 MD5 / SHA。

---

## 22. 术语表

| 词                   | 含义                               |
| ------------------- | -------------------------------- |
| DSU / GSI           | 动态系统更新 / 通用系统镜像                  |
| payload.bin         | OTA 包里承载分区镜像的容器                  |
| super.img           | 动态分区容器，内含多个逻辑分区                  |
| VAB                 | Virtual A/B，虚拟 AB 分区             |
| first_api_level     | 出厂安卓 API 等级                      |
| VNDK / LLNDK / APEX | system 与 vendor 间的原生库接口 / 模块化组件包 |
| fastbootd           | 用户态 fastboot，动态分区必须在此刷           |
| 宽容模式 / 板级代号         | 核心镜像齐即打包 / `OP6xxxLx` 一类工程名      |

---

## 23. 引用与许可声明

**D.N.A3（安卓一般固件解包打包助手 / Droid Normal Assistant）**

- 项目地址：**https://github.com/zhlhlf/D.N.A3/tree/master**
- 许可：**AGPL-3.0**
- 作者 / 贡献者：ColdWindScholar、zhlhlf（Zhou Houlin）；上游 README 另以 `ColdWindScholar/D.N.A3` 作为历史 clone 地址。
- 用途：本工具调用 `tools\DNA\run.exe` 完成 img 解包与打包。D.N.A3 对 `*.zip / *.br / *.dat / *.dat.1~20 / ext4 img / payload.bin / *.win000-004` 的解析、`make_ext4fs`、`mke2fs + e2fsdroid`、动态分区 `dynamic_partitions_op_list`、Windows / Linux / Termux 支持等能力，均归原作者所有。
- **分发提示**：AGPL-3.0 具有较强传染性。若对外分发**包含 D.N.A3** 的整合包，请保留其许可证与版权声明、提供对应源码获取途径，并遵守 AGPL-3.0 关于同源许可与网络使用源码提供义务的要求。仅分发本工具三个 exe 且不含 DNA 时，也请在使用说明中保留本节引用。

**其他组件**：Android SDK Platform-Tools（Google，Apache-2.0）；payload_dumper（[github.com/daxiaamu/payload_dumper_c/releases](https://github.com/daxiaamu/payload_dumper_c/releases)）、DSU Sideloader（[VegaBobo/DSU-Sideloader](https://github.com/VegaBobo/DSU-Sideloader)）；7-Zip / bsdtar（LGPL / BSD 系许可）；Windows 自带 `tar.exe`（操作系统组件）。

**本工具自身**：`HyperPort_all.exe` / `port.exe` / `bugfix.exe` 及源码内容，未另行声明许可证，仅供学习研究，不授予任何商标、专利或再分发授权；源码中不含上述第三方组件的复制代码，仅通过进程调用与文件路径协同工作。若你是任一组件的权利人，认为引用或分发方式不妥，请联系使用者停止分发并按相应许可证处理。

---

## 24. AI 使用声明

本工具经过 AI 修改 bug 和增加部分功能，并真人确认在本机测试过 VAB 机型的卡刷 zip 和线刷 tgz 文件。遇到本文未覆盖的情况，请把控制台里「工作目录 / 包大小 / 文件头 / 各引擎诊断」几行一起截图，以便与 AI 一起协助修复 Bug。

---

## 附录 A：常见设备场景

**A1 安卓 11+，OTA zip → DSU**：放包 → 选包 → 全量解压 → DNA 解到目录 → `port.exe` → 核对 14+5 行（**填目标机 ColorOS 值**）→ LLNDK → 第 16 步完整模式 → 推送 → 手机装 DSU Sideloader。

**A2 安卓 9/10 静态 → fastboot**：`system_ext` 合并 → 只剩 4 镜像 → 复检槽位 → 只刷 system / product；API 29 或动态分区先进 fastbootd。

**A3 只有 `system.img` 的 7.1 及更旧包**：必需集只剩 `system`；first_api 手输 13 / 24 / 25 之类整数。

**A4 一包多用**：`bugfix.exe` 第 3 项输新代号与 5 行新机构建标识 → 退出选 `y` 重打包 → 按新机 first_api 走 zip / fastboot。

**安卓 10（API 29）及以下不打包 zip，改问是否 fastboot 试刷；安卓 11（API 30）起才打包 zip 便于 DSU**。

## 附录 B：操作前自检

- [ ] 已完整备份且确认可恢复；手机电量 > 50%，数据线可传数据
- [ ] USB 调试已开、手机上已授权本电脑
- [ ] 路径不含中文 / 空格 / 特殊符号，当前用户可写
- [ ] `tools\platform-tools\` 里 adb / fastboot 与 3 个 DLL 齐全
- [ ] `tools\DNA\run.exe` 可启动，`configs` 未被删
- [ ] 磁盘剩余 ≥ 64GB
- [ ] 已记录原机 5 行构建标识（**刷入之前**读的）
- [ ] 已知接收机 `first_api_level`（查不到就准备手输）
- [ ] 已读第 1 节并接受；用的是备用机而非主力机
- [ ] 电脑满足设备性能与操作系统最低要求
