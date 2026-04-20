#include "wifi_uplink.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "ai_detector.h"
#include "app_config.h"
#include "ble_client.h"
#include "central_zone_analyzer.h"
#include "intercore_bus.h"
#include "local_interaction.h"
#include "local_ai_model.h"
#include "mqtt_uplink.h"
#include "topic_registry.h"
#include "uplink_backlog.h"
#include "wifi_manager.h"

static const char *TAG = "WIFI_UPLINK";
static QueueHandle_t s_uplink_queue = NULL;
static topic_registry_t s_topics = {0};
static bool s_alarm_inited = false;
static bool s_alarm_active = false;
static bool s_backlog_ready = false;

typedef struct {
    bool waiting;
    char source_id[32];
    uint16_t seq;
    uint8_t retry_count;
    int64_t last_sent_ms;
} ack_wait_state_t;

static ack_wait_state_t s_ack_wait = {0};
static wifi_uplink_reliability_stats_t s_reliability_stats = {0};

typedef struct {
    bool in_use;
    char source_id[32];
    uint16_t seq;
    int64_t ts_ms;
} pending_ack_t;

// Cache ACKs that arrive out-of-order relative to current backlog head.
#define CFG_PENDING_ACK_MAX 16
#define CFG_PENDING_ACK_TTL_MS 30000
static pending_ack_t s_pending_acks[CFG_PENDING_ACK_MAX] = {0};

typedef struct {
    bool in_use;
    char source_id[32];
    bool has_last_seq;
    bool has_last_door_state;
    uint16_t last_seq;
    uint32_t duplicate_count;
    uint32_t out_of_order_count;
    uint32_t gap_count;
    uint8_t last_door_state;
} seq_tracker_t;

#define CFG_SEQ_TRACKER_MAX_DEVICES 8
static seq_tracker_t s_seq_trackers[CFG_SEQ_TRACKER_MAX_DEVICES] = {0};

static const char *resolve_tracker_key(const sensor_packet_t *pkt)
{
    if (pkt && pkt->has_source_id && pkt->source_id[0] != '\0') {
        return pkt->source_id;
    }
    return "__legacy__";
}

static seq_tracker_t *get_seq_tracker(const sensor_packet_t *pkt)
{
    const char *key = resolve_tracker_key(pkt);
    seq_tracker_t *empty = NULL;
    int i = 0;

    for (i = 0; i < CFG_SEQ_TRACKER_MAX_DEVICES; ++i) {
        if (!s_seq_trackers[i].in_use) {
            if (!empty) {
                empty = &s_seq_trackers[i];
            }
            continue;
        }
        if (strcmp(s_seq_trackers[i].source_id, key) == 0) {
            return &s_seq_trackers[i];
        }
    }

    if (!empty) {
        ESP_LOGW(TAG, "seq tracker full, fallback to slot0 key=%s", key);
        return &s_seq_trackers[0];
    }

    memset(empty, 0, sizeof(*empty));
    empty->in_use = true;
    snprintf(empty->source_id, sizeof(empty->source_id), "%s", key);
    ESP_LOGI(TAG, "seq tracker init: source=%s", empty->source_id);
    return empty;
}

