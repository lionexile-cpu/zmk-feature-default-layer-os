/*
 * Copyright (c) 2026 bakajaan
 *
 * SPDX-License-Identifier: MIT
 *
 * Per-endpoint / per-OS default layers.
 *
 * Values use the sentinel encoding DYA Studio speaks:
 *   >= 0  a keymap layer index
 *   -1    unset: fall back to the keymap's own default layer
 *   -2    (endpoint values only) resolve through the per-OS mapping
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define ZMK_DEFAULT_LAYER_VALUE_UNSET (-1)
#define ZMK_DEFAULT_LAYER_VALUE_FROM_OS (-2)

/* enum zmk_os from zmk-feature-os-detection has 6 values (0 = unknown). */
#define ZMK_DEFAULT_LAYER_OS_COUNT 6

/** Number of endpoints this build tracks (USB + BLE profiles). */
uint8_t zmk_default_layer_endpoint_count(void);

/** Stored value for one endpoint, or ZMK_DEFAULT_LAYER_VALUE_UNSET. */
int8_t zmk_default_layer_endpoint_value(uint8_t endpoint_index);

/** Stored value for one OS, or ZMK_DEFAULT_LAYER_VALUE_UNSET. */
int8_t zmk_default_layer_os_value(uint8_t os);

/** Set and persist one endpoint value, then re-apply. */
int zmk_default_layer_set_endpoint_value(uint8_t endpoint_index, int8_t value);

/** Set and persist one OS value, then re-apply. */
int zmk_default_layer_set_os_value(uint8_t os, int8_t value);

/** Layer index currently resolved for the active endpoint, or -1 when unset. */
int zmk_default_layer_resolved(void);

/** Re-apply the resolved layer for the active endpoint. */
int zmk_default_layer_apply(const char *reason);

/** Detected OS (enum zmk_os), 0 when OS detection is not built in. */
uint8_t zmk_default_layer_current_os(void);

/** True when the per-OS mapping is usable in this build. */
bool zmk_default_layer_os_detection_available(void);
