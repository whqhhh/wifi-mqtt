#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "ble_client.h"
#include "wifi_uplink.h"

static const char *TAG = "APP_MAIN";

// 初始化 NVS：用于存储 BLE 绑定信息、Wi-Fi 配置等持久化数据
static void init_nvs(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    } else {
        ESP_ERROR_CHECK(ret);
    }
}

// 初始化 Bluedroid BLE 协议栈（仅启用 BLE，释放经典蓝牙内存）
static void init_bluetooth_stack(void)
{
    ESP_ERROR_CHECK(esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT));

    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bt_controller_init(&bt_cfg));
    ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_BLE));

    ESP_ERROR_CHECK(esp_bluedroid_init());
    ESP_ERROR_CHECK(esp_bluedroid_enable());
}

void app_main(void)
{
    ESP_LOGI(TAG, "系统启动：初始化 NVS");
    init_nvs();

    ESP_LOGI(TAG, "初始化蓝牙协议栈");
    init_bluetooth_stack();

    // 先启动网络上行链路，再启动 BLE 接收，确保第一条数据即可上报
    wifi_uplink_start();
    ble_client_start(wifi_uplink_publish_sensor);

    ESP_LOGI(TAG, "主流程初始化完成");
}
