#include "central_zone_analyzer.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "esp_timer.h"

typedef struct {
    bool in_use;
    char key[32];
    bool has_last_seq;
    uint16_t last_seq;
    bool has_temp_filter;
    bool has_hum_filter;
    float temp_filtered;
    float hum_filtered;
    float temp_baseline;
    float hum_baseline;
    uint16_t persistence_count;
    central_zone_analysis_t last_result;
} central_zone_track_t;

static central_zone_track_t s_tracks[CFG_CENTRAL_ZONE_TRACK_MAX] = {0};

typedef struct {
    bool in_use;
    char zone_key[32];
    int64_t last_ts_ms;
    bool has_temp;
    bool has_hum;
    float temp_c;
    float hum_rh;
    float abnormal_ratio;
    float zone_score;
    uint8_t gateway_risk_level_raw;
} cross_zone_snapshot_t;

static cross_zone_snapshot_t s_zone_snapshots[CFG_CENTRAL_ZONE_TRACK_MAX] = {0};

static float clamp01(float value)
{
    if (value < 0.0f) {
        return 0.0f;
    }
    if (value > 1.0f) {
        return 1.0f;
    }
    return value;
}

static float blend(float previous, float current, float alpha)
{
    return previous + ((current - previous) * alpha);
}

static float score_from_range(float value, float warn, float high)
{
    if (value <= warn) {
        return 0.0f;
    }
    if (high <= warn) {
        return 1.0f;
    }
    return clamp01((value - warn) / (high - warn));
}

static float abs_or_zero(float value)
{
    return value >= 0.0f ? value : -value;
}

static int64_t resolve_packet_ts_ms(const sensor_packet_t *packet)
{
    if (packet && packet->has_ts && packet->ts_s > 0) {
        return (int64_t)packet->ts_s * 1000;
    }
    return esp_timer_get_time() / 1000;
}

static const char *resolve_zone_key(const sensor_packet_t *packet)
{
    if (packet && packet->has_zone_key && packet->zone_key[0] != '\0') {
        return packet->zone_key;
    }
    return NULL;
}

static cross_zone_snapshot_t *get_zone_snapshot(const char *zone_key)
{
    cross_zone_snapshot_t *empty = NULL;
    int i = 0;

    if (!zone_key || zone_key[0] == '\0') {
        return NULL;
    }

    for (i = 0; i < CFG_CENTRAL_ZONE_TRACK_MAX; ++i) {
        if (!s_zone_snapshots[i].in_use) {
            if (!empty) {
                empty = &s_zone_snapshots[i];
            }
            continue;
        }
        if (strcmp(s_zone_snapshots[i].zone_key, zone_key) == 0) {
            return &s_zone_snapshots[i];
        }
    }

    if (empty) {
        memset(empty, 0, sizeof(*empty));
        empty->in_use = true;
        snprintf(empty->zone_key, sizeof(empty->zone_key), "%s", zone_key);
        return empty;
    }

    memset(&s_zone_snapshots[0], 0, sizeof(s_zone_snapshots[0]));
    s_zone_snapshots[0].in_use = true;
    snprintf(s_zone_snapshots[0].zone_key, sizeof(s_zone_snapshots[0].zone_key), "%s", zone_key);
    return &s_zone_snapshots[0];
}

static void update_cross_zone_snapshot(const sensor_packet_t *packet, float abnormal_ratio)
{
    const char *zone_key = resolve_zone_key(packet);
    cross_zone_snapshot_t *snapshot = NULL;

    if (!packet || !zone_key) {
        return;
    }

    snapshot = get_zone_snapshot(zone_key);
    if (!snapshot) {
        return;
    }

    snapshot->last_ts_ms = resolve_packet_ts_ms(packet);
    snapshot->abnormal_ratio = clamp01(abnormal_ratio);
    if (packet->has_zone_score) {
        snapshot->zone_score = clamp01(packet->zone_score);
    }
    if (packet->has_zone_risk_level) {
        snapshot->gateway_risk_level_raw = packet->zone_risk_level_raw;
    }
    if (packet->has_temperature) {
        snapshot->has_temp = true;
        snapshot->temp_c = packet->temperature_c;
    }
    if (packet->has_humidity) {
        snapshot->has_hum = true;
        snapshot->hum_rh = packet->humidity_rh;
    }
}

