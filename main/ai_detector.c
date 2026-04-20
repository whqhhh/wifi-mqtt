#include "ai_detector.h"

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"

typedef struct {
    float values[CFG_AI_WINDOW_SIZE];
    uint8_t count;
    uint8_t head;
    float last_value;
    bool has_last;
} ai_channel_history_t;

typedef struct {
    ai_channel_history_t temp;
    ai_channel_history_t hum;
    uint16_t temp_over_streak;
    uint16_t hum_over_streak;
    uint16_t door_open_streak;
} ai_state_t;

static ai_state_t s_state = {0};

static float clamp01(float v)
{
    if (v < 0.0f) {
        return 0.0f;
    }
    if (v > 1.0f) {
        return 1.0f;
    }
    return v;
}

static void history_push(ai_channel_history_t *hist, float value)
{
    if (!hist) {
        return;
    }

    hist->values[hist->head] = value;
    hist->head = (uint8_t)((hist->head + 1U) % CFG_AI_WINDOW_SIZE);
    if (hist->count < CFG_AI_WINDOW_SIZE) {
        hist->count++;
    }
}

static void history_mean_std(const ai_channel_history_t *hist, float *mean_out, float *std_out)
{
    float mean = 0.0f;
    float std = 0.0f;

    if (!hist || hist->count == 0) {
        if (mean_out) {
            *mean_out = 0.0f;
        }
        if (std_out) {
            *std_out = 0.0f;
        }
        return;
    }

    float sum = 0.0f;
    for (uint8_t i = 0; i < hist->count; ++i) {
        sum += hist->values[i];
    }
    mean = sum / (float)hist->count;

    float var = 0.0f;
    for (uint8_t i = 0; i < hist->count; ++i) {
        float d = hist->values[i] - mean;
        var += d * d;
    }
    var /= (float)hist->count;
    std = sqrtf(var);

    if (mean_out) {
        *mean_out = mean;
    }
    if (std_out) {
        *std_out = std;
    }
}

static float score_from_range(float value, float warn, float high)
{
    if (high <= warn) {
        return value >= high ? 1.0f : 0.0f;
    }
    return clamp01((value - warn) / (high - warn));
}

static void score_channel(const ai_channel_history_t *hist,
                          bool has_value,
                          float value,
                          float z_warn,
                          float z_high,
                          float slope_warn,
                          float slope_high,
                          uint32_t z_reason,
                          uint32_t slope_reason,
                          float *score_acc,
                          uint32_t *reason_code)
{
    if (!hist || !has_value || !score_acc || !reason_code) {
        return;
    }

    if (hist->count >= CFG_AI_BASELINE_MIN_SAMPLES) {
        float mean = 0.0f;
        float std = 0.0f;
        history_mean_std(hist, &mean, &std);
        if (std < CFG_AI_STD_EPSILON) {
            std = CFG_AI_STD_EPSILON;
        }

        float z = fabsf((value - mean) / std);
        float z_score = score_from_range(z, z_warn, z_high);
        *score_acc += CFG_AI_WEIGHT_ZSCORE * z_score;
        if (z_score > 0.0f) {
            *reason_code |= z_reason;
        }
    }

    if (hist->has_last) {
        float slope = fabsf(value - hist->last_value);
        float slope_score = score_from_range(slope, slope_warn, slope_high);
        *score_acc += CFG_AI_WEIGHT_SLOPE * slope_score;
        if (slope_score > 0.0f) {
            *reason_code |= slope_reason;
        }
    }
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
    } else {
        (void)snprintf(buf, buf_len, "%s", text);
    }
}
static void append_reason_fmt(char *buf, size_t buf_len, const char *fmt, ...)
{
    char tmp[96] = {0};
    va_list args;

    if (!buf || buf_len == 0 || !fmt) {
        return;
    }

    va_start(args, fmt);
    (void)vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    append_reason_text(buf, buf_len, tmp);
}

void ai_detector_init(void)
{
    ai_detector_reset();
}

void ai_detector_reset(void)
{
    memset(&s_state, 0, sizeof(s_state));
}

