/*
 * Copyright (c) 2026 Salicylic_acid3
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * When each step of start-up happened, where the app can read it.
 *
 * Waking from deep sleep is a reboot, and on battery a keyboard is not usable
 * until a whole chain has run: the firmware starts, loads its settings,
 * advertises, the host connects, the link is encrypted, and the host turns on
 * the keyboard report's notifications -- until that last step a key press goes
 * nowhere. "It is slow to wake up" says nothing about which link of that chain
 * is slow. This records the uptime at each one, once per boot, so the next
 * time it is slow the answer is a number rather than a guess.
 *
 * Read it after the fact: wake the keyboard on battery, use it, then plug in
 * USB (that does not reboot a keyboard that is awake) and open the app. The
 * value lives in RAM only, published in TEMPORARY mode like the battery
 * report: never written to flash, never an unsaved change.
 */

#include <errno.h>
#include <string.h>

#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>

#if defined(CONFIG_SOC_SERIES_NRF52X)
#include <hal/nrf_power.h>
#endif

#include <cormoran/zmk/custom_settings.h>
#include <keebon/zmk/boot_timeline.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>

LOG_MODULE_REGISTER(zmk_boot_timeline, CONFIG_ZMK_LOG_LEVEL);

#define VALUE_SIZE (1 + 2 * ZMK_BOOT_TIMELINE_FIELD_COUNT)

BUILD_ASSERT(VALUE_SIZE <= CONFIG_ZMK_CUSTOM_SETTINGS_TEMP_SLOT_SIZE,
             "the boot timeline must fit one temporary slot");

#define EMPTY_BYTES ((struct zmk_custom_setting_value){.type = ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES, .size = 0})

ZMK_CUSTOM_SETTING_DEFINE(boot_timeline_setting, ZMK_BOOT_TIMELINE_SUBSYSTEM_ID,
                          ZMK_BOOT_TIMELINE_KEY, ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES, EMPTY_BYTES,
                          ZMK_CUSTOM_SETTING_CONFIDENTIALITY_RPC_PUBLIC,
                          ZMK_CUSTOM_SETTING_PERMISSION_UNSECURE,
                          ZMK_CUSTOM_SETTING_PERMISSION_SECURE, ZMK_CUSTOM_SETTING_NO_CONSTRAINT);

static uint16_t fields[ZMK_BOOT_TIMELINE_FIELD_COUNT] = {
    [0 ... ZMK_BOOT_TIMELINE_FIELD_COUNT - 1] = ZMK_BOOT_TIMELINE_UNSET,
};

static void publish_work_cb(struct k_work *work) {
    struct zmk_custom_setting_value value = {
        .type = ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES,
        .size = VALUE_SIZE,
    };
    value.bytes_value[0] = ZMK_BOOT_TIMELINE_VERSION;
    for (int i = 0; i < ZMK_BOOT_TIMELINE_FIELD_COUNT; i++) {
        sys_put_le16(fields[i], &value.bytes_value[1 + 2 * i]);
    }
    int ret = zmk_custom_setting_write(&boot_timeline_setting, &value,
                                       ZMK_CUSTOM_SETTING_WRITE_MODE_TEMPORARY);
    if (ret < 0) {
        /* Before custom settings is up this fails; the initialized event
         * publishes again. -EBUSY means the temporary pool is full. */
        LOG_DBG("could not publish the boot timeline (%d)", ret);
    }
}

static K_WORK_DEFINE(publish_work, publish_work_cb);

static void mark(enum zmk_boot_timeline_field field) {
    if (fields[field] != ZMK_BOOT_TIMELINE_UNSET) {
        return; /* first time only: this is the boot, not the day */
    }
    int64_t now = k_uptime_get();
    fields[field] = (uint16_t)MIN(now, ZMK_BOOT_TIMELINE_UNSET - 1);
    LOG_INF("boot timeline: field %d at %u ms", field, fields[field]);
    k_work_submit(&publish_work);
}

/* --- why this boot happened ------------------------------------------- */

static int boot_timeline_reset_cause_init(void) {
#if defined(CONFIG_SOC_SERIES_NRF52X)
    uint32_t r = nrf_power_resetreas_get(NRF_POWER);
    /* Pin / watchdog / soft reset / lockup in bits 0..3; wake from System
     * OFF by GPIO, LPCOMP, debug, NFC, VBUS in bits 16..20 -> 4..8. */
    fields[ZMK_BOOT_TIMELINE_RESET_CAUSE] = (uint16_t)((r & 0x0F) | ((r >> 12) & 0x1F0));
#else
    fields[ZMK_BOOT_TIMELINE_RESET_CAUSE] = 0;
#endif
    return 0;
}

/* Early, before anything else gets a chance to clear the register. */
SYS_INIT(boot_timeline_reset_cause_init, PRE_KERNEL_1, 0);

/* --- settings loaded (and, right after, advertising starts) ------------ */

