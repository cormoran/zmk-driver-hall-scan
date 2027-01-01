// SPDX-License-Identifier: MIT
#pragma once
#include <errno.h>
#include <cormoran/hall/calibration.h>

// Each setting represents the midpoint of a 16-code bin. ADC rails remain
// unambiguous faults because acquisition and live processing stay 12-bit.
struct hall_codes {
    uint8_t up, down;
};
struct hall_profile {
    uint8_t version, count;
    struct hall_codes keys[HALL_KEYS];
};

static inline struct hall_codes encode_codes(struct endpoints p) {
    return (struct hall_codes){p.up >> 4, p.down >> 4};
}

static inline struct endpoints decode_codes(struct hall_codes p) {
    return (struct endpoints){p.up * 16 + 8, p.down * 16 + 8};
}

// Equal endpoints are never a valid calibration. Reserve 0/0 for DT defaults.
static inline bool has_codes(struct hall_codes codes) { return codes.up || codes.down; }

static inline bool update_profile(struct hall_profile *record, uint8_t count, int offset,
                                  const uint8_t *bytes, int size, int span) {
    if (count > HALL_KEYS || offset < 0 || size <= 0 || size % 2 || offset + size / 2 > count)
        return false;
    for (int j = 0; j < size; j += 2) {
        struct hall_codes pair = {bytes[j], bytes[j + 1]};
        if (has_codes(pair) && !valid_range(decode_codes(pair), span))
            return false;
    }
    if (record->count != count)
        *record = (struct hall_profile){.version = 2, .count = count};
    memcpy(record->keys + offset, bytes, size);
    return true;
}

// A peak can meet min-span in raw counts yet fall short after binning.
// Use the same eligibility rule in diagnostics and when staging flash writes.
static inline int capture_error(const struct calibration *c, int i) {
    struct endpoints p = c->draft[i];
    if (c->status[i] != CAL_STABLE || c->keys[i].clipped || !valid_range(p, c->span) ||
        !matches_polarity(c->polarity[i], p.down - p.up))
        return -EAGAIN;
    return valid_range(decode_codes(encode_codes(p)), c->span) ? 0 : -ERANGE;
}

static inline uint8_t calibration_status(const struct calibration *c, int i) {
    if (c->phase == CAPTURE && (!c->target || c->target == i + 1) && c->status[i] == CAL_STABLE &&
        capture_error(c, i))
        return CAL_NO_SPAN;
    return c->status[i];
}

// Stage a single atomic write. Leave the profile untouched on failure.
static inline int stage_capture(const struct calibration *c, bool partial,
                                struct hall_profile *record, uint64_t *mask) {
    *mask = 0;
    if (c->phase != CAPTURE || (partial && c->target))
        return -EAGAIN;
    uint64_t valid = 0;
    int error = 0;
    for (int i = 0; i < c->count; i++) {
        if (c->target && c->target != i + 1)
            continue;
        int rc = capture_error(c, i);
        if (!rc)
            valid |= UINT64_C(1) << i;
        else if (!partial) {
            // Incomplete raw capture takes precedence over any binning loss.
            if (rc == -EAGAIN)
                return rc;
            error = rc;
        }
    }
    if (error || !valid)
        return error ? error : -EAGAIN;
    if (record->count != c->count)
        *record = (struct hall_profile){.version = 2, .count = c->count};
    for (int i = 0; i < c->count; i++)
        if (valid & (UINT64_C(1) << i))
            record->keys[i] = encode_codes(c->draft[i]);
    *mask = valid;
    return 0;
}

static inline size_t profile_size(uint8_t count) { return 2 + count * sizeof(struct hall_codes); }

static inline bool decode_profile(struct hall_profile *out, const uint8_t *data, size_t len) {
    if (len < 2 || !data[1] || data[1] > HALL_KEYS)
        return false;
    uint8_t count = data[1];
    if (data[0] == 2) {
        if (len != profile_size(count))
            return false;
        memcpy(out, data, len);
        return true;
    }
    // v1 had 12-bit endpoints and could include padding for a shorter layout.
    if (data[0] != 1 || len < 2 + count * sizeof(struct endpoints) ||
        len > 2 + HALL_KEYS * sizeof(struct endpoints) || (len - 2) % sizeof(struct endpoints))
        return false;
    out->version = 2;
    out->count = count;
    for (int i = 0; i < count; i++) {
        struct endpoints p;
        memcpy(&p, data + 2 + i * sizeof(p), sizeof(p));
        if (!valid_range(p, 1))
            return false;
        out->keys[i] = encode_codes(p);
    }
    return true;
}
