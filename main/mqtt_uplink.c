#include "mqtt_uplink.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "mqtt_client.h"

#include "app_config.h"
#include "central_zone_analyzer.h"
#include "cloud_ai_bridge.h"
#include "local_interaction.h"
#include "wifi_uplink.h"

static const char *TAG = "MQTT_UPLINK";

static esp_mqtt_client_handle_t s_client = NULL;
static topic_registry_t s_topics = {0};
static bool s_connected = false;
static QueueHandle_t s_ack_queue = NULL;
static threshold_config_t s_threshold = {
    .temp_min = CFG_THRESHOLD_TEMP_MIN_DEFAULT,
    .temp_max = CFG_THRESHOLD_TEMP_MAX_DEFAULT,
    .hum_min = CFG_THRESHOLD_HUM_MIN_DEFAULT,
    .hum_max = CFG_THRESHOLD_HUM_MAX_DEFAULT,
};
static ai_mode_t s_ai_mode = AI_MODE_HYBRID;
static float s_ai_sensitivity = CFG_AI_SENSITIVITY_DEFAULT;
static char s_policy_id[32] = "default_cold_chain";
static int32_t s_policy_version = 1;
static int64_t s_policy_updated_ms = 0;
static int64_t s_last_cloud_event_ms = 0;
static uint32_t s_last_cloud_event_reason_code = 0;
static ai_risk_level_t s_last_cloud_event_risk = AI_RISK_NORMAL;
static char s_last_cloud_event_source_id[32] = {0};
static int64_t s_last_cloud_skip_log_ms = 0;

typedef struct {
    char source_id[32];
    uint16_t seq;
} uplink_ack_t;

typedef struct {
    char policy_id[32];
    int32_t policy_version;
    threshold_config_t threshold;
    float ai_sensitivity;
    bool has_mute_duration;
    uint32_t mute_duration_s;
} apply_policy_cmd_t;

static bool should_publish_cloud_event(const ai_infer_result_t *ai_result,
                                       const sensor_packet_t *packet,
                                       const cJSON *cloud_review,
                                       int64_t now_ms)
{
    const cJSON *review_needed = NULL;
    const char *source_id = "__legacy__";

    if (!ai_result || !cloud_review || !packet) {
        return false;
    }
    if (packet->has_source_id && packet->source_id[0] != '\0') {
        source_id = packet->source_id;
    }

    review_needed = cJSON_GetObjectItemCaseSensitive(cloud_review, "review_needed");
    if (!cJSON_IsBool(review_needed)) {
        return false;
    }
    if (!cJSON_IsTrue(review_needed)) {
        return false;
    }

    if (ai_result->reason_code != s_last_cloud_event_reason_code ||
        ai_result->risk_level != s_last_cloud_event_risk ||
        strcmp(source_id, s_last_cloud_event_source_id) != 0) {
        return true;
    }

    return (now_ms - s_last_cloud_event_ms) >= CFG_CLOUD_EVENT_COOLDOWN_MS;
}

static void log_cloud_event_skip(const sensor_packet_t *packet,
                                 const ai_infer_result_t *ai_result,
                                 const cJSON *cloud_review,
                                 int64_t now_ms)
{
    const cJSON *review_needed = NULL;
    const cJSON *priority = NULL;
    const cJSON *trigger_type = NULL;
    const char *source_id = "--";
    bool dedupe_block = false;
    int64_t cooldown_left_ms = 0;

    if ((now_ms - s_last_cloud_skip_log_ms) < 5000) {
        return;
    }
    s_last_cloud_skip_log_ms = now_ms;

    if (packet && packet->has_source_id && packet->source_id[0] != '\0') {
        source_id = packet->source_id;
    }

    if (!ai_result || !cloud_review) {
        ESP_LOGI(TAG, "cloud_event skip: source=%s reason=missing_ai_or_review", source_id);
        return;
    }

    review_needed = cJSON_GetObjectItemCaseSensitive(cloud_review, "review_needed");
    priority = cJSON_GetObjectItemCaseSensitive(cloud_review, "priority");
    trigger_type = cJSON_GetObjectItemCaseSensitive(cloud_review, "trigger_type");
    if (!cJSON_IsBool(review_needed)) {
        ESP_LOGI(TAG, "cloud_event skip: source=%s reason=review_needed_missing", source_id);
        return;
    }
    if (!cJSON_IsTrue(review_needed)) {
        ESP_LOGI(TAG,
                 "cloud_event skip: source=%s review_needed=false risk=%s score=%.2f",
                 source_id,
                 ai_risk_level_to_string(ai_result->risk_level),
                 ai_result->anomaly_score);
        return;
    }

    dedupe_block = (ai_result->reason_code == s_last_cloud_event_reason_code) &&
                   (ai_result->risk_level == s_last_cloud_event_risk) &&
                   (strcmp(source_id, s_last_cloud_event_source_id) == 0) &&
                   ((now_ms - s_last_cloud_event_ms) < CFG_CLOUD_EVENT_COOLDOWN_MS);
    cooldown_left_ms = CFG_CLOUD_EVENT_COOLDOWN_MS - (now_ms - s_last_cloud_event_ms);
    if (dedupe_block) {
        ESP_LOGI(TAG,
                 "cloud_event skip: source=%s reason=cooldown_left_ms=%lld priority=%s trigger=%s reason_code=%" PRIu32,
                 source_id,
                 (long long)(cooldown_left_ms > 0 ? cooldown_left_ms : 0),
                 cJSON_IsString(priority) && priority->valuestring ? priority->valuestring : "--",
                 cJSON_IsString(trigger_type) && trigger_type->valuestring ? trigger_type->valuestring : "--",
                 ai_result->reason_code);
        return;
    }

    ESP_LOGI(TAG,
             "cloud_event ready: source=%s priority=%s trigger=%s risk=%s score=%.2f reason_code=%" PRIu32,
             source_id,
             cJSON_IsString(priority) && priority->valuestring ? priority->valuestring : "--",
             cJSON_IsString(trigger_type) && trigger_type->valuestring ? trigger_type->valuestring : "--",
             ai_risk_level_to_string(ai_result->risk_level),
             ai_result->anomaly_score,
             ai_result->reason_code);
}

