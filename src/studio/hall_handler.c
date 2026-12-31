// SPDX-License-Identifier: MIT
#include <string.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <zephyr/kernel.h>
#include <zmk/studio/custom.h>
#include <zmk/studio/core.h>
#include <cormoran/hall/hall.pb.h>
#include <cormoran/hall/core.h>
#include <cormoran/hall/diagnostics.h>

BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE >= 128);
BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_RX_BUF_SIZE >= 128);
BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_REQUEST_PAYLOAD_MAX_BYTES >=
             cormoran_hall_Request_size);

static struct zmk_rpc_custom_subsystem_meta meta = {
    .security = ZMK_STUDIO_RPC_HANDLER_SECURED,
};

ZMK_RPC_CUSTOM_SUBSYSTEM(cormoran__hall, &meta, handle);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(cormoran__hall, cormoran_hall_Response);

static int dispatch(const cormoran_hall_Request *req, cormoran_hall_Response *reply) {
    uint32_t key;
    int rc = 0;
    cormoran_hall_Thresholds *out;
    switch (req->which_request_type) {
    case cormoran_hall_Request_get_tag:
        key = req->request_type.get.key;
        if (key > 2 * HALL_KEYS) {
            return -EINVAL;
        }
        reply->which_response_type = cormoran_hall_Response_get_tag;
        reply->response_type.get.has_thresholds = true;
        out = &reply->response_type.get.thresholds;
        break;
    case cormoran_hall_Request_set_tag: {
        const cormoran_hall_SetRequest *set = &req->request_type.set;
        key = set->key;
        struct hall_setting s = {.primary = set->primary, .polarity = set->polarity};
        if (set->has_extra) {
            if (!set->extra.threshold)
                return -EINVAL;
            s.extra = set->extra.threshold;
            s.behavior_id = set->extra.behavior_id;
            s.param1 = set->extra.param1;
            s.param2 = set->extra.param2;
        }
        rc = hall_set(key, s);
        reply->which_response_type = cormoran_hall_Response_set_tag;
        reply->response_type.set.has_thresholds = true;
        out = &reply->response_type.set.thresholds;
        break;
    }
    case cormoran_hall_Request_clear_tag:
        key = req->request_type.clear.key;
        rc = hall_set(key, (struct hall_setting){0});
        reply->which_response_type = cormoran_hall_Response_clear_tag;
        reply->response_type.clear.has_thresholds = true;
        out = &reply->response_type.clear.thresholds;
        break;
    case cormoran_hall_Request_stream_tag: {
        const cormoran_hall_StreamRequest *stream = &req->request_type.stream;
        if (stream->floor > 100) {
            return -EINVAL;
        }
        hall_stream(stream->enabled, stream->floor);
        reply->which_response_type = cormoran_hall_Response_stream_tag;
        reply->response_type.stream.enabled = stream->enabled;
        reply->response_type.stream.floor = stream->floor;
        return 0;
    }
    case cormoran_hall_Request_diagnostics_tag:
        reply->which_response_type = cormoran_hall_Response_diagnostics_tag;
        return hall_command(req->request_type.diagnostics.positions_only ? POSITIONS : WATCH, 0,
                            req->request_type.diagnostics.enabled);
    case cormoran_hall_Request_start_calibration_tag:
        reply->which_response_type = cormoran_hall_Response_start_calibration_tag;
        return hall_start(req->request_type.start_calibration.first_key,
                          req->request_type.start_calibration.key,
                          req->request_type.start_calibration.layout);
    case cormoran_hall_Request_set_calibration_tag: {
        const cormoran_hall_SetCalibrationRequest *set = &req->request_type.set_calibration;
        if (!set->key || set->key > 80 || set->layout > UINT8_MAX || !set->count ||
            set->count > HALL_KEYS || !set->token || !set->endpoints.size ||
            set->endpoints.size % 2 ||
            (set->key - 1) % HALL_KEYS + set->endpoints.size / 2 > set->count)
            return -EINVAL;
        struct hall_edit edit = {.key = set->key,
                                 .count = set->count,
                                 .layout = set->layout,
                                 .token = set->token,
                                 .size = set->endpoints.size};
        memcpy(edit.endpoints, set->endpoints.bytes, edit.size);
        reply->which_response_type = cormoran_hall_Response_set_calibration_tag;
        return hall_edit_range(&edit);
    }
    case cormoran_hall_Request_save_calibration_tag:
        reply->which_response_type = cormoran_hall_Response_save_calibration_tag;
        return hall_command(SAVE, req->request_type.save_calibration.first_key, false);
    case cormoran_hall_Request_cancel_calibration_tag:
        reply->which_response_type = cormoran_hall_Response_cancel_calibration_tag;
        return hall_command(CANCEL, req->request_type.cancel_calibration.first_key, false);
    default:
        return -EINVAL;
    }
    if (rc) {
        return rc;
    }
    struct hall_setting s = hall_read(key);
    struct hall_setting d = hall_read(0);
    out->global_primary = d.primary;
    out->global_polarity = d.polarity;
    out->polarity = s.polarity;
    out->primary = s.primary ? s.primary : out->global_primary;
    out->primary_overridden = key && s.primary;
    out->overridden = out->primary_overridden || s.extra || (key && s.polarity);
    out->has_extra = s.extra != 0;
    if (s.extra)
        out->extra = (cormoran_hall_Extra){.threshold = s.extra,
                                           .behavior_id = s.behavior_id,
                                           .param1 = s.param1,
                                           .param2 = s.param2};
    out->persistent = IS_ENABLED(CONFIG_SETTINGS) && !IS_ENABLED(CONFIG_SETTINGS_NONE);
    return 0;
}

