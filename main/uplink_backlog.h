#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ai_detector.h"
#include "central_zone_analyzer.h"
#include "data_parser.h"
#include "local_ai_model.h"

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    sensor_packet_t packet;
    ai_infer_result_t ai_result;
    central_zone_analysis_t central_result;
    local_ai_model_result_t local_ai_result;
    uint8_t mode;
    uint8_t reserved_bytes[3];
} uplink_backlog_record_t;

bool uplink_backlog_init(void);
bool uplink_backlog_push(const uplink_backlog_record_t *record);
bool uplink_backlog_peek(uplink_backlog_record_t *out);
bool uplink_backlog_pop(void);
uint16_t uplink_backlog_size(void);
bool uplink_backlog_count_for_source(const char *source_id, uint16_t *out_count, uint16_t *out_total);
