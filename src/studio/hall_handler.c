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
#include <cormoran/hall/tuning.h>

BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE >= 128);
BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_RX_BUF_SIZE >= 128);
BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_REQUEST_PAYLOAD_MAX_BYTES >=
             cormoran_hall_Request_size);

static struct zmk_rpc_custom_subsystem_meta meta = {
    .security = ZMK_STUDIO_RPC_HANDLER_SECURED,
};

ZMK_RPC_CUSTOM_SUBSYSTEM(cormoran__hall, &meta, handle);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(cormoran__hall, cormoran_hall_Response);

static int get_tuning(uint32_t key, cormoran_hall_Tuning *out, bool *overridden) {
    if (key > 2 * HALL_KEYS)
        return -EINVAL;
    struct hall_tuning t;
    int rc = hall_tuning_get(key, &t, overridden);
    if (rc)
        return rc;
    *out = (cormoran_hall_Tuning){
        .filter = t.filter,
        .stroke_um = t.stroke_um,
        .top = t.top,
        .bottom = t.bottom,
        .hysteresis = t.hysteresis,
        .curve25 = t.curve25,
        .curve50 = t.curve50,
        .curve75 = t.curve75,
        .press = t.rapid[0] >> 4,
        .release = t.rapid[0] & 15,
    };
    return 0;
}

static int set_tuning(const cormoran_hall_SetTuningRequest *set) {
    if (set->key > 2 * HALL_KEYS)
        return -EINVAL;
    if (!set->has_tuning)
        return hall_tuning_set(set->key, NULL);
    const cormoran_hall_Tuning *t = &set->tuning;
    // Check widths before narrowing. The storage API enforces ranges and consistency.
    if (t->press > 15 || t->release > 15)
        return -EINVAL;
    struct hall_tuning profile = {.rapid = {(t->press << 4) | t->release}};
    if (!set->key) {
        if (t->stroke_um > UINT16_MAX || t->filter > UINT8_MAX || t->top > UINT8_MAX ||
            t->bottom > UINT8_MAX || t->hysteresis > UINT8_MAX || t->curve25 > UINT8_MAX ||
            t->curve50 > UINT8_MAX || t->curve75 > UINT8_MAX)
            return -EINVAL;
        profile.filter = t->filter;
        profile.stroke_um = t->stroke_um;
        profile.top = t->top;
        profile.bottom = t->bottom;
        profile.hysteresis = t->hysteresis;
        profile.curve25 = t->curve25;
        profile.curve50 = t->curve50;
        profile.curve75 = t->curve75;
    }
    return hall_tuning_set(set->key, &profile);
}

static int dispatch(const cormoran_hall_Request *req, cormoran_hall_Response *reply) {
    uint32_t key;
    int rc = 0;
    cormoran_hall_Thresholds *out;
    switch (req->which_request_type) {
    case cormoran_hall_Request_get_tuning_tag: {
        cormoran_hall_GetTuningResponse *response = &reply->response_type.get_tuning;
        reply->which_response_type = cormoran_hall_Response_get_tuning_tag;
        response->has_tuning = true;
        return get_tuning(req->request_type.get_tuning.key, &response->tuning,
                          &response->overridden);
    }
    case cormoran_hall_Request_set_tuning_tag: {
        const cormoran_hall_SetTuningRequest *set = &req->request_type.set_tuning;
        rc = set_tuning(set);
        if (rc)
            return rc;
        cormoran_hall_SetTuningResponse *response = &reply->response_type.set_tuning;
        reply->which_response_type = cormoran_hall_Response_set_tuning_tag;
        response->has_tuning = true;
        return get_tuning(set->key, &response->tuning, &response->overridden);
    }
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
            s.exclusive_ms = set->extra.exclusive_ms;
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
        uint32_t interval = stream->interval_ms ? stream->interval_ms : 50;
        if (stream->floor > 100 || interval < 25 || interval > 250) {
            return -EINVAL;
        }
        hall_stream(stream->enabled, stream->floor, interval);
        reply->response_type.stream.interval_ms = interval;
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
        return hall_command(req->request_type.save_calibration.partial ? SAVE_PARTIAL : SAVE,
                            req->request_type.save_calibration.first_key, false);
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
                                           .param2 = s.param2,
                                           .exclusive_ms = s.exclusive_ms};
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
    snapshot.filtered.size = page->size * sizeof(uint16_t);
    memcpy(snapshot.filtered.bytes, page->filtered, snapshot.filtered.size);
    snapshot.noise.size = page->size * sizeof(uint16_t);
    memcpy(snapshot.noise.bytes, page->noise, snapshot.noise.size);
    snapshot.status.size = page->size;
    memcpy(snapshot.status.bytes, page->status, page->size);
    notify(&snapshot);
}

void hall_notify(uint8_t first_key, const uint8_t *levels, const uint8_t *contacts, uint8_t count) {
    if (count > HALL_KEYS ||
        zmk_studio_core_get_lock_state() != ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        return;
    }
    cormoran_hall_Snapshot snapshot = {.first_key = first_key};
    snapshot.contacts.size = (count + 3) / 4;
    memcpy(snapshot.contacts.bytes, contacts, snapshot.contacts.size);
    snapshot.levels.size = count;
    memcpy(snapshot.levels.bytes, levels, count);
    notify(&snapshot);
}
