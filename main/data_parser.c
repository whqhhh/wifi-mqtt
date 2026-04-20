#include "data_parser.h"

#include <string.h>

#define TLV_TYPE_TEMP_CENTI  0x01  // int16, 0.01 C
#define TLV_TYPE_HUMI_CENTI  0x02  // uint16, 0.01 %RH
#define TLV_TYPE_BATT_MV     0x03  // uint16
#define TLV_TYPE_DOOR_STATE  0x04  // uint8
#define TLV_TYPE_ACCEL_MG    0x05  // int16 x 3
#define TLV_TYPE_LIGHT_LUX   0x06  // uint16
#define TLV_TYPE_CO2_PPM     0x07  // uint16
#define TLV_TYPE_VOC_PPB     0x08  // uint16
#define TLV_TYPE_ZONE_KEY    0x09  // utf-8 string
#define TLV_TYPE_SOURCE_ID   0x0A  // utf-8 string
#define TLV_TYPE_ZONE_POINT_TOTAL     0x20  // uint8
#define TLV_TYPE_ZONE_POINT_ABNORMAL  0x21  // uint8
#define TLV_TYPE_ZONE_RISK_LEVEL      0x22  // uint8
#define TLV_TYPE_ZONE_SCORE_CENTI     0x23  // uint16
#define TLV_TYPE_ZONE_REASON_CODE     0x24  // uint16
#define TLV_TYPE_ZONE_TEMP_MIN_CENTI  0x25  // int16, 0.01 C
#define TLV_TYPE_ZONE_TEMP_MAX_CENTI  0x26  // int16, 0.01 C
#define TLV_TYPE_ZONE_HUM_MIN_CENTI   0x27  // uint16, 0.01 %RH
#define TLV_TYPE_ZONE_HUM_MAX_CENTI   0x28  // uint16, 0.01 %RH
#define TLV_TYPE_TOP_ABNORMAL_POINT_ID 0x29 // uint8
#define TLV_TYPE_ZONE_INCONSISTENT_POINT_COUNT 0x2A // uint8
#define TLV_TYPE_ZONE_CONSISTENCY_SCORE_CENTI  0x2B // uint16
#define TLV_TYPE_ZONE_TEMP_MAX_DEV_CENTI       0x2C // uint16, 0.01 C
#define TLV_TYPE_ZONE_HUM_MAX_DEV_CENTI        0x2D // uint16, 0.01 %RH

