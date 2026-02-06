#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"

#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
// 核心：包含ESP错误码定义头文件
#include "esp_err.h"

#include "inttypes.h"

#include "lwip/err.h"
#include "lwip/sys.h"
#include "lwip/netif.h"
#include "lwip/sockets.h"

#include "mqtt_client.h"
#include "cJSON.h"

#include "driver/gpio.h"
#include "esp_rom_sys.h" 

// 配置参数

//WIFI-----------------------------------------------------
#define CONFIG_WIFI_SSID "新新东方的iPhone"
#define CONFIG_WIFI_PASSWORD "yangshiyu"
#define CONFIG_MAX_RETRY 5
// WiFi事件标志位
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

static const char *TAG_WIFI = "WIFI";

static EventGroupHandle_t wifi_event_group;
//MQTT-----------------------------------------------------

#define CONFIG_MQTT_BROKER "mqtt://mqtts.heclouds.com"
#define CONFIG_MQTT_PORT 1883
#define CONFIG_MQTT_CLIENT_ID "esp32"
#define CONFIG_MQTT_USER_ID "6N2A1JfWRG"
#define CONFIG_MQTT_PASSWORD "version=2018-10-31&res=products%2F6N2A1JfWRG%2Fdevices%2Fesp32&et=1770000000&method=md5&sign=77BfH1C%2FtZm%2BFwUB5%2FsJAw%3D%3D"
#define CONFIG_UPLOAD_INTERVAL 2000 // 数据上报间隔(ms)
#define CONFIG_QUEUE_LENGTH 10      // 消息队列长度

// MQTT主题定义
#define ONENET_TOPIC_PROP_POST "$sys/" CONFIG_MQTT_USER_ID "/" CONFIG_MQTT_CLIENT_ID "/thing/property/post"
#define ONENET_TOPIC_PROP_SET "$sys/" CONFIG_MQTT_USER_ID "/" CONFIG_MQTT_CLIENT_ID "/thing/property/set"
#define ONENET_TOPIC_PROP_POST_REPLY "$sys/" CONFIG_MQTT_USER_ID "/" CONFIG_MQTT_CLIENT_ID "/thing/property/post/reply"
#define ONENET_TOPIC_PROP_SET_REPLY "$sys/" CONFIG_MQTT_USER_ID "/" CONFIG_MQTT_CLIENT_ID "/thing/property/set_reply"
#define ONENET_TOPIC_PROP_FORMAT "{\"id\":\"%" PRIu32 "\", \"version\":\"1.0\", \"params\":%s}"

static const char *TAG_MQTT = "MQTT";
static const char *TAG_UPLOAD = "DataUpload";
static const char *TAG_RECEIVE = "DataReceive";


static esp_mqtt_client_handle_t mqtt_client = NULL;
static QueueHandle_t mqtt_msg_queue; // 用于传递接收到的MQTT消息

// 定义日志标签
#define TAG "DHT11"
// 定义DHT11连接的GPIO引脚（可根据你的接线修改）
#define DHT11_GPIO_PIN GPIO_NUM_18  
// 温湿度数据队列相关定义
#define DHT11_QUEUE_LENGTH 5        // 温湿度数据队列长度
static QueueHandle_t dht11_data_queue; // DHT11温湿度数据队列 

// 温湿度数据结构体（用于队列传输）
typedef struct {
    float temperature;
    float humidity;
    bool valid; // 数据是否有效
} DHT11Data;

// 设备状态数据结构
typedef struct
{
    int temperature;
    int humidity;
    bool lock;
} DeviceData;

// 初始化设备数据
static DeviceData device_data =
{
    .temperature = 0,
    .humidity = 0,
    .lock = true
};

