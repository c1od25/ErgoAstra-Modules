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
| [wireless](modules/wireless) | Session, input, keymap and settings transport for both products |

Run `./scripts/build.sh` from a product repository. The [build driver](scripts/build.py) fetches [pinned dependencies](scripts/deps.json), prepares the radio backend and builds each role in Docker. Keep kit headers and generated files private.

## License

[MIT](LICENSE) for original work. Files marked Apache-2.0 in external modules retain [Apache-2.0](LICENSE-APACHE). Preserve [ZMK's MIT notice](ZMK-LICENSE), local notices for [trimode](modules/trimode/LICENSE), [split-aux](modules/split-aux/LICENSE), [RF24](modules/rf24/LICENSE) and [ESB](modules/esb/LICENSE), and file headers. EA3 uses a [C driver](modules/rf24/src/nrf24_esb.c) based on Nordic's nRF24L01+ Product Specification v1.0. Update all three roles together. The EAair ESB patch and Nordic source adaptations are subject to [Nordic terms](modules/esb/patches/NORDIC-LICENSE) and limited to Nordic ICs. Build locally; do not distribute linked images without resolving applicable license obligations. Follow [ZMK clean-room rules](CONTRIBUTING.md).

[Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)
