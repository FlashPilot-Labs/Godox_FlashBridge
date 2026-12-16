# FlashBridge 0.2

面向 YD-ESP32-S3 N16R8 的离线设备检测版。手机连接板载热点后，可以查看 USB 插拔、查询 G3 设备标识、上传本地 BIN 并核对摘要。支持一个直连设备和一部手机。网页和文件使用版本号 0.2，ESP-IDF 应用描述符的构建号为 1。当前版本没有擦除、写入、重启神牛设备的指令，也不会更新 ESP32 自身。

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

两个命令都不操作串口。烧录前确认板型和备份。网页密码为试机默认值，部署前在本地构建中修改 `FB_PASSWORD`。

## 测试

```powershell
New-Item -ItemType Directory -Force .local
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/src tests/test_model.c firmware/src/model.c -o .local/test_model.exe
.\.local\test_model.exe
node tests/test_upload.js
python -B tests/test_preview.py
python tests/preview.py
```

访问 http://127.0.0.1:18731/ 。模拟器不接触 USB。可在第二个窗口执行 `Set-Content .local/fixture.txt identified` 模拟有效回包，其他状态包括 `waiting`、`no_reply`、`invalid_reply`、`other`、`offline`。页面上的 DEMO 标识代表模拟数据。停止服务按 Ctrl+C。

用 `python tools/inspect_bin.py 文件名.bin` 离线检查文件摘要、可选的 G3 尾部和分块数量。它不会打开设备。

## 架构

Core 0 运行热点和 HTTP 服务，Core 1 运行 USB Host 守护任务与事件处理。长度为 1 的队列保留最新设备快照。USB 任务不读文件缓存，HTTP 不直接访问 USB。核心仍共享内存和系统资源。

上传采用原始二进制请求，最大 4 MiB，使用独立的 PSRAM 缓存。手机读取一次所选文件，用同一份数据计算 SHA-256 并上传。板端重新计算 PSRAM 中的数据摘要，与本次请求的校验值比对。无需维护版本清单。文件名只用于显示，不能证明型号或来源。新上传覆盖前先使旧记录失效。若上传中断、读取超时或摘要计算失败，页面不会把部分数据列为完整文件。缓存分配失败时保留设备检测功能。HTTP 请求串行处理，上传期间网页的设备状态在上传结束后同步。

## 实机验证范围

FlashBridge 0.2 已在一台 X3-S 上读到 `Godox_IAP`、`0483 / 572B` 和端点 `0x81 / 0x01`。两次查询无型号回包，可在模拟器用 `no_reply` 重现。这个结果只确认 USB 枚举。插拔后重新枚举、升级应答、长时间供电及写入可靠性仍需实测。