static void analyze_cross_zone(const sensor_packet_t *packet, float abnormal_ratio, central_zone_analysis_t *out)
{
    const char *zone_key = resolve_zone_key(packet);
    cross_zone_snapshot_t *current = NULL;
    float temp_delta_max = 0.0f;
    float hum_delta_max = 0.0f;
    float sync_abnormal_max = 0.0f;
    uint8_t peer_count = 0;
    uint8_t risky_peer_count = 0;
    float temp_term = 0.0f;
    float hum_term = 0.0f;
    float sync_term = 0.0f;
    float peer_term = 0.0f;
    float cross_score = 0.0f;
    int64_t now_ms = resolve_packet_ts_ms(packet);
    int i = 0;

    if (!packet || !out) {
        return;
    }

    out->cross_zone_ready = false;
    out->cross_zone_risk_level = AI_RISK_NORMAL;
    out->cross_zone_score = 0.0f;
    out->cross_zone_reason_code = CENTRAL_ZONE_REASON_NONE;
    out->cross_zone_peer_count = 0;
    out->cross_zone_temp_delta_c = 0.0f;
    out->cross_zone_hum_delta_rh = 0.0f;
    out->cross_zone_abnormal_sync = 0.0f;

    if (!zone_key) {
        return;
    }

    update_cross_zone_snapshot(packet, abnormal_ratio);
    current = get_zone_snapshot(zone_key);
    if (!current) {
        return;
    }

    for (i = 0; i < CFG_CENTRAL_ZONE_TRACK_MAX; ++i) {
        cross_zone_snapshot_t *peer = &s_zone_snapshots[i];
        float temp_delta = 0.0f;
        float hum_delta = 0.0f;
        float sync_abnormal = 0.0f;

        if (!peer->in_use) {
            continue;
        }
        if (strcmp(peer->zone_key, zone_key) == 0) {
            continue;
        }
        if ((now_ms - peer->last_ts_ms) > CFG_CROSS_ZONE_WINDOW_MS) {
            continue;
        }

        peer_count++;
        if (current->has_temp && peer->has_temp) {
            temp_delta = abs_or_zero(current->temp_c - peer->temp_c);
            if (temp_delta > temp_delta_max) {
                temp_delta_max = temp_delta;
            }
        }
        if (current->has_hum && peer->has_hum) {
            hum_delta = abs_or_zero(current->hum_rh - peer->hum_rh);
            if (hum_delta > hum_delta_max) {
                hum_delta_max = hum_delta;
            }
        }

        sync_abnormal = current->abnormal_ratio;
        if (peer->abnormal_ratio < sync_abnormal) {
            sync_abnormal = peer->abnormal_ratio;
        }
        if (sync_abnormal > sync_abnormal_max) {
            sync_abnormal_max = sync_abnormal;
        }

        if (peer->gateway_risk_level_raw != 0U || peer->zone_score >= CFG_CENTRAL_ZONE_SCORE_WARN) {
            risky_peer_count++;
        }
    }

    if (peer_count == 0U) {
        return;
    }

    temp_term = score_from_range(temp_delta_max,
                                 CFG_CROSS_ZONE_TEMP_DIFF_WARN_C,
                                 CFG_CROSS_ZONE_TEMP_DIFF_HIGH_C);
    hum_term = score_from_range(hum_delta_max,
                                CFG_CROSS_ZONE_HUM_DIFF_WARN_RH,
                                CFG_CROSS_ZONE_HUM_DIFF_HIGH_RH);
    sync_term = score_from_range(sync_abnormal_max,
                                 CFG_CROSS_ZONE_SYNC_ABN_WARN,
                                 CFG_CROSS_ZONE_SYNC_ABN_HIGH);
    peer_term = (float)risky_peer_count / (float)peer_count;

    cross_score = (0.40f * temp_term) +
                  (0.28f * hum_term) +
                  (0.22f * sync_term) +
                  (0.10f * clamp01(peer_term));
    cross_score = clamp01(cross_score);

    if (temp_delta_max >= CFG_CROSS_ZONE_TEMP_DIFF_WARN_C) {
        out->cross_zone_reason_code |= CENTRAL_ZONE_REASON_CROSS_ZONE_TEMP_GRADIENT;
    }
    if (hum_delta_max >= CFG_CROSS_ZONE_HUM_DIFF_WARN_RH) {
        out->cross_zone_reason_code |= CENTRAL_ZONE_REASON_CROSS_ZONE_HUM_GRADIENT;
    }
    if (sync_abnormal_max >= CFG_CROSS_ZONE_SYNC_ABN_WARN) {
        out->cross_zone_reason_code |= CENTRAL_ZONE_REASON_CROSS_ZONE_SYNC_ABNORMAL;
    }
    if (peer_term >= 0.50f) {
        out->cross_zone_reason_code |= CENTRAL_ZONE_REASON_CROSS_ZONE_PEER_RISK;
    }

    out->cross_zone_ready = true;
    out->cross_zone_score = cross_score;
    out->cross_zone_peer_count = peer_count;
    out->cross_zone_temp_delta_c = temp_delta_max;
    out->cross_zone_hum_delta_rh = hum_delta_max;
    out->cross_zone_abnormal_sync = sync_abnormal_max;

    if (cross_score >= CFG_CROSS_ZONE_SCORE_HIGH) {
        out->cross_zone_risk_level = AI_RISK_HIGH;
    } else if (cross_score >= CFG_CROSS_ZONE_SCORE_WARN) {
        out->cross_zone_risk_level = AI_RISK_WARN;
    }
}

