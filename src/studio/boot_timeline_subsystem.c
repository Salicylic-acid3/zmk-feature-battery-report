/*
 * Copyright (c) 2026 Salicylic_acid3
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * Registers keebon__boot as a Studio custom subsystem so the boot timeline
 * setting is listed (settings of an unregistered subsystem are dropped from
 * ListSettings). Like keebon__battery it has no RPC of its own.
 */

#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <zmk/studio/custom.h>

LOG_MODULE_DECLARE(zmk_boot_timeline, CONFIG_ZMK_LOG_LEVEL);

static bool boot_timeline_rpc_handle_request(const zmk_custom_CallRequest *req,
                                             pb_callback_t *res);

static struct zmk_rpc_custom_subsystem_meta boot_timeline_meta = {
    ZMK_RPC_CUSTOM_SUBSYSTEM_UI_URLS(),
    .security = ZMK_STUDIO_RPC_HANDLER_UNSECURED,
};

ZMK_RPC_CUSTOM_SUBSYSTEM(keebon__boot, &boot_timeline_meta, boot_timeline_rpc_handle_request);

static bool boot_timeline_rpc_handle_request(const zmk_custom_CallRequest *req,
                                             pb_callback_t *res) {
    ARG_UNUSED(req);
    ARG_UNUSED(res);
    LOG_WRN("boot timeline has no RPC of its own; use the settings RPC");
    return false;
}
