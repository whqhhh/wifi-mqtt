#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ai_detector.h"
#include "data_parser.h"

typedef enum {
    CENTRAL_ZONE_REASON_NONE = 0,
    CENTRAL_ZONE_REASON_DATA_RANGE = 1u << 0,
    CENTRAL_ZONE_REASON_TEMP_OUT = 1u << 1,
    CENTRAL_ZONE_REASON_HUM_OUT = 1u << 2,
    CENTRAL_ZONE_REASON_MULTI_POINT_ABNORMAL = 1u << 3,
    CENTRAL_ZONE_REASON_TEMP_SPAN_HIGH = 1u << 4,
    CENTRAL_ZONE_REASON_HUM_SPAN_HIGH = 1u << 5,
    CENTRAL_ZONE_REASON_TEMP_RESIDUAL = 1u << 6,
    CENTRAL_ZONE_REASON_HUM_RESIDUAL = 1u << 7,
    CENTRAL_ZONE_REASON_GATEWAY_WARN = 1u << 8,
    CENTRAL_ZONE_REASON_GATEWAY_HIGH = 1u << 9,
    CENTRAL_ZONE_REASON_PERSISTENCE = 1u << 10,
    CENTRAL_ZONE_REASON_DOOR_OPEN = 1u << 11,
    CENTRAL_ZONE_REASON_ZONE_INCONSISTENT = 1u << 12,
    CENTRAL_ZONE_REASON_TEMP_DEV_HIGH = 1u << 13,
    CENTRAL_ZONE_REASON_HUM_DEV_HIGH = 1u << 14,
    CENTRAL_ZONE_REASON_CROSS_ZONE_TEMP_GRADIENT = 1u << 15,
    CENTRAL_ZONE_REASON_CROSS_ZONE_HUM_GRADIENT = 1u << 16,
    CENTRAL_ZONE_REASON_CROSS_ZONE_SYNC_ABNORMAL = 1u << 17,
    CENTRAL_ZONE_REASON_CROSS_ZONE_PEER_RISK = 1u << 18,
} central_zone_reason_code_t;

typedef struct {
    bool valid;
    bool review_needed;
    bool data_quality_ok;
    ai_risk_level_t risk_level;
    float score;
    uint32_t reason_code;
    float abnormal_ratio;
    float temp_span_c;
    float hum_span_rh;
    float temp_residual_c;
    float hum_residual_rh;
    uint16_t persistence_count;
    uint8_t gateway_risk_level_raw;
    bool cross_zone_ready;
    ai_risk_level_t cross_zone_risk_level;
    float cross_zone_score;
    uint32_t cross_zone_reason_code;
    uint8_t cross_zone_peer_count;
    float cross_zone_temp_delta_c;
    float cross_zone_hum_delta_rh;
    float cross_zone_abnormal_sync;
} central_zone_analysis_t;

void central_zone_analyzer_init(void);
void central_zone_analyzer_reset(void);
void central_zone_analyzer_infer(const sensor_packet_t *packet,
                                 float temp_min,
                                 float temp_max,
                                 float hum_min,
                                 float hum_max,
                                 central_zone_analysis_t *out);

const char *central_zone_risk_level_to_string(ai_risk_level_t risk_level);
void central_zone_reason_code_to_text(uint32_t reason_code, char *buf, size_t buf_len);
void central_zone_reason_detail_to_text(const central_zone_analysis_t *result,
                                        char *buf,
                                        size_t buf_len);
