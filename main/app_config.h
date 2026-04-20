#pragma once

#include <stdint.h>

// ==============================
// 目标设备协议配置（与 BLE_GATT_SERVER 对齐）
// ==============================
#define CFG_PEER_NAME               "WHQ DEVICE"
#define CFG_PEER_PASSKEY            666666

#define CFG_UUID_SERVICE            0x00FF
#define CFG_UUID_CHAR_SENSOR_DATA   0xFF02
#define CFG_UUID_CHAR_TIME_SYNC     0xFF03
#define CFG_UUID_CHAR_RETRANS_REQ   0xFF04
#define CFG_UUID_CCCD               0x2902

// ==============================
// BLE 客户端行为配置
// ==============================
#define CFG_SCAN_DURATION_SECONDS   30
#define CFG_LOCAL_MTU               200
#define CFG_BLE_MAX_CONNECTIONS     2

// 指数退避重连参数（单位：毫秒）
#define CFG_RETRY_DELAY_MIN_MS      1000
#define CFG_RETRY_DELAY_MAX_MS      30000

// ==============================
// Wi-Fi 配置
// ==============================
#define CFG_WIFI_SSID               "whq123"
#define CFG_WIFI_PASSWORD           "whq06283470"
#define CFG_WIFI_MAX_RETRY          8
#define CFG_WIFI_CONNECT_TIMEOUT_MS 20000
#define CFG_NTP_SYNC_TIMEOUT_MS     15000

// ==============================
// MQTT 配置
// ==============================
// Default local broker on current LAN.
// Update this address if the PC LAN IP changes.
#define CFG_MQTT_BROKER_URI         "mqtt://192.168.249.254:1883"
#define CFG_MQTT_PUB_QOS            1
#define CFG_MQTT_PUB_RETAIN         0
#define CFG_MQTT_EVENT_PUB_QOS      1
#define CFG_MQTT_EVENT_RETAIN       0
#define CFG_CLOUD_EVENT_COOLDOWN_MS 10000

#define CFG_MQTT_STATUS_ONLINE      "{\"online\":true}"
#define CFG_MQTT_STATUS_OFFLINE     "{\"online\":false}"

// 默认阈值区间（用于设备上电后的初始控制）
#define CFG_THRESHOLD_TEMP_MIN_DEFAULT  2.0f
#define CFG_THRESHOLD_TEMP_MAX_DEFAULT  8.0f
#define CFG_THRESHOLD_HUM_MIN_DEFAULT   40.0f
#define CFG_THRESHOLD_HUM_MAX_DEFAULT   75.0f

// ==============================
// AI 检测配置（端侧轻量推理）
// ==============================
#define CFG_AI_WINDOW_SIZE              12
#define CFG_AI_BASELINE_MIN_SAMPLES     5
#define CFG_AI_STD_EPSILON              0.05f

#define CFG_AI_TEMP_Z_WARN              2.0f
#define CFG_AI_TEMP_Z_HIGH              3.5f
#define CFG_AI_HUM_Z_WARN               2.0f
#define CFG_AI_HUM_Z_HIGH               3.5f

#define CFG_AI_TEMP_SLOPE_WARN_C        0.30f
#define CFG_AI_TEMP_SLOPE_HIGH_C        0.80f
#define CFG_AI_HUM_SLOPE_WARN_RH        1.20f
#define CFG_AI_HUM_SLOPE_HIGH_RH        3.00f

#define CFG_AI_WEIGHT_ZSCORE            0.30f
#define CFG_AI_WEIGHT_SLOPE             0.20f
#define CFG_AI_WEIGHT_THRESHOLD_BOOST   0.18f
#define CFG_AI_WEIGHT_DOOR_OPEN_BOOST   0.06f
#define CFG_AI_WEIGHT_PERSIST_WARN_BOOST 0.12f
#define CFG_AI_WEIGHT_PERSIST_HIGH_BOOST 0.18f
#define CFG_AI_WEIGHT_DOOR_LONG_OPEN_BOOST 0.10f

#define CFG_AI_PERSIST_WARN_SAMPLES     3
#define CFG_AI_PERSIST_HIGH_SAMPLES     8
#define CFG_AI_DOOR_GRACE_SAMPLES       3
#define CFG_AI_DOOR_GRACE_THRESHOLD_SCALE 0.60f
#define CFG_AI_DOOR_LONG_OPEN_SAMPLES   8

