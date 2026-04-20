#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ai_detector.h"
#include "central_zone_analyzer.h"
#include "data_parser.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "local_interaction.h"
#include "local_ai_model.h"

typedef struct {
    int64_t created_ms;
    sensor_packet_t packet;
    ai_infer_result_t ai_result;
    central_zone_analysis_t central_result;
    local_ai_model_result_t local_ai_result;
    ai_mode_t ai_mode;
    local_interaction_snapshot_t local_state;
    uint16_t uplink_backlog;
} intercore_sensor_frame_t;

bool intercore_bus_init(void);
bool intercore_bus_publish_sensor_frame(const intercore_sensor_frame_t *frame);
bool intercore_bus_receive_sensor_frame(intercore_sensor_frame_t *out, TickType_t wait_ticks);
uint32_t intercore_bus_drop_count(void);
