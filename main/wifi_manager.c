#include "wifi_manager.h"

#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"

#include "app_config.h"

static const char *TAG = "WIFI_MANAGER";

#define WIFI_CONNECTED_BIT  BIT0
#define WIFI_FAIL_BIT       BIT1
#define TIME_READY_BIT      BIT2

static EventGroupHandle_t s_wifi_event_group = NULL;
static bool s_started = false;
static bool s_sntp_started = false;
static int s_retry = 0;

static void configure_timezone_beijing(void)
{
    setenv("TZ", "CST-8", 1);
    tzset();
}

static bool system_time_ready(void)
{
    time_t now = 0;
    struct tm tm_now = {0};

    time(&now);
    localtime_r(&now, &tm_now);
    return (tm_now.tm_year + 1900) >= 2024;
}

static void start_sntp_if_needed(void)
{
    if (s_sntp_started) {
        return;
    }
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
    s_sntp_started = true;
    ESP_LOGI(TAG, "sntp started");
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
        return;
    }

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_retry < CFG_WIFI_MAX_RETRY) {
            s_retry++;
            ESP_LOGW(TAG, "wifi disconnected, retry (%d/%d)", s_retry, CFG_WIFI_MAX_RETRY);
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT | TIME_READY_BIT);
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        s_retry = 0;
        xEventGroupClearBits(s_wifi_event_group, WIFI_FAIL_BIT);
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        start_sntp_if_needed();
        ESP_LOGI(TAG, "wifi connected, ip: " IPSTR, IP2STR(&event->ip_info.ip));
    }
}

void wifi_manager_start(void)
{
    if (s_started) {
        return;
    }

    configure_timezone_beijing();

    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(ret);
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(ret);
    }

    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    wifi_config_t wifi_config = {0};
    strncpy((char *)wifi_config.sta.ssid, CFG_WIFI_SSID, sizeof(wifi_config.sta.ssid) - 1);
    strncpy((char *)wifi_config.sta.password, CFG_WIFI_PASSWORD, sizeof(wifi_config.sta.password) - 1);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));

    s_wifi_event_group = xEventGroupCreate();
    if (!s_wifi_event_group) {
        ESP_LOGE(TAG, "create wifi event group failed");
        return;
    }

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_start());
    s_started = true;
    ESP_LOGI(TAG, "wifi sta started, ssid=%s", CFG_WIFI_SSID);
}

bool wifi_manager_wait_connected(uint32_t timeout_ms)
{
    if (!s_wifi_event_group) {
        return false;
    }

    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE,
        pdFALSE,
        pdMS_TO_TICKS(timeout_ms)
    );

    if (bits & WIFI_CONNECTED_BIT) {
        return true;
    }
    return false;
}

bool wifi_manager_is_connected(void)
{
    if (!s_wifi_event_group) {
        return false;
    }
    EventBits_t bits = xEventGroupGetBits(s_wifi_event_group);
    return (bits & WIFI_CONNECTED_BIT) != 0;
}

bool wifi_manager_wait_time_ready(uint32_t timeout_ms)
{
    uint32_t waited_ms = 0;

    if (!s_wifi_event_group) {
        return false;
    }
    if (!wifi_manager_is_connected()) {
        return false;
    }
    if (system_time_ready()) {
        xEventGroupSetBits(s_wifi_event_group, TIME_READY_BIT);
        return true;
    }

    while (waited_ms < timeout_ms) {
        if (system_time_ready()) {
            xEventGroupSetBits(s_wifi_event_group, TIME_READY_BIT);
            ESP_LOGI(TAG, "ntp time synced");
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
        waited_ms += 500;
    }
    ESP_LOGW(TAG, "ntp sync timeout");
    return false;
}

bool wifi_manager_get_unix_time_ms(uint64_t *out_unix_ms)
{
    struct timeval tv = {0};

    if (!out_unix_ms || !system_time_ready()) {
        return false;
    }
    gettimeofday(&tv, NULL);
    *out_unix_ms = ((uint64_t)tv.tv_sec * 1000ULL) + ((uint64_t)tv.tv_usec / 1000ULL);
    xEventGroupSetBits(s_wifi_event_group, TIME_READY_BIT);
    return true;
}
