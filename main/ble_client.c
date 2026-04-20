#include "ble_client.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_bt.h"
#include "esp_bt_defs.h"
#include "esp_bt_main.h"
#include "esp_err.h"
#include "esp_gap_ble_api.h"
#include "esp_gatt_common_api.h"
#include "esp_gattc_api.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"
#include "wifi_manager.h"

static const char *TAG = "BLE_CLIENT";

typedef struct {
    bool in_use;
    bool connected;
    bool service_found;
    bool notify_enabled;
    bool notify_reg_pending;
    uint16_t conn_id;
    esp_bd_addr_t peer_bda;
    esp_ble_addr_type_t peer_addr_type;

    uint16_t service_start_handle;
    uint16_t service_end_handle;
    uint16_t notify_char_handle;
    uint16_t time_sync_char_handle;
    uint16_t retrans_req_char_handle;

    char source_id[32];
} ble_link_t;

typedef struct {
    bool inited;
    bool scanning;
    bool opening;
    bool reconnect_scheduled;

    esp_gatt_if_t gattc_if;
    uint16_t app_id;
    uint32_t retry_delay_ms;
    ble_sensor_data_cb_t sensor_cb;
    ble_link_t links[CFG_BLE_MAX_CONNECTIONS];
} ble_client_ctx_t;

static ble_client_ctx_t s_ctx = {
    .gattc_if = ESP_GATT_IF_NONE,
    .retry_delay_ms = CFG_RETRY_DELAY_MIN_MS,
};

static esp_ble_scan_params_t s_scan_params = {
    .scan_type = BLE_SCAN_TYPE_ACTIVE,
    .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL,
    .scan_interval = 0x50,
    .scan_window = 0x30,
    .scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE,
};

static esp_bt_uuid_t s_service_uuid = {
    .len = ESP_UUID_LEN_16,
    .uuid = { .uuid16 = CFG_UUID_SERVICE }
};

static esp_bt_uuid_t s_sensor_char_uuid = {
    .len = ESP_UUID_LEN_16,
    .uuid = { .uuid16 = CFG_UUID_CHAR_SENSOR_DATA }
};

static esp_bt_uuid_t s_time_sync_char_uuid = {
    .len = ESP_UUID_LEN_16,
    .uuid = { .uuid16 = CFG_UUID_CHAR_TIME_SYNC }
};

static esp_bt_uuid_t s_retrans_req_char_uuid = {
    .len = ESP_UUID_LEN_16,
    .uuid = { .uuid16 = CFG_UUID_CHAR_RETRANS_REQ }
};

static esp_bt_uuid_t s_cccd_uuid = {
    .len = ESP_UUID_LEN_16,
    .uuid = { .uuid16 = CFG_UUID_CCCD }
};

static void format_ts24(uint32_t ts_s, char *out, size_t out_size)
{
    time_t raw = (time_t)ts_s;
    struct tm tm_info = {0};

    if (!out || out_size == 0) {
        return;
    }
    if (ts_s == 0) {
        snprintf(out, out_size, "--");
        return;
    }

    localtime_r(&raw, &tm_info);
    strftime(out, out_size, "%Y-%m-%d %H:%M:%S", &tm_info);
}

static void format_unix_ms_24(uint64_t unix_ms, char *out, size_t out_size)
{
    time_t raw = (time_t)(unix_ms / 1000ULL);
    struct tm tm_info = {0};

    if (!out || out_size == 0) {
        return;
    }
    if (unix_ms == 0) {
        snprintf(out, out_size, "--");
        return;
    }

    localtime_r(&raw, &tm_info);
    strftime(out, out_size, "%Y-%m-%d %H:%M:%S", &tm_info);
}

static void format_bda(const esp_bd_addr_t bda, char *out, size_t out_size)
{
    if (!out || out_size == 0) {
        return;
    }
    if (!bda) {
        snprintf(out, out_size, "--");
        return;
    }
    snprintf(out, out_size, "%02X:%02X:%02X:%02X:%02X:%02X",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);
}

static bool bda_equal(const esp_bd_addr_t a, const esp_bd_addr_t b)
{
    return memcmp(a, b, ESP_BD_ADDR_LEN) == 0;
}

static void put_u64_le(uint8_t *p, uint64_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
    p[4] = (uint8_t)((v >> 32) & 0xFF);
    p[5] = (uint8_t)((v >> 40) & 0xFF);
    p[6] = (uint8_t)((v >> 48) & 0xFF);
    p[7] = (uint8_t)((v >> 56) & 0xFF);
}

