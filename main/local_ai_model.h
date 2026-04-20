#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ai_detector.h"
#include "central_zone_analyzer.h"
#include "data_parser.h"

typedef enum {
    LOCAL_AI_CLASS_NORMAL = 0,
    LOCAL_AI_CLASS_WARN = 1,
    LOCAL_AI_CLASS_HIGH = 2,
} local_ai_model_class_t;

typedef enum {
    LOCAL_AI_REASON_NONE = 0,
    LOCAL_AI_REASON_TEMP_OUT = 1u << 0,
    LOCAL_AI_REASON_HUM_OUT = 1u << 1,
    LOCAL_AI_REASON_ZONE_RISK = 1u << 2,
    LOCAL_AI_REASON_CONSISTENCY_DROP = 1u << 3,
    LOCAL_AI_REASON_MULTI_POINT_ABNORMAL = 1u << 4,
    LOCAL_AI_REASON_TEMP_DRIFT = 1u << 5,
    LOCAL_AI_REASON_HUM_DRIFT = 1u << 6,
    LOCAL_AI_REASON_PERSISTENCE = 1u << 7,
    LOCAL_AI_REASON_DOOR_OPEN = 1u << 8,
    LOCAL_AI_REASON_LOW_BATTERY = 1u << 9,
    LOCAL_AI_REASON_TRAINED_MODEL_HIGH = 1u << 10,
} local_ai_model_reason_code_t;

typedef struct {
    bool valid;
    ai_risk_level_t risk_level;
    float score;
    uint8_t class_id;
    uint32_t reason_code;
    float temp_feature;
    float hum_feature;
    float consistency_feature;
    uint16_t persistence_count;
} local_ai_model_result_t;

void local_ai_model_init(void);
void local_ai_model_reset(void);
void local_ai_model_infer(const sensor_packet_t *packet,
                          const central_zone_analysis_t *central_result,
                          float temp_min,
                          float temp_max,
                          float hum_min,
                          float hum_max,
                          local_ai_model_result_t *out);

const char *local_ai_model_risk_level_to_string(ai_risk_level_t risk_level);
void local_ai_model_reason_code_to_text(uint32_t reason_code, char *buf, size_t buf_len);
void local_ai_model_reason_detail_to_text(const local_ai_model_result_t *result,
                                          char *buf,
                                          size_t buf_len);
