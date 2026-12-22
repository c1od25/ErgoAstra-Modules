/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/usb/class/usb_hid.h>
#include <ea_update.h>
#include <ea_update_product.h>

#if defined(CONFIG_SOC_ESP32S3)
#include <soc/rtc_cntl_reg.h>
#include <zephyr/sys/sys_io.h>
#else
#include <hal/nrf_power.h>
#include <dt-bindings/zmk/reset.h>
#endif

BUILD_ASSERT(CONFIG_USB_HID_DEVICE_COUNT == 2);
BUILD_ASSERT(CONFIG_USB_REQUEST_BUFFER_SIZE >= 64);
BUILD_ASSERT(CONFIG_ZMK_USB_INIT_PRIORITY > 94);

/* Report ID 1, vendor page FF31 / usage 74. No interrupt traffic. */
static const uint8_t descriptor[] = {
    0x06, 0x31, 0xff, 0x09, 0x74, 0xa1, 0x01, 0x85, 0x01,
    0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x3f,
    0x09, 0x75, 0xb1, 0x02,
    0xc0,
};


struct report {
    uint8_t id, state, uid[8], challenge[8];
    char identity[46];
};

BUILD_ASSERT(sizeof(struct report) == 64);
#define EA_IDENTITY "EAU1:" EA_TARGET ":" EA_BOARD ":" EA_LINEAGE ":" EA_VERSION ":" EA_BUILD_ID
BUILD_ASSERT(sizeof(EA_IDENTITY) <= sizeof(((struct report *)0)->identity));
static struct report reply = {.id = 1, .identity = EA_IDENTITY};
static int64_t expires;
static atomic_t pending;

static void reboot_uf2(struct k_work *work) {
    ARG_UNUSED(work);
#if defined(CONFIG_SOC_ESP32S3)
    /* TinyUF2 0.35.0: ESP-IDF reset hint in RTC STORE6. */
    const uint32_t hint = 0x11f2;
    sys_write32(BIT(31) | (hint << 16) | hint, RTC_CNTL_STORE6_REG);
#else
    nrf_power_gpregret_set(NRF_POWER, 0, RST_UF2);
#endif
    sys_reboot(SYS_REBOOT_WARM);
}

static K_WORK_DELAYABLE_DEFINE(reboot_work, reboot_uf2);

int ea_update_schedule(void) {
    if (!atomic_cas(&pending, 0, 1)) {
        return -EBUSY;
    }
    if (k_work_schedule(&reboot_work, K_MSEC(1200)) < 0) {
        atomic_clear(&pending);
        return -EIO;
    }
    return 0;
}

static int read_report(const struct device *dev, struct usb_setup_packet *setup,
                       int32_t *len, uint8_t **data) {
    ARG_UNUSED(dev);
    if (setup->wValue != 0x0301 || setup->wLength != sizeof(reply)) {
        return -ENOTSUP;
    }
    if (!reply.state) {
        sys_rand_get(reply.challenge, sizeof(reply.challenge));
        expires = k_uptime_get() + 15000;
    }
    *data = (uint8_t *)&reply;
    *len = sizeof(reply);
    return 0;
}

static int write_report(const struct device *dev, struct usb_setup_packet *setup,
                        int32_t *len, uint8_t **data) {
    ARG_UNUSED(dev);
    if (setup->wValue != 0x0301 || *len != sizeof(reply) || !expires ||
        k_uptime_get() >= expires || reply.state || (*data)[0] != 1 ||
        (*data)[1] != 0xa5 ||
        memcmp(*data + 2, (uint8_t *)&reply + 2, sizeof(reply) - 2)) {
        return -EINVAL;
    }
    expires = 0;
    int rc = ea_update_schedule();
    if (!rc) {
        reply.state = 1;
    }
    return rc;
}

static const struct hid_ops ops = {.get_report = read_report, .set_report = write_report};

static int init_update(void) {
    const struct device *hid = device_get_binding("HID_1");
    if (!hid || hwinfo_get_device_id(reply.uid, sizeof(reply.uid)) !=
                    (IS_ENABLED(CONFIG_SOC_ESP32S3) ? 6 : 8)) {
        return -ENODEV;
    }
    usb_hid_register_device(hid, descriptor, sizeof(descriptor), &ops);
    return usb_hid_init(hid);
}

SYS_INIT(init_update, APPLICATION, 94);
