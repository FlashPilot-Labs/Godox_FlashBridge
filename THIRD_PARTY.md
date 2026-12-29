# FlashBridge 第三方声明

FlashBridge 0.5 · Copyright © 2026 Ha. · [GNU GPL version 3](LICENSE)

FlashBridge 的原创部分采用 `GPL-3.0-only`。下列组件保留各自版权与许可。固件中的第三方实现、工具链和独立的神牛产品均不因本项目发布而变更许可。

## 源码与构建

- [FlashBridge v0.5 对应源码](https://github.com/FlashPilot-Labs/Godox_FlashBridge/tree/v0.5) · [源码 ZIP](https://github.com/FlashPilot-Labs/Godox_FlashBridge/archive/refs/tags/v0.5.zip) · [编译与安装](https://github.com/FlashPilot-Labs/Godox_FlashBridge/blob/v0.5/docs/编译指南.md)
- [PlatformIO espressif32 7.1.3](https://github.com/platformio/platform-espressif32/tree/v7.1.3) 提供构建环境。依赖由构建系统取得，源码包不含整个 SDK、工具链和本机缓存。
- [ESP-IDF v6.1](https://github.com/espressif/esp-idf/tree/v6.1) 对应 PlatformIO 的 `framework-espidf 4.60100.0`。需要完整 SDK 时请同时取得该版本引用的子模块。Wi-Fi、PHY、共存等库由厂商以预编译形式提供，适用其随附许可。
- [Espressif USB Host 1.6.1](https://github.com/espressif/esp-usb/tree/7d9431146f9078ebe4f0ac94e9a69e88cee64deb/host/usb) 由 IDF Component Manager 获取。

## 许可文本与归属

| 组件 | 许可或声明 |
| --- | --- |
| ESP-IDF、Espressif USB Host 及 Espressif 的 Wi-Fi、PHY、共存库 | Espressif Systems 及贡献者，[Apache-2.0](docs/licenses/Apache-2.0.txt)，个别组件以随附声明为准 |
| Mbed TLS、TF-PSA-Crypto | The Mbed TLS Contributors、The TF-PSA-Crypto Contributors，本版本选用双许可中的 [Apache-2.0](docs/licenses/Apache-2.0.txt) |
| FreeRTOS Kernel | Amazon.com, Inc. or its affiliates，[MIT](docs/licenses/FreeRTOS.txt) |
| HTTP parser | Igor Sysoev、Joyent 及 Node 贡献者，[许可文本](docs/licenses/http-parser.txt) |
| lwIP | Swedish Institute of Computer Science 及贡献者，[BSD](docs/licenses/lwIP.txt) |
| wpa_supplicant / hostapd | Jouni Malinen 及贡献者，[BSD](docs/licenses/wpa_supplicant.txt) |
| Picolibc | Picolibc、Newlib 及各文件权利人，[版权和许可汇编](docs/licenses/picolibc.txt) |
| GCC 运行库 | [GPLv3](LICENSE) 与 [GCC Runtime Library Exception 3.1](docs/licenses/GCC-Runtime-Library-Exception.txt) |

本机存储测试使用 OpenSSL 的 libcrypto，Node.js 用于网页测试。这两项只在开发环境运行，发布包不含它们的可执行程序。

Godox、神牛和相关产品名称归各自权利人所有，仅用于说明兼容性。本项目独立开发，未获厂商背书。发布文件不含 Godox G3、神牛设备固件、用户上传的 BIN 或 FlashPilot 固件。
