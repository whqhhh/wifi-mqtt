#include "uplink_backlog.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "app_config.h"

#define UPLINK_BACKLOG_MAGIC   0x55424B31UL
#define UPLINK_BACKLOG_VERSION 3U
#define NVS_NS_BACKLOG         "uplink_buf"
#define NVS_KEY_HEAD           "q_h"
#define NVS_KEY_TAIL           "q_t"
#define NVS_KEY_COUNT          "q_c"

#if CFG_UPLINK_BACKLOG_CAPACITY < 2
#error "CFG_UPLINK_BACKLOG_CAPACITY must be at least 2"
#endif

#if CFG_UPLINK_BACKLOG_CAPACITY > 999
#error "CFG_UPLINK_BACKLOG_CAPACITY must be <= 999"
#endif

static const char *TAG = "UPLINK_BACKLOG";

typedef struct {
    bool inited;
    nvs_handle_t nvs;
    uint16_t head;
    uint16_t tail;
    uint16_t count;
    bool using_dedicated_partition;
} backlog_ctx_t;

static backlog_ctx_t s_ctx = {0};

static void make_slot_key(uint16_t idx, char *out, size_t out_len)
{
    if (!out || out_len == 0) {
        return;
    }
    (void)snprintf(out, out_len, "q%03u", (unsigned)idx);
}

static const char *resolve_record_source(const uplink_backlog_record_t *record)
{
    if (record && record->packet.has_source_id && record->packet.source_id[0] != '\0') {
        return record->packet.source_id;
    }
    return "__legacy__";
}

static const char *normalize_source_id(const char *source_id)
{
    if (!source_id || source_id[0] == '\0') {
        return "__legacy__";
    }
    return source_id;
}

static bool save_meta(void)
{
    esp_err_t err = ESP_OK;

    err = nvs_set_u16(s_ctx.nvs, NVS_KEY_HEAD, s_ctx.head);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save head failed: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_set_u16(s_ctx.nvs, NVS_KEY_TAIL, s_ctx.tail);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save tail failed: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_set_u16(s_ctx.nvs, NVS_KEY_COUNT, s_ctx.count);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save count failed: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_commit(s_ctx.nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "commit failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static bool normalize_meta(void)
{
    if (s_ctx.head >= CFG_UPLINK_BACKLOG_CAPACITY ||
        s_ctx.tail >= CFG_UPLINK_BACKLOG_CAPACITY ||
        s_ctx.count > CFG_UPLINK_BACKLOG_CAPACITY) {
        ESP_LOGW(TAG, "meta invalid, reset backlog");
        s_ctx.head = 0;
        s_ctx.tail = 0;
        s_ctx.count = 0;
        return save_meta();
    }
    return true;
}

static void advance_head(void)
{
    s_ctx.head = (uint16_t)((s_ctx.head + 1U) % CFG_UPLINK_BACKLOG_CAPACITY);
}

static void advance_tail(void)
{
    s_ctx.tail = (uint16_t)((s_ctx.tail + 1U) % CFG_UPLINK_BACKLOG_CAPACITY);
}

static bool reset_namespace_storage(const char *reason)
{
    esp_err_t err = ESP_OK;

    err = nvs_erase_all(s_ctx.nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "erase namespace failed: reason=%s err=%s",
                 reason ? reason : "--",
                 esp_err_to_name(err));
        return false;
    }
    err = nvs_commit(s_ctx.nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "commit after erase namespace failed: reason=%s err=%s",
                 reason ? reason : "--",
                 esp_err_to_name(err));
        return false;
    }

    s_ctx.head = 0;
    s_ctx.tail = 0;
    s_ctx.count = 0;
    if (!save_meta()) {
        return false;
    }

    ESP_LOGW(TAG, "backlog storage reset: reason=%s", reason ? reason : "--");
    return true;
}

