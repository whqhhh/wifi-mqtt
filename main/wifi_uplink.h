#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "data_parser.h"

typedef struct {
    bool ack_enabled;
    bool ack_waiting;
    uint16_t backlog_current;
    uint32_t ack_sent_total;
    uint32_t ack_committed_total;
    uint32_t ack_timeout_total;
    uint32_t ack_retry_total;
    uint32_t ack_drop_total;
    uint32_t backlog_quota_drop_total;
} wifi_uplink_reliability_stats_t;

void wifi_uplink_start(void);
void wifi_uplink_publish_sensor(const sensor_packet_t *packet);
void wifi_uplink_get_reliability_stats(wifi_uplink_reliability_stats_t *out);
