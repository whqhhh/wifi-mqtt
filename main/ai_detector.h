#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "data_parser.h"

typedef enum {
    AI_MODE_THRESHOLD = 0,
    AI_MODE_AI = 1,
    AI_MODE_HYBRID = 2,
} ai_mode_t;

typedef enum {
    AI_RISK_NORMAL = 0,
    AI_RISK_WARN = 1,
    AI_RISK_HIGH = 2,
} ai_risk_level_t;

typedef enum {
    AI_REASON_NONE = 0,
    AI_REASON_TEMP_ZSCORE = 1u << 0,
    AI_REASON_HUM_ZSCORE = 1u << 1,
    AI_REASON_TEMP_SLOPE = 1u << 2,
    AI_REASON_HUM_SLOPE = 1u << 3,
    AI_REASON_TEMP_LOW = 1u << 4,
    AI_REASON_TEMP_HIGH = 1u << 5,
    AI_REASON_HUM_LOW = 1u << 6,
    AI_REASON_HUM_HIGH = 1u << 7,
    AI_REASON_DOOR_OPEN = 1u << 8,
    AI_REASON_TEMP_PERSIST = 1u << 9,
    AI_REASON_HUM_PERSIST = 1u << 10,
    AI_REASON_DOOR_LONG_OPEN = 1u << 11,
} ai_reason_code_t;

typedef struct {
    ai_risk_level_t risk_level;
    float anomaly_score;
    uint32_t reason_code;
    float temp_deviation_c;
    float hum_deviation_rh;
    uint16_t temp_streak;
    uint16_t hum_streak;
    uint16_t door_open_streak;
    bool ai_alarm;
} ai_infer_result_t;

void ai_detector_init(void);
void ai_detector_reset(void);
void ai_detector_infer(const sensor_packet_t *packet,
                       float temp_min,
                       float temp_max,
                       float hum_min,
                       float hum_max,
                       float sensitivity,
                       ai_infer_result_t *out);

const char *ai_mode_to_string(ai_mode_t mode);
const char *ai_risk_level_to_string(ai_risk_level_t risk);
void ai_reason_code_to_text(uint32_t reason_code, char *buf, size_t buf_len);
void ai_reason_detail_to_text(const ai_infer_result_t *result, char *buf, size_t buf_len);