static void alarm_output_init(void)
{
    gpio_config_t io_cfg = {
        .pin_bit_mask = 1ULL << CFG_ALARM_BUZZER_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    if (gpio_config(&io_cfg) != ESP_OK) {
        ESP_LOGE(TAG, "buzzer gpio init failed: gpio=%d", CFG_ALARM_BUZZER_GPIO);
        return;
    }

    gpio_set_level(CFG_ALARM_BUZZER_GPIO, CFG_ALARM_ACTIVE_LEVEL ? 0 : 1);
    s_alarm_inited = true;
    s_alarm_active = false;
    ESP_LOGI(TAG, "buzzer gpio ready: gpio=%d active_level=%d",
             CFG_ALARM_BUZZER_GPIO, CFG_ALARM_ACTIVE_LEVEL);
}

static void alarm_output_set(bool active)
{
    int level = 0;

    if (!s_alarm_inited || active == s_alarm_active) {
        return;
    }

    level = active ? CFG_ALARM_ACTIVE_LEVEL : (CFG_ALARM_ACTIVE_LEVEL ? 0 : 1);
    gpio_set_level(CFG_ALARM_BUZZER_GPIO, level);
    s_alarm_active = active;
    ESP_LOGI(TAG, "local alarm %s", active ? "on" : "off");
}

static bool evaluate_threshold_alarm(const sensor_packet_t *pkt, const threshold_config_t *cfg)
{
    bool over_temp = false;
    bool over_hum = false;

    if (!pkt || !cfg) {
        return false;
    }

    over_temp = pkt->has_temperature &&
                (pkt->temperature_c < cfg->temp_min || pkt->temperature_c > cfg->temp_max);
    over_hum = pkt->has_humidity &&
               (pkt->humidity_rh < cfg->hum_min || pkt->humidity_rh > cfg->hum_max);
    return over_temp || over_hum;
}

static bool select_alarm_output(ai_mode_t mode, bool threshold_alarm, bool ai_alarm)
{
    switch (mode) {
    case AI_MODE_THRESHOLD:
        return threshold_alarm;
    case AI_MODE_AI:
        return ai_alarm;
    case AI_MODE_HYBRID:
    default:
        return threshold_alarm || ai_alarm;
    }
}

static void summary_appendf(char *buf, size_t len, size_t *used, const char *fmt, ...)
{
    va_list args;
    int written = 0;
    size_t offset = 0;
    size_t remain = 0;

    if (!buf || !used || !fmt || len == 0) {
        return;
    }

    offset = *used;
    if (offset >= len) {
        offset = len - 1;
    }
    buf[len - 1] = '\0';
    remain = len - offset;
    if (remain <= 1) {
        *used = len - 1;
        return;
    }

    va_start(args, fmt);
    written = vsnprintf(buf + offset, remain, fmt, args);
    va_end(args);

    if (written < 0) {
        *used = strnlen(buf, len);
        return;
    }

    if ((size_t)written >= remain) {
        *used = len - 1;
        return;
    }

    *used = offset + (size_t)written;
}

static void log_packet_summary(const sensor_packet_t *pkt,
                               const ai_infer_result_t *ai_result,
                               const central_zone_analysis_t *central_result,
                               const local_ai_model_result_t *local_ai_result,
                               ai_mode_t mode,
                               const local_interaction_snapshot_t *local_state,
                               const char *action_text)
{
    char summary[512] = {0};
    size_t n = 0;
    int64_t now_ms = esp_timer_get_time() / 1000;
    int64_t edge_delay_ms = -1;

    if (pkt->has_ts && pkt->ts_s > 0) {
        int64_t pkt_ms = (int64_t)pkt->ts_s * 1000;
        if (now_ms >= pkt_ms) {
            edge_delay_ms = now_ms - pkt_ms;
        }
    }

    summary_appendf(summary, sizeof(summary), &n, "v%u seq=%u", pkt->version, pkt->seq);
    if (pkt->has_source_id && pkt->source_id[0] != '\0') {
        summary_appendf(summary, sizeof(summary), &n, " src=%s", pkt->source_id);
    }
    if (pkt->has_zone_key && pkt->zone_key[0] != '\0') {
        summary_appendf(summary, sizeof(summary), &n, " zone=%s", pkt->zone_key);
    }
    if (pkt->has_temperature) {
        summary_appendf(summary, sizeof(summary), &n, " temp=%.2f", pkt->temperature_c);
    }
    if (pkt->has_humidity) {
        summary_appendf(summary, sizeof(summary), &n, " hum=%.2f", pkt->humidity_rh);
    }
    if (pkt->has_battery_mv) {
        summary_appendf(summary, sizeof(summary), &n, " batt=%u", pkt->battery_mv);
    }
    if (pkt->has_door_state) {
        summary_appendf(summary, sizeof(summary), &n, " door=%u", pkt->door_state);
    }
    if (edge_delay_ms >= 0) {
        summary_appendf(summary, sizeof(summary), &n, " edge_delay_ms=%lld", (long long)edge_delay_ms);
    }
    if (ai_result) {
        char reason_text[160] = {0};
        ai_reason_detail_to_text(ai_result, reason_text, sizeof(reason_text));
        summary_appendf(summary, sizeof(summary), &n,
                        " ai=%s score=%.2f reason=%" PRIu32 " reason_text=%s mode=%s",
                        ai_risk_level_to_string(ai_result->risk_level),
                        ai_result->anomaly_score,
                        ai_result->reason_code,
                        reason_text,
                        ai_mode_to_string(mode));
    }
    if (central_result && central_result->valid) {
        char central_reason[224] = {0};
        central_zone_reason_detail_to_text(central_result, central_reason, sizeof(central_reason));
        summary_appendf(summary, sizeof(summary), &n,
                        " central=%s central_score=%.2f central_reason=%s",
                        central_zone_risk_level_to_string(central_result->risk_level),
                        central_result->score,
                        central_reason);
    }
    if (local_ai_result && local_ai_result->valid) {
        char local_reason[224] = {0};
        local_ai_model_reason_detail_to_text(local_ai_result, local_reason, sizeof(local_reason));
        summary_appendf(summary, sizeof(summary), &n,
                        " local_ai=%s local_ai_score=%.2f local_ai_reason=%s",
                        local_ai_model_risk_level_to_string(local_ai_result->risk_level),
                        local_ai_result->score,
                        local_reason);
    }
    if (local_state) {
        summary_appendf(summary, sizeof(summary), &n,
                        " local=%s output=%s mute_left=%" PRIu32 "s",
                        local_interaction_state_to_string(local_state->state),
                        local_state->output_active ? "on" : "off",
                        local_state->mute_remaining_s);
    }

    ESP_LOGI(TAG, "%s -> %s",
             (action_text && action_text[0] != '\0') ? action_text : "packet",
             summary[0] ? summary : "summary_empty");
}

static void publish_intercore_sensor_frame(const sensor_packet_t *pkt,
                                           const ai_infer_result_t *ai_result,
                                           const central_zone_analysis_t *central_result,
                                           const local_ai_model_result_t *local_ai_result,
                                           ai_mode_t mode,
                                           const local_interaction_snapshot_t *local_state)
{
    intercore_sensor_frame_t frame = {0};
    wifi_uplink_reliability_stats_t stats = {0};

    if (!pkt || !ai_result || !central_result || !local_ai_result || !local_state) {
        return;
    }

    wifi_uplink_get_reliability_stats(&stats);
    frame.created_ms = esp_timer_get_time() / 1000;
    frame.packet = *pkt;
    frame.ai_result = *ai_result;
    frame.central_result = *central_result;
    frame.local_ai_result = *local_ai_result;
    frame.ai_mode = mode;
    frame.local_state = *local_state;
    frame.uplink_backlog = stats.backlog_current;
    (void)intercore_bus_publish_sensor_frame(&frame);
}

static bool is_retransmit_worthy_packet(const sensor_packet_t *pkt,
                                        bool threshold_alarm,
                                        bool ai_alarm,
                                        seq_tracker_t *tracker)
{
    bool door_edge = false;

    if (!pkt || !tracker) {
        return false;
    }

    if (pkt->has_door_state) {
        if (!tracker->has_last_door_state) {
            tracker->has_last_door_state = true;
            tracker->last_door_state = pkt->door_state;
        } else if (tracker->last_door_state != pkt->door_state) {
            door_edge = true;
            tracker->last_door_state = pkt->door_state;
        }
    }

    return threshold_alarm || ai_alarm || door_edge;
}

static bool ack_mode_enabled(void)
{
    return CFG_UPLINK_ACK_ENABLE != 0;
}

static uint16_t backlog_source_quota_limit(void)
{
    uint16_t limit = CFG_UPLINK_BACKLOG_PER_SOURCE_LIMIT;

    if (limit == 0 || limit > CFG_UPLINK_BACKLOG_CAPACITY) {
        limit = CFG_UPLINK_BACKLOG_CAPACITY;
    }
    return limit;
}

static const char *normalize_ack_source(const char *source)
{
    if (!source || source[0] == '\0') {
        return "__legacy__";
    }
    return source;
}

static void pending_ack_prune(int64_t now_ms)
{
    int i = 0;

    for (i = 0; i < CFG_PENDING_ACK_MAX; ++i) {
        if (!s_pending_acks[i].in_use) {
            continue;
        }
        if ((now_ms - s_pending_acks[i].ts_ms) > CFG_PENDING_ACK_TTL_MS) {
            s_pending_acks[i].in_use = false;
        }
    }
}

static void pending_ack_stage(const char *source, uint16_t seq, int64_t now_ms)
{
    const char *norm_source = normalize_ack_source(source);
    pending_ack_t *slot = NULL;
    int i = 0;

    pending_ack_prune(now_ms);
    for (i = 0; i < CFG_PENDING_ACK_MAX; ++i) {
        if (!s_pending_acks[i].in_use) {
            if (!slot) {
                slot = &s_pending_acks[i];
            }
            continue;
        }
        if (s_pending_acks[i].seq == seq &&
            strcmp(s_pending_acks[i].source_id, norm_source) == 0) {
            s_pending_acks[i].ts_ms = now_ms;
            return;
        }
        if (!slot || s_pending_acks[i].ts_ms < slot->ts_ms) {
            slot = &s_pending_acks[i];
        }
    }

    if (!slot) {
        return;
    }
    slot->in_use = true;
    slot->seq = seq;
    slot->ts_ms = now_ms;
    snprintf(slot->source_id, sizeof(slot->source_id), "%s", norm_source);
}

static bool pending_ack_consume_match(const sensor_packet_t *pkt, int64_t now_ms)
{
    const char *source = NULL;
    int i = 0;

    if (!pkt) {
        return false;
    }

    pending_ack_prune(now_ms);
    source = resolve_tracker_key(pkt);
    for (i = 0; i < CFG_PENDING_ACK_MAX; ++i) {
        if (!s_pending_acks[i].in_use) {
            continue;
        }
        if (s_pending_acks[i].seq != pkt->seq) {
            continue;
        }
        if (strcmp(s_pending_acks[i].source_id, source) != 0) {
            continue;
        }
        s_pending_acks[i].in_use = false;
        return true;
    }
    return false;
}

static void clear_ack_wait_state(void)
{
    s_ack_wait.waiting = false;
    s_ack_wait.source_id[0] = '\0';
    s_ack_wait.seq = 0;
    s_ack_wait.retry_count = 0;
    s_ack_wait.last_sent_ms = 0;
}

static bool cache_uplink_record(const uplink_backlog_record_t *record, const char *reason)
{
    const sensor_packet_t *pkt = NULL;
    const char *source_key = "__legacy__";
    uint16_t source_cached = 0;
    uint16_t total_cached = 0;
    uint16_t source_limit = backlog_source_quota_limit();

    if (!record) {
        return false;
    }
    pkt = &record->packet;
    source_key = resolve_tracker_key(pkt);

    if (!s_backlog_ready) {
        ESP_LOGW(TAG, "backlog disabled, drop cached sample: reason=%s source=%s seq=%u",
                 reason ? reason : "--", source_key, pkt->seq);
        return false;
    }

    if (uplink_backlog_count_for_source(source_key, &source_cached, &total_cached)) {
        if (source_cached >= source_limit) {
            s_reliability_stats.backlog_quota_drop_total++;
            ESP_LOGW(TAG,
                     "backlog source quota hit, drop cache: source=%s seq=%u src_cached=%u src_limit=%u total_cached=%u",
                     source_key,
                     pkt->seq,
                     (unsigned)source_cached,
                     (unsigned)source_limit,
                     (unsigned)total_cached);
            return false;
        }
    }

    if (!uplink_backlog_push(record)) {
        ESP_LOGE(TAG, "cache failed: reason=%s source=%s seq=%u",
                 reason ? reason : "--", source_key, pkt->seq);
        return false;
    }

    ESP_LOGW(TAG, "sample cached: reason=%s source=%s seq=%u backlog=%u",
             reason ? reason : "--",
             source_key,
             pkt->seq,
             (unsigned)uplink_backlog_size());
    return true;
}

static bool ack_matches_packet(const char *ack_source, uint16_t ack_seq, const sensor_packet_t *pkt)
{
    const char *packet_source = resolve_tracker_key(pkt);
    const char *source = normalize_ack_source(ack_source);

    if (!pkt) {
        return false;
    }
    if (ack_seq != pkt->seq) {
        return false;
    }
    return strcmp(source, packet_source) == 0;
}

static void consume_ack_for_head_record(void)
{
    char ack_source[32] = {0};
    uint16_t ack_seq = 0;
    uplink_backlog_record_t head = {0};
    int64_t now_ms = 0;

    if (!ack_mode_enabled() || !s_backlog_ready) {
        return;
    }

    while (uplink_backlog_peek(&head)) {
        now_ms = esp_timer_get_time() / 1000;
        if (!pending_ack_consume_match(&head.packet, now_ms)) {
            break;
        }
        if (!uplink_backlog_pop()) {
            ESP_LOGE(TAG, "pending-ack pop failed: source=%s seq=%u",
                     resolve_tracker_key(&head.packet),
                     head.packet.seq);
            return;
        }
        ESP_LOGI(TAG, "ack committed(pending): source=%s seq=%u backlog_left=%u",
                 resolve_tracker_key(&head.packet),
                 head.packet.seq,
                 (unsigned)uplink_backlog_size());
        s_reliability_stats.ack_committed_total++;
        clear_ack_wait_state();
    }

    if (!uplink_backlog_peek(&head)) {
        clear_ack_wait_state();
        return;
    }

    while (mqtt_uplink_receive_ack(ack_source, sizeof(ack_source), &ack_seq)) {
        now_ms = esp_timer_get_time() / 1000;
        if (!ack_matches_packet(ack_source, ack_seq, &head.packet)) {
            pending_ack_stage(ack_source, ack_seq, now_ms);
            ESP_LOGW(TAG, "ack staged: expect source=%s seq=%u got source=%s seq=%u",
                     resolve_tracker_key(&head.packet),
                     head.packet.seq,
                     normalize_ack_source(ack_source),
                     ack_seq);
            continue;
        }

        if (!uplink_backlog_pop()) {
            ESP_LOGE(TAG, "ack pop failed: source=%s seq=%u",
                     resolve_tracker_key(&head.packet),
                     head.packet.seq);
            return;
        }

        ESP_LOGI(TAG, "ack committed: source=%s seq=%u backlog_left=%u",
                 resolve_tracker_key(&head.packet),
                 head.packet.seq,
                 (unsigned)uplink_backlog_size());
        s_reliability_stats.ack_committed_total++;
        clear_ack_wait_state();

        if (!uplink_backlog_peek(&head)) {
            return;
        }
    }
}

static void replay_uplink_backlog(void)
{
    uint16_t before = 0;
    uint16_t sent = 0;
    uplink_backlog_record_t record = {0};

    if (!s_backlog_ready) {
        return;
    }

    before = uplink_backlog_size();
    if (before == 0) {
        return;
    }

    consume_ack_for_head_record();

    while (sent < CFG_UPLINK_REPLAY_BATCH) {
        const sensor_packet_t *pkt = NULL;
        const char *source_key = "__legacy__";
        int64_t now_ms = esp_timer_get_time() / 1000;
        bool retry_due_to_timeout = false;

        if (!wifi_manager_is_connected() || !mqtt_uplink_is_connected()) {
            break;
        }
        if (!uplink_backlog_peek(&record)) {
            break;
        }

        pkt = &record.packet;
        source_key = resolve_tracker_key(pkt);

        if (ack_mode_enabled()) {
            if (s_ack_wait.waiting) {
                if (s_ack_wait.seq != pkt->seq || strcmp(s_ack_wait.source_id, source_key) != 0) {
                    ESP_LOGW(TAG, "ack wait reset: expect source=%s seq=%u head source=%s seq=%u",
                             s_ack_wait.source_id, s_ack_wait.seq, source_key, pkt->seq);
                    clear_ack_wait_state();
                } else if ((now_ms - s_ack_wait.last_sent_ms) < CFG_UPLINK_ACK_TIMEOUT_MS) {
                    break;
                } else if (s_ack_wait.retry_count >= CFG_UPLINK_ACK_MAX_RETRY) {
                    ESP_LOGE(TAG, "ack retry exceeded, drop head: source=%s seq=%u retries=%u",
                             source_key, pkt->seq, (unsigned)s_ack_wait.retry_count);
                    if (!uplink_backlog_pop()) {
                        ESP_LOGE(TAG, "drop head failed after retry exceeded");
                        break;
                    }
                    s_reliability_stats.ack_drop_total++;
                    clear_ack_wait_state();
                    continue;
                } else {
                    s_reliability_stats.ack_timeout_total++;
                    retry_due_to_timeout = true;
                }
            }
        }

        if (!mqtt_uplink_publish_telemetry(pkt,
                                           &record.ai_result,
                                           &record.central_result,
                                           &record.local_ai_result,
                                           (ai_mode_t)record.mode)) {
            ESP_LOGW(TAG, "replay publish failed: source=%s seq=%u backlog=%u",
                     source_key, pkt->seq, (unsigned)uplink_backlog_size());
            break;
        }

        sent++;
        if (ack_mode_enabled()) {
            s_reliability_stats.ack_sent_total++;
            if (retry_due_to_timeout) {
                s_reliability_stats.ack_retry_total++;
            }
            s_ack_wait.waiting = true;
            snprintf(s_ack_wait.source_id, sizeof(s_ack_wait.source_id), "%s", source_key);
            s_ack_wait.seq = pkt->seq;
            s_ack_wait.retry_count++;
            s_ack_wait.last_sent_ms = now_ms;
            ESP_LOGI(TAG, "replay publish sent(wait ack): source=%s seq=%u retry=%u backlog=%u",
                     source_key,
                     pkt->seq,
                     (unsigned)s_ack_wait.retry_count,
                     (unsigned)uplink_backlog_size());
            break;
        } else {
            if (!uplink_backlog_pop()) {
                ESP_LOGE(TAG, "replay pop failed: source=%s seq=%u", source_key, pkt->seq);
                break;
            }
            ESP_LOGI(TAG, "replay publish ok: source=%s seq=%u backlog_left=%u",
                     source_key, pkt->seq, (unsigned)uplink_backlog_size());
        }
    }

    if (sent > 0) {
        ESP_LOGI(TAG, "replay cycle done: sent=%u before=%u after=%u",
                 (unsigned)sent,
                 (unsigned)before,
                 (unsigned)uplink_backlog_size());
    }
}

static void track_packet_sequence(const sensor_packet_t *pkt,
                                  seq_tracker_t *tracker,
                                  bool allow_retransmit)
{
    const char *source_key = resolve_tracker_key(pkt);
    uint16_t expected = 0;
    uint16_t delta = 0;
    uint16_t missing = 0;
    uint16_t seq = 0;

    if (!pkt || !tracker || pkt->version != SENSOR_PAYLOAD_V2) {
        return;
    }
    if (!tracker->has_last_seq) {
        tracker->has_last_seq = true;
        tracker->last_seq = pkt->seq;
        ESP_LOGI(TAG, "seq init: source=%s seq=%u", source_key, pkt->seq);
        return;
    }

    expected = (uint16_t)(tracker->last_seq + 1U);
    if (pkt->seq == tracker->last_seq) {
        tracker->duplicate_count++;
        ESP_LOGW(TAG, "seq duplicate: source=%s current=%u duplicate_count=%lu",
                 source_key, pkt->seq, (unsigned long)tracker->duplicate_count);
        return;
    }

    delta = (uint16_t)(pkt->seq - tracker->last_seq);
    if (pkt->seq == expected) {
        tracker->last_seq = pkt->seq;
        return;
    }

    if (delta < 0x8000U) {
        tracker->gap_count++;
        missing = (uint16_t)(delta - 1U);
        ESP_LOGW(TAG,
                 "seq gap detected: source=%s last=%u current=%u missing=%u gap_count=%lu",
                 source_key,
                 tracker->last_seq,
                 pkt->seq,
                 (unsigned)missing,
                 (unsigned long)tracker->gap_count);
        if (!allow_retransmit) {
            ESP_LOGI(TAG, "seq gap kept as log-only: source=%s current packet not in alert/door-edge stage", source_key);
        } else if (missing > 0U && missing <= CFG_RETRANS_REQUEST_MAX_GAP) {
            for (seq = expected; seq != pkt->seq; ++seq) {
                (void)ble_client_request_retransmit_for_source(
                    (pkt->has_source_id && pkt->source_id[0] != '\0') ? pkt->source_id : NULL,
                    seq
                );
            }
        } else if (missing > CFG_RETRANS_REQUEST_MAX_GAP) {
            ESP_LOGW(TAG,
                     "skip retransmit request: source=%s missing=%u exceeds limit=%u",
                     source_key,
                     (unsigned)missing,
                     (unsigned)CFG_RETRANS_REQUEST_MAX_GAP);
        }
        tracker->last_seq = pkt->seq;
        return;
    }

    tracker->out_of_order_count++;
    ESP_LOGW(TAG,
             "seq out-of-order: source=%s last=%u current=%u out_of_order_count=%lu",
             source_key,
             tracker->last_seq,
             pkt->seq,
             (unsigned long)tracker->out_of_order_count);
}

static void uplink_task(void *arg)
{
    sensor_packet_t pkt = {0};

    (void)arg;

    while (1) {
        threshold_config_t cfg = {
            .temp_min = CFG_THRESHOLD_TEMP_MIN_DEFAULT,
            .temp_max = CFG_THRESHOLD_TEMP_MAX_DEFAULT,
            .hum_min = CFG_THRESHOLD_HUM_MIN_DEFAULT,
            .hum_max = CFG_THRESHOLD_HUM_MAX_DEFAULT,
        };
        ai_mode_t mode = AI_MODE_HYBRID;
        float sensitivity = CFG_AI_SENSITIVITY_DEFAULT;
        ai_infer_result_t ai_result = {0};
        central_zone_analysis_t central_result = {0};
        local_ai_model_result_t local_ai_result = {0};
        local_interaction_snapshot_t local_state = {0};
        seq_tracker_t *seq_tracker = NULL;
        bool threshold_alarm = false;
        bool raw_alarm = false;
        bool allow_retransmit = false;
        uplink_backlog_record_t record = {0};

        if (xQueueReceive(s_uplink_queue, &pkt, pdMS_TO_TICKS(250)) != pdTRUE) {
            replay_uplink_backlog();
            continue;
        }

        (void)mqtt_uplink_get_threshold_config(&cfg);
        (void)mqtt_uplink_get_ai_mode(&mode);
        (void)mqtt_uplink_get_ai_sensitivity(&sensitivity);
        seq_tracker = get_seq_tracker(&pkt);

        ai_detector_infer(&pkt, cfg.temp_min, cfg.temp_max, cfg.hum_min, cfg.hum_max,
                          sensitivity, &ai_result);
        central_zone_analyzer_infer(&pkt,
                                    cfg.temp_min,
                                    cfg.temp_max,
                                    cfg.hum_min,
                                    cfg.hum_max,
                                    &central_result);
        local_ai_model_infer(&pkt,
                             &central_result,
                             cfg.temp_min,
                             cfg.temp_max,
                             cfg.hum_min,
                             cfg.hum_max,
                             &local_ai_result);
        threshold_alarm = evaluate_threshold_alarm(&pkt, &cfg);
        allow_retransmit = is_retransmit_worthy_packet(&pkt, threshold_alarm, ai_result.ai_alarm, seq_tracker);
        track_packet_sequence(&pkt, seq_tracker, allow_retransmit);
        raw_alarm = select_alarm_output(mode, threshold_alarm, ai_result.ai_alarm);
        local_interaction_update(raw_alarm, esp_timer_get_time() / 1000, &local_state);
        alarm_output_set(local_state.output_active);
        publish_intercore_sensor_frame(&pkt, &ai_result, &central_result, &local_ai_result, mode, &local_state);
        record.packet = pkt;
        record.ai_result = ai_result;
        record.central_result = central_result;
        record.local_ai_result = local_ai_result;
        record.mode = (uint8_t)mode;

        if (ack_mode_enabled()) {
            if (!cache_uplink_record(&record, "enqueue_reliable")) {
                if (wifi_manager_is_connected() && mqtt_uplink_is_connected()) {
                    if (mqtt_uplink_publish_telemetry(&pkt,
                                                      &ai_result,
                                                      &central_result,
                                                      &local_ai_result,
                                                      mode)) {
                        ESP_LOGW(TAG,
                                 "cache bypass publish ok: source=%s seq=%u",
                                 resolve_tracker_key(&pkt),
                                 pkt.seq);
                    } else {
                        ESP_LOGE(TAG,
                                 "cache bypass publish failed: source=%s seq=%u",
                                 resolve_tracker_key(&pkt),
                                 pkt.seq);
                    }
                }
            }
            replay_uplink_backlog();
            log_packet_summary(&pkt,
                               &ai_result,
                               &central_result,
                               &local_ai_result,
                               mode,
                               &local_state,
                               "analyze(ack)");
            continue;
        }

        if (!wifi_manager_is_connected()) {
            (void)cache_uplink_record(&record, "wifi_disconnected");
            continue;
        }
        if (!mqtt_uplink_is_connected()) {
            (void)cache_uplink_record(&record, "mqtt_disconnected");
            continue;
        }

        replay_uplink_backlog();
        if (!mqtt_uplink_publish_telemetry(&pkt,
                                           &ai_result,
                                           &central_result,
                                           &local_ai_result,
                                           mode)) {
            (void)cache_uplink_record(&record, "publish_failed");
            continue;
        }

        log_packet_summary(&pkt,
                           &ai_result,
                           &central_result,
                           &local_ai_result,
                           mode,
                           &local_state,
                           "publish ok");
    }
}

void wifi_uplink_start(void)
{
    BaseType_t ok = pdFAIL;

    if (s_uplink_queue) {
        return;
    }

    if (!topic_registry_init(&s_topics)) {
        ESP_LOGE(TAG, "init topic registry failed");
        return;
    }
    ESP_LOGI(TAG, "DeviceID=%s", s_topics.device_id);
    ESP_LOGI(TAG, "TelemetryTopic=%s", s_topics.topic_telemetry);
    ESP_LOGI(TAG, "CloudEventTopic=%s", s_topics.topic_cloud_event);
    ESP_LOGI(TAG, "AckTopic=%s", s_topics.topic_ack);

    alarm_output_init();
    ai_detector_init();
    central_zone_analyzer_init();
    local_ai_model_init();
    local_interaction_init();
    if (!intercore_bus_init()) {
        ESP_LOGW(TAG, "intercore bus init failed, UI core data interface unavailable");
    }
    memset(&s_reliability_stats, 0, sizeof(s_reliability_stats));
    s_reliability_stats.ack_enabled = ack_mode_enabled();
    clear_ack_wait_state();

    wifi_manager_start();
    if (!wifi_manager_wait_connected(CFG_WIFI_CONNECT_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "wifi connect timeout");
        return;
    }
    if (!wifi_manager_wait_time_ready(CFG_NTP_SYNC_TIMEOUT_MS)) {
        ESP_LOGW(TAG, "ntp time not ready yet, BLE sender may remain unsynced temporarily");
    }

    if (!mqtt_uplink_start(&s_topics)) {
        ESP_LOGE(TAG, "mqtt start failed");
        return;
    }

    s_uplink_queue = xQueueCreate(CFG_UPLINK_QUEUE_LEN, sizeof(sensor_packet_t));
    if (!s_uplink_queue) {
        ESP_LOGE(TAG, "create uplink queue failed");
        return;
    }
    s_backlog_ready = uplink_backlog_init();
    if (!s_backlog_ready) {
        ESP_LOGW(TAG, "uplink backlog unavailable, reliability fallback=volatile_only");
    } else {
        ESP_LOGI(TAG, "uplink backlog enabled: cached=%u cap=%u source_limit=%u",
                 (unsigned)uplink_backlog_size(),
                 (unsigned)CFG_UPLINK_BACKLOG_CAPACITY,
                 (unsigned)backlog_source_quota_limit());
    }

    ok = xTaskCreatePinnedToCore(
        uplink_task,
        "uplink_task",
        CFG_UPLINK_TASK_STACK,
        NULL,
        CFG_UPLINK_TASK_PRIO,
        NULL,
        CFG_COMM_CORE_ID
    );
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "create uplink task failed");
        return;
    }

    ESP_LOGI(TAG, "wifi+mqtt uplink started");
}

void wifi_uplink_publish_sensor(const sensor_packet_t *packet)
{
    if (!packet || !s_uplink_queue) {
        return;
    }

    if (xQueueSend(s_uplink_queue, packet, 0) != pdTRUE) {
        ESP_LOGW(TAG, "uplink queue full, drop one sample");
    }
}

void wifi_uplink_get_reliability_stats(wifi_uplink_reliability_stats_t *out)
{
    if (!out) {
        return;
    }

    *out = s_reliability_stats;
    out->ack_enabled = ack_mode_enabled();
    out->ack_waiting = s_ack_wait.waiting;
    out->backlog_current = s_backlog_ready ? uplink_backlog_size() : 0;
}