static bool open_backlog_nvs_handle(void)
{
    esp_err_t err = ESP_OK;

    s_ctx.using_dedicated_partition = false;

    // Preferred path: dedicated partition for backlog persistence.
    err = nvs_flash_init_partition(CFG_UPLINK_BACKLOG_NVS_PARTITION);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        esp_err_t erase_err = ESP_OK;
        ESP_LOGW(TAG, "backlog partition init needs erase: part=%s err=%s",
                 CFG_UPLINK_BACKLOG_NVS_PARTITION,
                 esp_err_to_name(err));
        erase_err = nvs_flash_erase_partition(CFG_UPLINK_BACKLOG_NVS_PARTITION);
        if (erase_err != ESP_OK) {
            ESP_LOGW(TAG, "erase dedicated backlog partition failed: part=%s err=%s",
                     CFG_UPLINK_BACKLOG_NVS_PARTITION,
                     esp_err_to_name(erase_err));
        }
        err = nvs_flash_init_partition(CFG_UPLINK_BACKLOG_NVS_PARTITION);
    }
    if (err == ESP_OK) {
        err = nvs_open_from_partition(CFG_UPLINK_BACKLOG_NVS_PARTITION,
                                      NVS_NS_BACKLOG,
                                      NVS_READWRITE,
                                      &s_ctx.nvs);
        if (err == ESP_OK) {
            s_ctx.using_dedicated_partition = true;
            ESP_LOGI(TAG, "use dedicated nvs partition: %s", CFG_UPLINK_BACKLOG_NVS_PARTITION);
            return true;
        }
        ESP_LOGW(TAG, "open dedicated backlog nvs failed: part=%s err=%s, fallback default nvs",
                 CFG_UPLINK_BACKLOG_NVS_PARTITION,
                 esp_err_to_name(err));
    } else {
        ESP_LOGW(TAG, "init dedicated backlog nvs failed: part=%s err=%s, fallback default nvs",
                 CFG_UPLINK_BACKLOG_NVS_PARTITION,
                 esp_err_to_name(err));
    }

    // Compatibility fallback: open namespace from default nvs partition.
    err = nvs_open(NVS_NS_BACKLOG, NVS_READWRITE, &s_ctx.nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open(default) failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static bool drop_head_slot(void)
{
    char key[8] = {0};
    esp_err_t err = ESP_OK;

    if (s_ctx.count == 0) {
        return true;
    }

    make_slot_key(s_ctx.head, key, sizeof(key));
    err = nvs_erase_key(s_ctx.nvs, key);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "erase head slot failed: key=%s err=%s", key, esp_err_to_name(err));
        return false;
    }

    advance_head();
    s_ctx.count--;
    return save_meta();
}

bool uplink_backlog_init(void)
{
    if (s_ctx.inited) {
        return true;
    }

    if (!open_backlog_nvs_handle()) {
        return false;
    }

    s_ctx.head = 0;
    s_ctx.tail = 0;
    s_ctx.count = 0;
    (void)nvs_get_u16(s_ctx.nvs, NVS_KEY_HEAD, &s_ctx.head);
    (void)nvs_get_u16(s_ctx.nvs, NVS_KEY_TAIL, &s_ctx.tail);
    (void)nvs_get_u16(s_ctx.nvs, NVS_KEY_COUNT, &s_ctx.count);
    if (!normalize_meta()) {
        return false;
    }

    s_ctx.inited = true;
    ESP_LOGI(TAG, "backlog ready: head=%u tail=%u count=%u cap=%u",
             (unsigned)s_ctx.head,
             (unsigned)s_ctx.tail,
             (unsigned)s_ctx.count,
             (unsigned)CFG_UPLINK_BACKLOG_CAPACITY);
    return true;
}