static bool publish_cloud_event(cJSON *telemetry_root,
                                const sensor_packet_t *packet,
                                const ai_infer_result_t *ai_result,
                                int64_t ts_ms)
{
    cJSON *event_root = NULL;
    char *payload = NULL;
    int msg_id = -1;
    int64_t now_ms = esp_timer_get_time() / 1000;
    cJSON *cloud_review = cJSON_GetObjectItemCaseSensitive(telemetry_root, "cloud_review");

    if (!telemetry_root || !ai_result || !cloud_review) {
        return false;
    }
    if (!should_publish_cloud_event(ai_result, packet, cloud_review, now_ms)) {
        log_cloud_event_skip(packet, ai_result, cloud_review, now_ms);
        return false;
    }

    event_root = cJSON_Duplicate(telemetry_root, true);
    if (!event_root) {
        return false;
    }

    cJSON_AddStringToObject(event_root, "event_type", "cloud_review_request");
    cJSON_AddNumberToObject(event_root, "event_ts", (double)now_ms);
    cJSON_AddNumberToObject(event_root, "source_ts", (double)ts_ms);

    payload = cJSON_PrintUnformatted(event_root);
    cJSON_Delete(event_root);
    if (!payload) {
        return false;
    }

    msg_id = esp_mqtt_client_publish(
        s_client,
        s_topics.topic_cloud_event,
        payload,
        0,
        CFG_MQTT_EVENT_PUB_QOS,
        CFG_MQTT_EVENT_RETAIN
    );
    cJSON_free(payload);
    if (msg_id < 0) {
        ESP_LOGW(TAG, "mqtt cloud_event publish failed");
        return false;
    }

    s_last_cloud_event_ms = now_ms;
    s_last_cloud_event_reason_code = ai_result->reason_code;
    s_last_cloud_event_risk = ai_result->risk_level;
    if (packet && packet->has_source_id && packet->source_id[0] != '\0') {
        snprintf(s_last_cloud_event_source_id, sizeof(s_last_cloud_event_source_id), "%s", packet->source_id);
    } else {
        snprintf(s_last_cloud_event_source_id, sizeof(s_last_cloud_event_source_id), "%s", "__legacy__");
    }
    ESP_LOGI(TAG, "cloud_event published -> %s", s_topics.topic_cloud_event);
    return true;
}

static bool parse_threshold_cmd(cJSON *root, threshold_config_t *out)
{
    cJSON *temp_min = NULL;
    cJSON *temp_max = NULL;
    cJSON *hum_min = NULL;
    cJSON *hum_max = NULL;
    float t_min = 0.0f;
    float t_max = 0.0f;
    float h_min = 0.0f;
    float h_max = 0.0f;

    if (!root || !out) {
        return false;
    }

    temp_min = cJSON_GetObjectItemCaseSensitive(root, "temp_min");
    temp_max = cJSON_GetObjectItemCaseSensitive(root, "temp_max");
    hum_min = cJSON_GetObjectItemCaseSensitive(root, "hum_min");
    hum_max = cJSON_GetObjectItemCaseSensitive(root, "hum_max");
    if (!cJSON_IsNumber(temp_min) || !cJSON_IsNumber(temp_max) ||
        !cJSON_IsNumber(hum_min) || !cJSON_IsNumber(hum_max)) {
        return false;
    }

    t_min = (float)temp_min->valuedouble;
    t_max = (float)temp_max->valuedouble;
    h_min = (float)hum_min->valuedouble;
    h_max = (float)hum_max->valuedouble;
    if (t_min < -40.0f || t_max > 125.0f || h_min < 0.0f || h_max > 100.0f) {
        return false;
    }
    if (t_min >= t_max || h_min >= h_max) {
        return false;
    }

    out->temp_min = t_min;
    out->temp_max = t_max;
    out->hum_min = h_min;
    out->hum_max = h_max;
    return true;
}

static bool parse_mode_cmd(cJSON *root, ai_mode_t *out)
{
    cJSON *value = NULL;

    if (!root || !out) {
        return false;
    }

    value = cJSON_GetObjectItemCaseSensitive(root, "value");
    if (!cJSON_IsString(value) || !value->valuestring) {
        return false;
    }

    if (strcmp(value->valuestring, "threshold") == 0) {
        *out = AI_MODE_THRESHOLD;
        return true;
    }
    if (strcmp(value->valuestring, "ai") == 0) {
        *out = AI_MODE_AI;
        return true;
    }
    if (strcmp(value->valuestring, "hybrid") == 0) {
        *out = AI_MODE_HYBRID;
        return true;
    }

    return false;
}