static bool handle(const zmk_custom_CallRequest *raw, pb_callback_t *encode) {
    cormoran_hall_Response *reply =
        ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(cormoran__hall, encode);
    if (!reply) {
        return false;
    }
    cormoran_hall_Request req = cormoran_hall_Request_init_zero;
    pb_istream_t input = pb_istream_from_buffer(raw->payload.bytes, raw->payload.size);
    int rc =
        pb_decode(&input, cormoran_hall_Request_fields, &req) ? dispatch(&req, reply) : -EINVAL;
    if (rc) {
        reply->which_response_type = cormoran_hall_Response_error_tag;
        reply->response_type.error.code = rc;
    }
    return true;
}

static bool encode_snapshot(pb_ostream_t *stream, const pb_field_t *field, void *const *arg) {
    return zmk_rpc_custom_subsystem_encode_response_payload(stream, field,
                                                            cormoran_hall_Snapshot_fields, *arg);
}

static void notify(cormoran_hall_Snapshot *snapshot) {
    if (zmk_studio_core_get_lock_state() != ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED)
        return;
    struct zmk_rpc_custom_subsystem *first;
    STRUCT_SECTION_GET(zmk_rpc_custom_subsystem, 0, &first);
    raise_zmk_studio_custom_notification((struct zmk_studio_custom_notification){
        .subsystem_index = &zmk_rpc_custom_subsystem_cormoran__hall - first,
        .encode_payload = {.funcs.encode = encode_snapshot, .arg = snapshot},
    });
}

void hall_send_page(const struct hall_page *page) {
    if (page->size > ARRAY_SIZE(page->records))
        return;
    cormoran_hall_Snapshot snapshot = {.first_key = page->first,
                                       .phase = page->phase,
                                       .count = page->count,
                                       .layout = page->layout,
                                       .result = page->result,
                                       .target = page->target,
                                       .min_span = page->min_span,
                                       .token = page->token,
                                       .pending_key = page->pending_key,
                                       .saved = page->saved};
    snapshot.sensors.size = page->size * sizeof(struct hall_record);
    memcpy(snapshot.sensors.bytes, page->records, snapshot.sensors.size);
    notify(&snapshot);
}

void hall_notify(uint8_t first_key, const uint8_t *levels, uint8_t count) {
    if (count > HALL_KEYS ||
        zmk_studio_core_get_lock_state() != ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        return;
    }
    cormoran_hall_Snapshot snapshot = {.first_key = first_key};
    snapshot.levels.size = count;
    memcpy(snapshot.levels.bytes, levels, count);
    notify(&snapshot);
}
