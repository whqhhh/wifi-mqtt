#include "local_ai_model.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "local_ai_trained_params.h"

typedef struct {
    bool in_use;
    char key[32];
    bool has_temp_baseline;
    bool has_hum_baseline;
    float temp_baseline;
    float hum_baseline;
    uint16_t persistence_count;
} local_ai_track_t;

static local_ai_track_t s_tracks[CFG_CENTRAL_ZONE_TRACK_MAX] = {0};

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

static float score_from_ratio(float numerator, float denominator)
{
    if (denominator <= 0.0f) {
        return 0.0f;
    }
    return clamp01(numerator / denominator);
}

static float absf_safe(float value)
{
    return value >= 0.0f ? value : -value;
}

#if LOCAL_AI_TRAINED_MODEL_AVAILABLE
static float expf_safe(float value)
{
    if (value > 20.0f) {
        value = 20.0f;
    } else if (value < -20.0f) {
        value = -20.0f;
    }
    return expf(value);
}
#endif

static const char *resolve_track_key(const sensor_packet_t *packet)
{
    if (packet && packet->has_source_id && packet->source_id[0] != '\0') {
        return packet->source_id;
    }
    if (packet && packet->has_zone_key && packet->zone_key[0] != '\0') {
        return packet->zone_key;
    }
    return "__local_ai__";
}