static bool parse_sensitivity_cmd(cJSON *root, float *out)
{
    cJSON *value = NULL;
    float v = 0.0f;

    if (!root || !out) {
        return false;
    }

    value = cJSON_GetObjectItemCaseSensitive(root, "value");
    if (!cJSON_IsNumber(value)) {
        return false;
    }

    v = (float)value->valuedouble;
    if (v < 0.0f || v > 1.0f) {
        return false;
    }

    *out = v;
    return true;
}

static bool parse_mute_cmd(cJSON *root, uint32_t *out)
{
    cJSON *duration = NULL;
    int value = 0;

    if (!root || !out) {
        return false;
    }

    duration = cJSON_GetObjectItemCaseSensitive(root, "duration_s");
    if (!cJSON_IsNumber(duration)) {
        return false;
    }

    value = duration->valueint;
    if (value <= 0 || value > (int)CFG_LOCAL_MUTE_MAX_SECONDS) {
        return false;
    }

    *out = (uint32_t)value;
    return true;
}

static bool parse_apply_policy_cmd(cJSON *root, apply_policy_cmd_t *out)
{
    cJSON *policy_id = NULL;
    cJSON *policy_version = NULL;
    cJSON *ai_sensitivity = NULL;
    cJSON *mute_duration = NULL;
    threshold_config_t cfg = {0};
    float sensitivity = 0.0f;

    if (!root || !out) {
        return false;
    }
    if (!parse_threshold_cmd(root, &cfg)) {
        return false;
    }

    policy_id = cJSON_GetObjectItemCaseSensitive(root, "policy_id");
    policy_version = cJSON_GetObjectItemCaseSensitive(root, "policy_version");
    ai_sensitivity = cJSON_GetObjectItemCaseSensitive(root, "ai_sensitivity");
    if (!cJSON_IsString(policy_id) || !policy_id->valuestring ||
        !cJSON_IsNumber(policy_version) || !cJSON_IsNumber(ai_sensitivity)) {
        return false;
    }

    if (policy_id->valuestring[0] == '\0') {
        return false;
    }
    if ((int)strlen(policy_id->valuestring) >= (int)sizeof(out->policy_id)) {
        return false;
    }
    if (policy_version->valueint <= 0 || policy_version->valueint > 999999) {
        return false;
    }

    sensitivity = (float)ai_sensitivity->valuedouble;
    if (sensitivity < 0.0f || sensitivity > 1.0f) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    snprintf(out->policy_id, sizeof(out->policy_id), "%s", policy_id->valuestring);
    out->policy_version = (int32_t)policy_version->valueint;
    out->threshold = cfg;
    out->ai_sensitivity = sensitivity;

    mute_duration = cJSON_GetObjectItemCaseSensitive(root, "mute_duration_s");
    if (cJSON_IsNumber(mute_duration)) {
        int duration = mute_duration->valueint;
        if (duration > 0 && duration <= (int)CFG_LOCAL_MUTE_MAX_SECONDS) {
            out->has_mute_duration = true;
            out->mute_duration_s = (uint32_t)duration;
        }
    }

    return true;
}

static bool parse_ack_msg(cJSON *root, uplink_ack_t *out)
{
    cJSON *seq = NULL;
    cJSON *source = NULL;

    if (!root || !out) {
        return false;
    }

    seq = cJSON_GetObjectItemCaseSensitive(root, "seq");
    source = cJSON_GetObjectItemCaseSensitive(root, "source_id");
    if (!cJSON_IsNumber(seq)) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->seq = (uint16_t)(seq->valueint & 0xFFFF);
    if (cJSON_IsString(source) && source->valuestring) {
        snprintf(out->source_id, sizeof(out->source_id), "%s", source->valuestring);
    }
    return true;
}

static void enqueue_ack(const uplink_ack_t *ack)
{
    uplink_ack_t dropped = {0};

    if (!ack || !s_ack_queue) {
        return;
    }

    if (xQueueSend(s_ack_queue, ack, 0) == pdTRUE) {
        return;
    }

    (void)xQueueReceive(s_ack_queue, &dropped, 0);
    (void)xQueueSend(s_ack_queue, ack, 0);
}