static void put_u16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static int active_link_count(void)
{
    int n = 0;
    int i = 0;

    for (i = 0; i < CFG_BLE_MAX_CONNECTIONS; ++i) {
        if (s_ctx.links[i].in_use) {
            n++;
        }
    }
    return n;
}

static bool has_free_slot(void)
{
    return active_link_count() < CFG_BLE_MAX_CONNECTIONS;
}

static int find_link_by_bda(const esp_bd_addr_t bda)
{
    int i = 0;
    if (!bda) {
        return -1;
    }
    for (i = 0; i < CFG_BLE_MAX_CONNECTIONS; ++i) {
        if (s_ctx.links[i].in_use && bda_equal(s_ctx.links[i].peer_bda, bda)) {
            return i;
        }
    }
    return -1;
}

static int find_link_by_conn_id(uint16_t conn_id)
{
    int i = 0;
    for (i = 0; i < CFG_BLE_MAX_CONNECTIONS; ++i) {
        if (s_ctx.links[i].in_use && s_ctx.links[i].connected &&
            s_ctx.links[i].conn_id == conn_id) {
            return i;
        }
    }
    return -1;
}

static void clear_link(int idx)
{
    if (idx < 0 || idx >= CFG_BLE_MAX_CONNECTIONS) {
        return;
    }
    memset(&s_ctx.links[idx], 0, sizeof(s_ctx.links[idx]));
}

static int alloc_link(const esp_bd_addr_t bda, esp_ble_addr_type_t addr_type)
{
    int i = 0;

    if (!bda) {
        return -1;
    }

    i = find_link_by_bda(bda);
    if (i >= 0) {
        return i;
    }

    for (i = 0; i < CFG_BLE_MAX_CONNECTIONS; ++i) {
        if (!s_ctx.links[i].in_use) {
            ble_link_t *link = &s_ctx.links[i];
            memset(link, 0, sizeof(*link));
            link->in_use = true;
            link->peer_addr_type = addr_type;
            memcpy(link->peer_bda, bda, ESP_BD_ADDR_LEN);
            return i;
        }
    }
    return -1;
}

static bool adv_name_matches(const uint8_t *adv_data)
{
    uint8_t len = 0;
    uint8_t *name = esp_ble_resolve_adv_data((uint8_t *)adv_data, ESP_BLE_AD_TYPE_NAME_CMPL, &len);
    if (!name || len == 0) {
        name = esp_ble_resolve_adv_data((uint8_t *)adv_data, ESP_BLE_AD_TYPE_NAME_SHORT, &len);
    }
    if (!name || len == 0) {
        return false;
    }

    return (len == strlen(CFG_PEER_NAME)) && (memcmp(name, CFG_PEER_NAME, len) == 0);
}

static void start_scan(void)
{
    esp_err_t err = ESP_OK;

    if (s_ctx.gattc_if == ESP_GATT_IF_NONE) {
        return;
    }
    if (s_ctx.scanning || s_ctx.opening || !has_free_slot()) {
        return;
    }

    err = esp_ble_gap_start_scanning(CFG_SCAN_DURATION_SECONDS);
    if (err == ESP_OK) {
        s_ctx.scanning = true;
        ESP_LOGI(TAG, "start scan, duration=%d s, active_links=%d/%d",
                 CFG_SCAN_DURATION_SECONDS, active_link_count(), CFG_BLE_MAX_CONNECTIONS);
    } else {
        ESP_LOGE(TAG, "start scan failed: %s", esp_err_to_name(err));
    }
}

static void reconnect_task(void *arg)
{
    uint32_t wait_ms = s_ctx.retry_delay_ms;

    (void)arg;
    ESP_LOGI(TAG, "retry scan after %" PRIu32 " ms", wait_ms);
    vTaskDelay(pdMS_TO_TICKS(wait_ms));
    s_ctx.reconnect_scheduled = false;
    start_scan();
    vTaskDelete(NULL);
}

static void schedule_reconnect(void)
{
    uint32_t next = 0;

    if (s_ctx.reconnect_scheduled) {
        return;
    }
    if (!has_free_slot()) {
        return;
    }

    s_ctx.reconnect_scheduled = true;
    xTaskCreatePinnedToCore(reconnect_task, "ble_retry", 3072, NULL, 4, NULL, CFG_COMM_CORE_ID);

    next = s_ctx.retry_delay_ms * 2U;
    if (next > CFG_RETRY_DELAY_MAX_MS) {
        next = CFG_RETRY_DELAY_MAX_MS;
    }
    s_ctx.retry_delay_ms = next;
}

