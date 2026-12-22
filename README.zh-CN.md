# ErgoAstra · 固件模块

[English](README.md) | **简体中文**

> [!IMPORTANT]
> 本项目当前所有文档均由 AI 模型编写，尚未完成人工修改与校对。内容可能存在错误或遗漏，请仔细甄别，并在操作前核实关键信息。后续将逐步完成人工修改与校对。

> **射频性能：尚未验证射频性能是否符合预期。** 暂不对通信距离、时延、吞吐量或可靠性作出承诺。

[项目主页](https://github.com/c1od25/ErgoAstra/blob/main/README.zh-CN.md) · [项目致谢](https://github.com/c1od25/ErgoAstra/blob/main/CREDITS.zh-CN.md)

## 源码导读

| 模块 | 功能 |
|---|---|
| [studio-behaviors](modules/studio-behaviors) | Studio 键位行为与设备树绑定 |
| [trimode](modules/trimode) | 选择 USB、低功耗蓝牙或接收器模式 |
| [layer-sync](modules/layer-sync) | 处理输出路径切换和跨半区的图层按住状态 |
| [split-aux](modules/split-aux) | 管理蓝牙设备发现和连接生命周期 |
| [update](modules/update) | 识别固件，处理构建版本变化后的首次启动 |
| [air-protocol](modules/air-protocol) | 编码数据帧、管理会话状态和恢复输入 |

这些源码用于与 ZMK 和 Zephyr 集成。公开仓不含 SDK、板级清单、完整无线驱动、设备密钥或镜像。公开配置仅保留时序反馈，请勿与其他协议配置混用。仅凭本仓无法构建完整键盘固件。

## 许可

带有 Apache-2.0 文件头的外部模块文件遵循 [Apache-2.0](LICENSE-APACHE)。原创代码采用 [MIT 许可](LICENSE)。请保留 [ZMK 的 MIT 许可声明](ZMK-LICENSE)、[trimode](modules/trimode/LICENSE)、[split-aux](modules/split-aux/LICENSE)、[RF24](modules/rf24/LICENSE) 和 [ESB](modules/esb/LICENSE) 的独立声明及文件头。`wireless` 目录仅含 MIT 许可的接口，未包含 GPL 适配层。请遵守 [ZMK 洁净室开发规则](CONTRIBUTING.zh-CN.md)。

[贡献指南](CONTRIBUTING.zh-CN.md) · [安全政策](SECURITY.zh-CN.md)
