#pragma once

#include <stdbool.h>

#include "cJSON.h"

#include "ai_detector.h"
#include "local_interaction.h"
#include "mqtt_uplink.h"

bool cloud_ai_bridge_append_review(cJSON *root,
                                   const sensor_packet_t *packet,
                                   const ai_infer_result_t *ai_result,
                                   const local_interaction_snapshot_t *local_state,
                                   ai_mode_t mode,
                                   const threshold_config_t *threshold);
