/*
 * Copyright (c) 2026 Salicylic_acid3
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#define ZMK_BOOT_TIMELINE_SUBSYSTEM_ID "keebon__boot"
#define ZMK_BOOT_TIMELINE_KEY "timeline"

/*
 * The published value (BYTES): a version byte, then little-endian uint16
 * fields in this order. Times are milliseconds of uptime (0 = the start of
 * this firmware, after the bootloader); 0xFFFF = has not happened yet.
 */
#define ZMK_BOOT_TIMELINE_VERSION 1
#define ZMK_BOOT_TIMELINE_UNSET 0xFFFF

enum zmk_boot_timeline_field {
    /* Why the chip started, from RESETREAS (nRF52): bits 0..3 = reset pin,
     * watchdog, soft reset, lockup; bit 4 = woke from System OFF by a GPIO
     * (a key), bit 8 = woke from System OFF by USB power. 0 = unknown. */
    ZMK_BOOT_TIMELINE_RESET_CAUSE = 0,
    ZMK_BOOT_TIMELINE_SETTINGS_LOADED,
    ZMK_BOOT_TIMELINE_HOST_CONNECTED,
    ZMK_BOOT_TIMELINE_HOST_ENCRYPTED,
    ZMK_BOOT_TIMELINE_HOST_SUBSCRIBED,
    ZMK_BOOT_TIMELINE_FIRST_KEY,
    ZMK_BOOT_TIMELINE_SPLIT_CONNECTED,
    ZMK_BOOT_TIMELINE_SPLIT_ENCRYPTED,
    ZMK_BOOT_TIMELINE_FIELD_COUNT,
};
