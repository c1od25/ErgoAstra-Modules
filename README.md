# ErgoAstra · Firmware modules

**English** | [简体中文](README.zh-CN.md)

> [!IMPORTANT]
> AI models wrote all current project documentation. Human editing and proofreading are still pending. The documentation may contain errors or omissions. Read it critically and verify key details before taking action. Human editors will revise and proofread the documents in stages.

> **RF performance:** It has not been verified that radio performance meets the intended requirements. No claims are made about range, latency, throughput or reliability.

[Project overview](https://github.com/c1od25/ErgoAstra) · [Upstream credits](https://github.com/c1od25/ErgoAstra/blob/main/CREDITS.md)

## Source guide

| Module | Responsibility |
|---|---|
| [studio-behaviors](modules/studio-behaviors) | Studio behaviors and devicetree bindings |
| [trimode](modules/trimode) | USB, Bluetooth LE and receiver mode selection |
| [layer-sync](modules/layer-sync) | Route changes and held layers across halves |
| [split-aux](modules/split-aux) | BLE discovery and connection lifetime |
| [update](modules/update) | Firmware identity and first boot after a build change |
| [air-protocol](modules/air-protocol) | Frame encoding, session state and input recovery |

These are source excerpts for integration with ZMK and Zephyr. SDKs, board manifests, complete radio drivers, device keys and images are excluded. The public profile uses timing feedback only. Do not mix it with other protocol profiles. This repository cannot build a complete keyboard on its own.

## License

[MIT](LICENSE) for original work. Files marked Apache-2.0 in external modules retain [Apache-2.0](LICENSE-APACHE). Preserve [ZMK's MIT notice](ZMK-LICENSE), local notices for [trimode](modules/trimode/LICENSE), [split-aux](modules/split-aux/LICENSE), [RF24](modules/rf24/LICENSE) and [ESB](modules/esb/LICENSE), and file headers. The `wireless` directory contains only the MIT interface. No GPL adapter is included. Follow [ZMK clean-room rules](CONTRIBUTING.md).

[Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)