void ai_detector_infer(const sensor_packet_t *packet,
                       float temp_min,
                       float temp_max,
                       float hum_min,
                       float hum_max,
                       float sensitivity,
                       ai_infer_result_t *out)
{
    bool temp_low = false;
    bool temp_high = false;
    bool hum_low = false;
    bool hum_high = false;
    bool over_temp = false;
    bool over_hum = false;
    bool door_open = false;
    float score = 0.0f;
    float threshold_weight = CFG_AI_WEIGHT_THRESHOLD_BOOST;
    uint32_t reasons = AI_REASON_NONE;

    if (!out) {
        return;
    }

    memset(out, 0, sizeof(*out));
    out->risk_level = AI_RISK_NORMAL;

    if (!packet) {
        return;
    }

    if (packet->has_temperature) {
        if (packet->temperature_c < temp_min) {
            temp_low = true;
            out->temp_deviation_c = temp_min - packet->temperature_c;
        } else if (packet->temperature_c > temp_max) {
            temp_high = true;
            out->temp_deviation_c = packet->temperature_c - temp_max;
        }
    }

    if (packet->has_humidity) {
        if (packet->humidity_rh < hum_min) {
            hum_low = true;
            out->hum_deviation_rh = hum_min - packet->humidity_rh;
        } else if (packet->humidity_rh > hum_max) {
            hum_high = true;
            out->hum_deviation_rh = packet->humidity_rh - hum_max;
        }
    }

    over_temp = temp_low || temp_high;
    over_hum = hum_low || hum_high;
    door_open = packet->has_door_state && (packet->door_state != 0);

    score_channel(&s_state.temp,
                  packet->has_temperature,
                  packet->temperature_c,
                  CFG_AI_TEMP_Z_WARN,
                  CFG_AI_TEMP_Z_HIGH,
                  CFG_AI_TEMP_SLOPE_WARN_C,
                  CFG_AI_TEMP_SLOPE_HIGH_C,
                  AI_REASON_TEMP_ZSCORE,
                  AI_REASON_TEMP_SLOPE,
                  &score,
                  &reasons);

    score_channel(&s_state.hum,
                  packet->has_humidity,
                  packet->humidity_rh,
                  CFG_AI_HUM_Z_WARN,
                  CFG_AI_HUM_Z_HIGH,
                  CFG_AI_HUM_SLOPE_WARN_RH,
                  CFG_AI_HUM_SLOPE_HIGH_RH,
                  AI_REASON_HUM_ZSCORE,
                  AI_REASON_HUM_SLOPE,
                  &score,
                  &reasons);

    if (over_temp) {
        if (s_state.temp_over_streak < UINT16_MAX) {
            s_state.temp_over_streak++;
        }
    } else {
        s_state.temp_over_streak = 0;
    }

    if (over_hum) {
        if (s_state.hum_over_streak < UINT16_MAX) {
            s_state.hum_over_streak++;
        }
    } else {
        s_state.hum_over_streak = 0;
    }

    if (door_open) {
        if (s_state.door_open_streak < UINT16_MAX) {
            s_state.door_open_streak++;
        }
    } else {
        s_state.door_open_streak = 0;
    }

    if (door_open && s_state.door_open_streak <= CFG_AI_DOOR_GRACE_SAMPLES) {
        threshold_weight *= CFG_AI_DOOR_GRACE_THRESHOLD_SCALE;
    }

    if (temp_low) {
        score += threshold_weight;
        reasons |= AI_REASON_TEMP_LOW;
    }
    if (temp_high) {
        score += threshold_weight;
        reasons |= AI_REASON_TEMP_HIGH;
    }
    if (hum_low) {
        score += threshold_weight;
        reasons |= AI_REASON_HUM_LOW;
    }
    if (hum_high) {
        score += threshold_weight;
        reasons |= AI_REASON_HUM_HIGH;
    }

    if (s_state.temp_over_streak >= CFG_AI_PERSIST_WARN_SAMPLES) {
        score += CFG_AI_WEIGHT_PERSIST_WARN_BOOST;
        reasons |= AI_REASON_TEMP_PERSIST;
    }
    if (s_state.hum_over_streak >= CFG_AI_PERSIST_WARN_SAMPLES) {
        score += CFG_AI_WEIGHT_PERSIST_WARN_BOOST;
        reasons |= AI_REASON_HUM_PERSIST;
    }

    if (s_state.temp_over_streak >= CFG_AI_PERSIST_HIGH_SAMPLES) {
        score += CFG_AI_WEIGHT_PERSIST_HIGH_BOOST;
        reasons |= AI_REASON_TEMP_PERSIST;
    }
    if (s_state.hum_over_streak >= CFG_AI_PERSIST_HIGH_SAMPLES) {
        score += CFG_AI_WEIGHT_PERSIST_HIGH_BOOST;
        reasons |= AI_REASON_HUM_PERSIST;
    }

    if (door_open) {
        score += CFG_AI_WEIGHT_DOOR_OPEN_BOOST;
        reasons |= AI_REASON_DOOR_OPEN;
    }
    if (s_state.door_open_streak >= CFG_AI_DOOR_LONG_OPEN_SAMPLES) {
        score += CFG_AI_WEIGHT_DOOR_LONG_OPEN_BOOST;
        reasons |= AI_REASON_DOOR_LONG_OPEN;
    }

    out->temp_streak = s_state.temp_over_streak;
    out->hum_streak = s_state.hum_over_streak;
    out->door_open_streak = s_state.door_open_streak;

    if (packet->has_temperature) {
        history_push(&s_state.temp, packet->temperature_c);
        s_state.temp.last_value = packet->temperature_c;
        s_state.temp.has_last = true;
    }
    if (packet->has_humidity) {
        history_push(&s_state.hum, packet->humidity_rh);
        s_state.hum.last_value = packet->humidity_rh;
        s_state.hum.has_last = true;
    }

    if (sensitivity < 0.0f) {
        sensitivity = 0.0f;
    } else if (sensitivity > 1.0f) {
        sensitivity = 1.0f;
    }

    {
        float threshold_scale = 1.2f - (0.6f * sensitivity);
        float warn_threshold = CFG_AI_SCORE_WARN * threshold_scale;
        float high_threshold = CFG_AI_SCORE_HIGH * threshold_scale;

        out->anomaly_score = clamp01(score);
        out->reason_code = reasons;

        if (out->anomaly_score >= high_threshold) {
            out->risk_level = AI_RISK_HIGH;
        } else if (out->anomaly_score >= warn_threshold) {
            out->risk_level = AI_RISK_WARN;
        } else {
            out->risk_level = AI_RISK_NORMAL;
        }
    }

    out->ai_alarm = (out->risk_level != AI_RISK_NORMAL);
}