static const char *resolve_track_key(const sensor_packet_t *packet)
{
    if (packet && packet->has_source_id && packet->source_id[0] != '\0') {
        return packet->source_id;
    }
    if (packet && packet->has_zone_key && packet->zone_key[0] != '\0') {
        return packet->zone_key;
    }
    return "__central_zone__";
}

static central_zone_track_t *get_track(const sensor_packet_t *packet)
{
    const char *key = resolve_track_key(packet);
    central_zone_track_t *empty = NULL;
    int i = 0;

    for (i = 0; i < CFG_CENTRAL_ZONE_TRACK_MAX; ++i) {
        if (!s_tracks[i].in_use) {
            if (!empty) {
                empty = &s_tracks[i];
            }
            continue;
        }
        if (strcmp(s_tracks[i].key, key) == 0) {
            return &s_tracks[i];
        }
    }

    if (!empty) {
        memset(empty, 0, sizeof(*empty));
        empty->in_use = true;
        snprintf(empty->key, sizeof(empty->key), "%s", key);
        return empty;
    }

    memset(&s_tracks[0], 0, sizeof(s_tracks[0]));
    s_tracks[0].in_use = true;
    snprintf(s_tracks[0].key, sizeof(s_tracks[0].key), "%s", key);
    return &s_tracks[0];
}

static bool packet_has_duplicate_seq(const sensor_packet_t *packet, const central_zone_track_t *track)
{
    if (!packet || !track || !track->has_last_seq) {
        return false;
    }
    return packet->seq == track->last_seq;
}

static bool value_out_of_range(float value, float min_value, float max_value)
{
    return value < min_value || value > max_value;
}

static void append_reason_text(char *buf, size_t buf_len, const char *text)
{
    size_t used = 0;

    if (!buf || buf_len == 0 || !text || text[0] == '\0') {
        return;
    }

    used = strnlen(buf, buf_len);
    if (used >= buf_len - 1) {
        return;
    }
    if (used > 0) {
        (void)snprintf(buf + used, buf_len - used, "; %s", text);
        return;
    }
    (void)snprintf(buf, buf_len, "%s", text);
}

void central_zone_analyzer_init(void)
{
    central_zone_analyzer_reset();
}

