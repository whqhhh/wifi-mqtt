#include "intercore_bus.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/queue.h"

static const char *TAG = "INTERCORE_BUS";

#define CFG_INTERCORE_SENSOR_QUEUE_LEN 16

static QueueHandle_t s_sensor_queue = NULL;
static uint32_t s_drop_count = 0;

bool intercore_bus_init(void)
{
    if (s_sensor_queue) {
        return true;
    }

    s_sensor_queue = xQueueCreate(CFG_INTERCORE_SENSOR_QUEUE_LEN, sizeof(intercore_sensor_frame_t));
    if (!s_sensor_queue) {
        ESP_LOGE(TAG, "create sensor queue failed");
        return false;
    }

    s_drop_count = 0;
    ESP_LOGI(TAG, "intercore bus ready: sensor_queue_len=%u", (unsigned)CFG_INTERCORE_SENSOR_QUEUE_LEN);
    return true;
}

bool intercore_bus_publish_sensor_frame(const intercore_sensor_frame_t *frame)
{
    intercore_sensor_frame_t dropped = {0};

    if (!frame || !s_sensor_queue) {
        return false;
    }

    if (xQueueSend(s_sensor_queue, frame, 0) == pdTRUE) {
        return true;
    }

    // Keep the queue latest-first: discard one old frame and enqueue the newest frame.
    (void)xQueueReceive(s_sensor_queue, &dropped, 0);
    if (xQueueSend(s_sensor_queue, frame, 0) == pdTRUE) {
        s_drop_count++;
        return true;
    }

    s_drop_count++;
    return false;
}

bool intercore_bus_receive_sensor_frame(intercore_sensor_frame_t *out, TickType_t wait_ticks)
{
    if (!out || !s_sensor_queue) {
        return false;
    }
    return xQueueReceive(s_sensor_queue, out, wait_ticks) == pdTRUE;
}

uint32_t intercore_bus_drop_count(void)
{
    return s_drop_count;
}