static int boot_timeline_settings_commit(void) {
    mark(ZMK_BOOT_TIMELINE_SETTINGS_LOADED);
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(keebon_boot_timeline, "keebon_bt", NULL, NULL,
                               boot_timeline_settings_commit, NULL);

/* --- which link a connection is ---------------------------------------- */

static bool is_split_link(struct bt_conn *conn) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT_BLE) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    struct bt_conn_info info;
    return bt_conn_get_info(conn, &info) == 0 && info.role == BT_CONN_ROLE_CENTRAL;
#elif IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
    ARG_UNUSED(conn);
    return true; /* a peripheral half only ever talks to its central */
#else
    ARG_UNUSED(conn);
    return false;
#endif
}

/* --- host: has it turned the keyboard report on? ----------------------- */

/*
 * Connected and encrypted is not usable yet: a key press is a notification
 * on the HID keyboard report, and the host has to have that notification
 * enabled (restored from the bond, or written again after it rediscovers the
 * services). Polled because nothing tells us when it happens.
 */
#define SUBSCRIBE_POLL_MS 20
#define SUBSCRIBE_POLL_LIMIT_MS 30000

static struct bt_conn *host_conn;
static const struct bt_gatt_attr *keyboard_report;
static int64_t subscribe_poll_started;

static uint8_t find_first_report(const struct bt_gatt_attr *attr, uint16_t handle,
                                 void *user_data) {
    ARG_UNUSED(handle);
    *(const struct bt_gatt_attr **)user_data = attr;
    return BT_GATT_ITER_STOP;
}

static void subscribe_poll_cb(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(subscribe_poll, subscribe_poll_cb);

static void subscribe_poll_cb(struct k_work *work) {
    ARG_UNUSED(work);
    if (!host_conn) {
        return;
    }
    if (!keyboard_report) {
        bt_gatt_foreach_attr_type(0x0001, 0xffff, BT_UUID_HIDS_REPORT, NULL, 1,
                                  find_first_report, &keyboard_report);
    }
    if (keyboard_report && bt_gatt_is_subscribed(host_conn, keyboard_report, BT_GATT_CCC_NOTIFY)) {
        mark(ZMK_BOOT_TIMELINE_HOST_SUBSCRIBED);
    } else if (k_uptime_get() - subscribe_poll_started < SUBSCRIBE_POLL_LIMIT_MS) {
        k_work_reschedule(&subscribe_poll, K_MSEC(SUBSCRIBE_POLL_MS));
        return;
    }
    bt_conn_unref(host_conn);
    host_conn = NULL;
}

static void boot_timeline_connected(struct bt_conn *conn, uint8_t err) {
    if (err) {
        return;
    }
    if (is_split_link(conn)) {
        mark(ZMK_BOOT_TIMELINE_SPLIT_CONNECTED);
        return;
    }
    mark(ZMK_BOOT_TIMELINE_HOST_CONNECTED);
    if (fields[ZMK_BOOT_TIMELINE_HOST_SUBSCRIBED] == ZMK_BOOT_TIMELINE_UNSET && !host_conn) {
        host_conn = bt_conn_ref(conn);
        subscribe_poll_started = k_uptime_get();
        k_work_reschedule(&subscribe_poll, K_NO_WAIT);
    }
}

static void boot_timeline_disconnected(struct bt_conn *conn, uint8_t reason) {
    ARG_UNUSED(reason);
    if (host_conn == conn) {
        k_work_cancel_delayable(&subscribe_poll);
        bt_conn_unref(host_conn);
        host_conn = NULL;
    }
}

static void boot_timeline_security_changed(struct bt_conn *conn, bt_security_t level,
                                           enum bt_security_err err) {
    if (err || level < BT_SECURITY_L2) {
        return;
    }
    mark(is_split_link(conn) ? ZMK_BOOT_TIMELINE_SPLIT_ENCRYPTED
                             : ZMK_BOOT_TIMELINE_HOST_ENCRYPTED);
}

BT_CONN_CB_DEFINE(boot_timeline_conn_callbacks) = {
    .connected = boot_timeline_connected,
    .disconnected = boot_timeline_disconnected,
    .security_changed = boot_timeline_security_changed,
};

/* --- the first key, and publishing once custom settings is up ---------- */

static int boot_timeline_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *pos = as_zmk_position_state_changed(eh);
    if (pos && pos->state) {
        mark(ZMK_BOOT_TIMELINE_FIRST_KEY);
        return ZMK_EV_EVENT_BUBBLE;
    }
    if (as_zmk_custom_settings_initialized(eh)) {
        k_work_submit(&publish_work);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(zmk_boot_timeline, boot_timeline_listener);
ZMK_SUBSCRIPTION(zmk_boot_timeline, zmk_position_state_changed);
ZMK_SUBSCRIPTION(zmk_boot_timeline, zmk_custom_settings_initialized);
