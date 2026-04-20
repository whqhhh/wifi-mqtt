#include "cloud_ai_bridge.h"

#include <stdio.h>
#include <string.h>

static void add_tag(cJSON *arr, const char *tag)
{
    if (!arr || !tag || !tag[0]) {
        return;
    }
    cJSON_AddItemToArray(arr, cJSON_CreateString(tag));
}

static const char *priority_to_route(const char *priority)
{
    if (!priority) {
        return "local_only";
    }
    if (strcmp(priority, "urgent") == 0) {
        return "cloud_priority";
    }
    if (strcmp(priority, "high") == 0) {
        return "cloud_priority";
    }
    if (strcmp(priority, "medium") == 0) {
        return "cloud_async";
    }
    return "local_only";
}

bool cloud_ai_bridge_append_review(cJSON *root,
                                   const sensor_packet_t *packet,
                                   const ai_infer_result_t *ai_result,
                                   const local_interaction_snapshot_t *local_state,
                                   ai_mode_t mode,
                                   const threshold_config_t *threshold)
{
    cJSON *review = NULL;
    cJSON *tags = NULL;
    char summary[192] = {0};
    char action[160] = {0};
    const char *priority = "low";
    const char *trigger_type = "normal";
    bool review_needed = false;
    bool temp_over = false;
    bool hum_over = false;
    bool door_open = false;

    if (!root || !packet) {
        return false;
    }

    if (packet->has_temperature && threshold) {
        temp_over = (packet->temperature_c < threshold->temp_min) ||
                    (packet->temperature_c > threshold->temp_max);
    }
    if (packet->has_humidity && threshold) {
        hum_over = (packet->humidity_rh < threshold->hum_min) ||
                   (packet->humidity_rh > threshold->hum_max);
    }
    door_open = packet->has_door_state && (packet->door_state != 0U);

    if (ai_result && ai_result->risk_level == AI_RISK_HIGH) {
        priority = "urgent";
        trigger_type = "ai";
        review_needed = true;
    } else if (ai_result && ai_result->risk_level == AI_RISK_WARN) {
        priority = "high";
        trigger_type = "ai";
        review_needed = true;
    } else if (temp_over || hum_over) {
        priority = "medium";
        trigger_type = "threshold";
        review_needed = true;
    }

    if (mode == AI_MODE_HYBRID && review_needed) {
        trigger_type = "hybrid";
    }

    if (door_open && review_needed && strcmp(priority, "urgent") != 0) {
        priority = "high";
    }
    if (local_state && local_state->output_active && strcmp(priority, "urgent") != 0) {
        priority = "high";
        review_needed = true;
    }
    if (local_state && local_state->state == LOCAL_ALARM_STATE_ACKED && strcmp(priority, "urgent") == 0) {
        priority = "high";
    }

    if (review_needed) {
        if (temp_over && hum_over) {
            snprintf(summary, sizeof(summary), "Temp and humidity are both abnormal; cloud review is recommended");
            snprintf(action, sizeof(action), "Check refrigeration path, loading flow, and door status first");
        } else if (temp_over) {
            snprintf(summary, sizeof(summary), "Temperature anomaly detected; cloud trend review is recommended");
            snprintf(action, sizeof(action), "Check cooling equipment, cargo layout, and recent door events");
        } else if (hum_over) {
            snprintf(summary, sizeof(summary), "Humidity anomaly detected; cloud context review is recommended");
            snprintf(action, sizeof(action), "Check dehumidification, package sealing, and door-area airflow");
        } else if (ai_result && ai_result->risk_level != AI_RISK_NORMAL) {
            snprintf(summary, sizeof(summary), "Edge AI found an anomaly pattern; cross-device cloud review is recommended");
            snprintf(action, sizeof(action), "Check whether nearby devices show synchronized fluctuation");
        } else {
            snprintf(summary, sizeof(summary), "Keep this sample for later cloud review");
            snprintf(action, sizeof(action), "Continue observing and preserve the event trail");
        }
    } else {
        snprintf(summary, sizeof(summary), "Edge monitoring is enough for now; cloud review is not required");
        snprintf(action, sizeof(action), "Keep local monitoring and escalate only if anomaly persists");
    }

    review = cJSON_CreateObject();
    tags = cJSON_CreateArray();
    if (!review || !tags) {
        cJSON_Delete(review);
        cJSON_Delete(tags);
        return false;
    }

    if (temp_over) {
        add_tag(tags, packet->temperature_c < threshold->temp_min ? "temp_low" : "temp_high");
    }
    if (hum_over) {
        add_tag(tags, packet->humidity_rh < threshold->hum_min ? "hum_low" : "hum_high");
    }
    if (door_open) {
        add_tag(tags, "door_open");
    }
    if (ai_result) {
        if (ai_result->temp_streak >= 3U) {
            add_tag(tags, "temp_persist");
        }
        if (ai_result->hum_streak >= 3U) {
            add_tag(tags, "hum_persist");
        }
        if (ai_result->door_open_streak >= 3U) {
            add_tag(tags, "door_persist");
        }
    }

    cJSON_AddBoolToObject(review, "enabled", true);
    cJSON_AddBoolToObject(review, "review_needed", review_needed);
    cJSON_AddStringToObject(review, "priority", priority);
    cJSON_AddStringToObject(review, "route", priority_to_route(priority));
    cJSON_AddStringToObject(review, "scene", "cold_chain_storage");
    cJSON_AddStringToObject(review, "trigger_type", trigger_type);
    cJSON_AddStringToObject(review, "summary_text", summary);
    cJSON_AddStringToObject(review, "suggested_action", action);
    cJSON_AddItemToObject(review, "context_tags", tags);
    cJSON_AddItemToObject(root, "cloud_review", review);
    return true;
}
