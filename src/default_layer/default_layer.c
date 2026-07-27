/*
 * Copyright (c) 2024 The ZMK Contributors
 * Copyright (c) 2026 bakajaan
 *
 * SPDX-License-Identifier: MIT
 *
 * Per-endpoint / per-OS default layers.
 *
 * Derived from cormoran/zmk-feature-default-layer, which stores one layer per
 * endpoint. Two things are added here:
 *
 *   1. values are signed and carry sentinels (-1 unset, -2 "ask the per-OS
 *      mapping"), so an endpoint can follow the detected host OS instead of
 *      being pinned to one layer;
 *   2. the state lives behind a small public API so the Studio RPC handler in
 *      src/studio/ can read and change it.
 */

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#if IS_ENABLED(CONFIG_SETTINGS)
#include <zephyr/settings/settings.h>
#endif

#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/keymap.h>

#include <cormoran/default_layer/default_layer.h>

#if IS_ENABLED(CONFIG_ZMK_DEFAULT_LAYER_OS_MAPPING)
#include <cormoran/os-detection/os_detection.h>
#endif

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct default_layer_settings_t {
    int8_t endpoint_values[ZMK_ENDPOINT_COUNT];
    int8_t os_values[ZMK_DEFAULT_LAYER_OS_COUNT];
};

static struct default_layer_settings_t default_layers = {
    .endpoint_values = {[0 ... ZMK_ENDPOINT_COUNT - 1] = ZMK_DEFAULT_LAYER_VALUE_UNSET},
    .os_values = {[0 ... ZMK_DEFAULT_LAYER_OS_COUNT - 1] = ZMK_DEFAULT_LAYER_VALUE_UNSET},
};

#if IS_ENABLED(CONFIG_SETTINGS)
static struct k_work_delayable df_layers_save_work;
#endif

uint8_t zmk_default_layer_endpoint_count(void) { return ZMK_ENDPOINT_COUNT; }

int8_t zmk_default_layer_endpoint_value(uint8_t endpoint_index) {
    if (endpoint_index >= ZMK_ENDPOINT_COUNT) {
        return ZMK_DEFAULT_LAYER_VALUE_UNSET;
    }
    return default_layers.endpoint_values[endpoint_index];
}

int8_t zmk_default_layer_os_value(uint8_t os) {
    if (os >= ZMK_DEFAULT_LAYER_OS_COUNT) {
        return ZMK_DEFAULT_LAYER_VALUE_UNSET;
    }
    return default_layers.os_values[os];
}

uint8_t zmk_default_layer_current_os(void) {
#if IS_ENABLED(CONFIG_ZMK_DEFAULT_LAYER_OS_MAPPING)
    return (uint8_t)zmk_os_detection_current();
#else
    return 0;
#endif
}

bool zmk_default_layer_os_detection_available(void) {
    return IS_ENABLED(CONFIG_ZMK_DEFAULT_LAYER_OS_MAPPING);
}

static bool value_is_layer(int8_t value) {
    return value >= CONFIG_ZMK_DEFAULT_LAYER_MIN_INDEX &&
           value <= CONFIG_ZMK_DEFAULT_LAYER_MAX_INDEX;
}

/*
 * Turn the stored value of one endpoint into a concrete layer index, or -1 when
 * nothing is configured (in which case the keymap's own default layer wins).
 */
static int resolve_layer(uint8_t endpoint_index) {
    int8_t value = zmk_default_layer_endpoint_value(endpoint_index);

    if (value == ZMK_DEFAULT_LAYER_VALUE_FROM_OS) {
#if IS_ENABLED(CONFIG_ZMK_DEFAULT_LAYER_OS_MAPPING)
        uint8_t os = zmk_default_layer_current_os();
        value = zmk_default_layer_os_value(os);
#else
        value = ZMK_DEFAULT_LAYER_VALUE_UNSET;
#endif
    }

    return value_is_layer(value) ? value : -1;
}

int zmk_default_layer_resolved(void) {
    return resolve_layer(zmk_endpoint_instance_to_index(zmk_endpoint_get_selected()));
}

