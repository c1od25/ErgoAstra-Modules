"""Adapt the pinned Nordic ESB sources to the nrfx API in ZMK's Zephyr 4.1."""

import re
import sys
from pathlib import Path


def adapt_ppi(path):
    text = path.read_text()
    text, allocations = re.subn(
        r"nrfx_gppi_(channel|group_channel)_alloc\(0\)",
        lambda match: ("esb_gppi_channel_alloc()" if match[1] == "channel"
                       else "esb_gppi_group_alloc()"),
        text,
    )
    text, releases = re.subn(
        r"nrfx_gppi_(channel|group_channel)_free\(0, \(uint8_t\)(\w+)\)",
        lambda match: (f"nrfx_gppi_channel_free((uint8_t){match[2]})" if match[1] == "channel"
                       else f"nrfx_gppi_group_free((nrfx_gppi_channel_group_t){match[2]})"),
        text,
    )
    if (allocations, releases) != (8, 8):
        raise ValueError("Nordic ESB PPI source has changed")
    helpers = """
static int esb_gppi_channel_alloc(void)
{
    uint8_t channel;
    return nrfx_gppi_channel_alloc(&channel) == NRFX_SUCCESS ? channel : -ENOMEM;
}

static int esb_gppi_group_alloc(void)
{
    nrfx_gppi_channel_group_t group;
    return nrfx_gppi_group_alloc(&group) == NRFX_SUCCESS ? group : -ENOMEM;
}
"""
    include = '#include "esb_ppi_api.h"\n'
    path.write_text(text.replace(include, include + helpers, 1))


if __name__ == "__main__":
    sdk = Path(sys.argv[1])
    esb_dir = sdk / "subsys/esb"
    hci = sdk / "subsys/bluetooth/hci_vs_sdc.c"
    text = hci.read_text()
    if text.count("bt_hci_cmd_alloc(K_FOREVER)") != 2:
        raise ValueError("Nordic HCI command allocation has changed")
    hci.write_text(text.replace("bt_hci_cmd_alloc(K_FOREVER)", "bt_hci_cmd_create(opcode, params_size)"))
    adapt_ppi(esb_dir / "esb_ppi.c")
    source = esb_dir / "esb.c"
    text = source.read_text()
    timer = "NRFX_TIMER_INSTANCE(ESB_NRFX_TIMER_INSTANCE_REG)"
    if text.count(timer) != 1:
        raise ValueError("Nordic ESB timer declaration has changed")
    text = text.replace(timer, "NRFX_TIMER_INSTANCE(CONFIG_ESB_SYS_TIMER_INSTANCE)")
    text = text.replace("NRFX_INSTANCE_IRQ_HANDLER_DEFINE(timer, ESB_TIMER_INSTANCE_NO, &esb_timer);\n",
                        "")
    text = text.replace("ISR_DIRECT_DECLARE(ESB_SYS_TIMER_IRQHandler)\n{",
                        "ISR_DIRECT_DECLARE(esb_timer_direct_irq_handler)\n{\n"
                        "\tESB_TIMER_IRQ_HANDLER();")
    text = text.replace("ESB_TIMER_IRQ_HANDLER, 0);", "esb_timer_direct_irq_handler, 0);")
    text = text.replace(".bit_width = NRF_TIMER_BIT_WIDTH_16,\n",
                        ".bit_width = NRF_TIMER_BIT_WIDTH_16,\n"
                        "\t\t.interrupt_priority = CONFIG_ESB_EVENT_IRQ_PRIORITY,\n")
    text = text.replace("err = nrfx_timer_init(&esb_timer, &config, esb_timer_handler);\n\tif (err)",
                        "err = nrfx_timer_init(&esb_timer, &config, esb_timer_handler);\n"
                        "\tif (err != NRFX_SUCCESS)")
    # The older MPSL uses the same nRF52 TIMER0 without exporting this alias.
    source.write_text(text.replace("== MPSL_TIMER0", "== NRF_TIMER0"))
    for source in (esb_dir / "esb.c", esb_dir / "esb_workarounds.c", esb_dir / "esb_workarounds.h"):
        text = source.read_text()
        text = re.sub(r"NRF_ERRATA_STATIC_CHECK\(52, (\d+)\)",
                      r"NRF52_ERRATA_\1_ENABLE_WORKAROUND", text)
        text = re.sub(r"NRF_ERRATA_DYNAMIC_CHECK\(52, (\d+)\)",
                      r"(NRF52_ERRATA_\1_ENABLE_WORKAROUND && nrf52_errata_\1())", text)
        text = re.sub(r"NRF_ERRATA_(?:STATIC|DYNAMIC)_CHECK\(54[HL], \d+\)", "0", text)
        if source.name == "esb_workarounds.c":
            text = text.replace("#include <zephyr/kernel.h>",
                                "#include <zephyr/kernel.h>\n#include <nrfx.h>\n"
                                "#include <nrf52_erratas.h>", 1)
        if source.name == "esb.c":
            text = text.replace("#include <nrfx.h>", "#include <nrfx.h>\n#include <nrf52_erratas.h>", 1)
        if source.name == "esb_workarounds.h":
            text = "#include <nrf52_erratas.h>\n" + text
        source.write_text(text)