static bool topic_equals(const esp_mqtt_event_handle_t event, const char *expected)
{
    size_t len = strlen(expected);
    return event->topic_len == (int)len && strncmp(event->topic, expected, len) == 0;
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    (void)handler_args;
    (void)base;

    switch (event_id) {
    case MQTT_EVENT_CONNECTED:
        s_connected = true;
        ESP_LOGI(TAG, "mqtt connected");
        esp_mqtt_client_subscribe(s_client, s_topics.topic_cmd, 1);
        esp_mqtt_client_subscribe(s_client, s_topics.topic_ack, 1);
        esp_mqtt_client_publish(s_client, s_topics.topic_status,
                                CFG_MQTT_STATUS_ONLINE, 0, 1, 1);
        break;

    case MQTT_EVENT_DISCONNECTED:
        s_connected = false;
        ESP_LOGW(TAG, "mqtt disconnected");
        break;

    case MQTT_EVENT_DATA: {
        char buf[192] = {0};
        int len = 0;
        cJSON *root = NULL;
        cJSON *type = NULL;

        if (topic_equals(event, s_topics.topic_ack)) {
            uplink_ack_t ack = {0};
            len = event->data_len < (int)sizeof(buf) - 1 ? event->data_len : (int)sizeof(buf) - 1;
            memcpy(buf, event->data, len);
            root = cJSON_Parse(buf);
            if (!root) {
                ESP_LOGW(TAG, "ignore ack: invalid json");
                break;
            }
            if (parse_ack_msg(root, &ack)) {
                enqueue_ack(&ack);
                ESP_LOGI(TAG, "uplink ack received: source=%s seq=%u",
                         ack.source_id[0] ? ack.source_id : "__legacy__",
                         ack.seq);
            } else {
                ESP_LOGW(TAG, "ignore ack: missing seq");
            }
            cJSON_Delete(root);
            break;
        }

        if (!topic_equals(event, s_topics.topic_cmd)) {
            break;
        }

        len = event->data_len < (int)sizeof(buf) - 1 ? event->data_len : (int)sizeof(buf) - 1;
        memcpy(buf, event->data, len);
        ESP_LOGI(TAG, "mqtt cmd: %s", buf);

        root = cJSON_Parse(buf);
        if (!root) {
            ESP_LOGW(TAG, "ignore cmd: invalid json");
            break;
        }

        type = cJSON_GetObjectItemCaseSensitive(root, "type");
        if (!cJSON_IsString(type) || !type->valuestring) {
            ESP_LOGW(TAG, "ignore cmd: missing type");
            cJSON_Delete(root);
            break;
        }

        if (strcmp(type->valuestring, "threshold") == 0) {
            threshold_config_t cfg = {0};
            if (parse_threshold_cmd(root, &cfg)) {
                s_threshold = cfg;
                ESP_LOGI(TAG, "threshold updated: temp=[%.2f, %.2f] hum=[%.2f, %.2f]",
                         s_threshold.temp_min, s_threshold.temp_max,
                         s_threshold.hum_min, s_threshold.hum_max);
            } else {
                ESP_LOGW(TAG, "ignore cmd: invalid threshold");
            }
        } else if (strcmp(type->valuestring, "mode") == 0) {
            ai_mode_t mode = AI_MODE_HYBRID;
            if (parse_mode_cmd(root, &mode)) {
                s_ai_mode = mode;
                ESP_LOGI(TAG, "ai mode updated: %s", ai_mode_to_string(s_ai_mode));
            } else {
                ESP_LOGW(TAG, "ignore cmd: invalid mode");
            }
        } else if (strcmp(type->valuestring, "sensitivity") == 0) {
            float sensitivity = CFG_AI_SENSITIVITY_DEFAULT;
            if (parse_sensitivity_cmd(root, &sensitivity)) {
                s_ai_sensitivity = sensitivity;
                ESP_LOGI(TAG, "ai sensitivity updated: %.2f", s_ai_sensitivity);
            } else {
                ESP_LOGW(TAG, "ignore cmd: invalid sensitivity");
            }
        } else if (strcmp(type->valuestring, "apply_policy") == 0) {
            apply_policy_cmd_t policy = {0};
            if (parse_apply_policy_cmd(root, &policy)) {
                s_threshold = policy.threshold;
                s_ai_sensitivity = policy.ai_sensitivity;
                snprintf(s_policy_id, sizeof(s_policy_id), "%s", policy.policy_id);
                s_policy_version = policy.policy_version;
                s_policy_updated_ms = esp_timer_get_time() / 1000;
                ESP_LOGI(TAG,
                         "policy applied: id=%s version=%" PRId32
                         " temp=[%.2f, %.2f] hum=[%.2f, %.2f] sensitivity=%.2f",
                         s_policy_id,
                         s_policy_version,
                         s_threshold.temp_min,
                         s_threshold.temp_max,
                         s_threshold.hum_min,
                         s_threshold.hum_max,
                         s_ai_sensitivity);
                if (policy.has_mute_duration) {
                    if (local_interaction_request_mute(policy.mute_duration_s,
                                                       esp_timer_get_time() / 1000)) {
                        ESP_LOGI(TAG, "policy side-effect: local mute %" PRIu32 "s", policy.mute_duration_s);
                    } else {
                        ESP_LOGW(TAG, "policy mute ignored: no active alarm");
                    }
                }
            } else {
                ESP_LOGW(TAG, "ignore cmd: invalid apply_policy");
            }
        } else if (strcmp(type->valuestring, "mute") == 0) {
            uint32_t duration_s = 0;
            if (parse_mute_cmd(root, &duration_s) &&
                local_interaction_request_mute(duration_s, esp_timer_get_time() / 1000)) {
                ESP_LOGI(TAG, "local alarm muted: duration=%" PRIu32 "s", duration_s);
            } else {
                ESP_LOGW(TAG, "ignore cmd: invalid mute or no active alarm");
            }
        } else if (strcmp(type->valuestring, "ack") == 0) {
            if (local_interaction_request_ack(esp_timer_get_time() / 1000)) {
                ESP_LOGI(TAG, "local alarm acked");
            } else {
                ESP_LOGW(TAG, "ignore cmd: ack without active alarm");
            }
        } else {
            ESP_LOGW(TAG, "ignore cmd: unsupported type=%s", type->valuestring);
        }

        cJSON_Delete(root);
        break;
    }

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "mqtt event error");
        break;

    default:
        break;
    }
}

bool mqtt_uplink_start(const topic_registry_t *topics)
{
    esp_mqtt_client_config_t cfg = {0};
    esp_err_t ret = ESP_OK;

    if (!topics) {
        return false;
    }
    if (s_client) {
        return true;
    }
    if (!s_ack_queue) {
        s_ack_queue = xQueueCreate(16, sizeof(uplink_ack_t));
        if (!s_ack_queue) {
            ESP_LOGE(TAG, "create ack queue failed");
            return false;
        }
    }

    s_topics = *topics;
    cfg.broker.address.uri = CFG_MQTT_BROKER_URI;
    cfg.credentials.client_id = s_topics.device_id;
    cfg.session.last_will.topic = s_topics.topic_status;
    cfg.session.last_will.msg = CFG_MQTT_STATUS_OFFLINE;
    cfg.session.last_will.qos = 1;
    cfg.session.last_will.retain = 1;

    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "mqtt client init failed");
        return false;
    }

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    ret = esp_mqtt_client_start(s_client);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "mqtt start failed: %s", esp_err_to_name(ret));
        return false;
    }

    ESP_LOGI(TAG, "mqtt started, device_id=%s", s_topics.device_id);
    return true;
}