const char *ai_mode_to_string(ai_mode_t mode)
{
    switch (mode) {
    case AI_MODE_THRESHOLD:
        return "threshold";
    case AI_MODE_AI:
        return "ai";
    case AI_MODE_HYBRID:
        return "hybrid";
    default:
        return "unknown";
    }
}

const char *ai_risk_level_to_string(ai_risk_level_t risk)
{
    switch (risk) {
    case AI_RISK_NORMAL:
        return "normal";
    case AI_RISK_WARN:
        return "warn";
    case AI_RISK_HIGH:
        return "high";
    default:
        return "unknown";
    }
}

void ai_reason_code_to_text(uint32_t reason_code, char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return;
    }

    buf[0] = '\0';
    if (reason_code == AI_REASON_NONE) {
        (void)snprintf(buf, buf_len, "无异常");
        return;
    }

    if ((reason_code & AI_REASON_TEMP_LOW) != 0U) {
        append_reason_text(buf, buf_len, "温度低于下限");
    }
    if ((reason_code & AI_REASON_TEMP_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "温度高于上限");
    }
    if ((reason_code & AI_REASON_HUM_LOW) != 0U) {
        append_reason_text(buf, buf_len, "湿度低于下限");
    }
    if ((reason_code & AI_REASON_HUM_HIGH) != 0U) {
        append_reason_text(buf, buf_len, "湿度高于上限");
    }
    if ((reason_code & AI_REASON_TEMP_PERSIST) != 0U) {
        append_reason_text(buf, buf_len, "温度持续异常");
    }
    if ((reason_code & AI_REASON_HUM_PERSIST) != 0U) {
        append_reason_text(buf, buf_len, "湿度持续异常");
    }
    if ((reason_code & AI_REASON_TEMP_ZSCORE) != 0U) {
        append_reason_text(buf, buf_len, "温度偏离近期基线");
    }
    if ((reason_code & AI_REASON_HUM_ZSCORE) != 0U) {
        append_reason_text(buf, buf_len, "湿度偏离近期基线");
    }
    if ((reason_code & AI_REASON_TEMP_SLOPE) != 0U) {
        append_reason_text(buf, buf_len, "温度变化过快");
    }
    if ((reason_code & AI_REASON_HUM_SLOPE) != 0U) {
        append_reason_text(buf, buf_len, "湿度变化过快");
    }
    if ((reason_code & AI_REASON_DOOR_OPEN) != 0U) {
        append_reason_text(buf, buf_len, "门磁打开");
    }
    if ((reason_code & AI_REASON_DOOR_LONG_OPEN) != 0U) {
        append_reason_text(buf, buf_len, "门磁长时间打开");
    }

    if (buf[0] == '\0') {
        (void)snprintf(buf, buf_len, "未知原因");
    }
}

