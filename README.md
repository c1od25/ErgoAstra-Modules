# ErgoAstra · Firmware modules

> **RF performance:** It has not been verified that radio performance meets the intended requirements. No claims are made about range, latency, throughput or reliability.
>
> **射频性能：尚未验证射频性能是否符合预期。** 暂不对通信距离、时延、吞吐量或可靠性作出承诺。

[Project overview](https://github.com/c1od25/ErgoAstra) · [Upstream credits](https://github.com/c1od25/ErgoAstra/blob/main/CREDITS.md)

## Source guide

| Module | Responsibility |
|---|---|
| [trimode](modules/trimode) | USB, Bluetooth LE and receiver mode selection |
| [layer-sync](modules/layer-sync) | Route changes and held layers across halves |
| [split-aux](modules/split-aux) | BLE discovery and connection lifetime |
| [update](modules/update) | Firmware identity and first boot after a build change |
| [air-protocol](modules/air-protocol) | Frame encoding, session state and input recovery |

These are source excerpts for integration with ZMK and Zephyr. SDKs, board manifests, complete radio drivers, device keys and images are excluded. The public profile uses timing feedback only. Do not mix it with other protocol profiles. This repository cannot build a complete keyboard on its own.

## 中文说明

此仓公开三模切换、图层同步、蓝牙辅助连接、固件更新和空口协议的产品源码。公开配置仅保留时序反馈，不保证与其他协议配置混用时兼容，也无法单独构建可刷写固件。

## License

[MIT](LICENSE) for original work. Preserve [ZMK's MIT notice](ZMK-LICENSE), local notices for [trimode](modules/trimode/LICENSE), [split-aux](modules/split-aux/LICENSE), [RF24](modules/rf24/LICENSE) and [ESB](modules/esb/LICENSE), and file headers. The `wireless` directory contains only the MIT interface. No GPL adapter is included. Follow [ZMK clean-room rules](CONTRIBUTING.md).