static uint16_t find_char_handle_by_uuid(const ble_link_t *link, esp_bt_uuid_t char_uuid)
{
    uint16_t count = 0;
    uint16_t handle = 0;
    esp_gatt_status_t st = ESP_GATT_OK;
    esp_gattc_char_elem_t *chars = NULL;

    if (!link) {
        return 0;
    }

    st = esp_ble_gattc_get_attr_count(
        s_ctx.gattc_if,
        link->conn_id,
        ESP_GATT_DB_CHARACTERISTIC,
        link->service_start_handle,
        link->service_end_handle,
        0,
        &count
    );
    if (st != ESP_GATT_OK || count == 0) {
        return 0;
    }

    chars = calloc(count, sizeof(esp_gattc_char_elem_t));
    if (!chars) {
        return 0;
    }

    st = esp_ble_gattc_get_char_by_uuid(
        s_ctx.gattc_if,
        link->conn_id,
        link->service_start_handle,
        link->service_end_handle,
        char_uuid,
        chars,
        &count
    );
    if (st == ESP_GATT_OK && count > 0) {
        handle = chars[0].char_handle;
    }
    free(chars);
    return handle;
}

static void write_time_sync(ble_link_t *link)
{
    uint64_t unix_ms = 0;
    uint8_t payload[8] = {0};
    char time_text[24] = {0};
    char bda_text[24] = {0};
    esp_err_t err = ESP_OK;

    if (!link || !link->connected || !link->time_sync_char_handle) {
        return;
    }
    if (!wifi_manager_get_unix_time_ms(&unix_ms)) {
        ESP_LOGW(TAG, "skip time sync: local ntp time is not ready");
        return;
    }

    put_u64_le(payload, unix_ms);
    err = esp_ble_gattc_write_char(
        s_ctx.gattc_if,
        link->conn_id,
        link->time_sync_char_handle,
        sizeof(payload),
        payload,
        ESP_GATT_WRITE_TYPE_RSP,
        ESP_GATT_AUTH_REQ_NONE
    );
    format_bda(link->peer_bda, bda_text, sizeof(bda_text));
    if (err == ESP_OK) {
        format_unix_ms_24(unix_ms, time_text, sizeof(time_text));
        ESP_LOGI(TAG, "time sync write requested, bda=%s handle=%u unix_ms=%llu time=%s",
                 bda_text, link->time_sync_char_handle, (unsigned long long)unix_ms, time_text);
    } else {
        ESP_LOGW(TAG, "time sync write failed, bda=%s err=%s", bda_text, esp_err_to_name(err));
    }
}

static void on_search_complete(ble_link_t *link, int idx)
{
    char bda_text[24] = {0};

    if (!link) {
        return;
    }
    format_bda(link->peer_bda, bda_text, sizeof(bda_text));

    if (!link->service_found) {
        ESP_LOGW(TAG, "service 0x%04X not found, close link[%d] bda=%s", CFG_UUID_SERVICE, idx, bda_text);
        esp_ble_gattc_close(s_ctx.gattc_if, link->conn_id);
        return;
    }

    link->notify_char_handle = find_char_handle_by_uuid(link, s_sensor_char_uuid);
    if (!link->notify_char_handle) {
        ESP_LOGE(TAG, "notify char 0x%04X not found, link[%d] bda=%s", CFG_UUID_CHAR_SENSOR_DATA, idx, bda_text);
        esp_ble_gattc_close(s_ctx.gattc_if, link->conn_id);
        return;
    }

    link->time_sync_char_handle = find_char_handle_by_uuid(link, s_time_sync_char_uuid);
    if (link->time_sync_char_handle) {
        ESP_LOGI(TAG, "time sync char found, link[%d] bda=%s handle=%u",
                 idx, bda_text, link->time_sync_char_handle);
    } else {
        ESP_LOGW(TAG, "time sync char 0x%04X not found, link[%d] bda=%s",
                 CFG_UUID_CHAR_TIME_SYNC, idx, bda_text);
    }

    link->retrans_req_char_handle = find_char_handle_by_uuid(link, s_retrans_req_char_uuid);
    if (link->retrans_req_char_handle) {
        ESP_LOGI(TAG, "retrans req char found, link[%d] bda=%s handle=%u",
                 idx, bda_text, link->retrans_req_char_handle);
    } else {
        ESP_LOGW(TAG, "retrans req char 0x%04X not found, link[%d] bda=%s",
                 CFG_UUID_CHAR_RETRANS_REQ, idx, bda_text);
    }

    ESP_LOGI(TAG, "register notify, link[%d] bda=%s handle=%u",
             idx, bda_text, link->notify_char_handle);
    link->notify_reg_pending = true;
    if (esp_ble_gattc_register_for_notify(s_ctx.gattc_if, link->peer_bda, link->notify_char_handle) != ESP_OK) {
        link->notify_reg_pending = false;
        ESP_LOGE(TAG, "register notify request failed, link[%d] bda=%s", idx, bda_text);
    }
}

