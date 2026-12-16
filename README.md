# FlashBridge 0.5

ESP32-S3 N16R8 离线 USB 升级桥。手机连接板载热点即可检测设备、上传 BIN 并手动确认升级。0.5 增加网页热点重置、10 个持久化固件槽位和独立的固件库页面。升级期间不要拔任何线。支持一台 USB 设备和一部手机。

[安装和实机测试](docs/quickstart.md) · [G3 通信与供电调查](docs/research.md)

## 目录

- `firmware/` 包含 PlatformIO 和 ESP-IDF 工程。
- `web/index.html` 是离线手机页面，编译时嵌入固件。
- `tools/` 包含构建、合并镜像和离线 BIN 检查工具。
- `tests/` 包含 C 测试和仅在本机监听的网页模拟服务。
- `release/` 存放 ESP32-S3 整合镜像、校验文件和试机说明，不纳入 Git。

## 构建

在项目根目录使用已有的 PlatformIO、Python 3 和 esptool 5。Windows 网络盘请从映射盘符打开工程，构建脚本会在子进程内启用 UTF-8。首次构建需要获取官方 USB 组件。工具链版本为 PlatformIO 6.2.0、espressif32 7.1.3、ESP-IDF 6.1.0、espressif/usb 1.6.1。

```powershell
python tools/build.py
python tools/package.py
```

两个命令都不操作串口。烧录前确认板型和备份。初次使用请在「热点设置」修改密码。构建时可用 `FB_PASSWORD` 指定恢复默认值。

## 测试

```powershell
New-Item -ItemType Directory -Force .local
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/src tests/test_model.c firmware/src/model.c -o .local/test_model.exe
.\.local\test_model.exe
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/src tests/test_upgrade.c firmware/src/model.c firmware/src/upgrade.c -o .local/test_upgrade.exe
.\.local\test_upgrade.exe
gcc -std=c11 -Wall -Wextra -Werror -finput-charset=utf-8 -fexec-charset=utf-8 -Ifirmware/src tests/test_hotspot.c firmware/src/hotspot.c -o .local/test_hotspot.exe
.\.local\test_hotspot.exe
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/src tests/test_slots.c firmware/src/model.c firmware/src/slots.c -o .local/test_slots.exe -lcrypto -lws2_32 -lgdi32 -lcrypt32
.\.local\test_slots.exe
node tests/test_upload.js
python -B tests/test_preview.py
python tests/preview.py
```

存储测试需 OpenSSL 开发库，示例为 Windows MinGW。访问 http://127.0.0.1:18731/ 。模拟器不接触 USB，只在进程内保留文件元数据，不能验证实际断电持久性。可在第二个窗口执行 `Set-Content .local/fixture.txt identified` 模拟有效回包，其他状态包括 `waiting`、`no_reply`、`invalid_reply`、`other`、`offline`。页面上的 DEMO 标识代表模拟数据。切换到 `no_reply` 并选择符合 X3-S 应用布局的固件可预览人工确认和进度。演示进度用计时器模拟，不能用于估算实际速度。停止服务按 Ctrl+C。可向 `test_upgrade.exe` 传入多个无尾标 X3-S 样本路径，独立逐包检查实际发送代码的输出。

用 `python tools/inspect_bin.py 文件名.bin` 离线检查文件摘要、可选的 G3 尾部和分块数量。它不会打开设备。

## 架构

Core 0 运行热点和 HTTP 服务，Core 1 运行 USB Host 守护任务和 USB 事件循环。HTTP 任务串行管理 4 MiB PSRAM 缓存。USB 任务通过队列发布设备状态和进度。上传和清除只在没有任务时开放。排队后，缓存只读，USB 任务发布终态后才允许复用。重新接入设备或上传新文件都会使旧页面的确认失效。

上传采用原始二进制请求。手机和板端分别计算 SHA-256，提交前再核对缓存。所有摘要均针对当前文件。标签文件需通过正文 MD5，返回型号的设备要求标签包含其标识。未收到型号的 Godox_IAP 仅允许人工核对 X3-S 应用布局。文件结构、摘要和设备标识均无法证明固件来源安全。

## 固件库

0.5 保留原有 NVS、PHY 和 4 MiB 应用分区，在 `0x410000` 新增 `firmwares` 数据分区，长度 `0xBF0000`。从旧版升级时需更新分区表和应用。保留设置的串口更新可分别写入构建产物 `partitions.bin` 到 `0x8000`、`firmware.bin` 到 `0x10000`。请核对板型、旧分区、引导程序并备份。不要全片擦除。

首个 64 KiB 区域预留给目录，两个 4 KiB 扇区交替提交带序号和 SHA-256 的目录。余下 190 个 64 KiB 块供 10 个槽位共享，可非连续分配。单个文件上限 4 MiB。写入只分配空闲块，逐页回读对比，成功后才提交新目录。空间不足拒绝覆盖。删除更新目录并释放块，不做安全擦除。目录损坏时优先加载有效的上一版。没有可用目录且无法识别为空库时禁用固件库，保留临时上传通路。

HTTP 任务串行执行槽位操作。请求绑定目录修订号，保存和载入还要匹配当前缓存令牌。载入重新计算 SHA-256、检查 G3 尾部并生成新令牌。仍需按原流程核对设备和手动确认。升级任务期间锁定库操作。库中固件和配置未加密，建议保留原文件副本。

## 热点配置

SSID 可包含中文，最多 32 个 UTF-8 字节。密码限 8–63 个可打印 ASCII 字符，留空保留原密码。配置在 NVS 的 `flashbridge` 命名空间中以单个 `ap_v1` 记录提交。启动时检查配置，无效时使用默认值。只更新应用分区会保留配置，整合镜像会覆盖 NVS。当前构建未启用 NVS 加密。

网页通过 POST 请求体传递新设置，状态接口只公开热点名和配置修订号，旧页面提交会被拒绝。热点仅允许一部手机接入，接入者可更改配置。使用独立密码，在可信环境中操作。保存后只切换热点，保留缓存。网页点「恢复默认热点」并确认，或开发板正常启动后长按 BOOT 5 秒，均可恢复热点默认值。两个入口不清除槽位。按键和网页操作都经 HTTP 任务串行执行，USB 升级期间拒绝变更。

## 验证范围

0.2 已在一台 X3-S 上读到 Godox_IAP 和预期 USB 接口，两次查询没有型号回包。0.4 已在 ESP32-S3 上验证启动、PSRAM 自检、热点和 USB 等待状态。模拟接收端用原厂 V1.25 和 FlashPilot 0.38 样本核对了全部报文。手机尺寸浏览器在模拟服务通过改名、改密、升级锁定和掉线提示测试。0.5 已在 ESP32-S3 上完成写入校验、启动和 PSRAM 自检，挂载空库时显示 10 个槽位和 12,451,840 字节可用，原有热点配置分区校验值未变。0.5 通过模拟 Flash 的 10 槽、4 MiB 上限、断电、损坏和非连续分配测试。网页模拟服务通过热点重置、保存、覆盖、删除、翻页、载入和升级互锁测试。真实手机热点切换、断电保存和 BOOT 恢复仍需实测。正式使用前请准备好电脑端 G3 和原厂恢复固件。