void ai_reason_detail_to_text(const ai_infer_result_t *result, char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return;
    }

    buf[0] = '\0';
    if (!result || result->reason_code == AI_REASON_NONE) {
        (void)snprintf(buf, buf_len, "无异常");
        return;
    }

    if ((result->reason_code & AI_REASON_TEMP_LOW) != 0U) {
        append_reason_fmt(buf, buf_len, "温度低于下限 %.2f°C", result->temp_deviation_c);
    }
    if ((result->reason_code & AI_REASON_TEMP_HIGH) != 0U) {
        append_reason_fmt(buf, buf_len, "温度高于上限 %.2f°C", result->temp_deviation_c);
    }
    if ((result->reason_code & AI_REASON_HUM_LOW) != 0U) {
        append_reason_fmt(buf, buf_len, "湿度低于下限 %.2f%%RH", result->hum_deviation_rh);
    }
    if ((result->reason_code & AI_REASON_HUM_HIGH) != 0U) {
        append_reason_fmt(buf, buf_len, "湿度高于上限 %.2f%%RH", result->hum_deviation_rh);
    }
    if ((result->reason_code & AI_REASON_TEMP_PERSIST) != 0U) {
        append_reason_fmt(buf, buf_len, "温度异常持续 %u 个采样", result->temp_streak);
    }
    if ((result->reason_code & AI_REASON_HUM_PERSIST) != 0U) {
        append_reason_fmt(buf, buf_len, "湿度异常持续 %u 个采样", result->hum_streak);
    }
    if ((result->reason_code & AI_REASON_TEMP_ZSCORE) != 0U) {
        append_reason_text(buf, buf_len, "温度偏离近期基线");
    }
    if ((result->reason_code & AI_REASON_HUM_ZSCORE) != 0U) {
        append_reason_text(buf, buf_len, "湿度偏离近期基线");
    }
    if ((result->reason_code & AI_REASON_TEMP_SLOPE) != 0U) {
        append_reason_text(buf, buf_len, "温度变化过快");
    }
    if ((result->reason_code & AI_REASON_HUM_SLOPE) != 0U) {
        append_reason_text(buf, buf_len, "湿度变化过快");
    }
    if ((result->reason_code & AI_REASON_DOOR_OPEN) != 0U) {
        append_reason_text(buf, buf_len, "门磁打开");
    }
    if ((result->reason_code & AI_REASON_DOOR_LONG_OPEN) != 0U) {
        append_reason_fmt(buf, buf_len, "门磁打开持续 %u 个采样", result->door_open_streak);
    }

    if (buf[0] == '\0') {
        (void)snprintf(buf, buf_len, "未知原因");
    }
}