static int64_t resolve_packet_ts_ms(const sensor_packet_t *packet)
{
    if (packet->has_ts && packet->ts_s > 0) {
        return (int64_t)packet->ts_s * 1000;
    }
    return esp_timer_get_time() / 1000;
}

static const char *zone_risk_level_raw_to_string(uint8_t raw)
{
    switch (raw) {
    case 1:
        return "warn";
    case 2:
        return "high";
    case 0:
    default:
        return "normal";
    }
}

bool mqtt_uplink_publish_telemetry(const sensor_packet_t *packet,
                                   const ai_infer_result_t *ai_result,
                                   const central_zone_analysis_t *central_result,
                                   const local_ai_model_result_t *local_ai_result,
                                   ai_mode_t mode)
{
    cJSON *root = NULL;
    cJSON *central = NULL;
    cJSON *local_model = NULL;
    cJSON *metrics = NULL;
    cJSON *caps = NULL;
    char *payload = NULL;
    int msg_id = -1;
    int64_t ts_ms = 0;
    int64_t now_ms = 0;
    int64_t edge_delay_ms = -1;
    local_interaction_snapshot_t local_state = {0};
    wifi_uplink_reliability_stats_t reliability = {0};

    if (!packet || !s_client || !s_connected) {
        return false;
    }

    root = cJSON_CreateObject();
    central = cJSON_CreateObject();
    local_model = cJSON_CreateObject();
    metrics = cJSON_CreateObject();
    caps = cJSON_CreateArray();
    if (!root || !central || !local_model || !metrics || !caps) {
        cJSON_Delete(root);
        cJSON_Delete(central);
        cJSON_Delete(local_model);
        cJSON_Delete(metrics);
        cJSON_Delete(caps);
        return false;
    }

    ts_ms = resolve_packet_ts_ms(packet);
    now_ms = esp_timer_get_time() / 1000;
    if (packet->has_ts && packet->ts_s > 0 && now_ms >= ts_ms) {
        edge_delay_ms = now_ms - ts_ms;
    }
    local_interaction_get_snapshot(now_ms, &local_state);
    wifi_uplink_get_reliability_stats(&reliability);

    cJSON_AddStringToObject(root, "device_id", s_topics.device_id);
    cJSON_AddNumberToObject(root, "ts", (double)ts_ms);
    if (edge_delay_ms >= 0) {
        cJSON_AddNumberToObject(root, "edge_delay_ms", (double)edge_delay_ms);
    }
    cJSON_AddNumberToObject(root, "ver", packet->version);
    cJSON_AddNumberToObject(root, "seq", (double)packet->seq);
    if (packet->has_source_id && packet->source_id[0] != '\0') {
        cJSON_AddStringToObject(root, "source_id", packet->source_id);
    }
    if (packet->has_zone_key && packet->zone_key[0] != '\0') {
        cJSON_AddStringToObject(root, "zone_key", packet->zone_key);
    }

    if (packet->has_temperature) {
        cJSON_AddNumberToObject(root, "temp", packet->temperature_c);
        cJSON_AddNumberToObject(metrics, "temp", packet->temperature_c);
        cJSON_AddItemToArray(caps, cJSON_CreateString("temp"));
    }
    if (packet->has_humidity) {
        cJSON_AddNumberToObject(root, "hum", packet->humidity_rh);
        cJSON_AddNumberToObject(metrics, "hum", packet->humidity_rh);
        cJSON_AddItemToArray(caps, cJSON_CreateString("hum"));
    }
    if (packet->has_battery_mv) {
        cJSON_AddNumberToObject(metrics, "batt_mv", packet->battery_mv);
        cJSON_AddItemToArray(caps, cJSON_CreateString("batt"));
    }
    if (packet->has_door_state) {
        cJSON_AddNumberToObject(metrics, "door", packet->door_state);
        cJSON_AddItemToArray(caps, cJSON_CreateString("door"));
    }
    if (packet->has_light_lux) {
        cJSON_AddNumberToObject(metrics, "light_lux", packet->light_lux);
        cJSON_AddItemToArray(caps, cJSON_CreateString("light"));
    }
    if (packet->has_co2_ppm) {
        cJSON_AddNumberToObject(metrics, "co2_ppm", packet->co2_ppm);
        cJSON_AddItemToArray(caps, cJSON_CreateString("co2"));
    }
    if (packet->has_voc_ppb) {
        cJSON_AddNumberToObject(metrics, "voc_ppb", packet->voc_ppb);
        cJSON_AddItemToArray(caps, cJSON_CreateString("voc"));
    }
    if (packet->has_accel_mg) {
        cJSON *accel = cJSON_CreateObject();
        if (accel) {
            cJSON_AddNumberToObject(accel, "x_mg", packet->accel_x_mg);
            cJSON_AddNumberToObject(accel, "y_mg", packet->accel_y_mg);
            cJSON_AddNumberToObject(accel, "z_mg", packet->accel_z_mg);
            cJSON_AddItemToObject(metrics, "accel", accel);
            cJSON_AddItemToArray(caps, cJSON_CreateString("accel"));
        }
    }
    if (packet->has_zone_point_total) {
        cJSON_AddNumberToObject(root, "zone_point_total", packet->zone_point_total);
        cJSON_AddNumberToObject(metrics, "zone_point_total", packet->zone_point_total);
    }
    if (packet->has_zone_point_abnormal) {
        cJSON_AddNumberToObject(root, "zone_point_abnormal", packet->zone_point_abnormal);
        cJSON_AddNumberToObject(metrics, "zone_point_abnormal", packet->zone_point_abnormal);
    }
    if (packet->has_zone_risk_level) {
        cJSON_AddStringToObject(root, "zone_gateway_risk_level",
                                zone_risk_level_raw_to_string(packet->zone_risk_level_raw));
        cJSON_AddNumberToObject(metrics, "zone_gateway_risk_level_raw", packet->zone_risk_level_raw);
    }
    if (packet->has_zone_score) {
        cJSON_AddNumberToObject(root, "zone_gateway_score", packet->zone_score);
        cJSON_AddNumberToObject(metrics, "zone_gateway_score", packet->zone_score);
    }
    if (packet->has_zone_reason_code) {
        cJSON_AddNumberToObject(root, "zone_gateway_reason_code", packet->zone_reason_code_raw);
        cJSON_AddNumberToObject(metrics, "zone_gateway_reason_code", packet->zone_reason_code_raw);
    }
    if (packet->has_zone_temp_min) {
        cJSON_AddNumberToObject(root, "zone_temp_min", packet->zone_temp_min_c);
        cJSON_AddNumberToObject(metrics, "zone_temp_min", packet->zone_temp_min_c);
    }
    if (packet->has_zone_temp_max) {
        cJSON_AddNumberToObject(root, "zone_temp_max", packet->zone_temp_max_c);
        cJSON_AddNumberToObject(metrics, "zone_temp_max", packet->zone_temp_max_c);
    }
    if (packet->has_zone_hum_min) {
        cJSON_AddNumberToObject(root, "zone_hum_min", packet->zone_hum_min_rh);
        cJSON_AddNumberToObject(metrics, "zone_hum_min", packet->zone_hum_min_rh);
    }
    if (packet->has_zone_hum_max) {
        cJSON_AddNumberToObject(root, "zone_hum_max", packet->zone_hum_max_rh);
        cJSON_AddNumberToObject(metrics, "zone_hum_max", packet->zone_hum_max_rh);
    }
    if (packet->has_top_abnormal_point_id) {
        cJSON_AddNumberToObject(root, "top_abnormal_point_id", packet->top_abnormal_point_id);
        cJSON_AddNumberToObject(metrics, "top_abnormal_point_id", packet->top_abnormal_point_id);
    }
    if (packet->has_zone_inconsistent_point_count) {
        cJSON_AddNumberToObject(root, "zone_inconsistent_point_count", packet->zone_inconsistent_point_count);
        cJSON_AddNumberToObject(metrics, "zone_inconsistent_point_count", packet->zone_inconsistent_point_count);
    }
    if (packet->has_zone_consistency_score) {
        cJSON_AddNumberToObject(root, "zone_consistency_score", packet->zone_consistency_score);
        cJSON_AddNumberToObject(metrics, "zone_consistency_score", packet->zone_consistency_score);
    }
    if (packet->has_zone_temp_max_deviation) {
        cJSON_AddNumberToObject(root, "zone_temp_max_deviation", packet->zone_temp_max_deviation_c);
        cJSON_AddNumberToObject(metrics, "zone_temp_max_deviation", packet->zone_temp_max_deviation_c);
    }
    if (packet->has_zone_hum_max_deviation) {
        cJSON_AddNumberToObject(root, "zone_hum_max_deviation", packet->zone_hum_max_deviation_rh);
        cJSON_AddNumberToObject(metrics, "zone_hum_max_deviation", packet->zone_hum_max_deviation_rh);
    }
    if (packet->has_zone_point_total || packet->has_zone_point_abnormal || packet->has_zone_risk_level) {
        cJSON_AddItemToArray(caps, cJSON_CreateString("zone_gateway_summary"));
    }
    if (packet->has_zone_inconsistent_point_count || packet->has_zone_consistency_score ||
        packet->has_zone_temp_max_deviation || packet->has_zone_hum_max_deviation) {
        cJSON_AddItemToArray(caps, cJSON_CreateString("zone_consistency"));
    }

    cJSON_AddNumberToObject(metrics, "uplink_backlog", (double)reliability.backlog_current);
    cJSON_AddBoolToObject(metrics, "uplink_ack_waiting", reliability.ack_waiting);
    cJSON_AddBoolToObject(metrics, "uplink_ack_enabled", reliability.ack_enabled);
    cJSON_AddNumberToObject(metrics, "uplink_ack_sent_total", (double)reliability.ack_sent_total);
    cJSON_AddNumberToObject(metrics, "uplink_ack_committed_total", (double)reliability.ack_committed_total);
    cJSON_AddNumberToObject(metrics, "uplink_ack_timeout_total", (double)reliability.ack_timeout_total);
    cJSON_AddNumberToObject(metrics, "uplink_ack_retry_total", (double)reliability.ack_retry_total);
    cJSON_AddNumberToObject(metrics, "uplink_ack_drop_total", (double)reliability.ack_drop_total);
    cJSON_AddNumberToObject(metrics, "uplink_backlog_quota_drop_total",
                            (double)reliability.backlog_quota_drop_total);
    if (edge_delay_ms >= 0) {
        cJSON_AddNumberToObject(metrics, "edge_delay_ms", (double)edge_delay_ms);
    }

    if (ai_result) {
        char reason_text[160] = {0};
        ai_reason_detail_to_text(ai_result, reason_text, sizeof(reason_text));
        cJSON_AddStringToObject(root, "risk_level", ai_risk_level_to_string(ai_result->risk_level));
        cJSON_AddNumberToObject(root, "anomaly_score", ai_result->anomaly_score);
        cJSON_AddNumberToObject(root, "reason_code", (double)ai_result->reason_code);
        cJSON_AddStringToObject(root, "reason_text", reason_text);
        cJSON_AddNumberToObject(root, "temp_deviation_c", ai_result->temp_deviation_c);
        cJSON_AddNumberToObject(root, "hum_deviation_rh", ai_result->hum_deviation_rh);
        cJSON_AddNumberToObject(root, "temp_streak", (double)ai_result->temp_streak);
        cJSON_AddNumberToObject(root, "hum_streak", (double)ai_result->hum_streak);
        cJSON_AddNumberToObject(root, "door_open_streak", (double)ai_result->door_open_streak);
    }
    if (central_result && central_result->valid) {
        char reason_text[224] = {0};
        char cross_reason_text[224] = {0};
        central_zone_reason_detail_to_text(central_result, reason_text, sizeof(reason_text));
        central_zone_reason_code_to_text(central_result->cross_zone_reason_code,
                                         cross_reason_text,
                                         sizeof(cross_reason_text));
        cJSON_AddStringToObject(root, "central_risk_level",
                                central_zone_risk_level_to_string(central_result->risk_level));
        cJSON_AddNumberToObject(root, "central_score", central_result->score);
        cJSON_AddNumberToObject(root, "central_reason_code", (double)central_result->reason_code);
        cJSON_AddStringToObject(root, "central_reason_text", reason_text);
        cJSON_AddBoolToObject(root, "central_review_needed", central_result->review_needed);
        cJSON_AddBoolToObject(root, "central_data_quality_ok", central_result->data_quality_ok);
        cJSON_AddBoolToObject(root, "cross_zone_ready", central_result->cross_zone_ready);
        cJSON_AddStringToObject(root, "cross_zone_risk_level",
                                ai_risk_level_to_string(central_result->cross_zone_risk_level));
        cJSON_AddNumberToObject(root, "cross_zone_score", central_result->cross_zone_score);
        cJSON_AddNumberToObject(root, "cross_zone_reason_code",
                                (double)central_result->cross_zone_reason_code);
        cJSON_AddStringToObject(root, "cross_zone_reason_text", cross_reason_text);
        cJSON_AddNumberToObject(root, "cross_zone_peer_count",
                                (double)central_result->cross_zone_peer_count);
        cJSON_AddNumberToObject(root, "cross_zone_temp_delta",
                                central_result->cross_zone_temp_delta_c);
        cJSON_AddNumberToObject(root, "cross_zone_hum_delta",
                                central_result->cross_zone_hum_delta_rh);
        cJSON_AddNumberToObject(root, "cross_zone_abnormal_sync",
                                central_result->cross_zone_abnormal_sync);

        cJSON_AddStringToObject(central, "risk_level",
                                central_zone_risk_level_to_string(central_result->risk_level));
        cJSON_AddNumberToObject(central, "score", central_result->score);
        cJSON_AddNumberToObject(central, "reason_code", (double)central_result->reason_code);
        cJSON_AddStringToObject(central, "reason_text", reason_text);
        cJSON_AddBoolToObject(central, "review_needed", central_result->review_needed);
        cJSON_AddBoolToObject(central, "data_quality_ok", central_result->data_quality_ok);
        cJSON_AddNumberToObject(central, "abnormal_ratio", central_result->abnormal_ratio);
        cJSON_AddNumberToObject(central, "temp_span_c", central_result->temp_span_c);
        cJSON_AddNumberToObject(central, "hum_span_rh", central_result->hum_span_rh);
        cJSON_AddNumberToObject(central, "temp_residual_c", central_result->temp_residual_c);
        cJSON_AddNumberToObject(central, "hum_residual_rh", central_result->hum_residual_rh);
        cJSON_AddNumberToObject(central, "persistence_count", (double)central_result->persistence_count);
        cJSON_AddNumberToObject(central, "gateway_risk_level_raw",
                                (double)central_result->gateway_risk_level_raw);
        cJSON_AddBoolToObject(central, "cross_zone_ready", central_result->cross_zone_ready);
        cJSON_AddStringToObject(central, "cross_zone_risk_level",
                                ai_risk_level_to_string(central_result->cross_zone_risk_level));
        cJSON_AddNumberToObject(central, "cross_zone_score", central_result->cross_zone_score);
        cJSON_AddNumberToObject(central, "cross_zone_reason_code",
                                (double)central_result->cross_zone_reason_code);
        cJSON_AddStringToObject(central, "cross_zone_reason_text", cross_reason_text);
        cJSON_AddNumberToObject(central, "cross_zone_peer_count",
                                (double)central_result->cross_zone_peer_count);
        cJSON_AddNumberToObject(central, "cross_zone_temp_delta_c",
                                central_result->cross_zone_temp_delta_c);
        cJSON_AddNumberToObject(central, "cross_zone_hum_delta_rh",
                                central_result->cross_zone_hum_delta_rh);
        cJSON_AddNumberToObject(central, "cross_zone_abnormal_sync",
                                central_result->cross_zone_abnormal_sync);
        cJSON_AddItemToArray(caps, cJSON_CreateString("central_zone_analysis"));
        if (central_result->cross_zone_ready) {
            cJSON_AddItemToArray(caps, cJSON_CreateString("cross_zone_analysis"));
        }
    }
    if (local_ai_result && local_ai_result->valid) {
        char reason_text[224] = {0};
        local_ai_model_reason_detail_to_text(local_ai_result, reason_text, sizeof(reason_text));
        cJSON_AddStringToObject(root, "local_ai_risk_level",
                                local_ai_model_risk_level_to_string(local_ai_result->risk_level));
        cJSON_AddNumberToObject(root, "local_ai_score", local_ai_result->score);
        cJSON_AddNumberToObject(root, "local_ai_class_id", (double)local_ai_result->class_id);
        cJSON_AddNumberToObject(root, "local_ai_reason_code", (double)local_ai_result->reason_code);
        cJSON_AddStringToObject(root, "local_ai_reason_text", reason_text);

        cJSON_AddStringToObject(local_model, "risk_level",
                                local_ai_model_risk_level_to_string(local_ai_result->risk_level));
        cJSON_AddNumberToObject(local_model, "score", local_ai_result->score);
        cJSON_AddNumberToObject(local_model, "class_id", (double)local_ai_result->class_id);
        cJSON_AddNumberToObject(local_model, "reason_code", (double)local_ai_result->reason_code);
        cJSON_AddStringToObject(local_model, "reason_text", reason_text);
        cJSON_AddNumberToObject(local_model, "temp_feature", local_ai_result->temp_feature);
        cJSON_AddNumberToObject(local_model, "hum_feature", local_ai_result->hum_feature);
        cJSON_AddNumberToObject(local_model, "consistency_feature", local_ai_result->consistency_feature);
        cJSON_AddNumberToObject(local_model, "persistence_count", (double)local_ai_result->persistence_count);
        cJSON_AddItemToArray(caps, cJSON_CreateString("local_ai_model"));
    }

    cJSON_AddStringToObject(root, "mode", ai_mode_to_string(mode));
    cJSON_AddStringToObject(root, "policy_id", s_policy_id);
    cJSON_AddNumberToObject(root, "policy_version", (double)s_policy_version);
    cJSON_AddNumberToObject(root, "policy_ai_sensitivity", s_ai_sensitivity);
    cJSON_AddNumberToObject(root, "policy_temp_min", s_threshold.temp_min);
    cJSON_AddNumberToObject(root, "policy_temp_max", s_threshold.temp_max);
    cJSON_AddNumberToObject(root, "policy_hum_min", s_threshold.hum_min);
    cJSON_AddNumberToObject(root, "policy_hum_max", s_threshold.hum_max);
    if (s_policy_updated_ms > 0) {
        cJSON_AddNumberToObject(root, "policy_updated_ms", (double)s_policy_updated_ms);
    }
    cJSON_AddStringToObject(root, "local_alarm_state",
                            local_interaction_state_to_string(local_state.state));
    cJSON_AddBoolToObject(root, "alarm_output", local_state.output_active);
    cJSON_AddBoolToObject(root, "alarm_acked", local_state.acked);
    cJSON_AddNumberToObject(root, "mute_remaining_s", (double)local_state.mute_remaining_s);
    cloud_ai_bridge_append_review(root, packet, ai_result, &local_state, mode, &s_threshold);

    cJSON_AddItemToObject(root, "central_analysis", central);
    cJSON_AddItemToObject(root, "local_ai_model", local_model);
    cJSON_AddItemToObject(root, "caps", caps);
    cJSON_AddItemToObject(root, "metrics", metrics);
    payload = cJSON_PrintUnformatted(root);

    if (!payload) {
        cJSON_Delete(root);
        return false;
    }

    msg_id = esp_mqtt_client_publish(
        s_client,
        s_topics.topic_telemetry,
        payload,
        0,
        CFG_MQTT_PUB_QOS,
        CFG_MQTT_PUB_RETAIN
    );

    cJSON_free(payload);
    if (msg_id < 0) {
        ESP_LOGW(TAG, "mqtt publish failed");
        cJSON_Delete(root);
        return false;
    }

    (void)publish_cloud_event(root, packet, ai_result, ts_ms);
    cJSON_Delete(root);

    return true;
}

bool mqtt_uplink_is_connected(void)
{
    return s_connected;
}

bool mqtt_uplink_get_threshold_config(threshold_config_t *out)
{
    if (!out) {
        return false;
    }
    *out = s_threshold;
    return true;
}

bool mqtt_uplink_get_ai_mode(ai_mode_t *out)
{
    if (!out) {
        return false;
    }
    *out = s_ai_mode;
    return true;
}

bool mqtt_uplink_get_ai_sensitivity(float *out)
{
    if (!out) {
        return false;
    }
    *out = s_ai_sensitivity;
    return true;
}

bool mqtt_uplink_receive_ack(char *source_id, size_t source_id_len, uint16_t *seq)
{
    uplink_ack_t ack = {0};

    if (!s_ack_queue || !source_id || source_id_len == 0 || !seq) {
        return false;
    }
    if (xQueueReceive(s_ack_queue, &ack, 0) != pdTRUE) {
        return false;
    }

    *seq = ack.seq;
    snprintf(source_id, source_id_len, "%s", ack.source_id);
    return true;
}
