# ErgoAstra · 固件模块

[English](README.md) | **简体中文** · [第三方许可清单](https://github.com/c1od25/ErgoAstra/blob/main/doc/THIRD_PARTY_LICENSES.zh-CN.md)

> [!IMPORTANT]
> 本项目文档在 AI 模型的辅助下编写，尚未完成人工修改与校对。内容可能存在错误或遗漏，请仔细甄别，并在操作前核实关键信息。后续将逐步完成人工修改与校对。

> **射频性能：尚未验证射频性能是否符合预期。** 暂不对通信距离、时延、吞吐量或可靠性作出承诺。

[项目主页](https://github.com/c1od25/ErgoAstra/blob/main/README.zh-CN.md) · [项目致谢](https://github.com/c1od25/ErgoAstra/blob/main/doc/CREDITS.zh-CN.md)

## 模块架构

EA3 和 EAair 共用连接模式管理模块和 EAP4 协议。构建时根据型号选择与 2.4 GHz USB 接收器（Dongle）通信的无线后端。

```mermaid
flowchart LR
    T["trimode"] --> USB["USB"]
    T --> BLE["BLE"]
    T -->|接收器模式| W["wireless"]
    W -->|帧与会话处理| P["air-protocol · EAP4"]
    W -->|EA3| F["rf24"] -->|SPI| A["nRF24L01+"]
    W -->|EAair| E["esb"] --> B["nRF52840 RADIO"]
```

| 型号 | 无线后端 | 硬件接口 |
|---|---|---|
| EA3 | [rf24](modules/rf24/src/rf24_backend.c) | 通过 [SPI 和 GPIO](modules/rf24/src/nrf24l01_hw.c) 控制外置 nRF24L01+ |
| EAair | [esb](modules/esb/src/esb_backend.c) | 通过 Nordic ESB 使用 nRF52840 片上 RADIO |

**运行时：** `trimode` 选择 USB 直连、BLE 或接收器模式。接收器模式下，`wireless` 通过 `air-protocol` 处理 EAP4 帧、会话状态和输入恢复。

## 共享模块

| 模块 | 功能 |
|---|---|
| [studio](modules/studio) | 行为、设备树绑定、CDC、RPC 和修改后的[协议](modules/studio/proto/core.proto)（[上游 MIT 声明](STUDIO-MESSAGES-LICENSE)） |
| [trimode](modules/trimode) | 选择 USB、低功耗蓝牙或接收器模式 |
| [update](modules/update) | 识别固件，处理构建版本变化后的首次启动 |
| [air-protocol](modules/air-protocol) | 编码数据帧、管理会话状态和恢复输入 |
| [wireless](modules/wireless) | 两款产品的无线会话、输入、键图和设置传输 |

## 固件构建

构建脚本在临时目录应用 [ZMK 补丁](scripts/zmk-build.patch)，仅为启用 BLE HID 的目标编译主机广播数据，并让重置固件的模拟矩阵与单个键位绑定一致。EA3 左右半区还使用 [Zephyr GPIO 补丁](scripts/zephyr-pca.patch)，让 PCA 驱动通过调用方提供的指针返回输入读数。缓存源码保持不变。

在 EA3 或 EAair 仓库根目录运行 `./scripts/build.sh`。[构建脚本](scripts/build.py)下载[指定版本的依赖](scripts/deps.json)，在 Docker 中分别编译左半区、右半区和接收器固件。请勿公开密钥头文件或生成的固件镜像。

测试模式选择和 EAP4 输入恢复。在 Modules 仓库根目录运行 `./scripts/test.sh`，无需硬件。

## 许可

带有 Apache-2.0 文件头的外部模块文件遵循 [Apache-2.0](LICENSE-APACHE)。原创代码采用 [MIT 许可](LICENSE)。请保留 [ZMK 的 MIT 许可声明](ZMK-LICENSE)、[trimode](modules/trimode/LICENSE)、[split-aux](modules/split-aux/LICENSE)、[RF24](modules/rf24/LICENSE) 和 [ESB](modules/esb/LICENSE) 的独立声明及文件头。EA3 的 [C 驱动](modules/rf24/src/nrf24l01_driver.c) 依据 Nordic nRF24L01+ 产品规格书 v1.0 实现，三端需成套升级。EAair 的 ESB 补丁与 Nordic 源码适配受 [Nordic 许可](modules/esb/patches/NORDIC-LICENSE)约束，仅用于 Nordic 芯片。请在本地构建，未解决各项许可义务前不要分发链接后的镜像。请遵守 [ZMK 洁净室开发规则](CONTRIBUTING.zh-CN.md)。

[贡献指南](CONTRIBUTING.zh-CN.md) · [安全政策](SECURITY.zh-CN.md)