// 复位DHT11总线
static void dht11_reset(void)
{
    // 设置引脚为输出模式
    gpio_set_direction(DHT11_GPIO_PIN, GPIO_MODE_OUTPUT);
    // 拉低总线至少18ms（起始信号）
    gpio_set_level(DHT11_GPIO_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    // 拉高总线20-40us
    gpio_set_level(DHT11_GPIO_PIN, 1);
    esp_rom_delay_us(30);
}

// 等待DHT11响应
static bool dht11_wait_response(void)
{
    uint32_t timeout = 0;
    // 设置引脚为输入模式，等待DHT11拉低总线
    gpio_set_direction(DHT11_GPIO_PIN, GPIO_MODE_INPUT);
    // 等待DHT11响应（拉低总线）
    while (gpio_get_level(DHT11_GPIO_PIN) == 1)
    {
        esp_rom_delay_us(1);
        timeout++;
        if (timeout > 100)
        {
            ESP_LOGE(TAG, "DHT11响应超时");
            return false;
        }
    }

    // 等待DHT11拉低结束（约80us）
    timeout = 0;
    while (gpio_get_level(DHT11_GPIO_PIN) == 0)
    {
        esp_rom_delay_us(1);
        timeout++;
        if (timeout > 100)
        {
            ESP_LOGE(TAG, "DHT11低电平超时");
            return false;
        }
    }

    // 等待DHT11拉高结束（约80us）
    timeout = 0;
    while (gpio_get_level(DHT11_GPIO_PIN) == 1)
    {
        esp_rom_delay_us(1);
        timeout++;
        if (timeout > 100)
        {
            ESP_LOGE(TAG, "DHT11高电平超时");
            return false;
        }
    }

    return true;
}

// 读取一个字节数据
static uint8_t dht11_read_byte(void)
{
    uint8_t byte = 0;
    // 逐位读取8位数据
    for (int i = 0; i < 8; i++)
    {
        uint32_t timeout = 0;
        // 等待低电平结束（每位数据起始是50us低电平）
        while (gpio_get_level(DHT11_GPIO_PIN) == 0)
        {
            esp_rom_delay_us(1);
            timeout++;
            if (timeout > 60) break;
        }

        // 记录高电平持续时间（0约26-28us，1约70us）
        esp_rom_delay_us(40); // 等待40us后检测电平
        if (gpio_get_level(DHT11_GPIO_PIN) == 1)
        {
            byte |= (1 << (7 - i)); // 高位在前
        }

        // 等待高电平结束
        timeout = 0;
        while (gpio_get_level(DHT11_GPIO_PIN) == 1)
        {
            esp_rom_delay_us(1);
            timeout++;
            if (timeout > 80) break;
        }
    }
    return byte;
}

// 读取温湿度数据
static bool dht11_read_data(float *temperature, float *humidity)
{
    uint8_t data[5] = {0}; // 存储：湿度整数、湿度小数、温度整数、温度小数、校验和

    // 发送复位信号
    dht11_reset();

    // 等待响应
    if (!dht11_wait_response())
    {
        return false;
    }

    // 读取5字节数据
    for (int i = 0; i < 5; i++)
    {
        data[i] = dht11_read_byte();
    }

    // 校验数据（前4字节之和等于第5字节）
    if ((data[0] + data[1] + data[2] + data[3]) != data[4])
    {
        ESP_LOGE(TAG, "数据校验失败！");
        return false;
    }

    // 解析数据（DHT11小数部分通常为0）
    *humidity = (float)data[0] + (float)data[1] / 10;
    *temperature = (float)data[2] + (float)data[3] / 10;

    return true;
}

// 初始化DHT11
static void dht11_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << DHT11_GPIO_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, // 启用上拉电阻
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&io_conf);
    // 初始拉高总线
    gpio_set_level(DHT11_GPIO_PIN, 1);

        // 创建DHT11数据队列
    dht11_data_queue = xQueueCreate(DHT11_QUEUE_LENGTH, sizeof(DHT11Data));
    if (dht11_data_queue == NULL) {
        ESP_LOGE(TAG, "创建DHT11数据队列失败");
    }

    ESP_LOGI(TAG, "DHT11初始化完成");
}

