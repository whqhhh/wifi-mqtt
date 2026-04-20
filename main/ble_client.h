#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "data_parser.h"

typedef void (*ble_sensor_data_cb_t)(const sensor_packet_t *packet);

void ble_client_start(ble_sensor_data_cb_t on_sensor_data);
bool ble_client_request_retransmit(uint16_t seq);
bool ble_client_request_retransmit_for_source(const char *source_id, uint16_t seq);