#define CFG_AI_SCORE_WARN               0.45f
#define CFG_AI_SCORE_HIGH               0.75f
#define CFG_AI_SENSITIVITY_DEFAULT      0.65f

// ==============================
// 中央接收端区域二次分析配置
// ==============================
#define CFG_CENTRAL_ZONE_TRACK_MAX          8
#define CFG_CENTRAL_ZONE_FILTER_ALPHA       0.45f
#define CFG_CENTRAL_ZONE_BASELINE_ALPHA     0.18f
#define CFG_CENTRAL_ZONE_SCORE_WARN         0.42f
#define CFG_CENTRAL_ZONE_SCORE_HIGH         0.72f
#define CFG_CENTRAL_ZONE_TEMP_SPAN_WARN_C   1.20f
#define CFG_CENTRAL_ZONE_TEMP_SPAN_HIGH_C   3.50f
#define CFG_CENTRAL_ZONE_HUM_SPAN_WARN_RH   8.00f
#define CFG_CENTRAL_ZONE_HUM_SPAN_HIGH_RH   18.00f
#define CFG_CENTRAL_ZONE_TEMP_RES_WARN_C    0.80f
#define CFG_CENTRAL_ZONE_TEMP_RES_HIGH_C    2.00f
#define CFG_CENTRAL_ZONE_HUM_RES_WARN_RH    4.00f
#define CFG_CENTRAL_ZONE_HUM_RES_HIGH_RH    10.00f
#define CFG_CENTRAL_ZONE_PERSIST_WARN       2
#define CFG_CENTRAL_ZONE_PERSIST_HIGH       5
// Cross-zone short-window aggregation on central receiver.
#define CFG_CROSS_ZONE_WINDOW_MS            120000
#define CFG_CROSS_ZONE_SCORE_WARN           0.42f
#define CFG_CROSS_ZONE_SCORE_HIGH           0.72f
#define CFG_CROSS_ZONE_TEMP_DIFF_WARN_C     0.90f
#define CFG_CROSS_ZONE_TEMP_DIFF_HIGH_C     2.20f
#define CFG_CROSS_ZONE_HUM_DIFF_WARN_RH     4.50f
#define CFG_CROSS_ZONE_HUM_DIFF_HIGH_RH     11.00f
#define CFG_CROSS_ZONE_SYNC_ABN_WARN        0.25f
#define CFG_CROSS_ZONE_SYNC_ABN_HIGH        0.60f

// 本地告警输出配置（仅联动实际设备，不走网页告警）
#define CFG_ALARM_BUZZER_GPIO           2
#define CFG_ALARM_ACTIVE_LEVEL          1
#define CFG_LOCAL_MUTE_DEFAULT_SECONDS  300U
#define CFG_LOCAL_MUTE_MAX_SECONDS      86400U

// ==============================
// 上行模块配置
// ==============================
#define CFG_UPLINK_QUEUE_LEN        16
#define CFG_UPLINK_TASK_STACK       4096
#define CFG_UPLINK_TASK_PRIO        5
#define CFG_RETRANS_REQUEST_MAX_GAP 3
// Use a dedicated NVS partition for uplink backlog to avoid starving
// default NVS used by BLE/Wi-Fi config save.
#define CFG_UPLINK_BACKLOG_NVS_PARTITION "nvs_backlog"
#define CFG_UPLINK_BACKLOG_CAPACITY 64
#define CFG_UPLINK_BACKLOG_PER_SOURCE_LIMIT 24
#define CFG_UPLINK_REPLAY_BATCH     4
#define CFG_UPLINK_ACK_ENABLE       1
#define CFG_UPLINK_ACK_TIMEOUT_MS   5000
#define CFG_UPLINK_ACK_MAX_RETRY    4

// ==============================
// 双核分工配置
// ==============================
// 通信核：BLE/Wi-Fi/MQTT/上行可靠性
#define CFG_COMM_CORE_ID            0
// 显示核：预留给 LCD/LVGL（当前仅预留接口，不启用显示任务）
#define CFG_UI_CORE_ID              1