// DHT11数据读取任务（独立任务，读取数据后放入队列）
static void dht11_read_task(void *pvParameters)
{
    DHT11Data dht_data;
    float temp = 0.0f, humi = 0.0f;

    ESP_LOGI(TAG, "DHT11读取任务启动");

    while (1)
    {
        // 初始化数据结构体
        dht_data.valid = false;
        dht_data.temperature = 0.0f;
        dht_data.humidity = 0.0f;

        // 读取温湿度数据
        if (dht11_read_data(&temp, &humi))
        {
            dht_data.temperature = temp;
            dht_data.humidity = humi;
            dht_data.valid = true;
            ESP_LOGI(TAG, "读取到温湿度: %.1f°C, %.1f%%", temp, humi);

            // 将数据放入队列（非阻塞方式，队列满则丢弃旧数据）
            if (xQueueSendToBack(dht11_data_queue, &dht_data, 0) != pdPASS) {
                ESP_LOGW(TAG, "DHT11数据队列已满，丢弃本次数据");
            }
        }
        else
        {
            ESP_LOGW(TAG, "读取DHT11数据失败");
            // 放入无效数据，便于上报任务处理
            xQueueSendToBack(dht11_data_queue, &dht_data, 0);
        }

        // DHT11采样周期至少1秒，这里设置2秒读取一次
        vTaskDelay(pdMS_TO_TICKS(2000));
    }

    // 任务退出（实际不会执行到）
    vTaskDelete(NULL);
}

// ---------------------------- WiFi相关函数 ----------------------------

static void wifi_event_handler(void *arg, esp_event_base_t event_base,int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START)
    {
        esp_wifi_connect();
    }
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED)
    {
        static int s_retry_num = 0;
        if (s_retry_num < CONFIG_MAX_RETRY)
        {
            esp_wifi_connect();
            s_retry_num++;
            ESP_LOGI(TAG_WIFI, "重试连接WiFi...(%d/%d)", s_retry_num, CONFIG_MAX_RETRY);
        }
        else
        {
            xEventGroupSetBits(wifi_event_group, WIFI_FAIL_BIT);
            ESP_LOGE(TAG_WIFI, "WiFi连接失败");
        }
    }
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP)
    {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG_WIFI, "获取IP地址:" IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

esp_err_t wifi_init(void)
{
    // 初始化NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG_WIFI, "初始化WiFi...");

    // 创建事件组
    wifi_event_group = xEventGroupCreate();

    // 初始化网络接口
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    // 初始化WiFi
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    // 注册事件处理函数
    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,
                                                        IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        &instance_got_ip));

    // 配置WiFi
    wifi_config_t wifi_config = {
        .sta = {
            .ssid = CONFIG_WIFI_SSID,
            .password = CONFIG_WIFI_PASSWORD,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {
                .capable = true,
                .required = false},
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG_WIFI, "WiFi初始化完成,正在连接...");

    // 等待连接结果
    EventBits_t bits = xEventGroupWaitBits(wifi_event_group,
                                           WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                           pdFALSE,
                                           pdFALSE,
                                           portMAX_DELAY);

    if (bits & WIFI_CONNECTED_BIT)
    {
        ESP_LOGI(TAG_WIFI, "已连接到WiFi: %s", CONFIG_WIFI_SSID);
        return ESP_OK;
    }
    else if (bits & WIFI_FAIL_BIT)
    {
        ESP_LOGE(TAG_WIFI, "连接WiFi失败: %s", CONFIG_WIFI_SSID);
        return ESP_FAIL;
    }
    else
    {
        ESP_LOGE(TAG_WIFI, "WiFi连接过程中发生意外事件");
        return ESP_FAIL;
    }
}

// ---------------------------- MQTT相关函数 ----------------------------
// MQTT消息结构
typedef struct
{
    char *topic;
    char *data;
    int data_len;
} MQTTMessage;

