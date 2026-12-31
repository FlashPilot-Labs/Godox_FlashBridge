![FlashBridge · 用手机为神牛设备升级固件](docs/images/flashbridge.png)

<p align="center">
  <a href="https://github.com/FlashPilot-Labs/Godox_FlashBridge/releases/latest"><img alt="下载 FlashBridge 最新发布版" src="https://img.shields.io/badge/FlashBridge-Releases-ffffff?style=flat-square"></a>
  <a href="docs/硬件连接.md"><img alt="ESP32-S3 N16R8" src="https://img.shields.io/badge/ESP32--S3-N16R8-526575?style=flat-square"></a>
  <a href="LICENSE"><img alt="GPLv3" src="https://img.shields.io/badge/License-GPLv3-526575?style=flat-square"></a>
</p>

<p align="center">
  <a href="https://github.com/FlashPilot-Labs/Godox_FlashBridge/releases/latest"><b>下载开发板固件</b></a>　·　
  <a href="docs/使用指南.md">使用指南</a>　·　
  <a href="docs/硬件连接.md">硬件连接</a>　·　
  <a href="CHANGELOG.md">更新记录</a>　·　
  <a href="https://github.com/FlashPilot-Labs/Godox_FlashBridge/issues">问题反馈</a>
</p>

## FlashBridge

**FlashBridge** 让你用手机浏览器为兼容的神牛设备升级固件。开发板通电后会建立 Wi-Fi 热点。手机把 BIN 文件传给开发板，开发板通过 USB 连接设备，等你确认后再写入。现场无需互联网，也不用安装手机 App。

0.7 按 G3 设备的型号回包选择本地升级流程。未返回型号时，请手动核对机身和固件。

网页中集成了 [SyncPilot](https://github.com/FlashPilot-Labs/Godox_SyncPilot)。可以先在手机上为引闪器和接收灯生成同一套无线同步字方案，再将各自的固件存入开发板。

| 设备升级 | 固件库 | 同步字 | 热点设置 |
| :---: | :---: | :---: | :---: |
| ![检测 USB 连接、选择并上传固件](docs/images/device.png) | ![查看板载容量、载入或删除固件](docs/images/library.png) | ![配置同步字和常用 ID](docs/images/sync.png) | ![修改热点名称和密码、恢复默认热点](docs/images/hotspot.png) |

*截图来自本地演示页面，文件和容量为模拟数据。*

- **设备升级**　浏览器和开发板分别计算 SHA-256，核对上传内容。写入进度按设备已应答的数据块显示。
- **固件库**　10 个槽位共享 11.875 MiB，单个文件最大 4 MiB。支持断电保存、载入、覆盖和删除。载入后仍需手动确认升级。
- **同步字**　智能推荐、手动输入、还原原厂。保存 5 套方案，支持 JSON 互通、批量生成和 ZIP 下载。[查看操作步骤](docs/使用指南.md#同步字)。
- **热点设置**　自定义名称和密码。可在网页恢复默认热点，也可以在正常启动后长按 BOOT 5 秒恢复。已保存的固件会保留。

## 第一次使用

1. **准备开发板**　使用 ESP32-S3 N16R8，确认原生 USB 口能作为主机向外设供电。先看[硬件连接与供电要求](docs/硬件连接.md)。
2. **安装 FlashBridge**　下载[最新发布包](https://github.com/FlashPilot-Labs/Godox_FlashBridge/releases/latest)并校验。断开神牛设备，用电脑把包内整合镜像写入开发板的 `0x0` 地址。[查看安装步骤](docs/使用指南.md#首次安装开发板)。
3. **连接手机**　连接热点 `FlashBridge`，初始密码 `BridgeS3`。打开 [192.168.4.1](http://192.168.4.1/)，先在可信环境中更换密码。
4. **连接神牛设备**　按照机型手册进入固件升级模式，接到开发板的原生 USB 口。选择自己准备的对应机型固件，核对设备与文件后再确认写入。

> [!WARNING]
> **升级期间不要拔任何线、断电或复位。** 手机断开时，开发板可能仍在写入。请重新连接热点查看进度。
>
> 发布包里的 BIN 仅供 ESP32-S3 使用。给神牛设备升级需要另行取得匹配的固件。操作前请准备原厂恢复固件及电脑端 G3。

## 兼容性

本项目为独立开发的第三方工具。不同机型的升级协议可能不同，能检测到 USB 设备并不代表可以安全写入。请先阅读[兼容性与人工确认](docs/使用指南.md#兼容性与人工确认)及[异常处理](docs/使用指南.md#异常处理)。

同步字指纹仅用于修改与还原文件。79 份样本经过离线验证，机身启动和无线互通需实测。普通升级独立检查 USB 接口和文件，无需匹配这份清单。

## 参与开发

| 入口 | 内容 |
| --- | --- |
| [编译指南](docs/编译指南.md) | 构建、生成发布包、运行测试、预览手机网页 |
| [技术说明](docs/技术说明.md) | 双核任务、文件校验、存储布局、通信与验证范围 |
| [贡献指南](CONTRIBUTING.md) | 复现问题、报告兼容性、提交修改 |

## 许可

Copyright © 2026 Ha. · FlashPilot Labs

FlashBridge 原创代码和随附文档按 [GNU GPL 第 3 版](LICENSE)（`GPL-3.0-only`）发布。分发修改版须遵守 GPLv3，分发二进制时请按许可要求提供对应源码。第三方组件适用[各自的许可](THIRD_PARTY.md)。本项目不包含神牛设备固件、G3 安装程序或其他产品的授权。
