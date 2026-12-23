# ErgoAstra-Modules contributor instructions

Read [CONTRIBUTING.md](CONTRIBUTING.md) first. Start a focused branch from `main`, inspect existing changes and preserve unrelated work.

Check both products for shared changes. Keep hardware access in `modules/rf24` or `modules/esb`. Keep host stubs off production include paths. Use a C11 compiler (`cc`) and `mktemp`. For firmware builds, use the product `./scripts/build.sh` and verify the pins in `config/west.yml`. Follow [ZMK clean-room rules](https://zmk.dev/docs/development/contributing/clean-room); do not consult GPL implementations.

Run `./scripts/test.sh` from the repository root. Test mode selection and EAP4 input recovery. Use synthetic data only. Do not include credentials, device identifiers, logs, firmware images or internal tools. Do not flash or publish as part of testing.

Review the diff for attribution and license changes. Update English and Chinese instructions together. Report AI assistance, human review, commands, results and unverified behavior.

[Host tests](https://github.com/c1od25/ErgoAstra/blob/main/doc/TESTING.md) · [Architecture and dependencies](https://github.com/c1od25/ErgoAstra/blob/main/doc/ARCHITECTURE.md) · [AI-assisted development](https://github.com/c1od25/ErgoAstra/blob/main/doc/AI_DEVELOPMENT.md)