// MQTT事件处理函数
static void mqtt_event_handler(void *handler_args, esp_event_base_t base,int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch (event_id)
    {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG_MQTT, "MQTT连接成功");
        // 订阅必要的主题
        int set_topic_id = esp_mqtt_client_subscribe(mqtt_client, ONENET_TOPIC_PROP_SET, 1);
        int reply_topic_id = esp_mqtt_client_subscribe(mqtt_client, ONENET_TOPIC_PROP_POST_REPLY, 1);
        ESP_LOGI(TAG_MQTT, "订阅PROP_SET主题,msg_id: %d;订阅POST_REPLY主题,msg_id: %d", set_topic_id, reply_topic_id);

        break;
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGI(TAG_MQTT, "MQTT断开连接");
        break;

    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG_MQTT, "订阅成功, msg_id=%d", event->msg_id);
        break;

    case MQTT_EVENT_UNSUBSCRIBED:
        ESP_LOGI(TAG_MQTT, "取消订阅成功, msg_id=%d", event->msg_id);
        break;

    case MQTT_EVENT_PUBLISHED:
        ESP_LOGI(TAG_MQTT, "发布成功, msg_id=%d", event->msg_id);
        break;

    case MQTT_EVENT_DATA:
        // 收到数据,将消息放入队列,由专门的任务处理
        // 核心修改：按event->topic_len精确处理topic,避免strdup导致的越界
        if (mqtt_msg_queue)
        {
            MQTTMessage msg = {0}; // 初始化结构体,避免野指针

            // 1. 处理topic：按实际长度分配内存,手动加'<'/>'
            msg.topic = malloc(event->topic_len + 1); // +1 预留终止符位置
            if (!msg.topic)
            {
                ESP_LOGE(TAG_MQTT, "topic内存分配失败");
                break;
            }
            memcpy(msg.topic, event->topic, event->topic_len); // 精确复制topic内容
            msg.topic[event->topic_len] = '\0';                // 手动添加终止符,确保字符串完整

            // 2. 处理data：按实际长度分配,手动加'<'/>'(便于打印)
            msg.data_len = event->data_len;
            msg.data = malloc(msg.data_len + 1);
            if (!msg.data)
            {
                ESP_LOGE(TAG_MQTT, "data内存分配失败");
                free(msg.topic); // 释放已分配的topic内存,避免泄漏
                break;
            }
            memcpy(msg.data, event->data, msg.data_len);
            msg.data[msg.data_len] = '\0';

            // 3. 发送到消息队列
            if (xQueueSend(mqtt_msg_queue, &msg, 0) != pdPASS)
            {
                ESP_LOGE(TAG_MQTT, "消息队列已满,丢弃消息(topic: %s)", msg.topic);
                free(msg.topic);
                free(msg.data);
            }
            else
            {
                ESP_LOGI(TAG_MQTT, "消息放入队列成功 - topic: %s, data_len: %d", msg.topic, msg.data_len);
            }
        }
        break;

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG_MQTT, "MQTT错误发生");
        break;
    }
}
// MQTT初始化函数
static esp_err_t mqtt_init(void)
{
    // 创建消息队列
    mqtt_msg_queue = xQueueCreate(CONFIG_QUEUE_LENGTH, sizeof(MQTTMessage));
    if (!mqtt_msg_queue)
    {
        ESP_LOGE(TAG_MQTT, "创建消息队列失败");
        return ESP_FAIL;
    }

    // 配置MQTT客户端
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = CONFIG_MQTT_BROKER,
        .broker.address.port = CONFIG_MQTT_PORT,
        .credentials.client_id = CONFIG_MQTT_CLIENT_ID,
        .credentials.username = CONFIG_MQTT_USER_ID,
        .credentials.authentication.password = CONFIG_MQTT_PASSWORD,
    };

    // 初始化MQTT客户端
    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!mqtt_client)
    {
        ESP_LOGE(TAG_MQTT, "MQTT客户端初始化失败");
        vQueueDelete(mqtt_msg_queue);
        mqtt_msg_queue = NULL;
        return ESP_FAIL;
    }

    // 注册事件处理函数
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);

    // 启动MQTT客户端
    esp_err_t ret = esp_mqtt_client_start(mqtt_client);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG_MQTT, "启动MQTT客户端失败: %d", ret);
        esp_mqtt_client_destroy(mqtt_client);
        mqtt_client = NULL;
        vQueueDelete(mqtt_msg_queue);
        mqtt_msg_queue = NULL;
        return ret;
    }
    return ESP_OK;
}
// 属性设置处理函数
static void handle_property_set(const char *data)
{
    cJSON *root = cJSON_Parse(data);
    if (!root)
    {
        ESP_LOGE(TAG_RECEIVE, "解析JSON失败: %s", cJSON_GetErrorPtr());
        return;
    }

    // -------------------------- 新增：提取指令ID --------------------------
    char *request_id = NULL;
    cJSON *id_item = cJSON_GetObjectItem(root, "id");
    if (id_item)
    {
        if (cJSON_IsNumber(id_item))
        {
            // 若 id 是数字,转为字符串(如 155 → "155")
            request_id = malloc(32); // 足够存储数字的内存
            if (request_id)
            {
                snprintf(request_id, 32, "%d", id_item->valueint); // 适配整数ID
            }
        }
        else if (cJSON_IsString(id_item))
        {
            // 若 id 是字符串,直接复制
            request_id = strdup(id_item->valuestring);
        }
    }

    // 检查 id 是否提取成功
    if (!request_id)
    {
        ESP_LOGE(TAG_RECEIVE, "未提取到指令ID,无法发送反馈");
        cJSON_Delete(root);
        return;
    }
    ESP_LOGI(TAG_RECEIVE, "提取到指令ID: %s", request_id); // 日志验证

    cJSON *params = cJSON_GetObjectItem(root, "params");
    // 1. 检查params是否存在且为对象
    if (!params)
    {
        ESP_LOGE(TAG_RECEIVE, "JSON中无\"params\"字段");
    }
    else if (!cJSON_IsObject(params))
    {
        ESP_LOGE(TAG_RECEIVE, "\"params\"不是对象类型(实际类型: %d)", params->type);
    }
    else
    {
        ESP_LOGI(TAG_RECEIVE, "成功获取params对象,开始解析内部字段");

        // 2. 处理温度(temp)
        cJSON *temp = cJSON_GetObjectItem(params, "temp");
        if (!temp)
        {
            ESP_LOGW(TAG_RECEIVE, "params中无\"temp\"字段");
        }
        else if (!cJSON_IsObject(temp))
        {
            ESP_LOGW(TAG_RECEIVE, "\"temp\"不是对象类型(实际类型: %d)", temp->type);
        }
        else
        {
            cJSON *value = cJSON_GetObjectItem(temp, "value");
            if (!value)
            {
                ESP_LOGW(TAG_RECEIVE, "temp中无\"value\"字段");
            }
            else if (!cJSON_IsNumber(value))
            {
                ESP_LOGW(TAG_RECEIVE, "temp.value不是数字类型(实际类型: %d)", value->type);
            }
            else
            {
                device_data.temperature = value->valueint;
                ESP_LOGI(TAG_RECEIVE, "更新温度: %d", device_data.temperature);
            }
        }

        // 3. 处理湿度(huml)
        cJSON *huml = cJSON_GetObjectItem(params, "huml");
        if (!huml)
        {
            ESP_LOGW(TAG_RECEIVE, "params中无\"huml\"字段");
        }
        else if (!cJSON_IsObject(huml))
        {
            ESP_LOGW(TAG_RECEIVE, "\"huml\"不是对象类型(实际类型: %d)", huml->type);
        }
        else
        {
            cJSON *value = cJSON_GetObjectItem(huml, "value");
            if (!value)
            {
                ESP_LOGW(TAG_RECEIVE, "huml中无\"value\"字段");
            }
            else if (!cJSON_IsNumber(value))
            {
                ESP_LOGW(TAG_RECEIVE, "huml.value不是数字类型(实际类型: %d)", value->type);
            }
            else
            {
                device_data.humidity = value->valueint;
                ESP_LOGI(TAG_RECEIVE, "更新湿度: %d", device_data.humidity);
            }
        }

        cJSON *lock = cJSON_GetObjectItem(params, "lock");
        if (!lock)
        {
            ESP_LOGW(TAG_RECEIVE, "params中无\"lock\"字段");
        }
        else if (cJSON_IsBool(lock))
        {                                          // 直接判断是否为布尔类型
            device_data.lock = cJSON_IsTrue(lock); // 直接获取布尔值
            ESP_LOGI(TAG_RECEIVE, "更新开关状态: %s(直接布尔值)", device_data.lock ? "开启" : "关闭");
        }
        else if (cJSON_IsObject(lock))
        { // 兼容原对象格式(防止平台后续改回)
            cJSON *value = cJSON_GetObjectItem(lock, "value");
            if (cJSON_IsBool(value))
            {
                device_data.lock = cJSON_IsTrue(value);
                ESP_LOGI(TAG_RECEIVE, "更新开关状态: %s(对象嵌套value)", device_data.lock ? "开启" : "关闭");
            }
            else
            {
                ESP_LOGW(TAG_RECEIVE, "lock.value不是布尔类型(实际类型: %d)", value ? value->type : -1);
            }
        }
        else
        {
            ESP_LOGW(TAG_RECEIVE, "\"lock\"不是布尔或对象类型(实际类型: %d)", lock->type);
            // 额外兼容：若平台用数字1/0表示开关,可添加判断
            if (cJSON_IsNumber(lock))
            {
                device_data.lock = (lock->valueint == 1); // 1=开启,0=关闭
                ESP_LOGI(TAG_RECEIVE, "更新开关状态: %s(数字类型兼容)", device_data.lock ? "开启" : "关闭");
            }
        }
    }

    // 发送反馈到OneNet
    char reply_json[256];
    snprintf(reply_json, sizeof(reply_json),
             "{\"id\":\"%s\", \"code\":0, \"msg\":\"success\", \"data\":{}}",
             request_id);
    ESP_LOGI(TAG_RECEIVE, "构建反馈内容: %s", reply_json);

    int ret = esp_mqtt_client_publish(mqtt_client,ONENET_TOPIC_PROP_SET_REPLY,reply_json,0,1,0);
    if (ret == -1)
    {
        ESP_LOGE(TAG_RECEIVE, "发送反馈失败");
    }
    else
    {
        ESP_LOGI(TAG_RECEIVE, "已发送反馈: %s", reply_json);
    }

    free(request_id);
    cJSON_Delete(root);
}

