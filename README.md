# ErgoAstra · Firmware modules

**English** | [简体中文](README.zh-CN.md) · [Third-party licenses](https://github.com/c1od25/ErgoAstra/blob/main/doc/THIRD_PARTY_LICENSES.md)

> [!IMPORTANT]
> This project’s documentation was written with AI assistance. Human editing and proofreading are still pending. The documentation may contain errors or omissions. Read it critically and verify key details before taking action. Human editors will revise and proofread the documents in stages.

> **RF performance:** It has not been verified that radio performance meets the intended requirements. No claims are made about range, latency, throughput or reliability.

[Project overview](https://github.com/c1od25/ErgoAstra) · [Upstream credits](https://github.com/c1od25/ErgoAstra/blob/main/doc/CREDITS.md)

## Firmware architecture

EA3 and EAair share the connection mode logic and EAP4 protocol. The product build selects the radio backend for communication with the 2.4 GHz USB dongle.

```mermaid
flowchart LR
    T["trimode"] --> USB["USB"]
    T --> BLE["BLE"]
    T -->|Dongle mode| W["wireless"]
    W -->|Frame and session logic| P["air-protocol · EAP4"]
    W -->|EA3| F["rf24"] -->|SPI| A["nRF24L01+"]
    W -->|EAair| E["esb"] --> B["nRF52840 RADIO"]
```

| Model | Radio backend | Hardware interface |
|---|---|---|
| EA3 | [rf24](modules/rf24/src/rf24_backend.c) | [SPI and GPIO](modules/rf24/src/nrf24l01_hw.c) control an external nRF24L01+ |
| EAair | [esb](modules/esb/src/esb_backend.c) | Nordic ESB controls the nRF52840 on-chip radio |

**Runtime:** `trimode` selects direct USB, BLE or dongle mode. In dongle mode, `wireless` uses `air-protocol` for EAP4 frames, session state and input recovery.

## Shared modules

| Module | Responsibility |
|---|---|
| [studio](modules/studio) | Behaviors, bindings, CDC, RPC and the modified [Studio schema](modules/studio/proto/core.proto) ([upstream MIT notice](STUDIO-MESSAGES-LICENSE)) |
| [trimode](modules/trimode) | USB, Bluetooth LE and dongle mode selection |
| [update](modules/update) | Firmware identity and first boot after a build change |
| [air-protocol](modules/air-protocol) | Frame encoding, session state and input recovery |
| [wireless](modules/wireless) | Session, input, keymap and settings transport for both products |

## Firmware builds

The build applies a [ZMK patch](scripts/zmk-build.patch) in a temporary checkout. It limits host advertising data to BLE HID builds and matches the reset shield’s mock matrix to its single binding. The EA3 halves also use a [Zephyr GPIO patch](scripts/zephyr-pca.patch) so the PCA driver returns input readings through the caller’s pointer. The cached sources stay unchanged.

Run `./scripts/build.sh` from the root of the EA3 or EAair repository. The [build script](scripts/build.py) downloads [pinned dependencies](scripts/deps.json) and builds the left half, right half and dongle in Docker. Keep the key header and firmware images private.

Test mode selection and EAP4 input recovery. Run `./scripts/test.sh` at the Modules repository root without hardware.

## License

[MIT](LICENSE) for original work. Files marked Apache-2.0 in external modules retain [Apache-2.0](LICENSE-APACHE). Preserve [ZMK's MIT notice](ZMK-LICENSE), local notices for [trimode](modules/trimode/LICENSE), [split-aux](modules/split-aux/LICENSE), [RF24](modules/rf24/LICENSE) and [ESB](modules/esb/LICENSE), and file headers. EA3 uses a [C driver](modules/rf24/src/nrf24l01_driver.c) based on Nordic's nRF24L01+ Product Specification v1.0. Update all three roles together. The EAair ESB patch and Nordic source adaptations are subject to [Nordic terms](modules/esb/patches/NORDIC-LICENSE) and limited to Nordic ICs. Build locally; do not distribute linked images without resolving applicable license obligations. Follow [ZMK clean-room rules](CONTRIBUTING.md).

[Contributing](CONTRIBUTING.md) · [Security](SECURITY.md)