void central_zone_analyzer_reset(void)
{
    memset(s_tracks, 0, sizeof(s_tracks));
    memset(s_zone_snapshots, 0, sizeof(s_zone_snapshots));
}

void central_zone_analyzer_infer(const sensor_packet_t *packet,
                                 float temp_min,
                                 float temp_max,
                                 float hum_min,
                                 float hum_max,
                                 central_zone_analysis_t *out)
{
    central_zone_track_t *track = NULL;
    bool temp_out = false;
    bool hum_out = false;
    bool bad_data = false;
    bool anomaly_hit = false;
    float temp_value = 0.0f;
    float hum_value = 0.0f;
    float abnormal_ratio = 0.0f;
    float temp_span = 0.0f;
    float hum_span = 0.0f;
    float temp_residual = 0.0f;
    float hum_residual = 0.0f;
    float inconsistent_ratio = 0.0f;
    float score = 0.0f;
    uint32_t reason_code = CENTRAL_ZONE_REASON_NONE;

    if (!out) {
        return;
    }

    memset(out, 0, sizeof(*out));
    out->risk_level = AI_RISK_NORMAL;
    out->data_quality_ok = true;

    if (!packet) {
        return;
    }

    track = get_track(packet);
    if (!track) {
        return;
    }
    if (packet_has_duplicate_seq(packet, track)) {
        *out = track->last_result;
        return;
    }

    temp_value = packet->has_temperature ? packet->temperature_c : 0.0f;
    hum_value = packet->has_humidity ? packet->humidity_rh : 0.0f;

    if (packet->has_temperature && (packet->temperature_c < -40.0f || packet->temperature_c > 60.0f)) {
        bad_data = true;
        reason_code |= CENTRAL_ZONE_REASON_DATA_RANGE;
    }
    if (packet->has_humidity && (packet->humidity_rh < 0.0f || packet->humidity_rh > 100.0f)) {
        bad_data = true;
        reason_code |= CENTRAL_ZONE_REASON_DATA_RANGE;
    }

    if (packet->has_zone_point_total && packet->zone_point_total > 0 && packet->has_zone_point_abnormal) {
        abnormal_ratio = (float)packet->zone_point_abnormal / (float)packet->zone_point_total;
        score += 0.22f * clamp01(abnormal_ratio);
        if (abnormal_ratio >= 0.34f) {
            reason_code |= CENTRAL_ZONE_REASON_MULTI_POINT_ABNORMAL;
        }
    }
    if (packet->has_zone_point_total && packet->zone_point_total > 0 &&
        packet->has_zone_inconsistent_point_count) {
        inconsistent_ratio = (float)packet->zone_inconsistent_point_count / (float)packet->zone_point_total;
        score += 0.18f * clamp01(inconsistent_ratio);
        if (inconsistent_ratio >= 0.34f) {
            reason_code |= CENTRAL_ZONE_REASON_ZONE_INCONSISTENT;
        }
    }
    if (packet->has_zone_consistency_score) {
        score += 0.16f * clamp01((1.0f - packet->zone_consistency_score) / 0.60f);
        if (packet->zone_consistency_score <= 0.70f) {
            reason_code |= CENTRAL_ZONE_REASON_ZONE_INCONSISTENT;
        }
    }

    if (packet->has_zone_temp_min && packet->has_zone_temp_max) {
        temp_span = packet->zone_temp_max_c - packet->zone_temp_min_c;
        if (temp_span < 0.0f) {
            bad_data = true;
            temp_span = 0.0f;
            reason_code |= CENTRAL_ZONE_REASON_DATA_RANGE;
        } else {
            score += 0.14f * score_from_range(temp_span,
                                              CFG_CENTRAL_ZONE_TEMP_SPAN_WARN_C,
                                              CFG_CENTRAL_ZONE_TEMP_SPAN_HIGH_C);
            if (temp_span >= CFG_CENTRAL_ZONE_TEMP_SPAN_WARN_C) {
                reason_code |= CENTRAL_ZONE_REASON_TEMP_SPAN_HIGH;
            }
        }
    }

    if (packet->has_zone_hum_min && packet->has_zone_hum_max) {
        hum_span = packet->zone_hum_max_rh - packet->zone_hum_min_rh;
        if (hum_span < 0.0f) {
            bad_data = true;
            hum_span = 0.0f;
            reason_code |= CENTRAL_ZONE_REASON_DATA_RANGE;
        } else {
            score += 0.10f * score_from_range(hum_span,
                                              CFG_CENTRAL_ZONE_HUM_SPAN_WARN_RH,
                                              CFG_CENTRAL_ZONE_HUM_SPAN_HIGH_RH);
            if (hum_span >= CFG_CENTRAL_ZONE_HUM_SPAN_WARN_RH) {
                reason_code |= CENTRAL_ZONE_REASON_HUM_SPAN_HIGH;
            }
        }
    }
    if (packet->has_zone_temp_max_deviation) {
        score += 0.12f * score_from_range(packet->zone_temp_max_deviation_c, 0.40f, 1.20f);
        if (packet->zone_temp_max_deviation_c >= 0.40f) {
            reason_code |= CENTRAL_ZONE_REASON_TEMP_DEV_HIGH;
        }
    }
    if (packet->has_zone_hum_max_deviation) {
        score += 0.10f * score_from_range(packet->zone_hum_max_deviation_rh, 2.50f, 8.00f);
        if (packet->zone_hum_max_deviation_rh >= 2.50f) {
            reason_code |= CENTRAL_ZONE_REASON_HUM_DEV_HIGH;
        }
    }

    if (packet->has_temperature) {
        if (!track->has_temp_filter) {
            track->temp_filtered = temp_value;
            track->temp_baseline = temp_value;
            track->has_temp_filter = true;
        } else {
            track->temp_filtered = blend(track->temp_filtered, temp_value, CFG_CENTRAL_ZONE_FILTER_ALPHA);
            track->temp_baseline = blend(track->temp_baseline, track->temp_filtered, CFG_CENTRAL_ZONE_BASELINE_ALPHA);
        }
        temp_residual = track->temp_filtered - track->temp_baseline;
        score += 0.16f * score_from_range(abs_or_zero(temp_residual),
                                          CFG_CENTRAL_ZONE_TEMP_RES_WARN_C,
                                          CFG_CENTRAL_ZONE_TEMP_RES_HIGH_C);
        if (abs_or_zero(temp_residual) >= CFG_CENTRAL_ZONE_TEMP_RES_WARN_C) {
            reason_code |= CENTRAL_ZONE_REASON_TEMP_RESIDUAL;
        }
    }

    if (packet->has_humidity) {
        if (!track->has_hum_filter) {
            track->hum_filtered = hum_value;
            track->hum_baseline = hum_value;
            track->has_hum_filter = true;
        } else {
            track->hum_filtered = blend(track->hum_filtered, hum_value, CFG_CENTRAL_ZONE_FILTER_ALPHA);
            track->hum_baseline = blend(track->hum_baseline, track->hum_filtered, CFG_CENTRAL_ZONE_BASELINE_ALPHA);
        }
        hum_residual = track->hum_filtered - track->hum_baseline;
        score += 0.12f * score_from_range(abs_or_zero(hum_residual),
                                          CFG_CENTRAL_ZONE_HUM_RES_WARN_RH,
                                          CFG_CENTRAL_ZONE_HUM_RES_HIGH_RH);
        if (abs_or_zero(hum_residual) >= CFG_CENTRAL_ZONE_HUM_RES_WARN_RH) {
            reason_code |= CENTRAL_ZONE_REASON_HUM_RESIDUAL;
        }
    }

    temp_out = packet->has_temperature && value_out_of_range(packet->temperature_c, temp_min, temp_max);
    hum_out = packet->has_humidity && value_out_of_range(packet->humidity_rh, hum_min, hum_max);
    if (temp_out) {
        score += 0.24f;
        reason_code |= CENTRAL_ZONE_REASON_TEMP_OUT;
    }
    if (hum_out) {
        score += 0.18f;
        reason_code |= CENTRAL_ZONE_REASON_HUM_OUT;
    }

    if (packet->has_zone_risk_level) {
        out->gateway_risk_level_raw = packet->zone_risk_level_raw;
        if (packet->zone_risk_level_raw >= 2U) {
            score += 0.22f;
            reason_code |= CENTRAL_ZONE_REASON_GATEWAY_HIGH;
        } else if (packet->zone_risk_level_raw == 1U) {
            score += 0.12f;
            reason_code |= CENTRAL_ZONE_REASON_GATEWAY_WARN;
        }
    }

    if (packet->has_door_state && packet->door_state != 0U) {
        score += 0.05f;
        reason_code |= CENTRAL_ZONE_REASON_DOOR_OPEN;
    }

    analyze_cross_zone(packet, abnormal_ratio, out);
    if (out->cross_zone_ready) {
        score = clamp01((0.78f * score) + (0.22f * out->cross_zone_score));
        reason_code |= out->cross_zone_reason_code;
    }

    anomaly_hit = temp_out || hum_out || abnormal_ratio >= 0.34f || inconsistent_ratio >= 0.34f ||
                  out->gateway_risk_level_raw != 0U ||
                  (packet->has_zone_consistency_score && packet->zone_consistency_score <= 0.70f) ||
                  (packet->has_zone_temp_max_deviation && packet->zone_temp_max_deviation_c >= 0.40f) ||
                  (packet->has_zone_hum_max_deviation && packet->zone_hum_max_deviation_rh >= 2.50f) ||
                  abs_or_zero(temp_residual) >= CFG_CENTRAL_ZONE_TEMP_RES_WARN_C ||
                  abs_or_zero(hum_residual) >= CFG_CENTRAL_ZONE_HUM_RES_WARN_RH ||
                  temp_span >= CFG_CENTRAL_ZONE_TEMP_SPAN_WARN_C ||
                  hum_span >= CFG_CENTRAL_ZONE_HUM_SPAN_WARN_RH ||
                  (out->cross_zone_ready && out->cross_zone_risk_level != AI_RISK_NORMAL);

    if (anomaly_hit) {
        if (track->persistence_count < UINT16_MAX) {
            track->persistence_count++;
        }
    } else {
        track->persistence_count = 0;
    }

    if (track->persistence_count >= CFG_CENTRAL_ZONE_PERSIST_WARN) {
        score += 0.10f;
        reason_code |= CENTRAL_ZONE_REASON_PERSISTENCE;
    }
    if (track->persistence_count >= CFG_CENTRAL_ZONE_PERSIST_HIGH) {
        score += 0.12f;
        reason_code |= CENTRAL_ZONE_REASON_PERSISTENCE;
    }

    if (bad_data) {
        score = score < 0.35f ? 0.35f : score;
        out->data_quality_ok = false;
    }

    score = clamp01(score);
    if (score >= CFG_CENTRAL_ZONE_SCORE_HIGH) {
        out->risk_level = AI_RISK_HIGH;
    } else if (score >= CFG_CENTRAL_ZONE_SCORE_WARN) {
        out->risk_level = AI_RISK_WARN;
    }

    out->valid = true;
    out->review_needed = !out->data_quality_ok || out->risk_level != AI_RISK_NORMAL;
    out->score = score;
    out->reason_code = reason_code;
    out->abnormal_ratio = abnormal_ratio;
    out->temp_span_c = temp_span;
    out->hum_span_rh = hum_span;
    out->temp_residual_c = temp_residual;
    out->hum_residual_rh = hum_residual;
    out->persistence_count = track->persistence_count;

    track->has_last_seq = true;
    track->last_seq = packet->seq;
    track->last_result = *out;
}