static local_ai_track_t *get_track(const sensor_packet_t *packet)
{
    const char *key = resolve_track_key(packet);
    local_ai_track_t *empty = NULL;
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

#if LOCAL_AI_TRAINED_MODEL_AVAILABLE
static bool build_trained_features(const sensor_packet_t *packet,
                                   const central_zone_analysis_t *central_result,
                                   float out[LOCAL_AI_TRAINED_FEATURE_DIM])
{
    float temp = 0.0f;
    float hum = 0.0f;
    float door_open = 0.0f;
    float zone_point_total = 0.0f;
    float zone_point_abnormal = 0.0f;
    float abnormal_ratio = 0.0f;
    float consistency = 0.0f;
    float central_score = 0.0f;
    float cross_zone_score = 0.0f;
    float cross_zone_temp_delta = 0.0f;
    float cross_zone_hum_delta = 0.0f;
    float cross_zone_abnormal_sync = 0.0f;

    if (!packet || !out) {
        return false;
    }
    if (LOCAL_AI_TRAINED_FEATURE_DIM != 10) {
        return false;
    }

    temp = packet->has_temperature ? packet->temperature_c : 0.0f;
    hum = packet->has_humidity ? packet->humidity_rh : 0.0f;
    door_open = packet->has_door_state ? (packet->door_state != 0U ? 1.0f : 0.0f) : 0.0f;
    zone_point_total = packet->has_zone_point_total ? (float)packet->zone_point_total : 0.0f;
    zone_point_abnormal = packet->has_zone_point_abnormal ? (float)packet->zone_point_abnormal : 0.0f;
    if (zone_point_total > 0.0f) {
        abnormal_ratio = clamp01(zone_point_abnormal / zone_point_total);
    }
    consistency = packet->has_zone_consistency_score ? packet->zone_consistency_score : 0.0f;
    central_score = (central_result && central_result->valid) ? central_result->score : 0.0f;
    if (central_result && central_result->valid && central_result->cross_zone_ready) {
        cross_zone_score = central_result->cross_zone_score;
        cross_zone_temp_delta = central_result->cross_zone_temp_delta_c;
        cross_zone_hum_delta = central_result->cross_zone_hum_delta_rh;
        cross_zone_abnormal_sync = central_result->cross_zone_abnormal_sync;
    }

    out[0] = temp;
    out[1] = hum;
    out[2] = door_open;
    out[3] = abnormal_ratio;
    out[4] = consistency;
    out[5] = central_score;
    out[6] = cross_zone_score;
    out[7] = cross_zone_temp_delta;
    out[8] = cross_zone_hum_delta;
    out[9] = cross_zone_abnormal_sync;
    return true;
}
#endif

static bool infer_trained_model(const sensor_packet_t *packet,
                                const central_zone_analysis_t *central_result,
                                float *trained_score,
                                uint8_t *trained_class_id,
                                float probs[LOCAL_AI_TRAINED_CLASS_DIM])
{
#if LOCAL_AI_TRAINED_MODEL_AVAILABLE
    float features[LOCAL_AI_TRAINED_FEATURE_DIM] = {0};
    float logits[LOCAL_AI_TRAINED_CLASS_DIM] = {0};
    float max_logit = -1e9f;
    float sum_exp = 0.0f;
    int i = 0;
    int cls = 0;

    if (!trained_score || !trained_class_id || !probs) {
        return false;
    }
    if (LOCAL_AI_TRAINED_CLASS_DIM != 3 || LOCAL_AI_TRAINED_FEATURE_DIM != 10) {
        return false;
    }
    if (!build_trained_features(packet, central_result, features)) {
        return false;
    }

    for (cls = 0; cls < LOCAL_AI_TRAINED_CLASS_DIM; ++cls) {
        float v = g_local_ai_trained_bias[cls];
        for (i = 0; i < LOCAL_AI_TRAINED_FEATURE_DIM; ++i) {
            float std = g_local_ai_trained_std[i];
            float norm = 0.0f;
            if (std < 1e-6f) {
                std = 1.0f;
            }
            norm = (features[i] - g_local_ai_trained_mean[i]) / std;
            v += g_local_ai_trained_weights[cls][i] * norm;
        }
        logits[cls] = v;
        if (v > max_logit) {
            max_logit = v;
        }
    }

    for (cls = 0; cls < LOCAL_AI_TRAINED_CLASS_DIM; ++cls) {
        probs[cls] = expf_safe(logits[cls] - max_logit);
        sum_exp += probs[cls];
    }
    if (sum_exp <= 1e-8f) {
        return false;
    }
    for (cls = 0; cls < LOCAL_AI_TRAINED_CLASS_DIM; ++cls) {
        probs[cls] /= sum_exp;
    }

    *trained_class_id = 0;
    if (probs[1] > probs[*trained_class_id]) {
        *trained_class_id = 1;
    }
    if (probs[2] > probs[*trained_class_id]) {
        *trained_class_id = 2;
    }

    *trained_score = clamp01((probs[1] * 0.55f) + (probs[2] * 0.95f));
    return true;
#else
    (void)packet;
    (void)central_result;
    (void)trained_score;
    (void)trained_class_id;
    (void)probs;
    return false;
#endif
}

void local_ai_model_init(void)
{
    local_ai_model_reset();
}

void local_ai_model_reset(void)
{
    memset(s_tracks, 0, sizeof(s_tracks));
}

void local_ai_model_infer(const sensor_packet_t *packet,
                          const central_zone_analysis_t *central_result,
                          float temp_min,
                          float temp_max,
                          float hum_min,
                          float hum_max,
                          local_ai_model_result_t *out)
{
    local_ai_track_t *track = NULL;
    bool anomaly_hit = false;
    float score = 0.0f;
    float rule_score = 0.0f;
    float trained_score = 0.0f;
    uint8_t trained_class = 0;
    float trained_probs[LOCAL_AI_TRAINED_CLASS_DIM] = {0};
    uint32_t reason_code = LOCAL_AI_REASON_NONE;
    float temp_feature = 0.0f;
    float hum_feature = 0.0f;
    float consistency_feature = 0.0f;

    if (!out) {
        return;
    }

    memset(out, 0, sizeof(*out));
    out->risk_level = AI_RISK_NORMAL;
    out->class_id = LOCAL_AI_CLASS_NORMAL;

    if (!packet) {
        return;
    }

    track = get_track(packet);
    if (!track) {
        return;
    }

    if (packet->has_temperature) {
        float temp_center = (temp_min + temp_max) * 0.5f;
        float temp_half_range = (temp_max - temp_min) * 0.5f;
        float temp_residual = 0.0f;

        if (!track->has_temp_baseline) {
            track->temp_baseline = packet->temperature_c;
            track->has_temp_baseline = true;
        } else {
            track->temp_baseline = track->temp_baseline + ((packet->temperature_c - track->temp_baseline) * 0.15f);
        }

        if (temp_half_range > 0.0f) {
            temp_feature = score_from_ratio(absf_safe(packet->temperature_c - temp_center), temp_half_range + 0.3f);
        }
        temp_residual = absf_safe(packet->temperature_c - track->temp_baseline);
        score += 0.22f * temp_feature;
        score += 0.10f * score_from_ratio(temp_residual, 1.4f);

        if (packet->temperature_c < temp_min || packet->temperature_c > temp_max) {
            reason_code |= LOCAL_AI_REASON_TEMP_OUT;
            anomaly_hit = true;
        }
        if (temp_residual >= 0.8f) {
            reason_code |= LOCAL_AI_REASON_TEMP_DRIFT;
            anomaly_hit = true;
        }
    }

    if (packet->has_humidity) {
        float hum_center = (hum_min + hum_max) * 0.5f;
        float hum_half_range = (hum_max - hum_min) * 0.5f;
        float hum_residual = 0.0f;

        if (!track->has_hum_baseline) {
            track->hum_baseline = packet->humidity_rh;
            track->has_hum_baseline = true;
        } else {
            track->hum_baseline = track->hum_baseline + ((packet->humidity_rh - track->hum_baseline) * 0.15f);
        }

        if (hum_half_range > 0.0f) {
            hum_feature = score_from_ratio(absf_safe(packet->humidity_rh - hum_center), hum_half_range + 2.0f);
        }
        hum_residual = absf_safe(packet->humidity_rh - track->hum_baseline);
        score += 0.18f * hum_feature;
        score += 0.08f * score_from_ratio(hum_residual, 6.0f);

        if (packet->humidity_rh < hum_min || packet->humidity_rh > hum_max) {
            reason_code |= LOCAL_AI_REASON_HUM_OUT;
            anomaly_hit = true;
        }
        if (hum_residual >= 4.0f) {
            reason_code |= LOCAL_AI_REASON_HUM_DRIFT;
            anomaly_hit = true;
        }
    }

    if (packet->has_zone_consistency_score) {
        consistency_feature = clamp01((1.0f - packet->zone_consistency_score) / 0.60f);
        score += 0.18f * consistency_feature;
        if (packet->zone_consistency_score <= 0.72f) {
            reason_code |= LOCAL_AI_REASON_CONSISTENCY_DROP;
            anomaly_hit = true;
        }
    }
    if (packet->has_zone_point_total && packet->zone_point_total > 0 && packet->has_zone_point_abnormal) {
        float abnormal_ratio = (float)packet->zone_point_abnormal / (float)packet->zone_point_total;
        score += 0.12f * clamp01(abnormal_ratio);
        if (abnormal_ratio >= 0.34f) {
            reason_code |= LOCAL_AI_REASON_MULTI_POINT_ABNORMAL;
            anomaly_hit = true;
        }
    }
    if (central_result && central_result->valid) {
        score += 0.20f * clamp01(central_result->score);
        if (central_result->risk_level != AI_RISK_NORMAL) {
            reason_code |= LOCAL_AI_REASON_ZONE_RISK;
            anomaly_hit = true;
        }
    }
    if (packet->has_door_state && packet->door_state != 0U) {
        score += 0.04f;
        reason_code |= LOCAL_AI_REASON_DOOR_OPEN;
        anomaly_hit = true;
    }
    if (packet->has_battery_mv && packet->battery_mv <= 3600U) {
        score += 0.03f;
        reason_code |= LOCAL_AI_REASON_LOW_BATTERY;
    }

    if (anomaly_hit) {
        if (track->persistence_count < UINT16_MAX) {
            track->persistence_count++;
        }
    } else {
        track->persistence_count = 0;
    }

    if (track->persistence_count >= 2U) {
        score += 0.08f;
        reason_code |= LOCAL_AI_REASON_PERSISTENCE;
    }
    if (track->persistence_count >= 5U) {
        score += 0.12f;
        reason_code |= LOCAL_AI_REASON_PERSISTENCE;
    }

    rule_score = clamp01(score);
    score = rule_score;

    if (infer_trained_model(packet, central_result, &trained_score, &trained_class, trained_probs)) {
        score = clamp01((0.65f * rule_score) + (0.35f * trained_score));
        if (trained_class == LOCAL_AI_CLASS_HIGH && trained_probs[2] >= 0.55f) {
            reason_code |= LOCAL_AI_REASON_TRAINED_MODEL_HIGH;
            anomaly_hit = true;
        }
    }

    out->valid = true;
    out->score = score;
    out->reason_code = reason_code;
    out->temp_feature = temp_feature;
    out->hum_feature = hum_feature;
    out->consistency_feature = consistency_feature;
    out->persistence_count = track->persistence_count;

    if (score >= 0.74f) {
        out->risk_level = AI_RISK_HIGH;
        out->class_id = LOCAL_AI_CLASS_HIGH;
    } else if (score >= 0.44f) {
        out->risk_level = AI_RISK_WARN;
        out->class_id = LOCAL_AI_CLASS_WARN;
    }
}

const char *local_ai_model_risk_level_to_string(ai_risk_level_t risk_level)
{
    return ai_risk_level_to_string(risk_level);
}

void local_ai_model_reason_code_to_text(uint32_t reason_code, char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return;
    }

    buf[0] = '\0';
    if (reason_code == LOCAL_AI_REASON_NONE) {
        (void)snprintf(buf, buf_len, "本地模型状态稳定");
        return;
    }
    if ((reason_code & LOCAL_AI_REASON_TEMP_OUT) != 0U) {
        append_reason_text(buf, buf_len, "温度超出阈值");
    }
    if ((reason_code & LOCAL_AI_REASON_HUM_OUT) != 0U) {
        append_reason_text(buf, buf_len, "湿度超出阈值");
    }
    if ((reason_code & LOCAL_AI_REASON_ZONE_RISK) != 0U) {
        append_reason_text(buf, buf_len, "中心区域风险升高");
    }
    if ((reason_code & LOCAL_AI_REASON_CONSISTENCY_DROP) != 0U) {
        append_reason_text(buf, buf_len, "区域一致性下降");
    }
    if ((reason_code & LOCAL_AI_REASON_MULTI_POINT_ABNORMAL) != 0U) {
        append_reason_text(buf, buf_len, "多点同时异常");
    }
    if ((reason_code & LOCAL_AI_REASON_TEMP_DRIFT) != 0U) {
        append_reason_text(buf, buf_len, "温度偏离基线");
    }
    if ((reason_code & LOCAL_AI_REASON_HUM_DRIFT) != 0U) {
        append_reason_text(buf, buf_len, "湿度偏离基线");
    }
    if ((reason_code & LOCAL_AI_REASON_PERSISTENCE) != 0U) {
        append_reason_text(buf, buf_len, "异常持续存在");
    }
    if ((reason_code & LOCAL_AI_REASON_DOOR_OPEN) != 0U) {
        append_reason_text(buf, buf_len, "门磁处于打开状态");
    }
    if ((reason_code & LOCAL_AI_REASON_LOW_BATTERY) != 0U) {
        append_reason_text(buf, buf_len, "电池电压偏低");
    }
    if ((reason_code & LOCAL_AI_REASON_TRAINED_MODEL_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "训练模型判定为高风险");
    }
}

void local_ai_model_reason_detail_to_text(const local_ai_model_result_t *result,
                                          char *buf,
                                          size_t buf_len)
{
    char reason_text[224] = {0};

    if (!buf || buf_len == 0) {
        return;
    }

    buf[0] = '\0';
    if (!result || !result->valid) {
        (void)snprintf(buf, buf_len, "本地模型未启用");
        return;
    }

    local_ai_model_reason_code_to_text(result->reason_code, reason_text, sizeof(reason_text));
    (void)snprintf(buf,
                   buf_len,
                   "%s; 评分=%.2f; 温度特征=%.2f; 湿度特征=%.2f; 一致性特征=%.2f; 持续计数=%u",
                   reason_text,
                   result->score,
                   result->temp_feature,
                   result->hum_feature,
                   result->consistency_feature,
                   (unsigned)result->persistence_count);
}