static void write_cccd_enable_notify(ble_link_t *link, int idx)
{
    uint16_t count = 0;
    esp_gatt_status_t st = ESP_GATT_OK;
    esp_gattc_descr_elem_t *descr = NULL;
    uint16_t notify_en = 1;
    esp_err_t err = ESP_OK;
    char bda_text[24] = {0};

    if (!link || !link->connected || !link->notify_char_handle) {
        return;
    }
    format_bda(link->peer_bda, bda_text, sizeof(bda_text));

    st = esp_ble_gattc_get_attr_count(
        s_ctx.gattc_if,
        link->conn_id,
        ESP_GATT_DB_DESCRIPTOR,
        link->service_start_handle,
        link->service_end_handle,
        link->notify_char_handle,
        &count
    );
    if (st != ESP_GATT_OK || count == 0) {
        ESP_LOGE(TAG, "descriptor query failed, link[%d] bda=%s status=%d count=%u",
                 idx, bda_text, st, count);
        return;
    }

    descr = calloc(count, sizeof(esp_gattc_descr_elem_t));
    if (!descr) {
        ESP_LOGE(TAG, "out of memory: cannot query descriptors");
        return;
    }

    st = esp_ble_gattc_get_descr_by_char_handle(
        s_ctx.gattc_if,
        link->conn_id,
        link->notify_char_handle,
        s_cccd_uuid,
        descr,
        &count
    );
    if (st != ESP_GATT_OK || count == 0) {
        ESP_LOGE(TAG, "CCCD descriptor not found, link[%d] bda=%s", idx, bda_text);
        free(descr);
        return;
    }

    err = esp_ble_gattc_write_char_descr(
        s_ctx.gattc_if,
        link->conn_id,
        descr[0].handle,
        sizeof(notify_en),
        (uint8_t *)&notify_en,
        ESP_GATT_WRITE_TYPE_RSP,
        ESP_GATT_AUTH_REQ_NONE
    );
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "write CCCD failed, link[%d] bda=%s err=%s",
                 idx, bda_text, esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "CCCD write requested, link[%d] bda=%s handle=%u",
                 idx, bda_text, descr[0].handle);
    }
    free(descr);
}

static bool request_retransmit_on_link(ble_link_t *link, uint16_t seq)
{
    uint8_t payload[2] = {0};
    esp_err_t err = ESP_OK;
    char bda_text[24] = {0};

    if (!link || !link->connected || !link->retrans_req_char_handle) {
        return false;
    }

    put_u16_le(payload, seq);
    err = esp_ble_gattc_write_char(
        s_ctx.gattc_if,
        link->conn_id,
        link->retrans_req_char_handle,
        sizeof(payload),
        payload,
        ESP_GATT_WRITE_TYPE_RSP,
        ESP_GATT_AUTH_REQ_NONE
    );
    format_bda(link->peer_bda, bda_text, sizeof(bda_text));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "retransmit request failed: seq=%u bda=%s err=%s",
                 seq, bda_text, esp_err_to_name(err));
        return false;
    }

    ESP_LOGI(TAG, "retransmit request queued: seq=%u bda=%s handle=%u source=%s",
             seq, bda_text, link->retrans_req_char_handle,
             link->source_id[0] ? link->source_id : "--");
    return true;
}