int zmk_default_layer_apply(const char *reason) {
    struct zmk_endpoint_instance endpoint = zmk_endpoint_get_selected();
    uint8_t endpoint_index = zmk_endpoint_instance_to_index(endpoint);
    int target = resolve_layer(endpoint_index);
    zmk_keymap_layer_id_t global_default_layer_index = zmk_keymap_layer_default();
    char endpoint_str[ZMK_ENDPOINT_STR_LEN];

    zmk_endpoint_instance_to_str(endpoint, endpoint_str, sizeof(endpoint_str));

    LOG_INF("default-layer apply reason=%s endpoint=%s index=%d target=%d os=%d global=%d", reason,
            endpoint_str, endpoint_index, target, (int)zmk_default_layer_current_os(),
            global_default_layer_index);

    /* Deactivate every managed layer except the target and the immutable
     * keymap default, so switching endpoints never leaves the previous
     * endpoint's layer stuck on. */
    for (int i = CONFIG_ZMK_DEFAULT_LAYER_MIN_INDEX; i <= CONFIG_ZMK_DEFAULT_LAYER_MAX_INDEX; i++) {
        if (i != target && i != global_default_layer_index) {
            int rc = zmk_keymap_layer_deactivate(zmk_keymap_layer_index_to_id(i), true);
            if (rc != 0) {
                LOG_WRN("default-layer deactivate-failed index=%d layer=%d rc=%d", endpoint_index, i,
                        rc);
            }
        }
    }

    if (target >= 0 && target != global_default_layer_index) {
        int rc = zmk_keymap_layer_activate(zmk_keymap_layer_index_to_id(target), true);
        if (rc < 0) {
            LOG_WRN("default-layer apply-failed index=%d layer=%d rc=%d", endpoint_index, target,
                    rc);
            return rc;
        }
    }

    return 0;
}

#if IS_ENABLED(CONFIG_SETTINGS)

static void zmk_default_layers_save_state_work(struct k_work *_work) {
    ARG_UNUSED(_work);

    int ret = settings_save_one("default_layer/settings", &default_layers, sizeof(default_layers));
    if (ret == -ENOENT) {
        LOG_INF("default-layer save-skipped reason=no-backend");
    } else if (ret < 0) {
        LOG_ERR("default-layer save-failed rc=%d", ret);
    } else {
        LOG_INF("default-layer saved bytes=%d", (int)sizeof(default_layers));
    }
}

static int default_layer_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    const char *next;
    int rc;

    if (!settings_name_steq(name, "settings", &next) || next) {
        return -ENOENT;
    }

    if (len == sizeof(default_layers)) {
        rc = read_cb(cb_arg, &default_layers, sizeof(default_layers));
        if (rc < 0) {
            return rc;
        }
        LOG_INF("default-layer load bytes=%d", (int)len);
        return 0;
    }

    /* Records written by cormoran/zmk-feature-default-layer: one unsigned byte
     * per endpoint, no per-OS mapping. Migrate instead of discarding. */
    if (len == ZMK_ENDPOINT_COUNT) {
        uint8_t legacy[ZMK_ENDPOINT_COUNT];

        rc = read_cb(cb_arg, legacy, sizeof(legacy));
        if (rc < 0) {
            return rc;
        }

        for (int i = 0; i < ZMK_ENDPOINT_COUNT; i++) {
            int8_t value = (int8_t)legacy[i];
            default_layers.endpoint_values[i] =
                value_is_layer(value) ? value : ZMK_DEFAULT_LAYER_VALUE_UNSET;
        }

        LOG_INF("default-layer migrated legacy record bytes=%d", (int)len);
        return 0;
    }

    LOG_WRN("default-layer unexpected record size %d, ignoring", (int)len);
    return -EINVAL;
}

struct settings_handler default_layer_conf = {
    .name = "default_layer",
    .h_set = default_layer_set,
};

#endif

