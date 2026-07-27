/*
 * Copyright (c) 2026 bakajaan
 *
 * SPDX-License-Identifier: MIT
 *
 * Default layers - custom Studio RPC handler (cormoran__default_layer).
 *
 * Every request is answered in the RPC response itself, on the Studio RPC
 * thread. Nothing is pushed as a notification: the BLE transport moves at most
 * 27 bytes per indicate and drains the rest on the system work queue, so a
 * larger notification raised from that queue deadlocks the firmware.
 */

#include <stdio.h>
#include <string.h>

#include <pb_decode.h>
#include <pb_encode.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/endpoints.h>
#include <zmk/keymap.h>
#include <zmk/studio/custom.h>

#include <cormoran/default_layer/default_layer.h>
#include <cormoran/default_layer/default_layer.pb.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

static struct zmk_rpc_custom_subsystem_meta default_layer_meta = {
    ZMK_RPC_CUSTOM_SUBSYSTEM_UI_URLS("http://localhost:5173"),
    .security = ZMK_STUDIO_RPC_HANDLER_UNSECURED,
};

static bool default_layer_rpc_handle_request(const zmk_custom_CallRequest *raw_request,
                                             pb_callback_t *encode_response);

ZMK_RPC_CUSTOM_SUBSYSTEM(cormoran__default_layer, &default_layer_meta,
                         default_layer_rpc_handle_request);

ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(cormoran__default_layer,
                                         cormoran_default_layer_Response);

static void add_endpoint(cormoran_default_layer_StateResponse *state,
                         struct zmk_endpoint_instance endpoint, bool is_usb,
                         uint8_t ble_profile_index) {
    if (state->endpoints_count >= ARRAY_SIZE(state->endpoints)) {
        return;
    }

    uint8_t index = zmk_endpoint_instance_to_index(endpoint);

    state->endpoints[state->endpoints_count].index = index;
    state->endpoints[state->endpoints_count].is_usb = is_usb;
    state->endpoints[state->endpoints_count].ble_profile_index = ble_profile_index;
    state->endpoints[state->endpoints_count].value = zmk_default_layer_endpoint_value(index);
    state->endpoints_count++;
}

static void build_state(cormoran_default_layer_StateResponse *state) {
    *state = (cormoran_default_layer_StateResponse)cormoran_default_layer_StateResponse_init_zero;

#if IS_ENABLED(CONFIG_ZMK_USB)
    {
        struct zmk_endpoint_instance usb = {.transport = ZMK_TRANSPORT_USB};
        add_endpoint(state, usb, true, 0);
    }
#endif

#if IS_ENABLED(CONFIG_ZMK_BLE)
    for (uint8_t profile = 0; profile < CONFIG_ZMK_BLE_PROFILE_COUNT; profile++) {
        struct zmk_endpoint_instance ble = {
            .transport = ZMK_TRANSPORT_BLE,
            .ble = {.profile_index = profile},
        };
        add_endpoint(state, ble, false, profile);
    }
#endif

    /* OS 0 is "unknown" and is never configurable, so the mapping starts at 1. */
    for (uint8_t os = 1; os < ZMK_DEFAULT_LAYER_OS_COUNT; os++) {
        if (state->os_layers_count >= ARRAY_SIZE(state->os_layers)) {
            break;
        }
        state->os_layers[state->os_layers_count].os = os;
        state->os_layers[state->os_layers_count].value = zmk_default_layer_os_value(os);
        state->os_layers_count++;
    }

    state->active_endpoint_index = zmk_endpoint_instance_to_index(zmk_endpoint_get_selected());
    state->current_os = zmk_default_layer_current_os();
    state->resolved_layer = zmk_default_layer_resolved();
    state->layer_count = ZMK_KEYMAP_LAYERS_LEN;
    state->os_detection_available = zmk_default_layer_os_detection_available();
}

static void reply_with_state(cormoran_default_layer_Response *resp) {
    resp->which_response_type = cormoran_default_layer_Response_state_tag;
    build_state(&resp->response_type.state);
}

static void reply_with_error(cormoran_default_layer_Response *resp, const char *message) {
    cormoran_default_layer_ErrorResponse err = cormoran_default_layer_ErrorResponse_init_zero;
    snprintf(err.message, sizeof(err.message), "%s", message);
    resp->which_response_type = cormoran_default_layer_Response_error_tag;
    resp->response_type.error = err;
}

static bool value_fits_int8(int32_t value) { return value >= -128 && value <= 127; }

static bool default_layer_rpc_handle_request(const zmk_custom_CallRequest *raw_request,
                                             pb_callback_t *encode_response) {
    cormoran_default_layer_Response *resp =
        ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(cormoran__default_layer, encode_response);

    cormoran_default_layer_Request req = cormoran_default_layer_Request_init_zero;

    pb_istream_t req_stream =
        pb_istream_from_buffer(raw_request->payload.bytes, raw_request->payload.size);
    if (!pb_decode(&req_stream, cormoran_default_layer_Request_fields, &req)) {
        LOG_WRN("Failed to decode default layer request: %s", PB_GET_ERROR(&req_stream));
        reply_with_error(resp, "Failed to decode request");
        return true;
    }

    switch (req.which_request_type) {
    case cormoran_default_layer_Request_get_state_tag:
        reply_with_state(resp);
        break;

    case cormoran_default_layer_Request_set_endpoint_layer_tag: {
        const cormoran_default_layer_SetEndpointLayerRequest *request =
            &req.request_type.set_endpoint_layer;

        if (!value_fits_int8(request->value) || request->endpoint_index > UINT8_MAX) {
            reply_with_error(resp, "Invalid endpoint value");
            break;
        }

        int rc = zmk_default_layer_set_endpoint_value((uint8_t)request->endpoint_index,
                                                      (int8_t)request->value);
        if (rc < 0) {
            reply_with_error(resp, "Failed to set endpoint layer");
            break;
        }

        reply_with_state(resp);
        break;
    }

    case cormoran_default_layer_Request_set_os_layer_tag: {
        const cormoran_default_layer_SetOsLayerRequest *request = &req.request_type.set_os_layer;

        if (!value_fits_int8(request->value) || request->os > UINT8_MAX) {
            reply_with_error(resp, "Invalid OS value");
            break;
        }

        if (!zmk_default_layer_os_detection_available()) {
            reply_with_error(resp, "OS detection is not enabled");
            break;
        }

        int rc = zmk_default_layer_set_os_value((uint8_t)request->os, (int8_t)request->value);
        if (rc < 0) {
            reply_with_error(resp, "Failed to set OS layer");
            break;
        }

        reply_with_state(resp);
        break;
    }

    default:
        LOG_WRN("Unsupported default layer request type: %d", req.which_request_type);
        reply_with_error(resp, "Unsupported request");
        break;
    }

    return true;
}