static uint16_t u16_le(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int16_t s16_le(const uint8_t *p)
{
    return (int16_t)u16_le(p);
}

static uint32_t u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static bool parse_v2_tlv(const uint8_t *data, size_t len, sensor_packet_t *out)
{
    if (len < 8 || data[0] != SENSOR_PAYLOAD_V2) {
        return false;
    }

    out->version = SENSOR_PAYLOAD_V2;
    out->flags = data[1];
    out->seq = u16_le(&data[2]);
    out->ts_s = u32_le(&data[4]);
    out->has_ts = true;

    bool has_any_metric = false;
    size_t i = 8;
    while (i + 2 <= len) {
        uint8_t type = data[i++];
        uint8_t vlen = data[i++];
        if (i + vlen > len) {
            return false;
        }

        const uint8_t *val = &data[i];
        switch (type) {
        case TLV_TYPE_TEMP_CENTI:
            if (vlen == 2) {
                out->has_temperature = true;
                out->temperature_c = (float)s16_le(val) / 100.0f;
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_HUMI_CENTI:
            if (vlen == 2) {
                out->has_humidity = true;
                out->humidity_rh = (float)u16_le(val) / 100.0f;
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_BATT_MV:
            if (vlen == 2) {
                out->has_battery_mv = true;
                out->battery_mv = u16_le(val);
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_DOOR_STATE:
            if (vlen == 1) {
                out->has_door_state = true;
                out->door_state = val[0] ? 1 : 0;
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_ACCEL_MG:
            if (vlen == 6) {
                out->has_accel_mg = true;
                out->accel_x_mg = s16_le(&val[0]);
                out->accel_y_mg = s16_le(&val[2]);
                out->accel_z_mg = s16_le(&val[4]);
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_LIGHT_LUX:
            if (vlen == 2) {
                out->has_light_lux = true;
                out->light_lux = u16_le(val);
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_CO2_PPM:
            if (vlen == 2) {
                out->has_co2_ppm = true;
                out->co2_ppm = u16_le(val);
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_VOC_PPB:
            if (vlen == 2) {
                out->has_voc_ppb = true;
                out->voc_ppb = u16_le(val);
                has_any_metric = true;
            }
            break;
        case TLV_TYPE_ZONE_KEY:
            if (vlen > 0) {
                size_t copy_len = vlen < sizeof(out->zone_key) ? vlen : sizeof(out->zone_key) - 1;
                out->has_zone_key = true;
                memcpy(out->zone_key, val, copy_len);
                out->zone_key[copy_len] = '\0';
            }
            break;
        case TLV_TYPE_SOURCE_ID:
            if (vlen > 0) {
                size_t copy_len = vlen < sizeof(out->source_id) ? vlen : sizeof(out->source_id) - 1;
                out->has_source_id = true;
                memcpy(out->source_id, val, copy_len);
                out->source_id[copy_len] = '\0';
            }
            break;
        case TLV_TYPE_ZONE_POINT_TOTAL:
            if (vlen == 1) {
                out->has_zone_point_total = true;
                out->zone_point_total = val[0];
            }
            break;
        case TLV_TYPE_ZONE_POINT_ABNORMAL:
            if (vlen == 1) {
                out->has_zone_point_abnormal = true;
                out->zone_point_abnormal = val[0];
            }
            break;
        case TLV_TYPE_ZONE_RISK_LEVEL:
            if (vlen == 1) {
                out->has_zone_risk_level = true;
                out->zone_risk_level_raw = val[0];
            }
            break;
        case TLV_TYPE_ZONE_SCORE_CENTI:
            if (vlen == 2) {
                out->has_zone_score = true;
                out->zone_score = (float)u16_le(val) / 100.0f;
            }
            break;
        case TLV_TYPE_ZONE_REASON_CODE:
            if (vlen == 2) {
                out->has_zone_reason_code = true;
                out->zone_reason_code_raw = u16_le(val);
            }
            break;
        case TLV_TYPE_ZONE_TEMP_MIN_CENTI:
            if (vlen == 2) {
                out->has_zone_temp_min = true;
                out->zone_temp_min_c = (float)s16_le(val) / 100.0f;
            }
            break;
        case TLV_TYPE_ZONE_TEMP_MAX_CENTI:
            if (vlen == 2) {
                out->has_zone_temp_max = true;
                out->zone_temp_max_c = (float)s16_le(val) / 100.0f;
            }
            break;
        case TLV_TYPE_ZONE_HUM_MIN_CENTI:
            if (vlen == 2) {
                out->has_zone_hum_min = true;
                out->zone_hum_min_rh = (float)u16_le(val) / 100.0f;
            }
            break;
        case TLV_TYPE_ZONE_HUM_MAX_CENTI:
            if (vlen == 2) {
                out->has_zone_hum_max = true;
                out->zone_hum_max_rh = (float)u16_le(val) / 100.0f;
            }
            break;
        case TLV_TYPE_TOP_ABNORMAL_POINT_ID:
            if (vlen == 1) {
                out->has_top_abnormal_point_id = true;
                out->top_abnormal_point_id = val[0];
            }
            break;
        case TLV_TYPE_ZONE_INCONSISTENT_POINT_COUNT:
            if (vlen == 1) {
                out->has_zone_inconsistent_point_count = true;
                out->zone_inconsistent_point_count = val[0];
            }
            break;
        case TLV_TYPE_ZONE_CONSISTENCY_SCORE_CENTI:
            if (vlen == 2) {
                out->has_zone_consistency_score = true;
                out->zone_consistency_score = (float)u16_le(val) / 100.0f;
            }
            break;
        case TLV_TYPE_ZONE_TEMP_MAX_DEV_CENTI:
            if (vlen == 2) {
                out->has_zone_temp_max_deviation = true;
                out->zone_temp_max_deviation_c = (float)u16_le(val) / 100.0f;
            }
            break;
        case TLV_TYPE_ZONE_HUM_MAX_DEV_CENTI:
            if (vlen == 2) {
                out->has_zone_hum_max_deviation = true;
                out->zone_hum_max_deviation_rh = (float)u16_le(val) / 100.0f;
            }
            break;
        default:
            // Unknown type is forward-compatible, skip.
            break;
        }

        i += vlen;
    }

    return has_any_metric;
}

bool data_parser_parse_sensor_payload(const uint8_t *data, size_t len, sensor_packet_t *out)
{
    if (!data || !out || len < 8) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    return parse_v2_tlv(data, len, out);
}
