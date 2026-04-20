#include "topic_registry.h"

#include <stdio.h>
#include <string.h>

#include "esp_mac.h"

bool topic_registry_init(topic_registry_t *out)
{
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));

    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
        return false;
    }

    // 设备 ID 使用 MAC 后 3 字节，便于区分且长度稳定
    snprintf(out->device_id, sizeof(out->device_id),
             "ESP_%02X%02X%02X", mac[3], mac[4], mac[5]);

    snprintf(out->topic_telemetry, sizeof(out->topic_telemetry),
             "esp32/%s/telemetry", out->device_id);
    snprintf(out->topic_cloud_event, sizeof(out->topic_cloud_event),
             "esp32/%s/cloud_event", out->device_id);
    snprintf(out->topic_status, sizeof(out->topic_status),
             "esp32/%s/status", out->device_id);
    snprintf(out->topic_cmd, sizeof(out->topic_cmd),
             "esp32/%s/cmd", out->device_id);
    snprintf(out->topic_ack, sizeof(out->topic_ack),
             "esp32/%s/ack", out->device_id);

    return true;
}