// MQTT消息接收任务
static void mqtt_receive_task(void *pvParameters)
{
    MQTTMessage msg;

    while (1)
    {
        if (xQueueReceive(mqtt_msg_queue, &msg, portMAX_DELAY) == pdTRUE)
        {
            // 关键日志：打印接收到的主题、长度,以及预期主题
            // ESP_LOGI(TAG_RECEIVE, "收到消息 - 实际主题: [%s] (长度: %d)", msg.topic, strlen(msg.topic));
            // ESP_LOGI(TAG_RECEIVE, "预期PROP_SET主题: [%s] (长度: %d)", ONENET_TOPIC_PROP_SET, strlen(ONENET_TOPIC_PROP_SET));
            // ESP_LOGI(TAG_RECEIVE, "预期POST_REPLY主题: [%s] (长度: %d)", ONENET_TOPIC_PROP_POST_REPLY, strlen(ONENET_TOPIC_PROP_POST_REPLY));

            // 打印strcmp结果,辅助调试
            int cmp_set = strcmp(msg.topic, ONENET_TOPIC_PROP_SET);
            int cmp_reply = strcmp(msg.topic, ONENET_TOPIC_PROP_POST_REPLY);
            ESP_LOGI(TAG_RECEIVE, "strcmp(PROP_SET): %d, strcmp(POST_REPLY): %d", cmp_set, cmp_reply);

            // 处理对应主题的消息
            if (cmp_set == 0)
            {
                ESP_LOGI(TAG_RECEIVE, "处理属性设置消息,消息体: %.*s", msg.data_len, msg.data);
                handle_property_set(msg.data);
            }
            else if (cmp_reply == 0)
            {
                ESP_LOGI(TAG_RECEIVE, "收到上报响应: %.*s", msg.data_len, msg.data);
            }
            else
            {
                ESP_LOGW(TAG_RECEIVE, "未匹配到预期主题！未知主题: %s", msg.topic);
            }

            // 释放内存,避免泄漏
            free(msg.topic);
            free(msg.data);
        }
    }
}
// 属性发布函数(发送到ONENET)
static esp_err_t mqtt_publish_property(uint32_t msg_id, const char *params)
{
    if (!mqtt_client || !params)
    {
        ESP_LOGE(TAG_UPLOAD, "发布失败：MQTT客户端未初始化或参数为空");
        return ESP_FAIL;
    }
    // 按OneNet格式打包JSON数据
    char json_data[256];
    int len = snprintf(json_data, sizeof(json_data),
                       ONENET_TOPIC_PROP_FORMAT, msg_id, params);

    if (len < 0 || len >= sizeof(json_data))
    {
        ESP_LOGE(TAG_UPLOAD, "JSON数据过长或格式化失败");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG_UPLOAD, "待上传数据: %s", json_data);

    // 发布数据
    int ret = esp_mqtt_client_publish(mqtt_client,
                                      ONENET_TOPIC_PROP_POST,
                                      json_data,
                                      0,  // 自动计算长度
                                      1,  // QoS=1
                                      0); // 不保留消息
    if (ret == -1)
    {
        ESP_LOGE(TAG_UPLOAD, "数据发布失败");
        return ESP_FAIL;
    }
    return ESP_OK;
}