static int default_layer_schedule_save(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    int ret = k_work_reschedule(&df_layers_save_work, K_MSEC(CONFIG_ZMK_SETTINGS_SAVE_DEBOUNCE));
    return MIN(0, ret);
#else
    return 0;
#endif
}

static bool value_is_valid(int8_t value, bool allow_from_os) {
    if (value == ZMK_DEFAULT_LAYER_VALUE_UNSET) {
        return true;
    }
    if (value == ZMK_DEFAULT_LAYER_VALUE_FROM_OS) {
        return allow_from_os;
    }
    return value_is_layer(value) && value < ZMK_KEYMAP_LAYERS_LEN;
}

int zmk_default_layer_set_endpoint_value(uint8_t endpoint_index, int8_t value) {
    if (endpoint_index >= ZMK_ENDPOINT_COUNT) {
        return -EINVAL;
    }
    if (!value_is_valid(value, true)) {
        return -EINVAL;
    }

    LOG_INF("default-layer set-endpoint index=%d from=%d to=%d", endpoint_index,
            default_layers.endpoint_values[endpoint_index], value);

    default_layers.endpoint_values[endpoint_index] = value;

    int ret = zmk_default_layer_apply("endpoint-update");
    if (ret < 0) {
        return ret;
    }

    return default_layer_schedule_save();
}

int zmk_default_layer_set_os_value(uint8_t os, int8_t value) {
    if (os == 0 || os >= ZMK_DEFAULT_LAYER_OS_COUNT) {
        return -EINVAL;
    }
    if (!value_is_valid(value, false)) {
        return -EINVAL;
    }

    LOG_INF("default-layer set-os os=%d from=%d to=%d", os, default_layers.os_values[os], value);

    default_layers.os_values[os] = value;

    int ret = zmk_default_layer_apply("os-update");
    if (ret < 0) {
        return ret;
    }

    return default_layer_schedule_save();
}

static int default_layer_init(void) {
#if IS_ENABLED(CONFIG_SETTINGS)
    int ret = settings_subsys_init();
    if (ret) {
        LOG_ERR("default-layer settings-init-failed rc=%d", ret);
        return ret;
    }

    ret = settings_register(&default_layer_conf);
    if (ret) {
        LOG_ERR("default-layer settings-register-failed rc=%d", ret);
        return ret;
    }

    k_work_init_delayable(&df_layers_save_work, zmk_default_layers_save_state_work);

    ret = settings_load_subtree("default_layer");
    if (ret) {
        LOG_ERR("default-layer settings-load-failed rc=%d", ret);
        return ret;
    }
#endif

    /* NOTE: endpoints are not initialized yet, so zmk_endpoint_get_selected()
     * may not be final here. The endpoint_changed listener re-applies. */
    return zmk_default_layer_apply("init");
}

SYS_INIT(default_layer_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

static int default_layer_event_cb(const zmk_event_t *eh) {
    struct zmk_endpoint_changed *endpoint_event = as_zmk_endpoint_changed(eh);
    if (endpoint_event) {
        int ret = zmk_default_layer_apply("endpoint-change");
        if (ret < 0) {
            LOG_WRN("default-layer endpoint-change-apply-failed rc=%d", ret);
        }
        return ZMK_EV_EVENT_BUBBLE;
    }

#if IS_ENABLED(CONFIG_ZMK_DEFAULT_LAYER_OS_MAPPING)
    struct zmk_os_changed *os_event = as_zmk_os_changed(eh);
    if (os_event) {
        int ret = zmk_default_layer_apply("os-change");
        if (ret < 0) {
            LOG_WRN("default-layer os-change-apply-failed rc=%d", ret);
        }
        return ZMK_EV_EVENT_BUBBLE;
    }
#endif

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(default_layer, default_layer_event_cb);
ZMK_SUBSCRIPTION(default_layer, zmk_endpoint_changed);
#if IS_ENABLED(CONFIG_ZMK_DEFAULT_LAYER_OS_MAPPING)
ZMK_SUBSCRIPTION(default_layer, zmk_os_changed);
#endif