static void gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT:
        start_scan();
        break;

    case ESP_GAP_BLE_SCAN_START_COMPLETE_EVT:
        if (param->scan_start_cmpl.status != ESP_BT_STATUS_SUCCESS) {
            s_ctx.scanning = false;
            ESP_LOGE(TAG, "scan start failed, status=%d", param->scan_start_cmpl.status);
            schedule_reconnect();
        }
        break;

    case ESP_GAP_BLE_SCAN_STOP_COMPLETE_EVT:
        s_ctx.scanning = false;
        if (has_free_slot() && !s_ctx.opening) {
            start_scan();
        }
        break;

    case ESP_GAP_BLE_SCAN_RESULT_EVT: {
        esp_ble_gap_cb_param_t *scan = param;
        char bda_text[24] = {0};
        int idx = -1;
        esp_err_t err = ESP_OK;

        if (scan->scan_rst.search_evt == ESP_GAP_SEARCH_INQ_CMPL_EVT) {
            s_ctx.scanning = false;
            if (has_free_slot() && !s_ctx.opening) {
                start_scan();
            }
            break;
        }
        if (scan->scan_rst.search_evt != ESP_GAP_SEARCH_INQ_RES_EVT) {
            break;
        }
        if (!has_free_slot()) {
            break;
        }
        if (!adv_name_matches(scan->scan_rst.ble_adv)) {
            break;
        }
        if (find_link_by_bda(scan->scan_rst.bda) >= 0) {
            break;
        }

        idx = alloc_link(scan->scan_rst.bda, scan->scan_rst.ble_addr_type);
        if (idx < 0) {
            break;
        }
        format_bda(scan->scan_rst.bda, bda_text, sizeof(bda_text));
        ESP_LOGI(TAG, "target matched: %s, opening link[%d] bda=%s", CFG_PEER_NAME, idx, bda_text);
        if (s_ctx.scanning) {
            esp_ble_gap_stop_scanning();
        }
        s_ctx.opening = true;
        err = esp_ble_gattc_open(s_ctx.gattc_if, s_ctx.links[idx].peer_bda, s_ctx.links[idx].peer_addr_type, true);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "open request failed, link[%d] bda=%s err=%s", idx, bda_text, esp_err_to_name(err));
            s_ctx.opening = false;
            clear_link(idx);
            schedule_reconnect();
            break;
        }
        break;
    }

    case ESP_GAP_BLE_SEC_REQ_EVT:
        esp_ble_gap_security_rsp(param->ble_security.ble_req.bd_addr, true);
        break;

    case ESP_GAP_BLE_PASSKEY_REQ_EVT:
        esp_ble_passkey_reply(param->ble_security.ble_req.bd_addr, true, CFG_PEER_PASSKEY);
        ESP_LOGI(TAG, "passkey replied: %06d", CFG_PEER_PASSKEY);
        break;

    case ESP_GAP_BLE_AUTH_CMPL_EVT:
        if (param->ble_security.auth_cmpl.success) {
            ESP_LOGI(TAG, "BLE auth success");
        } else {
            ESP_LOGW(TAG, "BLE auth failed, reason=0x%02X", param->ble_security.auth_cmpl.fail_reason);
        }
        break;

    default:
        break;
    }
}

