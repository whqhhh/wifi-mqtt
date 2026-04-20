#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SENSOR_PAYLOAD_V2 = 2,
} sensor_payload_version_t;

typedef struct {
    uint8_t version;
    uint8_t flags;
    uint16_t seq;
    uint32_t ts_s;
    bool has_ts;

    bool has_temperature;
    bool has_humidity;
    bool has_battery_mv;
    bool has_door_state;
    bool has_accel_mg;
    bool has_light_lux;
    bool has_co2_ppm;
    bool has_voc_ppb;
    bool has_zone_key;
    bool has_source_id;
    bool has_zone_point_total;
    bool has_zone_point_abnormal;
    bool has_zone_risk_level;
    bool has_zone_score;
    bool has_zone_reason_code;
    bool has_zone_temp_min;
    bool has_zone_temp_max;
    bool has_zone_hum_min;
    bool has_zone_hum_max;
    bool has_top_abnormal_point_id;
    bool has_zone_inconsistent_point_count;
    bool has_zone_consistency_score;
    bool has_zone_temp_max_deviation;
    bool has_zone_hum_max_deviation;

    float temperature_c;
    float humidity_rh;
    uint16_t battery_mv;
    uint8_t door_state;
    int16_t accel_x_mg;
    int16_t accel_y_mg;
    int16_t accel_z_mg;
    uint16_t light_lux;
    uint16_t co2_ppm;
    uint16_t voc_ppb;
    uint8_t zone_point_total;
    uint8_t zone_point_abnormal;
    uint8_t zone_risk_level_raw;
    float zone_score;
    uint16_t zone_reason_code_raw;
    float zone_temp_min_c;
    float zone_temp_max_c;
    float zone_hum_min_rh;
    float zone_hum_max_rh;
    uint8_t top_abnormal_point_id;
    uint8_t zone_inconsistent_point_count;
    float zone_consistency_score;
    float zone_temp_max_deviation_c;
    float zone_hum_max_deviation_rh;
    char zone_key[32];
    char source_id[32];
} sensor_packet_t;

// Compatibility alias for existing code paths.
typedef sensor_packet_t sensor_measurement_t;

// Parse BLE notify payload. Supports V2 TLV only:
// [ver][flags][seq][ts][TLV...], where ver must be SENSOR_PAYLOAD_V2.
bool data_parser_parse_sensor_payload(const uint8_t *data, size_t len, sensor_packet_t *out);
