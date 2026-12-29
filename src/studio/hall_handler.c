// SPDX-License-Identifier: MIT
#include <string.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <zephyr/kernel.h>
#include <zmk/studio/custom.h>
#include <zmk/studio/core.h>
#include <cormoran/hall/hall.pb.h>
#include <cormoran/hall/core.h>

BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE >= 128);
BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_RX_BUF_SIZE >= 128);
BUILD_ASSERT(CONFIG_ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_REQUEST_PAYLOAD_MAX_BYTES >=
             cormoran_hall_Request_size);

static struct zmk_rpc_custom_subsystem_meta meta = {
    .security = ZMK_STUDIO_RPC_HANDLER_SECURED,
};

ZMK_RPC_CUSTOM_SUBSYSTEM(cormoran__hall, &meta, handle);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(cormoran__hall, cormoran_hall_Response);

static bool handle(const zmk_custom_CallRequest *raw, pb_callback_t *encode) {
    cormoran_hall_Response *reply =
        ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(cormoran__hall, encode);
    if (!reply) {
        return false;
    }
    cormoran_hall_Request req = cormoran_hall_Request_init_zero;
    pb_istream_t input = pb_istream_from_buffer(raw->payload.bytes, raw->payload.size);
    if (!pb_decode(&input, cormoran_hall_Request_fields, &req) || req.key > 2 * HALL_KEYS) {
        reply->error = -EINVAL;
        return true;
    }
    switch (req.op) {
    case cormoran_hall_Operation_GET:
        break;
    case cormoran_hall_Operation_SET:
    case cormoran_hall_Operation_CLEAR:
        reply->error =
            hall_set(req.key, req.shallow, req.deep, req.op == cormoran_hall_Operation_CLEAR);
        break;
    case cormoran_hall_Operation_STREAM:
        if (req.floor > 100) {
            reply->error = -EINVAL;
        } else {
            hall_stream(req.enabled, req.floor);
        }
        break;
    default:
        reply->error = -EINVAL;
    }
    struct hall_pair pair = hall_get(req.key);
    reply->shallow = pair.shallow;
    reply->deep = pair.deep;
    reply->overridden = hall_overridden(req.key);
    reply->persistent = IS_ENABLED(CONFIG_SETTINGS) && !IS_ENABLED(CONFIG_SETTINGS_NONE);
    return true;
}

static bool encode_snapshot(pb_ostream_t *stream, const pb_field_t *field, void *const *arg) {
    return zmk_rpc_custom_subsystem_encode_response_payload(stream, field,
                                                            cormoran_hall_Snapshot_fields, *arg);
}

void hall_notify(uint8_t first_key, const uint8_t *levels, uint8_t count) {
    if (count > HALL_KEYS ||
        zmk_studio_core_get_lock_state() != ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        return;
    }
    cormoran_hall_Snapshot snapshot = {.first_key = first_key};
    snapshot.levels.size = count;
    memcpy(snapshot.levels.bytes, levels, count);
    struct zmk_rpc_custom_subsystem *first;
    STRUCT_SECTION_GET(zmk_rpc_custom_subsystem, 0, &first);
    raise_zmk_studio_custom_notification((struct zmk_studio_custom_notification){
        .subsystem_index = &zmk_rpc_custom_subsystem_cormoran__hall - first,
        .encode_payload = {.funcs.encode = encode_snapshot, .arg = &snapshot},
    });
}