static void gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                esp_ble_gattc_cb_param_t *param)
{
    int idx = -1;
    char bda_text[24] = {0};

    if (s_ctx.gattc_if != ESP_GATT_IF_NONE &&
        gattc_if != ESP_GATT_IF_NONE &&
        gattc_if != s_ctx.gattc_if &&
        event != ESP_GATTC_REG_EVT) {
        return;
    }

    switch (event) {
    case ESP_GATTC_REG_EVT:
        if (param->reg.status != ESP_GATT_OK) {
            ESP_LOGE(TAG, "GATTC register failed, status=%d", param->reg.status);
            return;
        }
        s_ctx.gattc_if = gattc_if;
        ESP_LOGI(TAG, "GATTC registered, gattc_if=%d", gattc_if);
        esp_ble_gap_set_scan_params(&s_scan_params);
        break;

    case ESP_GATTC_OPEN_EVT:
        s_ctx.opening = false;
        format_bda(param->open.remote_bda, bda_text, sizeof(bda_text));
        if (param->open.status != ESP_GATT_OK) {
            ESP_LOGE(TAG, "connect failed, bda=%s status=%d", bda_text, param->open.status);
            idx = find_link_by_bda(param->open.remote_bda);
            if (idx >= 0) {
                clear_link(idx);
            }
            schedule_reconnect();
            break;
        }

        idx = find_link_by_bda(param->open.remote_bda);
        if (idx < 0) {
            idx = alloc_link(param->open.remote_bda, BLE_ADDR_TYPE_PUBLIC);
        }
        if (idx < 0) {
            ESP_LOGW(TAG, "no slot for opened connection bda=%s conn_id=%u, close", bda_text, param->open.conn_id);
            esp_ble_gattc_close(s_ctx.gattc_if, param->open.conn_id);
            break;
        }

        s_ctx.links[idx].connected = true;
        s_ctx.links[idx].conn_id = param->open.conn_id;
        s_ctx.links[idx].service_found = false;
        s_ctx.links[idx].notify_enabled = false;
        s_ctx.links[idx].notify_reg_pending = false;
        s_ctx.links[idx].service_start_handle = 0;
        s_ctx.links[idx].service_end_handle = 0;
        s_ctx.links[idx].notify_char_handle = 0;
        s_ctx.links[idx].time_sync_char_handle = 0;
        s_ctx.links[idx].retrans_req_char_handle = 0;
        s_ctx.links[idx].source_id[0] = '\0';
        s_ctx.retry_delay_ms = CFG_RETRY_DELAY_MIN_MS;

        ESP_LOGI(TAG, "connected link[%d], bda=%s conn_id=%u active=%d/%d",
                 idx, bda_text, s_ctx.links[idx].conn_id, active_link_count(), CFG_BLE_MAX_CONNECTIONS);
        esp_ble_gattc_send_mtu_req(s_ctx.gattc_if, s_ctx.links[idx].conn_id);
        if (has_free_slot() && !s_ctx.opening) {
            start_scan();
        }
        break;

    case ESP_GATTC_CFG_MTU_EVT:
        idx = find_link_by_conn_id(param->cfg_mtu.conn_id);
        if (idx < 0) {
            break;
        }
        format_bda(s_ctx.links[idx].peer_bda, bda_text, sizeof(bda_text));
        if (param->cfg_mtu.status == ESP_GATT_OK) {
            ESP_LOGI(TAG, "MTU negotiated link[%d] bda=%s mtu=%u", idx, bda_text, param->cfg_mtu.mtu);
        } else {
            ESP_LOGW(TAG, "MTU negotiation failed link[%d] bda=%s, continue", idx, bda_text);
        }
        esp_ble_gattc_search_service(s_ctx.gattc_if, s_ctx.links[idx].conn_id, &s_service_uuid);
        break;

    case ESP_GATTC_SEARCH_RES_EVT: {
        esp_gatt_id_t *id = &param->search_res.srvc_id;
        idx = find_link_by_conn_id(param->search_res.conn_id);
        if (idx < 0) {
            break;
        }
        if (id->uuid.len == ESP_UUID_LEN_16 && id->uuid.uuid.uuid16 == CFG_UUID_SERVICE) {
            s_ctx.links[idx].service_found = true;
            s_ctx.links[idx].service_start_handle = param->search_res.start_handle;
            s_ctx.links[idx].service_end_handle = param->search_res.end_handle;
            format_bda(s_ctx.links[idx].peer_bda, bda_text, sizeof(bda_text));
            ESP_LOGI(TAG, "service found link[%d] bda=%s 0x%04X handle=[%u,%u]",
                     idx, bda_text, CFG_UUID_SERVICE,
                     s_ctx.links[idx].service_start_handle, s_ctx.links[idx].service_end_handle);
        }
        break;
    }

    case ESP_GATTC_SEARCH_CMPL_EVT:
        idx = find_link_by_conn_id(param->search_cmpl.conn_id);
        if (idx < 0) {
            break;
        }
        on_search_complete(&s_ctx.links[idx], idx);
        break;

    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
        if (param->reg_for_notify.status != ESP_GATT_OK) {
            ESP_LOGE(TAG, "register notify failed, handle=%u status=%d",
                     param->reg_for_notify.handle, param->reg_for_notify.status);
            for (idx = 0; idx < CFG_BLE_MAX_CONNECTIONS; ++idx) {
                if (s_ctx.links[idx].notify_reg_pending &&
                    s_ctx.links[idx].notify_char_handle == param->reg_for_notify.handle) {
                    s_ctx.links[idx].notify_reg_pending = false;
                }
            }
            break;
        }
        idx = -1;
        for (int i = 0; i < CFG_BLE_MAX_CONNECTIONS; ++i) {
            if (!s_ctx.links[i].connected) {
                continue;
            }
            if (s_ctx.links[i].notify_reg_pending &&
                s_ctx.links[i].notify_char_handle == param->reg_for_notify.handle) {
                idx = i;
                break;
            }
        }
        if (idx >= 0) {
            s_ctx.links[idx].notify_reg_pending = false;
            write_cccd_enable_notify(&s_ctx.links[idx], idx);
            break;
        }
        for (idx = 0; idx < CFG_BLE_MAX_CONNECTIONS; ++idx) {
            if (!s_ctx.links[idx].connected) {
                continue;
            }
            if (s_ctx.links[idx].notify_char_handle == param->reg_for_notify.handle) {
                s_ctx.links[idx].notify_reg_pending = false;
                write_cccd_enable_notify(&s_ctx.links[idx], idx);
                break;
            }
        }
        break;

    case ESP_GATTC_WRITE_DESCR_EVT:
        idx = find_link_by_conn_id(param->write.conn_id);
        if (idx < 0) {
            break;
        }
        format_bda(s_ctx.links[idx].peer_bda, bda_text, sizeof(bda_text));
        if (param->write.status == ESP_GATT_OK) {
            s_ctx.links[idx].notify_enabled = true;
            s_ctx.links[idx].notify_reg_pending = false;
            ESP_LOGI(TAG, "CCCD write ok link[%d] bda=%s, notifications enabled", idx, bda_text);
            write_time_sync(&s_ctx.links[idx]);
        } else {
            ESP_LOGE(TAG, "CCCD write failed link[%d] bda=%s status=%d", idx, bda_text, param->write.status);
        }
        break;

    case ESP_GATTC_WRITE_CHAR_EVT:
        idx = find_link_by_conn_id(param->write.conn_id);
        if (idx >= 0) {
            format_bda(s_ctx.links[idx].peer_bda, bda_text, sizeof(bda_text));
            if (param->write.status == ESP_GATT_OK) {
                ESP_LOGI(TAG, "write char ok link[%d] bda=%s handle=%u", idx, bda_text, param->write.handle);
            } else {
                ESP_LOGW(TAG, "write char failed link[%d] bda=%s handle=%u status=%d",
                         idx, bda_text, param->write.handle, param->write.status);
            }
        }
        break;

    case ESP_GATTC_NOTIFY_EVT: {
        sensor_packet_t pkt = {0};
        char time_text[24] = {0};

        idx = find_link_by_conn_id(param->notify.conn_id);
        if (idx < 0) {
            break;
        }
        if (!data_parser_parse_sensor_payload(param->notify.value, param->notify.value_len, &pkt)) {
            ESP_LOGW(TAG, "invalid notify payload, link[%d] len=%u", idx, param->notify.value_len);
            break;
        }
        if (pkt.has_source_id && pkt.source_id[0] != '\0') {
            snprintf(s_ctx.links[idx].source_id, sizeof(s_ctx.links[idx].source_id), "%s", pkt.source_id);
        }

        format_ts24(pkt.ts_s, time_text, sizeof(time_text));
        if (pkt.has_zone_point_total || pkt.has_zone_point_abnormal || pkt.has_zone_risk_level) {
            ESP_LOGI(TAG,
                     "zone summary link[%d] src=%s zone=%s points=%u abnormal=%u inconsistent=%u consistency=%.2f top_point=%u temp_avg=%.2f temp_range=[%.2f,%.2f] temp_dev=%.2f hum_avg=%.2f hum_range=[%.2f,%.2f] hum_dev=%.2f risk=%u score=%.2f ts_s=%lu time=%s",
                     idx,
                     pkt.has_source_id ? pkt.source_id : "--",
                     pkt.has_zone_key ? pkt.zone_key : "--",
                     pkt.has_zone_point_total ? pkt.zone_point_total : 0U,
                     pkt.has_zone_point_abnormal ? pkt.zone_point_abnormal : 0U,
                     pkt.has_zone_inconsistent_point_count ? pkt.zone_inconsistent_point_count : 0U,
                     pkt.has_zone_consistency_score ? pkt.zone_consistency_score : 0.0f,
                     pkt.has_top_abnormal_point_id ? pkt.top_abnormal_point_id : 0U,
                     pkt.has_temperature ? pkt.temperature_c : 0.0f,
                     pkt.has_zone_temp_min ? pkt.zone_temp_min_c : 0.0f,
                     pkt.has_zone_temp_max ? pkt.zone_temp_max_c : 0.0f,
                     pkt.has_zone_temp_max_deviation ? pkt.zone_temp_max_deviation_c : 0.0f,
                     pkt.has_humidity ? pkt.humidity_rh : 0.0f,
                     pkt.has_zone_hum_min ? pkt.zone_hum_min_rh : 0.0f,
                     pkt.has_zone_hum_max ? pkt.zone_hum_max_rh : 0.0f,
                     pkt.has_zone_hum_max_deviation ? pkt.zone_hum_max_deviation_rh : 0.0f,
                     pkt.has_zone_risk_level ? pkt.zone_risk_level_raw : 0U,
                     pkt.has_zone_score ? pkt.zone_score : 0.0f,
                     (unsigned long)pkt.ts_s,
                     time_text);
        } else if (pkt.has_temperature && pkt.has_humidity) {
            ESP_LOGI(TAG, "notify link[%d] src=%s temp=%.2f hum=%.2f ts_s=%lu time=%s",
                     idx,
                     pkt.has_source_id ? pkt.source_id : "--",
                     pkt.temperature_c, pkt.humidity_rh,
                     (unsigned long)pkt.ts_s, time_text);
        } else {
            ESP_LOGI(TAG, "notify link[%d] src=%s temp=%s hum=%s batt=%s door=%s ts_s=%lu time=%s",
                     idx,
                     pkt.has_source_id ? pkt.source_id : "--",
                     pkt.has_temperature ? "Y" : "N",
                     pkt.has_humidity ? "Y" : "N",
                     pkt.has_battery_mv ? "Y" : "N",
                     pkt.has_door_state ? "Y" : "N",
                     (unsigned long)pkt.ts_s,
                     time_text);
        }
        if (s_ctx.sensor_cb) {
            s_ctx.sensor_cb(&pkt);
        }
        break;
    }

    case ESP_GATTC_DISCONNECT_EVT:
        s_ctx.opening = false;
        idx = find_link_by_conn_id(param->disconnect.conn_id);
        if (idx < 0) {
            idx = find_link_by_bda(param->disconnect.remote_bda);
        }
        if (idx >= 0) {
            format_bda(s_ctx.links[idx].peer_bda, bda_text, sizeof(bda_text));
            ESP_LOGW(TAG, "disconnect link[%d] bda=%s reason=0x%02X",
                     idx, bda_text, param->disconnect.reason);
            clear_link(idx);
        } else {
            format_bda(param->disconnect.remote_bda, bda_text, sizeof(bda_text));
            ESP_LOGW(TAG, "disconnect unknown link bda=%s reason=0x%02X",
                     bda_text, param->disconnect.reason);
        }
        schedule_reconnect();
        if (has_free_slot() && !s_ctx.opening) {
            start_scan();
        }
        break;

    case ESP_GATTC_CLOSE_EVT:
        s_ctx.opening = false;
        if (param->close.status != ESP_GATT_OK) {
            ESP_LOGW(TAG, "GATTC close status abnormal: %d", param->close.status);
        }
        break;

    default:
        break;
    }
}

