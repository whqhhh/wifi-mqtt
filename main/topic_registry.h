#pragma once

#include <stdbool.h>

typedef struct {
    char device_id[20];
    char topic_telemetry[96];
    char topic_cloud_event[96];
    char topic_status[96];
    char topic_cmd[96];
    char topic_ack[96];
} topic_registry_t;

// 基于设备 MAC 生成设备 ID 和 MQTT 主题
bool topic_registry_init(topic_registry_t *out);