const char *central_zone_risk_level_to_string(ai_risk_level_t risk_level)
{
    return ai_risk_level_to_string(risk_level);
}

void central_zone_reason_code_to_text(uint32_t reason_code, char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return;
    }

    buf[0] = '\0';
    if (reason_code == CENTRAL_ZONE_REASON_NONE) {
        (void)snprintf(buf, buf_len, "区域状态稳定");
        return;
    }
    if ((reason_code & CENTRAL_ZONE_REASON_DATA_RANGE) != 0U) {
        append_reason_text(buf, buf_len, "数据范围异常");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_TEMP_OUT) != 0U) {
        append_reason_text(buf, buf_len, "温度超出阈值");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_HUM_OUT) != 0U) {
        append_reason_text(buf, buf_len, "湿度超出阈值");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_MULTI_POINT_ABNORMAL) != 0U) {
        append_reason_text(buf, buf_len, "区域内多点异常");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_TEMP_SPAN_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "区域温差过大");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_HUM_SPAN_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "区域湿差过大");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_TEMP_RESIDUAL) != 0U) {
        append_reason_text(buf, buf_len, "温度偏离基线");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_HUM_RESIDUAL) != 0U) {
        append_reason_text(buf, buf_len, "湿度偏离基线");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_GATEWAY_WARN) != 0U) {
        append_reason_text(buf, buf_len, "网关判定为预警");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_GATEWAY_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "网关判定为高风险");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_PERSISTENCE) != 0U) {
        append_reason_text(buf, buf_len, "异常持续存在");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_DOOR_OPEN) != 0U) {
        append_reason_text(buf, buf_len, "门磁处于打开状态");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_ZONE_INCONSISTENT) != 0U) {
        append_reason_text(buf, buf_len, "多探头一致性下降");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_TEMP_DEV_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "温度最大偏差过高");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_HUM_DEV_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "湿度最大偏差过高");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_CROSS_ZONE_TEMP_GRADIENT) != 0U) {
        append_reason_text(buf, buf_len, "跨区域温度梯度偏高");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_CROSS_ZONE_HUM_GRADIENT) != 0U) {
        append_reason_text(buf, buf_len, "跨区域湿度梯度偏高");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_CROSS_ZONE_SYNC_ABNORMAL) != 0U) {
        append_reason_text(buf, buf_len, "跨区域异常同步出现");
    }
    if ((reason_code & CENTRAL_ZONE_REASON_CROSS_ZONE_PEER_RISK) != 0U) {
        append_reason_text(buf, buf_len, "多个相邻区域风险升高");
    }
}