static void configure_ble_security(void)
{
    esp_ble_auth_req_t auth_req = ESP_LE_AUTH_REQ_SC_MITM_BOND;
    esp_ble_io_cap_t iocap = ESP_IO_CAP_IN;
    uint8_t key_size = 16;
    uint8_t init_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    uint8_t rsp_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    uint32_t passkey = CFG_PEER_PASSKEY;

    esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth_req, sizeof(auth_req));
    esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, &iocap, sizeof(iocap));
    esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE, &key_size, sizeof(key_size));
    esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY, &init_key, sizeof(init_key));
    esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY, &rsp_key, sizeof(rsp_key));
    esp_ble_gap_set_security_param(ESP_BLE_SM_SET_STATIC_PASSKEY, &passkey, sizeof(passkey));
}

void ble_client_start(ble_sensor_data_cb_t on_sensor_data)
{
    if (s_ctx.inited) {
        return;
    }

    memset(s_ctx.links, 0, sizeof(s_ctx.links));
    s_ctx.sensor_cb = on_sensor_data;
    s_ctx.app_id = 0;

    ESP_ERROR_CHECK(esp_ble_gap_register_callback(gap_event_handler));
    ESP_ERROR_CHECK(esp_ble_gattc_register_callback(gattc_event_handler));
    ESP_ERROR_CHECK(esp_ble_gattc_app_register(s_ctx.app_id));
    ESP_ERROR_CHECK(esp_ble_gatt_set_local_mtu(CFG_LOCAL_MTU));

    configure_ble_security();
    s_ctx.inited = true;
    ESP_LOGI(TAG, "BLE client started, max_connections=%d", CFG_BLE_MAX_CONNECTIONS);
}

bool ble_client_request_retransmit(uint16_t seq)
{
    bool ok = false;
    int i = 0;

    for (i = 0; i < CFG_BLE_MAX_CONNECTIONS; ++i) {
        if (request_retransmit_on_link(&s_ctx.links[i], seq)) {
            ok = true;
        }
    }
    if (!ok) {
        ESP_LOGW(TAG, "skip retransmit request: no active retrans link, seq=%u", seq);
    }
    return ok;
}

bool ble_client_request_retransmit_for_source(const char *source_id, uint16_t seq)
{
    int i = 0;
    bool tried = false;
    bool ok = false;

    if (source_id && source_id[0] != '\0') {
        for (i = 0; i < CFG_BLE_MAX_CONNECTIONS; ++i) {
            ble_link_t *link = &s_ctx.links[i];
            if (!link->connected || !link->source_id[0]) {
                continue;
            }
            if (strcmp(link->source_id, source_id) == 0) {
                tried = true;
                if (request_retransmit_on_link(link, seq)) {
                    ok = true;
                }
            }
        }
        if (tried) {
            return ok;
        }
        ESP_LOGW(TAG, "retrans source not matched: source_id=%s, fallback broadcast", source_id);
    }
    return ble_client_request_retransmit(seq);
}
