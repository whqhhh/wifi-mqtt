#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "ai_detector.h"
#include "central_zone_analyzer.h"
#include "data_parser.h"
#include "local_ai_model.h"
#include "topic_registry.h"

typedef struct {
    float temp_min;
    float temp_max;
    float hum_min;
    float hum_max;
} threshold_config_t;

bool mqtt_uplink_start(const topic_registry_t *topics);

bool mqtt_uplink_publish_telemetry(const sensor_packet_t *packet,
                                   const ai_infer_result_t *ai_result,
                                   const central_zone_analysis_t *central_result,
                                   const local_ai_model_result_t *local_ai_result,
                                   ai_mode_t mode);

bool mqtt_uplink_is_connected(void);
bool mqtt_uplink_get_threshold_config(threshold_config_t *out);
bool mqtt_uplink_get_ai_mode(ai_mode_t *out);
bool mqtt_uplink_get_ai_sensitivity(float *out);
bool mqtt_uplink_receive_ack(char *source_id, size_t source_id_len, uint16_t *seq);