void central_zone_reason_detail_to_text(const central_zone_analysis_t *result,
                                        char *buf,
                                        size_t buf_len)
{
    char reason_text[192] = {0};

    if (!buf || buf_len == 0) {
        return;
    }

    buf[0] = '\0';
    if (!result || !result->valid) {
        (void)snprintf(buf, buf_len, "中心区域分析未启用");
        return;
    }

    central_zone_reason_code_to_text(result->reason_code, reason_text, sizeof(reason_text));
    if (result->cross_zone_ready) {
        (void)snprintf(buf,
                       buf_len,
                       "%s; 评分=%.2f; 异常占比=%.2f; 温差=%.2f; 湿差=%.2f; 持续计数=%u; "
                       "跨区评分=%.2f; 跨区对比数=%u; 跨区温差=%.2f; 跨区湿差=%.2f; 跨区同步异常=%.2f",
                       reason_text,
                       result->score,
                       result->abnormal_ratio,
                       result->temp_span_c,
                       result->hum_span_rh,
                       (unsigned)result->persistence_count,
                       result->cross_zone_score,
                       (unsigned)result->cross_zone_peer_count,
                       result->cross_zone_temp_delta_c,
                       result->cross_zone_hum_delta_rh,
                       result->cross_zone_abnormal_sync);
    } else {
        (void)snprintf(buf,
                       buf_len,
                       "%s; 评分=%.2f; 异常占比=%.2f; 温差=%.2f; 湿差=%.2f; 持续计数=%u",
                       reason_text,
                       result->score,
                       result->abnormal_ratio,
                       result->temp_span_c,
                       result->hum_span_rh,
                       (unsigned)result->persistence_count);
    }
}