bool uplink_backlog_push(const uplink_backlog_record_t *record)
{
    char key[8] = {0};
    uplink_backlog_record_t wrapped = {0};
    esp_err_t err = ESP_OK;
    uint16_t retry_guard = 0;

    if (!record || !s_ctx.inited) {
        return false;
    }

    if (s_ctx.count >= CFG_UPLINK_BACKLOG_CAPACITY) {
        ESP_LOGW(TAG, "backlog full, drop oldest");
        if (!drop_head_slot()) {
            return false;
        }
    }

    wrapped = *record;
    wrapped.magic = UPLINK_BACKLOG_MAGIC;
    wrapped.version = UPLINK_BACKLOG_VERSION;
    wrapped.reserved = 0;
    memset(wrapped.reserved_bytes, 0, sizeof(wrapped.reserved_bytes));

    make_slot_key(s_ctx.tail, key, sizeof(key));
    for (retry_guard = 0; retry_guard <= CFG_UPLINK_BACKLOG_CAPACITY; ++retry_guard) {
        err = nvs_set_blob(s_ctx.nvs, key, &wrapped, sizeof(wrapped));
        if (err == ESP_OK) {
            break;
        }
        if (err != ESP_ERR_NVS_NOT_ENOUGH_SPACE || s_ctx.count == 0) {
            ESP_LOGE(TAG, "set blob failed: key=%s err=%s", key, esp_err_to_name(err));
            return false;
        }

        ESP_LOGW(TAG, "nvs full, drop oldest and retry: key=%s count=%u",
                 key, (unsigned)s_ctx.count);
        if (!drop_head_slot()) {
            return false;
        }
    }

    if (err != ESP_OK) {
        if (err != ESP_ERR_NVS_NOT_ENOUGH_SPACE) {
            ESP_LOGE(TAG, "set blob retry exhausted: key=%s err=%s", key, esp_err_to_name(err));
            return false;
        }

        // Emergency path: namespace may be fragmented or polluted by stale entries.
        // Reset this namespace and keep the newest sample only to recover pipeline.
        ESP_LOGE(TAG, "set blob retry exhausted due to NVS full: key=%s, try reset", key);
        if (!reset_namespace_storage("set_blob_retry_exhausted")) {
            return false;
        }
        make_slot_key(s_ctx.tail, key, sizeof(key));
        err = nvs_set_blob(s_ctx.nvs, key, &wrapped, sizeof(wrapped));
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "set blob failed after reset: key=%s err=%s", key, esp_err_to_name(err));
            return false;
        }
    }

    advance_tail();
    s_ctx.count++;
    return save_meta();
}

bool uplink_backlog_peek(uplink_backlog_record_t *out)
{
    char key[8] = {0};
    size_t len = 0;
    esp_err_t err = ESP_OK;

    if (!out || !s_ctx.inited) {
        return false;
    }

    while (s_ctx.count > 0) {
        make_slot_key(s_ctx.head, key, sizeof(key));
        len = sizeof(*out);
        err = nvs_get_blob(s_ctx.nvs, key, out, &len);
        if (err == ESP_ERR_NVS_NOT_FOUND || len != sizeof(*out)) {
            ESP_LOGW(TAG, "invalid slot (missing/size), drop: key=%s len=%u", key, (unsigned)len);
            if (!drop_head_slot()) {
                return false;
            }
            continue;
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "get blob failed: key=%s err=%s", key, esp_err_to_name(err));
            return false;
        }
        if (out->magic != UPLINK_BACKLOG_MAGIC || out->version != UPLINK_BACKLOG_VERSION) {
            ESP_LOGW(TAG, "invalid slot (magic/version), drop: key=%s", key);
            if (!drop_head_slot()) {
                return false;
            }
            continue;
        }
        return true;
    }

    return false;
}

bool uplink_backlog_pop(void)
{
    return drop_head_slot();
}

uint16_t uplink_backlog_size(void)
{
    if (!s_ctx.inited) {
        return 0;
    }
    return s_ctx.count;
}

bool uplink_backlog_count_for_source(const char *source_id, uint16_t *out_count, uint16_t *out_total)
{
    uint16_t i = 0;
    uint16_t source_count = 0;
    uint16_t valid_total = 0;
    const char *target = normalize_source_id(source_id);

    if (!s_ctx.inited) {
        return false;
    }

    for (i = 0; i < s_ctx.count; ++i) {
        uint16_t idx = (uint16_t)((s_ctx.head + i) % CFG_UPLINK_BACKLOG_CAPACITY);
        char key[8] = {0};
        uplink_backlog_record_t rec = {0};
        size_t len = sizeof(rec);
        esp_err_t err = ESP_OK;

        make_slot_key(idx, key, sizeof(key));
        err = nvs_get_blob(s_ctx.nvs, key, &rec, &len);
        if (err != ESP_OK || len != sizeof(rec)) {
            continue;
        }
        if (rec.magic != UPLINK_BACKLOG_MAGIC || rec.version != UPLINK_BACKLOG_VERSION) {
            continue;
        }

        valid_total++;
        if (strcmp(resolve_record_source(&rec), target) == 0) {
            source_count++;
        }
    }

    if (out_count) {
        *out_count = source_count;
    }
    if (out_total) {
        *out_total = valid_total;
    }
    return true;
}