// 数据上报任务 - 专门负责数据上报
static void data_upload_task(void *pvParameters)
{
    uint32_t msg_id = 0;
    DHT11Data dht_data;

    ESP_LOGI(TAG_UPLOAD, "数据上报任务启动");

    while (1)
    {

        // 从队列获取DHT11数据（等待1秒，超时则使用上次数据）
        if (xQueueReceive(dht11_data_queue, &dht_data, pdMS_TO_TICKS(1000)) == pdPASS)
        {
            if (dht_data.valid)
            {
                // 更新设备数据为真实温湿度
                device_data.temperature = (int)dht_data.temperature;
                device_data.humidity = (int)dht_data.humidity/2;

                if (device_data.temperature > 30)
                    device_data.temperature = 30;
                if (device_data.humidity > 40)
                    device_data.humidity = 40;

                ESP_LOGI(TAG_UPLOAD, "从队列获取到温湿度数据: %d°C, %d%%", 
                         device_data.temperature, device_data.humidity);
            }
            else
            {
                ESP_LOGW(TAG_UPLOAD, "队列中的DHT11数据无效，使用上次数据");
            }
        }
        else
        {
            ESP_LOGW(TAG_UPLOAD, "获取DHT11数据超时，使用上次数据");
        }

        // 构建属性参数JSON
        char params[128];
        snprintf(params, sizeof(params),
                 "{\"temp\":{\"value\":%d}, \"huml\":{\"value\":%d}, \"lock\":{\"value\":%s}}",
                 device_data.temperature,
                 device_data.humidity,
                 device_data.lock ? "true" : "false");

        // 数据发布函数
        mqtt_publish_property(msg_id++, params);

        // 模拟数据变化
        // device_data.temperature++;
        // device_data.humidity++;

        // 等待下一次上报
        vTaskDelay(pdMS_TO_TICKS(CONFIG_UPLOAD_INTERVAL));
    }
}
// ---------------------------- 主函数 ----------------------------

void app_main(void)
{
    // 初始化DHT11
    dht11_init();
    // 初始化WiFi
    esp_err_t ret = wifi_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG_WIFI, "WiFi初始化失败,程序退出");
        return;
    }
    // 初始化MQTT
    ret = mqtt_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG_MQTT, "MQTT初始化失败,程序退出");
        return;
    }
        
    xTaskCreate(&dht11_read_task, "dht11_read_task", 4096, NULL, 5, NULL);// 创建DHT11读取任务
    xTaskCreate(&data_upload_task, "data_upload_task", 4096, NULL, 5, NULL);// 创建数据上传任务
    xTaskCreate(&mqtt_receive_task, "mqtt_receive_task", 4096, NULL, 4, NULL);// 创建MQTT接收处理任务

    ESP_LOGI(TAG_MQTT, "系统初始化完成,开始运行");
}